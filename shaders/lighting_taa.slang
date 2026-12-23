// SPDX-License-Identifier: Apache-2.0
// M7 Halton-Jittered TAA / TAAU Resolve (salvaged from legacy SAGE M22 sage_r3d_taa.frag.s2l),
// Physical Camera Thin-Lens DoF & Velocity Motion Blur (M23), and ACEScg (AP1) Color Calibration.

struct LightingUniforms {
    float4 view_r[4];
    float4 proj_r[4];
    float4 vp_r[4];
    float4 inv_vp_r[4];
    float4 prev_vp_r[4];
    float4 csm_vp_r[3][4];
    float4 csm_splits;
    float4 cam_pos_time;
    float4 screen_params;
    float4 jitter_exposure; // xy=jitter_uv, z=exposure_scale, w=near_z
    float4 sun_dir_intensity;
    float4 probe_origin_pad;
    float4 probe_spacing_pad;
    float4 light_depth;
    float4 params0;
    float4 params1; // x=taa_blend, y=taa_sharpen, z=svgf_alpha, w=far_z
    uint4  flags0;
    uint4  flags1;
    uint4  flags2; // x=rt_gi, y=svgf, z=taa, w=acescg
    uint4  flags3; // x=debug_mode, y=dof, z=mblur, w=history_valid
    uint4  counts;
    float4 dof_params; // x=focus_dist, y=aperture_fstop, z=focal_mm, w=shutter
};

[[vk::binding(0, 0)]] ConstantBuffer<LightingUniforms> ubo;
[[vk::binding(1, 0)]] Texture2D<float4> lit_pre_taa;
[[vk::binding(2, 0)]] Texture2D<float4> prev_taa_hist;
[[vk::binding(3, 0)]] Texture2D<float4> gbuf_motion;
[[vk::binding(4, 0)]] Texture2D<float4> gbuf_world;
[[vk::binding(5, 0)]] SamplerState linear_sampler;
[[vk::binding(6, 0)]] RWTexture2D<float4> out_cur_taa_hist;
[[vk::binding(7, 0)]] RWTexture2D<float4> out_post_hdr;
[[vk::binding(8, 0)]] RWTexture2D<float4> out_prev_world;

float luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

float3 rgb_to_ycocg(float3 c) {
    return float3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b,
                  0.5 * c.r - 0.5 * c.b,
                 -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}

