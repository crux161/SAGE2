// SPDX-License-Identifier: Apache-2.0
// M9 world field bus: updates the wind and ground-mark clipmaps once a frame, ahead of every reader.
// Both are cosmetic. Nothing they hold goes back to gameplay; see sage2_fields_abi.h.
#include "world_fields.slangh"

#ifdef FIELD_PARITY
// For tests/field_bus_vk_test.cpp only: the shared wind function at given points.
struct ParityIn { float4 p; float4 wind; float4 drift; }; // p.w = height above ground
[[vk::binding(0, 0)]] StructuredBuffer<ParityIn> parity_in;
[[vk::binding(1, 0)]] RWStructuredBuffer<float4> parity_out;
[shader("compute")]
[numthreads(64, 1, 1)]
void field_parity_main(uint3 id : SV_DispatchThreadID) {
    uint count, stride; parity_in.GetDimensions(count, stride);
    if (id.x >= count) return;
    ParityIn q = parity_in[id.x];
    WindParams w;
    w.mean_x = q.wind.x; w.mean_z = q.wind.y; w.gustiness = q.wind.z; w.turbulence = q.wind.w;
    w.offset_x = q.drift.x; w.offset_z = q.drift.y; w.evolve = q.drift.z;
    parity_out[id.x] = float4(wind_at(w, q.p.xyz, q.p.w), 0.0);
}
#else
#define SAGE2_WORLD_SET
#include "world_common.slangh"

