// SPDX-License-Identifier: Apache-2.0
// M6 GPU-Driven Two-Pass Reverse-Z Hi-Z Culling, Monotonic Cluster-DAG Cut,
// VRAM Page Residency Feedback & Reverse-Z Hi-Z Pyramid Builder (Vulkan 1.3+).

struct VisBufUniforms {
    float4 view_r[4];
    float4 proj_r[4];
    float4 vp_r[4];
    float4 inv_vp_r[4];
    float4 frustum_planes[6];
    float4 cam_pos_fov;       // xyz = cam pos, w = cot(fov_y / 2)
    float4 screen_params;     // x = w, y = h, z = 1/w, w = 1/h
    float4 lod_and_disp;      // x = lod_err_px, y = sw_raster_px, z = disp_scale, w = disp_err_px
    float4 decal_depth;       // x = near, y = far, z = slices/ln(far/near), w = ln(near)
    float4 sun_dir_intensity; // xyz = sun dir, w = sun intensity
    uint4  flags0;            // x=hiz, y=two_pass, z=cone, w=sw_raster
    uint4  flags1;            // x=disp, y=decals, z=svt, w=debug_mode
    uint4  counts;            // x=instance_count, y=page_count, z=decal_count, w=hiz_mip_count
    uint4  frame_info;        // x=frame_index, y=has_prev_hiz, z=max_vis_clusters, w=max_disocc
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
    float4 sphere;            // center.xyz, radius
    float4 parent_sphere;     // parent_center.xyz, parent_radius
    float4 cone;              // cone_axis.xyz, cone_cutoff
    float  cluster_error;
    float  parent_error;
    uint   page_id;
    uint   vertex_word_off;
    uint   tri_word_off;
    uint   counts_and_lod;    // vcnt[7:0] | tcnt[15:8] | lod[23:16] | flags[31:24]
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
    uint flags; // bit0=sw, bit1=displaced, bit2=fallback_root, bit3=pass2
};

struct GpuCullTask {
    uint instance_id;
    uint cluster_id;
};

// Indirect buffer + live atomic counters (32 uints = 128 bytes):
// [0..3]   hw_draw_p1    (vertexCount=372, instanceCount, firstVertex=0, firstInstance=0)
// [4..7]   sw_disp_p1    (x, y=1, z=1, base=0)
// [8..11]  hw_draw_p2    (vertexCount=372, instanceCount, firstVertex=0, firstInstance=p1_cnt)
// [12..15] sw_disp_p2    (x, y=1, z=1, base=p1_cnt)
// [16..19] cull_p2_disp  (x, y=1, z=1, disocc_count)
// [20] pass1_visible, [21] pass2_disoccluded, [22] frustum_culled, [23] cone_culled,
// [24] hiz_culled, [25] hw_clusters, [26] sw_clusters, [27] displaced_clusters,
// [28] hw_total_alloc, [29] sw_total_alloc, [30] disocc_alloc, [31] reserved
[[vk::binding(0, 0)]] ConstantBuffer<VisBufUniforms> ubo;
[[vk::binding(1, 0)]] StructuredBuffer<GpuVisInstance> instances;
[[vk::binding(2, 0)]] StructuredBuffer<GpuClusterDesc> clusters;
[[vk::binding(3, 0)]] StructuredBuffer<uint> page_table;
[[vk::binding(4, 0)]] RWStructuredBuffer<uint> residency_feedback;
[[vk::binding(5, 0)]] RWStructuredBuffer<uint> indirect_stats;
[[vk::binding(6, 0)]] RWStructuredBuffer<GpuVisibleCluster> hw_visible;
[[vk::binding(7, 0)]] RWStructuredBuffer<GpuVisibleCluster> sw_visible;
[[vk::binding(8, 0)]] RWStructuredBuffer<GpuCullTask> disocc_queue;
[[vk::binding(9, 0)]] Texture2D<float> hiz_prev_tex;
[[vk::binding(10, 0)]] Texture2D<float> hiz_cur_tex;
[[vk::binding(11, 0)]] RWStructuredBuffer<uint> sw_depth_buf;
[[vk::binding(12, 0)]] RWStructuredBuffer<uint> sw_vis_buf;
[[vk::binding(13, 0)]] RWStructuredBuffer<uint> svt_feedback;

float4 mul_rows(float4 r[4], float4 v) {
    return float4(dot(r[0], v), dot(r[1], v), dot(r[2], v), dot(r[3], v));
}

float3 transform_point(GpuVisInstance inst, float3 p) {
    float4 hp = float4(p, 1.0);
    return float3(dot(inst.model_r0, hp), dot(inst.model_r1, hp), dot(inst.model_r2, hp));
}

float3 transform_dir(GpuVisInstance inst, float3 d) {
    return normalize(float3(dot(inst.model_r0.xyz, d), dot(inst.model_r1.xyz, d), dot(inst.model_r2.xyz, d)));
}

