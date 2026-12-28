// SPDX-License-Identifier: Apache-2.0
// M9 clouds, the passes. cloud_shape_main and cloud_detail_main bake the noise once. cloud_shadow_main finds how much
// sunlight gets through, cloud_sky_main makes the sky that surfaces, haze and reflections see, and cloud_view_main the
// clouds of the picture, at a quarter of its width and height and averaged over frames. See world_clouds.slangh.
#include "world_clouds.slangh"

[[vk::binding(5, 0)]] Texture2D<float4> clear_sky;
[[vk::binding(6, 0)]] Texture2D<float4> view_was;
[[vk::binding(7, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> view_now;
[[vk::binding(8, 0)]] [[vk::image_format("r16f")]] RWTexture2D<float> shadow_now;
[[vk::binding(9, 0)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> sky_now;
[[vk::binding(12, 0)]] Texture2D<float4> sky_done;
[[vk::binding(13, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> dome_now;
[[vk::binding(10, 0)]] [[vk::image_format("rgba8")]] RWTexture3D<float4> shape_out;
[[vk::binding(11, 0)]] [[vk::image_format("rgba8")]] RWTexture3D<float4> detail_out;

// ---- Noise that repeats after `cells` lattice cells ---------------------------------
uint3 hash3(int3 c, int cells, uint seed) {
    uint3 v = uint3((c % cells + cells) % cells) + uint3(seed, seed * 3u, seed * 7u);
    v = v * 1664525u + 1013904223u; // pcg3d
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    return v;
}
float billows(float3 p, int cells, uint seed) { // 1 in the middle of a ball, 0 between them
    p *= float(cells);
    int3 b = int3(floor(p));
    float best = 1.0;
    for (int z = -1; z <= 1; ++z) for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
        int3 c = b + int3(x, y, z);
        float3 o = float3(c) + float3(hash3(c, cells, seed) & 0xFFFFu) * (1.0 / 65535.0) - p;
        best = min(best, dot(o, o));
    }
    return 1.0 - sqrt(best);
}
float hills(float3 p, int cells, uint seed) { // gradient noise, about -1 .. 1
    p *= float(cells);
    float3 b = floor(p), f = p - b, u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float sum = 0.0;
    for (int k = 0; k < 8; ++k) {
        int3 o = int3(k & 1, (k >> 1) & 1, k >> 2);
        float3 g = float3(hash3(int3(b) + o, cells, seed) & 0xFFFFu) * (2.0 / 65535.0) - 1.0;
        float3 w = lerp(1.0 - u, u, float3(o));
        sum += dot(g, f - float3(o)) * w.x * w.y * w.z;
    }
    return sum;
}
[shader("compute")]
[numthreads(4, 4, 4)]
void cloud_shape_main(uint3 id : SV_DispatchThreadID) {
    uint3 side; shape_out.GetDimensions(side.x, side.y, side.z);
    float3 p = (float3(id) + 0.5) / float3(side);
    float balls = billows(p, 4, 1u) * 0.55 + billows(p, 9, 2u) * 0.29 + billows(p, 19, 3u) * 0.16;
    float soft = hills(p, 4, 11u) + hills(p, 8, 12u) * 0.5 + hills(p, 16, 13u) * 0.25;
    float mass = saturate(0.5 + 0.55 * soft);
    // Hills decide where a cloud stands, balls give it its rounded edge.
    float body = saturate((mass - (balls - 1.0)) / (2.0 - balls) * 0.55 + balls * 0.60 - 0.18);
    float smooth_hills = saturate(0.5 + 0.5 * (hills(p, 4, 21u) + hills(p, 8, 22u) * 0.4));
    shape_out[id] = float4(body, smooth_hills, 0.0, 0.0);
}
[shader("compute")]
[numthreads(4, 4, 4)]
void cloud_detail_main(uint3 id : SV_DispatchThreadID) {
    uint3 side; detail_out.GetDimensions(side.x, side.y, side.z);
    float3 p = (float3(id) + 0.5) / float3(side);
    detail_out[id] = float4(billows(p, 3, 31u) * 0.60 + billows(p, 6, 32u) * 0.28 + billows(p, 12, 33u) * 0.12, 0.0, 0.0, 0.0);
}

// ---- The sky ------------------------------------------------------------------------
float3 clear_at(float3 d) {
    float2 uv = float2(0.5 + atan2(d.z, d.x) / (2.0 * kCloudPi), saturate(0.5 - asin(clamp(d.y, -1.0, 1.0)) / kCloudPi));
    return min(night_sky(clear_sky.SampleLevel(cloud_clamped, uv, 0.0).rgb, d), 6.0);
}
CloudSky sky_around(float3 dir) {
    CloudSky s;
    s.above = clear_at(float3(0.12, 0.99, 0.09));
    s.around = (clear_at(float3(0.8, 0.25, 0.54)) + clear_at(float3(-0.8, 0.25, 0.54)) + clear_at(float3(0.0, 0.25, -0.97))) * (1.0 / 3.0);
    s.haze = cloud_grey(clear_at(normalize(float3(dir.x, max(dir.y, 0.0) * 0.35 + 0.03, dir.z))), cloud.sun.w);
    return s;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void cloud_shadow_main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= cloud.size.z)) return;
    float2 at = cloud.shadow.xy + (float2(id.xy) + 0.5) * cloud.shadow.z;
    shadow_now[id.xy] = cloud_through(float3(at.x, cloud.layer.x, at.y), cloud_sun(cloud.sun.xyz), 14u, 0.5);
}

// The same map of directions as the clear sky, and bit for bit the same where nothing covers it.
[shader("compute")]
[numthreads(8, 8, 1)]
void cloud_sky_main(uint3 id : SV_DispatchThreadID) {
    uint2 side; clear_sky.GetDimensions(side.x, side.y);
    if (any(id.xy >= side)) return;
    float4 clear = clear_sky.Load(int3(int2(id.xy), 0));
    if (cloud.size.w != 0u) {
        float2 uv = (float2(id.xy) + 0.5) / float2(side);
        float round = (uv.x - 0.5) * 2.0 * kCloudPi, tilt = (0.5 - uv.y) * kCloudPi, where;
        float3 dir = float3(cos(tilt) * cos(round), sin(tilt), cos(tilt) * sin(round));
        // Seen from the ground, whatever the camera does, so that the light on the land does not jump.
        float3 eye = float3(cloud.eye.x, min(cloud.eye.y, cloud.layer.x - 200.0), cloud.eye.z);
        float4 c = cloud_march(eye, dir, sky_around(dir), 28u, 0.5, where);
        clear.rgb = night_sky(clear.rgb, dir) * c.a + c.rgb;
    }
    sky_now[id.xy] = clear;
}

// The same once more, averaged over some 40 degrees: what lights a surface must not jump when one cloud passes overhead.
[shader("compute")]
[numthreads(8, 8, 1)]
void cloud_dome_main(uint3 id : SV_DispatchThreadID) {
    uint2 side; dome_now.GetDimensions(side.x, side.y);
    if (any(id.xy >= side)) return;
    float2 uv = (float2(id.xy) + 0.5) / float2(side);
    float round = (uv.x - 0.5) * 2.0 * kCloudPi, tilt = (0.5 - uv.y) * kCloudPi;
    float3 n = float3(cos(tilt) * cos(round), sin(tilt), cos(tilt) * sin(round));
    float3 a = normalize(cross(abs(n.y) < 0.9 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0), n)), b = cross(n, a), sum = 0.0;
    for (uint i = 0u; i < 64u; ++i) {
        float r = 0.72 * sqrt((float(i) + 0.5) / 64.0), t = float(i) * 2.39996323;
        float3 d = normalize(n + (a * cos(t) + b * sin(t)) * r);
        d = normalize(float3(d.x, max(d.y, 0.015), d.z));
        sum += min(sky_done.SampleLevel(cloud_clamped, float2(0.5 + atan2(d.z, d.x) / (2.0 * kCloudPi), 0.5 - asin(d.y) / kCloudPi), 0.0).rgb, 6.0);
    }
    dome_now[id.xy] = float4(sum * (1.0 / 64.0), 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void cloud_view_main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= cloud.size.xy)) return;
    float2 s = (float2(id.xy) + cloud.jitter.xy) / float2(cloud.size.xy) * 2.0 - 1.0;
    float3 dir = normalize(cloud.forward.xyz + cloud.across.xyz * s.x + cloud.down.xyz * s.y);
    float turn = frac(52.9829189 * frac(dot(float2(id.xy), float2(0.06711056, 0.00583715))));
    float where;
    float4 now = cloud_march(cloud.eye.xyz, dir, sky_around(dir), 56u, frac(turn + cloud.forward.w), where);
    if (cloud.eye_was.w > 0.5) {
        float2 m = (float2(id.xy) + 0.5) / float2(cloud.size.xy) * 2.0 - 1.0;
        float3 from = cloud.eye.xyz + normalize(cloud.forward.xyz + cloud.across.xyz * m.x + cloud.down.xyz * m.y) * where - cloud.eye_was.xyz;
        float depth = dot(from, cloud.forward_was.xyz);
        float2 at = float2(dot(from, cloud.across_was.xyz), dot(from, cloud.down_was.xyz)) / max(depth, 1e-3) * 0.5 + 0.5;
        if (depth > 0.0 && all(at >= 0.0) && all(at <= 1.0)) now = lerp(view_was.SampleLevel(cloud_clamped, at, 0.0), now, cloud.jitter.z);
    }
    view_now[id.xy] = now;
}
