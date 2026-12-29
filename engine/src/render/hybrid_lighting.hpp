// SPDX-License-Identifier: Apache-2.0
// M7 Toggleable Hybrid Lighting, Clustered Many-Light Grid, Stabilized 3-Cascade CSM,
// DDGI L1 SH + Chebyshev Octahedral Visibility Probes (salvaged from legacy SAGE M24),
// Compact GPU RT Scene Proxy BVH, Halton Jitter, ACEScg Color Transform & PSNR/SSIM Oracle.
// Pure C++23, zero exceptions, zero RTTI, works both CPU-only and Vulkan 1.3+ GPU.
#pragma once

#include "math.hpp"
#include "render_graph.hpp"
#include <sage2/sage2_atmosphere_abi.h>
#include <sage2/sage2_lighting_abi.h>
#include <sage2/sage2_lookdev_abi.h>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

#ifdef SAGE2_WITH_GRAPHICS
#include <volk.h>
#include <vk_mem_alloc.h>
#endif

namespace sage2::render {

inline constexpr std::uint32_t kLightClustersX = 16u;
inline constexpr std::uint32_t kLightClustersY = 9u;
inline constexpr std::uint32_t kLightClustersZ = 24u;
inline constexpr std::uint32_t kLightClusterTotal = kLightClustersX * kLightClustersY * kLightClustersZ;
inline constexpr std::uint32_t kMaxSceneLights = 256u;

inline constexpr std::uint32_t kCsmCascades = 3u;
inline constexpr std::uint32_t kCsmResolution = 1024u;

inline constexpr std::uint32_t kProbeGridX = 12u;
inline constexpr std::uint32_t kProbeGridY = 6u;
inline constexpr std::uint32_t kProbeGridZ = 12u;
inline constexpr std::uint32_t kProbeTotal = kProbeGridX * kProbeGridY * kProbeGridZ;
inline constexpr std::uint32_t kProbeOctRes = 8u; // 8x8 octahedral radial depth per probe

// L1 Spherical Harmonic constants (salvaged from legacy SAGE M24 sage_probe.h)
inline constexpr float kShY00 = 0.28209479177387814f;
inline constexpr float kShY1  = 0.48860251190291992f;
inline constexpr float kShE0  = 0.88622692545275801f; // pi * Y00
inline constexpr float kShE1  = 1.02332670787276700f; // (2pi/3) * Y1

// GPU-aligned local light record (64 bytes, matches Slang GpuSceneLight).
struct alignas(16) GpuSceneLight {
    float pos_radius[4];       // xyz = world pos, w = radius
    float color_intensity[4];  // rgb = linear color, w = intensity (animated with flicker)
    float dir_cone[4];         // xyz = dir, w = cone_cos (spot) or area_radius (fire)
    std::uint32_t kind_flags[4]; // x=kind, y=cast_shadow, z=index, w=reserved
};
static_assert(sizeof(GpuSceneLight) == 64);

struct GpuLightClusterHeader {
    std::uint32_t offset;
    std::uint32_t count;
};
static_assert(sizeof(GpuLightClusterHeader) == 8);

// World-space architectural/emissive proxy box for GPU Compute BVH Ray Tracing (64 bytes).
struct alignas(16) GpuProxyBox {
    float bmin_rough[4];   // xyz = min, w = roughness
    float bmax_metal[4];   // xyz = max, w = metallic
    float albedo_style[4]; // rgb = albedo, w = style
    float emissive_pad[4]; // rgb = emissive radiance, w = flags (bit0 = emitter)
};
static_assert(sizeof(GpuProxyBox) == 64);

// Flat SAH BVH node over GpuProxyBox list (32 bytes).
struct alignas(16) GpuProxyBvhNode {
    float bmin[3];
    std::uint32_t left_or_first; // internal: left child idx; leaf: first box idx
    float bmax[3];
    std::uint32_t count;         // 0 = internal (right = left + 1); >0 = leaf box count
};
static_assert(sizeof(GpuProxyBvhNode) == 32);

// GPU DDGI Probe L1 SH record (64 bytes: 4 float4s = DC + Y + Z + X radiance + validity in w).
struct alignas(16) GpuDdgiProbeSh {
    float c0[4]; // rgb = L00, w = sky_visibility
    float c1[4]; // rgb = L1,-1 (y), w = valid (1.0 or 0.0)
    float c2[4]; // rgb = L1,0  (z), w = unused
    float c3[4]; // rgb = L1,+1 (x), w = unused
};
static_assert(sizeof(GpuDdgiProbeSh) == 64);

// Octahedral radial-depth texel (mean, mean^2) for Chebyshev wall light-leak rejection.
struct GpuDdgiDepthTexel {
    float mean;
    float mean_sq;
};
static_assert(sizeof(GpuDdgiDepthTexel) == 8);

// Stabilized 3-cascade CSM matrices + splits.
struct ShadowCascadeData {
    float light_vp_r[kCsmCascades][4][4];
    float split_depths[4]; // x=c0, y=c1, z=c2, w=far
};

// Pure math helpers (CPU-testable + shared with GPU shaders)
[[nodiscard]] std::array<float, 2> halton_jitter_23(std::uint64_t frame_index) noexcept;
[[nodiscard]] std::array<float, 2> oct_encode(math::Vec3 dir) noexcept;
[[nodiscard]] math::Vec3 oct_decode(float u, float v) noexcept;
[[nodiscard]] math::Vec3 eval_l1_sh_irradiance(const GpuDdgiProbeSh& sh, math::Vec3 normal) noexcept;

// Exact Rec.709 (linear sRGB) <-> ACEScg (AP1, D60 Bradford adapted) 3x3 transforms.
[[nodiscard]] math::Vec3 rec709_to_acescg(math::Vec3 rgb) noexcept;
[[nodiscard]] math::Vec3 acescg_to_rec709(math::Vec3 ap1) noexcept;

// Quantitative visual oracle: RMSE, PSNR (dB), and luminance SSIM over packed RGB8 images.
bool compute_psnr_ssim_rgb8(const std::uint8_t* rgb_a, const std::uint8_t* rgb_b,
                            std::uint32_t width, std::uint32_t height,
                            float& out_rmse, float& out_psnr_db, float& out_ssim) noexcept;

// Builds stabilized 3-cascade Reverse-Z CSM view-projection matrices from camera & sun direction.
ShadowCascadeData build_csm_cascades(const Sage2Camera& cam, float aspect, math::Vec3 sun_dir) noexcept;

// Clustered 16x9x24 log-Z many-light grid (up to 256 dynamic point/spot/fire-area lights).
class ClusteredLightGrid {
public:
    void clear() noexcept { lights_.clear(); }
    bool add(const Sage2LightDesc& l) {
        if (lights_.size() >= kMaxSceneLights) return false;
        lights_.push_back(l);
        return true;
    }
    [[nodiscard]] std::uint32_t count() const noexcept { return static_cast<std::uint32_t>(lights_.size()); }
    [[nodiscard]] std::uint32_t shadow_caster_count() const noexcept {
        std::uint32_t n = 0u;
        for (const auto& l : lights_) if (l.cast_shadow) ++n;
        return n;
    }
    [[nodiscard]] std::span<const Sage2LightDesc> lights() const noexcept { return lights_; }

