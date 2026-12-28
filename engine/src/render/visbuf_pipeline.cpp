// SPDX-License-Identifier: Apache-2.0
// M6 GPU-Driven Visibility Buffer, Two-Pass Reverse-Z Hi-Z, Hybrid HW+SW Rasterization,
// Adaptive Compute Micro-Displacement, Bounded VRAM Page Eviction & Clustered Decals.
#include "visbuf_pipeline.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace sage2::render {
namespace {

#ifdef SAGE2_WITH_GRAPHICS
constexpr std::uint32_t kMaxVisibleClusters = 262144u;
constexpr std::uint32_t kMaxDisoccTasks     = 262144u;
constexpr std::uint32_t kMaxHizMips         = 10u;

struct SwPush {
    std::uint32_t pass_index;
    std::uint32_t stage;
};

struct HizPush {
    std::uint32_t src_w;
    std::uint32_t src_h;
    std::uint32_t dst_w;
    std::uint32_t dst_h;
    std::uint32_t is_mip0;
};

math::Mat4 mat4_mul_cm(const math::Mat4& a, const math::Mat4& b) noexcept {
    math::Mat4 out{};
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            out.m[c * 4 + r] =
                a.m[0 * 4 + r] * b.m[c * 4 + 0] +
                a.m[1 * 4 + r] * b.m[c * 4 + 1] +
                a.m[2 * 4 + r] * b.m[c * 4 + 2] +
                a.m[3 * 4 + r] * b.m[c * 4 + 3];
        }
    }
    return out;
}

// Column-major Reverse-Z Vulkan perspective projection (Y-down clip space, near->1, far->0).
math::Mat4 perspective_reverse_z_vk(float fov_y_rad, float aspect, float near_z, float far_z) noexcept {
    const float f = 1.0f / std::tan(fov_y_rad * 0.5f);
    const float nz = std::max(near_z, 0.05f);
    const float fz = std::max(far_z, nz + 1.0f);
    math::Mat4 p{};
    p.m[0]  = f / std::max(aspect, 0.1f);
    p.m[5]  = -f; // Vulkan Y-down clip space
    p.m[10] = nz / (fz - nz);
    p.m[11] = -1.0f;
    p.m[14] = (fz * nz) / (fz - nz);
    p.m[15] = 0.0f; // Mat4 starts as identity; leaving 1 here draws from a metre behind the eye
    return p;
}

void store_rows_from_cm(const math::Mat4& cm, float dst[4][4]) noexcept {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            dst[r][c] = cm.m[c * 4 + r];
        }
    }
}

void extract_frustum_planes(const float vp_r[4][4], float planes[6][4]) noexcept {
    auto norm = [](float p[4]) {
        const float len = std::sqrt(p[0]*p[0] + p[1]*p[1] + p[2]*p[2]);
        if (len > 1e-6f) { p[0] /= len; p[1] /= len; p[2] /= len; p[3] /= len; }
    };
    for (int i = 0; i < 4; ++i) {
        planes[0][i] = vp_r[3][i] + vp_r[0][i]; // Left   (x >= -w)
        planes[1][i] = vp_r[3][i] - vp_r[0][i]; // Right  (x <=  w)
        planes[2][i] = vp_r[3][i] + vp_r[1][i]; // Top    (y >= -w)
        planes[3][i] = vp_r[3][i] - vp_r[1][i]; // Bottom (y <=  w)
        planes[4][i] = vp_r[2][i];              // Far    (z >=  0 in Reverse-Z)
        planes[5][i] = vp_r[3][i] - vp_r[2][i]; // Near   (z <=  w in Reverse-Z)
    }
    for (int p = 0; p < 6; ++p) norm(planes[p]);
}
#endif

Sage2Quat quat_from_euler_y(float yaw_rad) noexcept {
    return {0.0f, std::sin(yaw_rad * 0.5f), 0.0f, std::cos(yaw_rad * 0.5f)};
}

} // namespace

Sage2VisBufSettings VisBufPipeline::default_settings() noexcept {
    Sage2VisBufSettings s{};
    s.debug_mode = SAGE2_VISBUF_DEBUG_LIT;
    s.enable_hiz_culling = 1u;
    s.enable_two_pass_hiz = 1u;
    s.enable_cone_culling = 1u;
    s.enable_sw_micro_raster = 1u;
    s.enable_micro_displacement = 1u;
    s.enable_decals = 1u;
    s.enable_svt_feedback = 1u;
    s.lod_error_threshold_px = 1.25f;
    s.sw_raster_pixel_threshold = 22.0f;
    s.displacement_scale = 0.06f;
    s.displacement_error_px = 1.5f;
    s.max_uploads_per_frame = 8u;
    s.eviction_grace_frames = 6u;
    s.vram_page_budget_bytes = 16u * 1024u * 1024u;
    s.svt_cache_budget_bytes = 8u * 1024u * 1024u;
    return s;
}

VisBufPipeline::VisBufPipeline()
    : settings_{default_settings()},
      streamer_{settings_.vram_page_budget_bytes},
      svt_{settings_.svt_cache_budget_bytes} {}

VisBufPipeline::~VisBufPipeline() {
#ifdef SAGE2_WITH_GRAPHICS
    destroy_gpu();
#endif
}

void VisBufPipeline::set_settings(const Sage2VisBufSettings& s) noexcept {
    settings_ = s;
    settings_.debug_mode = std::min(settings_.debug_mode, SAGE2_VISBUF_DEBUG_DECALS);
    settings_.lod_error_threshold_px = std::clamp(settings_.lod_error_threshold_px, 0.25f, 32.0f);
    settings_.sw_raster_pixel_threshold = std::clamp(settings_.sw_raster_pixel_threshold, 2.0f, 128.0f);
    settings_.displacement_scale = std::clamp(settings_.displacement_scale, 0.0f, 0.5f);
    settings_.displacement_error_px = std::clamp(settings_.displacement_error_px, 0.25f, 16.0f);
    settings_.max_uploads_per_frame = std::clamp(settings_.max_uploads_per_frame, 1u, 64u);
    settings_.vram_page_budget_bytes = std::clamp<std::uint64_t>(settings_.vram_page_budget_bytes, 512u * 1024u, 256u * 1024u * 1024u);
    settings_.svt_cache_budget_bytes = std::clamp<std::uint64_t>(settings_.svt_cache_budget_bytes, 1024u * 1024u, 64u * 1024u * 1024u);
    streamer_.set_budget(settings_.vram_page_budget_bytes);
    svt_.set_budget(settings_.svt_cache_budget_bytes);
}

void VisBufPipeline::set_streaming_foci(std::span<const Sage2Vec3> foci) {
    streamer_.set_streaming_foci(foci);
}

Sage2VisBufStats VisBufPipeline::stats() const noexcept {
    Sage2VisBufStats st{};
    st.total_virtual_triangles = total_virtual_tris_;
    st.total_virtual_clusters = total_virtual_clusters_;
    st.vram_page_pool_bytes = streamer_.pool_bytes();
    st.vram_resident_bytes = streamer_.resident_bytes();
    st.pages_streamed_in = streamer_.pages_streamed_in();
    st.pages_evicted = streamer_.pages_evicted();
    st.total_instances = static_cast<std::uint32_t>(instances_.size());
    st.total_pages = streamer_.total_pages();
    st.resident_pages = streamer_.resident_pages();
    st.pinned_root_pages = streamer_.pinned_root_pages();
    st.pages_requested_last_frame = streamer_.pages_requested_last_frame();
    st.pass1_visible_clusters = stat_pass1_vis_;
    st.pass2_disoccluded_clusters = stat_pass2_disocc_;
    st.frustum_culled_clusters = stat_frustum_culled_;
    st.cone_culled_clusters = stat_cone_culled_;
    st.hiz_culled_clusters = stat_hiz_culled_;
    st.hw_raster_clusters = stat_hw_clusters_;
    st.sw_raster_clusters = stat_sw_clusters_;
    st.displaced_clusters = stat_displaced_clusters_;
    st.svt_resident_tiles = svt_.resident_tiles();
    st.svt_evicted_tiles = svt_.evicted_tiles();
    st.active_decals = decals_.count();
    st.hiz_mip_count = hiz_mip_count_;
    return st;
}

std::uint32_t VisBufPipeline::register_mesh(Sage2AssetHandle handle, std::span<const GpuTriangle> tris,
                                            const ClusterCookOptions& opts) {
    CookedClusterMesh cooked = cook_cluster_dag(tris, opts);
    if (cooked.clusters.empty() || cooked.pages.empty()) return 0u;

    const std::uint32_t cluster_base = static_cast<std::uint32_t>(global_clusters_.size());
    const std::uint32_t page_base = streamer_.total_pages();
    const std::uint32_t page_count = static_cast<std::uint32_t>(cooked.pages.size());

    // Store mesh first so ClusterPage::words pointers stay stable after push_back?
    // Move into unique_ptr or reserve: we keep pages inside meshes_ and re-bind pointers cleanly if needed.
    VisBufMeshRecord rec{};
    rec.handle = handle;
    rec.cooked = std::move(cooked);
    rec.global_cluster_first = cluster_base;
    rec.global_page_first = page_base;

    for (auto c : rec.cooked.clusters) {
        c.page_id += page_base;
        if (c.child_page_count > 0u) c.child_page_first += page_base;
        global_clusters_.push_back(c);
    }
    meshes_.push_back(std::move(rec));

    // Re-registering pages uses stable addresses from meshes_.back().cooked.pages
    // Note: if meshes_ reallocates, vector<ClusterPage> elements move their heap words pointers safely
    // (ClusterPage::words.data() is heap-allocated and unchanged by std::vector move!).
    (void)streamer_.register_mesh_pages(handle, meshes_.back().cooked, pending_uploads_);
    geometry_dirty_ = true;
    return page_count;
}

void VisBufPipeline::add_instance(std::uint32_t mesh_idx, math::Vec3 pos, math::Vec3 euler_rad, math::Vec3 scale,
                                  std::array<float, 4> base_color_rough, float metallic, float disp_mult,
                                  float style, float seed) {
    if (mesh_idx >= meshes_.size()) return;
    const auto& m = meshes_[mesh_idx];
    const float cy = std::cos(euler_rad.y), sy = std::sin(euler_rad.y);
    const float cp = std::cos(euler_rad.x), sp = std::sin(euler_rad.x);

    // Rotation Y * X * Scale
    GpuVisInstance inst{};
    inst.model_r0[0] = cy * scale.x;  inst.model_r0[1] = sy * sp * scale.y; inst.model_r0[2] = sy * cp * scale.z; inst.model_r0[3] = pos.x;
    inst.model_r1[0] = 0.0f;          inst.model_r1[1] = cp * scale.y;      inst.model_r1[2] = -sp * scale.z;     inst.model_r1[3] = pos.y;
    inst.model_r2[0] = -sy * scale.x; inst.model_r2[1] = cy * sp * scale.y; inst.model_r2[2] = cy * cp * scale.z; inst.model_r2[3] = pos.z;

    for (int i = 0; i < 4; ++i) inst.base_color[i] = base_color_rough[i];
    inst.mat_extra[0] = metallic;
    inst.mat_extra[1] = disp_mult;
    inst.mat_extra[2] = style;
    inst.mat_extra[3] = seed;
    inst.cluster_first = m.global_cluster_first;
    inst.cluster_count = static_cast<std::uint32_t>(m.cooked.clusters.size());
    inst.lod0_tri_count = m.cooked.lod0_triangle_count;
    inst.max_scale = std::max({std::abs(scale.x), std::abs(scale.y), std::abs(scale.z), 1e-3f});

    instances_.push_back(inst);
    total_virtual_tris_ += m.cooked.lod0_triangle_count;
    total_virtual_clusters_ += m.cooked.lod0_cluster_count;
}

