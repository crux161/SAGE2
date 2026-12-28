// SPDX-License-Identifier: Apache-2.0
// Fixture of tests/ocean_vk_test.cpp: asks the functions that draw the sea about points and rays.
#include "world_ocean.slangh"
[[vk::binding(20, 0)]] ConstantBuffer<SeaUniforms> sea;
[[vk::binding(21, 0)]] StructuredBuffer<ShoreCell> sea_shore;
[[vk::binding(22, 0)]] Texture2DArray<float4> sea_waves;
[[vk::binding(23, 0)]] Texture2DArray<float4> sea_foam;
[[vk::binding(24, 0)]] SamplerState sea_sampler;
#define SEA_READER
#include "world_ocean.slangh"
struct Ask { float4 a, b; };    // a.w = 0: height at a.xz for an element of b.x metres, the ripples weighted by b.y (below zero: as drawn); 1: the ray from a along b, up to b.w
[[vk::binding(0, 0)]] StructuredBuffer<Ask> asks;
[[vk::binding(1, 0)]] RWStructuredBuffer<float4> answers;
[shader("compute")]
[numthreads(64, 1, 1)]
void sea_test_main(uint3 id : SV_DispatchThreadID) {
    uint count, stride; asks.GetDimensions(count, stride);
    if (id.x >= count) return;
    Ask q = asks[id.x];
    if (q.a.w < 0.5) {
        SeaLocal l = sea_local(q.a.xz);
        if (q.b.y >= 0.0) l.weight.z = q.b.y; // bodies do not feel the ripples
        SeaSurface s = sea_surface(q.a.xz, l, float2(1.0, 0.0), 0.0, 1.0);
        answers[id.x] = float4(sea_height(q.a.xz, l, q.b.x), s.slope, s.white);
    } else {
        float t; bool under;
        bool met = sea_meet(q.a.xyz, q.b.xyz, q.b.w, 0.0, 1e-3, t, under);
        float3 p = q.a.xyz + q.b.xyz * t;
        answers[id.x] = float4(met ? 1.0 : 0.0, t, p.y - sea_height(p.xz, sea_local(p.xz), t * 1e-3), under ? 1.0 : 0.0);
    }
}