    void build(const math::Mat4& view_cm, const math::Mat4& proj_cm,
               float near_z, float far_z, float time_sec, float fire_scale,
               std::vector<GpuSceneLight>& out_lights,
               std::vector<GpuLightClusterHeader>& out_headers,
               std::vector<std::uint32_t>& out_indices) const;

private:
    std::vector<Sage2LightDesc> lights_;
};

// Compact flat SAH BVH over world-space architectural & fire-brazier proxy boxes.
class SceneProxyBvh {
public:
    void clear() noexcept {
        boxes_.clear();
        nodes_.clear();
    }
    void add_box(math::Vec3 bmin, math::Vec3 bmax, math::Vec3 albedo,
                 float roughness, float metallic, float style,
                 math::Vec3 emissive = {0.0f, 0.0f, 0.0f}, bool is_emitter = false);
    void build();

    struct Hit {
        float t{1e30f};
        math::Vec3 normal{0.0f, 1.0f, 0.0f};
        std::uint32_t box_index{UINT32_MAX};
    };
    [[nodiscard]] Hit intersect(math::Vec3 ro, math::Vec3 rd, float t_min, float t_max) const noexcept;
    [[nodiscard]] bool occluded(math::Vec3 ro, math::Vec3 rd, float t_min, float t_max) const noexcept;

