// SPDX-License-Identifier: Apache-2.0
// M7 Lobe-Demodulated SVGF Spatiotemporal + 3-Pass À-Trous Wavelet Denoiser (salvaged from legacy SAGE M8.5/M18),
// Albedo/BRDF Re-Modulation, M4 Hillaire Sky + 3D Aerial Perspective & PBR Range Validator Overlays.

#ifdef SAGE2_WORLD
#define SAGE2_WORLD_SET
#include "world_common.slangh"
#endif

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
    float4 jitter_exposure;
    float4 sun_dir_intensity;
    float4 probe_origin_pad;
    float4 probe_spacing_pad;
    float4 light_depth;
    float4 params0;
    float4 params1;
    uint4  flags0;
    uint4  flags1;
    uint4  flags2; // x=rt_gi, y=svgf, z=taa, w=acescg
    uint4  flags3; // x=debug_mode, y=dof, z=mblur, w=history_valid
    uint4  counts;
    float4 dof_params;
};

struct GpuLightClusterHeader {
    uint offset;
    uint count;
};

static const float kPi = 3.14159265359;

#ifndef STAGE_ATROUS
// =========================================================================
// Pass 1: SVGF Temporal Accumulation & Variance Moments (Set 0)
// =========================================================================
[[vk::binding(0, 0)]]  ConstantBuffer<LightingUniforms> ubo;
[[vk::binding(1, 0)]]  Texture2D<float4> raw_diff;
[[vk::binding(2, 0)]]  Texture2D<float4> raw_spec;
[[vk::binding(3, 0)]]  Texture2D<float4> gbuf_normal;
[[vk::binding(4, 0)]]  Texture2D<float4> gbuf_world;
[[vk::binding(5, 0)]]  Texture2D<float4> gbuf_motion;
[[vk::binding(6, 0)]]  Texture2D<float4> prev_normal;
[[vk::binding(7, 0)]]  Texture2D<float4> prev_world;
[[vk::binding(8, 0)]]  Texture2D<float4> prev_hist_diff;
[[vk::binding(9, 0)]]  Texture2D<float4> prev_hist_spec;
[[vk::binding(10, 0)]] Texture2D<float4> prev_hist_moments;
[[vk::binding(11, 0)]] RWTexture2D<float4> out_hist_diff;
[[vk::binding(12, 0)]] RWTexture2D<float4> out_hist_spec;
[[vk::binding(13, 0)]] RWTexture2D<float4> out_hist_moments; // (m1, m2, var, hist_len)

float luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