struct FieldSource {
    float4 place;    // position, 1 / radius
    float4 velocity; // at the centre, w = outward
    float4 effect;   // lift, heat, press, strength 0 .. 1
};
[[vk::binding(0, 0)]] ConstantBuffer<FieldUniforms> field;
[[vk::binding(1, 0)]] StructuredBuffer<FieldSource> sources;
[[vk::binding(2, 0)]] Texture3D<float4> push_was;
[[vk::binding(3, 0)]] SamplerState clamped;
[[vk::binding(4, 0)]] [[vk::image_format("rgba16f")]] RWTexture3D<float4> push_now; // what impulses add to the wind, w = heat
[[vk::binding(5, 0)]] [[vk::image_format("rgba16f")]] RWTexture3D<float4> air;       // wind and push together, what readers sample
[[vk::binding(6, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> marks;
struct FieldPush { uint level; uint pad0, pad1, pad2; };
[[vk::push_constant]] ConstantBuffer<FieldPush> pc;

float bell(float r2) { float k = saturate(1.0 - r2); return k * k; }
float ground_below(float2 xz) {
    float h;
    return surf_height(xz, 1u, h) ? h : field.eye.w;
}

[shader("compute")]
[numthreads(8, 4, 8)]
void field_wind_main(uint3 id : SV_DispatchThreadID) {
    uint l = id.z / kWindSide;
    int3 cell = int3(int(id.x), int(id.y), int(id.z - l * kWindSide));
    float size = kWindCell[l], dt = field.drift.w;
    float3 p = field.wind_min[l].xyz + (float3(cell) + 0.5) * size;
    float3 wind = wind_at(wind_params(field), p + field.origin.xyz, p.y - ground_below(p.xz));

    // The push drifts with the air that carries it and dies away.
    static const float3 side = float3(float(kWindSide), float(kWindTall), float(kWindSide));
    float4 push = 0.0;
    if (field.info.z != 0u) {
        float3 here = float3(cell + field.wind_shift[l].xyz) + 0.5;
        float3 local = all(here > 0.0) && all(here < side) ? push_was.Load(int4(int3(here) + int3(0, 0, int(l * kWindSide)), 0)).xyz : float3(0.0, 0.0, 0.0);
        float3 from = here - (wind + local) * (dt / size);
        if (all(from > 0.0) && all(from < side)) {
            from = clamp(from, 0.5, side - 0.5);
            push = push_was.SampleLevel(clamped, float3(from.x, from.y, from.z + float(l * kWindSide)) / float3(side.x, side.y, side.z * float(kWindLevels)), 0.0);
        }
        push *= float4(exp(-dt * float3(0.9, 0.9, 0.9)), exp(-dt * 0.7));
        push.y += push.w * 3.0 * dt; // hot air rises
    }
    for (uint i = 0u; i < field.info.x; ++i) {
        FieldSource s = sources[i];
        float3 d = p - s.place.xyz;
        // A source smaller than a cell is spread over the cell and weakened to match, or coarse levels would miss it.
        float inv = min(s.place.w, 1.0 / size), r2 = dot(d, d) * inv * inv;
        float k = bell(r2) * s.effect.w * min(inv / s.place.w * inv / s.place.w * inv / s.place.w, 1.0);
        if (k <= 0.0) continue;
        float3 to = s.velocity.xyz + d * (s.velocity.w / max(length(d), size * 0.5)) + float3(0.0, s.effect.x, 0.0);
        push.xyz = lerp(push.xyz, to, k);
        push.w = max(push.w, s.effect.y * k);
    }
    if (dot(push.xyz, push.xyz) < 1e-6) push.xyz = 0.0;
    push = clamp(push, -1000.0, 1000.0);
    push_now[id] = push;
    air[id] = float4(wind + push.xyz, push.w);
}

// One level per dispatch, coarse ones first: a cell that comes into a finer window starts from the coarser one.
[shader("compute")]
[numthreads(8, 8, 1)]
void field_marks_main(uint3 id : SV_DispatchThreadID) {
    uint l = pc.level;
    const int side = int(kMarkSide);
    int2 lo = field.mark_min[l].xy, was = field.mark_min[l].zw;
    int2 cell = lo + ((int2(id.xy) - field.mark_wrap[l].xy - lo) & (side - 1));
    float2 xz = (float2(cell) + 0.5) * kMarkCell[l];
    float dt = field.drift.w, wet = field.weather.x, snow = field.weather.z;
    float4 m = float4(wet, snow, 0.0, 0.0);
    if (field.info.z != 0u && all(cell >= was) && all(cell < was + side)) m = marks[uint3(id.xy, l)];
    else if (l + 1u < kMarkLevels) {
        int2 c = int2(floor(xz / kMarkCell[l + 1u]));
        if (all(c >= field.mark_min[l + 1u].xy) && all(c < field.mark_min[l + 1u].xy + side)) m = marks[uint3(uint2((c + field.mark_wrap[l + 1u].xy) & (side - 1)), l + 1u)];
    }
    // The ground goes back to what the weather makes of it: soon where water runs in, slowly where snow has to fall.
    m.x += (wet - m.x) * (1.0 - exp(-dt * 0.25));
    m.y += (snow - m.y) * (1.0 - exp(-dt * (snow < m.y ? 0.25 : 0.01)));
    m.z *= exp(-dt * 0.008);
    m.w *= exp(-dt * 0.05);
    if (field.info.x != 0u) {
        float3 p = float3(xz.x, ground_below(xz), xz.y);
        for (uint i = 0u; i < field.info.x; ++i) {
            FieldSource s = sources[i];
            float3 d = p - s.place.xyz;
            float k = bell(dot(d, d) * s.place.w * s.place.w) * s.effect.w;
            float burn = s.effect.y * k;
            m.x *= exp(-dt * burn * 5.0); m.y *= exp(-dt * burn * 5.0);
            m.z = max(m.z, burn);
            m.w = max(m.w, s.effect.z * saturate(k * 2.0));
        }
    }
    // One frame changes a mark by less than a half float can hold, and it would stop there. So the value is
    // rounded up or down at random, in proportion to what is lost: right on average, and exact once it is at rest.
    uint h = lattice_hash(cell.x, asint(field.drift.z), cell.y, l);
    float4 lost = float4(h & 255u, (h >> 8) & 255u, (h >> 16) & 255u, h >> 24) * (1.0 / 256.0);
    float4 step = exp2(floor(log2(max(m, 6.2e-5))) - 10.0);
    marks[uint3(id.xy, l)] = floor(m / step + lost) * step;
}
#endif
