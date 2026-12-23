// SPDX-License-Identifier: Apache-2.0
// M7 Visibility Buffer -> G-Buffer, Rain-Slicked Wetness Puddles, Clustered M25 Decals & 2D Motion Vectors.

struct VisBufUniforms {
    float4 view_r[4];
    float4 proj_r[4];
    float4 vp_r[4];
    float4 inv_vp_r[4];
    float4 frustum_planes[6];
    float4 cam_pos_fov;
    float4 screen_params;
    float4 lod_and_disp;
    float4 decal_depth;
    float4 sun_dir_intensity;
    uint4  flags0;
    uint4  flags1;
    uint4  counts;
    uint4  frame_info;
};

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
    uint4  flags0;
    uint4  flags1;
    uint4  flags2;
    uint4  flags3;
    uint4  counts;
    float4 dof_params;
};

struct GpuVisInstance {
    float4 model_r0;
    float4 model_r1;
    float4 model_r2;
    float4 base_color;
    float4 mat_extra;
    uint   cluster_first;
    uint   cluster_count;
    uint   lod0_tri_count;
    float  max_scale;
};

struct GpuClusterDesc {
    float4 sphere;
    float4 parent_sphere;
    float4 cone;
    float  cluster_error;
    float  parent_error;
    uint   page_id;
    uint   vertex_word_off;
    uint   tri_word_off;
    uint   counts_and_lod;
    uint   child_page_first;
    uint   child_page_count;
    uint   material_hint;
    uint   group_id;
    uint   pad0;
    uint   pad1;
};

struct GpuVisibleCluster {
    uint instance_id;
    uint cluster_id;
    uint physical_slot;
    uint flags;
};

struct GpuDecalRecord {
    float4 inv_row0;
    float4 inv_row1;
    float4 inv_row2;
    float4 tint_opacity;
    float4 pbr_params;
    float4 fade_flags;
};

struct GpuDecalClusterHeader {
    uint offset;
    uint count;
};

static const uint kPageWords = 16384u;

[[vk::binding(0, 0)]]  ConstantBuffer<VisBufUniforms> vubo;
[[vk::binding(1, 0)]]  ConstantBuffer<LightingUniforms> lubo;
[[vk::binding(2, 0)]]  StructuredBuffer<GpuVisInstance> instances;
[[vk::binding(3, 0)]]  StructuredBuffer<GpuClusterDesc> clusters;
[[vk::binding(4, 0)]]  StructuredBuffer<uint> vram_page_pool;
[[vk::binding(5, 0)]]  StructuredBuffer<GpuVisibleCluster> hw_visible;
[[vk::binding(6, 0)]]  StructuredBuffer<GpuVisibleCluster> sw_visible;
[[vk::binding(7, 0)]]  Texture2D<float4> hw_vis_tex;
[[vk::binding(8, 0)]]  Texture2D<float> hw_depth_tex;
[[vk::binding(9, 0)]]  StructuredBuffer<uint> sw_depth_buf;
[[vk::binding(10, 0)]] StructuredBuffer<uint> sw_vis_buf;
[[vk::binding(11, 0)]] StructuredBuffer<GpuDecalRecord> decal_records;
[[vk::binding(12, 0)]] StructuredBuffer<GpuDecalClusterHeader> decal_headers;
[[vk::binding(13, 0)]] StructuredBuffer<uint> decal_indices;
[[vk::binding(14, 0)]] RWStructuredBuffer<uint> svt_feedback;
[[vk::binding(15, 0)]] RWTexture2D<float4> out_gbuf_albedo; // rgb=albedo, a=metallic
[[vk::binding(16, 0)]] RWTexture2D<float4> out_gbuf_normal; // xyz=world_normal, w=roughness
[[vk::binding(17, 0)]] RWTexture2D<float4> out_gbuf_world;  // xyz=world_pos, w=view_z (0 = sky)
[[vk::binding(18, 0)]] RWTexture2D<float4> out_gbuf_motion; // xy=prev_uv - cur_uv, z=win_z, w=puddle_wetness

float4 mul_rows(float4 r[4], float4 v) {
    return float4(dot(r[0], v), dot(r[1], v), dot(r[2], v), dot(r[3], v));
}