[shader("compute")]
[numthreads(8, 8, 1)]
void svgf_temporal_main(uint3 tid : SV_DispatchThreadID) {
    uint w = (uint)ubo.screen_params.x;
    uint h = (uint)ubo.screen_params.y;
    if (tid.x >= w || tid.y >= h) return;

    float4 rd = raw_diff.Load(int3(tid.xy, 0));
    float4 rs = raw_spec.Load(int3(tid.xy, 0));
    float4 wn = gbuf_normal.Load(int3(tid.xy, 0));
    float4 ww = gbuf_world.Load(int3(tid.xy, 0));
    float4 wm = gbuf_motion.Load(int3(tid.xy, 0));

    float l_cur = luma(rd.rgb + rs.rgb);
    if (ww.w <= 0.001 || ubo.flags2.y == 0u || ubo.flags3.w == 0u || ubo.flags3.x != 0u) {
        out_hist_diff[tid.xy] = rd;
        out_hist_spec[tid.xy] = rs;
        out_hist_moments[tid.xy] = float4(l_cur, l_cur * l_cur, 0.25, 1.0);
        return;
    }

    float2 cur_uv = (float2(tid.xy) + 0.5) * ubo.screen_params.zw;
    float2 prev_uv = cur_uv + wm.xy;
    bool valid = (prev_uv.x >= 0.0 && prev_uv.x < 1.0 && prev_uv.y >= 0.0 && prev_uv.y < 1.0);
    int2 ppx = clamp(int2(floor(prev_uv * ubo.screen_params.xy)), int2(0, 0), int2(w - 1u, h - 1u));

    if (valid) {
        float4 pw = prev_world.Load(int3(ppx, 0));
        float4 pn = prev_normal.Load(int3(ppx, 0));
#ifdef SAGE2_WORLD
        pw.xyz -= ws.delta_aerial.xyz; // history was stored relative to last frame's origin
#endif
        float dist_err = length(ww.xyz - pw.xyz);
        float n_dot = dot(normalize(wn.xyz), normalize(pn.xyz));
        if (pw.w <= 0.001 || dist_err > max(0.25, ww.w * 0.04) || n_dot < 0.85) valid = false;
    }

    if (!valid) {
        out_hist_diff[tid.xy] = rd;
        out_hist_spec[tid.xy] = rs;
        out_hist_moments[tid.xy] = float4(l_cur, l_cur * l_cur, 0.5, 1.0);
        return;
    }

    float4 hd = prev_hist_diff.Load(int3(ppx, 0));
    float4 hs = prev_hist_spec.Load(int3(ppx, 0));
    float4 hm = prev_hist_moments.Load(int3(ppx, 0));
    float hlen = min(hm.w + 1.0, 24.0);
    float alpha = max(ubo.params1.z, 1.0 / hlen);

    float3 out_d = lerp(hd.rgb, rd.rgb, alpha);
    bool water = dot(wn.xyz, wn.xyz) < 0.5; // its waves move on, so what was reflected here a moment ago is wrong now
    float3 out_s = lerp(hs.rgb, rs.rgb, max(alpha, water ? 0.6 : 0.22)); // Specular reacts faster to reduce reflection lag
    float m1 = lerp(hm.x, l_cur, alpha);
    float m2 = lerp(hm.y, l_cur * l_cur, alpha);
    float var = max(0.0, m2 - m1 * m1);

    out_hist_diff[tid.xy] = float4(out_d, rd.a);
    out_hist_spec[tid.xy] = float4(out_s, rs.a);
    out_hist_moments[tid.xy] = float4(m1, m2, var, hlen);
}

#else
// =========================================================================
// Pass 2: SVGF 3-Pass À-Trous Edge-Stopping Wavelet + Recombine & Debug Views
// =========================================================================
float luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
[[vk::binding(0, 0)]]  ConstantBuffer<LightingUniforms> ubo;
struct AtrousPush {
    uint step_size;
    uint is_final;
    uint pad0;
    uint pad1;
};
[[vk::push_constant]] ConstantBuffer<AtrousPush> apush;

[[vk::binding(1, 0)]]  Texture2D<float4> a_in_diff;
[[vk::binding(2, 0)]]  Texture2D<float4> a_in_spec;
[[vk::binding(3, 0)]]  Texture2D<float4> a_moments;
[[vk::binding(4, 0)]]  Texture2D<float4> a_gbuf_albedo;
[[vk::binding(5, 0)]]  Texture2D<float4> a_gbuf_normal;
[[vk::binding(6, 0)]]  Texture2D<float4> a_gbuf_world;
[[vk::binding(7, 0)]]  Texture2D<float4> a_gbuf_motion;
[[vk::binding(8, 0)]]  StructuredBuffer<GpuLightClusterHeader> a_light_headers;
[[vk::binding(9, 0)]]  Texture2D<float4> a_atmo_sky;
[[vk::binding(10, 0)]] Texture3D<float4> a_atmo_aerial;
[[vk::binding(11, 0)]] SamplerState a_sampler;
[[vk::binding(12, 0)]] RWTexture2D<float4> a_out_diff;
[[vk::binding(13, 0)]] RWTexture2D<float4> a_out_spec;
[[vk::binding(14, 0)]] RWTexture2D<float4> a_out_lit;
[[vk::binding(15, 0)]] RWTexture2D<float4> a_out_prev_normal;

float3 sample_sky_a(float3 dir) {
    float u = 0.5 + atan2(dir.z, dir.x) / (2.0 * kPi);
    float v = 0.5 - asin(clamp(dir.y, -1.0, 1.0)) / kPi;
    float3 sky = a_atmo_sky.SampleLevel(a_sampler, float2(u, saturate(v)), 0.0).rgb;
    if (dot(sky, sky) < 1e-6) {
        float t = saturate(dir.y * 0.5 + 0.5);
        sky = lerp(float3(0.28, 0.34, 0.48), float3(0.05, 0.11, 0.28), pow(t, 0.6));
    }
    return sky;
}

