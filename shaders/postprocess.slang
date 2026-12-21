// SPDX-License-Identifier: Apache-2.0
// M1 Look-Dev Post-Processing Compute Pass (Slang -> SPIR-V 1.5 / Vulkan 1.3+):
//   1. Edge-preserving À-Trous spatial denoiser (adapted from legacy SAGE
//      sage_denoise.c) for clean, temporally stable moving-camera frames.
//   2. Physically-plausible HDR bloom glow around emissive & bright highlights.
//   3. Auto-exposure key-luminance compensation (smoothly clamped).

struct PostParams {
    uint width;
    uint height;
    uint debug_mode;
    uint accumulated_frames;
    float bloom_intensity;
    float bloom_threshold;
    uint denoise_enabled;
    uint auto_exposure;
    uint aerial_enabled;
    float aerial_strength;
    float aerial_max_distance_m;
    uint pad0;
};

[[vk::binding(0, 0)]] Texture2D<float4> src_hdr;
[[vk::binding(1, 0)]] Texture2D<float4> src_gbuf;
[[vk::binding(2, 0)]] RWTexture2D<float4> dst_hdr;
[[vk::binding(3, 0)]] ConstantBuffer<PostParams> post;
[[vk::binding(4, 0)]] Texture3D<float4> aerial_lut;
[[vk::binding(5, 0)]] SamplerState aerial_sampler;

float luma(float3 c) {
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}

float3 bright_pass(float3 c, float threshold) {
    float l = luma(c);
    float soft = max(l - threshold, 0.0);
    float knee = soft / max(l, 1e-4);
    return c * knee;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void compute_main(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= post.width || tid.y >= post.height) return;
    int2 p = int2(tid.xy);
    int2 max_p = int2(int(post.width) - 1, int(post.height) - 1);

    float3 center = src_hdr.Load(int3(p, 0)).rgb;

    // Pass debug modes straight through without altering diagnostic colors.
    if (post.debug_mode != 0u) {
        dst_hdr[tid.xy] = float4(center, 1.0);
        return;
    }

    float3 color = center;

    // 1. Edge-preserving 5x5 À-Trous filter (weights from legacy SAGE sage_denoise.c).
    // Decays smoothly as accumulated_frames grows so converged stills stay ground-truth sharp.
    // Note: gbuf.w < 0 encodes pixels belonging to the selected entity (M3 silhouette outline).
    float4 g0 = src_gbuf.Load(int3(p, 0));
    float depth0 = abs(g0.w);
    if (post.denoise_enabled != 0u && depth0 > 0.0 && post.accumulated_frames < 24u) {
        float3 n0 = g0.xyz;
        float l0 = luma(center);
        const float kW[3] = { 1.0, 2.0 / 3.0, 1.0 / 6.0 };
        float denoise_strength = saturate(1.0 - float(post.accumulated_frames) / 24.0);
        int step = post.accumulated_frames < 4u ? 2 : 1;

        float3 sum = float3(0.0, 0.0, 0.0);
        float wsum = 0.0;
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                int2 q = clamp(p + int2(dx * step, dy * step), int2(0, 0), max_p);
                float4 gq = src_gbuf.Load(int3(q, 0));
                float depthq = abs(gq.w);
                if (depthq <= 0.0) continue;
                float3 cq = src_hdr.Load(int3(q, 0)).rgb;

                float kw = kW[abs(dx)] * kW[abs(dy)];
                float wn = pow(max(dot(n0, gq.xyz), 0.0), 64.0);
                float wd = exp(-abs(depth0 - depthq) / max(depth0 * 0.06, 0.01));
                float wl = exp(-abs(l0 - luma(cq)) / max(0.35 + l0 * 0.65, 0.15));
                float w = kw * wn * wd * wl;
                sum += cq * w;
                wsum += w;
            }
        }
        if (wsum > 1e-4) {
            color = lerp(center, sum / wsum, denoise_strength);
        }
    }

    // 1b. Hillaire 3D frustum aerial-perspective LUT compositing on primary geometry hits.
    if (post.aerial_enabled != 0u && post.aerial_strength > 1e-4 && depth0 > 0.0) {
        float2 uv = (float2(tid.xy) + 0.5) / float2(float(post.width), float(post.height));
        float depth_t = saturate(depth0 / max(post.aerial_max_distance_m, 1.0));
        float4 ap = aerial_lut.SampleLevel(aerial_sampler, float3(uv, depth_t), 0.0);
        float3 aerial_col = color * ap.a + ap.rgb;
        color = lerp(color, aerial_col, saturate(post.aerial_strength));
    }

    // 2. Wide multi-ring HDR bloom around emissive lights & bright specular peaks.
    if (post.bloom_intensity > 1e-4) {
        float3 bloom = float3(0.0, 0.0, 0.0);
        float bsum = 0.0;
        const int radii[3] = { 3, 7, 14 };
        const float rweights[3] = { 0.55, 0.30, 0.15 };
        const int2 dirs[8] = {
            int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1),
            int2(1, 1), int2(-1, 1), int2(1, -1), int2(-1, -1)
        };
        for (int r = 0; r < 3; ++r) {
            for (int d = 0; d < 8; ++d) {
                int2 q = clamp(p + dirs[d] * radii[r], int2(0, 0), max_p);
                float3 c = src_hdr.Load(int3(q, 0)).rgb;
                bloom += bright_pass(c, post.bloom_threshold) * rweights[r];
                bsum += rweights[r];
            }
        }
        color += (bloom / max(bsum, 1e-4)) * post.bloom_intensity;
    }

    // 3. Optional scene-wide auto-exposure via coarse 8x8 log-luminance grid.
    if (post.auto_exposure != 0u) {
        float log_sum = 0.0;
        for (int gy = 0; gy < 8; ++gy) {
            for (int gx = 0; gx < 8; ++gx) {
                int2 sp = int2(
                    int(((float(gx) + 0.5) / 8.0) * float(post.width)),
                    int(((float(gy) + 0.5) / 8.0) * float(post.height))
                );
                sp = clamp(sp, int2(0, 0), max_p);
                float lum = luma(src_hdr.Load(int3(sp, 0)).rgb);
                log_sum += log2(max(lum, 0.02));
            }
        }
        float avg_lum = exp2(log_sum / 64.0);
        float target_key = 0.32;
        float gain = clamp(target_key / max(avg_lum, 0.03), 0.25, 3.5);
        color *= gain;
    }

    // 4. M3 Selection Silhouette Outline (inspired by reference/anthrax-ai outline pass).
    // Pixels outside the selected entity (g0.w >= 0) adjacent to selected pixels (gq.w < 0)
    // receive a crisp amber-gold silhouette edge.
    if (g0.w >= 0.0) {
        float best_dist2 = 100.0;
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                if (dx == 0 && dy == 0) continue;
                int2 q = clamp(p + int2(dx, dy), int2(0, 0), max_p);
                if (src_gbuf.Load(int3(q, 0)).w < 0.0) {
                    best_dist2 = min(best_dist2, float(dx * dx + dy * dy));
                }
            }
        }
        if (best_dist2 <= 5.0) {
            float alpha = best_dist2 <= 2.0 ? 0.96 : 0.52;
            float3 outline_hdr = float3(2.8, 1.15, 0.10);
            color = lerp(color, outline_hdr, alpha);
        }
    }

    dst_hdr[tid.xy] = float4(color, 1.0);
}
