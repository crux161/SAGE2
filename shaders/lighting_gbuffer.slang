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
[[vk::binding(18, 0)]] RWTexture2D<float4> out_gbuf_motion; // xy=prev_uv - cur_uv, z=win_z, w=puddle_wetness; below 0: shines by itself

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
float detail_fade(float view_z, float feature_m) { // 1 while a feature spans more than ~2 pixels
    float px = view_z * 2.0 / (vubo.cam_pos_fov.w * vubo.screen_params.y);
    return saturate(feature_m / max(px * 2.0, 1e-4) - 0.5);
}
#define ROCK_RELIEF ws.ground_info.w
#include "terrain_material.slangh"

// The ground from its virtual texture (ground_pages.hpp). Pages hold what the material works out where the ground
// is nearly level: albedo as square roots with roughness, and the slope that its detail adds to the normal.
static const float kGroundPageTexels = 128.0, kGroundPitch = 132.0, kGroundAtlas = 24.0;
bool ground_tap(uint level, float2 xz, bool mark, out float2 uv) {
    float2 p = xz * exp2(-float(level)); // in pages
    int2 page = int2(floor(p));
    int4 window = ws.ground[level];
    uv = 0.0;
    if (any(abs(page - window.zw) > 14)) return false;
    int2 at = (page + window.xy) & 31;
    uint entry = level * 1024u + uint(at.y) * 32u + uint(at.x);
    if (mark) ground_marks[entry] = 1u;
    uint slot = ground_table[entry];
    if (slot == 0u) return false;
    --slot;
    uv = (float2(float(slot % 24u), float(slot / 24u)) * kGroundPitch + 2.0 + frac(p) * kGroundPageTexels) / (kGroundAtlas * kGroundPitch);
    return true;
}
// Up to four taps along the longer axis of the pixel's footprint; false if one of them has no page yet.
bool ground_level(uint level, float2 xz, float2 along, uint taps, bool mark, inout float4 color, inout float2 tilt, float weight) {
    float4 c = 0.0; float2 t = 0.0;
    bool whole = true;
    for (uint i = 0u; i < taps; ++i) {
        float2 uv;
        if (!ground_tap(level, xz + along * ((float(i) + 0.5) / float(taps) - 0.5), mark, uv)) { whole = false; continue; }
        c += ground_color.SampleLevel(ground_sampler, uv, 0.0);
        t += ground_tilt.SampleLevel(ground_sampler, uv, 0.0);
    }
    color += c * (weight / float(taps)); tilt += t * (weight / float(taps));
    return whole;
}
bool ground_cached(uint2 pixel, float3 wp, float3 n, float3 ray_d, float view_z, out Surface s) {
    s.albedo = 0.0; s.rough = 1.0; s.metal = 0.0; s.n = n; s.puddle = 0.0;
    float px = view_z * 2.0 / (vubo.cam_pos_fov.w * vubo.screen_params.y);
    float stretch = min(rcp(max(dot(n, -ray_d), 0.02)), 50.0);
    float across = px * max(stretch * 0.125, 1.0); // grazing pixels longer than 8 texels go to a coarser level
    float lod = clamp(log2(across) + 7.0 + ws.ground_info.x, 0.0, 8.0);
    uint taps = uint(clamp(ceil(stretch * 0.5), 1.0, 4.0));
    float2 along = normalize(ray_d.xz + 1e-5) * px * stretch;
    uint tick = uint(ws.ground_info.y);
    bool mark = all((pixel & 7u) == uint2(tick & 7u, (tick >> 3) & 7u));
    uint l0 = min(uint(lod), 8u), l1 = min(l0 + 1u, 8u);
    float blend = lod - float(l0);
    float4 color = 0.0; float2 tilt = 0.0;
    bool found = ground_level(l0, wp.xz, along, taps, mark, color, tilt, 1.0 - blend);
    if (l1 != l0) { if (!ground_level(l1, wp.xz, along, taps, mark, color, tilt, blend)) found = false; }
    if (!found) return false;
    s.albedo = color.rgb * color.rgb; s.rough = color.a;
    s.n = normalize(n / max(n.y, 0.1) + float3(tilt.x, 0.0, tilt.y));
    return true;
}
Surface ground_material(uint2 pixel, float3 wp, float3 n, float3 ray_d, float view_z, bool island) {
    // Banks, cliffs and walls depend on the slope of the mesh itself and are worked out per pixel.
    float level = !island && ws.ground_info.z > 0.5 ? smoothstep(0.84, 0.90, n.y) : 0.0;
    uint first = view_z > 700.0 ? 2u : view_z > 170.0 ? 1u : 0u;
    Surface kept;
    if (level > 0.0 && !ground_cached(pixel, wp, n, ray_d, view_z, kept)) level = 0.0;
    if (level >= 1.0) return kept;
    Surface s = terrain_material(wp, n, view_z, first, island);
    if (level > 0.0) { s.albedo = lerp(s.albedo, kept.albedo, level); s.rough = lerp(s.rough, kept.rough, level); s.n = normalize(lerp(s.n, kept.n, level)); }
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
    static const float4 kMaterial[34] = { // linear albedo, roughness; id 0 takes the instance palette
        float4(0.0, 0.0, 0.0, 0.42), float4(0.330, 0.318, 0.298, 0.86), float4(0.130, 0.083, 0.052, 0.66),
        float4(0.360, 0.255, 0.120, 0.40), float4(0.780, 0.620, 0.380, 0.70), float4(0.560, 0.520, 0.440, 0.90),
        float4(0.066, 0.082, 0.098, 0.46), float4(0.028, 0.025, 0.027, 0.30), float4(0.300, 0.285, 0.265, 0.88),
        float4(0.092, 0.120, 0.036, 0.94), float4(0.070, 0.058, 0.045, 0.95), // turf, hearting
        float4(0.150, 0.146, 0.138, 0.88), float4(0.158, 0.136, 0.108, 0.88), float4(0.116, 0.126, 0.098, 0.90), float4(0.098, 0.101, 0.104, 0.86), // fieldstone
        float4(0.092, 0.056, 0.038, 0.92), float4(0.170, 0.102, 0.056, 0.84), float4(0.200, 0.142, 0.086, 0.74), float4(0.050, 0.078, 0.034, 0.96), // bark, heartwood, polypore, moss
        float4(0.120, 0.120, 0.108, 0.90), // mossy stone
        float4(0.185, 0.176, 0.160, 0.90), float4(0.560, 0.535, 0.480, 0.88), float4(0.060, 0.050, 0.044, 0.78), float4(0.200, 0.165, 0.125, 0.82), // masonry, whitewash, charred and weathered boards
        float4(0.074, 0.084, 0.094, 0.52), float4(0.105, 0.072, 0.050, 0.70), float4(0.080, 0.058, 0.046, 0.55), float4(0.330, 0.060, 0.040, 0.62), // roof tile, lattice, iron, crimson
        float4(0.780, 0.540, 0.190, 0.36), float4(0.900, 0.640, 0.330, 0.60), float4(0.500, 0.478, 0.430, 0.86), float4(0.150, 0.146, 0.142, 0.90), // gold, lit paper, rows of windows, ashlar
        float4(0.200, 0.192, 0.178, 0.74), float4(0.330, 0.305, 0.270, 0.86) }; // stone rounded by a river, driftwood
    Surface s; s.metal = 0.0; s.puddle = 0.0; s.n = n;
    uint id = min(uint(uv.x + 0.5), 33u), axis = min(uint(uv.y + 0.5), 2u);
    float4 m = kMaterial[id];
    if (id == 0u) m = inst.base_color;
    float3 w = pow(abs(ln), 4.0); w /= max(w.x + w.y + w.z, 1e-4);
    float broad = w.x * fbm2(op.zy * 0.9) + w.y * fbm2(op.xz * 0.9) + w.z * fbm2(op.xy * 0.9);
    float near = detail_fade(view_z, 0.03);
    float3 g = op * 26.0; // sawn grain: stretched along the part, fine across it
    if (axis == 0u) g.x *= 0.06; else if (axis == 1u) g.y *= 0.06; else g.z *= 0.06;
    float fine = lerp(0.5, w.x * fbm2(g.zy) + w.y * fbm2(g.xz) + w.z * fbm2(g.xy), near);
    s.albedo = m.rgb; s.rough = m.w;
    if (id == 32u) { // one tint to a stone: grey, warm or dark. Speckled
        uint pick = (axis + uint(inst.mat_extra.w)) % 3u;
        s.albedo *= pick == 0u ? float3(1.06, 1.05, 1.04) : pick == 1u ? float3(1.14, 0.98, 0.82) : float3(0.58, 0.62, 0.66);
        float3 k = op * 21.0;
        float speck = lerp(0.5, w.x * fbm2(k.zy) + w.y * fbm2(k.xz) + w.z * fbm2(k.xy), near); // no grain: `fine` is for sawn parts
        s.albedo *= lerp(0.80, 1.16, broad) * lerp(0.72, 1.28, speck);
        return s;
    }
    if (id == 33u) { // bleached by sun and water: silver, dark in the checks along the grain
        s.albedo *= lerp(0.80, 1.14, broad) * lerp(0.55, 1.30, fine);
        s.albedo = lerp(s.albedo, float3(0.150, 0.112, 0.078), smoothstep(0.52, 0.75, broad) * 0.5);
        return s;
    }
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
// Stones, roots and driftwood that stand in a river or at its edge.
void river_stained(float3 wp, float3 wn, float view_z, bool wood, inout Surface s) {
    if (view_z > 260.0) return;
    RiverHere river = river_at(wp.xz);
    if (!river.water) return;
    Damp d = river_damp(wp, river, wn.y);
    s.albedo = lerp(s.albedo, kSlimeColor * lerp(0.65, 1.40, lerp(0.5, wfbm(wp.xz + wp.y, 1400), detail_fade(view_z, 0.08))), d.slime * (wood ? 0.45 : 0.90));
    s.albedo *= 1.0 - 0.25 * d.wet; s.rough = lerp(s.rough, 0.34, d.wet * 0.8);
}
static const uint kMeshLantern = 4u, kMeshJoyato = 18u; // PropMesh in engine/src/world/generator.hpp
Surface prop_material(GpuVisInstance inst, float3 wp, float3 wn, float3 lp, float3 ln, float2 uv, float view_z, Splat splat) {
    uint style = uint(inst.mat_extra.z);
    Surface s; s.metal = 0.0; s.puddle = 0.0; s.n = wn;
    if (style >= 16u) {
        uint species = style - 16u;
        bool bark = uv.y < 0.0;
        s.albedo = foliage_albedo(species, inst.base_color.r, uv.x, saturate(uv.y), bark, wn.y, inst.base_color.g);
        s.rough = bark ? 0.90 : inst.base_color.w;
        s.metal = bark ? 0.0 : -1.0; // thin-leaf transmission marker
        if (bark && species != 8u) bark_material(species, lp * inst.base_color.b, wn, ln, view_z, splat.c.y, s);
        return s;
    }
    if (style == 12u) return facade_material(inst, lp, wn, ln);
    if (style == 9u) {
        s.albedo = rock_color(wp, view_z, inst.base_color.rgb * 0.92, ROCK_RELIEF, s.n);
        // Moss where things grow, more of it on wet ground; snow settles on what faces the sky.
        float4 a = splat.a, b = splat.b;
        float patch = wfbm(wp.xz, 200), damp = saturate(0.6 * (a.y + a.z) + b.w + splat.c.y) * (1.0 - b.x);
        float moss = smoothstep(0.55, 0.85, wn.y) * smoothstep(0.46 - 0.10 * saturate(b.w + splat.c.y), 0.64, patch) * damp;
        s.albedo = lerp(s.albedo, float3(0.070, 0.095, 0.030), moss * 0.7);
        s.n = normalize(lerp(s.n, wn, moss * 0.6));
        s.rough = 0.90;
        float snow = smoothstep(0.55, 0.80, wn.y + (patch - 0.5) * 0.5) * smoothstep(0.25, 0.60, b.x);
        s.albedo = lerp(s.albedo, kSplatColor[4], snow); s.rough = lerp(s.rough, 0.62, snow);
        s.n = normalize(lerp(s.n, wn, snow * 0.8));
        river_stained(wp, wn, view_z, false, s);
        return s;
    }
    // Carved props use object space: the pattern belongs to the object, not to the origin.
    float3 scale = float3(length(float3(inst.model_r0.x, inst.model_r1.x, inst.model_r2.x)),
                          length(float3(inst.model_r0.y, inst.model_r1.y, inst.model_r2.y)),
                          length(float3(inst.model_r0.z, inst.model_r1.z, inst.model_r2.z)));
    float3 op = lp * scale + float3(inst.mat_extra.w * 0.173, 0.0, inst.mat_extra.w * 0.091);
    if (style == 10u) {
        Surface s = sculpted_material(inst, op, wn, ln, uv, view_z);
        uint id = uint(uv.x + 0.5), mesh = uint(inst.mat_extra.y + 0.5) - 2u;
        if (id == 4u && (mesh == kMeshLantern || mesh == kMeshJoyato)) { // strongest where the flame stands, 1.48 m up
            float3 off = lp - float3(0.0, 1.48, 0.0);
            float ph = float(uint(inst.mat_extra.w) % 97u) + lubo.cam_pos_time.w * 4.2; // in step with its light, see hybrid_lighting.cpp
            s.puddle = -lerp(9.0, 34.0, exp(-14.0 * max(dot(off, off) - 0.054, 0.0))) * (0.90 + 0.07 * sin(ph) + 0.04 * sin(ph * 2.37 + 1.1));
        } else if (id == 29u) s.puddle = -12.0;
        if (id == 32u || id == 33u || (id >= 15u && id <= 19u)) river_stained(wp, wn, view_z, id != 32u && id != 19u, s);
        return s;
    }
    if (style == 5u && wn.y > 0.9) { // bridge decks carry the road's paving
        s.albedo = paving_color(wp.xz, view_z, lerp(0.5, wfbm(wp.xz, 1536), detail_fade(view_z, 0.10)));
        s.rough = 0.80;
        return s;
    }
    eval_material(inst, op, wn, uv, 0.0, 0.0, s.albedo, s.rough, s.metal, s.n, s.puddle);
    return s;
}
Surface world_material(GpuVisInstance inst, uint2 pixel, float3 wp, float3 wn, float3 ray_d, float3 lp, float3 ln, float2 uv, float view_z) {
    uint style = uint(inst.mat_extra.z);
    if (style == 8u) return ground_material(pixel, wp, wn, ray_d, view_z, inst.mat_extra.w > 0.5);
    bool grounded = view_z < 260.0 && (style == 0u || style == 5u || style == 9u || style == 10u || style == 12u);
    Splat splat = splat_of(float4(0.0, 0.0, 0.0, 1.0), 0.0);
    if (grounded || style == 9u || (style >= 16u && uv.y < 0.0)) (void)surf_splat(wp.xz, view_z > 170.0 ? 1u : 0u, splat);
    Surface s = prop_material(inst, wp, wn, lp, ln, uv, view_z, splat);
    // Rocks are unit-sized meshes, so their scale is their size; other props are at least a metre tall.
    if (grounded) ground_contact(wp, view_z, style == 9u ? 0.45 * length(float3(inst.model_r0.y, inst.model_r1.y, inst.model_r2.y)) : 0.5, splat, s);
    return s;
}
void world_rain(float3 wp, float rain, float gloss, float standing, inout Surface s) {
    if (rain <= 0.01) return;
    float up = smoothstep(0.45, 0.92, s.n.y);
    float pool = up * smoothstep(0.62 - standing * 0.42, 0.82 - standing * 0.36, wfbm(wp.xz, 56)) * saturate(standing * 20.0);
    s.albedo *= lerp(1.0, 0.55, rain * lerp(0.45, 1.0, up));
    s.rough = lerp(lerp(s.rough, max(0.08, s.rough * 0.40), gloss * lerp(0.45, 1.0, up)), 0.045, pool);
    s.n = normalize(lerp(s.n, float3(0.0, 1.0, 0.0), pool * 0.9));
    if (s.puddle >= 0.0) s.puddle = max(pool, gloss * 0.35 * up);
}
// M9: what the weather and the impulses have left on the ground. Dry, bare ground comes out untouched.
void world_marks(float3 wp, float user_rain, inout Surface s) {
    float4 m = field_marks(fields, field_marks_map, field_marks_sampler, wp.xz); // wetness, snow (m), scorch, press
    bool leaf = s.metal <= -0.5;
    float grain = wfbm(wp.xz, 56);
    if (m.z > 0.004) {
        float burnt = smoothstep(0.0, 0.75, m.z + (grain - 0.5) * 0.35 * step(0.02, m.z));
        s.albedo = lerp(s.albedo, float3(0.030, 0.027, 0.025), burnt * 0.9); s.rough = lerp(s.rough, 0.95, burnt);
    }
    float rain = max(user_rain, m.x);
    if (leaf) { s.albedo *= 1.0 - 0.25 * rain; s.rough *= 1.0 - 0.35 * rain; }
    else { // soil drinks what stone would show, and water only stands where the ground is level
        float standing = fields.weather.y * 0.7 * saturate(m.x * 2.0) * (1.0 - m.z) * smoothstep(0.93, 0.985, s.n.y);
        world_rain(wp, rain, max(user_rain, m.x * 0.45), max(user_rain, standing), s);
    }
    if (m.y > 0.0004) {
        float lies = smoothstep(leaf ? 0.15 : 0.35, 0.80, s.n.y + (grain - 0.5) * 0.25);
        float cover = lies * smoothstep(0.0, 0.035, m.y * (0.5 + grain)) * (leaf ? 0.65 : 1.0) * (1.0 - 0.45 * m.w);
        s.albedo = lerp(s.albedo, float3(0.80, 0.835, 0.885) * (1.0 - 0.25 * m.w), cover);
        s.rough = lerp(s.rough, 0.78, cover); s.puddle *= 1.0 - cover;
        if (!leaf) s.metal *= 1.0 - cover;
    }
}
// Rivers, and the water around the player where it has left the sea. Its surface is known over every place, so a point under it
// is under water, and the way there leads back up to where the ray went in.
float stream_top(float2 xz, float foot) {
    WaterLevel w = water_level(xz);
    return w.waves > 0.0 && sea.shore_size.w != 0u ? w.level + w.waves * sea_height(xz, sea_local(xz), foot) : w.level;
}
bool stream_meet(float3 ro, float3 rd, float3 wp, RiverHere river, float share, float t_solid, float pixel, out float t) {
    t = t_solid;
    if (near_ubo.corner.w == 0.0 && near_ubo.river.w == 0.0) return false;
    if (!river.water && share <= 0.0 && wp.y > near_ubo.sea.x + sea.shore.w) return false;
    WaterLevel here = water_level(wp.xz, river, share);
    if (here.level + (here.waves > 0.0 ? sea.shore.w : 0.0) <= wp.y + 0.003) return false;
    float gap = wp.y - stream_top(wp.xz, t * pixel);
    if (gap > -0.003) return false;
    float under = t, over = t, gap_over = 0.0;
    [loop] for (int i = 0; i < 12; ++i) {
        over = max(under + max(gap / max(abs(rd.y), 0.03), -4.0) * 1.05 - 0.02, 0.0);
        float3 p = ro + rd * over;
        gap_over = p.y - stream_top(p.xz, over * pixel);
        if (gap_over >= 0.0) break;
        if (over <= 0.0) return false; // the eye itself is in it
        under = over; gap = gap_over;
    }
    if (gap_over < 0.0) return false;
    [unroll] for (int k = 0; k < 4; ++k) {
        float m = clamp(over + (under - over) * gap_over / max(gap_over - gap, 1e-6), over + (under - over) * 0.05, under - (under - over) * 0.05);
        float3 q = ro + rd * m;
        float g = q.y - stream_top(q.xz, m * pixel);
        if (abs(g) < 0.0004) { t = m; return true; } // most of it is nearly flat
        if (g < 0.0) { under = m; gap = g; } else { over = m; gap_over = g; }
    }
    t = over + (under - over) * gap_over / max(gap_over - gap, 1e-6);
    return true;
}
// Two copies of a pattern ride on the water and take turns, so that it moves with the flow and is never torn.
void flow_places(float2 xz, float2 flow, out float2 a, out float2 b, out float second) {
    float turn = ws.sea.y * 0.7, x = frac(turn), y = frac(turn + 0.5);
    a = xz - flow * ((x - 0.5) / 0.7) + floor(turn) * float2(0.71, 0.37);
    b = xz - flow * ((y - 0.5) / 0.7) + floor(turn + 0.5) * float2(0.53, 0.89) + 7.3;
    second = abs(2.0 * x - 1.0);
}
float2 stream_ripples(float2 p, float speed) {
    return wnoise_sloped(p, 320).yz * 0.045 + wnoise_sloped(p.yx + 31.0, 900).zy * (0.010 + 0.006 * min(speed, 3.0));
}
float near_ground_top(float2 xz) { float h; return surf_height(xz, 0u, h) ? h : -1e6; }
float foam_grain(float2 drift, float t, out float lace) {
    lace = lerp(0.5, wfbm(drift.yx, 900), detail_fade(t, 0.08));
    return saturate((wfbm(drift, 160) * 0.68 + lace * 0.32 - 0.24) * 1.95);
}
// Running water draws its foam out into a web of thin threads.
float foam_web(float2 p, float t) {
    float a = 1.0 - abs(2.0 * wfbm(p, 300) - 1.0) * 2.4, b = lerp(0.6, 1.0 - abs(2.0 * wfbm(p.yx + 5.0, 1000) - 1.0) * 2.0, detail_fade(t, 0.07));
    return saturate(a * 0.62 + b * 0.38);
}
// What water does to light: how much it takes per metre, and the colour it sends back where it is too deep to see the ground.
// Each river has its own water (RiverDesc); rain that stands on the land clouds it, and so does whoever treads on its bed.
struct WaterBody { float3 dim, glow; };
WaterBody water_body(RiverHere river, float own, float mud) {
    WaterBody w; w.dim = float3(0.300, 0.070, 0.052); w.glow = float3(0.0042, 0.0290, 0.0370); // the sea
    float silt = mud * 1.2;
    if (own > 0.0) {
        float flood = saturate(fields.weather.y * 1.5), algae = river.algae * (1.0 - 0.6 * flood);
        w.dim = lerp(w.dim, float3(0.260, 0.062, 0.070) + algae * float3(0.24, 0.10, 0.36), own);
        w.glow = lerp(w.glow, lerp(float3(0.0050, 0.0240, 0.0230), float3(0.0230, 0.0400, 0.0095), algae), own);
        silt += own * (river.silt + 0.7 * flood);
    }
    w.dim += silt * float3(1.1, 1.5, 2.3);
    w.glow = lerp(w.glow, float3(0.135, 0.094, 0.052), 1.0 - exp(-3.5 * silt));
    return w;
}
// The water's surface where a ray meets it. `over_bed` = metres of water there, as far as is known.
struct WaterFace { SeaLocal l; SeaSurface q; RiverHere river; float3 n; float2 ride_a, ride_b; float ride, own, speed, waves, foot, glance, mud; };
WaterFace water_face(float3 ray_d, float3 sp, float t, float over_bed, float pixel) {
    SeaLocal l = sea_local(sp.xz);
    float glance = max(abs(ray_d.y), 0.02), foot = t * pixel, still = smoothstep(sea.draw.y, sea.draw.z, t);
    SeaSurface q = sea_surface(sp.xz, l, normalize(ray_d.xz + 1e-6), foot, min(1.0 / glance, 24.0));
    // Where the grid or a river has the water, the sea's waves make room for its own.
    RiverHere river = river_at(sp.xz);
    float in_grid = near_share(sp.xz);
    WaterLevel level = water_level(sp.xz, river, in_grid);
    WaterHere here = water_here(sp.xz, over_bed, river, in_grid);
    float own = 1.0 - level.waves, speed = length(here.flow);
    float2 ride_a = sp.xz, ride_b = sp.xz; float ride = 0.0;
    if (speed > 0.02) flow_places(sp.xz, here.flow, ride_a, ride_b, ride);
    q.slope = q.slope * level.waves + here.slope;
    if (own > 0.0) {
        float seen = detail_fade(t, 0.35);
        if (seen > 0.0) q.slope += lerp(stream_ripples(ride_a, speed), stream_ripples(ride_b, speed), ride) * (own * seen * (0.18 + 0.82 * saturate(speed * 0.42)));
        // Rapids: humps that stand over the stones while the water runs through them, and foam behind them.
        float broken = river_broken(river, over_bed);
        if (broken > 0.0) {
            float hump = detail_fade(t, 1.2);
            q.slope += (wnoise_sloped(sp.xz + 17.0, 150).yz * 0.16 + wnoise_sloped(sp.zx - 9.0, 410).zy * 0.05) * (broken * hump);
            here.foam += broken * lerp(0.24, smoothstep(0.38, 0.74, wfbm(sp.xz + 3.0, 110)) * 0.62, hump);
        }
        q.rough = lerp(q.rough, 0.0006 + 0.010 * (1.0 - seen), own);
    }
    q.white *= level.waves; q.wash = q.wash * level.waves + here.foam;
    WaterFace f;
    f.l = l; f.q = q; f.river = river; f.n = normalize(float3(-q.slope.x, 1.0, -q.slope.y)); f.ride_a = ride_a; f.ride_b = ride_b; f.ride = ride;
    f.own = own; f.speed = speed; f.waves = level.waves; f.foot = foot; f.glance = glance; f.mud = here.mud;
    return f;
}
// Water over whatever lies behind it: `s` is that on the way in and the water on the way out. `behind` = metres of ray to it.
void water_material(WaterFace f, float3 ray_d, float3 sp, float t, float behind, float3 bottom, bool has_bottom, bool under, float3 sun, inout Surface s) {
    SeaLocal l = f.l; SeaSurface q = f.q;
    float own = f.own, speed = f.speed, foot = f.foot, glance = f.glance;
    float2 ride_a = f.ride_a, ride_b = f.ride_b; float ride = f.ride;
    float3 n = f.n;
    if (under) { // the sky through the surface from below
        s.albedo = float3(0.10, 0.27, 0.30); s.n = -n; s.rough = 0.35; s.metal = 0.0; s.puddle = 0.0;
        return;
    }
    float facing = dot(n, -ray_d);
    if (facing < 0.03) n = normalize(n - ray_d * (0.03 - facing)); // a slope that is an average may look away
    // Light goes down to the ground and up to the eye: Beer and Lambert's law over both ways.
    float deep = has_bottom ? max(sp.y - bottom.y, 0.0) : 60.0;
    float up = min(behind, deep / sqrt(1.0 - (1.0 - glance * glance) * 0.5625)), down = deep / sqrt(1.0 - (1.0 - sun.y * sun.y) * 0.5625);
    WaterBody w = water_body(f.river, own, f.mud);
    float3 left = exp(-w.dim * (up + down));
    if (has_bottom && deep < 12.0) s.albedo *= lerp(1.0, sea_caustic(bottom.xz + sun.xz * (0.75 * deep), l, deep, foot), saturate(1.25 - deep * 0.18) * exp(-0.12 * deep) * saturate(s.n.y * 1.6 - 0.6)) * (1.0 - 0.35 * saturate(deep * 4.0)); // and wet ground is darker
    float3 body = s.albedo * left + w.glow * (1.0 - left);
    // Foam: the share of white is known, noise says where it is.
    float share = saturate(q.white * 0.85 + q.wash * 0.95), fine = detail_fade(t, 0.35), grain = 0.0;
    if (fine > 0.0 && (share > 0.0 || (has_bottom && deep < 0.10))) { // the noise is dear, and most water has no foam
        if (own < 1.0) {
            float lace;
            grain = foam_grain(speed > 0.02 ? ride_a : sp.xz + float2(ws.sea.y * 0.25, -ws.sea.y * 0.18), t, lace);
            if (speed > 0.02) grain = lerp(grain, foam_grain(ride_b, t, lace), ride);
        }
        if (own > 0.0) grain = lerp(grain, lerp(foam_web(ride_a, t), foam_web(ride_b, t), ride), own);
    }
    float foam = lerp(share * 0.7, smoothstep(1.0 - share, 1.12 - share * 0.5, grain) * saturate(share * 6.0), fine);
    if (has_bottom) foam = max(foam, smoothstep(0.10, 0.02, deep) * smoothstep(0.45, 0.75, grain) * saturate(l.tall * 5.0) * f.waves * 0.8 * fine); // the last of a wave on the sand
    s.albedo = lerp(body, float3(0.76, 0.80, 0.82), foam);
    s.n = normalize(lerp(n, float3(0.0, 1.0, 0.0), foam * 0.3));
    s.rough = lerp(clamp(pow(q.rough, 0.25), 0.07, 0.55), 0.80, foam);
    s.metal = foam > 0.5 ? 0.0 : -0.25; s.puddle = 0.0; // -0.25 = water, see lighting_eval.slang;
    if (foam <= 0.5) s.n *= 0.5;                        // and a short normal tells the same to the temporal filter, which has no albedo
}
// Banners, curtains and ropes. Woven thread, a hem, and a pattern: 0 = plain, 1 = a tall banner with bands and a crest,
// 2 = a curtain with crests, 3 = checked, 4 = rope, 5 = as 1, but white with the colour on it.
void cloth_material(ClothRecord c, float2 uv, float3 n, float t, inout Surface s) {
    float2 size = float2(c.from.w * float((c.info.z & 255u) - 1u), c.to.w * float(((c.info.z >> 8) & 255u) - 1u)), p = (uv - 0.5) * size;
    uint pattern = uint(c.color.w);
    float3 base = c.color.rgb, pale = float3(0.60, 0.56, 0.47), dye = base;
    float dirt = wfbm(uv * size * 1.7 + float2(c.info.w & 63u, c.info.w >> 6) * 3.7, 700);
    if (pattern == 4u) {
        float along = uv.y * size.y, lay = frac(along * 9.0 / max(c.stuff.z * 90.0, 0.3) + uv.x * 3.0);
        s.albedo = base * lerp(0.55, 1.1, smoothstep(0.0, 0.25, lay) * smoothstep(1.0, 0.75, lay)) * (0.8 + 0.4 * dirt);
        s.n = n; s.rough = 0.9; s.metal = 0.0; s.puddle = 0.0;
        return;
    }
    bool white = pattern == 5u;
    if (white) pattern = 1u;
    if (pattern == 1u || pattern == 2u) {
        float r = pattern == 1u ? min(size.x * 0.30, 0.34) : min(min(size.x, size.y) * 0.28, 0.30);
        float2 q = p - (pattern == 1u ? float2(0.0, -size.y * 0.5 + size.x * 0.95) : float2(0.0, 0.0));
        if (pattern == 2u) { float every = size.x / max(floor(size.x / size.y * 0.6 + 0.5), 1.0); q.x = (frac(p.x / every + (uint(size.x / every + 0.5) & 1u) * 0.5) - 0.5) * every; }
        float edge = max(t * 0.0012, 0.004), d = length(q), a = atan2(q.y, q.x);
        float crest = smoothstep(edge, -edge, abs(d - r * 0.90) - r * 0.09);                                       // a ring
        float petal = r * (0.40 + 0.26 * abs(cos(a * 2.5 + float(c.info.w & 3u))));
        crest = max(crest, smoothstep(edge, -edge, d - petal) * smoothstep(-edge, edge, d - r * 0.13));            // and a flower in it
        dye = white ? lerp(pale, base, crest) : lerp(base, pale, crest);
        if (pattern == 1u) {
            float band = max(smoothstep(edge, -edge, abs(uv.y - 0.035) * size.y - 0.045), smoothstep(edge, -edge, abs(uv.y - 0.93) * size.y - 0.10));
            dye = lerp(dye, white ? base : pale, band);
        }
    } else if (pattern == 3u) {
        float2 q = frac(uv * size / 0.36);
        dye = lerp(base, pale, (q.x < 0.5) != (q.y < 0.5) ? 1.0 : 0.0);
    }
    float hem = min(min(uv.x, 1.0 - uv.x) * size.x, min(uv.y, 1.0 - uv.y) * size.y);
    dye *= lerp(1.0, 0.80, smoothstep(0.034, 0.028, hem));
    float near = saturate(1.6 - t * 0.35); // single threads are only seen from close by
    if (near > 0.0) { float2 w = sin(uv * size * (6.2831853 / 0.0032)); dye *= 1.0 + 0.10 * near * w.x * w.y; }
    s.albedo = dye * (0.78 + 0.34 * dirt) * lerp(1.0, 0.62, saturate(fields.weather.x));
    s.n = n; s.rough = 0.88; s.metal = -1.0; s.puddle = 0.0; // -1: thin, light comes through
}
float3 world_ray(float2 ndc) {
    float2 slope = float2((ndc.x + vubo.proj_r[0].z) / vubo.proj_r[0].x, (ndc.y + vubo.proj_r[1].z) / vubo.proj_r[1].y);
    return normalize(vubo.view_r[0].xyz * slope.x + vubo.view_r[1].xyz * slope.y - vubo.view_r[2].xyz);
}
float2 world_unray(float3 d) { // the picture's point that looks along d
    float3 v = float3(dot(vubo.view_r[0].xyz, d), dot(vubo.view_r[1].xyz, d), max(-dot(vubo.view_r[2].xyz, d), 1e-4));
    return float2(v.x / v.z * vubo.proj_r[0].x - vubo.proj_r[0].z, v.y / v.z * vubo.proj_r[1].y - vubo.proj_r[1].z);
}
uint vis_at(int2 at) { // what is drawn at a pixel, 0 = nothing
    float hw = hw_depth_tex.Load(int3(at, 0)).x;
    uint index = uint(at.y) * uint(lubo.screen_params.x) + uint(at.x), sw = sw_depth_buf[index];
    if (sw != 0u && asfloat(sw) > hw) return sw_vis_buf[index];
    uint4 b = uint4(round(saturate(hw_vis_tex.Load(int3(at, 0))) * 255.0));
    return hw > 0.0 ? b.x | (b.y << 8) | (b.z << 16) | (b.w << 24) : 0u;
}
bool vis_is_mesh(uint id) { return id != 0u && (id & kClothMask) != kClothBit && (id & 0xC0000000u) != 0x40000000u; }
// The point of a drawn triangle on a ray from the eye.
struct MeshPoint { uint instance; float3 wp, wn, lp, ln; float2 uv; };
MeshPoint mesh_point(uint vis_id, float3 ray_o, float3 ray_d) {
    MeshPoint m;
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
    float3 wp = ray_o + w0 * b0 + w1 * b1 + w2 * b2;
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
    m.instance = vc.instance_id; m.wp = wp; m.wn = wn; m.lp = lp; m.ln = ln; m.uv = uv0 * b0 + uv1 * b1 + uv2 * b2;
    return m;
}
// Light bends where it enters the water, so the bed is seen where the bent ray meets it. That place is looked up in the
// picture; false = it is not there, because something above the water stands before it.
bool look_under(float3 ray_o, float3 ray_d, float3 sp, float t, float3 n, float straight, float2 ndc, out MeshPoint m, out float3 bent) {
    bent = refract(ray_d, dot(n, -ray_d) > 0.03 ? n : float3(0.0, 1.0, 0.0), 1.0 / 1.333);
    bent.y = min(bent.y, -0.2); bent = normalize(bent);
    float far = 1.0 - smoothstep(70.0, 120.0, t), high;
    float3 q = sp + bent * (straight / -bent.y);
    if (surf_height(q.xz, 0u, high)) q = sp + bent * (clamp(sp.y - high, 0.0, 14.0) / -bent.y);
    float2 off = (world_unray(q - ray_o) - ndc) * far, side = float2(off.x < 0.0 ? -1.0 : 1.0, off.y < 0.0 ? -1.0 : 1.0);
    float2 room = max(1.0 - ndc * side, 1e-3);
    float2 to = ndc + off * room / (room + abs(off)); // never past the side of the picture, and less bent close to it
    int2 at = clamp(int2((to * 0.5 + 0.5) * lubo.screen_params.xy), int2(0, 0), int2(lubo.screen_params.xy) - 1);
    uint id = vis_at(at);
    if (!vis_is_mesh(id)) return false;
    m = mesh_point(id, ray_o, world_ray(to));
    return m.wp.y < sp.y;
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
    float3 ray_d = world_ray(ndc);
    bool hit = vis_id != 0u && win_z > 0.0;
    float3 wp = ray_o + ray_d * 20000.0;
    Surface s; s.albedo = 0.0; s.rough = 1.0; s.metal = 0.0; s.n = ray_d; s.puddle = 0.0;
    float view_z = 0.0;
    MeshPoint m = {}; bool mesh = false;
    float3 drift = 0.0; // how far this point was from here in the last frame, besides the camera
    if (hit && (vis_id & kClothMask) == kClothBit) {
        uint slot = (vis_id >> 10) & 127u, tri = vis_id & 1023u;
        ClothRecord c = cloths[slot];
        ClothShown v0 = cloth_shown[slot * kClothNodes + cloth_corner(c.info.z, tri, 0u)], v1 = cloth_shown[slot * kClothNodes + cloth_corner(c.info.z, tri, 1u)], v2 = cloth_shown[slot * kClothNodes + cloth_corner(c.info.z, tri, 2u)];
        float3 w0 = v0.at + c.place.xyz - ray_o, e1 = v1.at - v0.at, e2 = v2.at - v0.at, hv = cross(ray_d, e2);
        float det = dot(e1, hv), b1 = 0.3333, b2 = 0.3333;
        if (abs(det) > 1e-12) { b1 = saturate(dot(-w0, hv) / det); b2 = saturate(dot(ray_d, cross(-w0, e1)) / det); float bs = b1 + b2; if (bs > 1.0) { b1 /= bs; b2 /= bs; } }
        float b0 = max(0.0, 1.0 - b1 - b2);
        wp = ray_o + w0 + e1 * b1 + e2 * b2;
        drift = (v0.was - v0.at) * b0 + (v1.was - v1.at) * b1 + (v2.was - v2.at) * b2;
        float3 n = normalize(unpack_unit(v0.normal) * b0 + unpack_unit(v1.normal) * b1 + unpack_unit(v2.normal) * b2);
        if (dot(n, -ray_d) < 0.0) n = -n;
        cloth_material(c, unpack_uv(v0.uv) * b0 + unpack_uv(v1.uv) * b1 + unpack_uv(v2.uv) * b2, n, length(wp - ray_o), s);
    } else if (hit && (vis_id & 0xC0000000u) == 0x40000000u) {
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
        m = mesh_point(vis_id, ray_o, ray_d);
        wp = m.wp; mesh = true; // its material waits until it is known whether water lies over it
    }
    float t_sea, t_solid = hit ? dot(wp - ray_o, ray_d) : 1e9, pixel = 2.0 / (lubo.screen_params.y * abs(vubo.proj_r[1].y));
    bool under = false, land = false, water = sea_meet(ray_o, ray_d, t_solid, ws.sea.x, pixel, t_sea, under);
    RiverHere river = {}; float share = 0.0;
    if (hit && !water) {
        river = river_at(wp.xz); share = near_share(wp.xz);
        water = stream_meet(ray_o, ray_d, wp, river, share, t_solid, pixel, t_sea);
        land = !water;
    }
    float3 sp = 0.0, look = ray_d; WaterFace face = {};
    float behind = t_solid - t_sea;
    if (water) {
        sp = ray_o + ray_d * t_sea;
        float deep = max(sp.y - wp.y, 0.0);
        face = water_face(ray_d, sp, t_sea, hit ? deep : 1.0, pixel);
        if (mesh && !under && deep < 14.0 && t_sea < 120.0) {
            MeshPoint seen = {}; float3 bent;
            if (look_under(ray_o, ray_d, sp, t_sea, face.n, deep, ndc, seen, bent)) { m = seen; wp = m.wp; look = bent; behind = 1e9; }
        }
    }
    if (mesh) s = world_material(instances[m.instance], tid.xy, wp, m.wn, look, m.lp, m.ln, m.uv, max(-mul_rows(lubo.view_r, float4(water ? sp : wp, 1.0)).z, 0.05));
    // What real surfaces reflect, a little inside the limits so that half floats cannot round out of them.
    // Leaves (-1) are left alone: their colour includes the shade of the crown.
    if (hit && s.metal <= 0.0 && s.metal > -0.5) s.albedo = clamp(s.albedo, 0.0252, 0.8490);
    if (water) {
        water_material(face, ray_d, sp, t_sea, behind, wp, hit, under, normalize(lubo.sun_dir_intensity.xyz), s);
        wp = sp; hit = true; drift = 0.0;
    } else if (land) {
        // A dark swash band ties the beach to the water.
        float top = 0.35 + 0.9 * sea.energy.w, wet = smoothstep(top, top * 0.35, wp.y - ws.sea.x) * step(ws.sea.x - sea.shore.w, wp.y);
        s.albedo *= 1.0 - 0.42 * wet; s.rough = lerp(s.rough, lerp(0.65, 0.34, smoothstep(0.45, 0.80, s.n.y)), wet); // steep rock sheds the water
        // So are the banks of a river, and ground that water has just run off.
        float bank = river.water ? smoothstep(0.30, 0.05, wp.y - river.level) : 0.0;
        if (share > 0.0) {
            bank = max(bank, near_wet(wp.xz, share));
            if (bank > 0.0) bank *= smoothstep(1.0, 0.3, wp.y - near_ground_top(wp.xz));
        }
        s.albedo *= 1.0 - 0.45 * bank; s.rough = lerp(s.rough, lerp(0.65, 0.30, smoothstep(0.45, 0.80, s.n.y)), bank);
    }
    if (land) world_marks(wp, lubo.params0.x, s);
    float4 cur = mul_rows(lubo.vp_r, float4(wp, 1.0)), prev = mul_rows(lubo.prev_vp_r, float4(wp + drift, 1.0));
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
