// SPDX-License-Identifier: Apache-2.0
// M6 Reverse-Z Hi-Z Pyramid Builder + Visibility Buffer Deferred PBR Shading,
// Triplanar/Vertex Material Blending, Clustered Projected PBR Decals (M25 salvage),
// SVT Virtual Texture Tile Feedback & M4 Hillaire Physical Sky + Aerial Perspective.

struct VisBufUniforms {
    float4 view_r[4];
    float4 proj_r[4];
    float4 vp_r[4];
    float4 inv_vp_r[4];
    float4 frustum_planes[6];
    float4 cam_pos_fov;
    float4 screen_params;
    float4 lod_and_disp;
    float4 decal_depth;       // x=near, y=far, z=slices/ln(far/near), w=ln(near)
    float4 sun_dir_intensity;
    uint4  flags0;
    uint4  flags1;            // x=disp, y=decals, z=svt, w=debug_mode
    uint4  counts;
    uint4  frame_info;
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
    float4 pbr_params;  // roughness, metallic, normal_strength, edge_fade
    float4 fade_flags;  // cos_start, cos_end, packed_flags, layer_mask
};

struct GpuDecalClusterHeader {
    uint offset;
    uint count;
};

static const uint kPageWords = 16384u;
static const float kPi = 3.14159265359;

// =========================================================================
// Visibility Buffer Deferred PBR Shading Pass Bindings (Set 0)
// =========================================================================
[[vk::binding(0, 0)]] ConstantBuffer<VisBufUniforms> ubo;
[[vk::binding(1, 0)]] StructuredBuffer<GpuVisInstance> instances;
[[vk::binding(2, 0)]] StructuredBuffer<GpuClusterDesc> clusters;
[[vk::binding(3, 0)]] StructuredBuffer<uint> vram_page_pool;
[[vk::binding(4, 0)]] StructuredBuffer<GpuVisibleCluster> hw_visible;
[[vk::binding(5, 0)]] StructuredBuffer<GpuVisibleCluster> sw_visible;
[[vk::binding(6, 0)]] Texture2D<float4> hw_vis_tex;
[[vk::binding(7, 0)]] Texture2D<float> hw_depth_tex;
[[vk::binding(8, 0)]] StructuredBuffer<uint> sw_depth_buf;
[[vk::binding(9, 0)]] StructuredBuffer<uint> sw_vis_buf;
[[vk::binding(10, 0)]] StructuredBuffer<GpuDecalRecord> decal_records;
[[vk::binding(11, 0)]] StructuredBuffer<GpuDecalClusterHeader> decal_headers;
[[vk::binding(12, 0)]] StructuredBuffer<uint> decal_indices;
[[vk::binding(13, 0)]] RWStructuredBuffer<uint> svt_feedback;
[[vk::binding(14, 0)]] Texture2D<float4> atmo_sky_lut;
[[vk::binding(15, 0)]] Texture3D<float4> atmo_aerial_lut;
[[vk::binding(16, 0)]] SamplerState linear_sampler;
[[vk::binding(17, 0)]] RWTexture2D<float4> out_hdr;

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

