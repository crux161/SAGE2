// SPDX-License-Identifier: Apache-2.0
// M6 GPU-Driven Visibility Buffer, Two-Pass Reverse-Z Hi-Z, Hybrid HW+SW Rasterization,
// Adaptive Compute Micro-Displacement, Bounded VRAM Page Eviction & Clustered Decals.
// Pure C++23, zero exceptions, zero RTTI, editor-agnostic.
#pragma once

#include "cluster_dag.hpp"
#include "vram_streamer.hpp"
#include "hybrid_lighting.hpp"
#include <sage2/sage2_atmosphere_abi.h>
#include <sage2/sage2_lookdev_abi.h>
#include <sage2/sage2_visbuf_abi.h>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#ifdef SAGE2_WITH_GRAPHICS
#include "gpu_infra.hpp"
#include "render_graph.hpp"
#include <volk.h>
#include <vk_mem_alloc.h>
#endif

namespace sage2::render {

struct alignas(16) GpuVisInstance {
    float model_r0[4]{1, 0, 0, 0};
    float model_r1[4]{0, 1, 0, 0};
    float model_r2[4]{0, 0, 1, 0};
    float base_color[4]{0.7f, 0.7f, 0.7f, 0.6f}; // rgb + roughness
    float mat_extra[4]{0.0f, 1.0f, 0.0f, 0.0f};  // metallic, disp_mult, style, seed
    std::uint32_t cluster_first{0};
    std::uint32_t cluster_count{0};
    std::uint32_t lod0_tri_count{0};
    float max_scale{1.0f};
};
static_assert(sizeof(GpuVisInstance) == 96);

struct alignas(16) VisBufUniforms {
    float view_r[4][4]{};
    float proj_r[4][4]{};
    float vp_r[4][4]{};
    float inv_vp_r[4][4]{};
    float frustum_planes[6][4]{};
    float cam_pos_fov[4]{};
    float screen_params[4]{};
    float lod_and_disp[4]{};
    float decal_depth[4]{};
    float sun_dir_intensity[4]{};
    std::uint32_t flags0[4]{};
    std::uint32_t flags1[4]{};
    std::uint32_t counts[4]{};
    std::uint32_t frame_info[4]{};
};

struct VisBufShadersSpv {
    std::span<const std::uint32_t> clear_cs;
    std::span<const std::uint32_t> cull_pass1_cs;
    std::span<const std::uint32_t> prep_pass2_cs;
    std::span<const std::uint32_t> cull_pass2_cs;
    std::span<const std::uint32_t> hw_vs;
    std::span<const std::uint32_t> hw_fs;
    std::span<const std::uint32_t> sw_raster_cs;
    std::span<const std::uint32_t> hiz_cs;
    std::span<const std::uint32_t> shade_cs;
};

struct VisBufMeshRecord {
    Sage2AssetHandle handle{SAGE2_INVALID_ASSET};
    CookedClusterMesh cooked;
    std::uint32_t global_cluster_first{0};
    std::uint32_t global_page_first{0};
};

class VisBufPipeline {
public:
    VisBufPipeline();
    ~VisBufPipeline();
    VisBufPipeline(const VisBufPipeline&) = delete;
    VisBufPipeline& operator=(const VisBufPipeline&) = delete;

    // Settings, stats, decals & multi-focus streaming (work CPU-only AND with Vulkan!).
    [[nodiscard]] Sage2VisBufSettings settings() const noexcept { return settings_; }
    void set_settings(const Sage2VisBufSettings& s) noexcept;
    [[nodiscard]] Sage2VisBufStats stats() const noexcept;
    void set_streaming_foci(std::span<const Sage2Vec3> foci);
    void clear_decals() noexcept { decals_.clear(); }
    bool add_decal(const Sage2DecalDesc& d) { return decals_.add(d); }
    void page_snapshot(std::vector<Sage2ClusterPageInfo>& out) const { streamer_.copy_page_info(out); }

    // Cooks a mesh into Cluster-DAG 64 KiB pages and registers it in the virtual geometry catalog.
    std::uint32_t register_mesh(Sage2AssetHandle handle, std::span<const GpuTriangle> tris,
                                const ClusterCookOptions& opts = {});

    // Builds the 20M+ virtual-polygon Asian-inspired vertical courtyard & pagoda showcase.
    // Returns recommended showcase camera pose.
    Sage2Camera build_courtyard_showcase(std::uint32_t target_millions_tris = 20u);

    // Populates a compact GPU SAH BVH of world-space architectural & fire-brazier proxy boxes
    // for M7 toggleable RT-ON shadows, glossy rain reflections & multi-bounce GI.
    void build_proxy_bvh(SceneProxyBvh& out_bvh, bool add_fire_emitters = true) const;