Sage2Camera VisBufPipeline::build_courtyard_showcase(std::uint32_t target_millions_tris) {
    meshes_.clear();
    global_clusters_.clear();
    instances_.clear();
    pending_uploads_.clear();
    streamer_.reset();
    svt_.reset();
    decals_.clear();
    total_virtual_tris_ = 0u;
    total_virtual_clusters_ = 0u;
    geometry_dirty_ = true;
#ifdef SAGE2_WITH_GRAPHICS
    has_prev_hiz_ = false;
#endif

    const std::uint64_t target_tris = static_cast<std::uint64_t>(std::clamp(target_millions_tris, 1u, 60u)) * 1000000ULL;

    // 1. Cook 6 distinct high-detail Asian architectural & natural Cluster-DAG meshes into 64 KiB pages.
    //    (Zero fixed-function tessellation; multi-LOD QEM DAG + Root HLODs + backface cones!)
    auto roof_tris    = make_pagoda_roof_tier(8.6f, 2.35f, 32, 18);     // ~11,000 tris
    auto pillar_tris  = make_ornate_pillar(0.36f, 4.2f, 28, 32);        // ~2,500 tris
    auto wall_tris    = make_layered_wall_section(7.5f, 3.6f, 0.9f, 32, 20); // ~5,200 tris
    auto bridge_tris  = make_arched_bridge_span(11.0f, 3.4f, 1.55f, 38, 16); // ~4,200 tris
    auto lantern_tris = make_stone_lantern(1.1f);                       // ~4,000 tris
    auto cliff_tris   = make_cliff_terrace_block(10.0f, 10.0f, 3.5f, 28, 28); // ~5,600 tris

    const std::uint32_t m_roof    = 0u; (void)register_mesh(101u, roof_tris,    {4u, true,  1u, 1e-4f});
    const std::uint32_t m_pillar  = 1u; (void)register_mesh(102u, pillar_tris,  {4u, false, 2u, 1e-4f});
    const std::uint32_t m_wall    = 2u; (void)register_mesh(103u, wall_tris,    {4u, true,  0u, 1e-4f});
    const std::uint32_t m_bridge  = 3u; (void)register_mesh(104u, bridge_tris,  {4u, true,  5u, 1e-4f});
    const std::uint32_t m_lantern = 4u; (void)register_mesh(105u, lantern_tris, {3u, false, 3u, 1e-4f});
    const std::uint32_t m_cliff   = 5u; (void)register_mesh(106u, cliff_tris,   {4u, true,  4u, 1e-4f});

    // Color palettes matching notes/thoughts.md §1–§2 (cohesive Asian stone, glazed dark teal-slate tile, lacquered vermilion cedar, aged bronze).
    constexpr std::array<float, 4> kRoofTile   = {0.11f, 0.16f, 0.21f, 0.34f};
    constexpr std::array<float, 4> kVermilion  = {0.48f, 0.11f, 0.08f, 0.48f};
    constexpr std::array<float, 4> kDarkCedar  = {0.18f, 0.11f, 0.07f, 0.56f};
    constexpr std::array<float, 4> kGranite    = {0.42f, 0.41f, 0.39f, 0.78f};
    constexpr std::array<float, 4> kFlagstone  = {0.34f, 0.35f, 0.33f, 0.72f};
    constexpr std::array<float, 4> kBasalt     = {0.22f, 0.23f, 0.25f, 0.86f};
    constexpr std::array<float, 4> kLanternSt  = {0.50f, 0.47f, 0.41f, 0.65f};

    float seed = 1.0f;
    auto build_pagoda = [&](math::Vec3 base, int tiers, float base_scale, float yaw) {
        // Granite plinth terrace
        add_instance(m_cliff, {base.x, base.y, base.z}, {0, yaw, 0}, {base_scale * 1.15f, 0.85f, base_scale * 1.15f},
                     kGranite, 0.0f, 1.0f, 0.0f, seed++);
        float y = base.y + 0.1f;
        for (int t = 0; t < tiers; ++t) {
            const float shrink = base_scale * std::pow(0.84f, static_cast<float>(t));
            const float tier_h = 3.55f * shrink;
            // 4 corner vermilion pillars per tier
            const float off = 2.45f * shrink;
            for (float sx : {-off, off}) {
                for (float sz : {-off, off}) {
                    add_instance(m_pillar, {base.x + sx, y, base.z + sz}, {0, yaw, 0},
                                 {shrink * 0.95f, shrink * 0.88f, shrink * 0.95f},
                                 kVermilion, 0.02f, 0.4f, 2.0f, seed++);
                }
            }
            // Curved tiled roof tier
            add_instance(m_roof, {base.x, y + tier_h * 0.86f, base.z}, {0, yaw, 0},
                         {shrink, shrink * 0.92f, shrink}, kRoofTile, 0.08f, 0.9f, 1.0f, seed++);
            y += tier_h;
        }
        // Bronze spire finial
        add_instance(m_pillar, {base.x, y + 0.4f, base.z}, {0, yaw, 0},
                     {base_scale * 0.22f, base_scale * 0.95f, base_scale * 0.22f},
                     {0.62f, 0.48f, 0.22f, 0.28f}, 0.88f, 0.0f, 3.0f, seed++);
    };

    // 2. Hero Central 7-Tier Landmark Pagoda Tower (vertical silhouette anchor!).
    build_pagoda({0.0f, 1.5f, -12.0f}, 7, 1.25f, 0.0f);

    // 3. Twin Flanking 5-Tier Watchtowers framing the courtyard.
    build_pagoda({-19.0f, 1.0f, -15.0f}, 5, 0.92f, 0.12f);
    build_pagoda({ 19.0f, 1.0f, -15.0f}, 5, 0.92f, -0.12f);

    // 4. Elevated Courtyard Terrace, Arched Stone Bridge & Reflective Causeway.
    for (int gx = -2; gx <= 2; ++gx) {
        for (int gz = -2; gz <= 2; ++gz) {
            add_instance(m_cliff, {static_cast<float>(gx) * 9.8f, 0.0f, static_cast<float>(gz) * 9.8f - 4.0f},
                         {0, 0, 0}, {1.02f, 0.55f, 1.02f}, kFlagstone, 0.0f, 1.0f, 5.0f, seed++);
        }
    }
    add_instance(m_bridge, {0.0f, 0.15f, 4.5f}, {0.0f, 1.5707963f, 0.0f}, {1.05f, 1.0f, 1.15f},
                 kGranite, 0.0f, 1.2f, 5.0f, seed++);

    // 5. Layered Courtyard Walls, Side Pavilions & Stone Lantern Avenue.
    for (int side : {-1, 1}) {
        const float wx = static_cast<float>(side) * 14.5f;
        for (int k = 0; k < 4; ++k) {
            add_instance(m_wall, {wx, 0.0f, -8.0f + static_cast<float>(k) * 7.4f},
                         {0.0f, 1.5707963f, 0.0f}, {1.0f, 1.05f, 1.0f}, kGranite, 0.0f, 1.1f, 0.0f, seed++);
            add_instance(m_roof, {wx, 3.5f, -8.0f + static_cast<float>(k) * 7.4f},
                         {0.0f, 0.0f, 0.0f}, {0.55f, 0.45f, 0.92f}, kRoofTile, 0.06f, 0.7f, 1.0f, seed++);
        }
        // Lanterns flanking the stone bridge and grand stairs
        for (int l = 0; l < 5; ++l) {
            add_instance(m_lantern, {static_cast<float>(side) * 3.2f, 0.0f, -4.0f + static_cast<float>(l) * 4.2f},
                         {0, 0, 0}, {1.0f, 1.0f, 1.0f}, kLanternSt, 0.08f, 0.3f, 3.0f, seed++);
        }
    }

    // 6. Sculpted Rocky Cliff Rim & Layered City Districts scaling up to > 20,000,000 virtual triangles!
    //    Populates concentric vertical rings of pavilions, terraced walls, pillars, cliffs & distant
    //    landmark towers (including elevated floating-island cliff spires!) until target_tris is exceeded.
    int ring = 0;
    while (total_virtual_tris_ < target_tris && instances_.size() < 4200u) {
        const float r_dist = 28.0f + static_cast<float>(ring) * 14.0f;
        const int slots = 16 + ring * 6;
        for (int s = 0; s < slots && total_virtual_tris_ < target_tris && instances_.size() < 4200u; ++s) {
            const float ang = (static_cast<float>(s) / static_cast<float>(slots)) * 6.2831853f + static_cast<float>(ring) * 0.19f;
            const float px = std::sin(ang) * r_dist;
            const float pz = -std::cos(ang) * r_dist - 8.0f;
            // Keep immediate camera corridor clear so the central bridge & 7-tier pagoda have a clean vista.
            if (pz > 8.0f && std::abs(px) < 10.0f) continue;

            const float elev = (ring >= 2 && (s % 5 == 0))
                ? (10.0f + static_cast<float>(ring) * 4.5f) // Aerial cliff / floating shrine spire!
                : (static_cast<float>((s + ring) % 3) * 1.4f);

            const int kind = (s + ring * 3) % 6;
            if (kind == 0) {
                // Multi-tier district pavilion (2 roofs + 2 pillars)
                add_instance(m_roof, {px, elev + 3.2f, pz}, {0, ang, 0}, {0.95f, 0.85f, 0.95f}, kRoofTile, 0.08f, 0.8f, 1.0f, seed++);
                add_instance(m_roof, {px, elev + 6.0f, pz}, {0, ang, 0}, {0.72f, 0.72f, 0.72f}, kRoofTile, 0.08f, 0.8f, 1.0f, seed++);
                add_instance(m_pillar, {px, elev, pz}, {0, ang, 0}, {0.85f, 0.85f, 0.85f}, kDarkCedar, 0.0f, 0.3f, 2.0f, seed++);
            } else if (kind == 1) {
                add_instance(m_wall, {px, elev, pz}, {0, ang + 1.57f, 0}, {1.1f, 1.15f, 1.0f}, kGranite, 0.0f, 1.0f, 0.0f, seed++);
                add_instance(m_roof, {px, elev + 3.9f, pz}, {0, ang + 1.57f, 0}, {0.85f, 0.65f, 0.65f}, kRoofTile, 0.06f, 0.7f, 1.0f, seed++);
            } else if (kind == 2) {
                add_instance(m_cliff, {px, elev + 1.5f, pz}, {0, ang, 0}, {1.35f, 1.25f, 1.35f}, kBasalt, 0.0f, 1.2f, 4.0f, seed++);
                add_instance(m_lantern, {px, elev + 1.6f, pz}, {0, ang, 0}, {1.2f, 1.2f, 1.2f}, kLanternSt, 0.1f, 0.2f, 3.0f, seed++);
            } else if (kind == 3) {
                add_instance(m_bridge, {px, elev + 0.5f, pz}, {0, ang, 0}, {0.95f, 0.9f, 0.95f}, kFlagstone, 0.0f, 1.0f, 5.0f, seed++);
            } else if (kind == 4) {
                add_instance(m_roof, {px, elev + 4.4f, pz}, {0, ang, 0}, {1.10f, 0.95f, 1.10f}, kRoofTile, 0.08f, 0.8f, 1.0f, seed++);
                add_instance(m_wall, {px, elev, pz}, {0, ang, 0}, {0.95f, 1.15f, 0.95f}, kGranite, 0.0f, 1.0f, 0.0f, seed++);
            } else {
                add_instance(m_cliff, {px, elev + 2.0f, pz}, {0, ang, 0}, {1.2f, 1.6f, 1.2f}, kBasalt, 0.0f, 1.2f, 4.0f, seed++);
                add_instance(m_roof, {px, elev + 4.5f, pz}, {0, ang, 0}, {0.9f, 0.8f, 0.9f}, kRoofTile, 0.08f, 0.8f, 1.0f, seed++);
            }
        }
        ++ring;
    }

    // 7. Populate 24 Clustered Projected PBR Decals (creeping moss, weathering cracks, rain dampness, lantern scorch).
    auto push_decal = [&](Sage2Vec3 pos, Sage2Vec3 he, std::array<float, 3> rgb, float opacity,
                          float rough, float yaw, std::uint32_t pattern, std::int32_t prio) {
        Sage2DecalDesc d{};
        d.position = pos;
        d.opacity = opacity;
        d.rotation = quat_from_euler_y(yaw);
        d.half_extents = he;
        d.roughness = rough;
        d.tint_rgb[0] = rgb[0]; d.tint_rgb[1] = rgb[1]; d.tint_rgb[2] = rgb[2];
        d.metallic = 0.0f;
        d.normal_strength = 0.85f;
        d.edge_fade = 0.28f;
        d.angle_fade_start_deg = 62.0f;
        d.angle_fade_end_deg = 82.0f;
        d.priority = prio;
        d.channel_mask = SAGE2_DECAL_CHANNEL_ALL;
        d.pattern_kind = pattern;
        d.layer_mask = 0xFFu;
        (void)decals_.add(d);
    };

    // Moss & damp weathering along courtyard bridge, stairs & pagoda terrace
    for (int i = 0; i < 8; ++i) {
        const float fx = -8.0f + static_cast<float>(i) * 2.3f;
        const float fz = -4.0f + static_cast<float>((i * 5) % 9) * 1.4f;
        push_decal({fx, 0.2f, fz}, {2.2f, 1.2f, 2.2f}, {0.09f, 0.24f, 0.07f}, 0.88f, 0.92f,
                   static_cast<float>(i) * 0.7f, SAGE2_DECAL_PATTERN_MOSS, 10 + i);
    }
    for (int i = 0; i < 8; ++i) {
        const float fx = -6.0f + static_cast<float>(i) * 1.8f;
        push_decal({fx, 1.1f, -6.0f + static_cast<float>(i % 4) * 3.8f}, {1.9f, 1.6f, 1.9f},
                   {0.16f, 0.15f, 0.14f}, 0.72f, 0.88f, static_cast<float>(i) * 0.4f,
                   SAGE2_DECAL_PATTERN_WEATHERING, 20 + i);
    }
    // Rain-damp low-roughness sheen along arched bridge deck & warm lantern brazier scorch marks
    push_decal({0.0f, 1.6f, 4.5f}, {2.4f, 1.4f, 5.5f}, {0.14f, 0.16f, 0.18f}, 0.65f, 0.16f, 0.0f,
               SAGE2_DECAL_PATTERN_RAIN_STAIN, 35);
    for (int s : {-1, 1}) {
        for (int k = 0; k < 3; ++k) {
            push_decal({static_cast<float>(s) * 3.2f, 0.15f, -2.0f + static_cast<float>(k) * 4.2f},
                       {1.1f, 0.8f, 1.1f}, {0.08f, 0.06f, 0.05f}, 0.60f, 0.90f, 0.0f,
                       SAGE2_DECAL_PATTERN_SCORCH, 40 + k);
        }
    }

    Sage2Camera cam{};
    cam.position = {0.0f, 5.2f, 18.5f};
    cam.fov_y_deg = 48.0f;
    cam.yaw_deg = 0.0f;
    cam.pitch_deg = 9.0f;
    cam.near_plane = 0.15f;
    cam.far_plane = 320.0f;
    cam.focus_distance_m = 24.0f;
    return cam;
}

