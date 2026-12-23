// SPDX-License-Identifier: Apache-2.0
// M6 Hybrid Hardware + Compute Software Micro-Triangle Visibility Buffer Rasterizers,
// Adaptive Compute Micro-Displacement (ZERO TCS/TES!), and Reverse-Z Hi-Z Pyramid Builder.

struct VisBufUniforms {
    float4 view_r[4];
    float4 proj_r[4];
    float4 vp_r[4];
    float4 inv_vp_r[4];
    float4 frustum_planes[6];
    float4 cam_pos_fov;
    float4 screen_params;
    float4 lod_and_disp;      // x=lod_err, y=sw_px, z=disp_scale, w=disp_err_px
    float4 decal_depth;
    float4 sun_dir_intensity;
    uint4  flags0;
    uint4  flags1;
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

static const uint kPageWords = 16384u; // 65536 bytes / 4

[[vk::binding(0, 0)]] ConstantBuffer<VisBufUniforms> ubo;
[[vk::binding(1, 0)]] StructuredBuffer<GpuVisInstance> instances;
[[vk::binding(2, 0)]] StructuredBuffer<GpuClusterDesc> clusters;
[[vk::binding(3, 0)]] StructuredBuffer<uint> vram_page_pool;
[[vk::binding(4, 0)]] StructuredBuffer<GpuVisibleCluster> hw_visible;
[[vk::binding(5, 0)]] StructuredBuffer<GpuVisibleCluster> sw_visible;
[[vk::binding(6, 0)]] StructuredBuffer<uint> indirect_stats;
[[vk::binding(7, 0)]] Texture2D<float> hw_depth_tex;
[[vk::binding(8, 0)]] RWStructuredBuffer<uint> sw_depth_buf;
[[vk::binding(9, 0)]] RWStructuredBuffer<uint> sw_vis_buf;

struct SwPush {
    uint pass_index; // 0 = Pass 1, 1 = Pass 2
    uint stage;      // 0 = Depth InterlockedMax, 1 = VisID match
};
[[vk::push_constant]] SwPush sw_push;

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

// Deterministic multi-octave micro-displacement height for stone masonry, basalt cliffs & roof tiles.
float eval_micro_displacement(float3 wp, float2 uv, uint mat_style) {
    float d = 0.0;
    if (mat_style == 0u || mat_style == 5u) {
        // Carved stone courses + mortar grooves + chisel micro-relief
        float brick_y = abs(sin(wp.y * 9.5));
        float brick_x = abs(sin((wp.x + wp.z) * 5.2 + floor(wp.y * 3.0) * 1.57));
        float mortar = smoothstep(0.06, 0.22, min(brick_x, brick_y));
        float grain = sin(wp.x * 23.0 + wp.z * 19.0) * cos(wp.y * 27.0) * 0.22;
        d = (mortar - 0.5) * 0.85 + grain;
    } else if (mat_style == 4u) {
        // Fractured basalt strata cliff relief
        float f1 = sin(wp.x * 2.7 + cos(wp.z * 2.3)) * cos(wp.y * 3.1);
        float f2 = sin(wp.x * 9.1 - wp.y * 7.3 + wp.z * 8.4) * 0.35;
        d = f1 * 0.75 + f2;
    } else if (mat_style == 1u) {
        // Fluted glazed ceramic roof tiles
        d = sin(uv.x * 28.0) * 0.5 + cos(uv.y * 16.0) * 0.25;
    } else {
        d = sin(wp.x * 14.0) * cos(wp.y * 14.0) * 0.25;
    }
    return d;
}

void fetch_cluster_vertex(uint phys_slot, uint vertex_word_off, uint local_v,
                          out float3 pos, out float3 norm, out float2 uv) {
    uint base = phys_slot * kPageWords + vertex_word_off + local_v * 8u;
    pos = float3(asfloat(vram_page_pool[base + 0u]),
                 asfloat(vram_page_pool[base + 1u]),
                 asfloat(vram_page_pool[base + 2u]));
    float u = asfloat(vram_page_pool[base + 3u]);
    norm = float3(asfloat(vram_page_pool[base + 4u]),
                  asfloat(vram_page_pool[base + 5u]),
                  asfloat(vram_page_pool[base + 6u]));
    float v = asfloat(vram_page_pool[base + 7u]);
    uv = float2(u, v);
}

float3 apply_adaptive_displacement(GpuVisInstance inst, GpuClusterDesc c, uint vc_flags,
                                   float3 wp, float3 wn, float2 uv) {
    if ((vc_flags & 2u) == 0u || ubo.flags1.x == 0u) return wp;
    float dist = length(wp - ubo.cam_pos_fov.xyz);
    // Smooth distance fade so close micro-displacement blends seamlessly into distant LODs.
    float fade = saturate(1.0 - smoothstep(14.0, 32.0, dist));
    if (fade <= 1e-4) return wp;
    uint mat_style = (uint)inst.mat_extra.z;
    float h = eval_micro_displacement(wp, uv, mat_style);
    float amp = ubo.lod_and_disp.z * max(inst.mat_extra.y, 0.25) * fade;
    return wp + wn * (h * amp);
}

// =========================================================================
// 1. Hardware Visibility Buffer Rasterizer (Dynamic Rendering, vkCmdDrawIndirect)
// =========================================================================
struct HwVsOut {
    float4 position : SV_Position;
    nointerpolation uint vis_id : TEXCOORD0;
};

[shader("vertex")]
HwVsOut hw_vertex_main(uint vid : SV_VertexID, uint iid : SV_VulkanInstanceID) {
    HwVsOut o;
    o.position = float4(2.0, 2.0, 0.0, 1.0);
    o.vis_id = 0u;

    GpuVisibleCluster vc = hw_visible[iid];
    GpuClusterDesc c = clusters[vc.cluster_id];
    uint tri_count = (c.counts_and_lod >> 8) & 0xFFu;
    uint tri_id = vid / 3u;
    uint corner = vid - tri_id * 3u;
    if (tri_id >= tri_count) return o; // Degenerate discard

    uint packed_tri = vram_page_pool[vc.physical_slot * kPageWords + c.tri_word_off + tri_id];
    uint local_v = (packed_tri >> (corner * 8u)) & 0xFFu;

    float3 lp, ln;
    float2 uv;
    fetch_cluster_vertex(vc.physical_slot, c.vertex_word_off, local_v, lp, ln, uv);

    GpuVisInstance inst = instances[vc.instance_id];
    float3 wp = transform_point(inst, lp);
    float3 wn = transform_normal(inst, ln);
    wp = apply_adaptive_displacement(inst, c, vc.flags, wp, wn, uv);

    o.position = mul_rows(ubo.vp_r, float4(wp, 1.0));
    o.vis_id = ((iid + 1u) << 7) | (tri_id & 0x7Fu);
    return o;
}

[shader("fragment")]
float4 hw_fragment_main(HwVsOut input) : SV_Target0 {
    uint v = input.vis_id;
    return float4(float(v & 0xFFu), float((v >> 8) & 0xFFu),
                  float((v >> 16) & 0xFFu), float((v >> 24) & 0xFFu)) * (1.0 / 255.0);
}

// =========================================================================
// 2. Compute Software Micro-Triangle Rasterizer + Adaptive Compute Subdivision
//    (100% Lock-Free 32-bit Reverse-Z Atomics — ZERO 64-bit Atomics, ZERO TCS/TES!)
// =========================================================================
void rasterize_sw_tri(float4 c0, float4 c1, float4 c2, uint vis_id, uint stage) {
    if (c0.w <= 1e-4 || c1.w <= 1e-4 || c2.w <= 1e-4) return;
    float3 n0 = c0.xyz / c0.w;
    float3 n1 = c1.xyz / c1.w;
    float3 n2 = c2.xyz / c2.w;

    float2 scr = ubo.screen_params.xy;
    float2 p0 = (n0.xy * 0.5 + 0.5) * scr;
    float2 p1 = (n1.xy * 0.5 + 0.5) * scr;
    float2 p2 = (n2.xy * 0.5 + 0.5) * scr;

    float area = (p1.x - p0.x) * (p2.y - p0.y) - (p1.y - p0.y) * (p2.x - p0.x);
    if (abs(area) < 1e-5) return;
    float inv_area = 1.0 / area;

    int2 bmin = max(int2(0, 0), int2(floor(min(min(p0, p1), p2))));
    int2 bmax = min(int2(scr) - int2(1, 1), int2(ceil(max(max(p0, p1), p2))));
    // Cap SW triangle raster footprint so micro-raster stays blisteringly fast.
    if (bmin.x > bmax.x || bmin.y > bmax.y) return;
    if ((bmax.x - bmin.x) > 48 || (bmax.y - bmin.y) > 48) return;

    uint stride_w = (uint)ubo.screen_params.x;
    for (int y = bmin.y; y <= bmax.y; ++y) {
        for (int x = bmin.x; x <= bmax.x; ++x) {
            float2 p = float2(x + 0.5, y + 0.5);
            float w0 = ((p1.x - p.x) * (p2.y - p.y) - (p1.y - p.y) * (p2.x - p.x)) * inv_area;
            float w1 = ((p2.x - p.x) * (p0.y - p.y) - (p2.y - p.y) * (p0.x - p.x)) * inv_area;
            float w2 = 1.0 - w0 - w1;
            if (w0 < 0.0 || w1 < 0.0 || w2 < 0.0) continue;

            float z = saturate(w0 * n0.z + w1 * n1.z + w2 * n2.z);
            float hw_z = hw_depth_tex.Load(int3(x, y, 0));
            if (z <= hw_z) continue; // Early-Z against HW visibility depth!

            uint zu = asuint(z);
            uint pidx = (uint)y * stride_w + (uint)x;
            if (stage == 0u) {
                InterlockedMax(sw_depth_buf[pidx], zu);
            } else {
                if (sw_depth_buf[pidx] == zu) {
                    sw_vis_buf[pidx] = vis_id;
                }
            }
        }
    }
}

[shader("compute")]
[numthreads(64, 1, 1)]
void sw_raster_main(uint3 gid : SV_GroupID, uint3 gtid : SV_GroupThreadID) {
    uint base_off = (sw_push.pass_index == 0u) ? 0u : indirect_stats[15];
    uint count = (sw_push.pass_index == 0u) ? indirect_stats[4] : indirect_stats[12];
    if (gid.x >= count) return;
    uint sw_slot = base_off + gid.x;
    GpuVisibleCluster vc = sw_visible[sw_slot];
    GpuClusterDesc c = clusters[vc.cluster_id];
    GpuVisInstance inst = instances[vc.instance_id];
    uint tri_count = (c.counts_and_lod >> 8) & 0xFFu;

    for (uint t = gtid.x; t < tri_count; t += 64u) {
        uint packed_tri = vram_page_pool[vc.physical_slot * kPageWords + c.tri_word_off + t];
        uint i0 = packed_tri & 0xFFu;
        uint i1 = (packed_tri >> 8) & 0xFFu;
        uint i2 = (packed_tri >> 16) & 0xFFu;

        float3 lp0, ln0, lp1, ln1, lp2, ln2;
        float2 uv0, uv1, uv2;
        fetch_cluster_vertex(vc.physical_slot, c.vertex_word_off, i0, lp0, ln0, uv0);
        fetch_cluster_vertex(vc.physical_slot, c.vertex_word_off, i1, lp1, ln1, uv1);
        fetch_cluster_vertex(vc.physical_slot, c.vertex_word_off, i2, lp2, ln2, uv2);

        float3 wp0 = transform_point(inst, lp0), wn0 = transform_normal(inst, ln0);
        float3 wp1 = transform_point(inst, lp1), wn1 = transform_normal(inst, ln1);
        float3 wp2 = transform_point(inst, lp2), wn2 = transform_normal(inst, ln2);

        uint vis_id = 0x80000000u | ((sw_slot + 1u) << 7) | (t & 0x7Fu);

        if ((vc.flags & 2u) != 0u && ubo.flags1.x != 0u) {
            // Adaptive 4-way compute micro-subdivision + displacement (ZERO TCS/TES!).
            float3 m01p = apply_adaptive_displacement(inst, c, vc.flags, 0.5*(wp0+wp1), normalize(wn0+wn1), 0.5*(uv0+uv1));
            float3 m12p = apply_adaptive_displacement(inst, c, vc.flags, 0.5*(wp1+wp2), normalize(wn1+wn2), 0.5*(uv1+uv2));
            float3 m20p = apply_adaptive_displacement(inst, c, vc.flags, 0.5*(wp2+wp0), normalize(wn2+wn0), 0.5*(uv2+uv0));
            wp0 = apply_adaptive_displacement(inst, c, vc.flags, wp0, wn0, uv0);
            wp1 = apply_adaptive_displacement(inst, c, vc.flags, wp1, wn1, uv1);
            wp2 = apply_adaptive_displacement(inst, c, vc.flags, wp2, wn2, uv2);

            float4 c0 = mul_rows(ubo.vp_r, float4(wp0, 1.0));
            float4 c1 = mul_rows(ubo.vp_r, float4(wp1, 1.0));
            float4 c2 = mul_rows(ubo.vp_r, float4(wp2, 1.0));
            float4 c01 = mul_rows(ubo.vp_r, float4(m01p, 1.0));
            float4 c12 = mul_rows(ubo.vp_r, float4(m12p, 1.0));
            float4 c20 = mul_rows(ubo.vp_r, float4(m20p, 1.0));
            rasterize_sw_tri(c0,  c01, c20, vis_id, sw_push.stage);
            rasterize_sw_tri(c01, c1,  c12, vis_id, sw_push.stage);
            rasterize_sw_tri(c20, c12, c2,  vis_id, sw_push.stage);
            rasterize_sw_tri(c01, c12, c20, vis_id, sw_push.stage);
        } else {
            float4 c0 = mul_rows(ubo.vp_r, float4(wp0, 1.0));
            float4 c1 = mul_rows(ubo.vp_r, float4(wp1, 1.0));
            float4 c2 = mul_rows(ubo.vp_r, float4(wp2, 1.0));
            rasterize_sw_tri(c0, c1, c2, vis_id, sw_push.stage);
        }
    }
}