#ifdef SAGE2_WORLD
static const float kFogReach = 20000.0; // sky rays end here; the farthest terrain is nearer
float fog_column(float h) { return h <= 0.0 ? h : (1.0 - exp(-h * ws.fog.y)) / ws.fog.y; }
float fog_depth(float height, float dir_y, float distance) { // height_fog_depth() in atmosphere.hpp
    float a = height - ws.fog.z, b = a + dir_y * distance;
    float mean = abs(b - a) * ws.fog.y > 0.05 ? (fog_column(b) - fog_column(a)) / (b - a) : exp(-max(0.5 * (a + b), 0.0) * ws.fog.y);
    return ws.fog.x * distance * mean;
}
// Haze takes the colour of the sky at the horizon behind it, so distance and sky meet without a seam.
float3 apply_height_fog(float3 color, float3 dir, float from, float distance) {
    if (ws.fog.x <= 0.0 || distance <= from) return color;
    // Of the clear sky: single clouds at the horizon would leave streaks.
    float3 behind = cloud_grey(sample_sky_a(normalize(float3(dir.x, max(dir.y, 0.0) + 0.03, dir.z))), ws.cloud_shadow.w);
    float toward = saturate(dot(dir, normalize(ubo.sun_dir_intensity.xyz)));
    float3 lit = min(behind, 6.0) + ws.sun_color.rgb * (0.02 * ws.cloud_layer.z) * pow(toward, 8.0);
    float t = exp(-fog_depth(ubo.cam_pos_time.y + dir.y * from, dir.y, distance - from));
    return color * t + lit * (1.0 - t);
}
// Below the surface everything drowns in the colour of the water.
float3 apply_water(float3 color, float3 dir, float distance) {
    float3 eye = ubo.cam_pos_time.xyz;
    if (sea.shore_size.w == 0u || eye.y > ws.sea.x + sea.shore.w || eye.y > ws.sea.x + sea_height(eye.xz, sea_local(eye.xz), 0.05)) return color;
    float3 left = exp(-float3(0.300, 0.070, 0.052) * distance), sun = normalize(ubo.sun_dir_intensity.xyz);
    float down = max(ws.sea.x - eye.y, 0.0);
    float3 light = (ws.sun_color.rgb * max(sun.y, 0.0) * ws.cloud_layer.z + 1.2) * float3(0.010, 0.070, 0.085) * (0.6 + 0.4 * dir.y) * exp(-float3(0.300, 0.070, 0.052) * down);
    return color * left + light * (1.0 - left);
}
// The volume near the camera, plain haze from its far end on.
float3 apply_fog(float3 color, float3 dir, float2 uv, float distance) {
    if (ws.fog_volume.w < 0.5) return apply_height_fog(color, dir, 0.0, distance);
    float along = max(dot(dir, -ubo.view_r[2].xyz), 0.05);
    color = apply_height_fog(color, dir, ws.fog_volume.y / along, distance);
    FogDepth d; d.begin = ws.fog_volume.x; d.end = ws.fog_volume.y; d.ratio = ws.fog_volume.z;
    float4 between = fog_between(fog_sums, a_sampler, d, uv, distance * along);
    return color * (1.0 - between.a) + between.rgb;
}
#endif