    [[nodiscard]] std::span<const GpuProxyBox> boxes() const noexcept { return boxes_; }
    [[nodiscard]] std::span<const GpuProxyBvhNode> nodes() const noexcept { return nodes_; }

private:
    std::vector<GpuProxyBox> boxes_;
    std::vector<GpuProxyBvhNode> nodes_;
};

// World-space DDGI L1 SH + Chebyshev Octahedral Visibility Probe Volume (salvaged from legacy SAGE M24).
class DdgiProbeVolume {
public:
    DdgiProbeVolume();

    void configure(math::Vec3 origin, math::Vec3 spacing) noexcept {
        origin_ = origin;
        spacing_ = spacing;
    }
    [[nodiscard]] math::Vec3 origin() const noexcept { return origin_; }
    [[nodiscard]] math::Vec3 spacing() const noexcept { return spacing_; }

    // Traces hemisphere/sphere rays against SceneProxyBvh to populate L1 SH + 8x8 octahedral (mean, mean^2) depth.
    void bake(const SceneProxyBvh& bvh, std::span<const Sage2LightDesc> lights,
              math::Vec3 sun_dir, float sun_intensity, float fire_scale, bool rt_multi_bounce);

    // CPU reference sampling with Chebyshev visibility weight against wall light-leaking.
    [[nodiscard]] math::Vec3 sample_irradiance(math::Vec3 world_pos, math::Vec3 normal) const noexcept;

    [[nodiscard]] std::uint32_t probe_count() const noexcept { return kProbeTotal; }
    [[nodiscard]] std::uint32_t active_probe_count() const noexcept { return active_probes_; }
    [[nodiscard]] std::span<const GpuDdgiProbeSh> sh_data() const noexcept { return sh_; }
    [[nodiscard]] std::span<const GpuDdgiDepthTexel> depth_data() const noexcept { return depth_; }

private:
    math::Vec3 origin_{-28.0f, 1.2f, -32.0f};
    math::Vec3 spacing_{5.1f, 5.4f, 5.2f};
    std::uint32_t active_probes_{0};
    std::vector<GpuDdgiProbeSh> sh_;
    std::vector<GpuDdgiDepthTexel> depth_;
};

#ifdef SAGE2_WITH_GRAPHICS
struct LightingShadersSpv {
    std::span<const std::uint32_t> gbuffer_cs;
    std::span<const std::uint32_t> eval_cs;
    std::span<const std::uint32_t> svgf_temporal_cs;
    std::span<const std::uint32_t> svgf_atrous_cs;
    std::span<const std::uint32_t> taa_cs;
};
#endif

// M7 Hybrid Lighting, RT GI, SVGF & TAA/TAAU Pipeline operating directly over M6 Visibility Buffer.
class HybridLightingPipeline {
public:
    HybridLightingPipeline();
    ~HybridLightingPipeline();

    [[nodiscard]] static Sage2LightingSettings default_settings() noexcept;
    [[nodiscard]] Sage2LightingSettings settings() const noexcept { return settings_; }
    void set_settings(const Sage2LightingSettings& s) noexcept;
    void set_rt_enabled(bool enabled) noexcept;

    [[nodiscard]] Sage2LightingCaps caps() const noexcept { return caps_; }
    [[nodiscard]] Sage2LightingStats stats() const noexcept;

    void set_hw_rt_caps(bool ray_query, bool accel_struct) noexcept {
        caps_.vk_ray_query_supported = ray_query ? 1u : 0u;
        caps_.vk_accel_struct_supported = accel_struct ? 1u : 0u;
        caps_.compute_bvh_rt_active = 1u;
    }

    [[nodiscard]] std::span<const Sage2LightDesc> lights() const noexcept { return lights_.lights(); }
    void clear_lights() noexcept { lights_.clear(); probes_dirty_ = true; }
    bool add_light(const Sage2LightDesc& l) {
        const bool ok = lights_.add(l);
        if (ok) probes_dirty_ = true;
        return ok;
    }

    void set_proxy_bvh(SceneProxyBvh&& bvh);
    void bake_probes_now(math::Vec3 sun_dir, float sun_intensity);
    void populate_firelit_courtyard_lights();
    void record_reference_metrics(float psnr_rtoff, float ssim_rtoff,
                                  float psnr_rton, float ssim_rton,
                                  float rt_delta_rmse) noexcept;

