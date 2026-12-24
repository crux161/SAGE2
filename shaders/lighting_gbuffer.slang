// SPDX-License-Identifier: Apache-2.0
// M7 Visibility Buffer -> G-Buffer, Rain-Slicked Wetness Puddles, Clustered M25 Decals & 2D Motion Vectors.

#ifdef SAGE2_WORLD
#define SAGE2_WORLD_SET
#include "world_common.slangh"
#endif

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

#ifdef SAGE2_WORLD
struct Surface { float3 albedo; float rough; float metal; float3 n; float puddle; };

float detail_fade(float view_z, float feature_m) { // 1 while a feature spans more than ~2 pixels
    float px = view_z * 2.0 / (vubo.cam_pos_fov.w * vubo.screen_params.y);
    return saturate(feature_m / max(px * 2.0, 1e-4) - 0.5);
}
float ground_bump(float2 p, int cells) { return wnoise(p, cells) * 0.62 + wnoise(p + 53.0, cells * 2) * 0.38; }
float3 bump_normal(float3 n, float2 p, int cells, float amount) {
    float e = 128.0 / float(cells);
    float c = ground_bump(p, cells);
    return normalize(n + float3(c - ground_bump(p + float2(e, 0.0), cells), 0.0, c - ground_bump(p + float2(0.0, e), cells)) * amount);
}
// Rock reads as fractured strata: warped bedding planes, joints and grain on three axes.
float3 rock_color(float3 wp, float3 n, float view_z, float3 base, out float height) {
    float3 w = pow(abs(n), 4.0); w /= max(w.x + w.y + w.z, 1e-4);
    float broad = w.x * wfbm(wp.zy, 48) + w.y * wfbm(wp.xz, 48) + w.z * wfbm(wp.xy, 48);
    float grain = w.x * wfbm(wp.zy, 640) + w.y * wfbm(wp.xz, 640) + w.z * wfbm(wp.xy, 640);
    float warp = wfbm(wp.xz, 24) * 9.0 + broad * 2.0;
    float bed = wnoise(float2(wp.y + warp, 7.0), 192) * 0.65 + wnoise(float2(wp.y * 1.0 + warp, 71.0), 768) * 0.35;
    float joint = smoothstep(0.0, 0.10, abs(wnoise(wp.xz + float2(warp, 0.0), 128) - 0.5));
    float f = detail_fade(view_z, 0.4);
    height = bed * 0.6 + grain * 0.4;
    float3 c = base * lerp(0.62, 1.34, bed) * lerp(1.0, lerp(0.75, 1.22, grain), f);
    c = lerp(c, c * float3(1.10, 0.98, 0.84), smoothstep(0.42, 0.72, broad));
    return c * lerp(1.0, lerp(0.70, 1.0, joint), smoothstep(0.50, 0.25, n.y)); // joints are upright: on slopes they would draw rings
}
// Coursed paving, 0.5 x 1 m slabs. 512 columns and 256 rows make up one 256 m lattice cell.
float slab_hash(float2 q, int salt) { return wfrac_hash(int2(int(floor(q.x)) & 511, (int(floor(q.y)) & 255) + salt * 256), 1024); } // salt 0 to 3
float2 slab_cell(float2 p) {
    float2 q = p * float2(2.0, 1.0);
    q.x += (int(floor(q.y)) & 1) != 0 ? 0.5 : 0.0;
    return q;
}
float3 paving_color(float2 p, float view_z, float fine) {
    float2 q = slab_cell(p);
    // Joints are 2 cm on every side of a slab, whichever way it runs.
    float2 g = abs(frac(q) - 0.5);
    float joint = lerp(1.0, smoothstep(0.5, 0.455, max(g.x, 0.5 - (0.5 - g.y) * 2.0)), detail_fade(view_z, 0.05));
    float slab = lerp(0.5, slab_hash(q, 0), detail_fade(view_z, 0.8));
    float3 c = kSplatColor[5] * lerp(0.74, 1.14, slab) * lerp(float3(1.04, 1.0, 0.94), float3(0.95, 1.0, 1.05), slab_hash(q, 1));
    return c * lerp(0.42, 1.0, joint) * lerp(0.85, 1.12, fine);
}
// Retaining walls: battered courses of roughly 1.1 x 0.75 m blocks, projected along the face.
// Returns the bulge of a block (0 in the joint, 1 on its face); tint and slope come along.
float wall_block(float2 p, float view_z, out float tint, out float2 slope) {
    p += (float2(wnoise(p, 200), wnoise(p.yx + 71.0, 200)) - 0.5) * float2(0.25, 0.34); // hand-laid: courses rise and sag
    float2 q = p * float2(240.0 / 256.0, 340.0 / 256.0);
    int row = ((int(floor(q.y)) % 340) + 340) % 340;
    q.x += wfrac_hash(int2(row, 17), 340);
    float i = floor(q.x), f = q.x - i;
    int col = ((int(i) % 240) + 240) % 240;
    float a = 0.66 * (wfrac_hash(int2(col, row + 400), 4096) - 0.5), b = 1.0 + 0.66 * (wfrac_hash(int2((col + 1) % 240, row + 400), 4096) - 0.5);
    if (f < a) { b = a; a = -1.0 + 0.66 * (wfrac_hash(int2((col + 239) % 240, row + 400), 4096) - 0.5); col = (col + 239) % 240; }
    else if (f > b) { a = b; b = 2.0 + 0.66 * (wfrac_hash(int2((col + 2) % 240, row + 400), 4096) - 0.5); col = (col + 1) % 240; }
    float2 d = float2(min(f - a, b - f) * 1.07, min(frac(q.y), 1.0 - frac(q.y)) * 0.75); // metres to the nearest joint
    float near = detail_fade(view_z, 0.12);
    tint = lerp(0.5, wfrac_hash(int2(col, row + 900), 4096), detail_fade(view_z, 1.2));
    float2 face = smoothstep(0.015, 0.11, d);
    slope = float2(f - a < b - f ? -1.0 : 1.0, frac(q.y) < 0.5 ? -1.0 : 1.0) * (1.0 - face) * near;
    return lerp(0.86, face.x * face.y, near);
}
float3 wall_color(float3 wp, inout float3 n, float view_z, float damp) {
    float2 side = pow(abs(n.xz), 8.0); side /= max(side.x + side.y, 1e-6);
    float3 c = 0.0, bend = 0.0;
    float broad = wfbm(wp.xz + wp.y, 40), fine = wfbm(float2(wp.x + wp.z, wp.y), 900);
    [unroll] for (int k = 0; k < 2; ++k) {
        float weight = k == 0 ? side.x : side.y;
        if (weight < 0.02) continue;
        float tint; float2 slope;
        float bulge = wall_block(float2(k == 0 ? wp.z : wp.x, wp.y), view_z, tint, slope);
        float3 stone = lerp(float3(0.112, 0.106, 0.098), float3(0.215, 0.200, 0.176), tint) * lerp(0.72, 1.20, broad) * lerp(0.74, 1.20, fine);
        c += stone * lerp(0.26, 1.0, bulge) * weight;
        bend += float3(k == 0 ? 0.0 : slope.x, slope.y, k == 0 ? slope.x : 0.0) * weight;
    }
    n = normalize(n + bend * 0.55);
    // Rain carries soil down the face; moss takes the damp courses and joints.
    float streak = smoothstep(0.45, 0.75, wnoise(float2(wp.x + wp.z, wp.y * 0.12), 420));
    c *= lerp(1.0, 0.72, streak);
    return lerp(c, float3(0.060, 0.078, 0.028), smoothstep(0.52, 0.74, broad) * 0.55 * damp);
}