float3 hash_color(uint x) {
    x = ((x >> 16) ^ x) * 0x45d9f3bu;
    x = ((x >> 16) ^ x) * 0x45d9f3bu;
    x = (x >> 16) ^ x;
    return float3(
        0.18 + 0.78 * float(x & 255u) / 255.0,
        0.18 + 0.78 * float((x >> 8) & 255u) / 255.0,
        0.18 + 0.78 * float((x >> 16) & 255u) / 255.0);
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
    float a = hash21(i);
    float b = hash21(i + float2(1.0, 0.0));
    float c = hash21(i + float2(0.0, 1.0));
    float d = hash21(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float fbm2(float2 p) {
    float s = 0.0;
    float a = 0.5;
    [unroll]
    for (int i = 0; i < 4; ++i) {
        s += a * value_noise(p);
        p *= 2.07;
        a *= 0.5;
    }
    return s;
}

float3 sample_sky(float3 dir) {
    float u = 0.5 + atan2(dir.z, dir.x) / (2.0 * kPi);
    float v = 0.5 - asin(clamp(dir.y, -1.0, 1.0)) / kPi;
    float3 sky = atmo_sky_lut.SampleLevel(linear_sampler, float2(u, saturate(v)), 0.0).rgb;
    if (dot(sky, sky) < 1e-6) {
        // Fallback physical gradient if sky LUT was not initialized yet.
        float t = saturate(dir.y * 0.5 + 0.5);
        sky = lerp(float3(0.55, 0.68, 0.85), float3(0.12, 0.28, 0.62), pow(t, 0.6));
    }
    return sky;
}

// Layered triplanar + height/slope material blending (stone, curved roof tile, timber, moss).
void eval_triplanar_material(GpuVisInstance inst, float3 wp, float3 wn, float2 uv,
                             out float3 albedo, out float rough, out float metal, out float3 n_out) {
    albedo = inst.base_color.rgb;
    rough = clamp(inst.base_color.w, 0.06, 0.98);
    metal = clamp(inst.mat_extra.x, 0.0, 1.0);
    n_out = wn;

    uint style = (uint)inst.mat_extra.z;
    float3 bw = pow(abs(wn), float3(4.0, 4.0, 4.0));
    bw /= max(bw.x + bw.y + bw.z, 1e-4);
    float tri_n = bw.x * fbm2(wp.yz * 1.8) + bw.y * fbm2(wp.xz * 1.8) + bw.z * fbm2(wp.xy * 1.8);
    float fine_n = bw.x * fbm2(wp.yz * 7.5) + bw.y * fbm2(wp.xz * 7.5) + bw.z * fbm2(wp.xy * 7.5);

    if (style == 0u || style == 5u) {
        // Carved stone masonry with mortar joints & subtle upward-facing moss blend.
        float cy = smoothstep(0.04, 0.14, abs(sin(wp.y * 5.0)));
        float cx = smoothstep(0.04, 0.14, abs(sin((wp.x + wp.z) * 2.8 + floor(wp.y * 1.6) * 1.57)));
        float mortar = min(cx, cy);
        float3 stone = albedo * lerp(0.58, 1.08, mortar) * lerp(0.84, 1.14, tri_n);
        float moss_mask = smoothstep(0.55, 0.88, wn.y) * smoothstep(0.42, 0.72, tri_n);
        float3 moss = float3(0.11, 0.23, 0.08) * lerp(0.75, 1.25, fine_n);
        albedo = lerp(stone, moss, moss_mask * 0.55);
        rough = lerp(clamp(rough + (1.0 - mortar) * 0.18, 0.15, 0.96), 0.92, moss_mask * 0.55);
    } else if (style == 1u) {
        // Asian glazed ceramic roof tiles with rib shading & weathered ridge patina.
        float flute = 0.5 + 0.5 * sin(uv.x * 28.0);
        float course = smoothstep(0.05, 0.20, frac(uv.y * 5.5));
        albedo = albedo * lerp(0.72, 1.15, flute) * lerp(0.78, 1.04, course);
        rough = clamp(rough * lerp(0.75, 1.25, tri_n), 0.18, 0.78);
    } else if (style == 2u) {
        // Lacquered cedar timber pillars & brackets with fine wood grain.
        float grain = fbm2(float2(uv.x * 4.0, uv.y * 22.0));
        albedo = albedo * lerp(0.76, 1.12, grain);
        rough = clamp(rough + (grain - 0.5) * 0.18, 0.20, 0.85);
    } else if (style == 3u) {
        // Warm aged bronze / lantern trim.
        albedo = albedo * lerp(0.85, 1.15, fine_n);
        rough = clamp(rough + (tri_n - 0.5) * 0.25, 0.16, 0.72);
    } else if (style == 4u) {
        // Layered mountain basalt cliff + mossy terrace ledges.
        float strata = 0.5 + 0.5 * sin(wp.y * 3.8 + tri_n * 3.5);
        float3 rock = albedo * lerp(0.65, 1.12, strata) * lerp(0.82, 1.15, fine_n);
        float grass = smoothstep(0.65, 0.92, wn.y) * smoothstep(0.32, 0.65, tri_n);
        albedo = lerp(rock, float3(0.13, 0.24, 0.09), grass * 0.75);
        rough = lerp(0.88, 0.94, grass);
    }
}

// Evaluates clustered projected PBR decals (salvaged from legacy SAGE M25).
uint apply_clustered_decals(float2 uv_screen, float view_z, float3 wp, float3 wn,
                            inout float3 albedo, inout float rough, inout float metal) {
    if (ubo.flags1.y == 0u || ubo.counts.z == 0u) return 0u;
    if (view_z <= ubo.decal_depth.x || view_z >= ubo.decal_depth.y) return 0u;

    uint cx = min(15u, (uint)(saturate(uv_screen.x) * 16.0));
    uint cy = min(8u,  (uint)(saturate(uv_screen.y) * 9.0));
    float zf = (log(max(view_z, ubo.decal_depth.x)) - ubo.decal_depth.w) * ubo.decal_depth.z;
    uint cz = min(23u, (uint)max(0.0, zf));
    uint cid = (cz * 9u + cy) * 16u + cx;

    GpuDecalClusterHeader hdr = decal_headers[cid];
    uint hits = 0u;
    // Walk backwards so higher-priority decals (stored first) blend last!
    for (int k = (int)hdr.count - 1; k >= 0; --k) {
        uint did = decal_indices[hdr.offset + (uint)k];
        GpuDecalRecord rec = decal_records[did];

        float4 hp = float4(wp, 1.0);
        float3 local_p = float3(dot(rec.inv_row0, hp), dot(rec.inv_row1, hp), dot(rec.inv_row2, hp));
        float3 ap = abs(local_p);
        if (ap.x > 0.5 || ap.y > 0.5 || ap.z > 0.5) continue;

        float ef = max(rec.pbr_params.w, 0.01);
        float3 edge = saturate((0.5 - ap) / ef);
        float fade = edge.x * edge.y * edge.z;

        // Grazing angle fade along decal projection axis (local Y).
        float3 proj_dir = normalize(rec.inv_row1.xyz);
        float ndot = abs(dot(wn, proj_dir));
        float angle_fade = smoothstep(rec.fade_flags.y, rec.fade_flags.x, ndot);

        uint packed = asuint(rec.fade_flags.z);
        uint ch_mask = packed & 0xFFu;
        uint pattern = (packed >> 8) & 0xFFu;
        float2 duv = local_p.xz + 0.5;
        float pat = 1.0;
        if (pattern == 0u) {
            // Organic creeping moss / lichen decal
            float n = fbm2(duv * 7.5 + float(did) * 1.37);
            pat = smoothstep(0.32, 0.68, n) * smoothstep(0.52, 0.20, length(local_p.xz));
        } else if (pattern == 1u) {
            // Stone weathering / fracture stain
            float n = fbm2(duv * 11.0);
            pat = smoothstep(0.42, 0.74, n);
        } else if (pattern == 2u) {
            // Radial scorch / battle mark
            float r = length(local_p.xz) * 2.0;
            pat = saturate(1.0 - r * r) * lerp(0.65, 1.0, fbm2(duv * 9.0));
        } else {
            // Rain-damp streak
            pat = smoothstep(0.25, 0.75, fbm2(float2(duv.x * 12.0, duv.y * 3.0)));
        }

        float w = saturate(rec.tint_opacity.w * fade * angle_fade * pat);
        if (w <= 1e-3) continue;
        ++hits;

        if ((ch_mask & 1u) != 0u) albedo = lerp(albedo, rec.tint_opacity.rgb, w);
        if ((ch_mask & 2u) != 0u) rough = lerp(rough, rec.pbr_params.x, w);
        if ((ch_mask & 4u) != 0u) metal = lerp(metal, rec.pbr_params.y, w);
    }
    return hits;
}

float3 shade_pbr(float3 wp, float3 N, float3 V, float3 albedo, float rough, float metal) {
    float3 L = normalize(ubo.sun_dir_intensity.xyz);
    float3 H = normalize(V + L);
    float NdotL = max(dot(N, L), 0.0);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = max(dot(N, H), 0.0);
    float VdotH = max(dot(V, H), 0.0);

    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metal);
    float a = max(rough * rough, 0.015);
    float a2 = a * a;
    float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
    float D = a2 / (kPi * denom * denom + 1e-6);
    float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    float G = (NdotV / (NdotV * (1.0 - k) + k)) * (NdotL / (NdotL * (1.0 - k) + k));
    float3 F = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);

    float3 spec = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    float3 kD = (1.0 - F) * (1.0 - metal);
    float3 sun_col = float3(1.00, 0.93, 0.80) * max(ubo.sun_dir_intensity.w * 0.14, 1.4);

    // Subtle procedural height/crevice AO so courtyard arches & pagoda eaves pop with depth.
    float hemi_ao = lerp(0.45, 1.0, saturate(N.y * 0.5 + 0.5)) * lerp(0.75, 1.0, saturate(wp.y * 0.08 + 0.35));
    float3 sky_amb = sample_sky(N) * 0.55;
    float3 R = reflect(-V, N);
    float3 sky_refl = sample_sky(R) * lerp(0.9, 0.25, rough);

    float3 direct = (kD * albedo / kPi + spec) * sun_col * NdotL;
    float3 indirect = (kD * albedo * sky_amb + F * sky_refl * 0.45) * hemi_ao;

    // Warm courtyard lantern fill light pulsing subtly near central pagoda base.
    float3 lantern_pos = float3(0.0, 2.4, 7.5);
    float3 to_l = lantern_pos - wp;
    float d2 = dot(to_l, to_l) + 4.0;
    float3 ldir = normalize(to_l);
    float lndotl = max(dot(N, ldir), 0.0);
    float3 lantern_col = float3(1.0, 0.56, 0.18) * (18.0 / d2);
    direct += (kD * albedo / kPi) * lantern_col * lndotl;

    return direct + indirect;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void shade_main(uint3 tid : SV_DispatchThreadID) {
    uint w = (uint)ubo.screen_params.x;
    uint h = (uint)ubo.screen_params.y;
    if (tid.x >= w || tid.y >= h) return;

    float2 uv = (float2(tid.xy) + 0.5) * ubo.screen_params.zw;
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

    // Reconstruct world ray direction for sky & perspective-correct barycentrics.
    float4 p_near = mul_rows(ubo.inv_vp_r, float4(ndc, 1.0, 1.0));
    float4 p_far  = mul_rows(ubo.inv_vp_r, float4(ndc, 0.001, 1.0));
    float3 ray_o = ubo.cam_pos_fov.xyz;
    float3 ray_d = normalize(p_far.xyz / p_far.w - p_near.xyz / p_near.w);

    if (vis_id == 0u || win_z <= 0.0) {
        // Sky background from M4 Hillaire physical sky LUT + solar disc.
        float3 sky = sample_sky(ray_d);
        float sun_cos = dot(ray_d, normalize(ubo.sun_dir_intensity.xyz));
        if (sun_cos > 0.9994) sky += float3(1.0, 0.92, 0.78) * 14.0;
        out_hdr[tid.xy] = float4(sky, 1.0);
        return;
    }

    bool is_sw_pixel = (vis_id & 0x80000000u) != 0u;
    uint packed_id = vis_id & 0x7FFFFFFFu;
    uint tri_id = packed_id & 0x7Fu;
    uint vis_slot = (packed_id >> 7) - 1u;

    GpuVisibleCluster vc = is_sw_pixel ? sw_visible[vis_slot] : hw_visible[vis_slot];
    GpuVisInstance inst = instances[vc.instance_id];
    GpuClusterDesc c = clusters[vc.cluster_id];

    // Fetch exact triangle vertices from the 64 KiB physical VRAM Page Pool!
    uint packed_tri = vram_page_pool[vc.physical_slot * kPageWords + c.tri_word_off + tri_id];
    uint i0 = packed_tri & 0xFFu;
    uint i1 = (packed_tri >> 8) & 0xFFu;
    uint i2 = (packed_tri >> 16) & 0xFFu;

    float3 lp0, ln0, lp1, ln1, lp2, ln2;
    float2 uv0, uv1, uv2;
    fetch_vertex(vc.physical_slot, c.vertex_word_off, i0, lp0, ln0, uv0);
    fetch_vertex(vc.physical_slot, c.vertex_word_off, i1, lp1, ln1, uv1);
    fetch_vertex(vc.physical_slot, c.vertex_word_off, i2, lp2, ln2, uv2);

    float3 wp0 = transform_point(inst, lp0), wn0 = transform_normal(inst, ln0);
    float3 wp1 = transform_point(inst, lp1), wn1 = transform_normal(inst, ln1);
    float3 wp2 = transform_point(inst, lp2), wn2 = transform_normal(inst, ln2);

    // Analytic perspective-correct barycentrics via ray-triangle intersection (exact for both HW & SW!).
    float3 e1 = wp1 - wp0;
    float3 e2 = wp2 - wp0;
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

    // Record Sparse Virtual Texture (SVT) tile request every 8x8 pixel block!
    if (ubo.flags1.z != 0u && ((tid.x & 7u) == 0u) && ((tid.y & 7u) == 0u)) {
        uint tx = ((uint)floor(abs(wp.x) * 0.5)) & 15u;
        uint tz = ((uint)floor(abs(wp.z) * 0.5)) & 15u;
        uint style_page = ((uint)inst.mat_extra.z) & 3u;
        uint tile_id = (style_page << 8) | (tz << 4) | tx;
        InterlockedAdd(svt_feedback[tile_id & 1023u], 1u);
    }

    uint lod = (c.counts_and_lod >> 16) & 0xFFu;
    uint dbg = ubo.flags1.w;

    float3 albedo; float rough; float metal; float3 N;
    eval_triplanar_material(inst, wp, wn, tuv, albedo, rough, metal, N);

    float4 view_p = mul_rows(ubo.view_r, float4(wp, 1.0));
    float view_z = max(-view_p.z, 0.05);
    uint decal_hits = apply_clustered_decals(uv, view_z, wp, N, albedo, rough, metal);

    float3 color;
    if (dbg == 1u) {
        // Nanite-style per-cluster debug view
        color = hash_color(vc.cluster_id * 1664525u + vc.instance_id * 1013904223u);
    } else if (dbg == 2u) {
        // Per-triangle debug view
        color = hash_color(vis_id * 2654435761u);
    } else if (dbg == 3u) {
        // DAG LOD level heatmap (0=green, 1=cyan, 2=yellow, 3=orange, 4+=red)
        float3 palette[5] = {
            float3(0.12, 0.85, 0.25),
            float3(0.15, 0.78, 0.92),
            float3(0.95, 0.85, 0.15),
            float3(0.98, 0.45, 0.10),
            float3(0.92, 0.12, 0.18)
        };
        color = palette[min(lod, 4u)];
    } else if (dbg == 4u) {
        // VRAM Page Residency view (Green=resident fine page, Amber=coarse HLOD fallback, Cyan=Pass2 disoccluded)
        bool is_fallback = (vc.flags & 4u) != 0u;
        bool is_pass2 = (vc.flags & 8u) != 0u;
        color = is_fallback ? float3(0.98, 0.62, 0.08) : (is_pass2 ? float3(0.12, 0.88, 0.95) : float3(0.15, 0.85, 0.35));
    } else if (dbg == 5u) {
        // HW vs SW Rasterizer path view (Blue=HW Indirect Raster, Magenta=Compute SW Micro-Raster)
        color = is_sw_pixel ? float3(0.95, 0.18, 0.82) : float3(0.18, 0.48, 0.96);
    } else if (dbg == 6u) {
        // Adaptive Compute Micro-Displacement view
        bool disp = (vc.flags & 2u) != 0u;
        float dist_fade = saturate(1.0 - smoothstep(14.0, 32.0, length(wp - ray_o)));
        color = disp ? lerp(float3(0.12, 0.18, 0.30), float3(1.0, 0.32, 0.10), dist_fade) : float3(0.10, 0.12, 0.15);
    } else if (dbg == 7u) {
        // Clustered Projected PBR Decal density view
        color = (decal_hits > 0u) ? lerp(float3(0.15, 0.90, 0.45), float3(1.0, 0.25, 0.15), saturate(float(decal_hits - 1u) * 0.33))
                                  : albedo * 0.35;
    } else {
        // Full Lit Deferred PBR + M4 Hillaire 3D Aerial Perspective!
        color = shade_pbr(wp, N, -ray_d, albedo, rough, metal);
        float slice_z = saturate(view_z / 96.0);
        float4 aerial = atmo_aerial_lut.SampleLevel(linear_sampler, float3(uv, slice_z), 0.0);
        if (aerial.a > 0.001) {
            color = color * aerial.a + aerial.rgb * 0.35;
        } else {
            // Subtle distance haze fallback
            float haze = 1.0 - exp(-view_z * 0.0045);
            color = lerp(color, sample_sky(ray_d) * 0.85, haze * 0.65);
        }
    }

    out_hdr[tid.xy] = float4(color, 1.0);
}