    [[nodiscard]] std::uint64_t total_virtual_triangles() const noexcept { return total_virtual_tris_; }
    [[nodiscard]] std::uint32_t instance_count() const noexcept { return static_cast<std::uint32_t>(instances_.size()); }

#ifdef SAGE2_WITH_GRAPHICS
    bool initialize_gpu(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator,
                        VkPipelineCache pipeline_cache, const VisBufShadersSpv& spv);
    void destroy_gpu() noexcept;
    [[nodiscard]] bool gpu_ready() const noexcept { return gpu_ready_; }

    // M8: geometry owned elsewhere (the streamed world). Replaces this pipeline's own
    // instance, cluster and page buffers; `frame` data is refreshed every frame.
    struct ExternalGeometry {
        VkBuffer instances{}, clusters{}, page_table{}, page_pool{};
        VkDeviceSize instance_bytes{}, cluster_bytes{}, page_table_bytes{}, pool_bytes{};
        std::uint32_t max_instances{}, page_count{};
        VkBuffer args{};                 // first three words = cull dispatch
        GraphResourceId rg_pool{}, rg_instances{}, rg_args{}, rg_cards{}, rg_cloth{};
        float jitter_px[2]{};
        void (*draw_extra)(void* user, VkCommandBuffer cmd){}; // inside the first raster pass
        void* user{};
        const HybridLightingPipeline::WorldInputs* lighting{};
    };
    // Must be called before initialize_gpu; the struct must outlive the pipeline.
    void use_external_geometry(const ExternalGeometry* geometry) noexcept { ext_ = geometry; }
    [[nodiscard]] VkBuffer uniform_buffer() const noexcept { return ubo_buf_.buffer; }
    // Reverse-Z depth of the frame being recorded: the larger of the raster image and the software buffer.
    [[nodiscard]] VkImageView depth_view() const noexcept { return hw_depth_view_; }
    [[nodiscard]] VkBuffer software_depth() const noexcept { return sw_depth_buf_.buffer; }
    [[nodiscard]] GraphResourceId rg_depth() const noexcept { return rg_depth_; }
    [[nodiscard]] GraphResourceId rg_software_depth() const noexcept { return rg_software_depth_; }

    // Call post-vkWaitForFences to read back previous frame's GPU residency feedback,
    // SVT feedback, and live culling stats, evicting cold pages and preparing uploads.
    void process_gpu_readback(std::uint64_t completed_frame);

    // Records all M6 passes into the active M5 RenderGraph (with zero fixed-function tessellation!).
    // Writes shaded HDR output into post_hdr_img (which Renderer then tonemaps & overlays).
    Sage2Result record_frame(RenderGraph& rg,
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
                             HybridLightingPipeline* hybrid_lighting = nullptr,
                             float exposure_ev = 0.0f);
#endif

private:
    static Sage2VisBufSettings default_settings() noexcept;
    void add_instance(std::uint32_t mesh_idx, math::Vec3 pos, math::Vec3 euler_rad, math::Vec3 scale,
                      std::array<float, 4> base_color_rough, float metallic, float disp_mult,
                      float style, float seed);

    Sage2VisBufSettings settings_{};
    VramPageStreamer streamer_;
    SvtTileCache svt_;
    ClusteredDecalGrid decals_;

    std::vector<VisBufMeshRecord> meshes_;
    std::vector<GpuClusterDesc> global_clusters_;
    std::vector<GpuVisInstance> instances_;
    std::vector<PageUploadOp> pending_uploads_;
    std::uint64_t total_virtual_tris_{0};
    std::uint64_t total_virtual_clusters_{0};
#ifdef SAGE2_WITH_GRAPHICS
    std::uint64_t frame_counter_{0};
#endif
    bool geometry_dirty_{true};

    // Last readback GPU culling telemetry
    std::uint32_t stat_pass1_vis_{0};
    std::uint32_t stat_pass2_disocc_{0};
    std::uint32_t stat_frustum_culled_{0};
    std::uint32_t stat_cone_culled_{0};
    std::uint32_t stat_hiz_culled_{0};
    std::uint32_t stat_hw_clusters_{0};
    std::uint32_t stat_sw_clusters_{0};
    std::uint32_t stat_displaced_clusters_{0};
    std::uint32_t hiz_mip_count_{0};

#ifdef SAGE2_WITH_GRAPHICS
    struct GpuBuf {
        VkBuffer buffer{};
        VmaAllocation alloc{};
        void* mapped{};
        VkDeviceSize size{};
    };