float3 transform_point(GpuVisInstance inst, float3 p) {
    float4 hp = float4(p, 1.0);
    return float3(dot(inst.model_r0, hp), dot(inst.model_r1, hp), dot(inst.model_r2, hp));
}

float3 transform_normal(GpuVisInstance inst, float3 n) {
    return normalize(float3(dot(inst.model_r0.xyz, n), dot(inst.model_r1.xyz, n), dot(inst.model_r2.xyz, n)));
}

void fetch_vertex(uint phys_slot, uint voff, uint lv, out float3 pos, out float3 norm, out float2 uv) {
    uint base = phys_slot * kPageWords + voff + lv * 8u;
    pos = float3(asfloat(vram_page_pool[base + 0u]), asfloat(vram_page_pool[base + 1u]), asfloat(vram_page_pool[base + 2u]));
    float u = asfloat(vram_page_pool[base + 3u]);
    norm = float3(asfloat(vram_page_pool[base + 4u]), asfloat(vram_page_pool[base + 5u]), asfloat(vram_page_pool[base + 6u]));
    float v = asfloat(vram_page_pool[base + 7u]);
    uv = float2(u, v);
}

float hash21(float2 p) {
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

float value_noise(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash21(i), hash21(i + float2(1.0, 0.0)), f.x),
                lerp(hash21(i + float2(0.0, 1.0)), hash21(i + float2(1.0, 1.0)), f.x), f.y);
}

float fbm2(float2 p) {
    float s = 0.0, a = 0.5;
    [unroll]
    for (int i = 0; i < 4; ++i) {
        s += a * value_noise(p);
        p *= 2.07; a *= 0.5;
    }
    return s;
}