float project_error_px(float err_world, float3 center_ws, float radius_ws) {
    float dist = max(length(center_ws - ubo.cam_pos_fov.xyz) - radius_ws, 0.15);
    return (err_world * ubo.cam_pos_fov.w * ubo.screen_params.y * 0.5) / dist;
}

bool sphere_in_frustum(float3 c, float r) {
    [unroll]
    for (uint i = 0; i < 6; ++i) {
        if (dot(ubo.frustum_planes[i].xyz, c) + ubo.frustum_planes[i].w < -r) {
            return false;
        }
    }
    return true;
}

// Projects bounding sphere to screen NDC rect + nearest Reverse-Z depth, and tests Hi-Z min pyramid.
// Returns true if occluded (should cull).
bool is_hiz_occluded(Texture2D<float> hiz_tex, float3 center_ws, float radius_ws, out float out_px_extent) {
    out_px_extent = 64.0;
    float4 view_c = mul_rows(ubo.view_r, float4(center_ws, 1.0));
    float dist_z = -view_c.z; // Positive forward depth
    if (dist_z - radius_ws <= 0.15) {
        out_px_extent = ubo.screen_params.x;
        return false; // Intersects near plane -> conservatively visible
    }

    // Approximate projected screen radius in pixels.
    float proj_r_ndc = (radius_ws * ubo.cam_pos_fov.w) / max(dist_z - radius_ws, 0.15);
    out_px_extent = proj_r_ndc * ubo.screen_params.y;

    if (ubo.flags0.x == 0u || ubo.counts.w == 0u) return false;

    // Project sphere center and nearest point to camera for conservative Reverse-Z depth.
    float4 clip_c = mul_rows(ubo.vp_r, float4(center_ws, 1.0));
    if (clip_c.w <= 1e-4) return false;
    float2 ndc_c = clip_c.xy / clip_c.w;
    float2 uv_c = ndc_c * 0.5 + 0.5;

    float aspect = ubo.screen_params.x * ubo.screen_params.w;
    float2 half_uv = float2(proj_r_ndc / max(aspect, 0.25), proj_r_ndc) * 0.5;
    float2 uv_min = saturate(uv_c - half_uv);
    float2 uv_max = saturate(uv_c + half_uv);

    float3 to_cam = normalize(ubo.cam_pos_fov.xyz - center_ws);
    float3 near_pt = center_ws + to_cam * radius_ws;
    float4 clip_near = mul_rows(ubo.vp_r, float4(near_pt, 1.0));
    if (clip_near.w <= 1e-4) return false;
    float sphere_max_z = saturate(clip_near.z / clip_near.w); // Nearest Z in Reverse-Z [0..1]

    float2 rect_px = (uv_max - uv_min) * ubo.screen_params.xy;
    float max_dim = max(rect_px.x, rect_px.y);
    uint max_mip = ubo.counts.w - 1u;
    uint mip = min(max_mip, (uint)ceil(log2(max(max_dim, 1.0))));

    uint mip_w = max(1u, ((uint)ubo.screen_params.x) >> mip);
    uint mip_h = max(1u, ((uint)ubo.screen_params.y) >> mip);
    int2 p0 = clamp(int2(uv_min * float2(mip_w, mip_h)), int2(0, 0), int2(mip_w - 1u, mip_h - 1u));
    int2 p1 = clamp(int2(uv_max * float2(mip_w, mip_h)), int2(0, 0), int2(mip_w - 1u, mip_h - 1u));

    float d00 = hiz_tex.Load(int3(p0.x, p0.y, mip));
    float d10 = hiz_tex.Load(int3(p1.x, p0.y, mip));
    float d01 = hiz_tex.Load(int3(p0.x, p1.y, mip));
    float d11 = hiz_tex.Load(int3(p1.x, p1.y, mip));
    float hiz_min_z = min(min(d00, d10), min(d01, d11));

    // In Reverse-Z, smaller depth = farther away. If the sphere's nearest Z is farther than
    // the farthest depth in the Hi-Z footprint, the cluster is conservatively occluded!
#ifdef SAGE2_WORLD
    // Kilometres away Reverse-Z depth is far below any absolute bias.
    return sphere_max_z < hiz_min_z - min(0.0005, hiz_min_z * 0.002);
#else
    return sphere_max_z < hiz_min_z - 0.0005;
#endif
}

bool all_children_resident(GpuClusterDesc c) {
    if (c.child_page_count == 0u) return true;
    uint limit = min(c.child_page_count, 32u);
    for (uint i = 0; i < limit; ++i) {
        if (page_table[c.child_page_first + i] == 0xFFFFFFFFu) return false;
    }
    return true;
}

