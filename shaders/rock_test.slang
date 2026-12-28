// SPDX-License-Identifier: Apache-2.0
// For tests/finish_vk_test.cpp only: what every part of the rock's relief gives as its slope, beside the slope
// that its values have, and the normal that comes of it.
#define SAGE2_WORLD_SET
#include "world_common.slangh"
float detail_fade(float view_z, float feature_m) { return saturate(feature_m / max(view_z, 1e-4) - 0.5); }
#define ROCK_RELIEF 1.0
#include "terrain_material.slangh"

struct RockIn { float4 p; float4 n; }; // w: distance, relief
struct RockOut { float4 said[5]; float4 seen[5]; float4 normal; };
[[vk::binding(0, 0)]] StructuredBuffer<RockIn> rock_in;
[[vk::binding(1, 0)]] RWStructuredBuffer<RockOut> rock_out;

[shader("compute")]
[numthreads(64, 1, 1)]
void rock_test_main(uint3 id : SV_DispatchThreadID) {
    uint count, stride; rock_in.GetDimensions(count, stride);
    if (id.x >= count) return;
    RockIn q = rock_in[id.x];
    float3 n = normalize(q.n.xyz), w = rock_weights(n);
    Rock r = rock_at(q.p.xyz, w, true);
    RockOut o;
    o.said[0] = float4(r.broad.d, r.broad.v); o.said[1] = float4(r.coarse.d, r.coarse.v); o.said[2] = float4(r.thin.d, r.thin.v);
    o.said[3] = float4(r.joint.d, r.joint.v); o.said[4] = float4(r.grain.d, r.grain.v);
    for (int i = 0; i < 5; ++i) o.seen[i] = 0.0;
    const float e = 0.001;
    for (int a = 0; a < 3; ++a) {
        float3 step = float3(a == 0 ? e : 0.0, a == 1 ? e : 0.0, a == 2 ? e : 0.0);
        Rock h = rock_at(q.p.xyz + step, w, true), l = rock_at(q.p.xyz - step, w, true);
        o.seen[0][a] = (h.broad.v - l.broad.v) / (2.0 * e); o.seen[1][a] = (h.coarse.v - l.coarse.v) / (2.0 * e); o.seen[2][a] = (h.thin.v - l.thin.v) / (2.0 * e);
        o.seen[3][a] = (h.joint.v - l.joint.v) / (2.0 * e); o.seen[4][a] = (h.grain.v - l.grain.v) / (2.0 * e);
    }
    float3 turned = n;
    float3 c = rock_color(q.p.xyz, q.p.w, 0.3, q.n.w, turned);
    o.normal = float4(turned, c.x);
    rock_out[id.x] = o;
}