void eval_material(GpuVisInstance inst, float3 wp, float3 wn, float2 uv, float rain_wet, float time_sec,
                   out float3 albedo, out float rough, out float metal, out float3 n_out, out float puddle) {
    albedo = inst.base_color.rgb;
    rough = clamp(inst.base_color.w, 0.06, 0.96);
    metal = clamp(inst.mat_extra.x, 0.0, 1.0);
    n_out = wn;
    puddle = 0.0;

    uint style = (uint)inst.mat_extra.z;
    float3 bw = pow(abs(wn), float3(4.0, 4.0, 4.0));
    bw /= max(bw.x + bw.y + bw.z, 1e-4);
    float tri_n = bw.x * fbm2(wp.yz * 1.8) + bw.y * fbm2(wp.xz * 1.8) + bw.z * fbm2(wp.xy * 1.8);
    float fine_n = bw.x * fbm2(wp.yz * 7.5) + bw.y * fbm2(wp.xz * 7.5) + bw.z * fbm2(wp.xy * 7.5);

    if (style == 0u || style == 5u) {
        float cy = smoothstep(0.04, 0.14, abs(sin(wp.y * 5.0)));
        float cx = smoothstep(0.04, 0.14, abs(sin((wp.x + wp.z) * 2.8 + floor(wp.y * 1.6) * 1.57)));
        float mortar = min(cx, cy);
        float3 stone = albedo * lerp(0.58, 1.08, mortar) * lerp(0.84, 1.14, tri_n);
        float moss_mask = smoothstep(0.55, 0.88, wn.y) * smoothstep(0.45, 0.76, tri_n);
        float3 moss = float3(0.09, 0.20, 0.07) * lerp(0.75, 1.25, fine_n);
        albedo = lerp(stone, moss, moss_mask * 0.48);
        rough = lerp(clamp(rough + (1.0 - mortar) * 0.16, 0.16, 0.94), 0.90, moss_mask * 0.48);
    } else if (style == 1u) {
        float flute = 0.5 + 0.5 * sin(uv.x * 28.0);
        float course = smoothstep(0.05, 0.20, frac(uv.y * 5.5));
        albedo = albedo * lerp(0.74, 1.16, flute) * lerp(0.80, 1.04, course);
        rough = clamp(rough * lerp(0.70, 1.20, tri_n), 0.14, 0.72);
    } else if (style == 2u) {
        float grain = fbm2(float2(uv.x * 4.0, uv.y * 22.0));
        albedo = albedo * lerp(0.78, 1.14, grain);
        rough = clamp(rough + (grain - 0.5) * 0.16, 0.18, 0.78);
    } else if (style == 3u) {
        albedo = albedo * lerp(0.85, 1.15, fine_n);
        rough = clamp(rough + (tri_n - 0.5) * 0.22, 0.14, 0.68);
    } else if (style == 4u) {
        float strata = 0.5 + 0.5 * sin(wp.y * 3.8 + tri_n * 3.5);
        float3 rock = albedo * lerp(0.65, 1.12, strata) * lerp(0.82, 1.15, fine_n);
        float grass = smoothstep(0.65, 0.92, wn.y) * smoothstep(0.36, 0.68, tri_n);
        albedo = lerp(rock, float3(0.11, 0.22, 0.08), grass * 0.65);
        rough = lerp(0.84, 0.92, grass);
    }

    // Dynamic Rain-Slicked Wetness & Reflective Courtyard Puddles (notes/thoughts.md §6!)
    if (rain_wet > 0.01) {
        float up_mask = smoothstep(0.45, 0.92, wn.y);
        float puddle_noise = fbm2(wp.xz * 0.22 + float2(3.1, 7.4));
        float puddle_mask = up_mask * smoothstep(0.62 - rain_wet * 0.42, 0.82 - rain_wet * 0.36, puddle_noise);
        // Porous dielectric darkening when wet
        float porous = (1.0 - metal) * rain_wet;
        albedo *= lerp(1.0, 0.52, porous * lerp(0.45, 1.0, up_mask));
        // Rain film lowers roughness everywhere; standing puddles become glossy mirrors (roughness 0.045)!
        rough = lerp(rough, max(0.08, rough * 0.34), rain_wet * lerp(0.45, 1.0, up_mask));
        rough = lerp(rough, 0.045, puddle_mask);
        // Subtle raindrop ripple normal perturbation on standing puddles
        if (puddle_mask > 0.15) {
            float rip1 = sin(length(frac(wp.xz * 0.85) - 0.5) * 28.0 - time_sec * 8.0);
            float rip2 = cos(length(frac(wp.xz * 1.15 + 0.37) - 0.5) * 24.0 - time_sec * 6.5);
            float3 flat_n = normalize(float3(rip1 * 0.014, 1.0, rip2 * 0.014));
            n_out = normalize(lerp(n_out, flat_n, puddle_mask * 0.92));
        }
        puddle = max(puddle_mask, rain_wet * 0.35 * up_mask);
    }
}

void apply_decals(float2 uv_screen, float view_z, float3 wp, float3 wn,
                  inout float3 albedo, inout float rough, inout float metal) {
    if (vubo.flags1.y == 0u || vubo.counts.z == 0u) return;
    if (view_z <= vubo.decal_depth.x || view_z >= vubo.decal_depth.y) return;
    uint cx = min(15u, (uint)(saturate(uv_screen.x) * 16.0));
    uint cy = min(8u,  (uint)(saturate(uv_screen.y) * 9.0));
    float zf = (log(max(view_z, vubo.decal_depth.x)) - vubo.decal_depth.w) * vubo.decal_depth.z;
    uint cz = min(23u, (uint)max(0.0, zf));
    GpuDecalClusterHeader hdr = decal_headers[(cz * 9u + cy) * 16u + cx];
    for (int k = (int)hdr.count - 1; k >= 0; --k) {
        uint did = decal_indices[hdr.offset + (uint)k];
        GpuDecalRecord rec = decal_records[did];
        float4 hp = float4(wp, 1.0);
        float3 lp = float3(dot(rec.inv_row0, hp), dot(rec.inv_row1, hp), dot(rec.inv_row2, hp));
        float3 ap = abs(lp);
        if (ap.x > 0.5 || ap.y > 0.5 || ap.z > 0.5) continue;
        float ef = max(rec.pbr_params.w, 0.01);
        float3 edge = saturate((0.5 - ap) / ef);
        float fade = edge.x * edge.y * edge.z;
        float ndot = abs(dot(wn, normalize(rec.inv_row1.xyz)));
        float angle_fade = smoothstep(rec.fade_flags.y, rec.fade_flags.x, ndot);
        uint packed = asuint(rec.fade_flags.z);
        uint ch_mask = packed & 0xFFu;
        uint pattern = (packed >> 8) & 0xFFu;
        float2 duv = lp.xz + 0.5;
        float pat = (pattern == 0u) ? (smoothstep(0.32, 0.68, fbm2(duv * 7.5 + float(did) * 1.37)) * smoothstep(0.52, 0.20, length(lp.xz)))
                  : (pattern == 1u) ? smoothstep(0.42, 0.74, fbm2(duv * 11.0))
                  : (pattern == 2u) ? (saturate(1.0 - dot(lp.xz, lp.xz) * 4.0) * lerp(0.65, 1.0, fbm2(duv * 9.0)))
                  : smoothstep(0.25, 0.75, fbm2(float2(duv.x * 12.0, duv.y * 3.0)));
        float w = saturate(rec.tint_opacity.w * fade * angle_fade * pat);
        if (w <= 1e-3) continue;
        if ((ch_mask & 1u) != 0u) albedo = lerp(albedo, rec.tint_opacity.rgb, w);
        if ((ch_mask & 2u) != 0u) rough = lerp(rough, rec.pbr_params.x, w);
        if ((ch_mask & 4u) != 0u) metal = lerp(metal, rec.pbr_params.y, w);
    }
}

