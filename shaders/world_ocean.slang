// SPDX-License-Identifier: Apache-2.0
// M9 water, far field: solves the waves of the three cascades for this frame. The spectrum is made anew from the wind each
// time, so nothing is uploaded but the wind and the clock. See world_ocean.slangh and engine/src/world/ocean.hpp.
#include "world_ocean.slangh"

[[vk::binding(0, 0)]] ConstantBuffer<SeaUniforms> sea;
[[vk::binding(1, 0)]] StructuredBuffer<uint> rates;       // whole turns per clock, by cascade and wave number
[[vk::binding(2, 0)]] RWStructuredBuffer<float4> waves;   // both transforms: height and shift x, shift z
[[vk::binding(3, 0)]] RWStructuredBuffer<float4> surface; // height, folding, foam (kept from frame to frame), -
[[vk::binding(4, 0)]] RWStructuredBuffer<float4> slopes;  // height, slopes, their squares
[[vk::binding(5, 0)]] RWStructuredBuffer<uint2> texels;   // half floats for sea_waves, then for sea_foam

static const float kExtent[3] = { 512.0, 96.0, 13.0 };
static const float kBand[4] = { 0.0, 0.392699082, 3.14159265, 25.1327412 };
static const float kTurn = 6.28318530718;
uint at(uint c, int2 p) { uint2 q = uint2(p) & (kSeaSide - 1u); return (c * kSeaSide + q.y) * kSeaSide + q.x; }

float density(float2 k, bool sharp) { // sea_density()
    float k2 = dot(k, k), q = 0.5 + 0.5 * dot(k, sea.wind.xy) / sqrt(k2);
    q *= q; q *= q;
    float2 d = k - sea.swell.xy;
    return sea.wind.w / (k2 * k2) * exp(-sea.wind.z / k2) * (sharp ? q * q * 0.8104 : q * 0.5821) + sea.swell.w * exp(-dot(d, d) * sea.swell.z);
}
// One wave: half its height, turned to where it is now.
float2 wave(uint c, int2 m) {
    float unit = kTurn / kExtent[c];
    float2 k = float2(m) * unit;
    float l = length(k);
    if ((m.x | m.y) == 0 || abs(m.x) >= 64 || abs(m.y) >= 64 || l < kBand[c] || l >= kBand[c + 1u]) return 0.0;
    float a = 0.5 * sqrt(2.0 * density(k, c == 0u) * unit * unit);
    uint turn = sea_hash(m.x, m.y, c) - rates[(c * kSeaRates + uint(abs(m.y))) * kSeaRates + uint(abs(m.x))] * sea.shore_size.z;
    float angle = float(int(turn)) * (kTurn / 4294967296.0);
    return a * float2(cos(angle), sin(angle));
}

groupshared float4 line_a[128], line_b[128];
float2 turned(float2 v, float2 w) { return float2(v.x * w.x - v.y * w.y, v.x * w.y + v.y * w.x); }
// Stockham's transform of 128 values, e^(+i), by 64 threads; the result is in line_b.
void transform(uint i) {
    [unroll] for (uint stage = 0u; stage < 7u; ++stage) {
        uint s = 1u << stage, q = i & (s - 1u), p = i >> stage;
        float angle = kTurn * float(p << stage) / 128.0;
        float2 w = float2(cos(angle), sin(angle));
        bool even = (stage & 1u) == 0u;
        float4 a = even ? line_a[i] : line_b[i], b = even ? line_a[i + 64u] : line_b[i + 64u], d = a - b;
        d = float4(turned(d.xy, w), turned(d.zw, w));
        uint to = q + 2u * s * p;
        if (even) { line_b[to] = a + b; line_b[to + s] = d; } else { line_a[to] = a + b; line_a[to + s] = d; }
        GroupMemoryBarrierWithGroupSync();
    }
}

