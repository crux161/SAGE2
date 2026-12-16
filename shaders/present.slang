// SPDX-License-Identifier: Apache-2.0
// Fullscreen HDR -> Filmic Tonemapping (AgX / ACES / Reinhard / Linear) present pass.
// Uses VK_KHR_dynamic_rendering and samples the compute path tracer's RGBA32F target.

struct PresentPush {
    float exposure_ev;
    uint tonemap_mode;
    uint debug_mode;
    uint apply_srgb;
};

[[vk::push_constant]] ConstantBuffer<PresentPush> push;
[[vk::binding(0, 0)]] Texture2D<float4> hdr_image;
[[vk::binding(1, 0)]] SamplerState linear_sampler;

struct VsOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

[shader("vertex")]
VsOut vertex_main(uint vid : SV_VertexID) {
    VsOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.uv = uv;
    o.pos = float4(uv * 2.0 - 1.0, 0.5, 1.0);
    return o;
}

float3 tonemap_agx(float3 x) {
    x = max(x, float3(0.0, 0.0, 0.0));
    float3 v = float3(
        0.842479062253094 * x.x + 0.0784335999999992 * x.y + 0.0792237451477643 * x.z,
        0.0423282422610123 * x.x + 0.878468636469772 * x.y + 0.0791661274605434 * x.z,
        0.0423756549057051 * x.x + 0.0784336 * x.y + 0.879142973793104 * x.z
    );
    const float min_ev = -12.47393;
    const float max_ev = 4.026069;
    float3 lv = saturate((log2(max(v, float3(1e-10, 1e-10, 1e-10))) - min_ev) / (max_ev - min_ev));
    float3 lv2 = lv * lv;
    float3 lv4 = lv2 * lv2;
    float3 sig = 15.5 * lv4 * lv2 - 40.14 * lv4 * lv + 31.96 * lv4 - 6.868 * lv2 * lv + 0.4298 * lv2 + 0.1191 * lv - 0.00232;
    float3 out_c = float3(
        1.19687900512017 * sig.x - 0.0980208811401368 * sig.y - 0.0990297440797205 * sig.z,
        -0.0528968517574562 * sig.x + 1.15190312990417 * sig.y - 0.0989611768448433 * sig.z,
        -0.0529716355144438 * sig.x - 0.0980434501171241 * sig.y + 1.15107367264116 * sig.z
    );
    // AgX sigmoid produces display-encoded sRGB; linearize so sRGB swapchains encode once.
    float3 srgb_out = saturate(out_c);
    return pow(max(srgb_out, float3(1e-6, 1e-6, 1e-6)), float3(2.2, 2.2, 2.2));
}

float3 tonemap_aces(float3 x) {
    x = max(x, float3(0.0, 0.0, 0.0));
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float3 tonemap_reinhard(float3 x) {
    x = max(x, float3(0.0, 0.0, 0.0));
    return x / (1.0 + x);
}

float3 linear_to_srgb(float3 c) {
    c = saturate(c);
    float3 lo = c * 12.92;
    float3 hi = 1.055 * pow(max(c, float3(1e-6, 1e-6, 1e-6)), float3(1.0 / 2.4, 1.0 / 2.4, 1.0 / 2.4)) - 0.055;
    return select(c <= 0.0031308, lo, hi);
}

[shader("fragment")]
float4 fragment_main(VsOut input) : SV_Target0 {
    float3 color = hdr_image.SampleLevel(linear_sampler, input.uv, 0.0).rgb;
    if (push.debug_mode == 0u) {
        color *= exp2(push.exposure_ev);
        if (push.tonemap_mode == 0u) color = tonemap_agx(color);
        else if (push.tonemap_mode == 1u) color = tonemap_aces(color);
        else if (push.tonemap_mode == 2u) color = tonemap_reinhard(color);
        else color = saturate(color);
    } else {
        color = saturate(color);
    }
    if (push.apply_srgb != 0u) color = linear_to_srgb(color);
    return float4(color, 1.0);
}