    [[nodiscard]] const SceneProxyBvh& proxy_bvh() const noexcept { return proxy_bvh_; }
    [[nodiscard]] const DdgiProbeVolume& probes() const noexcept { return probes_; }
    [[nodiscard]] const ClusteredLightGrid& light_grid() const noexcept { return lights_; }
    [[nodiscard]] bool gpu_ready() const noexcept {
#ifdef SAGE2_WITH_GRAPHICS
        return gpu_ready_;
#else
        return false;
#endif
    }

#ifdef SAGE2_WITH_GRAPHICS
    // M8: the streamed world adds descriptor set 1 (surface clipmap, cascades, impostors)
    // and supplies its own shadow matrices and origin change.
    struct WorldInputs {
        VkDescriptorSet set{};
        const float (*cascades)[4][4]{};
        float origin_delta[3]{};
        GraphResourceId rg_mirror_light{}, rg_mirror_distance{}, rg_water_seen{}, rg_csm{}, rg_cards{}, rg_instances{}, rg_ground_color{}, rg_ground_tilt{}, rg_ground_marks{}, rg_field_marks{}, rg_fog{}, rg_cloud_view{}, rg_cloud_shadow{}, rg_cloudy_sky{}, rg_cloudy_dome{}, rg_sea_waves{}, rg_sea_foam{}, rg_sea_shore{}, rg_cloth_shown{}, rg_near_shown{}, rg_near_pictures{};
    };
    bool initialize_gpu(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator,
                        VkPipelineCache pipeline_cache, const LightingShadersSpv& spv,
                        VkDescriptorSetLayout world_layout = VK_NULL_HANDLE);
    [[nodiscard]] std::uint64_t temporal_frame() const noexcept { return temporal_frame_; }
    // View distance in .w (0 = sky) at render resolution, for passes added after record_passes.
    [[nodiscard]] VkImageView distance_view() const noexcept { return gbuf_world_.view; }
    [[nodiscard]] GraphResourceId rg_distance() const noexcept { return rg_distance_; }
    // Local lights and their cluster grid, filled by record_passes: lights, headers, indices.
    [[nodiscard]] std::array<VkBuffer, 3> light_buffers() const noexcept { return {lights_buf_.buffer, light_headers_buf_.buffer, light_indices_buf_.buffer}; }
    void destroy_gpu() noexcept;

    struct ExternalVisBufInputs {
        VkBuffer visbuf_ubo{};
        VkBuffer instances{};
        VkBuffer clusters{};
        VkBuffer vram_page_pool{};
        VkBuffer hw_visible{};
        VkBuffer sw_visible{};
        VkBuffer sw_depth{};
        VkBuffer sw_vis{};
        VkBuffer decal_records{};
        VkBuffer decal_headers{};
        VkBuffer decal_indices{};
        VkBuffer svt_feedback{};
        VkImageView hw_vis_view{};
        VkImageView hw_depth_view{};
        VkImageView hiz_cur_view{};
        VkImageView atmo_sky_view{};
        VkImageView atmo_aerial_view{};
        VkSampler linear_sampler{};
        VkImageView post_hdr_view{};
        GraphResourceId rg_pool{};
        GraphResourceId rg_hwv{};
        GraphResourceId rg_swv{};
        GraphResourceId rg_swd{};
        GraphResourceId rg_swid{};
        GraphResourceId rg_hw_vis{};
        GraphResourceId rg_hw_dep{};
        GraphResourceId rg_atmo_sky{};
        GraphResourceId rg_atmo_aerial{};
        GraphResourceId rg_post{};
        const WorldInputs* world{};
    };

    Sage2Result record_passes(RenderGraph& rg,
                              std::uint32_t width,
                              std::uint32_t height,
                              const Sage2Camera& cam,
                              const Sage2AtmosphereSettings& atmo,
                              float exposure_ev,
                              const ExternalVisBufInputs& ext);

    void update_pass_timings(float gbuf_ms, float light_ms, float svgf_ms, float taa_ms) noexcept {
        last_gbuf_ms_ = gbuf_ms;
        last_light_ms_ = light_ms;
        last_svgf_ms_ = svgf_ms;
        last_taa_ms_ = taa_ms;
    }
#endif

private:
    Sage2LightingSettings settings_{};
    Sage2LightingCaps caps_{};
    ClusteredLightGrid lights_;
    SceneProxyBvh proxy_bvh_;
    DdgiProbeVolume probes_;
    bool bvh_dirty_{true};
    bool probes_dirty_{true};