[shader("compute")]
[numthreads(64, 1, 1)]
void sea_rows_main(uint3 group : SV_GroupID, uint i : SV_GroupIndex) {
    [unroll] for (uint part = 0u; part < 2u; ++part) {
        uint x = i + part * 64u;
        int2 m = int2(int(x) - (x >= 64u ? 128 : 0), int(group.x) - (group.x >= 64u ? 128 : 0));
        float2 to = wave(group.y, m), from = wave(group.y, -m), h = to + float2(from.x, -from.y);
        float2 e = any(m != 0) ? normalize(float2(m)) : 0.0;
        line_a[x] = float4(h * (1.0 - e.x), float2(-h.y, h.x) * e.y); // height + i shift x, shift z + i nothing
    }
    GroupMemoryBarrierWithGroupSync();
    transform(i);
    [unroll] for (uint part = 0u; part < 2u; ++part) waves[at(group.y, int2(i + part * 64u, group.x))] = line_b[i + part * 64u];
}
[shader("compute")]
[numthreads(64, 1, 1)]
void sea_columns_main(uint3 group : SV_GroupID, uint i : SV_GroupIndex) {
    line_a[i] = waves[at(group.y, int2(group.x, i))]; line_a[i + 64u] = waves[at(group.y, int2(group.x, i + 64u))];
    GroupMemoryBarrierWithGroupSync();
    transform(i);
    [unroll] for (uint part = 0u; part < 2u; ++part) waves[at(group.y, int2(group.x, i + part * 64u))] = line_b[i + part * 64u];
}

float3 water(uint c, float2 p) { // height, shift x and z of the water that rests at p (in nodes)
    float2 b = floor(p), f = p - b;
    int2 i = int2(b);
    return lerp(lerp(waves[at(c, i)].xyz, waves[at(c, i + int2(1, 0))].xyz, f.x), lerp(waves[at(c, i + int2(0, 1))].xyz, waves[at(c, i + int2(1, 1))].xyz, f.x), f.y);
}
[shader("compute")]
[numthreads(8, 8, 1)]
void sea_surface_main(uint3 id : SV_DispatchThreadID) {
    uint c = id.z;
    float scale = float(kSeaSide) / kExtent[c];
    float2 p = float2(id.xy), q = p;
    [unroll] for (int i = 0; i < 3; ++i) q = p - water(c, q).yz * scale; // where the water above this node rests
    float3 x = (water(c, q + float2(1.0, 0.0)) - water(c, q - float2(1.0, 0.0))) * (0.5 * scale), z = (water(c, q + float2(0.0, 1.0)) - water(c, q - float2(0.0, 1.0))) * (0.5 * scale);
    float area = (1.0 + x.y) * (1.0 + z.z) - x.z * z.y;
    uint k = at(c, int2(id.xy));
    float breaks = saturate((sea.foam[c] - area) * 10.0);
    surface[k] = float4(water(c, q).x, area - 1.0, max(breaks, surface[k].z * sea.draw.x), 0.0);
}
[shader("compute")]
[numthreads(8, 8, 1)]
void sea_slopes_main(uint3 id : SV_DispatchThreadID) {
    int2 p = int2(id.xy);
    float2 s = float2(surface[at(id.z, p + int2(1, 0))].x - surface[at(id.z, p - int2(1, 0))].x, surface[at(id.z, p + int2(0, 1))].x - surface[at(id.z, p - int2(0, 1))].x) * (0.5 * float(kSeaSide) / kExtent[id.z]);
    uint k = at(id.z, p);
    slopes[k] = float4(surface[k].x, s, dot(s, s));
}
// Two half floats in a word, without asking the device for 16-bit types as f32tof16() does.
uint half_pair(float2 v) { return spirv_asm { result:$$uint = OpExtInst glsl450 PackHalf2x16 $v }; }
// Every level of both pictures: a texel is the plain average of the nodes that it covers.
[shader("compute")]
[numthreads(64, 1, 1)]
void sea_texels_main(uint3 id : SV_DispatchThreadID) {
    uint i = id.x, level = 0u, side = kSeaSide;
    if (i >= kSeaMipTexels * 3u) return;
    uint c = 0u;
    while (i >= side * side * 3u) { i -= side * side * 3u; side >>= 1; ++level; }
    c = i / (side * side); i -= c * side * side;
    uint2 corner = uint2(i % side, i / side) << level;
    float4 a = 0.0; float2 b = 0.0;
    uint span = 1u << level;
    for (uint z = 0u; z < span; ++z) for (uint x = 0u; x < span; ++x) {
        uint k = at(c, int2(corner + uint2(x, z)));
        a += slopes[k]; b += surface[k].yz;
    }
    float share = 1.0 / float(span * span);
    a *= share; b *= share;
    texels[id.x] = uint2(half_pair(a.xy), half_pair(a.zw));
    texels[kSeaMipTexels * 3u + id.x] = uint2(half_pair(b), 0u);
}