    bool create_buf(GpuBuf& b, VkDeviceSize bytes, VkBufferUsageFlags usage, bool host_visible, bool host_read = false);
    void destroy_buf(GpuBuf& b) noexcept;
    bool ensure_screen_targets(std::uint32_t width, std::uint32_t height);
    void destroy_screen_targets() noexcept;
    void update_static_descriptors();

    VkDevice device_{VK_NULL_HANDLE};
    const VolkDeviceTable* d_{nullptr};
    VmaAllocator allocator_{VK_NULL_HANDLE};
    VkPipelineCache pipeline_cache_{VK_NULL_HANDLE};
    bool gpu_ready_{false};
    const ExternalGeometry* ext_{};
    bool has_prev_hiz_{false};
    bool has_pending_readback_{false};
    std::uint32_t target_w_{0};
    std::uint32_t target_h_{0};

    // Descriptor pool & layouts
    VkDescriptorPool desc_pool_{VK_NULL_HANDLE};
    VkDescriptorSetLayout cull_dsl_{VK_NULL_HANDLE};
    VkDescriptorSetLayout raster_dsl_{VK_NULL_HANDLE};
    VkDescriptorSetLayout hiz_dsl_{VK_NULL_HANDLE};
    VkDescriptorSetLayout shade_dsl_{VK_NULL_HANDLE};

    VkPipelineLayout cull_pl_{VK_NULL_HANDLE};
    VkPipelineLayout raster_pl_{VK_NULL_HANDLE};
    VkPipelineLayout hiz_pl_{VK_NULL_HANDLE};
    VkPipelineLayout shade_pl_{VK_NULL_HANDLE};

    VkPipeline clear_pipe_{VK_NULL_HANDLE};
    VkPipeline cull_p1_pipe_{VK_NULL_HANDLE};
    VkPipeline prep_p2_pipe_{VK_NULL_HANDLE};
    VkPipeline cull_p2_pipe_{VK_NULL_HANDLE};
    VkPipeline hw_raster_pipe_{VK_NULL_HANDLE};
    VkPipeline sw_raster_pipe_{VK_NULL_HANDLE};
    VkPipeline hiz_pipe_{VK_NULL_HANDLE};
    VkPipeline shade_pipe_{VK_NULL_HANDLE};

    VkDescriptorSet cull_sets_[2]{};
    VkDescriptorSet raster_set_{VK_NULL_HANDLE};
    VkDescriptorSet hiz_sets_[2][10]{};
    VkDescriptorSet shade_set_{VK_NULL_HANDLE};

    // Persistent GPU buffers
    GpuBuf ubo_buf_{};
    GpuBuf instances_buf_{};
    GpuBuf clusters_buf_{};
    GpuBuf page_table_buf_{};
    GpuBuf vram_page_pool_buf_{};
    GpuBuf residency_feedback_buf_{};
    GpuBuf svt_feedback_buf_{};
    GpuBuf indirect_stats_buf_{};
    GpuBuf hw_visible_buf_{};
    GpuBuf sw_visible_buf_{};
    GpuBuf disocc_queue_buf_{};
    GpuBuf decal_records_buf_{};
    GpuBuf decal_headers_buf_{};
    GpuBuf decal_indices_buf_{};
    GpuBuf sw_depth_buf_{};
    GraphResourceId rg_depth_{}, rg_software_depth_{};
    GpuBuf sw_vis_buf_{};
    std::uint32_t gpu_pool_slots_{0};

    // Screen-sized Visibility & Ping-Pong Hi-Z targets
    VkImage hw_vis_img_{VK_NULL_HANDLE};
    VmaAllocation hw_vis_alloc_{VK_NULL_HANDLE};
    VkImageView hw_vis_view_{VK_NULL_HANDLE};
    bool hw_vis_init_{false};

    VkImage hw_depth_img_{VK_NULL_HANDLE};
    VmaAllocation hw_depth_alloc_{VK_NULL_HANDLE};
    VkImageView hw_depth_view_{VK_NULL_HANDLE};
    bool hw_depth_init_{false};

    VkImage hiz_img_[2]{};
    VmaAllocation hiz_alloc_[2]{};
    VkImageView hiz_full_view_[2]{};
    VkImageView hiz_mip_view_[2][10]{};
    bool hiz_init_[2]{false, false};

    struct FrameCopy {
        VkBuffer src{};
        VkDeviceSize src_off{};
        VkDeviceSize dst_off{};
    };
    std::vector<FrameCopy> frame_copies_;
    int cur_hiz_idx_{0};
#endif
};

} // namespace sage2::render
