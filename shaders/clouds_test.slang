// SPDX-License-Identifier: Apache-2.0
// tests/clouds_vk_test.cpp asks the game's own cloud functions, and the pictures the passes made, about single places.
#include "world_clouds.slangh"
#define SAGE2_WORLD_SET
#include "world_common.slangh"

[[vk::binding(5, 0)]] StructuredBuffer<float4> asked; // xyz = place, w = question
[[vk::binding(6, 0)]] RWStructuredBuffer<float4> answer;

[shader("compute")]
[numthreads(64, 1, 1)]
void clouds_test_main(uint3 id : SV_DispatchThreadID) {
    uint count, stride; asked.GetDimensions(count, stride);
    if (id.x >= count) return;
    float4 q = asked[id.x];
    float4 a = 0.0;
    if (q.w == 0.0) { // straight up from a place on the lower side
        a.x = cloud_through(float3(q.x, cloud.layer.x, q.z), float3(0.0, 1.0, 0.0), 64u, 0.5);
    } else if (q.w == 1.0) { // sunlight at a point: what readers get, and a walk in fine steps
        float3 l = cloud_sun(cloud.sun.xyz);
        a.x = cloud_shadow(q.xyz, cloud.sun.xyz);
        a.y = cloud_through(float3(q.x + l.x * (cloud.layer.x - q.y) / l.y, cloud.layer.x, q.z + l.z * (cloud.layer.x - q.y) / l.y), l, 256u, 0.5);
    } else { // the picture at (x, y), and what lies behind it in fine steps
        float2 s = q.xy * 2.0 - 1.0;
        CloudSky sky; sky.above = 0.3; sky.around = 0.4; sky.haze = 0.5;
        float where;
        a = cloud_view.SampleLevel(cloud_clamped, q.xy, 0.0);
        a.y = cloud_march(cloud.eye.xyz, normalize(cloud.forward.xyz + cloud.across.xyz * s.x + cloud.down.xyz * s.y), sky, 512u, 0.5, where).a;
        a.z = where;
    }
    answer[id.x] = a;
}
