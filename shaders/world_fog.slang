// SPDX-License-Identifier: Apache-2.0
// M9 fog volume. fog_scatter_main finds how thick and how bright the air is in each cell and averages it over
// frames; fog_integrate_main adds the cells up along every line of sight. lighting_svgf.slang lays the sum over
// the picture. FOG_FIXTURE replaces the world's air by exact shapes for tests/volume_fog_vk_test.cpp.
#include "world_fog.slangh"

[[vk::binding(0, 0)]] ConstantBuffer<FogUniforms> fog;
[[vk::binding(1, 0)]] SamplerState clamped;
[[vk::binding(2, 0)]] Texture3D<float4> cells_was;
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture3D<float4> cells_now; // rgb = light sent to the eye per metre, a = extinction per metre
[[vk::binding(4, 0)]] Texture3D<float4> cells;
[[vk::binding(5, 0)]] [[vk::image_format("rgba16f")]] RWTexture3D<float4> sums;      // rgb = light, a = light lost, up to the far edge

struct Air { float haze, mist; float under; }; // extinction per metre; under = depth of mist above, towards the sky

#ifdef FOG_FIXTURE
[[vk::binding(6, 0)]] StructuredBuffer<float4> asked;    // u, v, depth
[[vk::binding(7, 0)]] RWStructuredBuffer<float4> answer;
[[vk::binding(8, 0)]] RWStructuredBuffer<uint> tally;    // samples taken, samples that found something, samples skipped where there was something

// fixture: 1 = the same everywhere, 2 = between two depths, 3 = a level layer; y .. z = where, w = extinction
Air air_at(float3 p, float3 dir, float depth) {
    Air a; a.haze = 0.0; a.mist = 0.0; a.under = 0.0;
    float at = fog.fixture.x == 3.0 ? p.y : depth;
    if (fog.fixture.x == 1.0 || (fog.fixture.x >= 2.0 && at >= fog.fixture.y && at <= fog.fixture.z)) a.mist = fog.fixture.w;
    return a;
}
float3 light_at(float3 p, float3 dir, float2 uv, float depth, Air a) { return a.mist; } // unit light: the sum must come out as 1 - transmission
// The trial of interval skipping: whether a block of 8 x 6 x 4 cells can hold anything, from its corners.
bool block_may_hold(uint3 block) {
    if (fog.fixture.x < 2.0) return fog.fixture.x == 1.0;
    FogDepth d = fog_depths(fog);
    float lo = 1e9, hi = -1e9;
    for (uint i = 0u; i < 8u; ++i) {
        uint3 c = (block + uint3(i & 1u, (i >> 1) & 1u, i >> 2)) * uint3(8u, 6u, 4u);
        float2 s = float2(c.xy) / float2(kFogCells.xy) * 2.0 - 1.0;
        float depth = fog_edge(d, c.z), at = fog.fixture.x == 3.0 ? fog.eye.y + (fog.forward.y + fog.across.y * s.x + fog.down.y * s.y) * depth : depth;
        lo = min(lo, at); hi = max(hi, at);
    }
    return hi >= fog.fixture.y && lo <= fog.fixture.z;
}
#else
#define SAGE2_WORLD_SET
#include "world_common.slangh"

struct GpuSceneLight { float4 pos_radius, color_intensity, dir_cone; uint4 kind_flags; };
struct GpuLightClusterHeader { uint offset, count; };
[[vk::binding(6, 0)]] Texture2D<float4> sky_map;
[[vk::binding(7, 0)]] Texture3D<float4> push; // what impulses add to the wind, w = heat
[[vk::binding(8, 0)]] StructuredBuffer<GpuSceneLight> lights;
[[vk::binding(9, 0)]] StructuredBuffer<GpuLightClusterHeader> light_headers;
[[vk::binding(10, 0)]] StructuredBuffer<uint> light_indices;
static const float kPi = 3.14159265359;

float noise3(float3 p, int period, uint seed) { // -1 .. 1, repeats after `period` cells
    float3 b = floor(p), f = p - b;
    f = f * f * (3.0 - 2.0 * f);
    int3 c = int3(b);
    int m = period - 1;
    float v = 0.0;
    [unroll] for (int k = 0; k < 8; ++k) {
        int3 o = int3(k & 1, (k >> 1) & 1, k >> 2);
        float3 w = lerp(1.0 - f, f, float3(o));
        v += signed_unit(lattice_hash((c.x + o.x) & m, (c.y + o.y) & m, (c.z + o.z) & m, seed)) * w.x * w.y * w.z;
    }
    return v;
}

