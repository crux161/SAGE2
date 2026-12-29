// SPDX-License-Identifier: Apache-2.0
// M7 Unified Toggleable Hybrid Lighting Pass (RT_OFF <-> RT_ON with zero reallocations!).
//   - Shared: 16x9x24 Clustered Many-Light Grid (fire braziers, pagoda lanterns, torches) + Sun Direct
//   - RT_OFF: GTAO + Hi-Z SSGI + Hi-Z SSR + DDGI L1 SH Probes with Chebyshev Octahedral Visibility
//   - RT_ON:  GPU SAH BVH Ray-Traced Soft Fire/Sun Shadows + RT Glossy Rain/Metal Reflections +
//             Multi-Bounce ReSTIR-style Indirect GI (outputting lobe-demodulated diffuse & specular for SVGF!)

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
    float4 params0; // x=rain_wetness, y=fire_scale, z=gi_intensity, w=ao_radius
    float4 params1; // x=taa_blend, y=taa_sharpen, z=svgf_alpha, w=far_z
    uint4  flags0;  // x=rt_enabled, y=shadows, z=gtao, w=ssgi
    uint4  flags1;  // x=ssr, y=ddgi, z=rt_shadows, w=rt_refl
    uint4  flags2;  // x=rt_gi, y=svgf, z=taa, w=acescg
    uint4  flags3;  // x=debug_mode, y=dof, z=mblur, w=history_valid
    uint4  counts;  // x=light_count, y=proxy_box_count, z=proxy_node_count, w=frame_index
    float4 dof_params;
};

struct GpuSceneLight {
    float4 pos_radius;
    float4 color_intensity;
    float4 dir_cone;
    uint4  kind_flags;
};

struct GpuLightClusterHeader {
    uint offset;
    uint count;
};

struct GpuProxyBox {
    float4 bmin_rough;
    float4 bmax_metal;
    float4 albedo_style;
    float4 emissive_pad;
};

struct GpuProxyBvhNode {
    float3 bmin;
    uint   left_or_first;
    float3 bmax;
    uint   count;
};

struct GpuDdgiProbeSh {
    float4 c0; // rgb=L00, w=sky_vis
    float4 c1; // rgb=L1y, w=valid
    float4 c2; // rgb=L1z
    float4 c3; // rgb=L1x
};

struct GpuDdgiDepthTexel {
    float mean;
    float mean_sq;
};

static const float kPi = 3.14159265359;
static const float kShE0 = 0.88622692545;
static const float kShE1 = 1.02332670787;

[[vk::binding(0, 0)]]  ConstantBuffer<LightingUniforms> ubo;
[[vk::binding(1, 0)]]  StructuredBuffer<GpuSceneLight> lights;
[[vk::binding(2, 0)]]  StructuredBuffer<GpuLightClusterHeader> light_headers;
[[vk::binding(3, 0)]]  StructuredBuffer<uint> light_indices;
[[vk::binding(4, 0)]]  StructuredBuffer<GpuProxyBox> proxy_boxes;
[[vk::binding(5, 0)]]  StructuredBuffer<GpuProxyBvhNode> proxy_nodes;
[[vk::binding(6, 0)]]  StructuredBuffer<GpuDdgiProbeSh> probe_sh;
[[vk::binding(7, 0)]]  StructuredBuffer<GpuDdgiDepthTexel> probe_depth;
[[vk::binding(8, 0)]]  Texture2D<float4> gbuf_albedo;
[[vk::binding(9, 0)]]  Texture2D<float4> gbuf_normal;
[[vk::binding(10, 0)]] Texture2D<float4> gbuf_world;
[[vk::binding(11, 0)]] Texture2D<float4> gbuf_motion;
[[vk::binding(12, 0)]] Texture2D<float> hiz_cur_tex;
[[vk::binding(13, 0)]] Texture2D<float4> atmo_sky_lut;
[[vk::binding(14, 0)]] Texture2D<float4> prev_taa_color;
[[vk::binding(15, 0)]] SamplerState linear_sampler;
[[vk::binding(16, 0)]] RWTexture2D<float4> out_raw_diff; // rgb=demodulated diffuse irradiance, a=shadow_or_ao_diag
[[vk::binding(17, 0)]] RWTexture2D<float4> out_raw_spec; // rgb=specular radiance, a=ao_factor

float4 mul_rows(float4 r[4], float4 v) {
    return float4(dot(r[0], v), dot(r[1], v), dot(r[2], v), dot(r[3], v));
}