void VisBufPipeline::build_proxy_bvh(SceneProxyBvh& out_bvh, bool add_fire_emitters) const {
    out_bvh.clear();
    // Transform every architectural instance's local mesh bounds into a tight world-space proxy AABB!
    for (const auto& inst : instances_) {
        // Locate source mesh by matching global_cluster_first
        const VisBufMeshRecord* mesh = nullptr;
        for (const auto& m : meshes_) {
            if (m.global_cluster_first == inst.cluster_first) { mesh = &m; break; }
        }
        if (!mesh) continue;
        const math::Vec3 lmn = mesh->cooked.bounds_min;
        const math::Vec3 lmx = mesh->cooked.bounds_max;
        math::Vec3 wmn{1e30f, 1e30f, 1e30f}, wmx{-1e30f, -1e30f, -1e30f};
        for (int ix = 0; ix < 2; ++ix) {
            for (int iy = 0; iy < 2; ++iy) {
                for (int iz = 0; iz < 2; ++iz) {
                    const float lx = ix ? lmx.x : lmn.x;
                    const float ly = iy ? lmx.y : lmn.y;
                    const float lz = iz ? lmx.z : lmn.z;
                    const float wx = inst.model_r0[0]*lx + inst.model_r0[1]*ly + inst.model_r0[2]*lz + inst.model_r0[3];
                    const float wy = inst.model_r1[0]*lx + inst.model_r1[1]*ly + inst.model_r1[2]*lz + inst.model_r1[3];
                    const float wz = inst.model_r2[0]*lx + inst.model_r2[1]*ly + inst.model_r2[2]*lz + inst.model_r2[3];
                    wmn.x = std::min(wmn.x, wx); wmn.y = std::min(wmn.y, wy); wmn.z = std::min(wmn.z, wz);
                    wmx.x = std::max(wmx.x, wx); wmx.y = std::max(wmx.y, wy); wmx.z = std::max(wmx.z, wz);
                }
            }
        }
        // Keep BVH focused on courtyard & skyline within 95 m for crisp sub-millisecond RT!
        const math::Vec3 wc = (wmn + wmx) * 0.5f;
        if (wc.x * wc.x + wc.z * wc.z > 95.0f * 95.0f) continue;
        out_bvh.add_box(wmn, wmx,
                        {inst.base_color[0], inst.base_color[1], inst.base_color[2]},
                        inst.base_color[3], inst.mat_extra[0], inst.mat_extra[2]);
    }

    if (add_fire_emitters) {
        // Add glowing ceremonial fire braziers & pagoda lantern flame emitters so RT reflections see bright fire!
        auto add_flame = [&](float x, float y, float z, float r, float h, math::Vec3 em) {
            out_bvh.add_box({x - r, y - r * 0.5f, z - r}, {x + r, y + h, z + r},
                            {1.0f, 0.55f, 0.15f}, 0.2f, 0.0f, 3.0f, em, true);
        };
        add_flame(-3.6f, 2.15f, -5.8f, 0.55f, 0.95f, {22.0f, 8.8f, 1.8f});
        add_flame( 3.6f, 2.15f, -5.8f, 0.55f, 0.95f, {22.0f, 9.2f, 1.9f});
        add_flame( 0.0f, 2.25f, -12.0f, 0.75f, 1.25f, {26.0f, 9.0f, 1.6f});
        for (int i = 0; i < 4; ++i) {
            const float z = 1.0f + static_cast<float>(i) * 3.1f;
            const float y = 1.90f + ((i == 1 || i == 2) ? 0.85f : 0.15f);
            add_flame(-2.55f, y, z, 0.28f, 0.45f, {16.0f, 8.2f, 2.4f});
            add_flame( 2.55f, y, z, 0.28f, 0.45f, {16.0f, 8.2f, 2.4f});
        }
        for (int t = 1; t <= 6; ++t) {
            const float y = 2.0f + static_cast<float>(t) * 3.35f;
            add_flame(0.0f, y, -12.0f, 0.65f, 0.85f, {18.0f, 7.8f, 1.8f});
        }
        for (float sx : {-19.0f, 19.0f}) {
            add_flame(sx, 2.6f, -10.5f, 0.55f, 0.90f, {19.0f, 7.4f, 1.6f});
            add_flame(sx, 8.6f, -15.0f, 0.50f, 0.80f, {15.0f, 6.8f, 1.6f});
        }
    }
    out_bvh.build();
}

#ifdef SAGE2_WITH_GRAPHICS

bool VisBufPipeline::create_buf(GpuBuf& b, VkDeviceSize bytes, VkBufferUsageFlags usage,
                                bool host_visible, bool host_read) {
    const VkDeviceSize sz = std::max<VkDeviceSize>(bytes, 256u);
    if (b.buffer && b.size >= sz) return true;
    destroy_buf(b);

    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = sz;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    if (host_visible) {
        aci.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
                    (host_read ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                               : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    }
    VmaAllocationInfo out{};
    if (vmaCreateBuffer(allocator_, &bci, &aci, &b.buffer, &b.alloc, &out) != VK_SUCCESS) {
        b = {};
        return false;
    }
    b.mapped = host_visible ? out.pMappedData : nullptr;
    b.size = sz;
    return true;
}

void VisBufPipeline::destroy_buf(GpuBuf& b) noexcept {
    if (b.buffer && allocator_) {
        vmaDestroyBuffer(allocator_, b.buffer, b.alloc);
    }
    b = {};
}

void VisBufPipeline::destroy_screen_targets() noexcept {
    if (!device_ || !d_) return;
    if (hw_vis_view_) d_->vkDestroyImageView(device_, hw_vis_view_, nullptr);
    if (hw_vis_img_) vmaDestroyImage(allocator_, hw_vis_img_, hw_vis_alloc_);
    hw_vis_view_ = VK_NULL_HANDLE; hw_vis_img_ = VK_NULL_HANDLE; hw_vis_alloc_ = nullptr; hw_vis_init_ = false;

    if (hw_depth_view_) d_->vkDestroyImageView(device_, hw_depth_view_, nullptr);
    if (hw_depth_img_) vmaDestroyImage(allocator_, hw_depth_img_, hw_depth_alloc_);
    hw_depth_view_ = VK_NULL_HANDLE; hw_depth_img_ = VK_NULL_HANDLE; hw_depth_alloc_ = nullptr; hw_depth_init_ = false;

    for (int p = 0; p < 2; ++p) {
        for (std::uint32_t m = 0; m < kMaxHizMips; ++m) {
            if (hiz_mip_view_[p][m]) d_->vkDestroyImageView(device_, hiz_mip_view_[p][m], nullptr);
            hiz_mip_view_[p][m] = VK_NULL_HANDLE;
        }
        if (hiz_full_view_[p]) d_->vkDestroyImageView(device_, hiz_full_view_[p], nullptr);
        if (hiz_img_[p]) vmaDestroyImage(allocator_, hiz_img_[p], hiz_alloc_[p]);
        hiz_full_view_[p] = VK_NULL_HANDLE; hiz_img_[p] = VK_NULL_HANDLE; hiz_alloc_[p] = nullptr;
        hiz_init_[p] = false;
    }
    destroy_buf(sw_depth_buf_);
    destroy_buf(sw_vis_buf_);
    target_w_ = target_h_ = hiz_mip_count_ = 0u;
    has_prev_hiz_ = false;
}

bool VisBufPipeline::ensure_screen_targets(std::uint32_t width, std::uint32_t height) {
    if (target_w_ == width && target_h_ == height && hw_vis_img_ && hiz_img_[0]) return true;
    destroy_screen_targets();

    const std::uint32_t max_dim = std::max(width, height);
    std::uint32_t mips = 1u;
    for (std::uint32_t d = max_dim; d > 1u && mips < kMaxHizMips; d >>= 1u) ++mips;
    hiz_mip_count_ = mips;

    VmaAllocationCreateInfo gpu_alloc{};
    gpu_alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    // HW Visibility ID target (bit-exact 32-bit packed into R8G8B8A8_UNORM for universal Vulkan/MoltenVK compatibility)
    {
        VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = VK_FORMAT_R8G8B8A8_UNORM;
        ici.extent = {width, height, 1u};
        ici.mipLevels = 1u;
        ici.arrayLayers = 1u;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (vmaCreateImage(allocator_, &ici, &gpu_alloc, &hw_vis_img_, &hw_vis_alloc_, nullptr) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vci.image = hw_vis_img_; vci.viewType = VK_IMAGE_VIEW_TYPE_2D; vci.format = VK_FORMAT_R8G8B8A8_UNORM;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
        if (d_->vkCreateImageView(device_, &vci, nullptr, &hw_vis_view_) != VK_SUCCESS) return false;
    }

    // HW Reverse-Z Depth target (D32_SFLOAT)
    {
        VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = VK_FORMAT_D32_SFLOAT;
        ici.extent = {width, height, 1u};
        ici.mipLevels = 1u;
        ici.arrayLayers = 1u;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (vmaCreateImage(allocator_, &ici, &gpu_alloc, &hw_depth_img_, &hw_depth_alloc_, nullptr) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vci.image = hw_depth_img_; vci.viewType = VK_IMAGE_VIEW_TYPE_2D; vci.format = VK_FORMAT_D32_SFLOAT;
        vci.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0u, 1u, 0u, 1u};
        if (d_->vkCreateImageView(device_, &vci, nullptr, &hw_depth_view_) != VK_SUCCESS) return false;
    }

    // Ping-pong Hi-Z pyramids (R32_SFLOAT, mips levels)
    for (int p = 0; p < 2; ++p) {
        VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = VK_FORMAT_R32_SFLOAT;
        ici.extent = {width, height, 1u};
        ici.mipLevels = mips;
        ici.arrayLayers = 1u;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (vmaCreateImage(allocator_, &ici, &gpu_alloc, &hiz_img_[p], &hiz_alloc_[p], nullptr) != VK_SUCCESS) return false;

        VkImageViewCreateInfo fci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        fci.image = hiz_img_[p]; fci.viewType = VK_IMAGE_VIEW_TYPE_2D; fci.format = VK_FORMAT_R32_SFLOAT;
        fci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, mips, 0u, 1u};
        if (d_->vkCreateImageView(device_, &fci, nullptr, &hiz_full_view_[p]) != VK_SUCCESS) return false;

        for (std::uint32_t m = 0; m < mips; ++m) {
            VkImageViewCreateInfo mci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            mci.image = hiz_img_[p]; mci.viewType = VK_IMAGE_VIEW_TYPE_2D; mci.format = VK_FORMAT_R32_SFLOAT;
            mci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, m, 1u, 0u, 1u};
            if (d_->vkCreateImageView(device_, &mci, nullptr, &hiz_mip_view_[p][m]) != VK_SUCCESS) return false;
        }
    }

    const VkDeviceSize sw_bytes = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * 4u;
    if (!create_buf(sw_depth_buf_, sw_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false)) return false;
    if (!create_buf(sw_vis_buf_, sw_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false)) return false;

    target_w_ = width;
    target_h_ = height;
    update_static_descriptors();
    return true;
}