Air air_at(float3 p, float3 dir, float depth) {
    Air a;
    a.haze = ws.fog.x * exp(-max(p.y - ws.fog.z, 0.0) * ws.fog.y); // the haze that lighting_svgf.slang carries on beyond the volume
    a.mist = 0.0; a.under = 0.0;
    if (fog.mist.x <= 0.0) return a;
    // Mist lies on the ground as a 16 m grid sees it, so it fills hollows and stays level across them.
    float ground;
    if (!surf_height(p.xz, 2u, ground)) return a;
    float height = p.y - max(ground, fog.mist.z), thick = exp(-max(height, 0.0) * fog.mist.y);
    if (thick < 0.02) return a; // nothing here: no noise, no light. Exact to 2 % of what lies on the ground

    float4 shove = fog.mist.w > 0.5 ? clip_air(fields, push, clamped, p, 0.0) : 0.0;
    // Banks drift with the wind, churn slowly, and slide aside with whatever pushes the air.
    float3 q = p + fields.origin.xyz + fields.drift.xzy - shove.xyz * 0.35;
    float n = noise3(q * (1.0 / 32.0), 128, 21u) * 0.55 + noise3(q * (1.0 / 8.0), 512, 22u) * 0.30 + noise3(q * (1.0 / 2.0), 2048, 23u) * 0.15;
    float banks = saturate(0.62 + 1.25 * n);
    float parted = exp(-4.0 * shove.w) / (1.0 + dot(shove.xyz, shove.xyz) * 0.25); // blown away and burnt off
    float fade = 1.0 - smoothstep(0.55, 0.95, depth / fog.forward.w); // seen from afar, so that the end of the volume does not show
    a.mist = fog.mist.x * (thick - 0.02) * banks * parted * fade;
    a.under = fog.mist.x * thick * 0.6 / fog.mist.y;
    return a;
}

float3 sky_at(float3 d) {
    float2 uv = float2(0.5 + atan2(d.z, d.x) / (2.0 * kPi), saturate(0.5 - asin(clamp(d.y, -1.0, 1.0)) / kPi));
    return min(sky_map.SampleLevel(clamped, uv, 0.0).rgb, 6.0);
}
float sun_reaches(float3 p) {
    if (fog.jitter.w < 0.5) return 1.0;
    for (uint c = 0u; c < 3u; ++c) {
        float4 h = float4(p, 1.0);
        float3 q = float3(dot(fog.csm_vp_r[c][0], h), dot(fog.csm_vp_r[c][1], h), dot(fog.csm_vp_r[c][2], h));
        if (max(abs(q.x), abs(q.y)) > 0.985 || q.z <= 0.0 || q.z >= 1.0) continue;
        return q.z >= csm_map.Load(int4(int2((q.xy * 0.5 + 0.5) * ws.csm.w), int(c), 0)) ? 1.0 : 0.0; // soft after averaging
    }
    return 1.0;
}
float forward_lobe(float c, float g) { float k = 1.0 + g * g - 2.0 * g * c; return (1.0 - g * g) / (4.0 * kPi * k * sqrt(k)); }

float3 light_at(float3 p, float3 dir, float2 uv, float depth, Air a) {
    float toward = dot(dir, fog.sun.xyz), reached = sun_reaches(p);
    float3 horizon = sky_at(normalize(float3(dir.x, max(dir.y, 0.0) + 0.03, dir.z)));
    // Haze: the light of apply_height_fog(), with the glow around the sun now cut by shadows.
    float3 sum = a.haze * (horizon + ws.sun_color.rgb * (0.02 * pow(saturate(toward), 8.0) * reached));
    if (a.mist > 0.0) {
        // Deep in the mist light has been scattered many times: it fades slowly and comes from everywhere.
        float through = a.under / max(fog.sun.y, 0.15);
        float direct = 0.6 * exp(-through) + 0.4 * exp(-0.2 * through);
        float phase = 0.55 * forward_lobe(toward, 0.72) + 0.45 / (4.0 * kPi);
        float3 dome = sky_at(float3(0.12, 0.99, 0.09)) * 0.45 + horizon * 0.40;
        sum += a.mist * 0.97 * (ws.sun_color.rgb * (phase * direct * reached) + dome * (0.45 + 0.55 * exp(-0.35 * a.under)));
    }
    if (fog.sun.w > 0.5 && depth > fog.cluster.x && depth < fog.cluster.y) {
        uint cx = min(15u, uint(saturate(uv.x) * 16.0)), cy = min(8u, uint(saturate(uv.y) * 9.0));
        uint cz = min(23u, uint(max(0.0, (log(depth) - fog.cluster.w) * fog.cluster.z)));
        GpuLightClusterHeader h = light_headers[(cz * 9u + cy) * 16u + cx];
        float3 lamps = 0.0;
        for (uint i = 0u; i < min(h.count, 16u); ++i) {
            GpuSceneLight l = lights[light_indices[h.offset + i]];
            float3 to = l.pos_radius.xyz - p;
            float d2 = dot(to, to), r = l.pos_radius.w;
            if (d2 < r * r) lamps += l.color_intensity.rgb * (l.color_intensity.w * pow(1.0 - sqrt(d2) / r, 2.0) / (d2 + 0.85));
        }
        sum += (a.haze + a.mist) * lamps / (4.0 * kPi);
    }
    return sum;
}
#endif