Surface terrain_material(float3 wp, float3 n, float view_z, bool island) {
    Splat splat;
    uint first = view_z > 700.0 ? 2u : view_z > 170.0 ? 1u : 0u;
    if (island || !surf_splat(wp.xz, first, splat)) {
        float top = smoothstep(0.60, 0.80, n.y);
        splat = splat_of(float4(0.0, top, 0.0, 1.0 - top), 0.0);
    }
    float4 a = splat.a, b = splat.b, over = splat.c;
    // The paved channel falls evenly from 1 on the road's centre line to 0 at 9.6 m; a town square is 0.72.
    float edge = b.y + (wfbm(wp.xz, 220) - 0.5) * 0.20;
    float2 slab_q = slab_cell(wp.xz);
    float kept = smoothstep(0.50, 0.53, b.y + (slab_hash(slab_q, 2) - 0.62) * 0.16 + (wnoise(wp.xz, 96) - 0.5) * 0.07); // whole slabs are missing at the rim
    float shoulder = smoothstep(0.10, 0.34, edge);
    float masonry = smoothstep(0.90, 0.78, n.y) * smoothstep(0.42, 0.62, b.y);
    a *= 1.0 - shoulder * 0.94; b.x *= 1.0 - shoulder * 0.75;
    float gravel = (1.0 - kept) * smoothstep(0.22, 0.46, edge);
    b.z = max(b.z * (1.0 - shoulder), shoulder * (1.0 - kept) * (1.0 - gravel * 0.75));
    float centre_m = (1.0 - b.y) * 9.6; // metres from the centre line
    float wear = (exp(-pow((centre_m - 1.7) / 0.42, 2.0)) + exp(-pow((centre_m - 3.2) / 0.42, 2.0))) * saturate(b.y * 4.0) * lerp(0.4, 1.0, wfbm(wp.xz, 60));
    float paved = b.y;
    b.y = kept;
    // Slope overrides the blurred splat so cliffs stay rock right up to the edge.
    float steep = smoothstep(0.80, 0.62, n.y) * (1.0 - smoothstep(0.42, 0.62, paved));
    b.y *= 1.0 - steep; gravel *= 1.0 - steep;
    // Where the ground beside is deep soil, a bank up to about 50 degrees is a cut through that soil, not a cliff.
    float earth = steep * smoothstep(0.52, 0.66, n.y) * saturate(1.0 - a.w * 1.5) * (1.0 - b.x) * smoothstep(0.35, 0.75, a.y + a.z);
    a.xyz *= 1.0 - steep; b.xz *= 1.0 - steep; a.w = max(a.w, steep - earth);
    b.z = max(b.z, earth * 0.75); a.y = max(a.y, earth * lerp(0.25, 0.95, wfbm(wp.xz, 90)));
    over *= float4(1.0 - steep, 1.0 - steep * 0.6, 1.0 - steep, 1.0 - steep) * (1.0 - shoulder);

    float macro = wfbm(wp.xz, 12), meso = wfbm(wp.xz, 160), fine = wfbm(wp.xz, 1536);
    float f1 = detail_fade(view_z, 0.8), f2 = detail_fade(view_z, 0.10);
    meso = lerp(0.5, meso, f1); fine = lerp(0.5, fine, f2);
    // Height-aware blend: each material's own relief decides where it wins.
    float h[7] = { 0.35 + fine * 0.3, 0.40 + meso * 0.6, 0.35 + fine * 0.5, 0.45 + meso * 0.5, 0.50 + meso * 0.35, 0.40 + fine * 0.2, 0.30 + fine * 0.35 };
    float w[7] = { a.x, a.y, a.z, a.w, b.x, b.y, b.z };
    float top = 0.0, sum = 0.0;
    for (uint i = 0u; i < 7u; ++i) if (w[i] > 0.004) top = max(top, w[i] + h[i] * 0.45);
    for (uint j = 0u; j < 7u; ++j) { w[j] = w[j] > 0.004 ? max(w[j] + h[j] * 0.45 - top + 0.22, 0.0) : 0.0; sum += w[j]; }

    float rock_h;
    float3 c[7];
    c[0] = kSplatColor[0] * lerp(0.80, 1.15, meso) * lerp(0.86, 1.12, fine);
    c[1] = lerp(kSplatColor[1] * float3(0.72, 0.86, 0.80), float3(0.175, 0.160, 0.058), smoothstep(0.38, 0.72, macro * 0.6 + meso * 0.4)) * lerp(0.62, 1.30, fine);
    c[2] = lerp(kSplatColor[2], kNeedleColor, saturate(over.x * 1.2 - 0.1)) * lerp(0.80, 1.12, meso) * lerp(0.50, 1.45, fine); // broad litter or needles
    c[3] = w[3] > 0.0 ? rock_color(wp, n, view_z, kSplatColor[3] * lerp(0.80, 1.18, macro), rock_h) : kSplatColor[3];
    c[4] = kSplatColor[4] * lerp(0.93, 1.03, meso);
    c[6] = kSplatColor[6] * lerp(0.72, 1.20, meso) * lerp(0.72, 1.25, fine);
    c[5] = paving_color(wp.xz, view_z, fine) * lerp(1.0, 0.76, wear);

    float rough_k[7] = { 0.88, 0.92, 0.94, 0.86, 0.62, 0.78, 0.95 };
    Surface s; s.albedo = 0.0; s.rough = 0.0; s.metal = 0.0; s.puddle = 0.0;
    for (uint k = 0u; k < 7u; ++k) { s.albedo += c[k] * w[k]; s.rough += rough_k[k] * w[k]; }
    s.albedo /= max(sum, 1e-4); s.rough /= max(sum, 1e-4);
    float soft = (w[4] + w[0] + w[5] * 1.25) / max(sum, 1e-4); // sand, snow and dressed slabs
    // Crushed stone between the slabs and the verge.
    float3 pebble = lerp(kSplatColor[6], kSplatColor[5], 0.45 + 0.4 * lerp(0.5, wnoise(wp.xz, 2900), f2)) * lerp(0.70, 1.10, meso);
    s.albedo = lerp(s.albedo, pebble, gravel * 0.85) * lerp(1.0, 0.88, wear * (1.0 - kept));
    // Scree: angular stones of a hand to a head in size, small soil between them.
    float stones = 0.0;
    if (over.w > 0.01) {
        stones = smoothstep(0.30, 0.62, over.w + (meso - 0.5) * 0.8);
        float block = lerp(0.5, wnoise(wp.xz + 17.0, 900), detail_fade(view_z, 0.3)), chip = lerp(0.5, wnoise(wp.xz + 5.0, 2600), f2);
        float3 rubble = kSplatColor[3] * lerp(0.62, 1.22, block) * lerp(0.72, 1.20, chip) * lerp(0.86, 1.10, macro);
        s.albedo = lerp(s.albedo, rubble, stones * 0.92); s.rough = lerp(s.rough, 0.90, stones); soft *= 1.0 - stones;
    }
    // Moss swells over damp ground in cushions; mud lies in the lowest places.
    float moss = smoothstep(0.40, 0.66, over.y + (meso - 0.5) * 0.9 + (macro - 0.5) * 0.5) * (1.0 - b.x);
    s.albedo = lerp(s.albedo, kMossColor * lerp(0.62, 1.30, fine) * lerp(0.80, 1.20, meso), moss * 0.88); s.rough = lerp(s.rough, 0.95, moss);
    float mud = smoothstep(0.28, 0.55, over.z + (0.5 - meso) * 0.7);
    s.albedo = lerp(s.albedo, kMudColor * lerp(0.80, 1.15, meso), mud * 0.9); s.rough = lerp(s.rough, 0.72, mud); soft = max(soft, mud * 0.5);
    s.n = n;
    if (stones > 0.0) s.n = bump_normal(s.n, wp.xz, 1100, 0.9 * stones * detail_fade(view_z, 0.3));
    if (f1 > 0.0) s.n = bump_normal(s.n, wp.xz, 512, lerp(0.75, 0.22, soft) * f1);
    if (f2 > 0.0) s.n = bump_normal(s.n, wp.xz, 4096, lerp(0.42, 0.12, soft) * f2);
    s.albedo *= 1.0 - 0.45 * b.w; s.rough = lerp(s.rough, 0.30, b.w * 0.8);
    if (masonry > 0.01) {
        float3 wall_n = n;
        float3 wall = wall_color(wp, wall_n, view_z, 0.55 + 0.45 * b.w);
        s.albedo = lerp(s.albedo, wall, masonry); s.n = normalize(lerp(s.n, wall_n, masonry)); s.rough = lerp(s.rough, 0.88, masonry);
    }
    return s;
}