    std::uint32_t rt_mode_switches_{0};
    std::uint32_t rt_switch_reallocs_{0};
    std::uint64_t temporal_frame_{0};
#ifdef SAGE2_WITH_GRAPHICS
    bool has_prev_vp_{false};
    float prev_vp_r_[4][4]{};
    float prev_cam_pos_[3]{};
#endif
    float psnr_rtoff_db_{0.0f}, psnr_rton_db_{0.0f};
    float ssim_rtoff_{0.0f}, ssim_rton_{0.0f};
    float rt_delta_rmse_{0.0f};
    float last_gbuf_ms_{0.0f}, last_light_ms_{0.0f}, last_svgf_ms_{0.0f}, last_taa_ms_{0.0f};

#ifdef SAGE2_WITH_GRAPHICS
    struct GpuBuf {
        VkBuffer buffer{};
        VmaAllocation alloc{};
        void* mapped{};
        VkDeviceSize size{};
    };
    struct GpuImg {
        VkImage image{};
        VmaAllocation alloc{};
        VkImageView view{};
        bool initialized{};
    };

    bool create_buf(GpuBuf& b, VkDeviceSize bytes, VkBufferUsageFlags usage, bool host_visible);
    void destroy_buf(GpuBuf& b) noexcept;
    bool create_img(GpuImg& im, std::uint32_t w, std::uint32_t h, VkFormat fmt, VkImageUsageFlags usage);
    void destroy_img(GpuImg& im) noexcept;
    bool ensure_screen_targets(std::uint32_t w, std::uint32_t h);
    void destroy_screen_targets() noexcept;

    VkDevice device_{VK_NULL_HANDLE};
    const VolkDeviceTable* d_{nullptr};
    VmaAllocator allocator_{VK_NULL_HANDLE};
    VkPipelineCache pipeline_cache_{VK_NULL_HANDLE};
    bool gpu_ready_{false};

    VkDescriptorSetLayout gbuf_dsl_{}, eval_dsl_{}, svgf_t_dsl_{}, svgf_a_dsl_{}, taa_dsl_{};
    VkPipelineLayout gbuf_pl_{}, eval_pl_{}, svgf_t_pl_{}, svgf_a_pl_{}, taa_pl_{};
    VkPipeline gbuf_pipe_{}, eval_pipe_{}, svgf_t_pipe_{}, svgf_a_pipe_{}, taa_pipe_{};
    VkDescriptorPool desc_pool_{};
    VkDescriptorSet gbuf_set_{}, eval_set_{}, svgf_t_sets_[2]{}, svgf_a_sets_[3]{}, taa_sets_[2]{};

    GpuBuf light_ubo_buf_{};
    GpuBuf lights_buf_{};
    GpuBuf light_headers_buf_{};
    GpuBuf light_indices_buf_{};
    GpuBuf proxy_boxes_buf_{};
    GpuBuf proxy_nodes_buf_{};
    GpuBuf probe_sh_buf_{};
    GpuBuf probe_depth_buf_{};

    std::uint32_t target_w_{0}, target_h_{0};
    std::uint32_t target_alloc_count_{0};

    // G-Buffer (albedo+metal, normal+rough, world_pos+view_z, motion_xy+depth+flags)
    GpuImg gbuf_albedo_{};
    GpuImg gbuf_normal_{};
    GpuImg gbuf_world_{};
    GraphResourceId rg_distance_{};
    GpuImg gbuf_motion_{};
    GpuImg gbuf_prev_normal_{};
    GpuImg gbuf_prev_world_{};

    // Raw & SVGF ping-pong separated diffuse/specular lobes + moments
    GpuImg raw_diff_{}, raw_spec_{};
    GpuImg hist_diff_[2]{}, hist_spec_[2]{};
    GpuImg hist_moments_[2]{}; // (m1_diff, m2_diff, m1_spec, history_len)
    GpuImg atrous_diff_[2]{}, atrous_spec_[2]{};
    GpuImg lit_pre_taa_{};
    GpuImg taa_hist_[2]{};
    int cur_hist_idx_{0};
    int exec_hist_idx_{0};
    const WorldInputs* world_{};
#endif
};

} // namespace sage2::render