float3 ycocg_to_rgb(float3 c) {
    return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

// Reversible exposure-aware Reinhard tone domain for flicker-free HDR temporal filtering.
float3 tm(float3 c) { float e = max(ubo.jitter_exposure.z, 0.05); return c * (e / (1.0 + e * luma(c))); }
float3 itm(float3 c) { float e = max(ubo.jitter_exposure.z, 0.05); return c / (e * max(1.0 - luma(c), 1e-4)); }

float3 clip_aabb(float3 h, float3 mn, float3 mx) {
    float3 c = 0.5 * (mn + mx);
    float3 e = 0.5 * (mx - mn) + float3(1e-5, 1e-5, 1e-5);
    float3 v = h - c;
    float3 a = abs(v / e);
    float m = max(a.x, max(a.y, a.z));
    return (m <= 1.0) ? h : (c + v / m);
}

// 5-tap Catmull-Rom bicubic history fetch (eliminates bilinear TAA blur).
float3 history_catmull_rom(float2 uv) {
    float2 sz = ubo.screen_params.xy;
    float2 inv = ubo.screen_params.zw;
    float2 p = uv * sz;
    float2 c = floor(p - 0.5) + 0.5;
    float2 f = p - c;
    float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    float2 w3 = f * f * (-0.5 + 0.5 * f);
    float2 w12 = w1 + w2;
    float2 o12 = w2 / max(w12, float2(1e-5, 1e-5));
    float2 t0 = (c - 1.0) * inv;
    float2 t12 = (c + o12) * inv;
    float2 t3 = (c + 2.0) * inv;
    float3 acc = float3(0.0, 0.0, 0.0);
    float ws = 0.0, wt;
    wt = w12.x * w0.y;  acc += prev_taa_hist.SampleLevel(linear_sampler, float2(t12.x, t0.y), 0.0).rgb * wt;  ws += wt;
    wt = w0.x  * w12.y; acc += prev_taa_hist.SampleLevel(linear_sampler, float2(t0.x,  t12.y), 0.0).rgb * wt; ws += wt;
    wt = w12.x * w12.y; acc += prev_taa_hist.SampleLevel(linear_sampler, float2(t12.x, t12.y), 0.0).rgb * wt; ws += wt;
    wt = w3.x  * w12.y; acc += prev_taa_hist.SampleLevel(linear_sampler, float2(t3.x,  t12.y), 0.0).rgb * wt; ws += wt;
    wt = w12.x * w3.y;  acc += prev_taa_hist.SampleLevel(linear_sampler, float2(t12.x, t3.y), 0.0).rgb * wt;  ws += wt;
    return max(acc / max(ws, 1e-5), float3(0.0, 0.0, 0.0));
}

// ACEScg (AP1, D60) working color space round-trip calibration (keeps wide-gamut fire saturation crisp!).
float3 rec709_to_acescg(float3 c) {
    return float3(
        0.613097 * c.r + 0.339523 * c.g + 0.047379 * c.b,
        0.070194 * c.r + 0.916354 * c.g + 0.013452 * c.b,
        0.020616 * c.r + 0.109570 * c.g + 0.869815 * c.b);
}
float3 acescg_to_rec709(float3 c) {
    return float3(
         1.704859 * c.r - 0.621716 * c.g - 0.083299 * c.b,
        -0.130077 * c.r + 1.140736 * c.g - 0.010560 * c.b,
        -0.023964 * c.r - 0.128976 * c.g + 1.153014 * c.b);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void taa_resolve_main(uint3 tid : SV_DispatchThreadID) {
    uint w = (uint)ubo.screen_params.x;
    uint h = (uint)ubo.screen_params.y;
    if (tid.x >= w || tid.y >= h) return;

    float4 w_data = gbuf_world.Load(int3(tid.xy, 0));
    out_prev_world[tid.xy] = w_data;

    float4 cur_raw = lit_pre_taa.Load(int3(tid.xy, 0));
    float3 resolved = max(cur_raw.rgb, float3(0.0, 0.0, 0.0));
    float2 uv = (float2(tid.xy) + 0.5) * ubo.screen_params.zw;

    // 1. Halton-Jittered TAA / TAAU with YCoCg Variance Clipping & Catmull-Rom History
    if (ubo.flags2.z != 0u && ubo.flags3.w != 0u && ubo.flags3.x == 0u) {
        float3 m1 = float3(0.0, 0.0, 0.0);
        float3 m2 = float3(0.0, 0.0, 0.0);
        float3 n_avg = float3(0.0, 0.0, 0.0);
        static const int2 offs[5] = { int2(0, 0), int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1) };
        [unroll]
        for (int k = 0; k < 5; ++k) {
            int2 q = clamp(int2(tid.xy) + offs[k], int2(0, 0), int2(w - 1u, h - 1u));
            float3 s = tm(max(lit_pre_taa.Load(int3(q, 0)).rgb, float3(0.0, 0.0, 0.0)));
            float3 y = rgb_to_ycocg(s);
            m1 += y; m2 += y * y;
            if (k > 0) n_avg += s;
        }
        m1 *= 0.2; m2 *= 0.2; n_avg *= 0.25;
        float3 sigma = sqrt(max(m2 - m1 * m1, float3(0.0, 0.0, 0.0)));
        float3 y_min = m1 - sigma * 1.15;
        float3 y_max = m1 + sigma * 1.15;

        float4 mot = gbuf_motion.Load(int3(tid.xy, 0));
        float2 prev_uv = uv + mot.xy;
        if (prev_uv.x >= 0.0 && prev_uv.x <= 1.0 && prev_uv.y >= 0.0 && prev_uv.y <= 1.0) {
            float3 cur_tm = tm(resolved);
            float3 hist_tm = tm(history_catmull_rom(prev_uv));
            float3 clipped = ycocg_to_rgb(clip_aabb(rgb_to_ycocg(hist_tm), y_min, y_max));
            float speed = length(mot.xy * ubo.screen_params.xy);
            float alpha = clamp(ubo.params1.x + saturate(speed * 0.04) * 0.35, 0.05, 0.65);
            float3 blended = lerp(clipped, cur_tm, alpha);
            // Neighborhood-limited unsharp mask
            float sharp = ubo.params1.y;
            if (sharp > 1e-3) {
                float3 detail = blended - n_avg;
                blended = saturate(blended + detail * (sharp * 0.6));
            }
            resolved = max(itm(blended), float3(0.0, 0.0, 0.0));
        }
    }

    // Store clean pre-DoF/MB HDR into TAA history buffer
    out_cur_taa_hist[tid.xy] = float4(resolved, w_data.w);

    // 2. Optional Physical Camera Thin-Lens Depth of Field (salvaged from legacy SAGE M23)
    if (ubo.flags3.y != 0u && ubo.dof_params.y > 0.5 && w_data.w > 0.05 && ubo.flags3.x == 0u) {
        float focus = ubo.dof_params.x;
        float coc = clamp(abs(w_data.w - focus) / max(w_data.w * ubo.dof_params.y, 1.0) * 14.0, 0.0, 6.0);
        if (coc > 0.4) {
            float3 acc = resolved;
            float wsum = 1.0;
            [unroll]
            for (int k = 0; k < 6; ++k) {
                float a = float(k) * 1.04719755;
                float2 off = float2(cos(a), sin(a)) * coc * ubo.screen_params.zw;
                acc += lit_pre_taa.SampleLevel(linear_sampler, saturate(uv + off), 0.0).rgb;
                wsum += 1.0;
            }
            resolved = acc / wsum;
        }
    }

    // 3. Optional Per-Pixel Velocity Motion Blur (M23)
    if (ubo.flags3.z != 0u && ubo.flags3.x == 0u) {
        float2 mv = gbuf_motion.Load(int3(tid.xy, 0)).xy * ubo.dof_params.w;
        if (length(mv * ubo.screen_params.xy) > 1.2) {
            float3 acc = resolved;
            [unroll]
            for (int k = 1; k <= 3; ++k) {
                float t = (float(k) / 3.0 - 0.5);
                acc += lit_pre_taa.SampleLevel(linear_sampler, saturate(uv + mv * t), 0.0).rgb;
            }
            resolved = acc * 0.25;
        }
    }

    // 4. ACEScg (AP1) Working Color Space Soft Gamut Compression (preserves fiery orange-gold highlights!)
    if (ubo.flags2.w != 0u && ubo.flags3.x == 0u) {
        float3 ap1 = max(rec709_to_acescg(resolved), float3(0.0, 0.0, 0.0));
        // Gentle ACEScg reference gamut rolloff for extreme fire/sun radiance before display tonemap
        float peak = max(ap1.r, max(ap1.g, ap1.b));
        if (peak > 4.0) {
            float desat = saturate((peak - 4.0) / (peak + 12.0)) * 0.18;
            float avg = dot(ap1, float3(0.272229, 0.674082, 0.053689));
            ap1 = lerp(ap1, float3(avg, avg, avg), desat);
        }
        resolved = max(acescg_to_rec709(ap1), float3(0.0, 0.0, 0.0));
    }

    out_post_hdr[tid.xy] = float4(resolved, 1.0);
}