[shader("compute")]
[numthreads(8, 8, 1)]
void svgf_atrous_main(uint3 tid : SV_DispatchThreadID) {
    uint w = (uint)ubo.screen_params.x;
    uint h = (uint)ubo.screen_params.y;
    if (tid.x >= w || tid.y >= h) return;

    float4 c_diff = a_in_diff.Load(int3(tid.xy, 0));
    float4 c_spec = a_in_spec.Load(int3(tid.xy, 0));
    float4 c_mom  = a_moments.Load(int3(tid.xy, 0));
    float4 c_alb  = a_gbuf_albedo.Load(int3(tid.xy, 0));
    float4 c_nrm  = a_gbuf_normal.Load(int3(tid.xy, 0));
    float4 c_wld  = a_gbuf_world.Load(int3(tid.xy, 0));
    float4 c_mot  = a_gbuf_motion.Load(int3(tid.xy, 0));

    if (apush.is_final != 0u) {
        a_out_prev_normal[tid.xy] = c_nrm;
    }

    float3 f_diff = c_diff.rgb;
    float3 f_spec = c_spec.rgb;

    // 3x3 À-Trous edge-stopping wavelet (normal phi=32, depth phi=1.5, variance-guided luma phi=2.5)
    if (c_wld.w > 0.001 && ubo.flags2.y != 0u && ubo.flags3.x == 0u) {
        static const float kW[3] = { 1.0, 2.0 / 3.0, 1.0 / 6.0 };
        float3 n0 = normalize(c_nrm.xyz);
        float z0 = c_wld.w;
        float l0 = luma(c_diff.rgb);
        float sig = sqrt(max(c_mom.z, 1e-4)) * 2.5 + 0.08;
        int step = (int)apush.step_size;

        float3 acc_d = c_diff.rgb;
        float3 acc_s = c_spec.rgb;
        float ws_d = 1.0;
        float ws_s = 1.0;

        [unroll]
        for (int dy = -1; dy <= 1; ++dy) {
            [unroll]
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0) continue;
                int2 q = clamp(int2(tid.xy) + int2(dx, dy) * step, int2(0, 0), int2(w - 1u, h - 1u));
                float4 qw = a_gbuf_world.Load(int3(q, 0));
                if (qw.w <= 0.001) continue;
                float4 qn = a_gbuf_normal.Load(int3(q, 0));
                float4 qd = a_in_diff.Load(int3(q, 0));
                float4 qs = a_in_spec.Load(int3(q, 0));

                float kw = kW[abs(dx)] * kW[abs(dy)];
                float wn = pow(max(dot(n0, normalize(qn.xyz)), 0.0), 32.0);
                float wz = exp(-abs(z0 - qw.w) / max(0.15 * z0, 0.25) * 1.5);
                float wl = exp(-abs(l0 - luma(qd.rgb)) / sig);
                float wd = kw * wn * wz * wl;
                float ws = kw * (c_alb.a < -0.1 && c_alb.a > -0.5 ? pow(wn, 24.0) : wn) * wz * exp(-abs(c_nrm.w - qn.w) * 12.0); // reflections in water follow every ripple
                acc_d += qd.rgb * wd; ws_d += wd;
                acc_s += qs.rgb * ws; ws_s += ws;
            }
        }
        f_diff = acc_d / max(ws_d, 1e-4);
        f_spec = acc_s / max(ws_s, 1e-4);
    }

    a_out_diff[tid.xy] = float4(f_diff, c_diff.a);
    a_out_spec[tid.xy] = float4(f_spec, c_spec.a);

    if (apush.is_final == 0u) return;

    // Final Recombine: Albedo re-modulation + M4 Hillaire Sky + 3D Aerial Perspective + Debug/Validator Overlays!
    float2 uv = (float2(tid.xy) + 0.5) * ubo.screen_params.zw;
    uint dbg = ubo.flags3.x;

    if (c_wld.w <= 0.001) {
        float3 ray_d = normalize(c_nrm.xyz);
        float3 sky = sample_sky_a(ray_d);
        float sun_cos = dot(ray_d, normalize(ubo.sun_dir_intensity.xyz));
#ifdef SAGE2_WORLD
        sky = min(sky, 12.0) + ws.sun_color.rgb * (smoothstep(0.99992, 0.99996, sun_cos) * 6.0 + pow(saturate(sun_cos), 1400.0) * 0.35);
        if (ws.cloud_layer.w > 0.5) { float4 c = cloud_view.SampleLevel(a_sampler, uv, 0.0); sky = sky * c.a + c.rgb; }
#else
        if (sun_cos > 0.9994) sky += float3(1.0, 0.78, 0.45) * 16.0;
#endif
#ifdef SAGE2_WORLD
        sky = apply_water(apply_fog(sky, ray_d, uv, kFogReach), ray_d, kFogReach);
#endif
        if (dbg == 5u) sky = float3(0.05, 0.05, 0.08);
        a_out_lit[tid.xy] = float4(sky, 0.0);
        return;
    }

    float3 out_col;
    if (dbg == 0u) {
        // Re-modulate denoised diffuse irradiance by crisp full-res G-Buffer albedo + add denoised specular!
        out_col = f_diff * c_alb.rgb + f_spec;
#ifdef SAGE2_WORLD
        out_col += c_alb.rgb * kFlame * (max(-c_mot.w, 0.0) * ubo.params0.y); // with the strength of all fire
#endif
        // Apply M4 Hillaire 3D Aerial Perspective!
#ifdef SAGE2_WORLD
        float range_t = length(c_wld.xyz - ubo.cam_pos_time.xyz) / ws.delta_aerial.w;
        float4 aerial = a_atmo_aerial.SampleLevel(a_sampler, float3(uv, saturate(range_t)), 0.0);
        aerial = lerp(float4(0.0, 0.0, 0.0, 1.0), aerial, saturate(range_t * 64.0)); // froxel 0 is not zero distance
        out_col = out_col * aerial.a + cloud_grey(aerial.rgb, ws.cloud_shadow.w);
        float3 to_surface = c_wld.xyz - ubo.cam_pos_time.xyz;
        float4 over = clouds_before(ubo.cam_pos_time.xyz, c_wld.xyz, uv, a_sampler);
        out_col = apply_fog(out_col * over.a + over.rgb, normalize(to_surface), uv, length(to_surface));
        out_col = apply_water(out_col, normalize(to_surface), length(to_surface));
#else
        float slice_z = saturate(c_wld.w / 96.0);
        float4 aerial = a_atmo_aerial.SampleLevel(a_sampler, float3(uv, slice_z), 0.0);
        if (aerial.a > 0.001) {
            out_col = out_col * aerial.a + aerial.rgb * 0.28;
        }
#endif
    } else if (dbg == 1u || dbg == 2u || dbg == 3u) {
        out_col = f_diff;
    } else if (dbg == 4u) {
        out_col = f_spec;
    } else if (dbg == 5u) {
        // 2D Screen-space motion vector visualization
        float2 mv = c_mot.xy * 40.0;
        out_col = float3(abs(mv.x), abs(mv.y), saturate(length(mv) * 0.5));
    } else if (dbg == 6u) {
        // PBR Albedo & Roughness Range Validator (Green=valid physical PBR, Blue=too dark <0.03, Red=too bright >0.85, Yellow=roughness OOR)
        float max_c = max(c_alb.r, max(c_alb.g, c_alb.b));
        float min_c = min(c_alb.r, min(c_alb.g, c_alb.b));
        bool dielectric = (c_alb.a < 0.5);
        if (dielectric && max_c > 0.85) out_col = float3(0.98, 0.14, 0.12);
        else if (dielectric && min_c < (c_alb.a < -0.5 ? 0.004 : 0.025)) /* leaves carry the shade of their crown */ out_col = float3(0.14, 0.32, 0.98);
        else if (c_nrm.w < 0.04 || c_nrm.w > 0.99) out_col = float3(0.98, 0.85, 0.12);
        else out_col = float3(0.14, 0.82, 0.34);
    } else if (dbg == 7u) {
        // 16x9x24 Clustered Many-Light Heatmap
        uint cx = min(15u, (uint)(saturate(uv.x) * 16.0));
        uint cy = min(8u,  (uint)(saturate(uv.y) * 9.0));
        float zf = (log(max(c_wld.w, ubo.light_depth.x)) - ubo.light_depth.w) * ubo.light_depth.z;
        uint cz = min(23u, (uint)max(0.0, zf));
        uint cnt = a_light_headers[(cz * 9u + cy) * 16u + cx].count;
        float t = saturate(float(cnt) / 8.0);
        out_col = lerp(float3(0.08, 0.16, 0.38), lerp(float3(0.15, 0.85, 0.35), float3(1.0, 0.22, 0.08), t), saturate(t * 2.0));
    } else {
        // SVGF Variance Heatmap
        float v = saturate(sqrt(max(c_mom.z, 0.0)) * 2.5);
        out_col = lerp(float3(0.08, 0.22, 0.45), float3(1.0, 0.32, 0.08), v);
    }

    a_out_lit[tid.xy] = float4(max(out_col, float3(0.0, 0.0, 0.0)), c_wld.w);
}
#endif