// Alternating window bays, timber frames and lit panes; one draw covers a storey.
Surface facade_material(GpuVisInstance inst, float3 lp, float3 n, float3 ln) {
    Surface s; s.metal = 0.0; s.puddle = 0.0; s.n = n;
    float u = abs(ln.x) > abs(ln.z) ? lp.z : lp.x;
    float depth = max(abs(lp.x), abs(lp.z));
    uint seed = uint(inst.mat_extra.w);
    float bay = floor((u + 0.5) * 6.3158);
    float pane = float((uint(bay) * 73u + seed * 31u + (lp.y > 0.48 ? 17u : 0u)) % 23u) / 23.0;
    if (depth < 0.468 && abs(ln.y) < 0.5) { // recessed infill: plaster low, screens high
        bool screen = lp.y > 0.5 || pane > 0.55;
        s.albedo = screen ? float3(0.40, 0.33, 0.22) * (0.75 + 0.5 * pane) : float3(0.50, 0.46, 0.39);
        float2 lattice = abs(frac(float2((u + 0.5) * 38.0, lp.y * 14.0)) - 0.5);
        if (screen) s.albedo *= lerp(0.38, 1.0, smoothstep(0.47, 0.40, max(lattice.x, lattice.y)));
        s.rough = screen ? 0.55 : 0.88;
    } else {
        float grain = fbm2(float2(u * 60.0 + float(seed), lp.y * 6.0));
        s.albedo = inst.base_color.rgb * lerp(0.72, 1.22, grain);
        s.rough = 0.62;
    }
    return s;
}
// Buildings of the city. Their kits paint courses, boards and window rows from a trim sheet; here the same is
// drawn from the place on the wall, in metres. Detail that would shimmer fades to its mean.
void building_material(uint id, float3 op, float3 ln, float broad, float fine, float view_z, inout Surface s) {
    float3 a = abs(ln);
    float2 q = a.y > max(a.x, a.z) ? op.xz : float2(a.x > a.z ? op.z : op.x, op.y); // along the wall, up it
    if (id == 20u || id == 31u) { // coursed stone: smaller blocks in retaining walls and footings than in the citadel
        float2 block = id == 20u ? float2(0.92, 0.46) : float2(1.60, 0.80);
        float row = floor(q.y / block.y), shift = frac(row * 0.37) + 0.12 * row;
        float2 g = float2(q.x / block.x + shift, q.y / block.y), c = frac(g), edge = min(c, 1.0 - c) * block;
        float keep = detail_fade(view_z, block.y * 0.5);
        float tint = frac(sin(dot(floor(g), float2(12.9898, 78.233))) * 43758.5453);
        s.albedo *= lerp(1.0, lerp(0.70, 1.28, tint) * lerp(0.42, 1.0, smoothstep(0.0, 0.035, min(edge.x, edge.y))), keep) * lerp(0.72, 1.18, broad) * lerp(0.80, 1.18, fine);
        float moss = smoothstep(0.52, 0.74, broad) * smoothstep(6.0, -4.0, op.y);
        s.albedo = lerp(s.albedo, float3(0.060, 0.078, 0.028), moss * 0.35);
    } else if (id == 21u) { // limewash, streaked below the eaves
        float streak = smoothstep(0.50, 0.80, fbm2(float2(q.x * 2.2, q.y * 0.12)));
        s.albedo *= lerp(0.86, 1.06, broad) * lerp(1.0, 0.80, streak);
    } else if (id == 22u || id == 23u) { // lapped boards
        float lap = frac(q.y / 0.21), keep = detail_fade(view_z, 0.12);
        s.albedo *= lerp(0.80, 0.50 + 0.75 * smoothstep(0.0, 0.30, lap), keep) * lerp(0.62, 1.40, fine) * lerp(0.80, 1.20, broad);
    } else if (id == 24u) { // rows of rounded tiles running down the slope
        float2 t = a.x > a.z ? op.zx : op.xz;
        float keep = detail_fade(view_z, 0.15), wave = 0.5 + 0.5 * cos(t.x * 20.944);
        s.albedo *= lerp(0.85, 0.45 + 0.80 * wave, keep) * lerp(0.78, 1.22, broad);
        s.rough = saturate(s.rough + (broad - 0.5) * 0.25);
    } else if (id == 25u) { // bars before a dark room
        float keep = detail_fade(view_z, 0.06);
        s.albedo *= lerp(0.62, lerp(0.25, 1.25, smoothstep(0.30, 0.44, abs(frac(q.x / 0.12) - 0.5))), keep) * lerp(0.80, 1.20, fine);
    } else if (id == 30u) { // tall windows in a whitewashed wall
        float2 c = float2(frac(q.x / 1.0), frac(q.y / 3.4));
        float2 soft = max(view_z * 0.0012 / float2(1.0, 3.4), 0.01); // about a pixel
        float hole = smoothstep(0.22, 0.22 - soft.x, abs(c.x - 0.5)) * smoothstep(0.31, 0.31 - soft.y, abs(c.y - 0.5));
        float keep = detail_fade(view_z, 0.5);
        float dark = lerp(0.44 * 0.62, hole, keep);
        s.albedo = lerp(s.albedo * lerp(0.86, 1.06, broad), float3(0.030, 0.028, 0.030), dark);
        s.rough = lerp(s.rough, 0.45, dark);
    } else if (id == 28u) { s.metal = 0.85; s.albedo *= lerp(0.80, 1.12, broad); s.rough = saturate(s.rough + (broad - 0.5) * 0.25); }
    else { // iron, crimson, lit paper
        s.albedo *= lerp(0.76, 1.16, broad) * lerp(0.90, 1.10, fine);
        if (id == 26u) s.metal = 0.4;
    }
}
// Sculpted props: uv = (material, grain axis), constant over each solid part.
// The ids are MATERIALS in tools/bake_world_props.py.
Surface sculpted_material(GpuVisInstance inst, float3 op, float3 n, float3 ln, float2 uv, float view_z) {
    static const float4 kMaterial[32] = { // linear albedo, roughness; id 0 takes the instance palette
        float4(0.0, 0.0, 0.0, 0.42), float4(0.330, 0.318, 0.298, 0.86), float4(0.130, 0.083, 0.052, 0.66),
        float4(0.360, 0.255, 0.120, 0.40), float4(0.780, 0.620, 0.380, 0.70), float4(0.560, 0.520, 0.440, 0.90),
        float4(0.066, 0.082, 0.098, 0.46), float4(0.028, 0.025, 0.027, 0.30), float4(0.300, 0.285, 0.265, 0.88),
        float4(0.092, 0.120, 0.036, 0.94), float4(0.070, 0.058, 0.045, 0.95), // turf, hearting
        float4(0.150, 0.146, 0.138, 0.88), float4(0.158, 0.136, 0.108, 0.88), float4(0.116, 0.126, 0.098, 0.90), float4(0.098, 0.101, 0.104, 0.86), // fieldstone
        float4(0.092, 0.056, 0.038, 0.92), float4(0.170, 0.102, 0.056, 0.84), float4(0.200, 0.142, 0.086, 0.74), float4(0.050, 0.078, 0.034, 0.96), // bark, heartwood, polypore, moss
        float4(0.120, 0.120, 0.108, 0.90), // mossy stone
        float4(0.185, 0.176, 0.160, 0.90), float4(0.560, 0.535, 0.480, 0.88), float4(0.060, 0.050, 0.044, 0.78), float4(0.200, 0.165, 0.125, 0.82), // masonry, whitewash, charred and weathered boards
        float4(0.074, 0.084, 0.094, 0.52), float4(0.105, 0.072, 0.050, 0.70), float4(0.080, 0.058, 0.046, 0.55), float4(0.330, 0.060, 0.040, 0.62), // roof tile, lattice, iron, crimson
        float4(0.780, 0.540, 0.190, 0.36), float4(0.900, 0.640, 0.330, 0.60), float4(0.500, 0.478, 0.430, 0.86), float4(0.150, 0.146, 0.142, 0.90) }; // gold, lit paper, rows of windows, ashlar
    Surface s; s.metal = 0.0; s.puddle = 0.0; s.n = n;
    uint id = min(uint(uv.x + 0.5), 31u), axis = min(uint(uv.y + 0.5), 2u);
    float4 m = kMaterial[id];
    if (id == 0u) m = inst.base_color;
    float3 w = pow(abs(ln), 4.0); w /= max(w.x + w.y + w.z, 1e-4);
    float broad = w.x * fbm2(op.zy * 0.9) + w.y * fbm2(op.xz * 0.9) + w.z * fbm2(op.xy * 0.9);
    float near = detail_fade(view_z, 0.03);
    float3 g = op * 26.0; // sawn grain: stretched along the part, fine across it
    if (axis == 0u) g.x *= 0.06; else if (axis == 1u) g.y *= 0.06; else g.z *= 0.06;
    float fine = lerp(0.5, w.x * fbm2(g.zy) + w.y * fbm2(g.xz) + w.z * fbm2(g.xy), near);
    s.albedo = m.rgb; s.rough = m.w;
    if (id >= 20u) { building_material(id, op, ln, broad, fine, view_z, s); return s; }
    if (id >= 15u && id != 19u) { // dead wood and what grows on it
        s.albedo *= lerp(0.72, 1.24, broad) * lerp(id == 18u ? 0.70 : 0.50, id == 18u ? 1.30 : 1.50, fine);
        if (id < 17u) s.albedo = lerp(s.albedo, kMossColor, smoothstep(0.25, 0.80, n.y) * smoothstep(0.38, 0.62, broad) * 0.8);
    } else if (id >= 9u) { // turf and rubble: broad weathering, grain up close, moss on the ledges
        s.albedo *= lerp(0.70, 1.28, broad) * lerp(0.78, 1.20, fine);
        if (id == 9u) s.albedo = lerp(s.albedo, float3(0.150, 0.140, 0.052), smoothstep(0.45, 0.70, broad) * 0.7);
        else s.albedo = lerp(s.albedo, float3(0.062, 0.080, 0.030), smoothstep(0.30, 0.85, n.y) * smoothstep(0.40, 0.62, broad) * 0.6);
    } else if (id == 1u || id == 8u) { // dressed stone, lichen where rain settles
        s.albedo *= lerp(0.70, 1.22, broad) * lerp(0.86, 1.12, fine);
        float moss = smoothstep(0.35, 0.90, n.y) * smoothstep(0.42, 0.66, broad);
        s.albedo = lerp(s.albedo, float3(0.085, 0.100, 0.040), moss * 0.45);
    } else if (id == 3u) { // bronze with verdigris in the weathered patches
        float patina = smoothstep(0.38, 0.62, broad);
        s.albedo = lerp(s.albedo, float3(0.115, 0.205, 0.165), patina * 0.75);
        s.rough = lerp(s.rough, 0.72, patina); s.metal = lerp(0.80, 0.15, patina);
    } else if (id == 2u) s.albedo *= lerp(0.55, 1.45, fine) * lerp(0.80, 1.18, broad);
    else if (id == 5u) s.albedo *= lerp(0.80, 1.10, broad) * lerp(0.96, 1.04, fine);
    else { // lacquer, paint, tile, paper: worn sheen rather than pattern
        s.albedo *= lerp(0.82, 1.16, broad) * lerp(0.92, 1.08, fine);
        s.rough = saturate(s.rough + (broad - 0.5) * 0.22);
    }
    return s;
}
// Soil, moss and litter climb the lowest 20 to 50 cm of anything that stands on the ground. Bridges and
// floating islands are far above the height map, so they keep their own colour.
void ground_contact(float3 wp, float view_z, float tallest, Splat splat, inout Surface s) {
    float ground;
    if (!surf_height(wp.xz, view_z > 170.0 ? 1u : 0u, ground)) return;
    float reach = min(lerp(0.20, 0.50, wfbm(wp.xz + wp.y * 0.7, 300)), tallest), up = wp.y - ground;
    float t = saturate(1.0 - up / max(reach, 0.02));
    if (t <= 0.0 || up < -3.0) return;
    t = saturate(t * 1.5) * saturate(0.35 + 1.3 * wfbm(wp.xz + wp.y * 1.3, 900)) * detail_fade(view_z, 0.25);
    float3 soil = splat_mean(splat) * lerp(0.55, 0.95, wnoise(wp.xz + wp.y, 1400));
    s.albedo = lerp(s.albedo, soil, t * 0.85) * lerp(1.0, 0.80, t);
    s.rough = lerp(s.rough, 0.92, t); s.metal *= 1.0 - t;
    s.n = normalize(lerp(s.n, float3(0.0, 1.0, 0.0), t * 0.35));
}
// Living bark: furrows that run up the stem, wide and stringy on conifers, shallow on broadleaved trees, moss at a damp foot.
float bark_relief(float2 q, bool conifer) {
    float broad = fbm2(q * (conifer ? float2(15.0, 0.9) : float2(7.0, 3.2)));
    return smoothstep(0.28, 0.66, broad) * 0.7 + fbm2(q * float2(46.0, conifer ? 4.0 : 15.0)) * 0.3;
}
void bark_material(uint species, float3 p, float3 wn, float3 ln, float view_z, float damp, inout Surface s) {
    float near = detail_fade(view_z, 0.02);
    bool conifer = species == 0u || species == 2u || species == 4u;
    if (near > 0.0) {
        bool side = abs(ln.x) > abs(ln.z);
        float2 q = float2(side ? p.z : p.x, p.y);
        float h = bark_relief(q, conifer), e = 0.012;
        float slope = (bark_relief(q + float2(e, 0.0), conifer) - h) * (side ? -sign(ln.x) : sign(ln.z));
        float depth = conifer ? 1.0 : 0.45;
        s.albedo *= lerp(1.0, lerp(1.0 - 0.62 * depth, 1.0 + 0.45 * depth, h), near);
        float3 across = cross(float3(0.0, 1.0, 0.0), wn);
        s.n = normalize(wn - across * slope * 1.6 * depth * near);
    }
    float moss = smoothstep(0.25, 0.70, damp) * smoothstep(3.2, 0.2, p.y + 2.5 * lerp(0.5, fbm2(float2(p.x + p.z, p.y) * 1.7), near));
    s.albedo = lerp(s.albedo, kMossColor, moss * 0.8);
}
Surface prop_material(GpuVisInstance inst, float3 wp, float3 wn, float3 lp, float3 ln, float2 uv, float view_z, Splat splat) {
    uint style = uint(inst.mat_extra.z);
    Surface s; s.metal = 0.0; s.puddle = 0.0; s.n = wn;
    if (style >= 16u) {
        uint species = style - 16u;
        bool bark = uv.y < 0.0;
        s.albedo = foliage_albedo(species, inst.base_color.r, uv.x, saturate(uv.y), bark, wn.y, inst.base_color.g);
        s.rough = bark ? 0.90 : inst.base_color.w;
        s.metal = bark ? 0.0 : -1.0; // thin-leaf transmission marker
        if (bark) bark_material(species, lp * inst.base_color.b, wn, ln, view_z, splat.c.y, s);
        return s;
    }
    if (style == 12u) return facade_material(inst, lp, wn, ln);
    if (style == 9u) {
        float h;
        s.albedo = rock_color(wp, wn, view_z, inst.base_color.rgb * 0.92, h);
        // Moss where things grow, more of it on wet ground; snow settles on what faces the sky.
        float4 a = splat.a, b = splat.b;
        float patch = wfbm(wp.xz, 200), damp = saturate(0.6 * (a.y + a.z) + b.w + splat.c.y) * (1.0 - b.x);
        float moss = smoothstep(0.55, 0.85, wn.y) * smoothstep(0.46 - 0.10 * saturate(b.w + splat.c.y), 0.64, patch) * damp;
        s.albedo = lerp(s.albedo, float3(0.070, 0.095, 0.030), moss * 0.7);
        s.rough = 0.90;
        float snow = smoothstep(0.55, 0.80, wn.y + (patch - 0.5) * 0.5) * smoothstep(0.25, 0.60, b.x);
        s.albedo = lerp(s.albedo, kSplatColor[4], snow); s.rough = lerp(s.rough, 0.62, snow);
        return s;
    }
    // Carved props use object space: the pattern belongs to the object, not to the origin.
    float3 scale = float3(length(float3(inst.model_r0.x, inst.model_r1.x, inst.model_r2.x)),
                          length(float3(inst.model_r0.y, inst.model_r1.y, inst.model_r2.y)),
                          length(float3(inst.model_r0.z, inst.model_r1.z, inst.model_r2.z)));
    float3 op = lp * scale + float3(inst.mat_extra.w * 0.173, 0.0, inst.mat_extra.w * 0.091);
    if (style == 10u) return sculpted_material(inst, op, wn, ln, uv, view_z);
    if (style == 5u && wn.y > 0.9) { // bridge decks carry the road's paving
        s.albedo = paving_color(wp.xz, view_z, lerp(0.5, wfbm(wp.xz, 1536), detail_fade(view_z, 0.10)));
        s.rough = 0.80;
        return s;
    }
    eval_material(inst, op, wn, uv, 0.0, 0.0, s.albedo, s.rough, s.metal, s.n, s.puddle);
    return s;
}
Surface world_material(GpuVisInstance inst, float3 wp, float3 wn, float3 lp, float3 ln, float2 uv, float view_z) {
    uint style = uint(inst.mat_extra.z);
    if (style == 8u) return terrain_material(wp, wn, view_z, inst.mat_extra.w > 0.5);
    bool grounded = view_z < 260.0 && (style == 0u || style == 5u || style == 9u || style == 10u || style == 12u);
    Splat splat = splat_of(float4(0.0, 0.0, 0.0, 1.0), 0.0);
    if (grounded || style == 9u || (style >= 16u && uv.y < 0.0)) (void)surf_splat(wp.xz, view_z > 170.0 ? 1u : 0u, splat);
    Surface s = prop_material(inst, wp, wn, lp, ln, uv, view_z, splat);
    // Rocks are unit-sized meshes, so their scale is their size; other props are at least a metre tall.
    if (grounded) ground_contact(wp, view_z, style == 9u ? 0.45 * length(float3(inst.model_r0.y, inst.model_r1.y, inst.model_r2.y)) : 0.5, splat, s);
    return s;
}
void world_rain(float3 wp, float rain, float time, inout Surface s) {
    if (rain <= 0.01) return;
    float up = smoothstep(0.45, 0.92, s.n.y);
    float pool = up * smoothstep(0.62 - rain * 0.42, 0.82 - rain * 0.36, wfbm(wp.xz, 56));
    s.albedo *= lerp(1.0, 0.55, rain * lerp(0.45, 1.0, up));
    s.rough = lerp(lerp(s.rough, max(0.08, s.rough * 0.40), rain * lerp(0.45, 1.0, up)), 0.045, pool);
    s.n = normalize(lerp(s.n, float3(0.0, 1.0, 0.0), pool * 0.9));
    s.puddle = max(pool, rain * 0.35 * up);
}
// Analytic sea: a plane, travelling swell, depth absorption and shoreline foam.
float3 sea_normal(float2 p, float t, float view_z) {
    float2 g = 0.0;
    static const float4 waves[5] = { float4(1, 2, 0.16, 1.1), float4(3, 1, 0.12, 1.5), float4(5, -3, 0.075, 2.1), float4(-7, 11, 0.050, 2.9), float4(17, 9, 0.034, 3.8) };
    [unroll] for (int i = 0; i < 5; ++i) {
        float2 k = waves[i].xy * (6.28318530718 * 4.0 / 256.0);
        g += normalize(k) * (cos(dot(k, p) + t * waves[i].w) * waves[i].z * 0.42);
    }
    float f = detail_fade(view_z, 0.8);
    float2 drift = float2(t * 0.35, t * 0.22);
    g += (float2(wnoise(p + drift, 512), wnoise(p.yx - drift, 512)) - 0.5) * 0.30 * f;
    return normalize(float3(-g.x, 1.0, -g.y) * float3(rcp(1.0 + view_z * 0.0012), 1.0, rcp(1.0 + view_z * 0.0012)));
}
#endif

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