bool VisBufPipeline::initialize_gpu(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator,
                                    VkPipelineCache pipeline_cache, const VisBufShadersSpv& spv) {
    destroy_gpu();
    device_ = device;
    d_ = d;
    allocator_ = allocator;
    pipeline_cache_ = pipeline_cache;
    if (!device_ || !d_ || !allocator_) return false;

    auto make_shader = [&](std::span<const std::uint32_t> code) -> VkShaderModule {
        if (code.empty()) return VK_NULL_HANDLE;
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = code.size() * 4u;
        ci.pCode = code.data();
        VkShaderModule mod{};
        if (d_->vkCreateShaderModule(device_, &ci, nullptr, &mod) != VK_SUCCESS) return VK_NULL_HANDLE;
        return mod;
    };

    auto make_dsl = [&](std::span<const VkDescriptorSetLayoutBinding> bindings, VkDescriptorSetLayout& out) -> bool {
        VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        ci.bindingCount = static_cast<std::uint32_t>(bindings.size());
        ci.pBindings = bindings.data();
        return d_->vkCreateDescriptorSetLayout(device_, &ci, nullptr, &out) == VK_SUCCESS;
    };

    // 1. Descriptor Set Layouts
    {
        std::array<VkDescriptorSetLayoutBinding, 14> b{};
        b[0]  = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        for (std::uint32_t i = 1; i <= 8; ++i)
            b[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[9]  = {9,  VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[10] = {10, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[11] = {11, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[12] = {12, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[13] = {13, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        if (!make_dsl(b, cull_dsl_)) return false;
    }
    {
        const VkShaderStageFlags st = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
        std::array<VkDescriptorSetLayoutBinding, 10> b{};
        b[0] = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, st, nullptr};
        for (std::uint32_t i = 1; i <= 6; ++i) b[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, st, nullptr};
        b[7] = {7, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[8] = {8, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[9] = {9, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        if (!make_dsl(b, raster_dsl_)) return false;
    }
    {
        std::array<VkDescriptorSetLayoutBinding, 3> b{};
        b[0] = {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[2] = {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        if (!make_dsl(b, hiz_dsl_)) return false;
    }
    {
        std::array<VkDescriptorSetLayoutBinding, 18> b{};
        b[0]  = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        for (std::uint32_t i = 1; i <= 5; ++i) b[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[6]  = {6, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[7]  = {7, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        for (std::uint32_t i = 8; i <= 13; ++i) b[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[14] = {14, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[15] = {15, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[16] = {16, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        b[17] = {17, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        if (!make_dsl(b, shade_dsl_)) return false;
    }

    // 2. Pipeline Layouts
    auto make_pl = [&](VkDescriptorSetLayout dsl, std::uint32_t push_bytes, VkShaderStageFlags push_stage,
                       VkPipelineLayout& out) -> bool {
        VkPipelineLayoutCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        ci.setLayoutCount = 1u; ci.pSetLayouts = &dsl;
        VkPushConstantRange pcr{push_stage, 0u, push_bytes};
        if (push_bytes > 0u) { ci.pushConstantRangeCount = 1u; ci.pPushConstantRanges = &pcr; }
        return d_->vkCreatePipelineLayout(device_, &ci, nullptr, &out) == VK_SUCCESS;
    };
    if (!make_pl(cull_dsl_, 0u, 0u, cull_pl_)) return false;
    if (!make_pl(raster_dsl_, sizeof(SwPush), VK_SHADER_STAGE_COMPUTE_BIT, raster_pl_)) return false;
    if (!make_pl(hiz_dsl_, sizeof(HizPush), VK_SHADER_STAGE_COMPUTE_BIT, hiz_pl_)) return false;
    if (!make_pl(shade_dsl_, 0u, 0u, shade_pl_)) return false;

    // 3. Pipelines (Compute + Dynamic Rendering Hardware Visibility Buffer — ZERO TCS/TES!)
    auto make_cs = [&](std::span<const std::uint32_t> code, const char* entry, VkPipelineLayout pl, VkPipeline& out) -> bool {
        VkShaderModule mod = make_shader(code);
        if (!mod) return false;
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                    VK_SHADER_STAGE_COMPUTE_BIT, mod, entry, nullptr};
        ci.layout = pl;
        const VkResult r = d_->vkCreateComputePipelines(device_, pipeline_cache_, 1u, &ci, nullptr, &out);
        d_->vkDestroyShaderModule(device_, mod, nullptr);
        return r == VK_SUCCESS;
    };

    if (!make_cs(spv.clear_cs,      "clear_main",      cull_pl_,   clear_pipe_)) return false;
    if (!make_cs(spv.cull_pass1_cs, "cull_pass1_main", cull_pl_,   cull_p1_pipe_)) return false;
    if (!make_cs(spv.prep_pass2_cs, "prep_pass2_main", cull_pl_,   prep_p2_pipe_)) return false;
    if (!make_cs(spv.cull_pass2_cs, "cull_pass2_main", cull_pl_,   cull_p2_pipe_)) return false;
    if (!make_cs(spv.sw_raster_cs,  "sw_raster_main",  raster_pl_, sw_raster_pipe_)) return false;
    if (!make_cs(spv.hiz_cs,        "hiz_build_main",  hiz_pl_,    hiz_pipe_)) return false;
    if (!make_cs(spv.shade_cs,      "shade_main",      shade_pl_,  shade_pipe_)) return false;

    // Hardware Visibility Buffer Graphics Pipeline (R32_UINT color + Reverse-Z D32_SFLOAT depth)
    {
        VkShaderModule vmod = make_shader(spv.hw_vs);
        VkShaderModule fmod = make_shader(spv.hw_fs);
        if (!vmod || !fmod) {
            if (vmod) d_->vkDestroyShaderModule(device_, vmod, nullptr);
            if (fmod) d_->vkDestroyShaderModule(device_, fmod, nullptr);
            return false;
        }
        VkPipelineShaderStageCreateInfo stages[2]{
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vmod, "hw_vertex_main", nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fmod, "hw_fragment_main", nullptr},
        };
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = 1u; vp.scissorCount = 1u;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE; // Double-sided safe for architectural soffits + backfacing handled by cone cull
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL; // Reverse-Z!
        VkPipelineColorBlendAttachmentState cba{};
        cba.blendEnable = VK_FALSE;
        cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1u; cb.pAttachments = &cba;
        const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dy.dynamicStateCount = 2u; dy.pDynamicStates = dyn;

        const VkFormat color_fmt = VK_FORMAT_R8G8B8A8_UNORM;
        VkPipelineRenderingCreateInfo rci{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rci.colorAttachmentCount = 1u; rci.pColorAttachmentFormats = &color_fmt;
        rci.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;

        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.pNext = &rci;
        gp.stageCount = 2u; gp.pStages = stages;
        gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia;
        gp.pViewportState = &vp; gp.pRasterizationState = &rs;
        gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cb; gp.pDynamicState = &dy;
        gp.layout = raster_pl_;
        const VkResult r = d_->vkCreateGraphicsPipelines(device_, pipeline_cache_, 1u, &gp, nullptr, &hw_raster_pipe_);
        d_->vkDestroyShaderModule(device_, vmod, nullptr);
        d_->vkDestroyShaderModule(device_, fmod, nullptr);
        if (r != VK_SUCCESS) return false;
    }

    // 4. Descriptor Pool & Sets
    {
        const VkDescriptorPoolSize sizes[5] = {
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 8u},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 96u},
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,  48u},
            {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  32u},
            {VK_DESCRIPTOR_TYPE_SAMPLER,        8u},
        };
        VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pci.maxSets = 32u;
        pci.poolSizeCount = 5u; pci.pPoolSizes = sizes;
        if (d_->vkCreateDescriptorPool(device_, &pci, nullptr, &desc_pool_) != VK_SUCCESS) return false;

        auto alloc_set = [&](VkDescriptorSetLayout dsl, VkDescriptorSet& out) -> bool {
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool = desc_pool_; ai.descriptorSetCount = 1u; ai.pSetLayouts = &dsl;
            return d_->vkAllocateDescriptorSets(device_, &ai, &out) == VK_SUCCESS;
        };
        if (!alloc_set(cull_dsl_, cull_sets_[0]) || !alloc_set(cull_dsl_, cull_sets_[1])) return false;
        if (!alloc_set(raster_dsl_, raster_set_)) return false;
        if (!alloc_set(shade_dsl_, shade_set_)) return false;
        for (int p = 0; p < 2; ++p) {
            for (std::uint32_t m = 0; m < kMaxHizMips; ++m) {
                if (!alloc_set(hiz_dsl_, hiz_sets_[p][m])) return false;
            }
        }
    }

    // 5. Persistent GPU Buffers
    gpu_pool_slots_ = std::max(streamer_.slot_capacity(), 32u);
    if (!create_buf(ubo_buf_, sizeof(VisBufUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true)) return false;
    const std::uint32_t feedback_pages = std::max(4096u, ext_ ? ext_->page_count : 0u);
    if (!ext_ && !create_buf(instances_buf_, 4096u * sizeof(GpuVisInstance), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    if (!ext_ && !create_buf(clusters_buf_, 8192u * sizeof(GpuClusterDesc), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    if (!ext_ && !create_buf(page_table_buf_, 4096u * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    if (!ext_ && !create_buf(vram_page_pool_buf_, static_cast<VkDeviceSize>(gpu_pool_slots_) * kClusterPageBytes,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false)) return false;
    if (!create_buf(residency_feedback_buf_, feedback_pages * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, true)) return false;
    if (!create_buf(svt_feedback_buf_, 1024u * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, true)) return false;
    if (!create_buf(indirect_stats_buf_, 128u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, true, true)) return false;
    if (!create_buf(hw_visible_buf_, kMaxVisibleClusters * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false)) return false;
    if (!create_buf(sw_visible_buf_, kMaxVisibleClusters * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false)) return false;
    if (!create_buf(disocc_queue_buf_, kMaxDisoccTasks * 8u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false)) return false;
    if (!create_buf(decal_records_buf_, kMaxActiveDecals * sizeof(GpuDecalRecord), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    if (!create_buf(decal_headers_buf_, kDecalClusterTotal * sizeof(GpuDecalClusterHeader), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    if (!create_buf(decal_indices_buf_, 65536u * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;

    std::memset(residency_feedback_buf_.mapped, 0, residency_feedback_buf_.size);
    std::memset(svt_feedback_buf_.mapped, 0, svt_feedback_buf_.size);
    std::memset(indirect_stats_buf_.mapped, 0, indirect_stats_buf_.size);

    gpu_ready_ = true;
    return true;
}

void VisBufPipeline::destroy_gpu() noexcept {
    if (!device_ || !d_) return;
    destroy_screen_targets();
    destroy_buf(ubo_buf_);
    destroy_buf(instances_buf_);
    destroy_buf(clusters_buf_);
    destroy_buf(page_table_buf_);
    destroy_buf(vram_page_pool_buf_);
    destroy_buf(residency_feedback_buf_);
    destroy_buf(svt_feedback_buf_);
    destroy_buf(indirect_stats_buf_);
    destroy_buf(hw_visible_buf_);
    destroy_buf(sw_visible_buf_);
    destroy_buf(disocc_queue_buf_);
    destroy_buf(decal_records_buf_);
    destroy_buf(decal_headers_buf_);
    destroy_buf(decal_indices_buf_);

    auto dp = [&](VkPipeline& p) { if (p) { d_->vkDestroyPipeline(device_, p, nullptr); p = VK_NULL_HANDLE; } };
    dp(clear_pipe_); dp(cull_p1_pipe_); dp(prep_p2_pipe_); dp(cull_p2_pipe_);
    dp(hw_raster_pipe_); dp(sw_raster_pipe_); dp(hiz_pipe_); dp(shade_pipe_);

    auto dpl = [&](VkPipelineLayout& pl) { if (pl) { d_->vkDestroyPipelineLayout(device_, pl, nullptr); pl = VK_NULL_HANDLE; } };
    dpl(cull_pl_); dpl(raster_pl_); dpl(hiz_pl_); dpl(shade_pl_);

    auto ddsl = [&](VkDescriptorSetLayout& l) { if (l) { d_->vkDestroyDescriptorSetLayout(device_, l, nullptr); l = VK_NULL_HANDLE; } };
    ddsl(cull_dsl_); ddsl(raster_dsl_); ddsl(hiz_dsl_); ddsl(shade_dsl_);

    if (desc_pool_) { d_->vkDestroyDescriptorPool(device_, desc_pool_, nullptr); desc_pool_ = VK_NULL_HANDLE; }
    gpu_ready_ = false;
    has_pending_readback_ = false;
    device_ = VK_NULL_HANDLE;
    d_ = nullptr;
    allocator_ = VK_NULL_HANDLE;
}

void VisBufPipeline::update_static_descriptors() {
    if (!gpu_ready_ || !hw_vis_view_ || !hiz_full_view_[0]) return;

    auto buf_info = [](const GpuBuf& b) -> VkDescriptorBufferInfo {
        return {b.buffer, 0u, VK_WHOLE_SIZE};
    };

    // Cull descriptor sets (ping-pong 0 and 1)
    for (int p = 0; p < 2; ++p) {
        const int prev = 1 - p;
        const VkDescriptorBufferInfo bi[12] = {
            buf_info(ubo_buf_), buf_info(ext_ ? GpuBuf{ext_->instances} : instances_buf_), buf_info(ext_ ? GpuBuf{ext_->clusters} : clusters_buf_),
            buf_info(ext_ ? GpuBuf{ext_->page_table} : page_table_buf_), buf_info(residency_feedback_buf_), buf_info(indirect_stats_buf_),
            buf_info(hw_visible_buf_), buf_info(sw_visible_buf_), buf_info(disocc_queue_buf_),
            buf_info(sw_depth_buf_), buf_info(sw_vis_buf_), buf_info(svt_feedback_buf_),
        };
        const VkDescriptorImageInfo hiz_prev_ii{VK_NULL_HANDLE, hiz_full_view_[prev], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo hiz_cur_ii{VK_NULL_HANDLE, hiz_full_view_[p], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        std::array<VkWriteDescriptorSet, 14> w{};
        auto set_buf = [&](std::uint32_t binding, VkDescriptorType type, const VkDescriptorBufferInfo* info) {
            w[binding] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, cull_sets_[p], binding, 0, 1, type, nullptr, info, nullptr};
        };
        set_buf(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &bi[0]);
        for (std::uint32_t i = 1; i <= 8; ++i) set_buf(i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &bi[i]);
        w[9]  = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, cull_sets_[p], 9,  0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &hiz_prev_ii, nullptr, nullptr};
        w[10] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, cull_sets_[p], 10, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &hiz_cur_ii,  nullptr, nullptr};
        set_buf(11, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &bi[9]);
        set_buf(12, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &bi[10]);
        set_buf(13, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &bi[11]);
        d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(w.size()), w.data(), 0, nullptr);
    }

    // Raster descriptor set (HW vertex + SW compute raster)
    {
        const VkDescriptorBufferInfo bi[9] = {
            buf_info(ubo_buf_), buf_info(ext_ ? GpuBuf{ext_->instances} : instances_buf_), buf_info(ext_ ? GpuBuf{ext_->clusters} : clusters_buf_),
            buf_info(ext_ ? GpuBuf{ext_->page_pool} : vram_page_pool_buf_), buf_info(hw_visible_buf_), buf_info(sw_visible_buf_),
            buf_info(indirect_stats_buf_), buf_info(sw_depth_buf_), buf_info(sw_vis_buf_),
        };
        const VkDescriptorImageInfo depth_ii{VK_NULL_HANDLE, hw_depth_view_, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL};
        std::array<VkWriteDescriptorSet, 10> w{};
        w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, raster_set_, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bi[0], nullptr};
        for (std::uint32_t i = 1; i <= 6; ++i)
            w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, raster_set_, i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bi[i], nullptr};
        w[7] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, raster_set_, 7, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &depth_ii, nullptr, nullptr};
        w[8] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, raster_set_, 8, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bi[7], nullptr};
        w[9] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, raster_set_, 9, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bi[8], nullptr};
        d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(w.size()), w.data(), 0, nullptr);
    }

    // Hi-Z per-mip descriptor sets
    const VkDescriptorBufferInfo sw_d_bi = buf_info(sw_depth_buf_);
    for (int p = 0; p < 2; ++p) {
        for (std::uint32_t m = 0; m < hiz_mip_count_; ++m) {
            const VkDescriptorImageInfo src_ii{
                VK_NULL_HANDLE,
                (m == 0u) ? hw_depth_view_ : hiz_mip_view_[p][m - 1u],
                (m == 0u) ? VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const VkDescriptorImageInfo dst_ii{VK_NULL_HANDLE, hiz_mip_view_[p][m], VK_IMAGE_LAYOUT_GENERAL};
            std::array<VkWriteDescriptorSet, 3> w{};
            w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, hiz_sets_[p][m], 0, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &src_ii, nullptr, nullptr};
            w[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, hiz_sets_[p][m], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &dst_ii, nullptr, nullptr};
            w[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, hiz_sets_[p][m], 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &sw_d_bi, nullptr};
            d_->vkUpdateDescriptorSets(device_, 3u, w.data(), 0, nullptr);
        }
    }
}

void VisBufPipeline::process_gpu_readback(std::uint64_t completed_frame) {
    if (!gpu_ready_ || !has_pending_readback_) return;
    has_pending_readback_ = false;

    (void)vmaInvalidateAllocation(allocator_, indirect_stats_buf_.alloc, 0, VK_WHOLE_SIZE);
    const auto* st = static_cast<const std::uint32_t*>(indirect_stats_buf_.mapped);
    stat_pass1_vis_         = st[20];
    stat_pass2_disocc_      = st[21];
    stat_frustum_culled_    = st[22];
    stat_cone_culled_       = st[23];
    stat_hiz_culled_        = st[24];
    stat_hw_clusters_       = st[25];
    stat_sw_clusters_       = st[26];
    stat_displaced_clusters_ = st[27];

    // Process GPU VRAM Page Residency Feedback -> active eviction ("deleting vertices") + demanded uploads!
    const std::uint32_t pc = ext_ ? 0u : streamer_.total_pages(); // the world manages its own residency
    if (pc > 0u && residency_feedback_buf_.mapped) {
        (void)vmaInvalidateAllocation(allocator_, residency_feedback_buf_.alloc, 0, pc * 4u);
        const auto* fb = static_cast<const std::uint32_t*>(residency_feedback_buf_.mapped);
        std::vector<PageUploadOp> new_uploads;
        streamer_.process_feedback({fb, pc}, completed_frame,
                                   settings_.max_uploads_per_frame,
                                   settings_.eviction_grace_frames,
                                   new_uploads);
        pending_uploads_.insert(pending_uploads_.end(), new_uploads.begin(), new_uploads.end());
    }

    // Process companion SVT tile feedback -> LRU tile cache!
    if (settings_.enable_svt_feedback && svt_feedback_buf_.mapped) {
        (void)vmaInvalidateAllocation(allocator_, svt_feedback_buf_.alloc, 0, 1024u * 4u);
        const auto* svt_fb = static_cast<const std::uint32_t*>(svt_feedback_buf_.mapped);
        svt_.process_feedback({svt_fb, 1024u}, completed_frame, std::max(4u, settings_.eviction_grace_frames));
    }
}

Sage2Result VisBufPipeline::record_frame(RenderGraph& rg,
                                         StagingRingBuffer& staging,
                                         std::uint64_t submit_serial,
                                         std::uint32_t width,
                                         std::uint32_t height,
                                         const Sage2Camera& cam,
                                         const Sage2AtmosphereSettings& atmo,
                                         GraphResourceId rg_post,
                                         GraphResourceId rg_atmo_sky,
                                         GraphResourceId rg_atmo_aerial,
                                         VkImageView post_hdr_view,
                                         VkImageView atmo_sky_view,
                                         VkImageView atmo_aerial_view,
                                         VkSampler linear_sampler,
                                         std::uint32_t& out_draw_count,
                                         HybridLightingPipeline* hybrid_lighting,
                                         float exposure_ev) {
    if (!gpu_ready_) return SAGE2_ERROR_ARGUMENT;
    if (!ensure_screen_targets(width, height)) return SAGE2_ERROR_CAPACITY;

    // Ensure GPU VRAM Page Pool matches current budget capacity.
    if (!ext_ && streamer_.slot_capacity() > gpu_pool_slots_) {
        gpu_pool_slots_ = streamer_.slot_capacity();
        if (!create_buf(vram_page_pool_buf_, static_cast<VkDeviceSize>(gpu_pool_slots_) * kClusterPageBytes,
                        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false)) {
            return SAGE2_ERROR_CAPACITY;
        }
        // Re-upload all currently resident pages into resized pool.
        pending_uploads_.clear();
        const auto pt = streamer_.page_table();
        for (const auto& m : meshes_) {
            for (const auto& p : m.cooked.pages) {
                const std::uint32_t gpid = m.global_page_first + p.local_page_id;
                if (gpid < pt.size() && pt[gpid] != kInvalidPhysicalSlot) {
                    pending_uploads_.push_back({gpid, pt[gpid], p.words.data()});
                }
            }
        }
        update_static_descriptors();
    }

    // Upload static instance & cluster descriptor arrays when scene changes.
    if (geometry_dirty_ && !ext_) {
        const VkDeviceSize inst_bytes = std::max<std::size_t>(1u, instances_.size()) * sizeof(GpuVisInstance);
        const VkDeviceSize clus_bytes = std::max<std::size_t>(1u, global_clusters_.size()) * sizeof(GpuClusterDesc);
        const VkDeviceSize pt_bytes   = std::max<std::size_t>(1u, streamer_.total_pages()) * 4u;
        const bool realloc = (inst_bytes > instances_buf_.size) || (clus_bytes > clusters_buf_.size) ||
                             (pt_bytes > page_table_buf_.size);
        if (!create_buf(instances_buf_, inst_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true) ||
            !create_buf(clusters_buf_, clus_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true) ||
            !create_buf(page_table_buf_, pt_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true) ||
            !create_buf(residency_feedback_buf_, pt_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, true)) {
            return SAGE2_ERROR_CAPACITY;
        }
        if (!instances_.empty()) {
            std::memcpy(instances_buf_.mapped, instances_.data(), instances_.size() * sizeof(GpuVisInstance));
            (void)vmaFlushAllocation(allocator_, instances_buf_.alloc, 0, VK_WHOLE_SIZE);
        }
        if (!global_clusters_.empty()) {
            std::memcpy(clusters_buf_.mapped, global_clusters_.data(), global_clusters_.size() * sizeof(GpuClusterDesc));
            (void)vmaFlushAllocation(allocator_, clusters_buf_.alloc, 0, VK_WHOLE_SIZE);
        }
        if (realloc) update_static_descriptors();
        geometry_dirty_ = false;
    }

    // Upload live page_table (reflects active evictions + new physical slot assignments!).
    if (const auto pt = streamer_.page_table(); !ext_ && !pt.empty()) {
        std::memcpy(page_table_buf_.mapped, pt.data(), pt.size() * 4u);
        (void)vmaFlushAllocation(allocator_, page_table_buf_.alloc, 0, pt.size() * 4u);
    }

    // Build camera matrices (Reverse-Z Vulkan) & Clustered Decal Grid.
    const float aspect = static_cast<float>(width) / static_cast<float>(std::max(1u, height));
    const float fov_y_deg = math::resolve_fov_y_deg(cam.fov_y_deg, cam.focal_length_mm);
    const float fov_y_rad = fov_y_deg * math::kDegToRad;
    const float near_z = std::max(cam.near_plane, 0.1f);
    const float far_z = std::max(cam.far_plane, 160.0f);

    const math::Mat4 cam_world = math::camera_transform({cam.position.x, cam.position.y, cam.position.z}, cam.yaw_deg, cam.pitch_deg);
    const math::Mat4 view_cm = math::mat4_inverse(cam_world);
    math::Mat4 proj_cm = perspective_reverse_z_vk(fov_y_rad, aspect, near_z, far_z);
    if (ext_) { // sub-pixel jitter for the temporal resolve
        proj_cm.m[8] = ext_->jitter_px[0] * 2.0f / static_cast<float>(width);
        proj_cm.m[9] = ext_->jitter_px[1] * 2.0f / static_cast<float>(std::max(1u, height));
    }
    const math::Mat4 vp_cm = mat4_mul_cm(proj_cm, view_cm);
    const math::Mat4 inv_vp_cm = math::mat4_inverse(vp_cm);

    VisBufUniforms u{};
    store_rows_from_cm(view_cm, u.view_r);
    store_rows_from_cm(proj_cm, u.proj_r);
    store_rows_from_cm(vp_cm, u.vp_r);
    store_rows_from_cm(inv_vp_cm, u.inv_vp_r);
    extract_frustum_planes(u.vp_r, u.frustum_planes);

    u.cam_pos_fov[0] = cam.position.x; u.cam_pos_fov[1] = cam.position.y; u.cam_pos_fov[2] = cam.position.z;
    u.cam_pos_fov[3] = 1.0f / std::tan(fov_y_rad * 0.5f);
    u.screen_params[0] = static_cast<float>(width); u.screen_params[1] = static_cast<float>(height);
    u.screen_params[2] = 1.0f / static_cast<float>(width); u.screen_params[3] = 1.0f / static_cast<float>(height);
    u.lod_and_disp[0] = settings_.lod_error_threshold_px;
    u.lod_and_disp[1] = settings_.sw_raster_pixel_threshold;
    u.lod_and_disp[2] = settings_.displacement_scale;
    u.lod_and_disp[3] = settings_.displacement_error_px;
    u.decal_depth[0] = near_z;
    u.decal_depth[1] = far_z;
    u.decal_depth[2] = static_cast<float>(kDecalClustersZ) / std::log(far_z / near_z);
    u.decal_depth[3] = std::log(near_z);

    const float el = atmo.sun_elevation_deg * math::kDegToRad;
    const float az = atmo.sun_azimuth_deg * math::kDegToRad;
    u.sun_dir_intensity[0] = std::cos(el) * std::sin(az);
    u.sun_dir_intensity[1] = std::sin(el);
    u.sun_dir_intensity[2] = (ext_ ? 1.0f : -1.0f) * std::cos(el) * std::cos(az); // the sky LUT uses +z; the courtyard was lit with -z
    u.sun_dir_intensity[3] = std::max(atmo.sun_intensity, 14.0f);

    u.flags0[0] = settings_.enable_hiz_culling ? 1u : 0u;
    u.flags0[1] = settings_.enable_two_pass_hiz ? 1u : 0u;
    u.flags0[2] = settings_.enable_cone_culling ? 1u : 0u;
    u.flags0[3] = settings_.enable_sw_micro_raster ? 1u : 0u;
    u.flags1[0] = settings_.enable_micro_displacement ? 1u : 0u;
    u.flags1[1] = settings_.enable_decals ? 1u : 0u;
    u.flags1[2] = settings_.enable_svt_feedback ? 1u : 0u;
    u.flags1[3] = settings_.debug_mode;

    std::vector<GpuDecalRecord> d_recs;
    std::vector<GpuDecalClusterHeader> d_hdrs;
    std::vector<std::uint32_t> d_idxs;
    decals_.build(view_cm, proj_cm, near_z, far_z, d_recs, d_hdrs, d_idxs);
    if (!d_recs.empty()) {
        std::memcpy(decal_records_buf_.mapped, d_recs.data(), d_recs.size() * sizeof(GpuDecalRecord));
        (void)vmaFlushAllocation(allocator_, decal_records_buf_.alloc, 0, d_recs.size() * sizeof(GpuDecalRecord));
    }
    if (!d_hdrs.empty()) {
        std::memcpy(decal_headers_buf_.mapped, d_hdrs.data(), d_hdrs.size() * sizeof(GpuDecalClusterHeader));
        (void)vmaFlushAllocation(allocator_, decal_headers_buf_.alloc, 0, d_hdrs.size() * sizeof(GpuDecalClusterHeader));
    }
    if (!d_idxs.empty()) {
        const std::size_t copy_n = std::min<std::size_t>(d_idxs.size(), decal_indices_buf_.size / 4u);
        std::memcpy(decal_indices_buf_.mapped, d_idxs.data(), copy_n * 4u);
        (void)vmaFlushAllocation(allocator_, decal_indices_buf_.alloc, 0, copy_n * 4u);
    }

    u.counts[0] = ext_ ? ext_->max_instances : static_cast<std::uint32_t>(instances_.size());
    u.counts[1] = ext_ ? ext_->page_count : streamer_.total_pages();
    u.counts[2] = static_cast<std::uint32_t>(d_recs.size());
    u.counts[3] = hiz_mip_count_;

    const int cur_hiz = static_cast<int>(frame_counter_ & 1u);
    const int prev_hiz = 1 - cur_hiz;
    u.frame_info[0] = static_cast<std::uint32_t>(frame_counter_);
    u.frame_info[1] = (has_prev_hiz_ && settings_.enable_hiz_culling) ? 1u : 0u;
    u.frame_info[2] = kMaxVisibleClusters;
    u.frame_info[3] = kMaxDisoccTasks;

    std::memcpy(ubo_buf_.mapped, &u, sizeof(u));
    (void)vmaFlushAllocation(allocator_, ubo_buf_.alloc, 0, sizeof(u));

    // Update Shade descriptor set (binds current post_hdr, sky/aerial LUTs, and visibility targets).
    {
        auto bi = [](const GpuBuf& b) -> VkDescriptorBufferInfo { return {b.buffer, 0u, VK_WHOLE_SIZE}; };
        const VkDescriptorBufferInfo bufs[12] = {
            bi(ubo_buf_), bi(ext_ ? GpuBuf{ext_->instances} : instances_buf_), bi(ext_ ? GpuBuf{ext_->clusters} : clusters_buf_), bi(ext_ ? GpuBuf{ext_->page_pool} : vram_page_pool_buf_),
            bi(hw_visible_buf_), bi(sw_visible_buf_), bi(sw_depth_buf_), bi(sw_vis_buf_),
            bi(decal_records_buf_), bi(decal_headers_buf_), bi(decal_indices_buf_), bi(svt_feedback_buf_),
        };
        const VkDescriptorImageInfo hw_vis_ii{VK_NULL_HANDLE, hw_vis_view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo hw_dep_ii{VK_NULL_HANDLE, hw_depth_view_, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo sky_ii{VK_NULL_HANDLE, atmo_sky_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo aer_ii{VK_NULL_HANDLE, atmo_aerial_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo smp_ii{linear_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        const VkDescriptorImageInfo out_ii{VK_NULL_HANDLE, post_hdr_view, VK_IMAGE_LAYOUT_GENERAL};

        std::array<VkWriteDescriptorSet, 18> w{};
        w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, shade_set_, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bufs[0], nullptr};
        for (std::uint32_t i = 1; i <= 5; ++i)
            w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, shade_set_, i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bufs[i], nullptr};
        w[6] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, shade_set_, 6, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &hw_vis_ii, nullptr, nullptr};
        w[7] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, shade_set_, 7, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &hw_dep_ii, nullptr, nullptr};
        for (std::uint32_t i = 8; i <= 13; ++i)
            w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, shade_set_, i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bufs[i - 2u], nullptr};
        w[14] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, shade_set_, 14, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &sky_ii, nullptr, nullptr};
        w[15] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, shade_set_, 15, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &aer_ii, nullptr, nullptr};
        w[16] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, shade_set_, 16, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLER, &smp_ii, nullptr, nullptr};
        w[17] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, shade_set_, 17, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &out_ii, nullptr, nullptr};
        d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(w.size()), w.data(), 0, nullptr);
    }

    // Prepare 64 KiB page upload staging allocations via M5 StagingRingBuffer!
    frame_copies_.clear();
    if (!pending_uploads_.empty()) {
        std::vector<PageUploadOp> remaining;
        for (const auto& op : pending_uploads_) {
            if (!op.words || op.physical_slot >= gpu_pool_slots_) continue;
            auto slice_res = staging.allocate(kClusterPageBytes, 256u, submit_serial);
            if (slice_res && slice_res->mapped) {
                std::memcpy(slice_res->mapped, op.words, kClusterPageBytes);
                (void)staging.flush(*slice_res);
                frame_copies_.push_back({slice_res->buffer, slice_res->offset,
                                         static_cast<VkDeviceSize>(op.physical_slot) * kClusterPageBytes});
            } else {
                remaining.push_back(op);
            }
        }
        pending_uploads_ = std::move(remaining);
    }
    cur_hiz_idx_ = cur_hiz;

    auto img_desc = [](std::uint32_t w, std::uint32_t h, VkFormat fmt, VkImageAspectFlags asp, std::uint32_t mips, std::uint32_t bpp) {
        GraphImageDesc d{};
        d.width = w; d.height = h; d.depth = 1; d.layers = 1; d.mip_levels = mips;
        d.vk_format = static_cast<std::uint32_t>(fmt);
        d.vk_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        d.vk_aspect = static_cast<std::uint32_t>(asp);
        d.bytes_per_pixel = bpp;
        return d;
    };

    const auto rg_pool = ext_ ? ext_->rg_pool : rg.import_buffer("vram_page_pool", {static_cast<std::uint64_t>(vram_page_pool_buf_.size), 0},
                                          reinterpret_cast<std::uint64_t>(vram_page_pool_buf_.buffer), GraphAccess::BufferStorageRead, true);
    const auto rg_ind  = rg.import_buffer("indirect_stats", {128u, 0},
                                          reinterpret_cast<std::uint64_t>(indirect_stats_buf_.buffer), GraphAccess::Undefined, false);
    const auto rg_hwv  = rg.import_buffer("hw_visible", {static_cast<std::uint64_t>(hw_visible_buf_.size), 0},
                                          reinterpret_cast<std::uint64_t>(hw_visible_buf_.buffer), GraphAccess::Undefined, false);
    const auto rg_swv  = rg.import_buffer("sw_visible", {static_cast<std::uint64_t>(sw_visible_buf_.size), 0},
                                          reinterpret_cast<std::uint64_t>(sw_visible_buf_.buffer), GraphAccess::Undefined, false);
    const auto rg_dis  = rg.import_buffer("disocc_queue", {static_cast<std::uint64_t>(disocc_queue_buf_.size), 0},
                                          reinterpret_cast<std::uint64_t>(disocc_queue_buf_.buffer), GraphAccess::Undefined, false);
    const auto rg_swd  = rg.import_buffer("sw_depth", {static_cast<std::uint64_t>(sw_depth_buf_.size), 0},
                                          reinterpret_cast<std::uint64_t>(sw_depth_buf_.buffer), GraphAccess::Undefined, false);
    const auto rg_swid = rg.import_buffer("sw_vis", {static_cast<std::uint64_t>(sw_vis_buf_.size), 0},
                                          reinterpret_cast<std::uint64_t>(sw_vis_buf_.buffer), GraphAccess::Undefined, false);
    const auto rg_fb   = rg.import_buffer("residency_feedback", {static_cast<std::uint64_t>(residency_feedback_buf_.size), 0},
                                          reinterpret_cast<std::uint64_t>(residency_feedback_buf_.buffer), GraphAccess::Undefined, false);

    const auto rg_hw_vis = rg.import_image("hw_vis_id",
        img_desc(width, height, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 1u, 4u),
        reinterpret_cast<std::uint64_t>(hw_vis_img_), reinterpret_cast<std::uint64_t>(hw_vis_view_),
        hw_vis_init_ ? GraphAccess::ComputeSampledRead : GraphAccess::Undefined, false);
    const auto rg_hw_dep = rg.import_image("hw_depth",
        img_desc(width, height, VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT, 1u, 4u),
        reinterpret_cast<std::uint64_t>(hw_depth_img_), reinterpret_cast<std::uint64_t>(hw_depth_view_),
        hw_depth_init_ ? GraphAccess::DepthSampledComputeRead : GraphAccess::Undefined, false);
    rg_depth_ = rg_hw_dep; rg_software_depth_ = rg_swd;

    // Pass 1: Bounded 64 KiB VRAM Page Streaming Uploads (via M5 StagingRingBuffer)
    if (!ext_ && !frame_copies_.empty()) {
        const auto p_up = rg.add_pass("VisBufPageStream", GraphPassKind::Transfer, GraphQueueKind::Graphics,
            [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                auto* self = static_cast<VisBufPipeline*>(ud);
                for (const auto& c : self->frame_copies_) {
                    VkBufferCopy reg{c.src_off, c.dst_off, kClusterPageBytes};
                    ctx.d->vkCmdCopyBuffer(ctx.cmd, c.src, self->vram_page_pool_buf_.buffer, 1u, &reg);
                }
                return SAGE2_OK;
            }, this);
        (void)rg.use(p_up, rg_pool, GraphAccess::BufferTransferDst);
    }

    // Pass 2: Clear Indirect Args, Residency Feedback, SVT Feedback & SW Depth/Vis Buffers
    const auto p_clr = rg.add_pass("VisBufClear", GraphPassKind::Compute, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<VisBufPipeline*>(ud);
            const int prev = 1 - self->cur_hiz_idx_;
            if (!self->hiz_init_[prev]) {
                VkImageMemoryBarrier2 imb{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
                imb.srcStageMask = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
                imb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                imb.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
                imb.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                imb.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                imb.srcQueueFamilyIndex = imb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                imb.image = self->hiz_img_[prev];
                imb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, self->hiz_mip_count_, 0u, 1u};
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dep.imageMemoryBarrierCount = 1u; dep.pImageMemoryBarriers = &imb;
                ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
                self->hiz_init_[prev] = true;
            }
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->clear_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->cull_pl_,
                                           0u, 1u, &self->cull_sets_[self->cur_hiz_idx_], 0u, nullptr);
            ctx.d->vkCmdDispatch(ctx.cmd, 1024u, 1u, 1u);
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_clr, rg_ind, GraphAccess::BufferStorageWrite);
    (void)rg.use(p_clr, rg_fb, GraphAccess::BufferStorageWrite);
    (void)rg.use(p_clr, rg_swd, GraphAccess::BufferStorageWrite);
    (void)rg.use(p_clr, rg_swid, GraphAccess::BufferStorageWrite);

    // Pass 3: GPU Two-Pass Hi-Z Culling Pass 1 (Monotonic DAG Cut + Frustum + Cone + Prev Hi-Z + Residency Feedback)
    const auto p_cull1 = rg.add_pass("VisBufCullPass1", GraphPassKind::Compute, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<VisBufPipeline*>(ud);
            if (!self->ext_ && self->instances_.empty()) return SAGE2_OK;
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->cull_p1_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->cull_pl_,
                                           0u, 1u, &self->cull_sets_[self->cur_hiz_idx_], 0u, nullptr);
            if (self->ext_) ctx.d->vkCmdDispatchIndirect(ctx.cmd, self->ext_->args, 0u);
            else ctx.d->vkCmdDispatch(ctx.cmd, static_cast<std::uint32_t>(self->instances_.size()), 1u, 1u);
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_cull1, rg_ind, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(p_cull1, rg_fb, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(p_cull1, rg_hwv, GraphAccess::BufferStorageWrite);
    (void)rg.use(p_cull1, rg_swv, GraphAccess::BufferStorageWrite);
    (void)rg.use(p_cull1, rg_dis, GraphAccess::BufferStorageWrite);
    if (ext_) {
        (void)rg.use(p_cull1, ext_->rg_args, GraphAccess::BufferIndirectRead);
        (void)rg.use(p_cull1, ext_->rg_instances, GraphAccess::BufferStorageRead);
    }

    // Pass 4: Hardware Visibility Buffer Rasterization Pass 1 (Dynamic Rendering, vkCmdDrawIndirect, LOAD_OP_CLEAR)
    const auto p_hw1 = rg.add_pass("VisBufHwRasterP1", GraphPassKind::Raster, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<VisBufPipeline*>(ud);
            VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            color.imageView = self->hw_vis_view_;
            color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            color.clearValue.color.float32[0] = 0.0f;
            color.clearValue.color.float32[1] = 0.0f;
            color.clearValue.color.float32[2] = 0.0f;
            color.clearValue.color.float32[3] = 0.0f;

            VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            depth.imageView = self->hw_depth_view_;
            depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
            depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            depth.clearValue.depthStencil = {0.0f, 0u}; // Reverse-Z far = 0.0

            VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
            ri.renderArea.extent = {self->target_w_, self->target_h_};
            ri.layerCount = 1u;
            ri.colorAttachmentCount = 1u; ri.pColorAttachments = &color;
            ri.pDepthAttachment = &depth;
            ctx.d->vkCmdBeginRendering(ctx.cmd, &ri);
            const VkViewport vp{0.0f, 0.0f, static_cast<float>(self->target_w_), static_cast<float>(self->target_h_), 0.0f, 1.0f};
            const VkRect2D sc{{0, 0}, {self->target_w_, self->target_h_}};
            ctx.d->vkCmdSetViewport(ctx.cmd, 0u, 1u, &vp);
            ctx.d->vkCmdSetScissor(ctx.cmd, 0u, 1u, &sc);
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, self->hw_raster_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, self->raster_pl_,
                                           0u, 1u, &self->raster_set_, 0u, nullptr);
            ctx.d->vkCmdDrawIndirect(ctx.cmd, self->indirect_stats_buf_.buffer, 0u, 1u, 16u);
            if (self->ext_ && self->ext_->draw_extra) self->ext_->draw_extra(self->ext_->user, ctx.cmd);
            ctx.d->vkCmdEndRendering(ctx.cmd);
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_hw1, rg_pool, GraphAccess::BufferStorageRead);
    (void)rg.use(p_hw1, rg_ind, GraphAccess::BufferIndirectRead);
    (void)rg.use(p_hw1, rg_hwv, GraphAccess::BufferStorageRead);
    (void)rg.use(p_hw1, rg_hw_vis, GraphAccess::ColorAttachmentWrite);
    (void)rg.use(p_hw1, rg_hw_dep, GraphAccess::DepthAttachmentWrite);
    if (ext_) {
        (void)rg.use(p_hw1, ext_->rg_args, GraphAccess::BufferIndirectRead);
        (void)rg.use(p_hw1, ext_->rg_instances, GraphAccess::BufferStorageRead);
        (void)rg.use(p_hw1, ext_->rg_cards, GraphAccess::BufferStorageRead);
        (void)rg.use(p_hw1, ext_->rg_cloth, GraphAccess::BufferStorageRead);
    }

    // Pass 5: Compute Software Micro-Triangle Rasterizer Pass 1 (2-stage lock-free 32-bit atomic Reverse-Z)
    const auto p_sw1 = rg.add_pass("VisBufSwRasterP1", GraphPassKind::Compute, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<VisBufPipeline*>(ud);
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->sw_raster_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->raster_pl_,
                                           0u, 1u, &self->raster_set_, 0u, nullptr);
            const SwPush p0{0u, 0u};
            ctx.d->vkCmdPushConstants(ctx.cmd, self->raster_pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0u, sizeof(p0), &p0);
            ctx.d->vkCmdDispatchIndirect(ctx.cmd, self->indirect_stats_buf_.buffer, 16u);

            VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
            mb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            mb.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
            VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dep.memoryBarrierCount = 1u; dep.pMemoryBarriers = &mb;
            ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);

            const SwPush p1{0u, 1u};
            ctx.d->vkCmdPushConstants(ctx.cmd, self->raster_pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0u, sizeof(p1), &p1);
            ctx.d->vkCmdDispatchIndirect(ctx.cmd, self->indirect_stats_buf_.buffer, 16u);
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_sw1, rg_pool, GraphAccess::BufferStorageRead);
    (void)rg.use(p_sw1, rg_ind, GraphAccess::BufferIndirectRead);
    (void)rg.use(p_sw1, rg_swv, GraphAccess::BufferStorageRead);
    (void)rg.use(p_sw1, rg_hw_dep, GraphAccess::DepthSampledComputeRead);
    (void)rg.use(p_sw1, rg_swd, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(p_sw1, rg_swid, GraphAccess::BufferStorageReadWrite);

    // Pass 6: Build Current-Frame Reverse-Z Hi-Z Pyramid (10 mips) + Prep Pass 2 Indirect Counts
    const auto p_hiz = rg.add_pass("VisBufHiZBuild", GraphPassKind::Compute, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<VisBufPipeline*>(ud);
            const int cur = self->cur_hiz_idx_;

            // Transition all mips of hiz_cur to GENERAL for storage writes.
            VkImageMemoryBarrier2 to_gen{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
            to_gen.srcStageMask = self->hiz_init_[cur] ? VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
            to_gen.srcAccessMask = 0u;
            to_gen.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            to_gen.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
            to_gen.oldLayout = self->hiz_init_[cur] ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
            to_gen.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            to_gen.srcQueueFamilyIndex = to_gen.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            to_gen.image = self->hiz_img_[cur];
            to_gen.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, self->hiz_mip_count_, 0u, 1u};
            VkDependencyInfo dep0{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dep0.imageMemoryBarrierCount = 1u; dep0.pImageMemoryBarriers = &to_gen;
            ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep0);

            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->hiz_pipe_);
            std::uint32_t mw = self->target_w_, mh = self->target_h_;
            for (std::uint32_t m = 0; m < self->hiz_mip_count_; ++m) {
                const std::uint32_t src_w = (m == 0u) ? self->target_w_ : std::max(1u, self->target_w_ >> (m - 1u));
                const std::uint32_t src_h = (m == 0u) ? self->target_h_ : std::max(1u, self->target_h_ >> (m - 1u));
                mw = std::max(1u, self->target_w_ >> m);
                mh = std::max(1u, self->target_h_ >> m);

                ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->hiz_pl_,
                                               0u, 1u, &self->hiz_sets_[cur][m], 0u, nullptr);
                const HizPush hp{src_w, src_h, mw, mh, m == 0u ? 1u : 0u};
                ctx.d->vkCmdPushConstants(ctx.cmd, self->hiz_pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0u, sizeof(hp), &hp);
                ctx.d->vkCmdDispatch(ctx.cmd, (mw + 7u) / 8u, (mh + 7u) / 8u, 1u);

                // Transition finished mip m from GENERAL -> SHADER_READ_ONLY_OPTIMAL for next mip & Pass 2!
                VkImageMemoryBarrier2 done_m{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
                done_m.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                done_m.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
                done_m.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                done_m.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
                done_m.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
                done_m.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                done_m.srcQueueFamilyIndex = done_m.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                done_m.image = self->hiz_img_[cur];
                done_m.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, m, 1u, 0u, 1u};
                VkDependencyInfo dep_m{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dep_m.imageMemoryBarrierCount = 1u; dep_m.pImageMemoryBarriers = &done_m;
                ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep_m);
            }
            self->hiz_init_[cur] = true;

            // Prep Pass 2 indirect dispatch counts & shared visible buffer offsets.
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->prep_p2_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->cull_pl_,
                                           0u, 1u, &self->cull_sets_[cur], 0u, nullptr);
            ctx.d->vkCmdDispatch(ctx.cmd, 1u, 1u, 1u);

            // Ensure prep_pass2 writes are visible to CullPass2 indirect dispatch + shader reads.
            VkBufferMemoryBarrier2 bmb{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
            bmb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            bmb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
            bmb.dstStageMask = VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            bmb.dstAccessMask = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
            bmb.srcQueueFamilyIndex = bmb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            bmb.buffer = self->indirect_stats_buf_.buffer;
            bmb.size = VK_WHOLE_SIZE;
            VkDependencyInfo dep_p2{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dep_p2.bufferMemoryBarrierCount = 1u; dep_p2.pBufferMemoryBarriers = &bmb;
            ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep_p2);
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_hiz, rg_hw_dep, GraphAccess::DepthSampledComputeRead);
    (void)rg.use(p_hiz, rg_swd, GraphAccess::BufferStorageRead);
    (void)rg.use(p_hiz, rg_ind, GraphAccess::BufferStorageReadWrite);

    // Pass 7: Two-Pass Hi-Z Disocclusion Re-Test Pass 2 (Zero Occlusion Pop-In!)
    const auto p_cull2 = rg.add_pass("VisBufCullPass2", GraphPassKind::Compute, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<VisBufPipeline*>(ud);
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->cull_p2_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->cull_pl_,
                                           0u, 1u, &self->cull_sets_[self->cur_hiz_idx_], 0u, nullptr);
            ctx.d->vkCmdDispatchIndirect(ctx.cmd, self->indirect_stats_buf_.buffer, 64u);
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_cull2, rg_ind, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(p_cull2, rg_dis, GraphAccess::BufferStorageRead);
    (void)rg.use(p_cull2, rg_hwv, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(p_cull2, rg_swv, GraphAccess::BufferStorageReadWrite);

    // Pass 8: Hardware Visibility Buffer Pass 2 (LOAD_OP_LOAD Continuation!)
    const auto p_hw2 = rg.add_pass("VisBufHwRasterP2", GraphPassKind::Raster, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<VisBufPipeline*>(ud);
            VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            color.imageView = self->hw_vis_view_;
            color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; // Preserves Pass 1 Visibility IDs!
            color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

            VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            depth.imageView = self->hw_depth_view_;
            depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
            depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; // Preserves Pass 1 Reverse-Z Depth!
            depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

            VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
            ri.renderArea.extent = {self->target_w_, self->target_h_};
            ri.layerCount = 1u;
            ri.colorAttachmentCount = 1u; ri.pColorAttachments = &color;
            ri.pDepthAttachment = &depth;
            ctx.d->vkCmdBeginRendering(ctx.cmd, &ri);
            const VkViewport vp{0.0f, 0.0f, static_cast<float>(self->target_w_), static_cast<float>(self->target_h_), 0.0f, 1.0f};
            const VkRect2D sc{{0, 0}, {self->target_w_, self->target_h_}};
            ctx.d->vkCmdSetViewport(ctx.cmd, 0u, 1u, &vp);
            ctx.d->vkCmdSetScissor(ctx.cmd, 0u, 1u, &sc);
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, self->hw_raster_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, self->raster_pl_,
                                           0u, 1u, &self->raster_set_, 0u, nullptr);
            ctx.d->vkCmdDrawIndirect(ctx.cmd, self->indirect_stats_buf_.buffer, 32u, 1u, 16u);
            ctx.d->vkCmdEndRendering(ctx.cmd);
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_hw2, rg_pool, GraphAccess::BufferStorageRead);
    (void)rg.use(p_hw2, rg_ind, GraphAccess::BufferIndirectRead);
    (void)rg.use(p_hw2, rg_hwv, GraphAccess::BufferStorageRead);
    (void)rg.use(p_hw2, rg_hw_vis, GraphAccess::ColorAttachmentReadWrite, kGraphUseLoadOpLoad);
    (void)rg.use(p_hw2, rg_hw_dep, GraphAccess::DepthAttachmentReadWrite, kGraphUseLoadOpLoad);

    // Pass 9: Compute Software Micro-Triangle Rasterizer Pass 2
    const auto p_sw2 = rg.add_pass("VisBufSwRasterP2", GraphPassKind::Compute, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<VisBufPipeline*>(ud);
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->sw_raster_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->raster_pl_,
                                           0u, 1u, &self->raster_set_, 0u, nullptr);
            const SwPush p0{1u, 0u};
            ctx.d->vkCmdPushConstants(ctx.cmd, self->raster_pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0u, sizeof(p0), &p0);
            ctx.d->vkCmdDispatchIndirect(ctx.cmd, self->indirect_stats_buf_.buffer, 48u);

            VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
            mb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            mb.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
            VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dep.memoryBarrierCount = 1u; dep.pMemoryBarriers = &mb;
            ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);

            const SwPush p1{1u, 1u};
            ctx.d->vkCmdPushConstants(ctx.cmd, self->raster_pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0u, sizeof(p1), &p1);
            ctx.d->vkCmdDispatchIndirect(ctx.cmd, self->indirect_stats_buf_.buffer, 48u);
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_sw2, rg_pool, GraphAccess::BufferStorageRead);
    (void)rg.use(p_sw2, rg_ind, GraphAccess::BufferIndirectRead);
    (void)rg.use(p_sw2, rg_swv, GraphAccess::BufferStorageRead);
    (void)rg.use(p_sw2, rg_hw_dep, GraphAccess::DepthSampledComputeRead);
    (void)rg.use(p_sw2, rg_swd, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(p_sw2, rg_swid, GraphAccess::BufferStorageReadWrite);

    // Pass 10: Either M7 Toggleable Hybrid Lighting (G-Buffer -> RT-OFF/RT-ON -> SVGF -> TAA/ACEScg)
    //          OR M6 Visibility Buffer Direct Shading (used for M6 debug views & M6 regression compatibility).
    const bool use_m7 = (hybrid_lighting != nullptr && hybrid_lighting->gpu_ready() &&
                         settings_.debug_mode == SAGE2_VISBUF_DEBUG_LIT);
    if (use_m7) {
        HybridLightingPipeline::ExternalVisBufInputs ext{};
        ext.visbuf_ubo = ubo_buf_.buffer;
        ext.instances = ext_ ? ext_->instances : instances_buf_.buffer;
        ext.clusters = ext_ ? ext_->clusters : clusters_buf_.buffer;
        ext.vram_page_pool = ext_ ? ext_->page_pool : vram_page_pool_buf_.buffer;
        ext.world = ext_ ? ext_->lighting : nullptr;
        ext.hw_visible = hw_visible_buf_.buffer;
        ext.sw_visible = sw_visible_buf_.buffer;
        ext.sw_depth = sw_depth_buf_.buffer;
        ext.sw_vis = sw_vis_buf_.buffer;
        ext.decal_records = decal_records_buf_.buffer;
        ext.decal_headers = decal_headers_buf_.buffer;
        ext.decal_indices = decal_indices_buf_.buffer;
        ext.svt_feedback = svt_feedback_buf_.buffer;
        ext.hw_vis_view = hw_vis_view_;
        ext.hw_depth_view = hw_depth_view_;
        ext.hiz_cur_view = hiz_full_view_[cur_hiz];
        ext.atmo_sky_view = atmo_sky_view;
        ext.atmo_aerial_view = atmo_aerial_view;
        ext.linear_sampler = linear_sampler;
        ext.post_hdr_view = post_hdr_view;
        ext.rg_pool = rg_pool;
        ext.rg_hwv = rg_hwv;
        ext.rg_swv = rg_swv;
        ext.rg_swd = rg_swd;
        ext.rg_swid = rg_swid;
        ext.rg_hw_vis = rg_hw_vis;
        ext.rg_hw_dep = rg_hw_dep;
        ext.rg_atmo_sky = rg_atmo_sky;
        ext.rg_atmo_aerial = rg_atmo_aerial;
        ext.rg_post = rg_post;

        const Sage2Result lr = hybrid_lighting->record_passes(rg, width, height, cam, atmo, exposure_ev, ext);
        if (lr != SAGE2_OK) return lr;

        // Ensure M6 feedback + indirect stats remain coherent for post-fence host readback.
        const auto p_fb_sync = rg.add_pass("VisBufFeedbackSync", GraphPassKind::Compute, GraphQueueKind::Graphics,
            [](const GraphPassExecContext& ctx, void*) noexcept -> Sage2Result {
                VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
                mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
                mb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
                mb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dep.memoryBarrierCount = 1u; dep.pMemoryBarriers = &mb;
                ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
                return SAGE2_OK;
            }, nullptr);
        (void)rg.use(p_fb_sync, rg_fb, GraphAccess::BufferStorageRead);
        (void)rg.use(p_fb_sync, rg_ind, GraphAccess::BufferStorageRead);
    } else {
        const auto p_shade = rg.add_pass("VisBufShade", GraphPassKind::Compute, GraphQueueKind::Graphics,
            [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                auto* self = static_cast<VisBufPipeline*>(ud);
                ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->shade_pipe_);
                ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->shade_pl_,
                                               0u, 1u, &self->shade_set_, 0u, nullptr);
                ctx.d->vkCmdDispatch(ctx.cmd, (self->target_w_ + 7u) / 8u, (self->target_h_ + 7u) / 8u, 1u);

                // Make GPU feedback + indirect stats coherent for post-fence host readback.
                VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
                mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
                mb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
                mb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dep.memoryBarrierCount = 1u; dep.pMemoryBarriers = &mb;
                ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
                return SAGE2_OK;
            }, this);
        (void)rg.use(p_shade, rg_pool, GraphAccess::BufferStorageRead);
        (void)rg.use(p_shade, rg_hwv, GraphAccess::BufferStorageRead);
        (void)rg.use(p_shade, rg_swv, GraphAccess::BufferStorageRead);
        (void)rg.use(p_shade, rg_hw_vis, GraphAccess::ComputeSampledRead);
        (void)rg.use(p_shade, rg_hw_dep, GraphAccess::DepthSampledComputeRead);
        (void)rg.use(p_shade, rg_swd, GraphAccess::BufferStorageRead);
        (void)rg.use(p_shade, rg_swid, GraphAccess::BufferStorageRead);
        (void)rg.use(p_shade, rg_atmo_sky, GraphAccess::ComputeSampledRead);
        (void)rg.use(p_shade, rg_atmo_aerial, GraphAccess::ComputeSampledRead);
        (void)rg.use(p_shade, rg_post, GraphAccess::ComputeStorageWrite);
    }

    hw_vis_init_ = true;
    hw_depth_init_ = true;
    has_prev_hiz_ = true;
    has_pending_readback_ = true;
    ++frame_counter_;
    out_draw_count = std::max(1u, stat_hw_clusters_ + stat_sw_clusters_);
    return SAGE2_OK;
}
#endif

} // namespace sage2::render