void emit_visible_cluster(uint inst_id, uint cluster_id, uint phys_slot, GpuClusterDesc c,
                          float px_extent, bool is_fallback, bool is_pass2) {
    bool is_disp_eligible = ((c.counts_and_lod >> 24) & 2u) != 0u && ubo.flags1.x != 0u &&
                            (px_extent >= ubo.lod_and_disp.w * 20.0);
    bool use_sw = (ubo.flags0.w != 0u) && (px_extent <= ubo.lod_and_disp.y);
    uint cflags = (use_sw ? 1u : 0u) | (is_disp_eligible ? 2u : 0u) |
                  (is_fallback ? 4u : 0u) | (is_pass2 ? 8u : 0u);

    if (is_disp_eligible) {
        InterlockedAdd(indirect_stats[27], 1u);
    }
    if (is_pass2) {
        InterlockedAdd(indirect_stats[21], 1u);
    } else {
        InterlockedAdd(indirect_stats[20], 1u);
    }

    if (use_sw) {
        uint slot;
        InterlockedAdd(indirect_stats[29], 1u, slot);
        if (slot < ubo.frame_info.z) {
            GpuVisibleCluster vc;
            vc.instance_id = inst_id;
            vc.cluster_id = cluster_id;
            vc.physical_slot = phys_slot;
            vc.flags = cflags;
            sw_visible[slot] = vc;
            InterlockedAdd(indirect_stats[is_pass2 ? 12 : 4], 1u);
            InterlockedAdd(indirect_stats[26], 1u);
        }
    } else {
        uint slot;
        InterlockedAdd(indirect_stats[28], 1u, slot);
        if (slot < ubo.frame_info.z) {
            GpuVisibleCluster vc;
            vc.instance_id = inst_id;
            vc.cluster_id = cluster_id;
            vc.physical_slot = phys_slot;
            vc.flags = cflags;
            hw_visible[slot] = vc;
            InterlockedAdd(indirect_stats[is_pass2 ? 9 : 1], 1u);
            InterlockedAdd(indirect_stats[25], 1u);
        }
    }
}

[shader("compute")]
[numthreads(64, 1, 1)]
void clear_main(uint3 tid : SV_DispatchThreadID) {
    uint idx = tid.x;
    if (idx == 0u) {
        // hw_draw_p1
        indirect_stats[0] = 372u; indirect_stats[1] = 0u; indirect_stats[2] = 0u; indirect_stats[3] = 0u;
        // sw_disp_p1
        indirect_stats[4] = 0u;   indirect_stats[5] = 1u; indirect_stats[6] = 1u; indirect_stats[7] = 0u;
        // hw_draw_p2
        indirect_stats[8] = 372u; indirect_stats[9] = 0u; indirect_stats[10] = 0u; indirect_stats[11] = 0u;
        // sw_disp_p2
        indirect_stats[12] = 0u;  indirect_stats[13] = 1u; indirect_stats[14] = 1u; indirect_stats[15] = 0u;
        // cull_p2_disp
        indirect_stats[16] = 0u;  indirect_stats[17] = 1u; indirect_stats[18] = 1u; indirect_stats[19] = 0u;
        // stats
        for (uint k = 20u; k < 32u; ++k) indirect_stats[k] = 0u;
    }
    if (idx < ubo.counts.y) {
        residency_feedback[idx] = 0u;
    }
    if (idx < 1024u) {
        svt_feedback[idx] = 0u;
    }
    uint total_px = (uint)ubo.screen_params.x * (uint)ubo.screen_params.y;
    for (uint p = idx; p < total_px; p += 65536u) {
        sw_depth_buf[p] = 0u;
        sw_vis_buf[p] = 0u;
    }
}