uint pcg_hash(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float rand01(inout uint rng) {
    rng = pcg_hash(rng);
    return float(rng & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

void build_onb(float3 n, out float3 t, out float3 b) {
    float3 up = (abs(n.y) < 0.95) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    t = normalize(cross(up, n));
    b = cross(n, t);
}

float3 sample_sky(float3 dir) {
    float u = 0.5 + atan2(dir.z, dir.x) / (2.0 * kPi);
    float v = 0.5 - asin(clamp(dir.y, -1.0, 1.0)) / kPi;
    float3 sky = atmo_sky_lut.SampleLevel(linear_sampler, float2(u, saturate(v)), 0.0).rgb;
    if (dot(sky, sky) < 1e-6) {
        float t = saturate(dir.y * 0.5 + 0.5);
        sky = lerp(float3(0.28, 0.34, 0.48), float3(0.05, 0.11, 0.28), pow(t, 0.6));
    }
    return sky;
}

// =========================================================================
// GPU SAH BVH Ray Intersector (Active for RT-ON Shadows, Glossy Reflections & GI!)
// =========================================================================
bool hit_aabb(float3 ro, float3 inv_rd, float3 bmin, float3 bmax, float t_min, float t_max, out float t_near) {
    float3 t0 = (bmin - ro) * inv_rd;
    float3 t1 = (bmax - ro) * inv_rd;
    float3 mn = min(t0, t1);
    float3 mx = max(t0, t1);
    t_near = max(t_min, max(mn.x, max(mn.y, mn.z)));
    float t_far = min(t_max, min(mx.x, min(mx.y, mx.z)));
    return t_far >= t_near;
}

float3 box_normal(float3 p, float3 bmin, float3 bmax) {
    float3 c = 0.5 * (bmin + bmax);
    float3 h = max(0.5 * (bmax - bmin), float3(1e-4, 1e-4, 1e-4));
    float3 rel = p - c;
    float3 d = abs(rel / h);
    if (d.x >= d.y && d.x >= d.z) return float3(rel.x >= 0.0 ? 1.0 : -1.0, 0.0, 0.0);
    if (d.y >= d.z) return float3(0.0, rel.y >= 0.0 ? 1.0 : -1.0, 0.0);
    return float3(0.0, 0.0, rel.z >= 0.0 ? 1.0 : -1.0);
}

#ifdef SAGE2_WORLD
// World boxes are loose stand-ins: a pagoda's walls and a crown's leaves lie inside their own box,
// and every ray leaving them would start with a hit on it. Crown boxes are shrunk, so theirs reach further.
bool own_box(float3 ro, GpuProxyBox bx) {
    float3 mid = (bx.bmin_rough.xyz + bx.bmax_metal.xyz) * 0.5, half_size = (bx.bmax_metal.xyz - bx.bmin_rough.xyz) * 0.5;
    return all(abs(ro - mid) <= half_size * (bx.albedo_style.w > 15.5 ? 1.65 : 1.0) + 0.02);
}
#endif

bool bvh_occluded(float3 ro, float3 rd, float t_min, float t_max) {
    if (ubo.counts.z == 0u) return false;
    float3 inv_rd = float3(
        abs(rd.x) > 1e-6 ? 1.0 / rd.x : 1e6,
        abs(rd.y) > 1e-6 ? 1.0 / rd.y : 1e6,
        abs(rd.z) > 1e-6 ? 1.0 / rd.z : 1e6);
    uint stack[32];
    int sp = 0;
    stack[sp++] = 0u;
    while (sp > 0) {
        GpuProxyBvhNode n = proxy_nodes[stack[--sp]];
        float nt;
        if (!hit_aabb(ro, inv_rd, n.bmin, n.bmax, t_min, t_max, nt)) continue;
        if (n.count > 0u) {
            for (uint i = 0u; i < n.count; ++i) {
                GpuProxyBox bx = proxy_boxes[n.left_or_first + i];
                if (bx.emissive_pad.w > 0.5) continue; // Fire glow boxes don't cast shadows
#ifdef SAGE2_WORLD
                if (own_box(ro, bx)) continue;
#endif
                float bt;
                if (hit_aabb(ro, inv_rd, bx.bmin_rough.xyz, bx.bmax_metal.xyz, t_min, t_max, bt)) return true;
            }
        } else if (sp + 2 <= 32) {
            stack[sp++] = n.left_or_first;
            stack[sp++] = n.left_or_first + 1u;
        }
    }
    return false;
}

bool bvh_trace(float3 ro, float3 rd, float t_min, float t_max, out float out_t, out float3 out_n, out GpuProxyBox out_box) {
    out_t = t_max;
    out_n = float3(0.0, 1.0, 0.0);
    out_box = (GpuProxyBox)0;
    if (ubo.counts.z == 0u) return false;
    float3 inv_rd = float3(
        abs(rd.x) > 1e-6 ? 1.0 / rd.x : 1e6,
        abs(rd.y) > 1e-6 ? 1.0 / rd.y : 1e6,
        abs(rd.z) > 1e-6 ? 1.0 / rd.z : 1e6);
    uint stack[32];
    int sp = 0;
    stack[sp++] = 0u;
    bool hit = false;
    while (sp > 0) {
        GpuProxyBvhNode n = proxy_nodes[stack[--sp]];
        float nt;
        if (!hit_aabb(ro, inv_rd, n.bmin, n.bmax, t_min, out_t, nt)) continue;
        if (n.count > 0u) {
            for (uint i = 0u; i < n.count; ++i) {
                GpuProxyBox bx = proxy_boxes[n.left_or_first + i];
#ifdef SAGE2_WORLD
                if (own_box(ro, bx)) continue;
#endif
                float bt;
                if (hit_aabb(ro, inv_rd, bx.bmin_rough.xyz, bx.bmax_metal.xyz, t_min, out_t, bt)) {
                    out_t = bt;
                    out_n = box_normal(ro + rd * bt, bx.bmin_rough.xyz, bx.bmax_metal.xyz);
                    out_box = bx;
                    hit = true;
                }
            }
        } else if (sp + 2 <= 32) {
            stack[sp++] = n.left_or_first;
            stack[sp++] = n.left_or_first + 1u;
        }
    }
    return hit;
}

// =========================================================================
// DDGI L1 SH + Chebyshev Octahedral Visibility Sampling (Legacy SAGE M24)
// =========================================================================
float2 oct_encode_dir(float3 d) {
    float l1 = abs(d.x) + abs(d.y) + abs(d.z);
    if (l1 < 1e-6) return float2(0.5, 0.5);
    float2 o = d.xy / l1;
    if (d.z < 0.0) {
        float2 s = float2(o.x >= 0.0 ? 1.0 : -1.0, o.y >= 0.0 ? 1.0 : -1.0);
        o = (1.0 - abs(o.yx)) * s;
    }
    return o * 0.5 + 0.5;
}

float3 sample_ddgi_probes(float3 wp, float3 N) {
    float3 orig = ubo.probe_origin_pad.xyz;
    float3 sp = max(ubo.probe_spacing_pad.xyz, float3(0.1, 0.1, 0.1));
    float3 gp = (wp - orig) / sp;
    int3 base = clamp(int3(floor(gp)), int3(0, 0, 0), int3(10, 4, 10));
    float3 f = saturate(gp - float3(base));

    float3 acc = float3(0.0, 0.0, 0.0);
    float wsum = 0.0;
    [unroll]
    for (int dz = 0; dz <= 1; ++dz) {
        [unroll]
        for (int dy = 0; dy <= 1; ++dy) {
            [unroll]
            for (int dx = 0; dx <= 1; ++dx) {
                int3 idx = base + int3(dx, dy, dz);
                uint pid = (uint)((idx.z * 6 + idx.y) * 12 + idx.x);
                GpuDdgiProbeSh sh = probe_sh[pid];
                if (sh.c1.w < 0.5) continue;

                float3 ppos = orig + float3(idx) * sp;
                float3 diff = wp - ppos;
                float dist = length(diff);
                float3 dir_from_p = (dist > 1e-4) ? (diff / dist) : N;
                float wrap = max(0.05, 0.5 * (dot(N, -dir_from_p) + 1.0));

                float2 ouv = oct_encode_dir(dir_from_p);
                uint ox = min(7u, (uint)(ouv.x * 8.0));
                uint oy = min(7u, (uint)(ouv.y * 8.0));
                GpuDdgiDepthTexel dt = probe_depth[pid * 64u + oy * 8u + ox];
                float cheb = 1.0;
                if (dist > dt.mean) {
                    float var = max(0.01, dt.mean_sq - dt.mean * dt.mean);
                    float del = dist - dt.mean;
                    cheb = var / (var + del * del);
                    cheb = cheb * cheb * cheb;
                }

                float tw = (dx == 1 ? f.x : (1.0 - f.x)) * (dy == 1 ? f.y : (1.0 - f.y)) * (dz == 1 ? f.z : (1.0 - f.z));
                float w = max(1e-5, tw * wrap * wrap * cheb);
                float3 irr = max(float3(0.0, 0.0, 0.0),
                                 kShE0 * sh.c0.rgb + kShE1 * (sh.c1.rgb * N.y + sh.c2.rgb * N.z + sh.c3.rgb * N.x));
                acc += irr * w;
                wsum += w;
            }
        }
    }
    return (wsum > 1e-5) ? (acc / wsum) : sample_sky(N) * 0.25;
}

// =========================================================================
// RT-OFF Ground-Truth Ambient Occlusion (GTAO) + Hi-Z Screen-Space Reflections (SSR)
// =========================================================================
float eval_gtao(uint2 px, float3 wp, float3 N, float view_z, inout uint rng) {
    float radius_px = clamp((ubo.params0.w * ubo.screen_params.y * 0.45) / max(view_z, 0.5), 4.0, 28.0);
    float occ = 0.0;
    float base_ang = rand01(rng) * kPi;
    [unroll]
    for (int d = 0; d < 4; ++d) {
        float ang = base_ang + float(d) * (kPi * 0.25);
        float2 dir2 = float2(cos(ang), sin(ang));
        [unroll]
        for (int s = 1; s <= 2; ++s) {
            float frac_s = float(s) * 0.5;
            int2 spx = clamp(int2(px) + int2(dir2 * radius_px * frac_s), int2(0, 0), int2(ubo.screen_params.xy) - int2(1, 1));
            float4 sw = gbuf_world.Load(int3(spx, 0));
            if (sw.w > 0.01) {
                float3 v = sw.xyz - wp;
                float len2 = dot(v, v);
                if (len2 > 1e-4 && len2 < ubo.params0.w * ubo.params0.w * 2.5) {
                    float ndotv = dot(N, v * rsqrt(len2));
                    float fall = saturate(1.0 - len2 / (ubo.params0.w * ubo.params0.w * 2.5));
                    occ += saturate(ndotv - 0.08) * fall;
                }
            }
        }
    }
    return saturate(1.0 - occ * 0.22);
}

float3 eval_hiz_ssr(float3 wp, float3 R, float rough, out float out_conf) {
    out_conf = 0.0;
    float3 march_p = wp + R * 0.18;
    float step_len = 0.35;
    [unroll]
    for (int i = 0; i < 16; ++i) {
        march_p += R * step_len;
        step_len *= 1.18;
        float4 clip = mul_rows(ubo.vp_r, float4(march_p, 1.0));
        if (clip.w <= 0.05) break;
        float2 uv = (clip.xy / clip.w) * 0.5 + 0.5;
        if (uv.x < 0.01 || uv.x > 0.99 || uv.y < 0.01 || uv.y > 0.99) break;
        float ray_z = clip.z / clip.w;
        int2 hpx = clamp(int2(uv * ubo.screen_params.xy), int2(0, 0), int2(ubo.screen_params.xy) - int2(1, 1));
        float scene_z = hiz_cur_tex.Load(int3(hpx, 0));
#ifdef SAGE2_WORLD
        if (scene_z > 0.0 && ray_z <= scene_z && (scene_z - ray_z) < scene_z * 0.06 + 1e-6) {
#else
        if (scene_z > 0.0 && ray_z <= scene_z && (scene_z - ray_z) < 0.008) {
#endif
            float edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
            out_conf = saturate(edge * 8.0) * saturate(1.0 - rough * 1.4);
            return prev_taa_color.SampleLevel(linear_sampler, uv, 0.0).rgb;
        }
    }
    return float3(0.0, 0.0, 0.0);
}

// =========================================================================
// GGX Microfacet Specular Evaluation
// =========================================================================
void eval_ggx_lobe(float3 N, float3 V, float3 L, float rough, float3 F0, float metal,
                   out float3 kD_term, out float3 spec_term) {
    float3 H = normalize(V + L);
    float NdotL = max(dot(N, L), 0.0);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = max(dot(N, H), 0.0);
    float VdotH = max(dot(V, H), 0.0);
    float a = max(rough * rough, 0.012);
    float a2 = a * a;
    float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
    float D = a2 / (kPi * denom * denom + 1e-6);
    float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    float G = (NdotV / (NdotV * (1.0 - k) + k)) * (NdotL / (NdotL * (1.0 - k) + k));
    float3 F = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);
    spec_term = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    kD_term = (1.0 - F) * (1.0 - metal) / kPi;
}

// Shade a secondary ray hit point (for RT-ON glossy reflections & multi-bounce fire/sky GI!)
float3 shade_rt_hit(float3 hp, float3 hn, GpuProxyBox bx, float3 sun_dir, float3 sun_col) {
    float3 col = bx.emissive_pad.rgb;
    float3 alb = bx.albedo_style.rgb;
    float ndl = max(dot(hn, sun_dir), 0.0);
    if (ndl > 0.0 && !bvh_occluded(hp + hn * 0.06, sun_dir, 0.06, 60.0)) {
        col += (alb / kPi) * sun_col * ndl;
    }
    // Warm firelight illumination on reflected / bounced surfaces (makes pagoda & columns glow in rain puddles!)
    uint lcnt = min(ubo.counts.x, 36u);
    for (uint i = 0u; i < lcnt; ++i) {
        GpuSceneLight l = lights[i];
        float3 to_l = l.pos_radius.xyz - hp;
        float d2 = dot(to_l, to_l);
        float rm = l.pos_radius.w;
        if (d2 >= rm * rm) continue;
        float d = sqrt(max(d2, 0.04));
        float lndl = max(dot(hn, to_l / d), 0.0);
        if (lndl <= 0.0) continue;
        float fall = pow(saturate(1.0 - d / rm), 2.0);
        col += (alb / kPi) * l.color_intensity.rgb * (l.color_intensity.w * fall / (d2 + 1.0)) * lndl;
    }
    col += alb * sample_ddgi_probes(hp, hn) * 0.45;
    return col;
}

#ifdef SAGE2_WORLD
float3 world_sky(float3 d) {
    d = normalize(float3(d.x, max(d.y, 0.015), d.z));
    if (ws.cloud_layer.w < 0.5) return min(sample_sky(d), 6.0);
    return min(cloudy_sky.SampleLevel(linear_sampler, sky_place(d), 0.0).rgb, 6.0);
}
float3 world_dome(float3 d) { return ws.cloud_layer.w < 0.5 ? world_sky(d) : cloudy_dome.SampleLevel(linear_sampler, sky_place(normalize(float3(d.x, max(d.y, 0.015), d.z))), 0.0).rgb; }
// Sky dome irradiance plus one analytic ground bounce, for open country no probe grid could cover.
float3 sky_irradiance(float3 n, float3 sun_dir, float sunlit) { // sunlit = how much sun reaches the ground around
    float3 up = world_dome(float3(n.x, 0.9 + n.y, n.z)) * 0.40 + world_dome(float3(0.12, 1.0, 0.09)) * 0.22
              + world_dome(float3(n.x + 0.01, 0.22, n.z)) * 0.22 + world_dome(float3(-n.x, 0.22, -n.z + 0.01)) * 0.16;
    up *= kPi;
    float3 ground = float3(0.17, 0.165, 0.135) * (ws.sun_color.rgb * (max(sun_dir.y, 0.0) * sunlit) + up) * 0.75;
    return lerp(ground, up, 0.5 + 0.5 * n.y);
}
float csm_tap(uint c, float2 uv, float z) {
    float4 d = csm_map.GatherRed(csm_sampler, float3(uv, float(c)));
    float2 f = frac(uv * ws.csm.w - 0.5);
    float4 lit = float4(z >= d.x ? 1.0 : 0.0, z >= d.y ? 1.0 : 0.0, z >= d.z ? 1.0 : 0.0, z >= d.w ? 1.0 : 0.0);
    return lerp(lerp(lit.w, lit.z, f.x), lerp(lit.x, lit.y, f.x), f.y); // gather order: (0,1)(1,1)(1,0)(0,0)
}
// Raster cascades: identical in both RT modes, so the toggle never moves a shadow.
float csm_shadow(float3 wp, float3 n, float rot, out float weight) {
    weight = 0.0;
    float2 cs = float2(cos(rot), sin(rot));
    for (uint c = 0u; c < 3u; ++c) {
        float texel = c == 0u ? ws.csm.x : c == 1u ? ws.csm.y : ws.csm.z;
        float4 p = float4(wp + n * texel * 1.8, 1.0);
        float3 q = float3(dot(ubo.csm_vp_r[c][0], p), dot(ubo.csm_vp_r[c][1], p), dot(ubo.csm_vp_r[c][2], p));
        float edge = max(abs(q.x), abs(q.y));
        if (edge > 0.985 || q.z <= 0.0 || q.z >= 1.0) continue;
        float2 uv = q.xy * 0.5 + 0.5;
        float spread = clamp(0.055 / texel, 0.9, 3.0) / ws.csm.w; // roughly constant penumbra in metres
        float z = q.z + texel * length(ubo.csm_vp_r[c][2].xyz) * 1.6;
        static const float2 kTap[6] = { float2(0.12, 0.30), float2(-0.78, 0.24), float2(0.60, -0.62), float2(0.86, 0.46), float2(-0.32, -0.86), float2(-0.28, 0.92) };
        float s = 0.0;
        [unroll] for (int i = 0; i < 6; ++i) {
            float2 o = kTap[i];
            s += csm_tap(c, uv + float2(o.x * cs.x - o.y * cs.y, o.x * cs.y + o.y * cs.x) * spread, z);
        }
        weight = c == 2u ? saturate((0.985 - edge) * 8.0) : 1.0;
        return s * (1.0 / 6.0);
    }
    return 1.0;
}
float3 shade_world_hit(float3 p, float3 n, float3 albedo, float3 emissive, float3 l) {
    float w, vis = csm_shadow(p, n, 0.7, w);
    float sunlit = cloud_shadow(p, l);
    vis = lerp(1.0, vis, w) * sunlit;
    return emissive + albedo * (1.0 / kPi) * (ws.sun_color.rgb * max(dot(n, l), 0.0) * vis + sky_irradiance(n, l, sunlit) * 0.6);
}
// Calm water: what its mirrored view shows along a ray that leaves the water at p. The view was drawn for a flat surface at
// one level; the ray has the bend of the waves and starts where the water really is. a = how much of the answer to take.
float4 water_mirror(float3 p, float3 r, float2 uv) {
    float take = ws.mirror.y * (1.0 - smoothstep(0.45, 1.0, abs(p.y - ws.mirror.x) / ws.mirror.z));
    if (take <= 0.0) return 0.0;
    r = normalize(float3(r.x, max(r.y, 0.004), r.z));
    float3 eye = ubo.cam_pos_time.xyz;
    uint2 size; mirror_distance.GetDimensions(size.x, size.y);
    float2 at = (uv * 2.0 - 1.0) * kMirrorGuard * 0.5 + 0.5;
    float far = mirror_distance.Load(int3(at * float2(size), 0));
    float t = far > 0.0 ? max(far - length(p - eye), 0.05) : 300.0;
    [unroll] for (int i = 0; i < 3; ++i) { // where the ray is at that distance, and what the view has there
        float3 q = p + r * t;
        float4 h = mul_rows(ubo.vp_r, float4(q.x, 2.0 * ws.mirror.x - q.y, q.z, 1.0));
        if (h.w <= 0.05) return 0.0;
        at = h.xy / h.w * kMirrorGuard * 0.5 + 0.5;
        if (any(at < 0.0) || any(at > 1.0)) return 0.0;
        far = mirror_distance.Load(int3(min(uint2(at * float2(size)), size - 1u), 0));
        float3 to = float3(q.x, 2.0 * ws.mirror.x - q.y, q.z) - eye;
        float3 seen = eye + to * (far / max(length(to), 1e-3));
        t = far > 0.0 ? max(dot(float3(seen.x, 2.0 * ws.mirror.x - seen.y, seen.z) - p, r), 0.05) : max(t, 300.0);
    }
    float4 c = mirror_light.SampleLevel(linear_sampler, at, 0.0);
    float2 edge = min(at, 1.0 - at);
    return c * (take * saturate(min(edge.x, edge.y) * 40.0));
}
// Tells the CPU at what heights water is seen, and how far away: every eighth pixel both ways.
void report_water(uint2 px, float3 p) {
    if (any((px & 7u) != 4u) || ws.mirror.w == 0.0) return;
    float down = (ubo.cam_pos_time.y - p.y) * 2.0;
    if (down < 0.0 || down >= float(kMirrorBins)) return;
    InterlockedAdd(water_seen[uint(down)], 1u);
    InterlockedAdd(water_seen[kMirrorBins + uint(down)], uint(frac(down) * 1024.0));
    InterlockedMax(water_seen[kMirrorBins * 2u + uint(down)], uint(min(length(p.xz - ubo.cam_pos_time.xz), 60000.0) * 16.0));
}
// Nearest of the proxy boxes (buildings, crowns, rocks) and the streamed heightfield.
bool world_trace(float3 ro, float3 rd, float t_max, float3 l, out float3 radiance) {
    float ht = t_max, tt; float3 hn; GpuProxyBox bx;
    bool box_hit = bvh_trace(ro + ws.bvh_offset.xyz, rd, 0.10, t_max, ht, hn, bx);
    if (surf_trace(ro, rd, box_hit ? ht : t_max, tt)) {
        float3 p = ro + rd * tt;
        Splat s;
        surf_splat(p.xz, 0u, s);
        radiance = shade_world_hit(p, surf_normal(p.xz, 0u), splat_mean(s), 0.0, l);
        return true;
    }
    if (box_hit) { radiance = shade_world_hit(ro + rd * ht, hn, bx.albedo_style.rgb, bx.emissive_pad.rgb, l); return true; }
    radiance = 0.0;
    return false;
}

void shade_world(uint2 px, float2 uv, float4 w_data, float4 alb_m, float4 nrm_r, float4 mot_p) {
    float3 wp = w_data.xyz;
    float view_z = w_data.w;
    bool leaf = alb_m.a < -0.5;
    float3 albedo = alb_m.rgb;
    float metal = max(alb_m.a, 0.0), rough = clamp(nrm_r.w, 0.04, 0.98), puddle = max(mot_p.w, 0.0);
    float3 N = normalize(nrm_r.xyz), V = normalize(ubo.cam_pos_time.xyz - wp);
    bool water = !leaf && alb_m.a < -0.1;
    float3 F0 = water ? 0.02 : lerp(0.04, albedo, metal);
    uint rng = pcg_hash(px.x + px.y * 8192u + ubo.counts.w * 16777619u);
    bool rt_on = ubo.flags0.x != 0u;
    float3 T, B; build_onb(N, T, B);
    float3 L = normalize(ubo.sun_dir_intensity.xyz), sun = ws.sun_color.rgb;

    float ndl = dot(N, L), sun_vis = 1.0, sunlit = cloud_shadow(wp, L);
    if (ubo.flags0.y != 0u && (ndl > 0.0 || leaf)) {
        float w;
        sun_vis = csm_shadow(wp, leaf ? L : N, rand01(rng) * 6.2831853, w);
        sun_vis = lerp(1.0, sun_vis, w);
        if (sun_vis > 0.0) sun_vis *= terrain_shadow(wp + N * (0.5 + view_z * 0.002), L, w > 0.5 ? 45.0 : 10.0);
    }
    sun_vis *= sunlit;
    float3 kD, spec;
    eval_ggx_lobe(N, V, L, rough, F0, metal, kD, spec);
    float lit = max(ndl, 0.0);
    float3 diff_irr = kD * sun * (lit * sun_vis);
    float3 spec_rad = leaf ? spec * sun * (lit * sun_vis * 0.35) : spec * sun * (lit * sun_vis);
    if (leaf) { // light through thin leaves: wrapped, warmer, strongest looking into the sun
        float through = saturate(-ndl * 0.6 + 0.4) * (0.35 + 0.65 * pow(saturate(dot(-V, L)), 3.0));
        diff_irr += float3(1.15, 1.10, 0.55) * sun * (through * sun_vis * 0.65 / kPi);
    }

    if (water) { // sunlight that comes through the thin top of a wave towards the eye
        RiverHere river = river_at(wp.xz);
        float crest = saturate((wp.y - (river.water ? max(river.level, ws.sea.x) : ws.sea.x)) * 0.9), against = saturate(dot(-V, L) * 0.5 + 0.5);
        diff_irr += float3(0.8, 1.15, 0.95) * sun * (sun_vis * crest * pow(against, 4.0) * saturate(0.9 - 0.6 * N.y + (1.0 - abs(dot(N, V))) * 0.5) * 1.6);
    }

    float lamp_vis = sun_vis, lamp_n = 1.0;
    if (ubo.counts.x > 0u && view_z > ubo.light_depth.x && view_z < ubo.light_depth.y) {
        uint cx = min(15u, uint(saturate(uv.x) * 16.0)), cy = min(8u, uint(saturate(uv.y) * 9.0));
        uint cz = min(23u, uint(max(0.0, (log(max(view_z, ubo.light_depth.x)) - ubo.light_depth.w) * ubo.light_depth.z)));
        GpuLightClusterHeader hdr = light_headers[(cz * 9u + cy) * 16u + cx];
        for (uint k = 0u; k < min(hdr.count, 16u); ++k) {
            GpuSceneLight li = lights[light_indices[hdr.offset + k]];
            float3 to = li.pos_radius.xyz - wp;
            float d2 = dot(to, to), rm = li.pos_radius.w;
            if (d2 >= rm * rm) continue;
            float d = sqrt(max(d2, 0.04));
            float3 ld = to / d;
            float nl = max(dot(N, ld), 0.0);
            if (nl <= 0.0) continue;
            float vis = 1.0;
            if (rt_on && ubo.flags1.z != 0u) {
                float3 lt, lb; build_onb(ld, lt, lb);
                float a = rand01(rng) * 6.2831853, r = sqrt(rand01(rng)) * 0.2;
                float3 to_j = to + (lt * cos(a) + lb * sin(a)) * r;
                float jd = length(to_j);
                vis = bvh_occluded(wp + N * 0.06 + ws.bvh_offset.xyz, to_j / jd, 0.06, max(jd - 0.9, 0.06)) ? 0.0 : 1.0;
                lamp_vis += vis; lamp_n += 1.0;
            }
            float3 kl, sl;
            eval_ggx_lobe(N, V, ld, rough, F0, metal, kl, sl);
            float att = li.color_intensity.w * pow(saturate(1.0 - d / rm), 2.0) / (d2 + 0.85);
            diff_irr += kl * li.color_intensity.rgb * (att * nl * vis);
            spec_rad += sl * li.color_intensity.rgb * (att * nl * vis);
        }
    }

    float ao = ubo.flags0.z != 0u ? eval_gtao(px, wp, N, view_z, rng) : 1.0;
    float3 gi = 0.0;
    if (rt_on && ubo.flags2.x != 0u && view_z < 220.0) {
        [unroll] for (int r = 0; r < 2; ++r) {
            float phi = 6.2831853 * rand01(rng), u2 = rand01(rng), st = sqrt(u2);
            float3 d = normalize(T * (cos(phi) * st) + B * (sin(phi) * st) + N * sqrt(1.0 - u2));
            float3 rad;
            gi += (world_trace(wp + N * (0.08 + view_z * 0.001), d, 48.0, L, rad) ? rad : d.y > 0.0 ? world_sky(d) : float3(0.17, 0.165, 0.135) * sun * (max(L.y, 0.0) * sunlit * 0.6 / kPi)) * (kPi * 0.5);
        }
        gi = min(gi, 24.0);
        gi = lerp(gi, sky_irradiance(N, L, sunlit), smoothstep(150.0, 220.0, view_z));
    } else {
        gi = sky_irradiance(N, L, sunlit);
        if (ubo.flags0.w != 0u && view_z < 150.0) {
            float conf;
            float3 hit = eval_hiz_ssr(wp, normalize(N + T * (rand01(rng) - 0.5) + B * (rand01(rng) - 0.5)), 0.6, conf);
            gi = lerp(gi, min(hit, 8.0) * kPi, conf * 0.5);
        }
    }
    diff_irr += gi * (ubo.params0.z * ao * (1.0 - metal) / kPi);

    float3 R = reflect(-V, N);
    float nv = max(dot(N, V), 1e-4);
    float3 F = F0 + (max(1.0 - rough, F0) - F0) * pow(1.0 - nv, 5.0);
    F = lerp(F, saturate(F * 1.85 + 0.08), puddle);
    float3 refl = world_sky(R) * lerp(1.0, water ? 0.9 : 0.35, rough);
    float grounded = lerp(1.0, saturate(1.0 + R.y * 1.6), rough);
    if (rt_on && ubo.flags1.w != 0u && rough < 0.45) {
        float3 rt, rb; build_onb(R, rt, rb);
        float a = rand01(rng) * 6.2831853, sp = sqrt(rand01(rng)) * rough * rough * 0.45;
        float3 d = normalize(R + (rt * cos(a) + rb * sin(a)) * sp);
        if (dot(d, N) < 0.02) d = R;
        float3 rad;
        refl = world_trace(wp + N * 0.08, d, 260.0, L, rad) ? rad : world_sky(d);
    } else if (rough < 0.45) {
        float4 seen = 0.0;
        if (water) { report_water(px, wp); if (ws.mirror.y > 0.0) seen = water_mirror(wp, R, uv); }
        if (ubo.flags1.x != 0u && seen.a < 0.98) { // the screen has the small things that the mirrored view leaves out
            float conf;
            float3 ssr = eval_hiz_ssr(wp, R, rough, conf);
            refl = lerp(refl, min(ssr, 12.0), conf);
        }
        refl = refl * (1.0 - seen.a) + seen.rgb;
    }
    spec_rad += refl * F * ao * grounded * (leaf ? 0.25 : 1.0);

    float shade = lamp_vis / lamp_n;
    switch (ubo.flags3.x) {
    case 1u: diff_irr = shade; spec_rad = 0.0; break;
    case 2u: diff_irr = ao; spec_rad = 0.0; break;
    case 3u: diff_irr = gi * ubo.params0.z * 0.15; spec_rad = 0.0; break;
    case 4u: diff_irr = 0.0; spec_rad = refl * F; break;
    default: break;
    }
    out_raw_diff[px] = float4(max(diff_irr, 0.0), shade);
    out_raw_spec[px] = float4(clamp(spec_rad, 0.0, 60.0), ao);
}
#endif

[shader("compute")]
[numthreads(8, 8, 1)]
void lighting_eval_main(uint3 tid : SV_DispatchThreadID) {
    uint w = (uint)ubo.screen_params.x;
    uint h = (uint)ubo.screen_params.y;
    if (tid.x >= w || tid.y >= h) return;

    float4 w_data = gbuf_world.Load(int3(tid.xy, 0));
    float view_z = w_data.w;
    if (view_z <= 0.001) {
        out_raw_diff[tid.xy] = float4(0.0, 0.0, 0.0, 1.0);
        out_raw_spec[tid.xy] = float4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    float2 uv = (float2(tid.xy) + 0.5) * ubo.screen_params.zw;
    float4 alb_m = gbuf_albedo.Load(int3(tid.xy, 0));
    float4 nrm_r = gbuf_normal.Load(int3(tid.xy, 0));
    float4 mot_p = gbuf_motion.Load(int3(tid.xy, 0));

#ifdef SAGE2_WORLD
    shade_world(tid.xy, uv, w_data, alb_m, nrm_r, mot_p);
#else
    float3 wp = w_data.xyz;
    float3 albedo = alb_m.rgb;
    float metal = alb_m.a;
    float3 N = normalize(nrm_r.xyz);
    float rough = clamp(nrm_r.w, 0.04, 0.98);
    float puddle = mot_p.w;
    float3 V = normalize(ubo.cam_pos_time.xyz - wp);
    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metal);

    uint rng = pcg_hash(tid.x + tid.y * 8192u + ubo.counts.w * 16777619u);
    bool rt_on = (ubo.flags0.x != 0u);
    float3 T, B;
    build_onb(N, T, B);

    // 1. Directional Sun + Soft Area Shadow (RT-ON: jittered cone ray vs BVH; RT-OFF: fast single-ray/CSM proxy)
    float3 Lsun = normalize(ubo.sun_dir_intensity.xyz);
    float dusk_factor = saturate(Lsun.y * 3.5);
    float3 sun_col = lerp(float3(1.00, 0.52, 0.24), float3(1.00, 0.94, 0.82), dusk_factor) *
                     max(ubo.sun_dir_intensity.w * lerp(0.045, 0.13, dusk_factor), 0.35);

    float sun_vis = 1.0;
    if (ubo.flags0.y != 0u && dot(N, Lsun) > 0.0) {
        if (rt_on && ubo.flags1.z != 0u) {
            // Soft area sun shadow (2 jittered rays in solar disc cone)
            float s_acc = 0.0;
            float3 sT, sB; build_onb(Lsun, sT, sB);
            [unroll]
            for (int k = 0; k < 2; ++k) {
                float a = rand01(rng) * 2.0 * kPi;
                float r = sqrt(rand01(rng)) * 0.035;
                float3 sdir = normalize(Lsun + (sT * cos(a) + sB * sin(a)) * r);
                s_acc += bvh_occluded(wp + N * 0.08, sdir, 0.08, 80.0) ? 0.0 : 1.0;
            }
            sun_vis = s_acc * 0.5;
        } else {
            // RT-OFF: coarse directional shadow approximation (single hard ray / CSM equivalent)
            sun_vis = bvh_occluded(wp + N * 0.12, Lsun, 0.12, 80.0) ? 0.08 : 1.0;
        }
    }

    float3 kD_s, spec_s;
    eval_ggx_lobe(N, V, Lsun, rough, F0, metal, kD_s, spec_s);
    float sun_ndl = max(dot(N, Lsun), 0.0);
    // Store demodulated diffuse irradiance (albedo re-multiplied AFTER SVGF!) + specular radiance
    float3 diff_irr = kD_s * sun_col * (sun_ndl * sun_vis);
    float3 spec_rad = spec_s * sun_col * (sun_ndl * sun_vis);

    // 2. 16x9x24 Clustered Many-Light Grid (Fire Braziers, Pagoda Lanterns, Torches!)
    float fire_shadow_vis_acc = sun_vis;
    float fire_shadow_cnt = 1.0;
    if (ubo.counts.x > 0u && view_z > ubo.light_depth.x && view_z < ubo.light_depth.y) {
        uint cx = min(15u, (uint)(saturate(uv.x) * 16.0));
        uint cy = min(8u,  (uint)(saturate(uv.y) * 9.0));
        float zf = (log(max(view_z, ubo.light_depth.x)) - ubo.light_depth.w) * ubo.light_depth.z;
        uint cz = min(23u, (uint)max(0.0, zf));
        GpuLightClusterHeader hdr = light_headers[(cz * 9u + cy) * 16u + cx];
        uint max_l = min(hdr.count, 16u);
        for (uint k = 0u; k < max_l; ++k) {
            GpuSceneLight l = lights[light_indices[hdr.offset + k]];
            float3 to_l = l.pos_radius.xyz - wp;
            float d2 = dot(to_l, to_l);
            float rm = l.pos_radius.w;
            if (d2 >= rm * rm) continue;
            float d = sqrt(max(d2, 0.04));
            float3 L = to_l / d;
            float ndl = max(dot(N, L), 0.0);
            if (ndl <= 0.0) continue;

            float fall = pow(saturate(1.0 - d / rm), 2.0);
            float att = (l.color_intensity.w * fall) / (d2 + 0.85);
            float l_vis = 1.0;
            // RT-ON traces true soft area firelight shadows (contact shadows from pillars & lanterns!)
            if (rt_on && ubo.flags1.z != 0u && l.kind_flags.y != 0u) {
                float3 lT, lB; build_onb(L, lT, lB);
                float a = rand01(rng) * 2.0 * kPi;
                float r = sqrt(rand01(rng)) * max(l.dir_cone.w, 0.18);
                float3 jitter_pos = l.pos_radius.xyz + (lT * cos(a) + lB * sin(a)) * r;
                float3 jvec = jitter_pos - (wp + N * 0.06);
                float jd = length(jvec);
                l_vis = bvh_occluded(wp + N * 0.06, jvec / max(jd, 1e-4), 0.06, max(jd - 0.15, 0.06)) ? 0.0 : 1.0;
                fire_shadow_vis_acc += l_vis;
                fire_shadow_cnt += 1.0;
            }
            float3 kD_l, spec_l;
            eval_ggx_lobe(N, V, L, rough, F0, metal, kD_l, spec_l);
            diff_irr += kD_l * l.color_intensity.rgb * (att * ndl * l_vis);
            spec_rad += spec_l * l.color_intensity.rgb * (att * ndl * l_vis);
        }
    }

    // 3. Ambient Occlusion (GTAO)
    float ao = (ubo.flags0.z != 0u) ? eval_gtao(tid.xy, wp, N, view_z, rng) : 1.0;

    // 4. Indirect Diffuse GI (RT-OFF: DDGI Probes + SSGI | RT-ON: Multi-Bounce Ray-Traced GI + RT DDGI!)
    float3 gi_irr = float3(0.0, 0.0, 0.0);
    if (ubo.flags1.y != 0u) {
        gi_irr = sample_ddgi_probes(wp, N) * (rt_on ? 0.55 : 0.95);
    }
    if (rt_on && ubo.flags2.x != 0u) {
        // RT-ON Multi-Bounce ReSTIR-style Cosine-Weighted Hemisphere GI (2 rays/pixel!)
        float3 rt_gi = float3(0.0, 0.0, 0.0);
        [unroll]
        for (int r = 0; r < 2; ++r) {
            float u1 = rand01(rng);
            float u2 = rand01(rng);
            float phi = 2.0 * kPi * u1;
            float cos_t = sqrt(1.0 - u2);
            float sin_t = sqrt(u2);
            float3 gi_dir = normalize(T * (cos(phi) * sin_t) + B * (sin(phi) * sin_t) + N * cos_t);
            float ht; float3 hn; GpuProxyBox hbx;
            if (bvh_trace(wp + N * 0.08, gi_dir, 0.08, 28.0, ht, hn, hbx)) {
                rt_gi += shade_rt_hit(wp + gi_dir * ht, hn, hbx, Lsun, sun_col);
            } else {
                rt_gi += sample_sky(gi_dir) * 0.85;
            }
        }
        gi_irr += (rt_gi * 0.5) * 1.15;
    } else if (ubo.flags0.w != 0u) {
        // RT-OFF Screen-Space GI (SSGI) fallback
        float3 ssgi_dir = normalize(N + T * (rand01(rng) - 0.5) + B * (rand01(rng) - 0.5));
        float ssr_c;
        float3 ss_hit = eval_hiz_ssr(wp, ssgi_dir, 0.65, ssr_c);
        gi_irr += ss_hit * ssr_c * 0.35;
    }
    diff_irr += gi_irr * (ubo.params0.z * ao * (1.0 - metal) / kPi);

    // 5. Glossy Reflections (RT-OFF: Hi-Z SSR + Sky | RT-ON: Full Ray-Traced Glossy Reflections on Rain & Architecture!)
    float3 R_perf = reflect(-V, N);
    float NdotV = max(dot(N, V), 1e-4);
    float3 F_env = F0 + (max(float3(1.0 - rough, 1.0 - rough, 1.0 - rough), F0) - F0) * pow(1.0 - NdotV, 5.0);
    // Boost wet-puddle Fresnel slightly so rain-slicked courtyard mirrors really shine!
    F_env = lerp(F_env, saturate(F_env * 1.85 + 0.08), puddle);

    float3 refl_col = sample_sky(R_perf) * lerp(0.95, 0.25, rough);
    if (rt_on && ubo.flags1.w != 0u && rough < 0.78) {
        // GGX-jittered reflection ray against GPU SAH BVH (catches full 7-tier pagoda + fire braziers even off-screen!)
        float3 rT, rB; build_onb(R_perf, rT, rB);
        float spread = rough * rough * 0.45;
        float a = rand01(rng) * 2.0 * kPi;
        float rad = sqrt(rand01(rng)) * spread;
        float3 rdir = normalize(R_perf + (rT * cos(a) + rB * sin(a)) * rad);
        if (dot(rdir, N) < 0.02) rdir = R_perf;
        float ht; float3 hn; GpuProxyBox hbx;
        if (bvh_trace(wp + N * 0.08, rdir, 0.08, 65.0, ht, hn, hbx)) {
            refl_col = shade_rt_hit(wp + rdir * ht, hn, hbx, Lsun, sun_col) * 1.15;
        } else {
            refl_col = sample_sky(rdir);
        }
    } else if (ubo.flags1.x != 0u && rough < 0.65) {
        // RT-OFF Hi-Z Screen-Space Reflections fallback
        float conf;
        float3 ssr = eval_hiz_ssr(wp, R_perf, rough, conf);
        refl_col = lerp(refl_col, ssr, conf);
    }
    spec_rad += refl_col * F_env * lerp(ao, 1.0, puddle * 0.85);

    // Debug mode overrides cleanly packed into raw_diff / raw_spec
    uint dbg = ubo.flags3.x;
    if (dbg == 1u) {
        float sv = fire_shadow_vis_acc / max(fire_shadow_cnt, 1.0);
        diff_irr = float3(sv, sv, sv); spec_rad = float3(0.0, 0.0, 0.0);
    } else if (dbg == 2u) {
        diff_irr = float3(ao, ao, ao); spec_rad = float3(0.0, 0.0, 0.0);
    } else if (dbg == 3u) {
        diff_irr = gi_irr * ubo.params0.z; spec_rad = float3(0.0, 0.0, 0.0);
    } else if (dbg == 4u) {
        diff_irr = float3(0.0, 0.0, 0.0); spec_rad = refl_col * F_env;
    }

    out_raw_diff[tid.xy] = float4(max(diff_irr, float3(0.0, 0.0, 0.0)), fire_shadow_vis_acc / max(fire_shadow_cnt, 1.0));
    out_raw_spec[tid.xy] = float4(max(spec_rad, float3(0.0, 0.0, 0.0)), ao);
#endif
}