[shader("compute")]
[numthreads(8, 8, 1)]
void gbuffer_main(uint3 tid : SV_DispatchThreadID) {
    uint w = (uint)lubo.screen_params.x;
    uint h = (uint)lubo.screen_params.y;
    if (tid.x >= w || tid.y >= h) return;

    float2 uv = (float2(tid.xy) + 0.5) * lubo.screen_params.zw;
    float2 ndc = uv * 2.0 - 1.0;

    float hw_z = hw_depth_tex.Load(int3(tid.xy, 0));
    uint pidx = tid.y * w + tid.x;
    uint sw_zu = sw_depth_buf[pidx];
    float sw_z = (sw_zu != 0u) ? asfloat(sw_zu) : 0.0;
    bool use_sw = (sw_zu != 0u) && (sw_z > hw_z);
    float win_z = use_sw ? sw_z : hw_z;

    float4 hw_vis_raw = hw_vis_tex.Load(int3(tid.xy, 0));
    uint4 hw_vis_b = uint4(round(saturate(hw_vis_raw) * 255.0));
    uint hw_vis_u = hw_vis_b.x | (hw_vis_b.y << 8) | (hw_vis_b.z << 16) | (hw_vis_b.w << 24);
    uint vis_id = use_sw ? sw_vis_buf[pidx] : hw_vis_u;

    float4 p_near = mul_rows(lubo.inv_vp_r, float4(ndc, 1.0, 1.0));
    float4 p_far  = mul_rows(lubo.inv_vp_r, float4(ndc, 0.001, 1.0));
    float3 ray_o = lubo.cam_pos_time.xyz;
    float3 ray_d = normalize(p_far.xyz / p_far.w - p_near.xyz / p_near.w);

    if (vis_id == 0u || win_z <= 0.0) {
        // Sky pixel: compute camera rotation motion vector for sky TAA stability
        float4 prev_clip = mul_rows(lubo.prev_vp_r, float4(ray_o + ray_d * 200.0, 1.0));
        float2 prev_uv = (prev_clip.w > 1e-4) ? ((prev_clip.xy / prev_clip.w) * 0.5 + 0.5) : uv;
        out_gbuf_albedo[tid.xy] = float4(0.0, 0.0, 0.0, 0.0);
        out_gbuf_normal[tid.xy] = float4(ray_d, 1.0);
        out_gbuf_world[tid.xy]  = float4(ray_o + ray_d * 200.0, 0.0); // w==0 marks sky!
        out_gbuf_motion[tid.xy] = float4(prev_uv - uv, 0.0, 0.0);
        return;
    }

    bool is_sw = (vis_id & 0x80000000u) != 0u;
    uint packed_id = vis_id & 0x7FFFFFFFu;
    uint tri_id = packed_id & 0x7Fu;
    uint vis_slot = (packed_id >> 7) - 1u;

    GpuVisibleCluster vc = is_sw ? sw_visible[vis_slot] : hw_visible[vis_slot];
    GpuVisInstance inst = instances[vc.instance_id];
    GpuClusterDesc c = clusters[vc.cluster_id];

    uint packed_tri = vram_page_pool[vc.physical_slot * kPageWords + c.tri_word_off + tri_id];
    float3 lp0, ln0, lp1, ln1, lp2, ln2;
    float2 uv0, uv1, uv2;
    fetch_vertex(vc.physical_slot, c.vertex_word_off, packed_tri & 0xFFu, lp0, ln0, uv0);
    fetch_vertex(vc.physical_slot, c.vertex_word_off, (packed_tri >> 8) & 0xFFu, lp1, ln1, uv1);
    fetch_vertex(vc.physical_slot, c.vertex_word_off, (packed_tri >> 16) & 0xFFu, lp2, ln2, uv2);

    float3 wp0 = transform_point(inst, lp0), wn0 = transform_normal(inst, ln0);
    float3 wp1 = transform_point(inst, lp1), wn1 = transform_normal(inst, ln1);
    float3 wp2 = transform_point(inst, lp2), wn2 = transform_normal(inst, ln2);

    float3 e1 = wp1 - wp0, e2 = wp2 - wp0;
    float3 hvec = cross(ray_d, e2);
    float det = dot(e1, hvec);
    float b1 = 0.3333, b2 = 0.3333;
    if (abs(det) > 1e-8) {
        float inv_det = 1.0 / det;
        float3 svec = ray_o - wp0;
        b1 = saturate(dot(svec, hvec) * inv_det);
        float3 qvec = cross(svec, e1);
        b2 = saturate(dot(ray_d, qvec) * inv_det);
        float bsum = b1 + b2;
        if (bsum > 1.0) { b1 /= bsum; b2 /= bsum; }
    }
    float b0 = max(0.0, 1.0 - b1 - b2);
    float3 wp = wp0 * b0 + wp1 * b1 + wp2 * b2;
    float3 wn = normalize(wn0 * b0 + wn1 * b1 + wn2 * b2);
    float2 tuv = uv0 * b0 + uv1 * b1 + uv2 * b2;
    if (dot(wn, -ray_d) < 0.0) wn = -wn;

    // Companion SVT tile feedback
    if (vubo.flags1.z != 0u && ((tid.x & 7u) == 0u) && ((tid.y & 7u) == 0u)) {
        uint tx = ((uint)floor(abs(wp.x) * 0.5)) & 15u;
        uint tz = ((uint)floor(abs(wp.z) * 0.5)) & 15u;
        uint tile_id = ((((uint)inst.mat_extra.z) & 3u) << 8) | (tz << 4) | tx;
        InterlockedAdd(svt_feedback[tile_id & 1023u], 1u);
    }

    float3 albedo; float rough; float metal; float3 N; float puddle;
    eval_material(inst, wp, wn, tuv, lubo.params0.x, lubo.cam_pos_time.w, albedo, rough, metal, N, puddle);

    float4 vp_view = mul_rows(lubo.view_r, float4(wp, 1.0));
    float view_z = max(-vp_view.z, 0.05);
    apply_decals(uv, view_z, wp, N, albedo, rough, metal);

    // Exact 2D screen-space motion vector (prev_uv - cur_uv)
    float4 prev_clip = mul_rows(lubo.prev_vp_r, float4(wp, 1.0));
    float2 prev_uv = (prev_clip.w > 1e-4) ? ((prev_clip.xy / prev_clip.w) * 0.5 + 0.5) : uv;

    out_gbuf_albedo[tid.xy] = float4(albedo, metal);
    out_gbuf_normal[tid.xy] = float4(N, rough);
    out_gbuf_world[tid.xy]  = float4(wp, view_z);
    out_gbuf_motion[tid.xy] = float4(prev_uv - uv, win_z, puddle);
}
