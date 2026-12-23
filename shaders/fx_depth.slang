// SPDX-License-Identifier: Apache-2.0
// The DEPTH texture ReShade effects expect, from whichever depth the active route has.
// Stored reversed with a virtual near plane at 1, so that the stock linearisation
//   d = 1 - z; d / (far - d * (far - 1))
// gives exactly view distance / far. 1 is the eye, 0 is the far plane and the sky.
struct FxDepthPush {
    uint mode;        // 0 nothing, 1 view distance in .w, 2 ray distance in .w, 3 reverse-Z plus software depth
    float far_plane;  // of the effects
    float2 tan_half;  // of the camera
    float near_z, far_z;
    uint width, height;
};
[[vk::push_constant]] ConstantBuffer<FxDepthPush> push;
[[vk::binding(0, 0)]] Texture2D<float4> distance_image;
[[vk::binding(1, 0)]] Texture2D<float> hardware_depth;
[[vk::binding(2, 0)]] StructuredBuffer<uint> software_depth;
[[vk::binding(3, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> output;

[shader("compute")]
[numthreads(8, 8, 1)]
void fx_depth_main(uint3 id : SV_DispatchThreadID) {
    if (id.x >= push.width || id.y >= push.height) return;
    float z = 0.0; // 0 = nothing there
    if (push.mode == 1u) {
        z = distance_image.Load(int3(id.xy, 0)).w;
    } else if (push.mode == 2u) { // negative marks the selected entity
        float2 ndc = (float2(id.xy) + 0.5) / float2(push.width, push.height) * 2.0 - 1.0;
        z = abs(distance_image.Load(int3(id.xy, 0)).w) / length(float3(ndc * push.tan_half, 1.0));
    } else if (push.mode == 3u) {
        float d = max(hardware_depth.Load(int3(id.xy, 0)), asfloat(software_depth[id.y * push.width + id.x]));
        if (d > 0.0) z = push.near_z * push.far_z / (push.near_z + d * (push.far_z - push.near_z));
    }
    float unit = saturate(z / push.far_plane);
    output[id.xy] = z > 0.0 ? (1.0 - unit) / (1.0 - unit + z) : 0.0;
}