float3 fog_ray(float2 uv) { float2 s = uv * 2.0 - 1.0; return fog.forward.xyz + fog.across.xyz * s.x + fog.down.xyz * s.y; } // depth 1

[shader("compute")]
[numthreads(8, 6, 4)]
void fog_scatter_main(uint3 id : SV_DispatchThreadID) {
    if (any(id >= kFogCells)) return;
    FogDepth d = fog_depths(fog);
    // One sample per cell and frame. Its place moves every frame and differs between neighbours.
    float turn = frac(52.9829189 * frac(dot(float2(id.xy), float2(0.06711056, 0.00583715))));
    float lo = fog_edge(d, id.z), hi = fog_edge(d, id.z + 1u), depth = lerp(lo, hi, frac(fog.jitter.z + turn));
    float2 uv = (float2(id.xy) + fog.jitter.xy) / float2(kFogCells.xy);
    float3 ray = fog_ray(uv), p = fog.eye.xyz + ray * depth, dir = normalize(ray);
    Air a = air_at(p, dir, depth);
#ifdef FOG_FIXTURE
    bool skip = fog.mist.w > 0.5 && !block_may_hold(id / uint3(8u, 6u, 4u));
    if (!skip) InterlockedAdd(tally[0], 1u);
    if (a.mist > 0.0) InterlockedAdd(tally[skip ? 2 : 1], 1u);
    if (skip) a.mist = 0.0;
#endif
    float4 now = float4(0.0, 0.0, 0.0, a.haze + a.mist);
    if (now.a > 0.0) now.rgb = min(light_at(p, dir, uv, depth, a), 1000.0);
    if (fog.eye_was.w > 0.5) {
        float2 mid = (float2(id.xy) + 0.5) / float2(kFogCells.xy);
        float3 from = fog.eye.xyz + fog_ray(mid) * (d.begin * exp(d.ratio * (float(id.z) + 0.5) / float(kFogCells.z))) - fog.eye_was.xyz;
        float was = dot(from, fog.forward_was.xyz);
        if (was > d.begin * 0.5 && was < d.end) {
            float2 at = float2(dot(from, fog.across_was.xyz), dot(from, fog.down_was.xyz)) / was * 0.5 + 0.5;
            if (all(at >= 0.0) && all(at <= 1.0))
                now = lerp(cells_was.SampleLevel(clamped, float3(at, fog_layer(d, was) / float(kFogCells.z)), 0.0), now, fog.down.w);
        }
    }
    cells_now[id] = now;
}

[shader("compute")]
[numthreads(8, 6, 1)]
void fog_integrate_main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= kFogCells.xy)) return;
    FogDepth d = fog_depths(fog);
    float stretch = length(fog_ray((float2(id.xy) + 0.5) / float2(kFogCells.xy))), lo = 0.0;
    float4 sum = 0.0;
    for (uint k = 0u; k < kFogCells.z; ++k) {
        float hi = fog_edge(d, k + 1u), len = (hi - lo) * stretch;
        float4 c = cells.Load(int4(int2(id.xy), int(k), 0));
        float tau = c.a * len;
        // Light from inside the layer is dimmed by what lies in front of it: exact for an evenly filled layer.
        sum.rgb += c.rgb * (exp(-sum.a) * (tau > 1e-3 ? (1.0 - exp(-tau)) / c.a : len * (1.0 - 0.5 * tau)));
        sum.a += tau;
        sums[uint3(id.xy, k)] = float4(min(sum.rgb, 60000.0), 1.0 - exp(-sum.a));
        lo = hi;
    }
}

#ifdef FOG_FIXTURE
[shader("compute")]
[numthreads(64, 1, 1)]
void fog_ask_main(uint3 id : SV_DispatchThreadID) {
    uint count, stride; asked.GetDimensions(count, stride);
    if (id.x < count) answer[id.x] = fog_between(cells, clamped, fog_depths(fog), asked[id.x].xy, asked[id.x].z);
}
#endif