#ifdef SAGE2_WORLD
    // Rays use the jittered projection the visibility buffer was drawn with, built from focal
    // lengths and rotation so they do not depend on inverting a 14 km depth range in float32.
    float3 ray_o = lubo.cam_pos_time.xyz;
    float2 slope = float2((ndc.x + vubo.proj_r[0].z) / vubo.proj_r[0].x, (ndc.y + vubo.proj_r[1].z) / vubo.proj_r[1].y);
    float3 ray_d = normalize(vubo.view_r[0].xyz * slope.x + vubo.view_r[1].xyz * slope.y - vubo.view_r[2].xyz);
    bool hit = vis_id != 0u && win_z > 0.0;
    float3 wp = ray_o + ray_d * 20000.0;
    Surface s; s.albedo = 0.0; s.rough = 1.0; s.metal = 0.0; s.n = ray_d; s.puddle = 0.0;
    float view_z = 0.0;
    if (hit && (vis_id & 0xC0000000u) == 0x40000000u) {
        WorldCard card = world_cards[vis_id & 0x3FFFFFFFu];
        uint species = card.species_tint & 255u;
        float half_size = ws.card_extent[species].x * card.pos_scale.w;
        float3 centre = card.pos_scale.xyz + float3(0.0, ws.card_extent[species].y * card.pos_scale.w, 0.0);
        float3 right, up, facing; uint row;
        card_basis(ray_o - centre, right, up, facing, row);
        // The card is sheared by the tree's lean. Undo that on the ray, then meet the upright card.
        float3 shear = float3(card.lean_x, 0.0, card.lean_z);
        float3 upright_o = ray_o - shear * (ray_o.y - card.pos_scale.y), upright_d = ray_d - shear * ray_d.y;
        float t = dot(centre - upright_o, facing) / min(dot(upright_d, facing), -1e-3);
        wp = ray_o + ray_d * t;
        float3 d = upright_o + upright_d * t - centre;
        float2 cuv = float2(dot(d, right), -dot(d, up)) / half_size * 0.5 + 0.5;
        float px = half_size * vubo.cam_pos_fov.w * vubo.screen_params.y / max(length(ray_o - centre), 1.0);
        uint t8 = card_atlas[card_texel_index(card_view_base(species, card.yaw, facing, row), cuv, px)];
        float3 on = oct_unpack8(t8 & 0xFFFFu);
        float cy = cos(card.yaw), sy = sin(card.yaw);
        s.n = normalize(float3(cy * on.x + sy * on.z, on.y, -sy * on.x + cy * on.z));
        bool bark = (t8 & 0x800000u) != 0u;
        s.albedo = foliage_albedo(species, float((card.species_tint >> 8) & 255u) * (1.0 / 255.0), float((t8 >> 16) & 127u) * (1.0 / 127.0), 0.7, bark, s.n.y, float(card.species_tint >> 24) * (1.0 / 255.0));
        s.rough = 0.80; s.metal = bark ? 0.0 : -1.0;
        // Depth inside the crown, so neighbouring cards do not read as flat panels.
        wp += facing * half_size * 0.35 * saturate(1.0 - dot(cuv - 0.5, cuv - 0.5) * 4.0);
    } else if (hit) {
        bool is_sw = (vis_id & 0x80000000u) != 0u;
        uint packed_id = vis_id & 0x7FFFFFFFu;
        uint vis_slot = (packed_id >> 7) - 1u;
        GpuVisibleCluster vc = is_sw ? sw_visible[vis_slot] : hw_visible[vis_slot];
        GpuVisInstance inst = instances[vc.instance_id];
        GpuClusterDesc c = clusters[vc.cluster_id];
        uint packed_tri = vram_page_pool[vc.physical_slot * kPageWords + c.tri_word_off + (packed_id & 0x7Fu)];
        float3 lp0, ln0, lp1, ln1, lp2, ln2; float2 uv0, uv1, uv2;
        fetch_vertex(vc.physical_slot, c.vertex_word_off, packed_tri & 0xFFu, lp0, ln0, uv0);
        fetch_vertex(vc.physical_slot, c.vertex_word_off, (packed_tri >> 8) & 0xFFu, lp1, ln1, uv1);
        fetch_vertex(vc.physical_slot, c.vertex_word_off, (packed_tri >> 16) & 0xFFu, lp2, ln2, uv2);
        float3 w0 = transform_point(inst, lp0) - ray_o, w1 = transform_point(inst, lp1) - ray_o, w2 = transform_point(inst, lp2) - ray_o;
        float3 e1 = w1 - w0, e2 = w2 - w0, hv = cross(ray_d, e2);
        float det = dot(e1, hv), b1 = 0.3333, b2 = 0.3333;
        if (abs(det) > 1e-9) {
            float3 qv = cross(-w0, e1);
            b1 = saturate(dot(-w0, hv) / det); b2 = saturate(dot(ray_d, qv) / det);
            float bs = b1 + b2; if (bs > 1.0) { b1 /= bs; b2 /= bs; }
        }
        float b0 = max(0.0, 1.0 - b1 - b2);
        wp = ray_o + w0 * b0 + w1 * b1 + w2 * b2;
        float3 lp = lp0 * b0 + lp1 * b1 + lp2 * b2, ln = ln0 * b0 + ln1 * b1 + ln2 * b2;
        // Inverse-transpose for scaled, rotated props (columns are orthogonal; wind shear is ignored).
        float3 c0 = float3(inst.model_r0.x, inst.model_r1.x, inst.model_r2.x), c1 = float3(inst.model_r0.y, inst.model_r1.y, inst.model_r2.y), c2 = float3(inst.model_r0.z, inst.model_r1.z, inst.model_r2.z);
        float3 wn = normalize(c0 * (ln.x / max(dot(c0, c0), 1e-8)) + c1 * (ln.y / max(dot(c1, c1), 1e-8)) + c2 * (ln.z / max(dot(c2, c2), 1e-8)));
        uint style = uint(inst.mat_extra.z);
        if (dot(wn, -ray_d) < 0.0 && style < 16u) {
            float3 gn = normalize(cross(e1, e2));
            if (dot(gn, wn) < 0.0) gn = -gn;
            if (dot(gn, -ray_d) < 0.0) wn = -wn; // a real back face, not an interpolated grazing normal
        }
        float vz = max(-mul_rows(lubo.view_r, float4(wp, 1.0)).z, 0.05);
        s = world_material(inst, wp, wn, lp, ln, uv0 * b0 + uv1 * b1 + uv2 * b2, vz);
    }
    // What real surfaces reflect, a little inside the limits so that half floats cannot round out of them.
    // Leaves (-1) are left alone: their colour includes the shade of the crown.
    if (hit && s.metal <= 0.0 && s.metal > -0.5) s.albedo = clamp(s.albedo, 0.0252, 0.8490);
    float t_sea = ray_d.y < -1e-5 ? (ws.sea.x - ray_o.y) / ray_d.y : -1.0;
    if (t_sea > 0.0 && (!hit || t_sea < dot(wp - ray_o, ray_d))) {
        float3 sp = ray_o + ray_d * t_sea;
        float ground = -1e6, foam = 0.0;
        float depth = hit ? sp.y - wp.y : 60.0;
        float path = hit ? length(wp - sp) : 200.0;
        float3 deep = float3(0.006, 0.030, 0.042);
        float3 trans = exp(-float3(0.42, 0.115, 0.085) * path);
        float n = wfbm(sp.xz + float2(ws.sea.y * 0.4, -ws.sea.y * 0.3), 180);
        float lap = 0.5 + 0.5 * sin(ws.sea.y * 0.7 + wfbm(sp.xz, 20) * 14.0);
        foam = smoothstep(0.9 + lap * 1.3, 0.0, depth) * smoothstep(0.34, 0.60, n + 0.12);
        foam = max(foam, smoothstep(0.66, 0.80, n) * 0.35 * smoothstep(400.0, 40.0, t_sea));
        s.albedo = lerp(deep + s.albedo * trans * 0.85, float3(0.80, 0.84, 0.86), saturate(foam));
        s.n = sea_normal(sp.xz, ws.sea.y, t_sea);
        s.rough = lerp(lerp(0.07, 0.24, saturate(t_sea * 0.0008)), 0.75, saturate(foam));
        s.metal = 0.0; s.puddle = 0.0;
        wp = sp; hit = true;
    } else if (hit) {
        // A dark swash band ties the beach to the water.
        float wet = smoothstep(2.4, 0.4, wp.y - ws.sea.x) * step(ws.sea.x - 0.5, wp.y);
        s.albedo *= 1.0 - 0.42 * wet; s.rough = lerp(s.rough, 0.34, wet);
        if (s.metal > -0.5) world_rain(wp, lubo.params0.x, lubo.cam_pos_time.w, s);
        else { s.albedo *= 1.0 - 0.25 * lubo.params0.x; s.rough *= 1.0 - 0.35 * lubo.params0.x; }
    }
    float4 cur = mul_rows(lubo.vp_r, float4(wp, 1.0)), prev = mul_rows(lubo.prev_vp_r, float4(wp, 1.0));
    float2 motion = prev.w > 1e-4 && cur.w > 1e-4 ? (prev.xy / prev.w - cur.xy / cur.w) * 0.5 : float2(0.0, 0.0);
    if (hit) {
        view_z = max(-mul_rows(lubo.view_r, float4(wp, 1.0)).z, 0.05);
        apply_decals(uv, view_z, wp, s.n, s.albedo, s.rough, s.metal);
    } else s.rough = 1.0;
    out_gbuf_albedo[tid.xy] = float4(s.albedo, s.metal);
    out_gbuf_normal[tid.xy] = float4(s.n, s.rough);
    out_gbuf_world[tid.xy]  = float4(wp, view_z);
    out_gbuf_motion[tid.xy] = float4(motion, cur.w > 1e-4 ? cur.z / cur.w : 0.0, s.puddle);
#else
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
#endif
}