// Pass 1: 1 workgroup per instance (64 threads stride over the instance's Cluster-DAG).
[shader("compute")]
[numthreads(64, 1, 1)]
void cull_pass1_main(uint3 gid : SV_GroupID, uint3 gtid : SV_GroupThreadID) {
    uint inst_id = gid.x;
    if (inst_id >= ubo.counts.x) return;
    GpuVisInstance inst = instances[inst_id];
    float err_thresh = max(ubo.lod_and_disp.x, 0.25);

    for (uint ci = gtid.x; ci < inst.cluster_count; ci += 64u) {
        uint cluster_id = inst.cluster_first + ci;
        GpuClusterDesc c = clusters[cluster_id];

        float3 p_center = transform_point(inst, c.parent_sphere.xyz);
        float p_radius = c.parent_sphere.w * inst.max_scale;
        float3 c_center = transform_point(inst, c.sphere.xyz);
        float c_radius = c.sphere.w * inst.max_scale;

        float parent_err_px = (c.parent_error >= 1e20) ? 1e20 : project_error_px(c.parent_error * inst.max_scale, p_center, p_radius);
        float cluster_err_px = project_error_px(c.cluster_error * inst.max_scale, c_center, c_radius);

        // Parent must be too coarse for this cluster to be on the active cut.
        if (parent_err_px <= err_thresh) continue;

        bool fine_enough = (cluster_err_px <= err_thresh);
        bool children_ok = all_children_resident(c);
        bool is_fallback = false;

        if (!fine_enough) {
            // Only draw this coarser cluster if its finer children were evicted from VRAM!
            if (children_ok) continue;
            is_fallback = true;
        }

        // Frustum cull before requesting VRAM pages (don't stream off-screen geometry!).
        if (!sphere_in_frustum(c_center, c_radius)) {
            InterlockedAdd(indirect_stats[22], 1u);
            continue;
        }

        // Check VRAM page residency ("deleting vertices" feedback loop).
        uint phys_slot = page_table[c.page_id];
        uint prio_u32 = max(1u, min(65535u, (uint)(parent_err_px * 16.0) + 1u));
        // Always touch residency feedback for visible fine pages so streamer knows they are hot!
        InterlockedMax(residency_feedback[c.page_id], prio_u32);
        if (phys_slot == 0xFFFFFFFFu) {
            // Page is currently evicted; ancestor fallback cluster renders seamlessly this frame!
            continue;
        }

        // Backface normal-cone culling (disabled on coarse HLOD fallback clusters to preserve watertight silhouettes).
#ifdef SAGE2_WORLD
        bool closed = inst.mat_extra.z == 8.0; // terrain only: props are open sheets or stretched, which bends the cone
#else
        const bool closed = true;
#endif
        if (closed && !is_fallback && ubo.flags0.z != 0u && c.cone.w < 0.999) {
            float3 cone_axis_ws = transform_dir(inst, c.cone.xyz);
            float3 view_dir = normalize(c_center - ubo.cam_pos_fov.xyz);
            if (dot(view_dir, cone_axis_ws) >= c.cone.w + (c_radius / max(length(c_center - ubo.cam_pos_fov.xyz), 0.15))) {
                InterlockedAdd(indirect_stats[23], 1u);
                continue;
            }
        }

        // Previous-frame Reverse-Z Hi-Z occlusion culling (Pass 1).
        float px_extent = 64.0;
        if (ubo.frame_info.y != 0u && is_hiz_occluded(hiz_prev_tex, c_center, c_radius, px_extent)) {
            InterlockedAdd(indirect_stats[24], 1u);
            if (ubo.flags0.y != 0u) {
                uint dslot;
                InterlockedAdd(indirect_stats[30], 1u, dslot);
                if (dslot < ubo.frame_info.w) {
                    GpuCullTask task;
                    task.instance_id = inst_id;
                    task.cluster_id = cluster_id;
                    disocc_queue[dslot] = task;
                }
            }
            continue;
        }

        emit_visible_cluster(inst_id, cluster_id, phys_slot, c, px_extent, is_fallback, false);
    }
}

// Prepares Pass 2 indirect dispatch counts & base offsets cleanly on the GPU.
[shader("compute")]
[numthreads(1, 1, 1)]
void prep_pass2_main() {
    uint disocc = min(indirect_stats[30], ubo.frame_info.w);
    indirect_stats[16] = (disocc + 63u) / 64u;
    indirect_stats[17] = 1u;
    indirect_stats[18] = 1u;
    indirect_stats[19] = disocc;
    // Pass 2 HW draws begin right after Pass 1 HW instances in the shared hw_visible buffer.
    indirect_stats[11] = indirect_stats[1];
    // Pass 2 SW clusters begin right after Pass 1 SW clusters in the shared sw_visible buffer.
    indirect_stats[15] = indirect_stats[4];
}

// Pass 2: Re-tests Pass 1 Hi-Z culled clusters against current-frame Hi-Z (zero occlusion pop-in!).
[shader("compute")]
[numthreads(64, 1, 1)]
void cull_pass2_main(uint3 tid : SV_DispatchThreadID) {
    uint disocc_total = indirect_stats[19];
    if (tid.x >= disocc_total) return;
    GpuCullTask task = disocc_queue[tid.x];
    GpuVisInstance inst = instances[task.instance_id];
    GpuClusterDesc c = clusters[task.cluster_id];

    uint phys_slot = page_table[c.page_id];
    if (phys_slot == 0xFFFFFFFFu) return;

    float3 c_center = transform_point(inst, c.sphere.xyz);
    float c_radius = c.sphere.w * inst.max_scale;
    float px_extent = 64.0;
    if (is_hiz_occluded(hiz_cur_tex, c_center, c_radius, px_extent)) {
        return; // Confirmed occluded in current frame too.
    }
    emit_visible_cluster(task.instance_id, task.cluster_id, phys_slot, c, px_extent, false, true);
}
