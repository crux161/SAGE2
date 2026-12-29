// SPDX-License-Identifier: Apache-2.0
#include "color_lut.hpp"
#include "portability.hpp"
#include "renderer.hpp"
#include <volk.h>
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
#include "atmosphere.hpp"
#include "bvh.hpp"
#include "gpu_infra.hpp"
#include "ingest.hpp"
#include "math.hpp"
#include "pass_scheduler.hpp"
#include "render_graph.hpp"
#include "reshade_fx.hpp"
#include "visbuf_pipeline.hpp"
#include "../world/world.hpp"
#include "hybrid_lighting.hpp"
#include "world_renderer.hpp"
#include "sage2_triangle_spv.hpp"
#include "sage2_lookdev_spv.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace sage2 {
namespace {
std::mutex loader_mutex;
constexpr std::uint32_t texture_capacity = 16;

constexpr std::uint32_t kNoTex = 0xFFFFFFFFu;

// M0.3 Raster Preview vertex & push constants (preserved for M0.3 compatibility).
struct Vertex { float position[2], color[3], uv[2]; };
struct Push { float offset[2], depth; std::uint32_t texture; float tint[4], scale[2], padding[2]; };
static_assert(sizeof(Vertex) == 28 && sizeof(Push) == 48);
const std::array<Vertex, 3> triangle{{{{0, -.72f}, {1, .18f, .2f}, {.5f, 0}},
                                    {{.72f, .65f}, {.15f, 1, .35f}, {1, 1}},
                                    {{-.72f, .65f}, {.15f, .35f, 1}, {0, 1}}}};

// M1 Look-Dev GPU std430 / std140 payloads (exact match with shaders/pathtrace.slang & present.slang).
struct alignas(16) GpuEntityEntry {
    std::uint32_t root_tri{};
    std::uint32_t tri_count{};
    std::uint32_t root_node{};
    std::uint32_t node_count{};
    std::uint32_t transform_idx{};
    std::uint32_t material_idx{};
    std::uint32_t pad0{};
    std::uint32_t pad1{};
    float world_min[4]{};
    float world_max[4]{};
};
static_assert(sizeof(GpuEntityEntry) == 64);

struct alignas(16) GpuTransformPair {
    float model[16]{};
    float inv_model[16]{};
};
static_assert(sizeof(GpuTransformPair) == 128);

struct alignas(16) GpuPbrMaterial {
    float base_color[4]{0.82f, 0.82f, 0.82f, 1.0f};
    float emission[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float absorption[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float metallic{0.0f};
    float roughness{0.45f};
    float ior{1.5f};
    float alpha_cutoff{0.5f};
    std::uint32_t base_color_tex{kNoTex};
    std::uint32_t mr_tex{kNoTex};
    std::uint32_t normal_tex{kNoTex};
    std::uint32_t flags{0};
    std::uint32_t emissive_tex{kNoTex}, occlusion_tex{kNoTex}, transmission_tex{kNoTex}, alpha_mode{};
    float normal_scale{1.0f}, occlusion_strength{1.0f}, transmission{};
    std::uint32_t double_sided{1};
};
static_assert(sizeof(GpuPbrMaterial) == 112);

struct alignas(16) GpuCameraParams {
    float right[4]{};
    float up[4]{};
    float forward[4]{};
    float origin[4]{};
    float focal_length{1.0f};
    float aperture_radius{0.0f};
    float focus_distance{3.5f};
    float aspect{1.333f};
    float near_plane{0.01f}, far_plane{10000.0f}, pad[2]{};
};
static_assert(sizeof(GpuCameraParams) == 96);

struct alignas(16) GpuRenderParams {
    std::uint32_t rays_per_pixel{2};
    std::uint32_t bounces_per_ray{5};
    std::uint32_t accumulated_frames{0};
    std::uint32_t entity_count{0};
    std::uint32_t debug_mode{0};
    std::uint32_t aabb_cutoff{160};
    std::uint32_t tri_cutoff{48};
    std::uint32_t accumulate{1};
    float sky_intensity{1.0f};
    std::uint32_t width{1};
    std::uint32_t height{1};
    std::uint32_t frame_seed{0};
    float fog_density{0.018f};
    float fog_height_falloff{0.45f};
    std::uint32_t fog_enabled{1};
    std::uint32_t selected_entity_idx{0xFFFFFFFFu};
};
static_assert(sizeof(GpuRenderParams) == 64);

struct alignas(16) GpuGizmoOverlay {
    float cam_right[4]{};
    float cam_up[4]{};
    float cam_forward[4]{};
    float cam_origin[4]{};
    float pivot[4]{};
    std::uint32_t mode{0};
    std::uint32_t hovered_axis{0};
    std::uint32_t active_axis{0};
    std::uint32_t pad0{0};
};
static_assert(sizeof(GpuGizmoOverlay) == 96);

struct alignas(16) GpuPostParams {
    std::uint32_t width{1};
    std::uint32_t height{1};
    std::uint32_t debug_mode{0};
    std::uint32_t accumulated_frames{0};
    float bloom_intensity{0.22f};
    float bloom_threshold{1.6f};
    std::uint32_t denoise_enabled{1};
    std::uint32_t auto_exposure{0};
    std::uint32_t aerial_enabled{0};
    float aerial_strength{1.0f};
    float aerial_max_distance_m{32000.0f};
    std::uint32_t pad0{0};
};
static_assert(sizeof(GpuPostParams) == 48);

struct alignas(16) GpuAtmosphereParams {
    float sun_dir_intensity[4]{};
    float planet_atmo[4]{};
    float medium_scales[4]{};
    float cam_right[4]{};
    float cam_up[4]{};
    float cam_forward[4]{};
    std::uint32_t dims[4]{};
    std::uint32_t aerial_dims[4]{};
};
static_assert(sizeof(GpuAtmosphereParams) == 128);

constexpr std::uint32_t kAtmoTransWidth = 256;
constexpr std::uint32_t kAtmoTransHeight = 64;
constexpr std::uint32_t kAtmoSkyWidth = 256;
constexpr std::uint32_t kAtmoSkyHeight = 128;
constexpr std::uint32_t kAtmoAerialSize = 32;

Sage2PostSettings default_post_settings() noexcept {
    Sage2PostSettings p{};
    p.bloom_intensity = 0.22f;
    p.bloom_threshold = 1.6f;
    p.fog_density = 0.018f;
    p.fog_height_falloff = 0.45f;
    p.denoise_enabled = 1;
    p.auto_exposure = 0;
    p.fog_enabled = 1;
    p.reserved = 0;
    return p;
}

struct PresentPush {
    float exposure_ev{0.0f};
    std::uint32_t tonemap_mode{0};
    std::uint32_t debug_mode{0};
    std::uint32_t apply_srgb{0};
    float dither_strength{1.0f};
    std::uint32_t frame_index{0};
    std::uint32_t grade{0}; // 0 = untouched output
    std::uint32_t fx_stage{0}; // 0 = present, 1 = tonemap for the effects, 2 = composite their result, 3 = the same from encoded values
    float gain_sat[4]{1, 1, 1, 1};
    float lift_con[4]{0, 0, 0, 1};
    float cubes[8]{}; // share of each biome's colour cube
};
static_assert(sizeof(PresentPush) == 96);

struct OverlayPush {
    float viewport_width{1.0f};
    float viewport_height{1.0f};
    std::uint32_t apply_srgb{0};
    std::uint32_t pad0{0};
};
static_assert(sizeof(OverlayPush) == 16);

struct DynamicBuffer {
    VkBuffer buffer{};
    VmaAllocation allocation{};
    void* mapped{};
    VkDeviceSize capacity{};
};

void destroy_buffer(VmaAllocator allocator, DynamicBuffer& b) noexcept {
    if (b.buffer && allocator) vmaDestroyBuffer(allocator, b.buffer, b.allocation);
    b = {};
}

VkResult ensure_host_buffer(VmaAllocator allocator, DynamicBuffer& b, VkBufferUsageFlags usage,
                            VkDeviceSize required_bytes) {
    const VkDeviceSize size = std::max<VkDeviceSize>(required_bytes, 256);
    if (b.buffer && b.capacity >= size) return VK_SUCCESS;
    destroy_buffer(allocator, b);
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo out{};
    const VkResult res = vmaCreateBuffer(allocator, &info, &alloc, &b.buffer, &b.allocation, &out);
    if (res == VK_SUCCESS) {
        b.mapped = out.pMappedData;
        b.capacity = size;
    }
    return res;
}

std::uint64_t fnv1a_bytes(const void* data, std::size_t bytes, std::uint64_t seed = 14695981039346656037ULL) noexcept {
    const auto* p = static_cast<const std::uint8_t*>(data);
    std::uint64_t h = seed;
    for (std::size_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

Sage2RenderSettings default_render_settings() noexcept {
    Sage2RenderSettings s{};
    s.render_mode = SAGE2_RENDER_MODE_RASTER_PREVIEW;
    s.debug_mode = SAGE2_DEBUG_LIT;
    s.rays_per_pixel = 2;
    s.bounces_per_ray = 5;
    s.accumulate = 1;
    s.aabb_heatmap_cutoff = 160;
    s.tri_heatmap_cutoff = 48;
    s.tonemap_mode = SAGE2_TONEMAP_AGX;
    s.exposure_ev = 0.0f;
    s.sky_intensity = 1.0f;
    s.render_scale = 1.0f;
    s.reserved = 0;
    return s;
}

Sage2Camera default_camera() noexcept {
    Sage2Camera c{};
    c.position = {0.0f, 1.35f, 3.85f};
    c.fov_y_deg = 42.0f;
    c.yaw_deg = 0.0f;
    c.pitch_deg = -11.0f;
    c.near_plane = 0.05f;
    c.far_plane = 200.0f;
    c.focal_length_mm = 0.0f;
    c.aperture_fstop = 0.0f;
    c.focus_distance_m = 3.8f;
    c.reserved = 0;
    return c;
}

} // namespace

struct VulkanState {
    PFN_vkGetInstanceProcAddr get_proc{};
    VkInstance instance{};
    VolkInstanceTable i{};
    VolkDeviceTable d{};
    VkDebugUtilsMessengerEXT messenger{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    std::uint32_t family{};
    VkQueue compute_queue{};
    VkQueue transfer_queue{};
    std::uint32_t compute_family{UINT32_MAX};
    std::uint32_t transfer_family{UINT32_MAX};
    bool has_async_compute{};
    bool has_dedicated_transfer{};
    bool has_timestamps{};
    float timestamp_period_ns{1.0f};
    std::uint8_t pipeline_cache_uuid[16]{};
    VkQueryPool timestamp_pool{};
    VkPipelineCache pipeline_cache{};
    render::StagingRingBuffer staging_ring;
    render::DeferredDestructionQueue deferred_destroy;
    render::DeviceFaultState fault_state;
    render::RenderGraph render_graph{render::RenderGraphConfig{.max_passes = 256, .max_resources = 512, .max_uses = 16384}}; // room for effect chains
    render::ReshadeFx fx;
    bool fx_active{};                      // this frame runs effects
    VkDescriptorSet present_fx_set{};      // reads the effects' result
    render::VisBufPipeline visbuf;
    render::HybridLightingPipeline lighting;
    bool m7_hybrid_active{};
    world::World* world{};
    std::uint32_t mode_before_world{};
    world::WorldPos world_camera{};
    world::FieldBus* fields{};
    std::unique_ptr<render::WorldRenderer> world_renderer;
    render::WorldLook world_look{};
    bool device_features_first_instance{};
    bool world_drawn{}; // the last frame showed the streamed world
    void drop_world_renderer() noexcept {
        if (!world_renderer) return;
        (void)d.vkDeviceWaitIdle(device);
        if (world) world->set_sink(nullptr);
        world_renderer.reset();
        world_drawn = false;
    }
    bool has_vk_ray_query{};
    bool has_vk_accel_struct{};
    std::uint64_t submission_serial{0};
    std::uint64_t completed_serial{0};
    bool has_pending_timestamps{};
    float last_gpu_total_ms{0.0f};
    std::vector<Sage2GpuPassTiming> last_pass_timings;
    Sage2RenderGraphStats last_graph_stats{};
    std::string last_graph_json{"{}"};
    VmaAllocator allocator{};
    VkSurfaceKHR surface{}; // Borrowed from the host.
    VkSwapchainKHR chain{};
    VkFormat format{};
    VkExtent2D extent{};
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
    std::vector<VkSemaphore> ready;
    std::vector<bool> initialized;
    VkImage depth{};
    VmaAllocation depth_memory{};
    VkImageView depth_view{};
    bool depth_initialized{};
    VkBuffer readback{};
    VmaAllocation readback_memory{};
    void* mapped_readback{};
    VkCommandPool command_pool{};
    VkCommandBuffer command{};
    VkFence fence{};
    VkSemaphore acquired{};

    // M0.3 raster preview resources
    VkDescriptorSetLayout set_layout{};
    VkDescriptorPool descriptor_pool{};
    VkDescriptorSet descriptor_set{};
    VkPipelineLayout pipeline_layout{};
    VkSampler sampler{};
    VkFormat pipeline_format{};

    // M1 Look-Dev compute path tracer, post-process & present resources
    VkDescriptorSetLayout pt_set_layout{};
    VkDescriptorPool pt_descriptor_pool{};
    VkDescriptorSet pt_descriptor_set{};
    VkPipelineLayout pt_pipeline_layout{};
    VkPipeline pt_pipeline{};

    VkDescriptorSetLayout post_set_layout{};
    VkDescriptorPool post_descriptor_pool{};
    VkDescriptorSet post_descriptor_set{};
    VkPipelineLayout post_pipeline_layout{};
    VkPipeline post_pipeline{};

    VkDescriptorSetLayout present_set_layout{};
    VkDescriptorPool present_descriptor_pool{};
    VkDescriptorSet present_descriptor_set{};
    VkPipelineLayout present_pipeline_layout{};
    VkPipeline present_pipeline{}, present_deep_pipeline{}; // to the swapchain; to ReshadeFx::kDeepColor
    VkFormat present_pipeline_format{};

    // Hillaire EGSR 2020 physical atmosphere LUT compute pipelines & images
    VkDescriptorSetLayout atmo_trans_set_layout{};
    VkDescriptorSetLayout atmo_sky_set_layout{};
    VkDescriptorSetLayout atmo_aerial_set_layout{};
    VkDescriptorPool atmo_descriptor_pool{};
    VkDescriptorSet atmo_trans_set{};
    VkDescriptorSet atmo_sky_set{};
    VkDescriptorSet atmo_aerial_set{};
    VkPipelineLayout atmo_trans_pipeline_layout{};
    VkPipelineLayout atmo_sky_pipeline_layout{};
    VkPipelineLayout atmo_aerial_pipeline_layout{};
    VkPipeline atmo_trans_pipeline{};
    VkPipeline atmo_sky_pipeline{};
    VkPipeline atmo_aerial_pipeline{};
    VkImage atmo_trans_image{};
    VmaAllocation atmo_trans_memory{};
    VkImageView atmo_trans_view{};
    VkImage atmo_sky_image{};
    VmaAllocation atmo_sky_memory{};
    VkImageView atmo_sky_view{};
    VkImage atmo_aerial_image{};
    VkImage cube_image{}; // colour cubes of the biomes, stacked along z
    VmaAllocation cube_memory{};
    VkImageView cube_view{};
    std::uint32_t cube_revision{}; // World::grade_revision() of its content
    const world::World* cube_world{};
    VmaAllocation atmo_aerial_memory{};
    VkImageView atmo_aerial_view{};
    VkSampler atmo_clamp_sampler{};
    DynamicBuffer atmo_ubo{};
    bool atmo_luts_ready{};
    std::uint64_t last_atmo_hash{0};
    std::uint64_t last_aerial_hash{0};

    // Instanced 2D SDF Overlay & GPU Vector Text resources
    VkDescriptorSetLayout overlay_set_layout{};
    VkDescriptorPool overlay_descriptor_pool{};
    VkDescriptorSet overlay_descriptor_set{};
    VkPipelineLayout overlay_pipeline_layout{};
    VkPipeline overlay_sdf_pipeline{};
    VkPipeline overlay_text_pipeline{};
    DynamicBuffer overlay_shapes_ssbo{};
    DynamicBuffer overlay_glyphs_ssbo{};
    DynamicBuffer overlay_curves_ssbo{};
    std::vector<Sage2OverlayShape> overlay_shapes;
    std::vector<render::GpuGlyphInstance> overlay_glyphs;
    std::vector<render::GpuQuadBezier> overlay_curves;
    std::uint64_t overlay_curves_revision{0};
    std::uint64_t synced_overlay_curves_revision{UINT64_MAX};

    VkSampler skybox_sampler{};
    VkSampler accum_sampler{};
    VkSampler material_sampler{};
    bool rgba32f_linear_filter{}, rgba32f_blend{};

    VkImage accum_image{};
    VmaAllocation accum_memory{};
    VkImageView accum_view{};
    VkImage gbuf_image{};
    VmaAllocation gbuf_memory{};
    VkImageView gbuf_view{};
    VkImage post_image{};
    VmaAllocation post_memory{};
    VkImageView post_view{};
    VkExtent2D accum_extent{};
    bool accum_initialized{};
    bool gbuf_initialized{};
    bool post_initialized{};

    struct MaterialTexSlot {
        VkImage image{};
        VmaAllocation memory{};
        VkImageView view{};
        std::uint32_t width{},height{};
        std::vector<std::uint8_t> alpha; // retained only for nonopaque picking
    };
    std::vector<MaterialTexSlot> material_textures;
    std::uint32_t material_texture_limit{32};

    VkImage skybox_image{};
    VmaAllocation skybox_memory{};
    VkImageView skybox_view{};
    std::uint32_t skybox_width{};
    std::uint32_t skybox_height{};

    DynamicBuffer camera_ubo{};
    DynamicBuffer render_ubo{};
    DynamicBuffer post_ubo{};
    DynamicBuffer gizmo_ubo{};
    DynamicBuffer entities_ssbo{};
    DynamicBuffer transforms_ssbo{};
    DynamicBuffer materials_ssbo{};
    DynamicBuffer triangles_ssbo{};
    DynamicBuffer nodes_ssbo{};
    DynamicBuffer indices_ssbo{};

    // Cached SPIR-V for rebuilding present pipeline on swapchain format change
    std::vector<std::uint32_t> pt_spv;
    std::vector<std::uint32_t> post_spv;
    std::vector<std::uint32_t> pv_spv;
    std::vector<std::uint32_t> pf_spv;
    std::vector<std::uint32_t> atmo_trans_spv;
    std::vector<std::uint32_t> atmo_sky_spv;
    std::vector<std::uint32_t> atmo_aerial_spv;
    std::vector<std::uint32_t> ov_sdf_v_spv;
    std::vector<std::uint32_t> ov_sdf_f_spv;
    std::vector<std::uint32_t> ov_txt_v_spv;
    std::vector<std::uint32_t> ov_txt_f_spv;

    // Look-Dev runtime state
    Sage2RenderSettings render_settings{default_render_settings()};
    Sage2PostSettings post_settings{default_post_settings()};
    Sage2AtmosphereSettings atmosphere_settings{render::default_atmosphere_settings()};
    Sage2Camera camera{default_camera()};
    Sage2ViewportOverlay viewport_overlay{SAGE2_INVALID_ENTITY, SAGE2_GIZMO_MODE_NONE, SAGE2_GIZMO_AXIS_NONE, SAGE2_GIZMO_AXIS_NONE, 1u, 1.0f, 0u};
    Sage2LookDevStats lookdev_stats{};
    std::uint64_t geometry_revision{1};
    std::uint64_t synced_geometry_revision{0};
    std::uint64_t last_scene_hash{0};
    std::uint32_t frame_seed{1};
    bool lookdev_ready{};

    bool dirty{}, lost{};
    std::vector<std::uint8_t> pixels;
    std::vector<Sage2AssetHandle> owned_assets;
    std::vector<Sage2Entity> owned_entities;
    Sage2AssetHandle mesh_handle{}, texture_handle{}, shader_handle{};
    Sage2GraphicsInfo stats{SAGE2_GRAPHICS_ABI_VERSION, sizeof(Sage2GraphicsInfo)};
    std::atomic<std::uint64_t> errors{}, warnings{};
    mutable std::mutex diagnostic_mutex;
    std::string diagnostic;

    std::unexpected<Sage2Result> fail(const char* operation, VkResult result = VK_ERROR_INITIALIZATION_FAILED,
                                      Sage2Result status = SAGE2_GRAPHICS_ERROR) {
        char text[512];
        std::snprintf(text, sizeof(text), "%s (VkResult %d)", operation, int(result));
        { const std::lock_guard lock{diagnostic_mutex}; diagnostic = text; }
        return std::unexpected(status);
    }
    void set_diagnostic(std::string msg) {
        const std::lock_guard lock{diagnostic_mutex};
        diagnostic = std::move(msg);
    }

    ~VulkanState() {
        if (device) {
            (void)d.vkDeviceWaitIdle(device);
            fx.destroy_gpu();
            drop_world_renderer();
            lighting.destroy_gpu();
            visbuf.destroy_gpu();
            destroy_buffer(allocator, camera_ubo);
            destroy_buffer(allocator, render_ubo);
            destroy_buffer(allocator, post_ubo);
            destroy_buffer(allocator, gizmo_ubo);
            destroy_buffer(allocator, atmo_ubo);
            destroy_buffer(allocator, overlay_shapes_ssbo);
            destroy_buffer(allocator, overlay_glyphs_ssbo);
            destroy_buffer(allocator, overlay_curves_ssbo);
            destroy_buffer(allocator, entities_ssbo);
            destroy_buffer(allocator, transforms_ssbo);
            destroy_buffer(allocator, materials_ssbo);
            destroy_buffer(allocator, triangles_ssbo);
            destroy_buffer(allocator, nodes_ssbo);
            destroy_buffer(allocator, indices_ssbo);
            for (auto& slot : material_textures) {
                if (slot.view) d.vkDestroyImageView(device, slot.view, nullptr);
                if (slot.image) vmaDestroyImage(allocator, slot.image, slot.memory);
            }
            if (accum_view) d.vkDestroyImageView(device, accum_view, nullptr);
            if (accum_image) vmaDestroyImage(allocator, accum_image, accum_memory);
            if (gbuf_view) d.vkDestroyImageView(device, gbuf_view, nullptr);
            if (gbuf_image) vmaDestroyImage(allocator, gbuf_image, gbuf_memory);
            if (post_view) d.vkDestroyImageView(device, post_view, nullptr);
            if (post_image) vmaDestroyImage(allocator, post_image, post_memory);
            if (skybox_view) d.vkDestroyImageView(device, skybox_view, nullptr);
            if (skybox_image) vmaDestroyImage(allocator, skybox_image, skybox_memory);
            if (atmo_trans_view) d.vkDestroyImageView(device, atmo_trans_view, nullptr);
            if (atmo_trans_image) vmaDestroyImage(allocator, atmo_trans_image, atmo_trans_memory);
            if (atmo_sky_view) d.vkDestroyImageView(device, atmo_sky_view, nullptr);
            if (atmo_sky_image) vmaDestroyImage(allocator, atmo_sky_image, atmo_sky_memory);
            if (atmo_aerial_view) d.vkDestroyImageView(device, atmo_aerial_view, nullptr);
            if (atmo_aerial_image) vmaDestroyImage(allocator, atmo_aerial_image, atmo_aerial_memory);
            if (cube_view) d.vkDestroyImageView(device, cube_view, nullptr);
            if (cube_image) vmaDestroyImage(allocator, cube_image, cube_memory);
            cube_view = {}; cube_image = {};
            if (atmo_trans_pipeline) d.vkDestroyPipeline(device, atmo_trans_pipeline, nullptr);
            if (atmo_sky_pipeline) d.vkDestroyPipeline(device, atmo_sky_pipeline, nullptr);
            if (atmo_aerial_pipeline) d.vkDestroyPipeline(device, atmo_aerial_pipeline, nullptr);
            if (atmo_trans_pipeline_layout) d.vkDestroyPipelineLayout(device, atmo_trans_pipeline_layout, nullptr);
            if (atmo_sky_pipeline_layout) d.vkDestroyPipelineLayout(device, atmo_sky_pipeline_layout, nullptr);
            if (atmo_aerial_pipeline_layout) d.vkDestroyPipelineLayout(device, atmo_aerial_pipeline_layout, nullptr);
            if (atmo_descriptor_pool) d.vkDestroyDescriptorPool(device, atmo_descriptor_pool, nullptr);
            if (atmo_trans_set_layout) d.vkDestroyDescriptorSetLayout(device, atmo_trans_set_layout, nullptr);
            if (atmo_sky_set_layout) d.vkDestroyDescriptorSetLayout(device, atmo_sky_set_layout, nullptr);
            if (atmo_aerial_set_layout) d.vkDestroyDescriptorSetLayout(device, atmo_aerial_set_layout, nullptr);
            if (atmo_clamp_sampler) d.vkDestroySampler(device, atmo_clamp_sampler, nullptr);
            if (overlay_sdf_pipeline) d.vkDestroyPipeline(device, overlay_sdf_pipeline, nullptr);
            if (overlay_text_pipeline) d.vkDestroyPipeline(device, overlay_text_pipeline, nullptr);
            if (overlay_pipeline_layout) d.vkDestroyPipelineLayout(device, overlay_pipeline_layout, nullptr);
            if (overlay_descriptor_pool) d.vkDestroyDescriptorPool(device, overlay_descriptor_pool, nullptr);
            if (overlay_set_layout) d.vkDestroyDescriptorSetLayout(device, overlay_set_layout, nullptr);
            if (pt_pipeline) d.vkDestroyPipeline(device, pt_pipeline, nullptr);
            if (pt_pipeline_layout) d.vkDestroyPipelineLayout(device, pt_pipeline_layout, nullptr);
            if (pt_descriptor_pool) d.vkDestroyDescriptorPool(device, pt_descriptor_pool, nullptr);
            if (pt_set_layout) d.vkDestroyDescriptorSetLayout(device, pt_set_layout, nullptr);
            if (post_pipeline) d.vkDestroyPipeline(device, post_pipeline, nullptr);
            if (post_pipeline_layout) d.vkDestroyPipelineLayout(device, post_pipeline_layout, nullptr);
            if (post_descriptor_pool) d.vkDestroyDescriptorPool(device, post_descriptor_pool, nullptr);
            if (post_set_layout) d.vkDestroyDescriptorSetLayout(device, post_set_layout, nullptr);
            if (present_pipeline) d.vkDestroyPipeline(device, present_pipeline, nullptr);
            if (present_deep_pipeline) d.vkDestroyPipeline(device, present_deep_pipeline, nullptr);
            if (present_pipeline_layout) d.vkDestroyPipelineLayout(device, present_pipeline_layout, nullptr);
            if (present_descriptor_pool) d.vkDestroyDescriptorPool(device, present_descriptor_pool, nullptr);
            if (present_set_layout) d.vkDestroyDescriptorSetLayout(device, present_set_layout, nullptr);
            if (skybox_sampler) d.vkDestroySampler(device, skybox_sampler, nullptr);
            if (accum_sampler) d.vkDestroySampler(device, accum_sampler, nullptr);
            if (material_sampler) d.vkDestroySampler(device, material_sampler, nullptr);

            if (sampler) d.vkDestroySampler(device, sampler, nullptr);
            if (pipeline_layout) d.vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
            if (descriptor_pool) d.vkDestroyDescriptorPool(device, descriptor_pool, nullptr);
            if (set_layout) d.vkDestroyDescriptorSetLayout(device, set_layout, nullptr);
            if (acquired) d.vkDestroySemaphore(device, acquired, nullptr);
            if (fence) d.vkDestroyFence(device, fence, nullptr);
            if (command_pool) d.vkDestroyCommandPool(device, command_pool, nullptr);
            render_graph.detach_vulkan();
            deferred_destroy.flush_all();
            staging_ring.shutdown();
            if (timestamp_pool) d.vkDestroyQueryPool(device, timestamp_pool, nullptr);
            if (pipeline_cache) d.vkDestroyPipelineCache(device, pipeline_cache, nullptr);
            if (allocator) vmaDestroyAllocator(allocator);
            d.vkDestroyDevice(device, nullptr);
        }
        if (messenger) i.vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
        if (instance) i.vkDestroyInstance(instance, nullptr);
    }
};

struct GpuMesh {
    std::shared_ptr<VulkanState> state;
    VkBuffer buffer{};
    VmaAllocation memory{};
    render::BvhMesh bvh;
    std::uint32_t packed_root_tri{};
    std::uint32_t packed_tri_count{};
    std::uint32_t packed_root_node{};
    std::uint32_t packed_node_count{};
    ~GpuMesh() { if (buffer && state && state->allocator) vmaDestroyBuffer(state->allocator, buffer, memory); }
};

struct GpuTexture {
    std::shared_ptr<VulkanState> state;
    VkImage image{};
    VmaAllocation memory{};
    VkImageView view{};
    std::uint32_t descriptor_index{};
    ~GpuTexture() {
        if (view && state && state->device) state->d.vkDestroyImageView(state->device, view, nullptr);
        if (image && state && state->allocator) vmaDestroyImage(state->allocator, image, memory);
    }
};

struct GpuMaterial {
    Sage2AssetHandle texture{};
    Sage2AssetHandle shader{};
    std::array<float, 4> tint{1, 1, 1, 1};
    Sage2MaterialParams pbr{
        {0.82f, 0.82f, 0.82f, 1.0f},
        {0.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, 0.0f},
        0.0f,
        0.45f,
        1.5f,
        SAGE2_MAT_FLAG_DEFAULT
    };
    std::uint32_t base_color_tex{kNoTex};
    std::uint32_t mr_tex{kNoTex};
    std::uint32_t normal_tex{kNoTex};
    std::uint32_t emissive_tex{kNoTex}, occlusion_tex{kNoTex}, transmission_tex{kNoTex}, alpha_mode{};
    float alpha_cutoff{0.5f}, normal_scale{1.0f}, occlusion_strength{1.0f}, transmission{};
    std::uint32_t double_sided{1};
};

struct GpuShader {
    std::shared_ptr<VulkanState> state;
    VkPipeline pipeline{};
    ~GpuShader() { if (pipeline && state && state->device) state->d.vkDestroyPipeline(state->device, pipeline, nullptr); }
};

namespace {
VKAPI_ATTR VkBool32 VKAPI_CALL validation(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* message, void* user) {
    if (!(severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) && render::only_dropped_portability(message->pMessage)) return VK_FALSE;
    auto& s = *static_cast<VulkanState*>(user);
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) ++s.errors;
    else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) ++s.warnings;
    if (severity & (VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)) {
        std::fprintf(stderr, "[Vulkan validation] %s\n", message->pMessage);
        const std::lock_guard lock{s.diagnostic_mutex};
        s.diagnostic = message->pMessage;
    }
    return VK_FALSE;
}
bool has(const std::vector<VkExtensionProperties>& values, const char* name) {
    return std::any_of(values.begin(), values.end(), [&](const auto& value) { return std::strcmp(value.extensionName, name) == 0; });
}
VkImageMemoryBarrier2 image_barrier(VkImage image, VkImageAspectFlags aspect, VkImageLayout old_layout,
    VkImageLayout new_layout, VkPipelineStageFlags2 src, VkAccessFlags2 src_access,
    VkPipelineStageFlags2 dst, VkAccessFlags2 dst_access) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = src; b.srcAccessMask = src_access; b.dstStageMask = dst; b.dstAccessMask = dst_access;
    b.oldLayout = old_layout; b.newLayout = new_layout; b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image; b.subresourceRange = {aspect, 0, 1, 0, 1}; return b;
}
void barriers(VulkanState& s, std::span<const VkImageMemoryBarrier2> images) {
    if (images.empty()) return;
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.imageMemoryBarrierCount = static_cast<std::uint32_t>(images.size());
    dependency.pImageMemoryBarriers = images.data();
    s.d.vkCmdPipelineBarrier2(s.command, &dependency);
}

std::expected<std::vector<std::uint32_t>, std::string> compile_slang_stage(
    const std::filesystem::path& source, const char* entry, const char* stage) {
#if !defined(SAGE2_SHADER_COMPILER) || !defined(SAGE2_SPIRV_VAL)
    (void)source; (void)entry; (void)stage;
    return std::unexpected("Shader compiler paths not configured");
#else
    const auto tmp_dir = std::filesystem::temp_directory_path();
    const auto stamp = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto spv_path = tmp_dir / ("sage2_reload_" + std::string{stage} + "_" + std::to_string(stamp) + ".spv");
    const auto log_path = tmp_dir / ("sage2_reload_" + std::string{stage} + "_" + std::to_string(stamp) + ".log");

    auto quote = [](const std::string& v) { return "\"" + v + "\""; };
    const std::string compile_cmd =
        quote(SAGE2_SHADER_COMPILER) + " " + quote(source.string()) +
        " -target spirv -profile spirv_1_5 -entry " + entry +
        " -stage " + stage + " -fvk-use-entrypoint-name -o " + quote(spv_path.string()) +
        " > " + quote(log_path.string()) + " 2>&1";
    const int rc = std::system(compile_cmd.c_str());
    if (rc != 0) {
        std::ifstream logf{log_path};
        std::string err((std::istreambuf_iterator<char>(logf)), std::istreambuf_iterator<char>());
        std::error_code ec;
        std::filesystem::remove(spv_path, ec);
        std::filesystem::remove(log_path, ec);
        return std::unexpected("Shader compile failed (" + std::string{stage} + "): " +
                               (err.empty() ? "exit " + std::to_string(rc) : err.substr(0, 320)));
    }

    const std::string val_cmd =
        quote(SAGE2_SPIRV_VAL) + " --target-env vulkan1.3 " + quote(spv_path.string()) +
        " > " + quote(log_path.string()) + " 2>&1";
    const int vrc = std::system(val_cmd.c_str());
    if (vrc != 0) {
        std::ifstream logf{log_path};
        std::string err((std::istreambuf_iterator<char>(logf)), std::istreambuf_iterator<char>());
        std::error_code ec;
        std::filesystem::remove(spv_path, ec);
        std::filesystem::remove(log_path, ec);
        return std::unexpected("SPIR-V validation failed (" + std::string{stage} + "): " +
                               (err.empty() ? "exit " + std::to_string(vrc) : err.substr(0, 320)));
    }

    std::ifstream spvf{spv_path, std::ios::binary | std::ios::ate};
    const auto sz = spvf.tellg();
    std::vector<std::uint32_t> words;
    if (sz > 0 && (sz % 4) == 0) {
        words.resize(static_cast<std::size_t>(sz) / 4u);
        spvf.seekg(0);
        spvf.read(reinterpret_cast<char*>(words.data()), sz);
    }
    std::error_code ec;
    std::filesystem::remove(spv_path, ec);
    std::filesystem::remove(log_path, ec);
    if (words.empty() || words[0] != 0x07230203u) {
        return std::unexpected("Invalid SPIR-V output for " + std::string{stage});
    }
    return words;
#endif
}

} // namespace

#define VK_TRY(call) do { const auto result_ = (call); if (result_ != VK_SUCCESS) return s.fail(#call, result_); } while (0)

constexpr std::uint32_t kColorCubes = 5, kCubeEdge = render::ColorLut::kSize;
// Fills the colour cubes and waits for it. The device must be idle, and s.command free.
static Result<void> upload_color_cubes(VulkanState& s, std::span<const std::uint64_t> texels) {
    if (!s.cube_image) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_3D; ci.format = VK_FORMAT_R16G16B16A16_SFLOAT; ci.extent = {kCubeEdge, kCubeEdge, kCubeEdge * kColorCubes};
        ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo alloc{}; alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        VK_TRY(vmaCreateImage(s.allocator, &ci, &alloc, &s.cube_image, &s.cube_memory, nullptr));
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = s.cube_image; view.viewType = VK_IMAGE_VIEW_TYPE_3D; view.format = ci.format;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_TRY(s.d.vkCreateImageView(s.device, &view, nullptr, &s.cube_view));
        const VkDescriptorImageInfo info{VK_NULL_HANDLE, s.cube_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        std::array<VkWriteDescriptorSet, 2> writes{};
        for (auto& w : writes) { w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w.dstBinding = 3; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; w.pImageInfo = &info; }
        writes[0].dstSet = s.present_descriptor_set; writes[1].dstSet = s.present_fx_set;
        s.d.vkUpdateDescriptorSets(s.device, 2, writes.data(), 0, nullptr);
    }
    DynamicBuffer staging{};
    VK_TRY(ensure_host_buffer(s.allocator, staging, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, texels.size_bytes()));
    std::memcpy(staging.mapped, texels.data(), texels.size_bytes());
    const auto record = [&]() -> Result<void> {
        VK_TRY(vmaFlushAllocation(s.allocator, staging.allocation, 0, VK_WHOLE_SIZE));
        VK_TRY(s.d.vkResetCommandBuffer(s.command, 0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK_TRY(s.d.vkBeginCommandBuffer(s.command, &begin));
        auto b = image_barrier(s.cube_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        barriers(s, {&b, 1});
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {kCubeEdge, kCubeEdge, kCubeEdge * kColorCubes};
        s.d.vkCmdCopyBufferToImage(s.command, staging.buffer, s.cube_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        b = image_barrier(s.cube_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        barriers(s, {&b, 1});
        VK_TRY(s.d.vkEndCommandBuffer(s.command));
        VkCommandBufferSubmitInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}; cmd.commandBuffer = s.command;
        VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2}; submit.commandBufferInfoCount = 1; submit.pCommandBufferInfos = &cmd;
        VK_TRY(s.d.vkQueueSubmit2(s.queue, 1, &submit, VK_NULL_HANDLE));
        VK_TRY(s.d.vkQueueWaitIdle(s.queue));
        return {};
    };
    const auto done = record();
    destroy_buffer(s.allocator, staging);
    return done;
}

Renderer::Renderer() : state_{std::make_shared<VulkanState>()} {
    state_->pt_spv.assign(std::begin(pathtrace_compute), std::end(pathtrace_compute));
    state_->post_spv.assign(std::begin(postprocess_compute), std::end(postprocess_compute));
    state_->pv_spv.assign(std::begin(present_vertex), std::end(present_vertex));
    state_->pf_spv.assign(std::begin(present_fragment), std::end(present_fragment));
    state_->atmo_trans_spv.assign(std::begin(atmo_transmittance_compute), std::end(atmo_transmittance_compute));
    state_->atmo_sky_spv.assign(std::begin(atmo_sky_compute), std::end(atmo_sky_compute));
    state_->atmo_aerial_spv.assign(std::begin(atmo_aerial_compute), std::end(atmo_aerial_compute));
    state_->ov_sdf_v_spv.assign(std::begin(overlay_sdf_vertex), std::end(overlay_sdf_vertex));
    state_->ov_sdf_f_spv.assign(std::begin(overlay_sdf_fragment), std::end(overlay_sdf_fragment));
    state_->ov_txt_v_spv.assign(std::begin(overlay_text_vertex), std::end(overlay_text_vertex));
    state_->ov_txt_f_spv.assign(std::begin(overlay_text_fragment), std::end(overlay_text_fragment));
}
Renderer::~Renderer() { (void)idle(); clear_swapchain(); }

Result<void> Renderer::initialize(const Sage2GraphicsConfig& config) {
    auto& s = *state_;
    s.get_proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(static_cast<std::uintptr_t>(config.get_instance_proc_addr));
    const std::lock_guard loading{loader_mutex};
    volkInitializeCustom(s.get_proc);
    std::uint32_t version = VK_API_VERSION_1_0;
    if (vkEnumerateInstanceVersion) VK_TRY(vkEnumerateInstanceVersion(&version));
    if (version < VK_API_VERSION_1_3) return s.fail("Vulkan loader 1.3+ required", VK_ERROR_INCOMPATIBLE_DRIVER, SAGE2_GRAPHICS_UNSUPPORTED);
    std::uint32_t count{};
    VK_TRY(vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr));
    std::vector<VkExtensionProperties> extensions(count);
    VK_TRY(vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data()));
    std::vector<std::string> names;
    for (std::uint32_t n = 0; n < config.extension_count; ++n) {
        const auto& value = config.extensions[n];
        if (!value.data || !value.len || value.len > 255 || value.reserved) return s.fail("Invalid extension slice", VK_ERROR_EXTENSION_NOT_PRESENT, SAGE2_ERROR_ARGUMENT);
        std::string name{value.data, value.len};
        if (name.find('\0') != std::string::npos || !has(extensions, name.c_str()))
            return s.fail("Host-required Vulkan extension unavailable", VK_ERROR_EXTENSION_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
        if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(std::move(name));
    }
    const auto add = [&](const char* name) { if (std::find(names.begin(), names.end(), name) == names.end()) names.emplace_back(name); };
    if (has(extensions, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        add(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME); s.stats.portability_enumeration = 1;
    }
    const char* layer = "VK_LAYER_KHRONOS_validation";
    VkValidationFeatureEnableEXT sync = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
    features.enabledValidationFeatureCount = 1; features.pEnabledValidationFeatures = &sync;
    VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    debug.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debug.pfnUserCallback = validation; debug.pUserData = &s;
    if (config.enable_validation) {
        VK_TRY(vkEnumerateInstanceLayerProperties(&count, nullptr));
        std::vector<VkLayerProperties> layers(count); VK_TRY(vkEnumerateInstanceLayerProperties(&count, layers.data()));
        if (std::none_of(layers.begin(), layers.end(), [&](const auto& l) { return std::strcmp(l.layerName, layer) == 0; }) ||
            !has(extensions, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) return s.fail("Validation layer/debug utils required", VK_ERROR_LAYER_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
        VK_TRY(vkEnumerateInstanceExtensionProperties(layer, &count, nullptr));
        std::vector<VkExtensionProperties> layer_extensions(count);
        VK_TRY(vkEnumerateInstanceExtensionProperties(layer, &count, layer_extensions.data()));
        if (!has(layer_extensions, VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME)) return s.fail("Synchronization validation extension required", VK_ERROR_EXTENSION_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
        add(VK_EXT_DEBUG_UTILS_EXTENSION_NAME); add(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
        debug.pNext = &features; s.stats.validation_enabled = s.stats.sync_validation = 1;
    }
    std::vector<const char*> name_ptrs; for (const auto& n : names) name_ptrs.push_back(n.c_str());
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "SAGE2"; app.applicationVersion = 1; app.pEngineName = "SAGE2"; app.engineVersion = 1; app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo create{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    create.pApplicationInfo = &app; create.enabledExtensionCount = static_cast<std::uint32_t>(name_ptrs.size()); create.ppEnabledExtensionNames = name_ptrs.data();
    create.flags = s.stats.portability_enumeration ? VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR : 0;
    if (config.enable_validation) { create.enabledLayerCount = 1; create.ppEnabledLayerNames = &layer; create.pNext = &debug; }
    VK_TRY(vkCreateInstance(&create, nullptr, &s.instance));
    volkLoadInstance(s.instance); volkLoadInstanceTable(&s.i, s.instance);
    if (config.enable_validation) { debug.pNext = nullptr; VK_TRY(s.i.vkCreateDebugUtilsMessengerEXT(s.instance, &debug, nullptr, &s.messenger)); }
    VK_TRY(s.i.vkEnumeratePhysicalDevices(s.instance, &count, nullptr));
    std::vector<VkPhysicalDevice> devices(count); VK_TRY(s.i.vkEnumeratePhysicalDevices(s.instance, &count, devices.data()));
    for (auto physical : devices) {
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES}; f12.pNext = &f13;
        VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES}; f11.pNext = &f12;
        VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2}; f.pNext = &f11;
        s.i.vkGetPhysicalDeviceFeatures2(physical, &f);
        VkPhysicalDeviceProperties properties{}; s.i.vkGetPhysicalDeviceProperties(physical, &properties);
        if (properties.apiVersion < VK_API_VERSION_1_3 || !f13.dynamicRendering || !f13.synchronization2 || !f11.shaderDrawParameters ||
            !f12.runtimeDescriptorArray || !f12.descriptorBindingPartiallyBound || !f12.shaderSampledImageArrayNonUniformIndexing ||
            !f.features.shaderSampledImageArrayDynamicIndexing || properties.limits.maxPerStageDescriptorSampledImages < texture_capacity) continue;
        VK_TRY(s.i.vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr));
        std::vector<VkExtensionProperties> device_extensions(count);
        VK_TRY(s.i.vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, device_extensions.data()));
        if (!has(device_extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;
        s.physical = physical;
        s.stats.api_version = properties.apiVersion; s.stats.driver_version = properties.driverVersion;
        s.stats.vendor_id = properties.vendorID; s.stats.device_id = properties.deviceID;
        s.stats.max_sampled_images = properties.limits.maxPerStageDescriptorSampledImages;
        s.stats.dynamic_rendering = s.stats.synchronization2 = s.stats.runtime_descriptor_array = 1;
        s.stats.partially_bound = s.stats.nonuniform_sampled_images = 1;
        s.stats.portability_subset = has(device_extensions, "VK_KHR_portability_subset");
        s.timestamp_period_ns = properties.limits.timestampPeriod > 0.0f ? properties.limits.timestampPeriod : 1.0f;
        std::memcpy(s.pipeline_cache_uuid, properties.pipelineCacheUUID, sizeof(s.pipeline_cache_uuid));
        if (has(device_extensions, VK_EXT_DEVICE_FAULT_EXTENSION_NAME)) {
            VkPhysicalDeviceFaultFeaturesEXT fault_feat{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT};
            VkPhysicalDeviceFeatures2 f_probe{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            f_probe.pNext = &fault_feat;
            s.i.vkGetPhysicalDeviceFeatures2(physical, &f_probe);
            s.fault_state.supported = (fault_feat.deviceFault == VK_TRUE);
        }
        s.material_texture_limit=std::min({4096u,properties.limits.maxPerStageDescriptorSampledImages-1u,
            properties.limits.maxDescriptorSetSampledImages-1u,
            properties.limits.maxPerStageResources>32u ? properties.limits.maxPerStageResources-32u : 1u});
        s.has_vk_ray_query = has(device_extensions, "VK_KHR_ray_query");
        s.has_vk_accel_struct = has(device_extensions, "VK_KHR_acceleration_structure");
        s.lighting.set_hw_rt_caps(s.has_vk_ray_query, s.has_vk_accel_struct);
        std::snprintf(s.stats.device_name, sizeof(s.stats.device_name), "%s", properties.deviceName);
        return {};
    }
    return s.fail("Device requires Vulkan 1.3, dynamic rendering, Sync2, partially bound runtime sampled-image arrays and nonuniform indexing", VK_ERROR_FEATURE_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
}

Result<void> Renderer::device() {
    auto& s = *state_;
    std::uint32_t count{}; s.i.vkGetPhysicalDeviceQueueFamilyProperties(s.physical, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count); s.i.vkGetPhysicalDeviceQueueFamilyProperties(s.physical, &count, families.data());
    bool found = false;
    for (std::uint32_t n = 0; n < count; ++n) {
        VkBool32 present{}; VK_TRY(s.i.vkGetPhysicalDeviceSurfaceSupportKHR(s.physical, n, s.surface, &present));
        if (present && (families[n].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (families[n].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
            s.family = n; found = true; break;
        }
    }
    if (!found) return s.fail("A combined graphics/compute/present queue is required", VK_ERROR_FEATURE_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
    // Probe capability-gated dedicated Async Compute and DMA Transfer queue families.
    s.compute_family = s.family;
    s.transfer_family = s.family;
    s.has_async_compute = false;
    s.has_dedicated_transfer = false;
    for (std::uint32_t n = 0; n < count; ++n) {
        if (n == s.family || families[n].queueCount == 0) continue;
        const VkQueueFlags qf = families[n].queueFlags;
        if (!s.has_async_compute && (qf & VK_QUEUE_COMPUTE_BIT) && !(qf & VK_QUEUE_GRAPHICS_BIT)) {
            s.compute_family = n;
            s.has_async_compute = true;
        }
        if (!s.has_dedicated_transfer && (qf & VK_QUEUE_TRANSFER_BIT) &&
            !(qf & VK_QUEUE_GRAPHICS_BIT) && !(qf & VK_QUEUE_COMPUTE_BIT)) {
            s.transfer_family = n;
            s.has_dedicated_transfer = true;
        }
    }
    s.has_timestamps = (families[s.family].timestampValidBits > 0u);

    VkFormatProperties depth_properties{}; s.i.vkGetPhysicalDeviceFormatProperties(s.physical, VK_FORMAT_D32_SFLOAT, &depth_properties);
    if (!(depth_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT))
        return s.fail("D32 depth attachment required", VK_ERROR_FORMAT_NOT_SUPPORTED, SAGE2_GRAPHICS_UNSUPPORTED);

    VkFormatProperties hdr_props{}; s.i.vkGetPhysicalDeviceFormatProperties(s.physical, VK_FORMAT_R32G32B32A32_SFLOAT, &hdr_props);
    s.rgba32f_blend = (hdr_props.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) != 0;
    s.rgba32f_linear_filter = (hdr_props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;

    const float priority = 1.0f;
    std::vector<VkDeviceQueueCreateInfo> queue_cis;
    auto push_qci = [&](std::uint32_t fam) {
        for (const auto& existing : queue_cis) if (existing.queueFamilyIndex == fam) return;
        VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        q.queueFamilyIndex = fam; q.queueCount = 1; q.pQueuePriorities = &priority;
        queue_cis.push_back(q);
    };
    push_qci(s.family);
    if (s.has_async_compute) push_qci(s.compute_family);
    if (s.has_dedicated_transfer) push_qci(s.transfer_family);

    VkPhysicalDeviceFaultFeaturesEXT f_fault{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT};
    f_fault.deviceFault = VK_TRUE;
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES}; f13.dynamicRendering = f13.synchronization2 = VK_TRUE;
    if (s.fault_state.supported) f13.pNext = &f_fault;
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES}; f12.pNext = &f13;
    f12.runtimeDescriptorArray = f12.descriptorBindingPartiallyBound = f12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES}; f11.pNext = &f12;
    f11.shaderDrawParameters = VK_TRUE;
    VkPhysicalDeviceFeatures available{}; s.i.vkGetPhysicalDeviceFeatures(s.physical, &available);
    VkPhysicalDeviceFeatures core{}; core.shaderSampledImageArrayDynamicIndexing = VK_TRUE;
    core.drawIndirectFirstInstance = available.drawIndirectFirstInstance; // second raster pass and shadow cascades
    s.device_features_first_instance = available.drawIndirectFirstInstance == VK_TRUE;
    // ReShade effects choose their own blending, sampling and storage formats
    core.independentBlend = available.independentBlend; core.samplerAnisotropy = available.samplerAnisotropy;
    core.shaderImageGatherExtended = available.shaderImageGatherExtended;
    core.shaderStorageImageExtendedFormats = available.shaderStorageImageExtendedFormats;
    core.shaderStorageImageReadWithoutFormat = available.shaderStorageImageReadWithoutFormat;
    core.shaderStorageImageWriteWithoutFormat = available.shaderStorageImageWriteWithoutFormat;
    std::vector<const char*> extensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    if (s.stats.portability_subset) extensions.push_back("VK_KHR_portability_subset");
    if (s.fault_state.supported) extensions.push_back(VK_EXT_DEVICE_FAULT_EXTENSION_NAME);
    VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; create.pNext = &f11; create.pEnabledFeatures = &core;
    create.queueCreateInfoCount = static_cast<std::uint32_t>(queue_cis.size()); create.pQueueCreateInfos = queue_cis.data();
    create.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size()); create.ppEnabledExtensionNames = extensions.data();
    VK_TRY(s.i.vkCreateDevice(s.physical, &create, nullptr, &s.device));
    { const std::lock_guard loading{loader_mutex}; volkInitializeCustom(s.get_proc); volkLoadInstance(s.instance); volkLoadDeviceTable(&s.d, s.device); }
    s.d.vkGetDeviceQueue(s.device, s.family, 0, &s.queue);
    s.compute_queue = s.queue;
    s.transfer_queue = s.queue;
    if (s.has_async_compute) s.d.vkGetDeviceQueue(s.device, s.compute_family, 0, &s.compute_queue);
    if (s.has_dedicated_transfer) s.d.vkGetDeviceQueue(s.device, s.transfer_family, 0, &s.transfer_queue);
    VmaVulkanFunctions functions{}; functions.vkGetInstanceProcAddr = s.get_proc; functions.vkGetDeviceProcAddr = s.i.vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo allocation{}; allocation.instance = s.instance; allocation.physicalDevice = s.physical;
    allocation.device = s.device; allocation.vulkanApiVersion = VK_API_VERSION_1_3; allocation.pVulkanFunctions = &functions;
    VK_TRY(vmaCreateAllocator(&allocation, &s.allocator));
    VkPipelineCacheCreateInfo pcci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    VK_TRY(s.d.vkCreatePipelineCache(s.device, &pcci, nullptr, &s.pipeline_cache));
    if (s.has_timestamps) {
        VkQueryPoolCreateInfo qpci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpci.queryCount = 512u; // two per graph pass
        VK_TRY(s.d.vkCreateQueryPool(s.device, &qpci, nullptr, &s.timestamp_pool));
    }
    if (auto sr = s.staging_ring.init_vulkan(s.allocator, 4ull << 20); !sr) {
        return std::unexpected(sr.error());
    }
    s.render_graph.attach_vulkan(s.device, &s.d, s.allocator, s.timestamp_period_ns);
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pool.queueFamilyIndex = s.family; pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VK_TRY(s.d.vkCreateCommandPool(s.device, &pool, nullptr, &s.command_pool));
    VkCommandBufferAllocateInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; commands.commandPool = s.command_pool; commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; commands.commandBufferCount = 1;
    VK_TRY(s.d.vkAllocateCommandBuffers(s.device, &commands, &s.command));
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    VK_TRY(s.d.vkCreateFence(s.device, &fence, nullptr, &s.fence));
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VK_TRY(s.d.vkCreateSemaphore(s.device, &semaphore, nullptr, &s.acquired));

    // M0.3 raster preview descriptor layout & pipeline layout
    const std::array<VkDescriptorSetLayoutBinding, 2> bindings{{{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, texture_capacity, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                                               {1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}}};
    const std::array<VkDescriptorBindingFlags, 2> flags{VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT, 0};
    VkDescriptorSetLayoutBindingFlagsCreateInfo binding_flags{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO}; binding_flags.bindingCount = 2; binding_flags.pBindingFlags = flags.data();
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; layout.pNext = &binding_flags; layout.bindingCount = 2; layout.pBindings = bindings.data();
    VK_TRY(s.d.vkCreateDescriptorSetLayout(s.device, &layout, nullptr, &s.set_layout));
    const std::array<VkDescriptorPoolSize, 2> sizes{{{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, texture_capacity}, {VK_DESCRIPTOR_TYPE_SAMPLER, 1}}};
    VkDescriptorPoolCreateInfo descriptors{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; descriptors.maxSets = 1; descriptors.poolSizeCount = 2; descriptors.pPoolSizes = sizes.data();
    VK_TRY(s.d.vkCreateDescriptorPool(s.device, &descriptors, nullptr, &s.descriptor_pool));
    VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; set.descriptorPool = s.descriptor_pool; set.descriptorSetCount = 1; set.pSetLayouts = &s.set_layout;
    VK_TRY(s.d.vkAllocateDescriptorSets(s.device, &set, &s.descriptor_set));
    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo pipeline{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pipeline.setLayoutCount = 1; pipeline.pSetLayouts = &s.set_layout; pipeline.pushConstantRangeCount = 1; pipeline.pPushConstantRanges = &push;
    VK_TRY(s.d.vkCreatePipelineLayout(s.device, &pipeline, nullptr, &s.pipeline_layout));
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; sampler.magFilter = sampler.minFilter = VK_FILTER_NEAREST;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST; sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_TRY(s.d.vkCreateSampler(s.device, &sampler, nullptr, &s.sampler));

    return init_lookdev_resources();
}

Result<void> Renderer::init_lookdev_resources() {
    auto& s = *state_;
    const VkFilter hdr_filter = s.rgba32f_linear_filter ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;

    VkSamplerCreateInfo sky_samp{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sky_samp.magFilter = sky_samp.minFilter = hdr_filter;
    sky_samp.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sky_samp.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sky_samp.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sky_samp.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_TRY(s.d.vkCreateSampler(s.device, &sky_samp, nullptr, &s.skybox_sampler));

    VkSamplerCreateInfo acc_samp{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    acc_samp.magFilter = acc_samp.minFilter = hdr_filter;
    acc_samp.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    acc_samp.addressModeU = acc_samp.addressModeV = acc_samp.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_TRY(s.d.vkCreateSampler(s.device, &acc_samp, nullptr, &s.accum_sampler));

    VkSamplerCreateInfo mat_samp{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    mat_samp.magFilter = mat_samp.minFilter = VK_FILTER_LINEAR;
    mat_samp.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    mat_samp.addressModeU = mat_samp.addressModeV = mat_samp.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VK_TRY(s.d.vkCreateSampler(s.device, &mat_samp, nullptr, &s.material_sampler));

    // Path-trace compute descriptor set layout (bindings 0..13 matching shaders/pathtrace.slang)
    const std::array<VkDescriptorSetLayoutBinding, 14> pt_bindings{{
        {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {4, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {7, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {8, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {9, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {10, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {11, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, s.material_texture_limit, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {12, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {13, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    }};
    std::array<VkDescriptorBindingFlags, 14> pt_bflags{};
    pt_bflags[11] = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
    VkDescriptorSetLayoutBindingFlagsCreateInfo pt_bfci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
    pt_bfci.bindingCount = static_cast<std::uint32_t>(pt_bflags.size());
    pt_bfci.pBindingFlags = pt_bflags.data();

    VkDescriptorSetLayoutCreateInfo pt_layout_ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    pt_layout_ci.pNext = &pt_bfci;
    pt_layout_ci.bindingCount = static_cast<std::uint32_t>(pt_bindings.size());
    pt_layout_ci.pBindings = pt_bindings.data();
    VK_TRY(s.d.vkCreateDescriptorSetLayout(s.device, &pt_layout_ci, nullptr, &s.pt_set_layout));

    const std::array<VkDescriptorPoolSize, 5> pt_pool_sizes{{
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1 + s.material_texture_limit},
        {VK_DESCRIPTOR_TYPE_SAMPLER, 2},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 6},
    }};
    VkDescriptorPoolCreateInfo pt_pool_ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pt_pool_ci.maxSets = 1;
    pt_pool_ci.poolSizeCount = static_cast<std::uint32_t>(pt_pool_sizes.size());
    pt_pool_ci.pPoolSizes = pt_pool_sizes.data();
    VK_TRY(s.d.vkCreateDescriptorPool(s.device, &pt_pool_ci, nullptr, &s.pt_descriptor_pool));

    VkDescriptorSetAllocateInfo pt_alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    pt_alloc.descriptorPool = s.pt_descriptor_pool;
    pt_alloc.descriptorSetCount = 1;
    pt_alloc.pSetLayouts = &s.pt_set_layout;
    VK_TRY(s.d.vkAllocateDescriptorSets(s.device, &pt_alloc, &s.pt_descriptor_set));

    VkPipelineLayoutCreateInfo pt_pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pt_pl.setLayoutCount = 1;
    pt_pl.pSetLayouts = &s.pt_set_layout;
    VK_TRY(s.d.vkCreatePipelineLayout(s.device, &pt_pl, nullptr, &s.pt_pipeline_layout));

    // Post-process compute descriptor set layout (bindings 0..5 matching shaders/postprocess.slang)
    const std::array<VkDescriptorSetLayoutBinding, 6> post_bindings{{
        {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {4, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {5, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    }};
    VkDescriptorSetLayoutCreateInfo post_layout_ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    post_layout_ci.bindingCount = static_cast<std::uint32_t>(post_bindings.size());
    post_layout_ci.pBindings = post_bindings.data();
    VK_TRY(s.d.vkCreateDescriptorSetLayout(s.device, &post_layout_ci, nullptr, &s.post_set_layout));

    const std::array<VkDescriptorPoolSize, 4> post_pool_sizes{{
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 3},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
        {VK_DESCRIPTOR_TYPE_SAMPLER, 1},
    }};
    VkDescriptorPoolCreateInfo post_pool_ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    post_pool_ci.maxSets = 1;
    post_pool_ci.poolSizeCount = static_cast<std::uint32_t>(post_pool_sizes.size());
    post_pool_ci.pPoolSizes = post_pool_sizes.data();
    VK_TRY(s.d.vkCreateDescriptorPool(s.device, &post_pool_ci, nullptr, &s.post_descriptor_pool));

    VkDescriptorSetAllocateInfo post_alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    post_alloc.descriptorPool = s.post_descriptor_pool;
    post_alloc.descriptorSetCount = 1;
    post_alloc.pSetLayouts = &s.post_set_layout;
    VK_TRY(s.d.vkAllocateDescriptorSets(s.device, &post_alloc, &s.post_descriptor_set));

    VkPipelineLayoutCreateInfo post_pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    post_pl.setLayoutCount = 1;
    post_pl.pSetLayouts = &s.post_set_layout;
    VK_TRY(s.d.vkCreatePipelineLayout(s.device, &post_pl, nullptr, &s.post_pipeline_layout));

    // Present fullscreen pass descriptor set layout (bindings 0..3: HDR image, sampler, M3 Gizmo UBO, colour cubes)
    const std::array<VkDescriptorSetLayoutBinding, 4> pr_bindings{{
        {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    }};
    VkDescriptorSetLayoutCreateInfo pr_layout_ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    pr_layout_ci.bindingCount = static_cast<std::uint32_t>(pr_bindings.size());
    pr_layout_ci.pBindings = pr_bindings.data();
    VK_TRY(s.d.vkCreateDescriptorSetLayout(s.device, &pr_layout_ci, nullptr, &s.present_set_layout));

    const std::array<VkDescriptorPoolSize, 3> pr_pool_sizes{{
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 4},
        {VK_DESCRIPTOR_TYPE_SAMPLER, 2},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2},
    }};
    VkDescriptorPoolCreateInfo pr_pool_ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pr_pool_ci.maxSets = 2;
    pr_pool_ci.poolSizeCount = static_cast<std::uint32_t>(pr_pool_sizes.size());
    pr_pool_ci.pPoolSizes = pr_pool_sizes.data();
    VK_TRY(s.d.vkCreateDescriptorPool(s.device, &pr_pool_ci, nullptr, &s.present_descriptor_pool));

    VkDescriptorSetAllocateInfo pr_alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    pr_alloc.descriptorPool = s.present_descriptor_pool;
    pr_alloc.descriptorSetCount = 1;
    pr_alloc.pSetLayouts = &s.present_set_layout;
    VK_TRY(s.d.vkAllocateDescriptorSets(s.device, &pr_alloc, &s.present_descriptor_set));
    VK_TRY(s.d.vkAllocateDescriptorSets(s.device, &pr_alloc, &s.present_fx_set));
    s.cube_revision = 0;
    if (auto r = upload_color_cubes(s, std::vector<std::uint64_t>(std::size_t{kColorCubes} * kCubeEdge * kCubeEdge * kCubeEdge)); !r) return r; // unused without a world, but always valid

    const VkPushConstantRange pr_push{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PresentPush)};
    VkPipelineLayoutCreateInfo pr_pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pr_pl.setLayoutCount = 1;
    pr_pl.pSetLayouts = &s.present_set_layout;
    pr_pl.pushConstantRangeCount = 1;
    pr_pl.pPushConstantRanges = &pr_push;
    VK_TRY(s.d.vkCreatePipelineLayout(s.device, &pr_pl, nullptr, &s.present_pipeline_layout));

    // Pre-allocate minimum host-visible UBO/SSBO buffers so descriptors are always valid.
    VK_TRY(ensure_host_buffer(s.allocator, s.camera_ubo, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, sizeof(GpuCameraParams)));
    VK_TRY(ensure_host_buffer(s.allocator, s.render_ubo, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, sizeof(GpuRenderParams)));
    VK_TRY(ensure_host_buffer(s.allocator, s.post_ubo, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, sizeof(GpuPostParams)));
    VK_TRY(ensure_host_buffer(s.allocator, s.gizmo_ubo, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, sizeof(GpuGizmoOverlay)));
    VK_TRY(ensure_host_buffer(s.allocator, s.atmo_ubo, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, sizeof(GpuAtmosphereParams)));

    // Hillaire EGSR 2020 physical atmosphere LUT sampler, images & isolated descriptor sets
    VkSamplerCreateInfo atmo_samp{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    atmo_samp.magFilter = atmo_samp.minFilter = hdr_filter;
    atmo_samp.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    atmo_samp.addressModeU = atmo_samp.addressModeV = atmo_samp.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_TRY(s.d.vkCreateSampler(s.device, &atmo_samp, nullptr, &s.atmo_clamp_sampler));

    auto create_atmo_image = [&](VkImageType img_type, VkImageViewType view_type, VkFormat fmt,
                                 VkExtent3D ext, VkImage& img, VmaAllocation& mem, VkImageView& view) -> Result<void> {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = img_type; ci.format = fmt; ci.extent = ext;
        ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        VmaAllocationCreateInfo alloc{}; alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        VK_TRY(vmaCreateImage(s.allocator, &ci, &alloc, &img, &mem, nullptr));
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vci.image = img; vci.viewType = view_type; vci.format = fmt;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_TRY(s.d.vkCreateImageView(s.device, &vci, nullptr, &view));
        return {};
    };
    if (auto r = create_atmo_image(VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R32G32B32A32_SFLOAT,
                                   {kAtmoTransWidth, kAtmoTransHeight, 1},
                                   s.atmo_trans_image, s.atmo_trans_memory, s.atmo_trans_view); !r) return r;
    if (auto r = create_atmo_image(VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R32G32B32A32_SFLOAT,
                                   {kAtmoSkyWidth, kAtmoSkyHeight, 1},
                                   s.atmo_sky_image, s.atmo_sky_memory, s.atmo_sky_view); !r) return r;
    if (auto r = create_atmo_image(VK_IMAGE_TYPE_3D, VK_IMAGE_VIEW_TYPE_3D, VK_FORMAT_R16G16B16A16_SFLOAT,
                                   {kAtmoAerialSize, kAtmoAerialSize, kAtmoAerialSize},
                                   s.atmo_aerial_image, s.atmo_aerial_memory, s.atmo_aerial_view); !r) return r;

    const std::array<VkDescriptorSetLayoutBinding, 2> atmo_trans_bindings{{
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    }};
    VkDescriptorSetLayoutCreateInfo atmo_trans_lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    atmo_trans_lci.bindingCount = static_cast<std::uint32_t>(atmo_trans_bindings.size());
    atmo_trans_lci.pBindings = atmo_trans_bindings.data();
    VK_TRY(s.d.vkCreateDescriptorSetLayout(s.device, &atmo_trans_lci, nullptr, &s.atmo_trans_set_layout));

    const std::array<VkDescriptorSetLayoutBinding, 4> atmo_sky_bindings{{
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    }};
    VkDescriptorSetLayoutCreateInfo atmo_sky_lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    atmo_sky_lci.bindingCount = static_cast<std::uint32_t>(atmo_sky_bindings.size());
    atmo_sky_lci.pBindings = atmo_sky_bindings.data();
    VK_TRY(s.d.vkCreateDescriptorSetLayout(s.device, &atmo_sky_lci, nullptr, &s.atmo_sky_set_layout));

    const std::array<VkDescriptorSetLayoutBinding, 4> atmo_aerial_bindings{{
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    }};
    VkDescriptorSetLayoutCreateInfo atmo_aerial_lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    atmo_aerial_lci.bindingCount = static_cast<std::uint32_t>(atmo_aerial_bindings.size());
    atmo_aerial_lci.pBindings = atmo_aerial_bindings.data();
    VK_TRY(s.d.vkCreateDescriptorSetLayout(s.device, &atmo_aerial_lci, nullptr, &s.atmo_aerial_set_layout));

    const std::array<VkDescriptorPoolSize, 4> atmo_pool_sizes{{
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 3},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 3},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2},
        {VK_DESCRIPTOR_TYPE_SAMPLER, 2},
    }};
    VkDescriptorPoolCreateInfo atmo_pool_ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    atmo_pool_ci.maxSets = 3;
    atmo_pool_ci.poolSizeCount = static_cast<std::uint32_t>(atmo_pool_sizes.size());
    atmo_pool_ci.pPoolSizes = atmo_pool_sizes.data();
    VK_TRY(s.d.vkCreateDescriptorPool(s.device, &atmo_pool_ci, nullptr, &s.atmo_descriptor_pool));

    const std::array<VkDescriptorSetLayout, 3> atmo_layouts{s.atmo_trans_set_layout, s.atmo_sky_set_layout, s.atmo_aerial_set_layout};
    std::array<VkDescriptorSet, 3> atmo_sets{};
    VkDescriptorSetAllocateInfo atmo_alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    atmo_alloc.descriptorPool = s.atmo_descriptor_pool;
    atmo_alloc.descriptorSetCount = 3;
    atmo_alloc.pSetLayouts = atmo_layouts.data();
    VK_TRY(s.d.vkAllocateDescriptorSets(s.device, &atmo_alloc, atmo_sets.data()));
    s.atmo_trans_set = atmo_sets[0];
    s.atmo_sky_set = atmo_sets[1];
    s.atmo_aerial_set = atmo_sets[2];

    VkPipelineLayoutCreateInfo atmo_pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    atmo_pl.setLayoutCount = 1;
    atmo_pl.pSetLayouts = &s.atmo_trans_set_layout;
    VK_TRY(s.d.vkCreatePipelineLayout(s.device, &atmo_pl, nullptr, &s.atmo_trans_pipeline_layout));
    atmo_pl.pSetLayouts = &s.atmo_sky_set_layout;
    VK_TRY(s.d.vkCreatePipelineLayout(s.device, &atmo_pl, nullptr, &s.atmo_sky_pipeline_layout));
    atmo_pl.pSetLayouts = &s.atmo_aerial_set_layout;
    VK_TRY(s.d.vkCreatePipelineLayout(s.device, &atmo_pl, nullptr, &s.atmo_aerial_pipeline_layout));

    // Write static atmosphere LUT descriptor sets once
    const VkDescriptorBufferInfo atmo_ubo_info{s.atmo_ubo.buffer, 0, sizeof(GpuAtmosphereParams)};
    const VkDescriptorImageInfo atmo_trans_w_info{VK_NULL_HANDLE, s.atmo_trans_view, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo atmo_trans_r_info{VK_NULL_HANDLE, s.atmo_trans_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo atmo_samp_info{s.atmo_clamp_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    const VkDescriptorImageInfo atmo_sky_w_info{VK_NULL_HANDLE, s.atmo_sky_view, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo atmo_aerial_w_info{VK_NULL_HANDLE, s.atmo_aerial_view, VK_IMAGE_LAYOUT_GENERAL};

    std::array<VkWriteDescriptorSet, 10> atmo_writes{};
    for (auto& w : atmo_writes) { w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w.descriptorCount = 1; }
    atmo_writes[0].dstSet = s.atmo_trans_set;  atmo_writes[0].dstBinding = 0; atmo_writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; atmo_writes[0].pBufferInfo = &atmo_ubo_info;
    atmo_writes[1].dstSet = s.atmo_trans_set;  atmo_writes[1].dstBinding = 1; atmo_writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;  atmo_writes[1].pImageInfo = &atmo_trans_w_info;
    atmo_writes[2].dstSet = s.atmo_sky_set;    atmo_writes[2].dstBinding = 0; atmo_writes[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; atmo_writes[2].pBufferInfo = &atmo_ubo_info;
    atmo_writes[3].dstSet = s.atmo_sky_set;    atmo_writes[3].dstBinding = 2; atmo_writes[3].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;  atmo_writes[3].pImageInfo = &atmo_trans_r_info;
    atmo_writes[4].dstSet = s.atmo_sky_set;    atmo_writes[4].dstBinding = 3; atmo_writes[4].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;        atmo_writes[4].pImageInfo = &atmo_samp_info;
    atmo_writes[5].dstSet = s.atmo_sky_set;    atmo_writes[5].dstBinding = 4; atmo_writes[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;  atmo_writes[5].pImageInfo = &atmo_sky_w_info;
    atmo_writes[6].dstSet = s.atmo_aerial_set; atmo_writes[6].dstBinding = 0; atmo_writes[6].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; atmo_writes[6].pBufferInfo = &atmo_ubo_info;
    atmo_writes[7].dstSet = s.atmo_aerial_set; atmo_writes[7].dstBinding = 2; atmo_writes[7].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;  atmo_writes[7].pImageInfo = &atmo_trans_r_info;
    atmo_writes[8].dstSet = s.atmo_aerial_set; atmo_writes[8].dstBinding = 3; atmo_writes[8].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;        atmo_writes[8].pImageInfo = &atmo_samp_info;
    atmo_writes[9].dstSet = s.atmo_aerial_set; atmo_writes[9].dstBinding = 5; atmo_writes[9].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;  atmo_writes[9].pImageInfo = &atmo_aerial_w_info;
    s.d.vkUpdateDescriptorSets(s.device, static_cast<std::uint32_t>(atmo_writes.size()), atmo_writes.data(), 0, nullptr);

    // Instanced 2D SDF Overlay & GPU Vector Text descriptor set layout (bindings 0..2: shapes, glyphs, curves)
    const std::array<VkDescriptorSetLayoutBinding, 3> ov_bindings{{
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    }};
    VkDescriptorSetLayoutCreateInfo ov_lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    ov_lci.bindingCount = static_cast<std::uint32_t>(ov_bindings.size());
    ov_lci.pBindings = ov_bindings.data();
    VK_TRY(s.d.vkCreateDescriptorSetLayout(s.device, &ov_lci, nullptr, &s.overlay_set_layout));

    const VkDescriptorPoolSize ov_pool_sz{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3};
    VkDescriptorPoolCreateInfo ov_pool_ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    ov_pool_ci.maxSets = 1; ov_pool_ci.poolSizeCount = 1; ov_pool_ci.pPoolSizes = &ov_pool_sz;
    VK_TRY(s.d.vkCreateDescriptorPool(s.device, &ov_pool_ci, nullptr, &s.overlay_descriptor_pool));

    VkDescriptorSetAllocateInfo ov_alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ov_alloc.descriptorPool = s.overlay_descriptor_pool; ov_alloc.descriptorSetCount = 1; ov_alloc.pSetLayouts = &s.overlay_set_layout;
    VK_TRY(s.d.vkAllocateDescriptorSets(s.device, &ov_alloc, &s.overlay_descriptor_set));

    const VkPushConstantRange ov_push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(OverlayPush)};
    VkPipelineLayoutCreateInfo ov_pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    ov_pl.setLayoutCount = 1; ov_pl.pSetLayouts = &s.overlay_set_layout;
    ov_pl.pushConstantRangeCount = 1; ov_pl.pPushConstantRanges = &ov_push;
    VK_TRY(s.d.vkCreatePipelineLayout(s.device, &ov_pl, nullptr, &s.overlay_pipeline_layout));

    VK_TRY(ensure_host_buffer(s.allocator, s.overlay_shapes_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, sizeof(Sage2OverlayShape)));
    VK_TRY(ensure_host_buffer(s.allocator, s.overlay_glyphs_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, sizeof(render::GpuGlyphInstance)));
    VK_TRY(ensure_host_buffer(s.allocator, s.overlay_curves_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, sizeof(render::GpuQuadBezier)));
    VK_TRY(ensure_host_buffer(s.allocator, s.entities_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, sizeof(GpuEntityEntry)));
    VK_TRY(ensure_host_buffer(s.allocator, s.transforms_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, sizeof(GpuTransformPair)));
    VK_TRY(ensure_host_buffer(s.allocator, s.materials_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, sizeof(GpuPbrMaterial)));
    VK_TRY(ensure_host_buffer(s.allocator, s.triangles_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, sizeof(render::GpuTriangle)));
    VK_TRY(ensure_host_buffer(s.allocator, s.nodes_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, sizeof(render::BvhNode)));
    VK_TRY(ensure_host_buffer(s.allocator, s.indices_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, sizeof(std::uint32_t)));

    // Bind default 1x1 white texture into slot 0 of the bindless material array.
    const std::array<std::uint8_t, 4> white_px{255, 255, 255, 255};
    if (auto wt = upload_material_texture(1, 1, false, white_px); !wt) return std::unexpected(wt.error());

    // Upload default procedural HDR skybox so Path Trace mode works immediately with zero external files.
    const auto sky = render::generate_procedural_skybox(256, 128);
    if (auto up = upload_skybox(sky.width, sky.height, sky.rgba32f); !up) return up;

    // Initialize M6 GPU-Driven Visibility Buffer pipelines (ZERO fixed-function TCS/TES!).
    const render::VisBufShadersSpv vb_spv{
        visbuf_clear_compute, visbuf_cull_pass1_compute, visbuf_prep_pass2_compute, visbuf_cull_pass2_compute,
        visbuf_hw_vertex, visbuf_hw_fragment, visbuf_sw_raster_compute, visbuf_hiz_compute, visbuf_shade_compute
    };
    if (!s.visbuf.initialize_gpu(s.device, &s.d, s.allocator, s.pipeline_cache, vb_spv)) {
        return s.fail("initialize M6 VisBuf GPU pipeline");
    }

    // Initialize M7 Toggleable Hybrid Lighting, SVGF & TAA/ACEScg pipelines (zero realloc on RT toggle!)
    const render::LightingShadersSpv lt_spv{
        lighting_gbuffer_compute, lighting_eval_compute,
        lighting_svgf_temporal_compute, lighting_svgf_atrous_compute, lighting_taa_compute
    };
    if (!s.lighting.initialize_gpu(s.device, &s.d, s.allocator, s.pipeline_cache, lt_spv)) {
        return s.fail("initialize M7 Hybrid Lighting GPU pipeline");
    }

    s.lookdev_ready = true;
    return {};
}

Result<void> Renderer::build_lookdev_pipelines(std::span<const std::uint32_t> pt_spv,
                                               std::span<const std::uint32_t> post_spv,
                                               std::span<const std::uint32_t> pv_spv,
                                               std::span<const std::uint32_t> pf_spv,
                                               std::span<const std::uint32_t> atmo_trans_spv,
                                               std::span<const std::uint32_t> atmo_sky_spv,
                                               std::span<const std::uint32_t> atmo_aerial_spv,
                                               std::span<const std::uint32_t> ov_sdf_v_spv,
                                               std::span<const std::uint32_t> ov_sdf_f_spv,
                                               std::span<const std::uint32_t> ov_txt_v_spv,
                                               std::span<const std::uint32_t> ov_txt_f_spv) {
    auto& s = *state_;
    if (!s.device || !s.lookdev_ready) return std::unexpected(SAGE2_GRAPHICS_STATE);

    VkShaderModule pt_mod{}, post_mod{}, pv_mod{}, pf_mod{}, atmo_t_mod{}, atmo_s_mod{}, atmo_a_mod{};
    VkShaderModule ov_sv_mod{}, ov_sf_mod{}, ov_tv_mod{}, ov_tf_mod{};
    auto destroy_mods = [&]() {
        if (pt_mod) s.d.vkDestroyShaderModule(s.device, pt_mod, nullptr);
        if (post_mod) s.d.vkDestroyShaderModule(s.device, post_mod, nullptr);
        if (pv_mod) s.d.vkDestroyShaderModule(s.device, pv_mod, nullptr);
        if (pf_mod) s.d.vkDestroyShaderModule(s.device, pf_mod, nullptr);
        if (atmo_t_mod) s.d.vkDestroyShaderModule(s.device, atmo_t_mod, nullptr);
        if (atmo_s_mod) s.d.vkDestroyShaderModule(s.device, atmo_s_mod, nullptr);
        if (atmo_a_mod) s.d.vkDestroyShaderModule(s.device, atmo_a_mod, nullptr);
        if (ov_sv_mod) s.d.vkDestroyShaderModule(s.device, ov_sv_mod, nullptr);
        if (ov_sf_mod) s.d.vkDestroyShaderModule(s.device, ov_sf_mod, nullptr);
        if (ov_tv_mod) s.d.vkDestroyShaderModule(s.device, ov_tv_mod, nullptr);
        if (ov_tf_mod) s.d.vkDestroyShaderModule(s.device, ov_tf_mod, nullptr);
    };

    VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mci.codeSize = pt_spv.size_bytes(); mci.pCode = pt_spv.data();
    if (auto r = s.d.vkCreateShaderModule(s.device, &mci, nullptr, &pt_mod); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("pathtrace compute module", r);
    }
    mci.codeSize = post_spv.size_bytes(); mci.pCode = post_spv.data();
    if (auto r = s.d.vkCreateShaderModule(s.device, &mci, nullptr, &post_mod); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("postprocess compute module", r);
    }
    mci.codeSize = pv_spv.size_bytes(); mci.pCode = pv_spv.data();
    if (auto r = s.d.vkCreateShaderModule(s.device, &mci, nullptr, &pv_mod); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("present vertex module", r);
    }
    mci.codeSize = pf_spv.size_bytes(); mci.pCode = pf_spv.data();
    if (auto r = s.d.vkCreateShaderModule(s.device, &mci, nullptr, &pf_mod); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("present fragment module", r);
    }
    mci.codeSize = atmo_trans_spv.size_bytes(); mci.pCode = atmo_trans_spv.data();
    if (auto r = s.d.vkCreateShaderModule(s.device, &mci, nullptr, &atmo_t_mod); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("atmosphere transmittance module", r);
    }
    mci.codeSize = atmo_sky_spv.size_bytes(); mci.pCode = atmo_sky_spv.data();
    if (auto r = s.d.vkCreateShaderModule(s.device, &mci, nullptr, &atmo_s_mod); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("atmosphere sky module", r);
    }
    mci.codeSize = atmo_aerial_spv.size_bytes(); mci.pCode = atmo_aerial_spv.data();
    if (auto r = s.d.vkCreateShaderModule(s.device, &mci, nullptr, &atmo_a_mod); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("atmosphere aerial module", r);
    }
    mci.codeSize = ov_sdf_v_spv.size_bytes(); mci.pCode = ov_sdf_v_spv.data();
    if (auto r = s.d.vkCreateShaderModule(s.device, &mci, nullptr, &ov_sv_mod); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("overlay sdf vertex module", r);
    }
    mci.codeSize = ov_sdf_f_spv.size_bytes(); mci.pCode = ov_sdf_f_spv.data();
    if (auto r = s.d.vkCreateShaderModule(s.device, &mci, nullptr, &ov_sf_mod); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("overlay sdf fragment module", r);
    }
    mci.codeSize = ov_txt_v_spv.size_bytes(); mci.pCode = ov_txt_v_spv.data();
    if (auto r = s.d.vkCreateShaderModule(s.device, &mci, nullptr, &ov_tv_mod); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("overlay text vertex module", r);
    }
    mci.codeSize = ov_txt_f_spv.size_bytes(); mci.pCode = ov_txt_f_spv.data();
    if (auto r = s.d.vkCreateShaderModule(s.device, &mci, nullptr, &ov_tf_mod); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("overlay text fragment module", r);
    }

    VkPipeline new_pt{}, new_post{}, new_atmo_t{}, new_atmo_s{}, new_atmo_a{};
    auto destroy_new_compute = [&]() {
        if (new_pt) s.d.vkDestroyPipeline(s.device, new_pt, nullptr);
        if (new_post) s.d.vkDestroyPipeline(s.device, new_post, nullptr);
        if (new_atmo_t) s.d.vkDestroyPipeline(s.device, new_atmo_t, nullptr);
        if (new_atmo_s) s.d.vkDestroyPipeline(s.device, new_atmo_s, nullptr);
        if (new_atmo_a) s.d.vkDestroyPipeline(s.device, new_atmo_a, nullptr);
    };
    VkComputePipelineCreateInfo cpci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module = pt_mod;
    cpci.stage.pName = "compute_main";
    cpci.layout = s.pt_pipeline_layout;
    if (auto r = s.d.vkCreateComputePipelines(s.device, s.pipeline_cache, 1, &cpci, nullptr, &new_pt); r != VK_SUCCESS) {
        destroy_mods(); return s.fail("pathtrace compute pipeline", r);
    }
    cpci.stage.module = post_mod;
    cpci.layout = s.post_pipeline_layout;
    if (auto r = s.d.vkCreateComputePipelines(s.device, s.pipeline_cache, 1, &cpci, nullptr, &new_post); r != VK_SUCCESS) {
        destroy_new_compute(); destroy_mods(); return s.fail("postprocess compute pipeline", r);
    }
    cpci.stage.module = atmo_t_mod; cpci.stage.pName = "transmittance_main"; cpci.layout = s.atmo_trans_pipeline_layout;
    if (auto r = s.d.vkCreateComputePipelines(s.device, s.pipeline_cache, 1, &cpci, nullptr, &new_atmo_t); r != VK_SUCCESS) {
        destroy_new_compute(); destroy_mods(); return s.fail("atmosphere transmittance pipeline", r);
    }
    cpci.stage.module = atmo_s_mod; cpci.stage.pName = "sky_main"; cpci.layout = s.atmo_sky_pipeline_layout;
    if (auto r = s.d.vkCreateComputePipelines(s.device, s.pipeline_cache, 1, &cpci, nullptr, &new_atmo_s); r != VK_SUCCESS) {
        destroy_new_compute(); destroy_mods(); return s.fail("atmosphere sky pipeline", r);
    }
    cpci.stage.module = atmo_a_mod; cpci.stage.pName = "aerial_main"; cpci.layout = s.atmo_aerial_pipeline_layout;
    if (auto r = s.d.vkCreateComputePipelines(s.device, s.pipeline_cache, 1, &cpci, nullptr, &new_atmo_a); r != VK_SUCCESS) {
        destroy_new_compute(); destroy_mods(); return s.fail("atmosphere aerial pipeline", r);
    }

    VkPipeline new_present{}, new_deep{}, new_ov_sdf{}, new_ov_text{};
    auto destroy_new_gfx = [&]() {
        if (new_present) s.d.vkDestroyPipeline(s.device, new_present, nullptr);
        if (new_deep) s.d.vkDestroyPipeline(s.device, new_deep, nullptr);
        if (new_ov_sdf) s.d.vkDestroyPipeline(s.device, new_ov_sdf, nullptr);
        if (new_ov_text) s.d.vkDestroyPipeline(s.device, new_ov_text, nullptr);
    };
    if (s.format != VK_FORMAT_UNDEFINED) {
        std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = pv_mod; stages[0].pName = "vertex_main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = pf_mod; stages[1].pName = "fragment_main";

        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        VkPipelineColorBlendAttachmentState cb_att{}; cb_att.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1; cb.pAttachments = &cb_att;
        const std::array<VkDynamicState, 2> dyn_states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount = 2; dyn.pDynamicStates = dyn_states.data();
        VkPipelineRenderingCreateInfo rend{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rend.colorAttachmentCount = 1; rend.pColorAttachmentFormats = &s.format;

        VkGraphicsPipelineCreateInfo gpci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gpci.pNext = &rend; gpci.stageCount = 2; gpci.pStages = stages.data();
        gpci.pVertexInputState = &vi; gpci.pInputAssemblyState = &ia; gpci.pViewportState = &vp;
        gpci.pRasterizationState = &rs; gpci.pMultisampleState = &ms; gpci.pDepthStencilState = &ds;
        gpci.pColorBlendState = &cb; gpci.pDynamicState = &dyn; gpci.layout = s.present_pipeline_layout;

        if (auto r = s.d.vkCreateGraphicsPipelines(s.device, s.pipeline_cache, 1, &gpci, nullptr, &new_present); r != VK_SUCCESS) {
            destroy_new_compute(); destroy_mods();
            return s.fail("present graphics pipeline", r);
        }
        // Optional: without it, or without ReShade FX, effects use the swapchain's format.
        const VkFormat deep = render::ReshadeFx::kDeepColor;
        VkFormatProperties deep_properties{};
        s.i.vkGetPhysicalDeviceFormatProperties(s.physical, deep, &deep_properties);
        if (deep_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) {
            rend.pColorAttachmentFormats = &deep;
            if (auto r = s.d.vkCreateGraphicsPipelines(s.device, s.pipeline_cache, 1, &gpci, nullptr, &new_deep); r != VK_SUCCESS) {
                destroy_new_gfx(); destroy_new_compute(); destroy_mods();
                return s.fail("effects tonemap pipeline", r);
            }
            rend.pColorAttachmentFormats = &s.format;
        }

        // Alpha-blended 2D SDF overlay & GPU Vector Text pipelines sharing the same swapchain format
        cb_att.blendEnable = VK_TRUE;
        cb_att.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        cb_att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cb_att.colorBlendOp = VK_BLEND_OP_ADD;
        cb_att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        cb_att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cb_att.alphaBlendOp = VK_BLEND_OP_ADD;
        gpci.layout = s.overlay_pipeline_layout;

        stages[0].module = ov_sv_mod; stages[0].pName = "sdf_vertex_main";
        stages[1].module = ov_sf_mod; stages[1].pName = "sdf_fragment_main";
        if (auto r = s.d.vkCreateGraphicsPipelines(s.device, s.pipeline_cache, 1, &gpci, nullptr, &new_ov_sdf); r != VK_SUCCESS) {
            destroy_new_gfx(); destroy_new_compute(); destroy_mods();
            return s.fail("overlay sdf pipeline", r);
        }

        stages[0].module = ov_tv_mod; stages[0].pName = "text_vertex_main";
        stages[1].module = ov_tf_mod; stages[1].pName = "text_fragment_main";
        if (auto r = s.d.vkCreateGraphicsPipelines(s.device, s.pipeline_cache, 1, &gpci, nullptr, &new_ov_text); r != VK_SUCCESS) {
            destroy_new_gfx(); destroy_new_compute(); destroy_mods();
            return s.fail("overlay text pipeline", r);
        }
    }

    destroy_mods();
    if (auto w = idle(); !w) {
        destroy_new_compute();
        destroy_new_gfx();
        return w;
    }
    if (s.pt_pipeline) s.d.vkDestroyPipeline(s.device, s.pt_pipeline, nullptr);
    s.pt_pipeline = new_pt;
    if (s.post_pipeline) s.d.vkDestroyPipeline(s.device, s.post_pipeline, nullptr);
    s.post_pipeline = new_post;
    if (s.atmo_trans_pipeline) s.d.vkDestroyPipeline(s.device, s.atmo_trans_pipeline, nullptr);
    s.atmo_trans_pipeline = new_atmo_t;
    if (s.atmo_sky_pipeline) s.d.vkDestroyPipeline(s.device, s.atmo_sky_pipeline, nullptr);
    s.atmo_sky_pipeline = new_atmo_s;
    if (s.atmo_aerial_pipeline) s.d.vkDestroyPipeline(s.device, s.atmo_aerial_pipeline, nullptr);
    s.atmo_aerial_pipeline = new_atmo_a;
    if (new_present) {
        if (s.present_pipeline) s.d.vkDestroyPipeline(s.device, s.present_pipeline, nullptr);
        s.present_pipeline = new_present;
        if (s.present_deep_pipeline) s.d.vkDestroyPipeline(s.device, s.present_deep_pipeline, nullptr);
        s.present_deep_pipeline = new_deep;
        if (s.overlay_sdf_pipeline) s.d.vkDestroyPipeline(s.device, s.overlay_sdf_pipeline, nullptr);
        s.overlay_sdf_pipeline = new_ov_sdf;
        if (s.overlay_text_pipeline) s.d.vkDestroyPipeline(s.device, s.overlay_text_pipeline, nullptr);
        s.overlay_text_pipeline = new_ov_text;
        s.present_pipeline_format = s.format;
    }
    return {};
}

Result<void> Renderer::ensure_accum_image(std::uint32_t width, std::uint32_t height) {
    auto& s = *state_;
    width = std::max(width, 1u);
    height = std::max(height, 1u);
    if (s.accum_image && s.gbuf_image && s.post_image &&
        s.accum_extent.width == width && s.accum_extent.height == height) return {};

    if (auto w = idle(); !w) return w;
    auto release_target = [&](VkImage& img, VmaAllocation& mem, VkImageView& view) {
        if (view) { s.d.vkDestroyImageView(s.device, view, nullptr); view = {}; }
        if (img) { vmaDestroyImage(s.allocator, img, mem); img = {}; mem = {}; }
    };
    release_target(s.accum_image, s.accum_memory, s.accum_view);
    release_target(s.gbuf_image, s.gbuf_memory, s.gbuf_view);
    release_target(s.post_image, s.post_memory, s.post_view);

    auto create_target = [&](VkFormat fmt, VkImage& img, VmaAllocation& mem, VkImageView& view, VkImageUsageFlags more = 0) -> Result<void> {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D; ci.format = fmt; ci.extent = {width, height, 1};
        ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | more;
        VmaAllocationCreateInfo alloc{}; alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        VK_TRY(vmaCreateImage(s.allocator, &ci, &alloc, &img, &mem, nullptr));
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vci.image = img; vci.viewType = VK_IMAGE_VIEW_TYPE_2D; vci.format = fmt;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_TRY(s.d.vkCreateImageView(s.device, &vci, nullptr, &view));
        return {};
    };

    if (auto r = create_target(VK_FORMAT_R32G32B32A32_SFLOAT, s.accum_image, s.accum_memory, s.accum_view); !r) return r;
    if (auto r = create_target(VK_FORMAT_R16G16B16A16_SFLOAT, s.gbuf_image, s.gbuf_memory, s.gbuf_view); !r) return r;
    if (auto r = create_target(VK_FORMAT_R32G32B32A32_SFLOAT, s.post_image, s.post_memory, s.post_view, s.rgba32f_blend ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0); !r) return r;

    s.accum_extent = {width, height};
    s.accum_initialized = s.gbuf_initialized = s.post_initialized = false;
    s.lookdev_stats.accumulated_frames = 0;
    s.lookdev_stats.render_width = width;
    s.lookdev_stats.render_height = height;

    // Update post-process descriptor set (reads accum + gbuf + 3D aerial LUT, writes post_image)
    const VkDescriptorImageInfo src_hdr_info{VK_NULL_HANDLE, s.accum_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo src_gbuf_info{VK_NULL_HANDLE, s.gbuf_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo dst_hdr_info{VK_NULL_HANDLE, s.post_view, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorBufferInfo post_ubo_info{s.post_ubo.buffer, 0, sizeof(GpuPostParams)};
    const VkDescriptorImageInfo aerial_r_info{VK_NULL_HANDLE, s.atmo_aerial_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo aerial_s_info{s.atmo_clamp_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    std::array<VkWriteDescriptorSet, 6> post_writes{};
    for (std::uint32_t bi = 0; bi < post_writes.size(); ++bi) {
        post_writes[bi].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        post_writes[bi].dstSet = s.post_descriptor_set;
        post_writes[bi].dstBinding = bi;
        post_writes[bi].descriptorCount = 1;
    }
    post_writes[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; post_writes[0].pImageInfo = &src_hdr_info;
    post_writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; post_writes[1].pImageInfo = &src_gbuf_info;
    post_writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; post_writes[2].pImageInfo = &dst_hdr_info;
    post_writes[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; post_writes[3].pBufferInfo = &post_ubo_info;
    post_writes[4].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; post_writes[4].pImageInfo = &aerial_r_info;
    post_writes[5].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;       post_writes[5].pImageInfo = &aerial_s_info;
    s.d.vkUpdateDescriptorSets(s.device, static_cast<std::uint32_t>(post_writes.size()), post_writes.data(), 0, nullptr);

    // Update present descriptor set (samples post_image + M3 Gizmo UBO)
    const VkDescriptorImageInfo pr_img{VK_NULL_HANDLE, s.post_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo pr_samp{s.accum_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    const VkDescriptorBufferInfo pr_gizmo{s.gizmo_ubo.buffer, 0, sizeof(GpuGizmoOverlay)};
    std::array<VkWriteDescriptorSet, 3> pr_writes{};
    for (auto& w : pr_writes) { w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w.dstSet = s.present_descriptor_set; w.descriptorCount = 1; }
    pr_writes[0].dstBinding = 0; pr_writes[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; pr_writes[0].pImageInfo = &pr_img;
    pr_writes[1].dstBinding = 1; pr_writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER; pr_writes[1].pImageInfo = &pr_samp;
    pr_writes[2].dstBinding = 2; pr_writes[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; pr_writes[2].pBufferInfo = &pr_gizmo;
    s.d.vkUpdateDescriptorSets(s.device, 3, pr_writes.data(), 0, nullptr);
    return {};
}

Result<std::uint32_t> Renderer::upload_material_texture(std::uint32_t width, std::uint32_t height,
                                                        bool srgb, std::span<const std::uint8_t> rgba8) {
    auto& s = *state_;
    if (!s.device || !width || !height || rgba8.size() < std::size_t{width} * height * 4u)
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    std::size_t free_slot=s.material_textures.size();
    for (std::size_t i=1;i<s.material_textures.size();++i)
        if (!s.material_textures[i].image) { free_slot=i; break; }
    if (free_slot>=s.material_texture_limit) {
        s.set_diagnostic("Material texture budget exhausted: "+std::to_string(s.material_texture_limit)+" descriptor slots");
        return std::unexpected(SAGE2_ERROR_CAPACITY);
    }
    if (auto w = idle(); !w) return std::unexpected(w.error());

    const VkDeviceSize bytes = static_cast<VkDeviceSize>(width) * height * 4u;
    DynamicBuffer staging{};
    VK_TRY(ensure_host_buffer(s.allocator, staging, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, bytes));
    std::memcpy(staging.mapped, rgba8.data(), bytes);
    VK_TRY(vmaFlushAllocation(s.allocator, staging.allocation, 0, VK_WHOLE_SIZE));

    VulkanState::MaterialTexSlot slot{};
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    ci.extent = {width, height, 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo alloc{}; alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (auto r = vmaCreateImage(s.allocator, &ci, &alloc, &slot.image, &slot.memory, nullptr); r != VK_SUCCESS) {
        destroy_buffer(s.allocator, staging);
        return s.fail("material texture image", r);
    }
    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = slot.image; vci.viewType = VK_IMAGE_VIEW_TYPE_2D; vci.format = ci.format;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (auto r = s.d.vkCreateImageView(s.device, &vci, nullptr, &slot.view); r != VK_SUCCESS) {
        vmaDestroyImage(s.allocator, slot.image, slot.memory);
        destroy_buffer(s.allocator, staging);
        return s.fail("material texture view", r);
    }

    VK_TRY(s.d.vkResetCommandBuffer(s.command, 0));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_TRY(s.d.vkBeginCommandBuffer(s.command, &begin));
    auto b1 = image_barrier(slot.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    barriers(s, {&b1, 1});
    VkBufferImageCopy copy{}; copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; copy.imageExtent = {width, height, 1};
    s.d.vkCmdCopyBufferToImage(s.command, staging.buffer, slot.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    auto b2 = image_barrier(slot.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                            VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    barriers(s, {&b2, 1});
    VK_TRY(s.d.vkEndCommandBuffer(s.command));
    VkCommandBufferSubmitInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}; cmd.commandBuffer = s.command;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2}; submit.commandBufferInfoCount = 1; submit.pCommandBufferInfos = &cmd;
    VK_TRY(s.d.vkQueueSubmit2(s.queue, 1, &submit, VK_NULL_HANDLE));
    VK_TRY(s.d.vkQueueWaitIdle(s.queue));
    destroy_buffer(s.allocator, staging);

    slot.width=width; slot.height=height;
    for (std::size_t i=3;i<rgba8.size();i+=4) if (rgba8[i]!=255) {
        slot.alpha.resize(std::size_t{width}*height);
        for (std::size_t j=0;j<slot.alpha.size();++j) slot.alpha[j]=rgba8[j*4+3];
        break;
    }
    const std::uint32_t index=static_cast<std::uint32_t>(free_slot);
    const auto view=slot.view;
    if (free_slot==s.material_textures.size()) s.material_textures.push_back(std::move(slot));
    else s.material_textures[free_slot]=std::move(slot);

    const VkDescriptorImageInfo desc{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = s.pt_descriptor_set;
    write.dstBinding = 11;
    write.dstArrayElement = index;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    write.pImageInfo = &desc;
    s.d.vkUpdateDescriptorSets(s.device, 1, &write, 0, nullptr);
    return index;
}

Result<void> Renderer::upload_skybox(std::uint32_t width, std::uint32_t height, std::span<const float> rgba32f) {
    auto& s = *state_;
    if (!s.device || !width || !height || rgba32f.size() < std::size_t{width} * height * 4u)
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    if (auto w = idle(); !w) return w;

    if (s.skybox_view) { s.d.vkDestroyImageView(s.device, s.skybox_view, nullptr); s.skybox_view = {}; }
    if (s.skybox_image) { vmaDestroyImage(s.allocator, s.skybox_image, s.skybox_memory); s.skybox_image = {}; s.skybox_memory = {}; }

    const VkDeviceSize bytes = static_cast<VkDeviceSize>(width) * height * 4u * sizeof(float);
    DynamicBuffer staging{};
    VK_TRY(ensure_host_buffer(s.allocator, staging, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, bytes));
    std::memcpy(staging.mapped, rgba32f.data(), bytes);
    VK_TRY(vmaFlushAllocation(s.allocator, staging.allocation, 0, VK_WHOLE_SIZE));

    VkImageCreateInfo img{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    img.imageType = VK_IMAGE_TYPE_2D;
    img.format = VK_FORMAT_R32G32B32A32_SFLOAT;
    img.extent = {width, height, 1};
    img.mipLevels = img.arrayLayers = 1;
    img.samples = VK_SAMPLE_COUNT_1_BIT;
    img.tiling = VK_IMAGE_TILING_OPTIMAL;
    img.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (auto r = vmaCreateImage(s.allocator, &img, &alloc, &s.skybox_image, &s.skybox_memory, nullptr); r != VK_SUCCESS) {
        destroy_buffer(s.allocator, staging);
        return s.fail("skybox image", r);
    }

    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = s.skybox_image; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = img.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (auto r = s.d.vkCreateImageView(s.device, &view, nullptr, &s.skybox_view); r != VK_SUCCESS) {
        destroy_buffer(s.allocator, staging);
        return s.fail("skybox image view", r);
    }

    VK_TRY(s.d.vkResetCommandBuffer(s.command, 0));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_TRY(s.d.vkBeginCommandBuffer(s.command, &begin));

    auto b1 = image_barrier(s.skybox_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    barriers(s, {&b1, 1});

    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {width, height, 1};
    s.d.vkCmdCopyBufferToImage(s.command, staging.buffer, s.skybox_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

    auto b2 = image_barrier(s.skybox_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                            VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    barriers(s, {&b2, 1});
    VK_TRY(s.d.vkEndCommandBuffer(s.command));

    VkCommandBufferSubmitInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}; cmd.commandBuffer = s.command;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2}; submit.commandBufferInfoCount = 1; submit.pCommandBufferInfos = &cmd;
    VK_TRY(s.d.vkQueueSubmit2(s.queue, 1, &submit, VK_NULL_HANDLE));
    VK_TRY(s.d.vkQueueWaitIdle(s.queue));
    destroy_buffer(s.allocator, staging);

    s.skybox_width = width;
    s.skybox_height = height;
    s.lookdev_stats.skybox_width = width;
    s.lookdev_stats.skybox_height = height;
    s.lookdev_stats.accumulated_frames = 0;
    return {};
}

Result<void> Renderer::sync_geometry_buffers(Assets& assets) {
    auto& s = *state_;
    if (s.synced_geometry_revision == s.geometry_revision) return {};

    std::vector<render::GpuTriangle> all_tris;
    std::vector<render::BvhNode> all_nodes;
    std::vector<std::uint32_t> all_indices;

    assets.meshes.for_each([&](Sage2AssetHandle, const MeshAsset& asset) {
        if (!asset.gpu || asset.gpu->bvh.triangles.empty()) return;
        auto& gm = *asset.gpu;
        gm.packed_root_tri = static_cast<std::uint32_t>(all_tris.size());
        gm.packed_tri_count = static_cast<std::uint32_t>(gm.bvh.triangles.size());
        gm.packed_root_node = static_cast<std::uint32_t>(all_nodes.size());
        gm.packed_node_count = static_cast<std::uint32_t>(gm.bvh.nodes.size());
        all_tris.insert(all_tris.end(), gm.bvh.triangles.begin(), gm.bvh.triangles.end());
        all_nodes.insert(all_nodes.end(), gm.bvh.nodes.begin(), gm.bvh.nodes.end());
        all_indices.insert(all_indices.end(), gm.bvh.indices.begin(), gm.bvh.indices.end());
    });

    s.lookdev_stats.total_triangles = static_cast<std::uint32_t>(all_tris.size());
    s.lookdev_stats.total_bvh_nodes = static_cast<std::uint32_t>(all_nodes.size());

    if (all_tris.empty()) all_tris.emplace_back();
    if (all_nodes.empty()) all_nodes.emplace_back();
    if (all_indices.empty()) all_indices.push_back(0);

    VK_TRY(ensure_host_buffer(s.allocator, s.triangles_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                              all_tris.size() * sizeof(render::GpuTriangle)));
    std::memcpy(s.triangles_ssbo.mapped, all_tris.data(), all_tris.size() * sizeof(render::GpuTriangle));
    VK_TRY(vmaFlushAllocation(s.allocator, s.triangles_ssbo.allocation, 0, VK_WHOLE_SIZE));

    VK_TRY(ensure_host_buffer(s.allocator, s.nodes_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                              all_nodes.size() * sizeof(render::BvhNode)));
    std::memcpy(s.nodes_ssbo.mapped, all_nodes.data(), all_nodes.size() * sizeof(render::BvhNode));
    VK_TRY(vmaFlushAllocation(s.allocator, s.nodes_ssbo.allocation, 0, VK_WHOLE_SIZE));

    VK_TRY(ensure_host_buffer(s.allocator, s.indices_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                              all_indices.size() * sizeof(std::uint32_t)));
    std::memcpy(s.indices_ssbo.mapped, all_indices.data(), all_indices.size() * sizeof(std::uint32_t));
    VK_TRY(vmaFlushAllocation(s.allocator, s.indices_ssbo.allocation, 0, VK_WHOLE_SIZE));

    s.synced_geometry_revision = s.geometry_revision;
    s.lookdev_stats.accumulated_frames = 0;
    return {};
}

Result<void> Renderer::attach(std::uint64_t surface, Assets& assets, Scene& scene) {
    auto& s = *state_;
    if (s.surface || !surface || s.lost) return std::unexpected(SAGE2_GRAPHICS_STATE);
    s.surface = reinterpret_cast<VkSurfaceKHR>(static_cast<std::uintptr_t>(surface));
    if (!s.device) { const auto result = device(); if (!result) { s.surface = {}; return result; } }
    VkBool32 supported{}; VK_TRY(s.i.vkGetPhysicalDeviceSurfaceSupportKHR(s.physical, s.family, s.surface, &supported));
    if (!supported) { s.surface = {}; return s.fail("Replacement surface cannot use this present queue", VK_ERROR_FEATURE_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED); }
    if (s.owned_assets.empty()) { const auto result = demo(assets, scene); if (!result) return result; }
    ++s.stats.surface_attaches; s.dirty = true; return {};
}

Result<void> Renderer::idle() {
    auto& s = *state_;
    if (s.device) { const auto result = s.d.vkDeviceWaitIdle(s.device); if (result != VK_SUCCESS) return s.fail("vkDeviceWaitIdle", result); }
    return {};
}

// One frame in flight: its fence covers every buffer the world writes.
void Renderer::idle_for_world() noexcept {
    auto& s = *state_;
    if (s.device && s.fence && !s.lost) (void)s.d.vkWaitForFences(s.device, 1, &s.fence, VK_TRUE, UINT64_MAX);
}
void Renderer::attach_world(world::World* world) {
    auto& s = *state_;
    s.drop_world_renderer();
    if (world && !s.world) { // borrow the hybrid mode; the user's choice comes back with the scene
        s.mode_before_world = s.render_settings.render_mode;
        s.render_settings.render_mode = s.lighting.settings().rt_enabled ? SAGE2_RENDER_MODE_HYBRID_RT_ON : SAGE2_RENDER_MODE_HYBRID_RT_OFF;
    } else if (!world && s.world) {
        s.render_settings.render_mode = s.mode_before_world;
    }
    s.cube_world = nullptr; // the next world may get the same address
    s.world = world; // GPU side is created on the first draw, once a device exists
}
void Renderer::set_world_camera(world::WorldPos camera) noexcept { state_->world_camera = camera; }
void Renderer::set_fields(world::FieldBus* fields) noexcept { state_->fields = fields; }

namespace {
// Where the gizmo sits: the centre of the entity's bounds, or its origin when it draws nothing. Relative to `eye`.
bool gizmo_pivot(const Assets& assets, const Scene& scene, Sage2Entity entity, const PrecisePosition& eye, math::Vec3& out) {
    if (entity == 0 || entity == SAGE2_INVALID_ENTITY || !scene.transform(entity)) return false;
    const math::Mat4 model = scene.relative_matrix(entity, eye);
    out = {model.m[12], model.m[13], model.m[14]};
    const auto rend = scene.renderable(entity);
    if (!rend) return true;
    const auto mesh = assets.meshes.get(rend->mesh);
    if (!mesh || !(*mesh)->gpu || (*mesh)->gpu->bvh.triangles.empty()) return true;
    const auto& bvh = (*mesh)->gpu->bvh;
    math::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (int c = 0; c < 8; ++c) {
        const math::Vec3 p = math::transform_point(model, {c & 1 ? bvh.bounds_max.x : bvh.bounds_min.x, c & 2 ? bvh.bounds_max.y : bvh.bounds_min.y,
                                                           c & 4 ? bvh.bounds_max.z : bvh.bounds_min.z});
        lo = math::min3(lo, p); hi = math::max3(hi, p);
    }
    out = (lo + hi) * 0.5f;
    return true;
}
float gizmo_length(math::Vec3 pivot, float scale) noexcept {
    return std::max(0.15f, math::length(pivot) * 0.16f * std::clamp(scale, 0.25f, 4.0f));
}
GpuGizmoOverlay gizmo_overlay(const Assets& assets, const Scene& scene, const Sage2ViewportOverlay& ov, const PrecisePosition& eye,
                              math::Vec3 right, math::Vec3 up, math::Vec3 forward, float focal, float aspect) {
    GpuGizmoOverlay g{};
    math::Vec3 pivot{};
    if (ov.gizmo_mode == SAGE2_GIZMO_MODE_NONE || !gizmo_pivot(assets, scene, ov.selected_entity, eye, pivot)) return g;
    const auto put = [](float (&to)[4], math::Vec3 v, float w) { to[0] = v.x; to[1] = v.y; to[2] = v.z; to[3] = w; };
    put(g.cam_right, right, focal); put(g.cam_up, up, aspect); put(g.cam_forward, forward, gizmo_length(pivot, ov.gizmo_scale));
    g.pivot[0] = pivot.x; g.pivot[1] = pivot.y; g.pivot[2] = pivot.z; // the camera is at zero
    g.mode = ov.gizmo_mode; g.hovered_axis = ov.hovered_axis; g.active_axis = ov.active_axis;
    return g;
}
} // namespace

PrecisePosition Renderer::eye() const noexcept {
    const auto& f = state_->camera.position;
    const auto& d = state_->world_camera;
    if (static_cast<float>(d.x) == f.x && static_cast<float>(d.y) == f.y && static_cast<float>(d.z) == f.z) return {d.x, d.y, d.z};
    return {f.x, f.y, f.z};
}

Result<void> Renderer::ensure_world_renderer() {
    auto& s = *state_;
    const std::uint32_t budget = s.world->settings().vram_page_budget;
    if (s.world_renderer && s.world_renderer->page_budget() >= budget) return {};
    s.drop_world_renderer();
    if (!s.device_features_first_instance) return s.fail("The streamed world needs drawIndirectFirstInstance", VK_ERROR_FEATURE_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
    const render::WorldShadersSpv spv{
        world_reset_compute, world_expand_compute, world_args_compute, world_shadow_cull_compute, world_ground_page_compute, world_field_wind_compute, world_field_marks_compute, world_fog_scatter_compute, world_fog_integrate_compute,
        world_air_move_compute, world_air_gather_compute, world_air_solve_compute, world_air_settle_compute,
        world_shadow_vertex, world_card_vertex, world_card_fragment, world_card_shadow_vertex, world_card_shadow_fragment,
        {visbuf_clear_compute, world_visbuf_cull_pass1_compute, visbuf_prep_pass2_compute, world_visbuf_cull_pass2_compute,
         visbuf_hw_vertex, visbuf_hw_fragment, visbuf_sw_raster_compute, visbuf_hiz_compute, visbuf_shade_compute},
        {world_lighting_gbuffer_compute, world_lighting_eval_compute,
         world_lighting_svgf_temporal_compute, world_lighting_svgf_atrous_compute, lighting_taa_compute},
        {bloom_take_compute, bloom_shrink_compute, bloom_grow_compute, bloom_give_compute},
        {world_cloud_shape_compute, world_cloud_detail_compute, world_cloud_shadow_compute, world_cloud_sky_compute, world_cloud_dome_compute, world_cloud_view_compute},
        {world_sea_rows_compute, world_sea_columns_compute, world_sea_surface_compute, world_sea_slopes_compute, world_sea_texels_compute},
        {world_near_prepare_compute, world_near_push_compute, world_near_flow_compute, world_near_show_compute, world_near_slopes_compute,
         {world_spray_born_compute, world_spray_args_compute, world_spray_clear_compute, world_spray_step_compute, world_spray_link_compute, world_spray_press_compute,
          world_spray_shift_compute, world_spray_settle_compute, world_spray_land_compute, world_spray_light_compute, world_spray_vertex, world_spray_fragment}},
        {world_cloth_begin_compute, world_cloth_step_compute, world_cloth_finish_compute}, world_cloth_vertex, world_cloth_fragment, world_cloth_shadow_vertex,
        {world_mirror_cull_compute, world_mirror_vertex, world_mirror_fragment, world_mirror_card_vertex, world_mirror_card_fragment, world_mirror_cloth_vertex, world_mirror_shade_compute},
        s.rgba32f_blend ? VK_FORMAT_R32G32B32A32_SFLOAT : VK_FORMAT_UNDEFINED};
    auto next = std::make_unique<render::WorldRenderer>();
    if (!next->initialize(s.device, &s.d, s.allocator, s.pipeline_cache, spv, s.world->jobs(), budget, kAtmoSkyWidth, kAtmoSkyHeight))
        return s.fail("initialize M8 world renderer");
    s.world_renderer = std::move(next);
    s.world->set_sink(s.world_renderer.get());
    return {};
}

void Renderer::clear_swapchain() {
    auto& s = *state_; if (!s.device) return;
    for (auto view : s.views) s.d.vkDestroyImageView(s.device, view, nullptr);
    for (auto semaphore : s.ready) s.d.vkDestroySemaphore(s.device, semaphore, nullptr);
    s.views.clear(); s.ready.clear(); s.images.clear(); s.initialized.clear();
    if (s.depth_view) s.d.vkDestroyImageView(s.device, s.depth_view, nullptr);
    if (s.depth) vmaDestroyImage(s.allocator, s.depth, s.depth_memory);
    if (s.readback) vmaDestroyBuffer(s.allocator, s.readback, s.readback_memory);
    if (s.chain) s.d.vkDestroySwapchainKHR(s.device, s.chain, nullptr);
    s.depth_view = {}; s.depth = {}; s.depth_memory = {}; s.readback = {}; s.readback_memory = {}; s.mapped_readback = nullptr;
    s.chain = {}; s.extent = {}; s.depth_initialized = false; s.pixels.clear();
}

Result<void> Renderer::detach() {
    const auto result = idle(); clear_swapchain(); state_->surface = {}; return result;
}

Result<void> Renderer::demo(Assets& assets, Scene& scene) {
    auto& s = *state_;
    const auto make = [&](std::uint64_t guid, Sage2AssetType type, std::uint64_t bytes) -> Result<Sage2AssetHandle> {
        auto value = assets.create(guid, type, {bytes, 0}); if (value) s.owned_assets.push_back(*value); return value;
    };
    auto mh = make(0x5341474532000001, SAGE2_ASSET_MESH, sizeof(triangle)); if (!mh) return std::unexpected(mh.error());
    auto th = make(0x5341474532000002, SAGE2_ASSET_TEXTURE, 4); if (!th) return std::unexpected(th.error());
    auto sh = make(0x5341474532000003, SAGE2_ASSET_SHADER, sizeof(triangle_vertex) + sizeof(triangle_fragment)); if (!sh) return std::unexpected(sh.error());
    s.mesh_handle = *mh; s.texture_handle = *th; s.shader_handle = *sh;
    auto mesh = std::make_shared<GpuMesh>(); mesh->state = state_;
    mesh->bvh = render::build_bvh(render::make_demo_triangle_3d());
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; buffer.size = sizeof(triangle); buffer.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    VmaAllocationCreateInfo memory{}; memory.usage = VMA_MEMORY_USAGE_AUTO; memory.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo mapped{}; VK_TRY(vmaCreateBuffer(s.allocator, &buffer, &memory, &mesh->buffer, &mesh->memory, &mapped));
    std::memcpy(mapped.pMappedData, triangle.data(), sizeof(triangle)); VK_TRY(vmaFlushAllocation(s.allocator, mesh->memory, 0, VK_WHOLE_SIZE));
    (*assets.meshes.edit(*mh))->gpu = mesh;
    ++s.geometry_revision;

    auto texture = std::make_shared<GpuTexture>(); texture->state = state_;
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; image.imageType = VK_IMAGE_TYPE_2D; image.format = VK_FORMAT_R8G8B8A8_UNORM;
    image.extent = {1, 1, 1}; image.mipLevels = image.arrayLayers = 1; image.samples = VK_SAMPLE_COUNT_1_BIT; image.tiling = VK_IMAGE_TILING_OPTIMAL;
    image.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    memory = {}; memory.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VK_TRY(vmaCreateImage(s.allocator, &image, &memory, &texture->image, &texture->memory, nullptr));
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; view.image = texture->image; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = image.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; VK_TRY(s.d.vkCreateImageView(s.device, &view, nullptr, &texture->view));
    (*assets.textures.edit(*th))->gpu = texture;
    auto shader = std::make_shared<GpuShader>(); shader->state = state_; (*assets.shaders.edit(*sh))->gpu = shader;
    VK_TRY(s.d.vkResetCommandBuffer(s.command, 0));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_TRY(s.d.vkBeginCommandBuffer(s.command, &begin));
    auto barrier = image_barrier(texture->image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    barriers(s, {&barrier, 1});
    const VkClearColorValue white{{1,1,1,1}}; const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    s.d.vkCmdClearColorImage(s.command, texture->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &white, 1, &range);
    barrier = image_barrier(texture->image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    barriers(s, {&barrier, 1}); VK_TRY(s.d.vkEndCommandBuffer(s.command));
    VkCommandBufferSubmitInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}; cmd.commandBuffer = s.command;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2}; submit.commandBufferInfoCount = 1; submit.pCommandBufferInfos = &cmd;
    VK_TRY(s.d.vkQueueSubmit2(s.queue, 1, &submit, VK_NULL_HANDLE)); VK_TRY(s.d.vkQueueWaitIdle(s.queue));
    const VkDescriptorImageInfo sampled{VK_NULL_HANDLE, texture->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo sampler{s.sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    std::array<VkWriteDescriptorSet,2> writes{};
    for (auto& write : writes) { write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; write.dstSet = s.descriptor_set; write.descriptorCount = 1; }
    writes[0].dstBinding = 0; writes[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; writes[0].pImageInfo = &sampled;
    writes[1].dstBinding = 1; writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER; writes[1].pImageInfo = &sampler;
    s.d.vkUpdateDescriptorSets(s.device, 2, writes.data(), 0, nullptr);
    for (int n = 0; n < 2; ++n) {
        auto material = make(0x5341474532000004 + n, SAGE2_ASSET_MATERIAL, sizeof(GpuMaterial));
        if (!material) return std::unexpected(material.error());
        auto payload = std::make_shared<GpuMaterial>(); payload->texture = *th; payload->shader = *sh;
        payload->tint = n == 0 ? std::array<float,4>{1,1,1,1} : std::array<float,4>{.03f,.03f,.03f,1};
        payload->pbr.base_color[0] = n == 0 ? 0.85f : 0.18f;
        payload->pbr.base_color[1] = n == 0 ? 0.32f : 0.42f;
        payload->pbr.base_color[2] = n == 0 ? 0.25f : 0.78f;
        payload->pbr.base_color[3] = 1.0f;
        payload->pbr.roughness = n == 0 ? 0.35f : 0.65f;
        (*assets.materials.edit(*material))->gpu = std::move(payload);
        auto entity = scene.create(); if (!entity) return std::unexpected(entity.error()); s.owned_entities.push_back(*entity);
        auto transform = identity_transform; transform.position.z = n == 0 ? .75f : .25f;
        (void)scene.set_transform(*entity, transform); (void)scene.set_renderable(*entity, {*mh, *material});
    }
    return {};
}

Result<void> Renderer::pipeline(Assets& assets) {
    auto& s = *state_;
    const auto record = assets.shaders.get(s.shader_handle);
    if (record && (*record)->gpu) {
        auto& shader = *(*record)->gpu;
        if (!shader.pipeline || s.pipeline_format != s.format) {
            if (shader.pipeline) { s.d.vkDestroyPipeline(s.device, shader.pipeline, nullptr); shader.pipeline = {}; }
            std::array<VkShaderModule, 2> modules{};
            VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            module.codeSize = sizeof(triangle_vertex); module.pCode = triangle_vertex;
            VK_TRY(s.d.vkCreateShaderModule(s.device, &module, nullptr, &modules[0]));
            module.codeSize = sizeof(triangle_fragment); module.pCode = triangle_fragment;
            const auto created = s.d.vkCreateShaderModule(s.device, &module, nullptr, &modules[1]);
            if (created != VK_SUCCESS) { s.d.vkDestroyShaderModule(s.device, modules[0], nullptr); return s.fail("fragment shader module", created); }
            std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
            for (int n=0;n<2;++n) { stages[n].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stages[n].module = modules[n]; }
            stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].pName = triangle_vertex_entry;
            stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].pName = triangle_fragment_entry;
            VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
            const std::array<VkVertexInputAttributeDescription, 3> attributes{{{0,0,VK_FORMAT_R32G32_SFLOAT,offsetof(Vertex,position)},
                {1,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Vertex,color)}, {2,0,VK_FORMAT_R32G32_SFLOAT,offsetof(Vertex,uv)}}};
            VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            vertex.vertexBindingDescriptionCount = 1; vertex.pVertexBindingDescriptions = &binding; vertex.vertexAttributeDescriptionCount = 3; vertex.pVertexAttributeDescriptions = attributes.data();
            VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; viewport.viewportCount = viewport.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; raster.polygonMode = VK_POLYGON_MODE_FILL; raster.cullMode = VK_CULL_MODE_NONE; raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; raster.lineWidth = 1;
            VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO}; depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE; depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
            VkPipelineColorBlendAttachmentState color{}; color.colorWriteMask = 15;
            VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; blend.attachmentCount = 1; blend.pAttachments = &color;
            const std::array<VkDynamicState, 2> dynamics{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; dynamic.dynamicStateCount = 2; dynamic.pDynamicStates = dynamics.data();
            VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO}; rendering.colorAttachmentCount = 1; rendering.pColorAttachmentFormats = &s.format; rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
            VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; pipeline.pNext = &rendering;
            pipeline.stageCount = 2; pipeline.pStages = stages.data(); pipeline.pVertexInputState = &vertex; pipeline.pInputAssemblyState = &assembly;
            pipeline.pViewportState = &viewport; pipeline.pRasterizationState = &raster; pipeline.pMultisampleState = &samples;
            pipeline.pDepthStencilState = &depth; pipeline.pColorBlendState = &blend; pipeline.pDynamicState = &dynamic; pipeline.layout = s.pipeline_layout;
            const auto result = s.d.vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &shader.pipeline);
            for (auto value : modules) s.d.vkDestroyShaderModule(s.device, value, nullptr);
            if (result != VK_SUCCESS) return s.fail("dynamic rendering pipeline", result);
            s.pipeline_format = s.format;
        }
    }
    if (s.lookdev_ready && (!s.pt_pipeline || !s.post_pipeline || !s.present_pipeline ||
                            !s.atmo_trans_pipeline || !s.atmo_sky_pipeline || !s.atmo_aerial_pipeline ||
                            !s.overlay_sdf_pipeline || !s.overlay_text_pipeline ||
                            s.present_pipeline_format != s.format)) {
        return build_lookdev_pipelines(s.pt_spv, s.post_spv, s.pv_spv, s.pf_spv,
                                       s.atmo_trans_spv, s.atmo_sky_spv, s.atmo_aerial_spv,
                                       s.ov_sdf_v_spv, s.ov_sdf_f_spv, s.ov_txt_v_spv, s.ov_txt_f_spv);
    }
    return {};
}

Result<void> Renderer::swapchain(std::uint32_t width, std::uint32_t height, Assets& assets) {
    auto& s = *state_;
    const auto waited = idle(); if (!waited) return waited;
    clear_swapchain();
    VkSurfaceCapabilitiesKHR caps{};
    auto result = s.i.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s.physical, s.surface, &caps);
    if (result == VK_ERROR_SURFACE_LOST_KHR) return s.fail("surface capabilities lost", result, SAGE2_GRAPHICS_SURFACE_LOST);
    if (result != VK_SUCCESS) return s.fail("surface capabilities", result);
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) return s.fail("Swapchain readback capability required", VK_ERROR_FEATURE_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
    s.extent = caps.currentExtent.width != UINT32_MAX ? caps.currentExtent : VkExtent2D{
        std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width), std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height)};
    if (!s.extent.width || !s.extent.height) return {};
    if (std::uint64_t{s.extent.width} * s.extent.height * 4 > UINT32_MAX) return s.fail("Readback extent exceeds ABI capacity", VK_ERROR_OUT_OF_DEVICE_MEMORY, SAGE2_ERROR_CAPACITY);
    std::uint32_t count{}; VK_TRY(s.i.vkGetPhysicalDeviceSurfaceFormatsKHR(s.physical, s.surface, &count, nullptr));
    std::vector<VkSurfaceFormatKHR> formats(count); VK_TRY(s.i.vkGetPhysicalDeviceSurfaceFormatsKHR(s.physical, s.surface, &count, formats.data()));
    auto selected = std::find_if(formats.begin(), formats.end(), [](const auto& value) { return value.format == VK_FORMAT_B8G8R8A8_SRGB && value.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR; });
    if (selected == formats.end()) selected = std::find_if(formats.begin(), formats.end(), [](const auto& value) { return value.format == VK_FORMAT_R8G8B8A8_SRGB || value.format == VK_FORMAT_R8G8B8A8_UNORM || value.format == VK_FORMAT_B8G8R8A8_UNORM; });
    if (selected == formats.end()) return s.fail("RGBA8/BGRA8 surface format required", VK_ERROR_FORMAT_NOT_SUPPORTED, SAGE2_GRAPHICS_UNSUPPORTED);
    s.format = selected->format;
    VkSwapchainCreateInfoKHR create{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR}; create.surface = s.surface;
    create.minImageCount = caps.minImageCount + 1; if (caps.maxImageCount) create.minImageCount = std::min(create.minImageCount, caps.maxImageCount);
    create.imageFormat = s.format; create.imageColorSpace = selected->colorSpace; create.imageExtent = s.extent; create.imageArrayLayers = 1;
    create.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT; create.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    create.preTransform = caps.currentTransform; create.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & create.compositeAlpha)) create.compositeAlpha = static_cast<VkCompositeAlphaFlagBitsKHR>(caps.supportedCompositeAlpha & (~caps.supportedCompositeAlpha + 1));
    create.presentMode = VK_PRESENT_MODE_FIFO_KHR; create.clipped = VK_TRUE;
    // Under FIFO a lightly loaded GPU lowers its clock until the work fills the refresh interval,
    // so pass timings say nothing about cost. Profiling runs opt out of vsync explicitly.
    if (const char* unlocked = std::getenv("SAGE2_PRESENT_IMMEDIATE"); unlocked && *unlocked == '1') {
        std::uint32_t modes{}; VK_TRY(s.i.vkGetPhysicalDeviceSurfacePresentModesKHR(s.physical, s.surface, &modes, nullptr));
        std::vector<VkPresentModeKHR> available(modes); VK_TRY(s.i.vkGetPhysicalDeviceSurfacePresentModesKHR(s.physical, s.surface, &modes, available.data()));
        if (std::find(available.begin(), available.end(), VK_PRESENT_MODE_IMMEDIATE_KHR) != available.end()) create.presentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
    VK_TRY(s.d.vkCreateSwapchainKHR(s.device, &create, nullptr, &s.chain));
    VK_TRY(s.d.vkGetSwapchainImagesKHR(s.device, s.chain, &count, nullptr)); s.images.resize(count);
    VK_TRY(s.d.vkGetSwapchainImagesKHR(s.device, s.chain, &count, s.images.data()));
    s.initialized.assign(count, false);
    for (auto image : s.images) {
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; view.image = image; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = s.format; view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView value{}; VK_TRY(s.d.vkCreateImageView(s.device, &view, nullptr, &value)); s.views.push_back(value);
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VkSemaphore ready{};
        VK_TRY(s.d.vkCreateSemaphore(s.device, &semaphore, nullptr, &ready)); s.ready.push_back(ready);
    }
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; image.imageType = VK_IMAGE_TYPE_2D; image.format = VK_FORMAT_D32_SFLOAT;
    image.extent = {s.extent.width, s.extent.height, 1}; image.mipLevels = image.arrayLayers = 1; image.samples = VK_SAMPLE_COUNT_1_BIT; image.tiling = VK_IMAGE_TILING_OPTIMAL; image.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    VmaAllocationCreateInfo memory{}; memory.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VK_TRY(vmaCreateImage(s.allocator, &image, &memory, &s.depth, &s.depth_memory, nullptr));
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; view.image = s.depth; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = image.format; view.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    VK_TRY(s.d.vkCreateImageView(s.device, &view, nullptr, &s.depth_view));
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; buffer.size = std::uint64_t{s.extent.width} * s.extent.height * 4; buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    memory.usage = VMA_MEMORY_USAGE_AUTO; memory.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo mapped{}; VK_TRY(vmaCreateBuffer(s.allocator, &buffer, &memory, &s.readback, &s.readback_memory, &mapped)); s.mapped_readback = mapped.pMappedData;
    const auto built = pipeline(assets); if (!built) return built;
    ++s.stats.swapchain_rebuilds; s.dirty = false; return {};
}

// Tonemaps `post` into the effects' buffer and runs the enabled techniques. Returns what the
// final composite samples, already bound in present_fx_set.
static Result<render::GraphResourceId> record_effects(VulkanState& s, render::RenderGraph& rg, render::GraphResourceId post,
                                                      render::GraphPassRecordFn present, void* tonemap, const render::FxFrame& frame) {
    const auto pass = rg.add_pass("PresentTonemap", render::GraphPassKind::Raster, render::GraphQueueKind::Graphics, present, tonemap);
    (void)rg.use(pass, post, render::GraphAccess::FragmentSampledRead);
    (void)rg.use(pass, s.fx.target(rg), render::GraphAccess::ColorAttachmentWrite);
    if (const auto r = s.fx.record(rg, frame); r != SAGE2_OK) {
        s.set_diagnostic("ReShade FX recording failed: " + rg.last_error());
        return std::unexpected(r);
    }
    const VkDescriptorImageInfo image{VK_NULL_HANDLE, s.fx.output_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo sampler{s.accum_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    const VkDescriptorBufferInfo gizmo{s.gizmo_ubo.buffer, 0, sizeof(GpuGizmoOverlay)};
    std::array<VkWriteDescriptorSet, 3> w{};
    for (std::uint32_t i = 0; i < 3; ++i) { w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w[i].dstSet = s.present_fx_set; w[i].dstBinding = i; w[i].descriptorCount = 1; }
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; w[0].pImageInfo = &image;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER; w[1].pImageInfo = &sampler;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; w[2].pBufferInfo = &gizmo;
    s.d.vkUpdateDescriptorSets(s.device, 3, w.data(), 0, nullptr);
    return s.fx.output();
}

Result<void> Renderer::draw_pathtrace(Assets& assets, Scene& scene, std::uint32_t index, bool capture,
                                      Sage2GraphicsFrame& frame) {
    auto& s = *state_;
    const float scale = std::clamp(s.render_settings.render_scale, 0.25f, 1.0f);
    const std::uint32_t rw = std::max(1u, static_cast<std::uint32_t>(std::round(static_cast<float>(s.extent.width) * scale)));
    const std::uint32_t rh = std::max(1u, static_cast<std::uint32_t>(std::round(static_cast<float>(s.extent.height) * scale)));
    if (auto r = ensure_accum_image(rw, rh); !r) return r;
    if (auto r = sync_geometry_buffers(assets); !r) return r;

    // Extract active EnTT view<Transform, Renderable> directly through typed AssetPools.
    std::vector<GpuEntityEntry> gpu_entities;
    std::vector<GpuTransformPair> gpu_transforms;
    std::vector<GpuPbrMaterial> gpu_materials;
    std::uint32_t selected_gpu_idx = 0xFFFFFFFFu;

    auto view = scene.registry().view<Transform, Renderable>();
    for (auto entity : view) {
        const auto& binding = view.get<Renderable>(entity);
        const auto& transform = view.get<Transform>(entity);
        const auto mesh = assets.meshes.get(binding.mesh);
        const auto material = assets.materials.get(binding.material);
        if (!mesh || !material || !(*mesh)->gpu || (*mesh)->gpu->packed_tri_count == 0) continue;

        const auto& gm = *(*mesh)->gpu;
        const math::Mat4 model = scene.world_matrix(entity);
        const math::Mat4 inv_model = math::mat4_inverse(model);

        // Compute tight world-space AABB from local BVH bounds corners for TLAS culling.
        const math::Vec3 lmin = gm.bvh.bounds_min;
        const math::Vec3 lmax = gm.bvh.bounds_max;
        math::Vec3 wmin{1e30f, 1e30f, 1e30f};
        math::Vec3 wmax{-1e30f, -1e30f, -1e30f};
        for (int cx = 0; cx < 2; ++cx) {
            for (int cy = 0; cy < 2; ++cy) {
                for (int cz = 0; cz < 2; ++cz) {
                    const math::Vec3 corner{cx ? lmax.x : lmin.x, cy ? lmax.y : lmin.y, cz ? lmax.z : lmin.z};
                    const math::Vec3 wp = math::transform_point(model, corner);
                    wmin = math::min3(wmin, wp);
                    wmax = math::max3(wmax, wp);
                }
            }
        }

        const std::uint32_t idx_entry = static_cast<std::uint32_t>(gpu_entities.size());
        if (entity == s.viewport_overlay.selected_entity && s.viewport_overlay.show_outline != 0u) selected_gpu_idx = idx_entry;
        GpuEntityEntry entry{};
        entry.root_tri = gm.packed_root_tri;
        entry.tri_count = gm.packed_tri_count;
        entry.root_node = gm.packed_root_node;
        entry.node_count = gm.packed_node_count;
        entry.transform_idx = idx_entry;
        entry.material_idx = idx_entry;
        entry.world_min[0] = wmin.x; entry.world_min[1] = wmin.y; entry.world_min[2] = wmin.z; entry.world_min[3] = 0.0f;
        entry.world_max[0] = wmax.x; entry.world_max[1] = wmax.y; entry.world_max[2] = wmax.z; entry.world_max[3] = 0.0f;
        gpu_entities.push_back(entry);

        GpuTransformPair xf{};
        std::memcpy(xf.model, model.m, sizeof(xf.model));
        std::memcpy(xf.inv_model, inv_model.m, sizeof(xf.inv_model));
        gpu_transforms.push_back(xf);

        GpuPbrMaterial mat{};
        if ((*material)->gpu) {
            const auto& gm_mat = *(*material)->gpu;
            const auto& p = gm_mat.pbr;
            std::memcpy(mat.base_color, p.base_color, sizeof(mat.base_color));
            std::memcpy(mat.emission, p.emission, sizeof(mat.emission));
            std::memcpy(mat.absorption, p.absorption, sizeof(mat.absorption));
            mat.metallic = p.metallic;
            mat.roughness = p.roughness;
            mat.ior = p.ior;
            mat.base_color_tex = gm_mat.base_color_tex;
            mat.mr_tex = gm_mat.mr_tex;
            mat.normal_tex = gm_mat.normal_tex;
            mat.flags = p.flags;
            mat.emissive_tex=gm_mat.emissive_tex; mat.occlusion_tex=gm_mat.occlusion_tex;
            mat.transmission_tex=gm_mat.transmission_tex; mat.alpha_mode=gm_mat.alpha_mode;
            mat.alpha_cutoff=gm_mat.alpha_cutoff; mat.normal_scale=gm_mat.normal_scale;
            mat.occlusion_strength=gm_mat.occlusion_strength; mat.transmission=gm_mat.transmission;
            mat.double_sided=gm_mat.double_sided;
        }
        gpu_materials.push_back(mat);
    }

    const std::uint32_t entity_count = static_cast<std::uint32_t>(gpu_entities.size());
    s.lookdev_stats.active_instances = entity_count;

    // Detect any scene/camera/material/settings/fog/atmosphere change to reset progressive accumulation cleanly.
    std::uint64_t scene_hash = fnv1a_bytes(&s.camera, sizeof(s.camera));
    scene_hash = fnv1a_bytes(&s.render_settings, sizeof(s.render_settings), scene_hash);
    scene_hash = fnv1a_bytes(&s.post_settings.fog_density, sizeof(float) * 2, scene_hash);
    scene_hash = fnv1a_bytes(&s.post_settings.fog_enabled, sizeof(std::uint32_t), scene_hash);
    scene_hash = fnv1a_bytes(&s.atmosphere_settings, sizeof(s.atmosphere_settings), scene_hash);
    if (!gpu_entities.empty()) scene_hash = fnv1a_bytes(gpu_entities.data(), gpu_entities.size() * sizeof(GpuEntityEntry), scene_hash);
    if (!gpu_transforms.empty()) scene_hash = fnv1a_bytes(gpu_transforms.data(), gpu_transforms.size() * sizeof(GpuTransformPair), scene_hash);
    if (!gpu_materials.empty()) scene_hash = fnv1a_bytes(gpu_materials.data(), gpu_materials.size() * sizeof(GpuPbrMaterial), scene_hash);
    if (scene_hash != s.last_scene_hash) {
        s.lookdev_stats.accumulated_frames = 0;
        s.last_scene_hash = scene_hash;
    }

    if (gpu_entities.empty()) gpu_entities.emplace_back();
    if (gpu_transforms.empty()) gpu_transforms.emplace_back();
    if (gpu_materials.empty()) gpu_materials.emplace_back();

    VK_TRY(ensure_host_buffer(s.allocator, s.entities_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, gpu_entities.size() * sizeof(GpuEntityEntry)));
    std::memcpy(s.entities_ssbo.mapped, gpu_entities.data(), gpu_entities.size() * sizeof(GpuEntityEntry));
    VK_TRY(vmaFlushAllocation(s.allocator, s.entities_ssbo.allocation, 0, VK_WHOLE_SIZE));

    VK_TRY(ensure_host_buffer(s.allocator, s.transforms_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, gpu_transforms.size() * sizeof(GpuTransformPair)));
    std::memcpy(s.transforms_ssbo.mapped, gpu_transforms.data(), gpu_transforms.size() * sizeof(GpuTransformPair));
    VK_TRY(vmaFlushAllocation(s.allocator, s.transforms_ssbo.allocation, 0, VK_WHOLE_SIZE));

    VK_TRY(ensure_host_buffer(s.allocator, s.materials_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, gpu_materials.size() * sizeof(GpuPbrMaterial)));
    std::memcpy(s.materials_ssbo.mapped, gpu_materials.data(), gpu_materials.size() * sizeof(GpuPbrMaterial));
    VK_TRY(vmaFlushAllocation(s.allocator, s.materials_ssbo.allocation, 0, VK_WHOLE_SIZE));

    // Camera UBO (physical lens FOV + thin-lens aperture from legacy SAGE)
    const math::Mat4 cam_xf = math::camera_transform(
        {s.camera.position.x, s.camera.position.y, s.camera.position.z},
        s.camera.yaw_deg, s.camera.pitch_deg);
    const float fov_y = math::resolve_fov_y_deg(s.camera.fov_y_deg, s.camera.focal_length_mm);
    const float focal_len = 1.0f / std::tan(fov_y * 0.5f * math::kDegToRad);
    float aperture_radius = 0.0f;
    if (s.camera.aperture_fstop > 0.5f) {
        const float f_mm = s.camera.focal_length_mm > 1e-3f ? s.camera.focal_length_mm : (12.0f / std::tan(fov_y * 0.5f * math::kDegToRad));
        aperture_radius = 0.5f * (f_mm * 0.001f) / s.camera.aperture_fstop;
    }

    GpuCameraParams cam_ubo{};
    cam_ubo.right[0] = cam_xf.m[0];   cam_ubo.right[1] = cam_xf.m[1];   cam_ubo.right[2] = cam_xf.m[2];
    cam_ubo.up[0] = cam_xf.m[4];      cam_ubo.up[1] = cam_xf.m[5];      cam_ubo.up[2] = cam_xf.m[6];
    cam_ubo.forward[0] = -cam_xf.m[8];cam_ubo.forward[1] = -cam_xf.m[9];cam_ubo.forward[2] = -cam_xf.m[10];
    cam_ubo.origin[0] = cam_xf.m[12]; cam_ubo.origin[1] = cam_xf.m[13]; cam_ubo.origin[2] = cam_xf.m[14];
    cam_ubo.focal_length = focal_len;
    cam_ubo.aperture_radius = aperture_radius;
    cam_ubo.focus_distance = std::max(s.camera.focus_distance_m, 0.1f);
    cam_ubo.aspect = static_cast<float>(rw) / static_cast<float>(rh);
    cam_ubo.near_plane=std::max(s.camera.near_plane,0.0f);
    cam_ubo.far_plane=std::max(s.camera.far_plane,cam_ubo.near_plane+0.001f);
    std::memcpy(s.camera_ubo.mapped, &cam_ubo, sizeof(cam_ubo));
    VK_TRY(vmaFlushAllocation(s.allocator, s.camera_ubo.allocation, 0, VK_WHOLE_SIZE));

    GpuRenderParams ren_ubo{};
    ren_ubo.rays_per_pixel = std::clamp(s.render_settings.rays_per_pixel, 1u, 32u);
    ren_ubo.bounces_per_ray = std::clamp(s.render_settings.bounces_per_ray, 1u, 16u);
    ren_ubo.accumulated_frames = static_cast<std::uint32_t>(std::min<std::uint64_t>(s.lookdev_stats.accumulated_frames, UINT32_MAX));
    ren_ubo.entity_count = entity_count;
    ren_ubo.debug_mode = s.render_settings.debug_mode;
    ren_ubo.aabb_cutoff = std::max(s.render_settings.aabb_heatmap_cutoff, 1u);
    ren_ubo.tri_cutoff = std::max(s.render_settings.tri_heatmap_cutoff, 1u);
    ren_ubo.accumulate = s.render_settings.accumulate ? 1u : 0u;
    ren_ubo.sky_intensity = std::max(s.render_settings.sky_intensity, 0.0f);
    ren_ubo.width = rw;
    ren_ubo.height = rh;
    ren_ubo.frame_seed = s.frame_seed++;
    ren_ubo.fog_density = std::max(s.post_settings.fog_density, 0.0f);
    ren_ubo.fog_height_falloff = std::max(s.post_settings.fog_height_falloff, 0.05f);
    ren_ubo.fog_enabled = s.post_settings.fog_enabled ? 1u : 0u;
    ren_ubo.selected_entity_idx = selected_gpu_idx;
    std::memcpy(s.render_ubo.mapped, &ren_ubo, sizeof(ren_ubo));
    VK_TRY(vmaFlushAllocation(s.allocator, s.render_ubo.allocation, 0, VK_WHOLE_SIZE));

    GpuPostParams post_ubo{};
    post_ubo.width = rw;
    post_ubo.height = rh;
    post_ubo.debug_mode = s.render_settings.debug_mode;
    post_ubo.accumulated_frames = ren_ubo.accumulated_frames;
    post_ubo.bloom_intensity = std::max(s.post_settings.bloom_intensity, 0.0f);
    post_ubo.bloom_threshold = std::max(s.post_settings.bloom_threshold, 0.1f);
    post_ubo.denoise_enabled = s.post_settings.denoise_enabled ? 1u : 0u;
    post_ubo.auto_exposure = s.post_settings.auto_exposure ? 1u : 0u;
    post_ubo.aerial_enabled = (s.atmosphere_settings.enabled != 0u && s.atmosphere_settings.aerial_strength > 1e-4f) ? 1u : 0u;
    post_ubo.aerial_strength = std::clamp(s.atmosphere_settings.aerial_strength, 0.0f, 2.0f);
    post_ubo.aerial_max_distance_m = std::max(s.atmosphere_settings.aerial_max_distance_km * 1000.0f, 100.0f);
    std::memcpy(s.post_ubo.mapped, &post_ubo, sizeof(post_ubo));
    VK_TRY(vmaFlushAllocation(s.allocator, s.post_ubo.allocation, 0, VK_WHOLE_SIZE));

    // Upload Hillaire atmosphere LUT uniform payload
    const math::Vec3 sun_dir = render::sun_direction_from_angles(
        s.atmosphere_settings.sun_azimuth_deg, s.atmosphere_settings.sun_elevation_deg);
    GpuAtmosphereParams atmo_ubo{};
    atmo_ubo.sun_dir_intensity[0] = sun_dir.x;
    atmo_ubo.sun_dir_intensity[1] = sun_dir.y;
    atmo_ubo.sun_dir_intensity[2] = sun_dir.z;
    atmo_ubo.sun_dir_intensity[3] = s.atmosphere_settings.sun_intensity;
    atmo_ubo.planet_atmo[0] = s.atmosphere_settings.planet_radius_km;
    atmo_ubo.planet_atmo[1] = s.atmosphere_settings.atmosphere_thickness_km;
    atmo_ubo.planet_atmo[2] = s.atmosphere_settings.camera_altitude_km;
    atmo_ubo.planet_atmo[3] = std::cos(s.atmosphere_settings.sun_disc_radius_deg * math::kDegToRad);
    atmo_ubo.medium_scales[0] = s.atmosphere_settings.rayleigh_scale;
    atmo_ubo.medium_scales[1] = s.atmosphere_settings.mie_scale;
    atmo_ubo.medium_scales[2] = s.atmosphere_settings.mie_anisotropy;
    atmo_ubo.medium_scales[3] = s.atmosphere_settings.ozone_scale;
    atmo_ubo.cam_right[0] = cam_ubo.right[0]; atmo_ubo.cam_right[1] = cam_ubo.right[1]; atmo_ubo.cam_right[2] = cam_ubo.right[2]; atmo_ubo.cam_right[3] = focal_len;
    atmo_ubo.cam_up[0] = cam_ubo.up[0];       atmo_ubo.cam_up[1] = cam_ubo.up[1];       atmo_ubo.cam_up[2] = cam_ubo.up[2];       atmo_ubo.cam_up[3] = cam_ubo.aspect;
    atmo_ubo.cam_forward[0] = cam_ubo.forward[0]; atmo_ubo.cam_forward[1] = cam_ubo.forward[1]; atmo_ubo.cam_forward[2] = cam_ubo.forward[2]; atmo_ubo.cam_forward[3] = s.atmosphere_settings.aerial_max_distance_km;
    atmo_ubo.dims[0] = kAtmoTransWidth; atmo_ubo.dims[1] = kAtmoTransHeight;
    atmo_ubo.dims[2] = kAtmoSkyWidth;   atmo_ubo.dims[3] = kAtmoSkyHeight;
    atmo_ubo.aerial_dims[0] = kAtmoAerialSize;
    std::memcpy(s.atmo_ubo.mapped, &atmo_ubo, sizeof(atmo_ubo));
    VK_TRY(vmaFlushAllocation(s.allocator, s.atmo_ubo.allocation, 0, VK_WHOLE_SIZE));

    const GpuGizmoOverlay g_ubo = gizmo_overlay(assets, scene, s.viewport_overlay, eye(),
        {cam_ubo.right[0], cam_ubo.right[1], cam_ubo.right[2]}, {cam_ubo.up[0], cam_ubo.up[1], cam_ubo.up[2]},
        {cam_ubo.forward[0], cam_ubo.forward[1], cam_ubo.forward[2]}, focal_len,
        static_cast<float>(s.extent.width) / std::max(1.0f, static_cast<float>(s.extent.height)));
    std::memcpy(s.gizmo_ubo.mapped, &g_ubo, sizeof(g_ubo));
    VK_TRY(vmaFlushAllocation(s.allocator, s.gizmo_ubo.allocation, 0, VK_WHOLE_SIZE));

    // Update path-trace descriptor set bindings 0..10, 12, 13 (binding 11 is updated incrementally on texture upload)
    const VkDescriptorImageInfo accum_desc{VK_NULL_HANDLE, s.accum_view, VK_IMAGE_LAYOUT_GENERAL};
    const VkImageView active_sky_view = (s.atmosphere_settings.enabled != 0u && s.atmo_sky_view) ? s.atmo_sky_view : s.skybox_view;
    const VkDescriptorImageInfo sky_desc{VK_NULL_HANDLE, active_sky_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo sky_samp_desc{s.skybox_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    const VkDescriptorBufferInfo cam_desc{s.camera_ubo.buffer, 0, sizeof(GpuCameraParams)};
    const VkDescriptorBufferInfo ren_desc{s.render_ubo.buffer, 0, sizeof(GpuRenderParams)};
    const VkDescriptorBufferInfo ent_desc{s.entities_ssbo.buffer, 0, VK_WHOLE_SIZE};
    const VkDescriptorBufferInfo xf_desc{s.transforms_ssbo.buffer, 0, VK_WHOLE_SIZE};
    const VkDescriptorBufferInfo mat_desc{s.materials_ssbo.buffer, 0, VK_WHOLE_SIZE};
    const VkDescriptorBufferInfo tri_desc{s.triangles_ssbo.buffer, 0, VK_WHOLE_SIZE};
    const VkDescriptorBufferInfo nod_desc{s.nodes_ssbo.buffer, 0, VK_WHOLE_SIZE};
    const VkDescriptorBufferInfo idx_desc{s.indices_ssbo.buffer, 0, VK_WHOLE_SIZE};
    const VkDescriptorImageInfo mat_samp_desc{s.material_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    const VkDescriptorImageInfo gbuf_desc{VK_NULL_HANDLE, s.gbuf_view, VK_IMAGE_LAYOUT_GENERAL};

    std::array<VkWriteDescriptorSet, 13> writes{};
    for (auto& w : writes) {
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = s.pt_descriptor_set;
        w.descriptorCount = 1;
    }
    writes[0].dstBinding = 0;  writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;  writes[0].pImageInfo = &accum_desc;
    writes[1].dstBinding = 1;  writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;  writes[1].pImageInfo = &sky_desc;
    writes[2].dstBinding = 2;  writes[2].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;        writes[2].pImageInfo = &sky_samp_desc;
    writes[3].dstBinding = 3;  writes[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; writes[3].pBufferInfo = &cam_desc;
    writes[4].dstBinding = 4;  writes[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; writes[4].pBufferInfo = &ren_desc;
    writes[5].dstBinding = 5;  writes[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; writes[5].pBufferInfo = &ent_desc;
    writes[6].dstBinding = 6;  writes[6].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; writes[6].pBufferInfo = &xf_desc;
    writes[7].dstBinding = 7;  writes[7].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; writes[7].pBufferInfo = &mat_desc;
    writes[8].dstBinding = 8;  writes[8].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; writes[8].pBufferInfo = &tri_desc;
    writes[9].dstBinding = 9;  writes[9].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; writes[9].pBufferInfo = &nod_desc;
    writes[10].dstBinding = 10; writes[10].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; writes[10].pBufferInfo = &idx_desc;
    writes[11].dstBinding = 12; writes[11].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;        writes[11].pImageInfo = &mat_samp_desc;
    writes[12].dstBinding = 13; writes[12].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;  writes[12].pImageInfo = &gbuf_desc;
    s.d.vkUpdateDescriptorSets(s.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

    // Upload optional 2D overlay SSBOs before RenderGraph recording so descriptor writes stay host-ordered.
    const bool has_overlay = (!s.overlay_shapes.empty() || !s.overlay_glyphs.empty()) &&
                             s.overlay_sdf_pipeline && s.overlay_text_pipeline;
    if (has_overlay) {
        if (!s.overlay_shapes.empty()) {
            VK_TRY(ensure_host_buffer(s.allocator, s.overlay_shapes_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                      s.overlay_shapes.size() * sizeof(Sage2OverlayShape)));
            std::memcpy(s.overlay_shapes_ssbo.mapped, s.overlay_shapes.data(),
                        s.overlay_shapes.size() * sizeof(Sage2OverlayShape));
            VK_TRY(vmaFlushAllocation(s.allocator, s.overlay_shapes_ssbo.allocation, 0, VK_WHOLE_SIZE));
        }
        if (!s.overlay_glyphs.empty()) {
            VK_TRY(ensure_host_buffer(s.allocator, s.overlay_glyphs_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                      s.overlay_glyphs.size() * sizeof(render::GpuGlyphInstance)));
            std::memcpy(s.overlay_glyphs_ssbo.mapped, s.overlay_glyphs.data(),
                        s.overlay_glyphs.size() * sizeof(render::GpuGlyphInstance));
            VK_TRY(vmaFlushAllocation(s.allocator, s.overlay_glyphs_ssbo.allocation, 0, VK_WHOLE_SIZE));
        }
        if (s.synced_overlay_curves_revision != s.overlay_curves_revision && !s.overlay_curves.empty()) {
            VK_TRY(ensure_host_buffer(s.allocator, s.overlay_curves_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                      s.overlay_curves.size() * sizeof(render::GpuQuadBezier)));
            std::memcpy(s.overlay_curves_ssbo.mapped, s.overlay_curves.data(),
                        s.overlay_curves.size() * sizeof(render::GpuQuadBezier));
            VK_TRY(vmaFlushAllocation(s.allocator, s.overlay_curves_ssbo.allocation, 0, VK_WHOLE_SIZE));
            s.synced_overlay_curves_revision = s.overlay_curves_revision;
        }
        const VkDescriptorBufferInfo ov_s_info{s.overlay_shapes_ssbo.buffer, 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo ov_g_info{s.overlay_glyphs_ssbo.buffer, 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo ov_c_info{s.overlay_curves_ssbo.buffer, 0, VK_WHOLE_SIZE};
        std::array<VkWriteDescriptorSet, 3> ov_w{};
        for (std::uint32_t bi = 0; bi < 3u; ++bi) {
            ov_w[bi].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            ov_w[bi].dstSet = s.overlay_descriptor_set;
            ov_w[bi].dstBinding = bi;
            ov_w[bi].descriptorCount = 1;
            ov_w[bi].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        }
        ov_w[0].pBufferInfo = &ov_s_info;
        ov_w[1].pBufferInfo = &ov_g_info;
        ov_w[2].pBufferInfo = &ov_c_info;
        s.d.vkUpdateDescriptorSets(s.device, 3, ov_w.data(), 0, nullptr);
    }

    // M5 Production RenderGraph: Atmosphere LUTs -> PathTrace -> PostProcess -> Present+Overlay -> Optional Capture
    auto& rg = s.render_graph;
    if (const Sage2Result rr = rg.reset(); rr != SAGE2_OK) return std::unexpected(rr);

    auto make_img_desc = [](std::uint32_t w, std::uint32_t h, std::uint32_t depth, VkFormat fmt, std::uint32_t bpp) {
        render::GraphImageDesc d{};
        d.width = w; d.height = h; d.depth = depth; d.layers = 1; d.mip_levels = 1;
        d.vk_format = static_cast<std::uint32_t>(fmt);
        d.vk_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        d.vk_aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        d.bytes_per_pixel = bpp;
        return d;
    };

    const auto accum_id = rg.import_image(
        "accum_hdr", make_img_desc(rw, rh, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16),
        reinterpret_cast<std::uint64_t>(s.accum_image), reinterpret_cast<std::uint64_t>(s.accum_view),
        s.accum_initialized ? render::GraphAccess::ComputeSampledRead : render::GraphAccess::Undefined,
        s.accum_initialized);
    const auto gbuf_id = rg.import_image(
        "gbuf", make_img_desc(rw, rh, 1, VK_FORMAT_R16G16B16A16_SFLOAT, 8),
        reinterpret_cast<std::uint64_t>(s.gbuf_image), reinterpret_cast<std::uint64_t>(s.gbuf_view),
        s.gbuf_initialized ? render::GraphAccess::ComputeSampledRead : render::GraphAccess::Undefined,
        s.gbuf_initialized);
    const auto post_id = rg.import_image(
        "post_hdr", make_img_desc(rw, rh, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16),
        reinterpret_cast<std::uint64_t>(s.post_image), reinterpret_cast<std::uint64_t>(s.post_view),
        s.post_initialized ? render::GraphAccess::FragmentSampledRead : render::GraphAccess::Undefined,
        s.post_initialized);
    const auto swap_id = rg.import_image(
        "swapchain", make_img_desc(s.extent.width, s.extent.height, 1, s.format, 4),
        reinterpret_cast<std::uint64_t>(s.images[index]), reinterpret_cast<std::uint64_t>(s.views[index]),
        s.initialized[index] ? render::GraphAccess::Present : render::GraphAccess::Undefined,
        false);
    const auto atmo_trans_id = rg.import_image(
        "atmo_transmittance", make_img_desc(kAtmoTransWidth, kAtmoTransHeight, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16),
        reinterpret_cast<std::uint64_t>(s.atmo_trans_image), reinterpret_cast<std::uint64_t>(s.atmo_trans_view),
        s.atmo_luts_ready ? render::GraphAccess::ComputeSampledRead : render::GraphAccess::Undefined,
        s.atmo_luts_ready);
    const auto atmo_sky_id = rg.import_image(
        "atmo_sky", make_img_desc(kAtmoSkyWidth, kAtmoSkyHeight, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16),
        reinterpret_cast<std::uint64_t>(s.atmo_sky_image), reinterpret_cast<std::uint64_t>(s.atmo_sky_view),
        s.atmo_luts_ready ? render::GraphAccess::ComputeSampledRead : render::GraphAccess::Undefined,
        s.atmo_luts_ready);
    const auto atmo_aerial_id = rg.import_image(
        "atmo_aerial_3d", make_img_desc(kAtmoAerialSize, kAtmoAerialSize, kAtmoAerialSize, VK_FORMAT_R16G16B16A16_SFLOAT, 8),
        reinterpret_cast<std::uint64_t>(s.atmo_aerial_image), reinterpret_cast<std::uint64_t>(s.atmo_aerial_view),
        s.atmo_luts_ready ? render::GraphAccess::ComputeSampledRead : render::GraphAccess::Undefined,
        s.atmo_luts_ready);

    const std::uint64_t atmo_hash = fnv1a_bytes(&s.atmosphere_settings, sizeof(s.atmosphere_settings));
    const std::uint64_t aerial_hash = fnv1a_bytes(&cam_ubo, sizeof(cam_ubo), atmo_hash);
    const bool need_sky_lut = !s.atmo_luts_ready || (s.atmosphere_settings.enabled != 0u && atmo_hash != s.last_atmo_hash);
    const bool need_aerial_lut = !s.atmo_luts_ready || (s.atmosphere_settings.enabled != 0u && aerial_hash != s.last_aerial_hash);

    struct FrameGraphCtx {
        VulkanState* s;
        std::uint32_t index;
        std::uint32_t rw;
        std::uint32_t rh;
        bool has_overlay;
        std::uint32_t fx_stage{};
    } fg_ctx{&s, index, rw, rh, has_overlay};

    if (need_sky_lut && s.atmo_trans_pipeline && s.atmo_sky_pipeline) {
        const auto p_trans = rg.add_pass("AtmoTransmittance", render::GraphPassKind::Compute, render::GraphQueueKind::Graphics,
            [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                auto& st = *static_cast<FrameGraphCtx*>(ud)->s;
                ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_trans_pipeline);
                ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_trans_pipeline_layout, 0, 1, &st.atmo_trans_set, 0, nullptr);
                ctx.d->vkCmdDispatch(ctx.cmd, (kAtmoTransWidth + 7u) / 8u, (kAtmoTransHeight + 7u) / 8u, 1u);
                return SAGE2_OK;
            }, &fg_ctx);
        (void)rg.use(p_trans, atmo_trans_id, render::GraphAccess::ComputeStorageWrite);

        const auto p_sky = rg.add_pass("AtmoSkyView", render::GraphPassKind::Compute, render::GraphQueueKind::Graphics,
            [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                auto& st = *static_cast<FrameGraphCtx*>(ud)->s;
                ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_sky_pipeline);
                ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_sky_pipeline_layout, 0, 1, &st.atmo_sky_set, 0, nullptr);
                ctx.d->vkCmdDispatch(ctx.cmd, (kAtmoSkyWidth + 7u) / 8u, (kAtmoSkyHeight + 7u) / 8u, 1u);
                return SAGE2_OK;
            }, &fg_ctx);
        (void)rg.use(p_sky, atmo_trans_id, render::GraphAccess::ComputeSampledRead);
        (void)rg.use(p_sky, atmo_sky_id, render::GraphAccess::ComputeStorageWrite);
        s.last_atmo_hash = atmo_hash;
    }

    if (need_aerial_lut && s.atmo_aerial_pipeline) {
        const auto p_aerial = rg.add_pass("AtmoAerial3D", render::GraphPassKind::Compute, render::GraphQueueKind::Graphics,
            [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                auto& st = *static_cast<FrameGraphCtx*>(ud)->s;
                ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_aerial_pipeline);
                ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_aerial_pipeline_layout, 0, 1, &st.atmo_aerial_set, 0, nullptr);
                ctx.d->vkCmdDispatch(ctx.cmd, (kAtmoAerialSize + 3u) / 4u, (kAtmoAerialSize + 3u) / 4u, (kAtmoAerialSize + 3u) / 4u);
                return SAGE2_OK;
            }, &fg_ctx);
        (void)rg.use(p_aerial, atmo_trans_id, render::GraphAccess::ComputeSampledRead);
        (void)rg.use(p_aerial, atmo_aerial_id, render::GraphAccess::ComputeStorageWrite);
        s.last_aerial_hash = aerial_hash;
    }
    s.atmo_luts_ready = true;

    const auto p_pt = rg.add_pass("PathTrace", render::GraphPassKind::Compute, render::GraphQueueKind::Graphics,
        [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* f = static_cast<FrameGraphCtx*>(ud);
            auto& st = *f->s;
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.pt_pipeline);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.pt_pipeline_layout, 0, 1, &st.pt_descriptor_set, 0, nullptr);
            ctx.d->vkCmdDispatch(ctx.cmd, (f->rw + 7u) / 8u, (f->rh + 3u) / 4u, 1u);
            return SAGE2_OK;
        }, &fg_ctx);
    (void)rg.use(p_pt, accum_id, s.accum_initialized ? render::GraphAccess::ComputeStorageReadWrite : render::GraphAccess::ComputeStorageWrite);
    (void)rg.use(p_pt, gbuf_id, render::GraphAccess::ComputeStorageWrite);
    (void)rg.use(p_pt, atmo_sky_id, render::GraphAccess::ComputeSampledRead);

    const auto p_post = rg.add_pass("PostProcess", render::GraphPassKind::Compute, render::GraphQueueKind::Graphics,
        [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* f = static_cast<FrameGraphCtx*>(ud);
            auto& st = *f->s;
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.post_pipeline);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.post_pipeline_layout, 0, 1, &st.post_descriptor_set, 0, nullptr);
            ctx.d->vkCmdDispatch(ctx.cmd, (f->rw + 7u) / 8u, (f->rh + 7u) / 8u, 1u);
            return SAGE2_OK;
        }, &fg_ctx);
    (void)rg.use(p_post, accum_id, render::GraphAccess::ComputeSampledRead);
    (void)rg.use(p_post, gbuf_id, render::GraphAccess::ComputeSampledRead);
    (void)rg.use(p_post, atmo_aerial_id, render::GraphAccess::ComputeSampledRead);
    (void)rg.use(p_post, post_id, render::GraphAccess::ComputeStorageWrite);

    const render::GraphPassRecordFn present =
        [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* f = static_cast<FrameGraphCtx*>(ud);
            auto& st = *f->s;
            VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            color.imageView = f->fx_stage == 1u ? st.fx.target_view() : st.views[f->index];
            color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

            VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
            rendering.renderArea.extent = st.extent;
            rendering.layerCount = 1;
            rendering.colorAttachmentCount = 1;
            rendering.pColorAttachments = &color;
            ctx.d->vkCmdBeginRendering(ctx.cmd, &rendering);

            const VkViewport viewport{0, 0, float(st.extent.width), float(st.extent.height), 0, 1};
            const VkRect2D scissor{{0, 0}, st.extent};
            ctx.d->vkCmdSetViewport(ctx.cmd, 0, 1, &viewport);
            ctx.d->vkCmdSetScissor(ctx.cmd, 0, 1, &scissor);

            PresentPush pp{};
            pp.exposure_ev = st.render_settings.exposure_ev;
            pp.tonemap_mode = st.render_settings.tonemap_mode;
            pp.debug_mode = st.render_settings.debug_mode;
            pp.apply_srgb = (st.format == VK_FORMAT_B8G8R8A8_SRGB || st.format == VK_FORMAT_R8G8B8A8_SRGB) ? 0u : 1u;
            pp.dither_strength = st.atmosphere_settings.dither_enabled ? st.atmosphere_settings.dither_strength : 0.0f;
            pp.frame_index = static_cast<std::uint32_t>(st.stats.frames);
            const bool deep = f->fx_stage != 0u && st.fx.deep_color();
            pp.fx_stage = deep && f->fx_stage == 2u ? 3u : f->fx_stage;
            if (deep && f->fx_stage == 1u) { pp.apply_srgb = 1u; pp.dither_strength = 0.0f; } // dithered once, after the effects

            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, deep && f->fx_stage == 1u ? st.present_deep_pipeline : st.present_pipeline);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, st.present_pipeline_layout, 0, 1, f->fx_stage == 2u ? &st.present_fx_set : &st.present_descriptor_set, 0, nullptr);
            ctx.d->vkCmdPushConstants(ctx.cmd, st.present_pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pp), &pp);
            ctx.d->vkCmdDraw(ctx.cmd, 3, 1, 0, 0);

            if (f->has_overlay) {
                OverlayPush ovp{};
                ovp.viewport_width = static_cast<float>(st.extent.width);
                ovp.viewport_height = static_cast<float>(st.extent.height);
                ovp.apply_srgb = pp.apply_srgb;
                ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, st.overlay_pipeline_layout, 0, 1, &st.overlay_descriptor_set, 0, nullptr);
                ctx.d->vkCmdPushConstants(ctx.cmd, st.overlay_pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ovp), &ovp);
                if (!st.overlay_shapes.empty()) {
                    ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, st.overlay_sdf_pipeline);
                    ctx.d->vkCmdDraw(ctx.cmd, 6, static_cast<std::uint32_t>(st.overlay_shapes.size()), 0, 0);
                }
                if (!st.overlay_glyphs.empty()) {
                    ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, st.overlay_text_pipeline);
                    ctx.d->vkCmdDraw(ctx.cmd, 6, static_cast<std::uint32_t>(st.overlay_glyphs.size()), 0, 0);
                }
            }
            ctx.d->vkCmdEndRendering(ctx.cmd);
            return SAGE2_OK;
        };
    auto present_input = post_id;
    auto tonemap_ctx = fg_ctx;
    if (s.fx_active) {
        tonemap_ctx.fx_stage = 1u; tonemap_ctx.has_overlay = false; fg_ctx.fx_stage = 2u;
        render::FxFrame fxf{};
        fxf.render_width = rw; fxf.render_height = rh;
        fxf.depth = render::FxFrame::Depth::RayDistance; fxf.rg_depth = gbuf_id; fxf.depth_view = s.gbuf_view;
        fxf.tan_half_width = static_cast<float>(rw) / static_cast<float>(rh) / focal_len; fxf.tan_half_height = 1.0f / focal_len;
        const auto result = record_effects(s, rg, post_id, present, &tonemap_ctx, fxf);
        if (!result) return std::unexpected(result.error());
        present_input = *result;
    }
    const auto p_present = rg.add_pass("PresentAndOverlay", render::GraphPassKind::Raster, render::GraphQueueKind::Graphics, present, &fg_ctx);
    (void)rg.use(p_present, present_input, render::GraphAccess::FragmentSampledRead);
    (void)rg.use(p_present, swap_id, render::GraphAccess::ColorAttachmentWrite);

    if (capture) {
        const auto p_cap = rg.add_pass("CaptureReadback", render::GraphPassKind::Transfer, render::GraphQueueKind::Graphics,
            [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                auto* f = static_cast<FrameGraphCtx*>(ud);
                auto& st = *f->s;
                VkBufferImageCopy copy{};
                copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copy.imageExtent = {st.extent.width, st.extent.height, 1};
                ctx.d->vkCmdCopyImageToBuffer(ctx.cmd, st.images[f->index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, st.readback, 1, &copy);

                VkBufferMemoryBarrier2 bmb{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
                bmb.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT; bmb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
                bmb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT; bmb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
                bmb.srcQueueFamilyIndex = bmb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                bmb.buffer = st.readback; bmb.size = VK_WHOLE_SIZE;
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dep.bufferMemoryBarrierCount = 1; dep.pBufferMemoryBarriers = &bmb;
                ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
                return SAGE2_OK;
            }, &fg_ctx);
        (void)rg.use(p_cap, swap_id, render::GraphAccess::ImageTransferSrc);
    }

    (void)rg.export_resource(swap_id, render::GraphAccess::Present);
    if (const Sage2Result cr = rg.compile(s.completed_serial); cr != SAGE2_OK) {
        s.set_diagnostic("RenderGraph compile failed: " + rg.last_error());
        return std::unexpected(cr);
    }
    if (const Sage2Result er = rg.execute(s.submission_serial + 1u, s.command, s.timestamp_pool); er != SAGE2_OK) {
        s.set_diagnostic("RenderGraph execute failed: " + rg.last_error());
        return std::unexpected(er);
    }
    s.last_graph_stats = rg.stats();
    if (s.last_graph_json.empty()) s.last_graph_json = rg.export_json();

    frame.draw_count = entity_count > 0 ? entity_count : 1;
    s.accum_initialized = s.gbuf_initialized = s.post_initialized = true;
    if (s.render_settings.accumulate && s.render_settings.debug_mode == SAGE2_DEBUG_LIT) {
        ++s.lookdev_stats.accumulated_frames;
    } else {
        s.lookdev_stats.accumulated_frames = 1;
    }
    return {};
}

Result<void> Renderer::draw_visbuf(Assets& assets, Scene& scene, std::uint32_t index, bool capture,
                                   Sage2GraphicsFrame& frame) {
    (void)assets; (void)scene;
    auto& s = *state_;
    const std::uint32_t rw = std::max(1u, static_cast<std::uint32_t>(
        std::round(static_cast<float>(s.extent.width) * std::clamp(s.render_settings.render_scale, 0.25f, 1.0f))));
    const std::uint32_t rh = std::max(1u, static_cast<std::uint32_t>(
        std::round(static_cast<float>(s.extent.height) * std::clamp(s.render_settings.render_scale, 0.25f, 1.0f))));
    if (auto r = ensure_accum_image(rw, rh); !r) return r;
    s.lookdev_stats.render_width = rw;
    s.lookdev_stats.render_height = rh;

    // The streamed world renders relative to its own origin, with its own sky and grade.
    const bool in_world = s.world != nullptr;
    Sage2Camera cam = s.camera;
    Sage2AtmosphereSettings atmo = s.atmosphere_settings;
    float exposure = s.render_settings.exposure_ev;
    std::vector<render::WorldSceneMesh> world_meshes;
    if (in_world) {
        if (auto r = ensure_world_renderer(); !r) return r;
        const world::WorldPos origin = s.world->render_origin(), rel = s.world_camera - origin;
        cam.position = {static_cast<float>(rel.x), static_cast<float>(rel.y), static_cast<float>(rel.z)};
        s.world_look = render::world_look(*s.world, s.atmosphere_settings, s.world_camera);
        atmo = s.world_look.atmosphere;
        exposure += s.world_look.exposure_ev;
        const auto view = scene.registry().view<Transform, Renderable>();
        for (auto entity : view) {
            if (std::find(s.owned_entities.begin(), s.owned_entities.end(), entity) != s.owned_entities.end()) continue; // bootstrap triangle
            const auto& binding = view.get<Renderable>(entity);
            const auto mesh = assets.meshes.get(binding.mesh);
            const auto material = assets.materials.get(binding.material);
            const auto position = scene.world_position(entity);
            if (!mesh || !(*mesh)->gpu || !position) continue;
            const math::Mat4 m = scene.world_matrix(entity);
            render::WorldSceneMesh out{};
            out.mesh = binding.mesh; out.triangles = (*mesh)->gpu->bvh.triangles;
            const double p[3] = {position->x - origin.x, position->y - origin.y, position->z - origin.z};
            for (int row = 0; row < 3; ++row) {
                for (int col = 0; col < 3; ++col) out.rows[row][col] = m.m[col * 4 + row];
                out.rows[row][3] = static_cast<float>(p[row]);
            }
            out.color_rough[0] = out.color_rough[1] = out.color_rough[2] = 0.7f; out.color_rough[3] = 0.6f;
            if (material && (*material)->gpu) {
                const auto& pbr = (*material)->gpu->pbr;
                std::copy_n(pbr.base_color, 3, out.color_rough);
                out.color_rough[3] = pbr.roughness; out.metallic = pbr.metallic;
            }
            world_meshes.push_back(out);
        }
    }
    s.world_drawn = in_world;

    // Sync M4 GPU Atmosphere UBO
    const math::Mat4 cam_xf = math::camera_transform(
        {cam.position.x, cam.position.y, cam.position.z},
        cam.yaw_deg, cam.pitch_deg);
    const math::Vec3 right{cam_xf.m[0], cam_xf.m[1], cam_xf.m[2]};
    const math::Vec3 up{cam_xf.m[4], cam_xf.m[5], cam_xf.m[6]};
    const math::Vec3 fwd{-cam_xf.m[8], -cam_xf.m[9], -cam_xf.m[10]};
    const float aspect = static_cast<float>(rw) / std::max(1.0f, static_cast<float>(rh));
    const float fov_y = math::resolve_fov_y_deg(cam.fov_y_deg, cam.focal_length_mm);
    const float focal_len = 1.0f / std::tan(fov_y * 0.5f * math::kDegToRad);
    const math::Vec3 sun_dir = render::sun_direction_from_angles(
        atmo.sun_azimuth_deg, atmo.sun_elevation_deg);

    GpuAtmosphereParams atmo_u{};
    atmo_u.sun_dir_intensity[0] = sun_dir.x;
    atmo_u.sun_dir_intensity[1] = sun_dir.y;
    atmo_u.sun_dir_intensity[2] = sun_dir.z;
    atmo_u.sun_dir_intensity[3] = atmo.sun_intensity;
    atmo_u.planet_atmo[0] = atmo.planet_radius_km;
    atmo_u.planet_atmo[1] = atmo.atmosphere_thickness_km;
    atmo_u.planet_atmo[2] = atmo.camera_altitude_km;
    atmo_u.planet_atmo[3] = std::cos(atmo.sun_disc_radius_deg * math::kDegToRad);
    atmo_u.medium_scales[0] = atmo.rayleigh_scale;
    atmo_u.medium_scales[1] = atmo.mie_scale;
    atmo_u.medium_scales[2] = atmo.mie_anisotropy;
    atmo_u.medium_scales[3] = atmo.ozone_scale;
    atmo_u.cam_right[0] = right.x; atmo_u.cam_right[1] = right.y; atmo_u.cam_right[2] = right.z; atmo_u.cam_right[3] = focal_len;
    atmo_u.cam_up[0] = up.x;       atmo_u.cam_up[1] = up.y;       atmo_u.cam_up[2] = up.z;       atmo_u.cam_up[3] = aspect;
    atmo_u.cam_forward[0] = fwd.x; atmo_u.cam_forward[1] = fwd.y; atmo_u.cam_forward[2] = fwd.z; atmo_u.cam_forward[3] = atmo.aerial_max_distance_km;
    atmo_u.dims[0] = kAtmoTransWidth; atmo_u.dims[1] = kAtmoTransHeight;
    atmo_u.dims[2] = kAtmoSkyWidth;   atmo_u.dims[3] = kAtmoSkyHeight;
    atmo_u.aerial_dims[0] = kAtmoAerialSize;
    std::memcpy(s.atmo_ubo.mapped, &atmo_u, sizeof(atmo_u));
    VK_TRY(vmaFlushAllocation(s.allocator, s.atmo_ubo.allocation, 0, VK_WHOLE_SIZE));

    const GpuGizmoOverlay gizmo_u = gizmo_overlay(assets, scene, s.viewport_overlay, eye(), right, up, fwd, focal_len,
        static_cast<float>(s.extent.width) / std::max(1.0f, static_cast<float>(s.extent.height)));
    std::memcpy(s.gizmo_ubo.mapped, &gizmo_u, sizeof(gizmo_u));
    VK_TRY(vmaFlushAllocation(s.allocator, s.gizmo_ubo.allocation, 0, sizeof(gizmo_u)));

    // Sync M4 2D SDF Overlay & GPU Vector Text SSBOs
    const bool has_overlay = (!s.overlay_shapes.empty() || !s.overlay_glyphs.empty()) &&
                             s.overlay_sdf_pipeline && s.overlay_text_pipeline;
    if (has_overlay) {
        if (!s.overlay_shapes.empty()) {
            VK_TRY(ensure_host_buffer(s.allocator, s.overlay_shapes_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                      s.overlay_shapes.size() * sizeof(Sage2OverlayShape)));
            std::memcpy(s.overlay_shapes_ssbo.mapped, s.overlay_shapes.data(),
                        s.overlay_shapes.size() * sizeof(Sage2OverlayShape));
            VK_TRY(vmaFlushAllocation(s.allocator, s.overlay_shapes_ssbo.allocation, 0, VK_WHOLE_SIZE));
        }
        if (!s.overlay_glyphs.empty()) {
            VK_TRY(ensure_host_buffer(s.allocator, s.overlay_glyphs_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                      s.overlay_glyphs.size() * sizeof(render::GpuGlyphInstance)));
            std::memcpy(s.overlay_glyphs_ssbo.mapped, s.overlay_glyphs.data(),
                        s.overlay_glyphs.size() * sizeof(render::GpuGlyphInstance));
            VK_TRY(vmaFlushAllocation(s.allocator, s.overlay_glyphs_ssbo.allocation, 0, VK_WHOLE_SIZE));
        }
        if (s.synced_overlay_curves_revision != s.overlay_curves_revision && !s.overlay_curves.empty()) {
            VK_TRY(ensure_host_buffer(s.allocator, s.overlay_curves_ssbo, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                      s.overlay_curves.size() * sizeof(render::GpuQuadBezier)));
            std::memcpy(s.overlay_curves_ssbo.mapped, s.overlay_curves.data(),
                        s.overlay_curves.size() * sizeof(render::GpuQuadBezier));
            VK_TRY(vmaFlushAllocation(s.allocator, s.overlay_curves_ssbo.allocation, 0, VK_WHOLE_SIZE));
            s.synced_overlay_curves_revision = s.overlay_curves_revision;
        }
        const VkDescriptorBufferInfo ov_s_info{s.overlay_shapes_ssbo.buffer, 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo ov_g_info{s.overlay_glyphs_ssbo.buffer, 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo ov_c_info{s.overlay_curves_ssbo.buffer, 0, VK_WHOLE_SIZE};
        std::array<VkWriteDescriptorSet, 3> ov_w{};
        for (std::uint32_t bi = 0; bi < 3u; ++bi) {
            ov_w[bi].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            ov_w[bi].dstSet = s.overlay_descriptor_set;
            ov_w[bi].dstBinding = bi;
            ov_w[bi].descriptorCount = 1;
            ov_w[bi].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        }
        ov_w[0].pBufferInfo = &ov_s_info;
        ov_w[1].pBufferInfo = &ov_g_info;
        ov_w[2].pBufferInfo = &ov_c_info;
        s.d.vkUpdateDescriptorSets(s.device, 3, ov_w.data(), 0, nullptr);
    }

    auto& rg = s.render_graph;
    if (const Sage2Result rr = rg.reset(); rr != SAGE2_OK) return std::unexpected(rr);

    auto make_img_desc = [](std::uint32_t w, std::uint32_t h, std::uint32_t depth, VkFormat fmt, std::uint32_t bpp) {
        render::GraphImageDesc d{};
        d.width = w; d.height = h; d.depth = depth; d.layers = 1; d.mip_levels = 1;
        d.vk_format = static_cast<std::uint32_t>(fmt);
        d.vk_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        d.vk_aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        d.bytes_per_pixel = bpp;
        return d;
    };

    const auto post_id = rg.import_image(
        "post_hdr", make_img_desc(rw, rh, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16),
        reinterpret_cast<std::uint64_t>(s.post_image), reinterpret_cast<std::uint64_t>(s.post_view),
        s.post_initialized ? render::GraphAccess::FragmentSampledRead : render::GraphAccess::Undefined,
        false);
    const auto swap_id = rg.import_image(
        "swapchain", make_img_desc(s.extent.width, s.extent.height, 1, s.format, 4),
        reinterpret_cast<std::uint64_t>(s.images[index]), reinterpret_cast<std::uint64_t>(s.views[index]),
        s.initialized[index] ? render::GraphAccess::Present : render::GraphAccess::Undefined,
        false);
    const auto atmo_trans_id = rg.import_image(
        "atmo_transmittance", make_img_desc(kAtmoTransWidth, kAtmoTransHeight, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16),
        reinterpret_cast<std::uint64_t>(s.atmo_trans_image), reinterpret_cast<std::uint64_t>(s.atmo_trans_view),
        s.atmo_luts_ready ? render::GraphAccess::ComputeSampledRead : render::GraphAccess::Undefined,
        s.atmo_luts_ready);
    const auto atmo_sky_id = rg.import_image(
        "atmo_sky", make_img_desc(kAtmoSkyWidth, kAtmoSkyHeight, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16),
        reinterpret_cast<std::uint64_t>(s.atmo_sky_image), reinterpret_cast<std::uint64_t>(s.atmo_sky_view),
        s.atmo_luts_ready ? render::GraphAccess::ComputeSampledRead : render::GraphAccess::Undefined,
        s.atmo_luts_ready);
    const auto atmo_aerial_id = rg.import_image(
        "atmo_aerial_3d", make_img_desc(kAtmoAerialSize, kAtmoAerialSize, kAtmoAerialSize, VK_FORMAT_R16G16B16A16_SFLOAT, 8),
        reinterpret_cast<std::uint64_t>(s.atmo_aerial_image), reinterpret_cast<std::uint64_t>(s.atmo_aerial_view),
        s.atmo_luts_ready ? render::GraphAccess::ComputeSampledRead : render::GraphAccess::Undefined,
        s.atmo_luts_ready);

    struct VisPresentCtx {
        VulkanState* s;
        std::uint32_t index;
        bool has_overlay;
        std::uint32_t fx_stage{};
    } vp_ctx{&s, index, has_overlay};

    const std::uint64_t atmo_hash = fnv1a_bytes(&atmo, sizeof(atmo));
    const std::uint64_t aerial_hash = fnv1a_bytes(&cam, sizeof(cam), atmo_hash);
    const bool need_sky_lut = !s.atmo_luts_ready || (atmo.enabled != 0u && atmo_hash != s.last_atmo_hash);
    const bool need_aerial_lut = !s.atmo_luts_ready || (atmo.enabled != 0u && aerial_hash != s.last_aerial_hash);

    if (need_sky_lut && s.atmo_trans_pipeline && s.atmo_sky_pipeline) {
        const auto p_t = rg.add_pass("AtmoTransmittance", render::GraphPassKind::Compute, render::GraphQueueKind::Graphics,
            [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                auto& st = *static_cast<VisPresentCtx*>(ud)->s;
                ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_trans_pipeline);
                ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_trans_pipeline_layout, 0, 1, &st.atmo_trans_set, 0, nullptr);
                ctx.d->vkCmdDispatch(ctx.cmd, (kAtmoTransWidth + 7u) / 8u, (kAtmoTransHeight + 7u) / 8u, 1u);
                return SAGE2_OK;
            }, &vp_ctx);
        (void)rg.use(p_t, atmo_trans_id, render::GraphAccess::ComputeStorageWrite);

        const auto p_s = rg.add_pass("AtmoSkyView", render::GraphPassKind::Compute, render::GraphQueueKind::Graphics,
            [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                auto& st = *static_cast<VisPresentCtx*>(ud)->s;
                ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_sky_pipeline);
                ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_sky_pipeline_layout, 0, 1, &st.atmo_sky_set, 0, nullptr);
                ctx.d->vkCmdDispatch(ctx.cmd, (kAtmoSkyWidth + 7u) / 8u, (kAtmoSkyHeight + 7u) / 8u, 1u);
                return SAGE2_OK;
            }, &vp_ctx);
        (void)rg.use(p_s, atmo_trans_id, render::GraphAccess::ComputeSampledRead);
        (void)rg.use(p_s, atmo_sky_id, render::GraphAccess::ComputeStorageWrite);
        s.last_atmo_hash = atmo_hash;
    }
    if (need_aerial_lut && s.atmo_aerial_pipeline) {
        const auto p_a = rg.add_pass("AtmoAerial3D", render::GraphPassKind::Compute, render::GraphQueueKind::Graphics,
            [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                auto& st = *static_cast<VisPresentCtx*>(ud)->s;
                ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_aerial_pipeline);
                ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, st.atmo_aerial_pipeline_layout, 0, 1, &st.atmo_aerial_set, 0, nullptr);
                ctx.d->vkCmdDispatch(ctx.cmd, (kAtmoAerialSize + 3u) / 4u, (kAtmoAerialSize + 3u) / 4u, (kAtmoAerialSize + 3u) / 4u);
                return SAGE2_OK;
            }, &vp_ctx);
        (void)rg.use(p_a, atmo_trans_id, render::GraphAccess::ComputeSampledRead);
        (void)rg.use(p_a, atmo_aerial_id, render::GraphAccess::ComputeStorageWrite);
        s.last_aerial_hash = aerial_hash;
    }
    s.atmo_luts_ready = true;
    (void)rg.export_resource(atmo_trans_id, render::GraphAccess::ComputeSampledRead);

    // Record all M6 Visibility Buffer passes (+ M7 Hybrid Lighting / SVGF / TAA when active!)
    std::uint32_t vb_draws = 1u;
    render::HybridLightingPipeline* m7_ptr = s.m7_hybrid_active ? &s.lighting : nullptr;
    Sage2Result vbr = SAGE2_OK;
    if (in_world) {
        auto vb = s.visbuf.settings();
        vb.debug_mode = SAGE2_VISBUF_DEBUG_LIT;
        vb.enable_micro_displacement = 0u;
        s.world_renderer->visbuf().set_settings(vb);
        const auto light = s.lighting.settings();
        render::WorldRenderer::Frame wf{};
        wf.world = s.world; wf.fields = s.fields; wf.lights = s.lighting.lights(); wf.camera = &cam; wf.look = &s.world_look; wf.lighting = &light; wf.scene = world_meshes;
        wf.staging = &s.staging_ring; wf.serial = s.submission_serial + 1u; wf.width = rw; wf.height = rh; wf.exposure_ev = exposure;
        wf.bloom_gain = s.post_settings.bloom_intensity; wf.bloom_knee = s.post_settings.bloom_threshold;
        wf.post = post_id; wf.sky = atmo_sky_id; wf.aerial = atmo_aerial_id;
        wf.post_view = s.post_view; wf.sky_view = s.atmo_sky_view; wf.aerial_view = s.atmo_aerial_view; wf.sampler = s.atmo_clamp_sampler;
        vbr = s.world_renderer->record(rg, wf);
    } else {
        vbr = s.visbuf.record_frame(
            rg, s.staging_ring, s.submission_serial + 1u, rw, rh, cam, atmo,
            post_id, atmo_sky_id, atmo_aerial_id, s.post_view, s.atmo_sky_view, s.atmo_aerial_view,
            s.atmo_clamp_sampler, vb_draws, m7_ptr, exposure);
    }
    if (vbr != SAGE2_OK) return std::unexpected(vbr);

    // Ensure atmo_sky & atmo_aerial transition cleanly to ComputeSampledRead before Present
    (void)rg.export_resource(atmo_sky_id, render::GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(atmo_aerial_id, render::GraphAccess::ComputeSampledRead);

    // Present HDR post_hdr -> swapchain with AgX/ACES tonemapping, IGN dithering & M4 Vector HUD
    const render::GraphPassRecordFn present =
        [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* f = static_cast<VisPresentCtx*>(ud);
            auto& st = *f->s;
            VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            color.imageView = f->fx_stage == 1u ? st.fx.target_view() : st.views[f->index];
            color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

            VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
            rendering.renderArea.extent = st.extent;
            rendering.layerCount = 1;
            rendering.colorAttachmentCount = 1;
            rendering.pColorAttachments = &color;
            ctx.d->vkCmdBeginRendering(ctx.cmd, &rendering);

            const VkViewport viewport{0, 0, float(st.extent.width), float(st.extent.height), 0, 1};
            const VkRect2D scissor{{0, 0}, st.extent};
            ctx.d->vkCmdSetViewport(ctx.cmd, 0, 1, &viewport);
            ctx.d->vkCmdSetScissor(ctx.cmd, 0, 1, &scissor);

            const auto vb_s = st.visbuf.settings();
            const auto lt_s = st.lighting.settings();
            PresentPush pp{};
            pp.exposure_ev = st.render_settings.exposure_ev;
            if (st.world_drawn) {
                pp.exposure_ev += st.world_look.exposure_ev;
                pp.grade = st.world_look.grade ? 1u : 0u;
                std::memcpy(pp.gain_sat, st.world_look.gain_sat, sizeof(pp.gain_sat));
                std::memcpy(pp.lift_con, st.world_look.lift_con, sizeof(pp.lift_con));
                std::memcpy(pp.cubes, st.world_look.cubes, sizeof(pp.cubes));
            }
            pp.tonemap_mode = st.render_settings.tonemap_mode;
            pp.debug_mode = ((vb_s.debug_mode != SAGE2_VISBUF_DEBUG_LIT && !st.world_drawn) ||
                             ((st.m7_hybrid_active || st.world_drawn) && lt_s.debug_mode >= SAGE2_LIGHTING_DEBUG_MOTION_VECTORS)) ? 1u : 0u;
            pp.apply_srgb = (st.format == VK_FORMAT_B8G8R8A8_SRGB || st.format == VK_FORMAT_R8G8B8A8_SRGB) ? 0u : 1u;
            pp.dither_strength = st.atmosphere_settings.dither_enabled ? st.atmosphere_settings.dither_strength : 0.0f;
            pp.frame_index = static_cast<std::uint32_t>(st.stats.frames);
            const bool deep = f->fx_stage != 0u && st.fx.deep_color();
            pp.fx_stage = deep && f->fx_stage == 2u ? 3u : f->fx_stage;
            if (deep && f->fx_stage == 1u) { pp.apply_srgb = 1u; pp.dither_strength = 0.0f; } // dithered once, after the effects

            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, deep && f->fx_stage == 1u ? st.present_deep_pipeline : st.present_pipeline);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, st.present_pipeline_layout, 0, 1, f->fx_stage == 2u ? &st.present_fx_set : &st.present_descriptor_set, 0, nullptr);
            ctx.d->vkCmdPushConstants(ctx.cmd, st.present_pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pp), &pp);
            ctx.d->vkCmdDraw(ctx.cmd, 3, 1, 0, 0);

            if (f->has_overlay) {
                OverlayPush ovp{};
                ovp.viewport_width = static_cast<float>(st.extent.width);
                ovp.viewport_height = static_cast<float>(st.extent.height);
                ovp.apply_srgb = pp.apply_srgb;
                ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, st.overlay_pipeline_layout, 0, 1, &st.overlay_descriptor_set, 0, nullptr);
                ctx.d->vkCmdPushConstants(ctx.cmd, st.overlay_pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ovp), &ovp);
                if (!st.overlay_shapes.empty()) {
                    ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, st.overlay_sdf_pipeline);
                    ctx.d->vkCmdDraw(ctx.cmd, 6, static_cast<std::uint32_t>(st.overlay_shapes.size()), 0, 0);
                }
                if (!st.overlay_glyphs.empty()) {
                    ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, st.overlay_text_pipeline);
                    ctx.d->vkCmdDraw(ctx.cmd, 6, static_cast<std::uint32_t>(st.overlay_glyphs.size()), 0, 0);
                }
            }
            ctx.d->vkCmdEndRendering(ctx.cmd);
            return SAGE2_OK;
        };
    auto present_input = post_id;
    auto tonemap_ctx = vp_ctx;
    if (s.fx_active) {
        tonemap_ctx.fx_stage = 1u; tonemap_ctx.has_overlay = false; vp_ctx.fx_stage = 2u;
        render::FxFrame fxf{};
        fxf.render_width = rw; fxf.render_height = rh;
        if (in_world || m7_ptr) {
            const auto& lit = in_world ? s.world_renderer->lighting() : s.lighting;
            fxf.depth = render::FxFrame::Depth::ViewDistance; fxf.rg_depth = lit.rg_distance(); fxf.depth_view = lit.distance_view();
        } else {
            fxf.depth = render::FxFrame::Depth::ReverseZ;
            fxf.rg_depth = s.visbuf.rg_depth(); fxf.depth_view = s.visbuf.depth_view();
            fxf.rg_software_depth = s.visbuf.rg_software_depth(); fxf.software_depth = s.visbuf.software_depth();
            fxf.near_z = std::max(cam.near_plane, 0.1f); fxf.far_z = std::max(cam.far_plane, 160.0f); // as in VisBufPipeline
        }
        const auto result = record_effects(s, rg, post_id, present, &tonemap_ctx, fxf);
        if (!result) return std::unexpected(result.error());
        present_input = *result;
    }
    const auto p_present = rg.add_pass("PresentAndOverlay", render::GraphPassKind::Raster, render::GraphQueueKind::Graphics, present, &vp_ctx);
    (void)rg.use(p_present, present_input, render::GraphAccess::FragmentSampledRead);
    (void)rg.use(p_present, swap_id, render::GraphAccess::ColorAttachmentWrite);

    if (capture) {
        const auto p_cap = rg.add_pass("CaptureReadback", render::GraphPassKind::Transfer, render::GraphQueueKind::Graphics,
            [](const render::GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                auto* f = static_cast<VisPresentCtx*>(ud);
                auto& st = *f->s;
                VkBufferImageCopy copy{};
                copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copy.imageExtent = {st.extent.width, st.extent.height, 1};
                ctx.d->vkCmdCopyImageToBuffer(ctx.cmd, st.images[f->index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, st.readback, 1, &copy);

                VkBufferMemoryBarrier2 bmb{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
                bmb.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT; bmb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
                bmb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT; bmb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
                bmb.srcQueueFamilyIndex = bmb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                bmb.buffer = st.readback; bmb.size = VK_WHOLE_SIZE;
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dep.bufferMemoryBarrierCount = 1; dep.pBufferMemoryBarriers = &bmb;
                ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
                return SAGE2_OK;
            }, &vp_ctx);
        (void)rg.use(p_cap, swap_id, render::GraphAccess::ImageTransferSrc);
    }

    (void)rg.export_resource(swap_id, render::GraphAccess::Present);
    if (const Sage2Result cr = rg.compile(s.completed_serial); cr != SAGE2_OK) {
        s.set_diagnostic("M6 VisBuf RenderGraph compile failed: " + rg.last_error());
        return std::unexpected(cr);
    }
    if (const Sage2Result er = rg.execute(s.submission_serial + 1u, s.command, s.timestamp_pool); er != SAGE2_OK) {
        s.set_diagnostic("M6 VisBuf RenderGraph execute failed: " + rg.last_error());
        return std::unexpected(er);
    }
    s.last_graph_stats = rg.stats();
    if (s.last_graph_json.empty()) s.last_graph_json = rg.export_json();
    s.post_initialized = true;
    frame.draw_count = vb_draws;
    return {};
}

Result<Sage2GraphicsFrame> Renderer::draw(Assets& assets, Scene& scene, std::uint32_t width, std::uint32_t height, bool capture,
                                          core::Profiler* profiler) {
    auto& s = *state_;
    const std::uint64_t prof_t0 = core::Profiler::now_ns();
    const auto t0 = std::chrono::steady_clock::now();
    if (!s.surface || !s.device || s.lost || s.fault_state.device_lost) return std::unexpected(SAGE2_GRAPHICS_STATE);
    Sage2GraphicsFrame frame{}; frame.frame_index = s.stats.frames;
    if (!width || !height) { frame.skipped = 1; return frame; }
    if (!s.chain || s.dirty || s.extent.width != width || s.extent.height != height) {
        const auto rebuilt = swapchain(width, height, assets); if (!rebuilt) return std::unexpected(rebuilt.error());
    }
    if (!s.chain || !s.extent.width || !s.extent.height) { frame.skipped = 1; return frame; }
    VK_TRY(s.d.vkWaitForFences(s.device, 1, &s.fence, VK_TRUE, UINT64_MAX));
    // The device is idle here and the command buffer free. A world's grades change when it opens, not while travelling.
    if (s.world && (s.cube_world != s.world || s.cube_revision != s.world->grade_revision())) {
        if (auto r = upload_color_cubes(s, s.world->grade_texels()); !r) return std::unexpected(r.error());
        s.cube_world = s.world; s.cube_revision = s.world->grade_revision();
    }
    s.completed_serial = s.submission_serial;
    (void)s.staging_ring.reclaim(s.completed_serial);
    (void)s.deferred_destroy.reclaim(s.completed_serial);
    if (s.world_drawn && s.world_renderer && s.world) s.world_renderer->readback(*s.world, *s.fields, s.stats.frames);
    else s.visbuf.process_gpu_readback(s.stats.frames);
    if (s.has_pending_timestamps && s.timestamp_pool) {
        s.render_graph.resolve_gpu_timestamps(s.timestamp_pool);
        const auto pt = s.render_graph.pass_timings();
        s.last_pass_timings.assign(pt.begin(), pt.end());
        s.fx.measured(s.last_pass_timings);
        float total_gpu = 0.0f;
        float gbuf_ms = 0.0f, light_ms = 0.0f, svgf_ms = 0.0f, taa_ms = 0.0f;
        for (const auto& p : s.last_pass_timings) {
            total_gpu += p.gpu_ms;
            if (std::strcmp(p.name, "M7GBufferMotion") == 0) gbuf_ms = p.gpu_ms;
            else if (std::strncmp(p.name, "M7HybridLighting", 16) == 0) light_ms = p.gpu_ms;
            else if (std::strncmp(p.name, "M7Svgf", 6) == 0) svgf_ms += p.gpu_ms;
            else if (std::strcmp(p.name, "M7TaaResolveAcesCg") == 0) taa_ms = p.gpu_ms;
        }
        if (s.world_drawn && s.world_renderer) s.world_renderer->lighting().update_pass_timings(gbuf_ms, light_ms, svgf_ms, taa_ms);
        else if (s.m7_hybrid_active) s.lighting.update_pass_timings(gbuf_ms, light_ms, svgf_ms, taa_ms);
        s.last_gpu_total_ms = total_gpu;
        s.last_graph_json = s.render_graph.export_json();
        s.has_pending_timestamps = false;
        if (profiler) {
            for (const auto& p : s.last_pass_timings) {
                profiler->record_span(core::TraceCategory::Gpu, p.name, prof_t0,
                                      static_cast<std::uint64_t>(std::max(0.0f, p.gpu_ms) * 1e6f),
                                      s.stats.frames, p.queue_kind, 0);
            }
        }
    }
    std::uint32_t index{};
    auto result = s.d.vkAcquireNextImageKHR(s.device, s.chain, UINT64_MAX, s.acquired, VK_NULL_HANDLE, &index);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) { s.dirty = true; frame.skipped = 1; return frame; }
    if (result == VK_ERROR_SURFACE_LOST_KHR) return s.fail("acquire surface lost", result, SAGE2_GRAPHICS_SURFACE_LOST);
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) return s.fail("acquire image", result);
    if (result == VK_SUBOPTIMAL_KHR) s.dirty = true;
    VK_TRY(s.d.vkResetCommandBuffer(s.command, 0));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_TRY(s.d.vkBeginCommandBuffer(s.command, &begin));

    const bool is_hybrid_mode = (s.render_settings.render_mode == SAGE2_RENDER_MODE_VISBUF ||
                                 s.render_settings.render_mode == SAGE2_RENDER_MODE_HYBRID_RT_ON);
    const bool ran_visbuf = (is_hybrid_mode && s.visbuf.gpu_ready() && s.present_pipeline);
    const bool ran_pathtrace = (!ran_visbuf && s.render_settings.render_mode == SAGE2_RENDER_MODE_PATH_TRACE && s.pt_pipeline && s.post_pipeline && s.present_pipeline);
    s.fx_active = (ran_visbuf || ran_pathtrace) &&
                  s.fx.prepare({&s.i, &s.d, s.physical, s.device, s.allocator, s.pipeline_cache}, s.extent.width, s.extent.height, s.format);
    if (ran_visbuf) {
        if (auto r = draw_visbuf(assets, scene, index, capture, frame); !r) return std::unexpected(r.error());
    } else if (ran_pathtrace) {
        if (auto r = draw_pathtrace(assets, scene, index, capture, frame); !r) return std::unexpected(r.error());
    } else {
        // M0.3 Reverse-Z Raster Preview pass (preserved verbatim for M0.3 regression tests)
        const std::array<VkImageMemoryBarrier2, 2> initial{{image_barrier(s.images[index], VK_IMAGE_ASPECT_COLOR_BIT,
            s.initialized[index] ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT),
            image_barrier(s.depth, VK_IMAGE_ASPECT_DEPTH_BIT, s.depth_initialized ? VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, s.depth_initialized ? VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT : VK_PIPELINE_STAGE_2_NONE,
            s.depth_initialized ? VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : 0,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)}};
        barriers(s, initial);
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}; color.imageView = s.views[index]; color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; color.storeOp = VK_ATTACHMENT_STORE_OP_STORE; color.clearValue.color = {{.018f, .032f, .065f, 1}};
        VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}; depth.imageView = s.depth_view; depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; depth.clearValue.depthStencil = {0,0};
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO}; rendering.renderArea.extent = s.extent; rendering.layerCount = 1; rendering.colorAttachmentCount = 1; rendering.pColorAttachments = &color; rendering.pDepthAttachment = &depth;
        s.d.vkCmdBeginRendering(s.command, &rendering);
        const VkViewport viewport{0, 0, float(s.extent.width), float(s.extent.height), 0, 1}; const VkRect2D scissor{{0,0}, s.extent};
        s.d.vkCmdSetViewport(s.command, 0, 1, &viewport); s.d.vkCmdSetScissor(s.command, 0, 1, &scissor);
        auto view = scene.registry().view<Transform, Renderable>();
        std::vector<Sage2Entity> draw_list; for (auto entity : view) draw_list.push_back(entity);
        std::sort(draw_list.begin(), draw_list.end(), [&](auto a, auto b) { return view.get<Transform>(a).position.z > view.get<Transform>(b).position.z; });
        for (auto entity : draw_list) {
            const auto& binding = view.get<Renderable>(entity); const auto& transform = view.get<Transform>(entity);
            const auto mesh = assets.meshes.get(binding.mesh); const auto material = assets.materials.get(binding.material);
            if (!mesh || !material || !(*mesh)->gpu || !(*mesh)->gpu->buffer || !(*material)->gpu) continue;
            const auto texture = assets.textures.get((*material)->gpu->texture); const auto shader = assets.shaders.get((*material)->gpu->shader);
            if (!texture || !shader || !(*texture)->gpu || !(*shader)->gpu || !(*shader)->gpu->pipeline) continue;
            Push push{}; push.offset[0] = transform.position.x; push.offset[1] = transform.position.y; push.depth = transform.position.z;
            push.texture = (*texture)->gpu->descriptor_index; push.scale[0] = transform.scale.x; push.scale[1] = transform.scale.y;
            std::copy((*material)->gpu->tint.begin(), (*material)->gpu->tint.end(), push.tint);
            s.d.vkCmdBindPipeline(s.command, VK_PIPELINE_BIND_POINT_GRAPHICS, (*shader)->gpu->pipeline);
            s.d.vkCmdBindDescriptorSets(s.command, VK_PIPELINE_BIND_POINT_GRAPHICS, s.pipeline_layout, 0, 1, &s.descriptor_set, 0, nullptr);
            s.d.vkCmdPushConstants(s.command, s.pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
            const VkDeviceSize offset{}; s.d.vkCmdBindVertexBuffers(s.command, 0, 1, &(*mesh)->gpu->buffer, &offset);
            s.d.vkCmdDraw(s.command, 3, 1, 0, 0); ++frame.draw_count;
        }
        s.d.vkCmdEndRendering(s.command);
        auto barrier = image_barrier(s.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            capture ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            capture ? VK_PIPELINE_STAGE_2_COPY_BIT : VK_PIPELINE_STAGE_2_NONE, capture ? VK_ACCESS_2_TRANSFER_READ_BIT : 0);
        barriers(s, {&barrier, 1});
        if (capture) {
            VkBufferImageCopy copy{}; copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; copy.imageExtent = {s.extent.width,s.extent.height,1};
            s.d.vkCmdCopyImageToBuffer(s.command, s.images[index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.readback, 1, &copy);
            VkBufferMemoryBarrier2 buffer{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2}; buffer.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT; buffer.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            buffer.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT; buffer.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT; buffer.srcQueueFamilyIndex = buffer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            buffer.buffer = s.readback; buffer.size = VK_WHOLE_SIZE;
            VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dependency.bufferMemoryBarrierCount = 1; dependency.pBufferMemoryBarriers = &buffer; s.d.vkCmdPipelineBarrier2(s.command, &dependency);
            barrier = image_barrier(s.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_NONE, 0); barriers(s, {&barrier, 1});
        }
        s.depth_initialized = true;
    }

    VK_TRY(s.d.vkEndCommandBuffer(s.command));
    VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}; wait.semaphore = s.acquired; wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}; signal.semaphore = s.ready[index]; signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkCommandBufferSubmitInfo command{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}; command.commandBuffer = s.command;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2}; submit.waitSemaphoreInfoCount = 1; submit.pWaitSemaphoreInfos = &wait;
    submit.signalSemaphoreInfoCount = 1; submit.pSignalSemaphoreInfos = &signal; submit.commandBufferInfoCount = 1; submit.pCommandBufferInfos = &command;
    VK_TRY(s.d.vkResetFences(s.device, 1, &s.fence));
    result = s.d.vkQueueSubmit2(s.queue, 1, &submit, s.fence);
    if (result != VK_SUCCESS) {
        s.lost = true;
        if (result == VK_ERROR_DEVICE_LOST) {
            s.fault_state.query_vk_fault(s.device, s.d);
            s.set_diagnostic(s.fault_state.breadcrumb);
        }
        return s.fail("vkQueueSubmit2", result);
    }
    ++s.submission_serial;
    if (s.fx_active) s.fx.submitted();
    s.has_pending_timestamps = ((ran_pathtrace || ran_visbuf) && s.timestamp_pool != VK_NULL_HANDLE);
    s.initialized[index] = true;
    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR}; present.waitSemaphoreCount = 1; present.pWaitSemaphores = &s.ready[index];
    present.swapchainCount = 1; present.pSwapchains = &s.chain; present.pImageIndices = &index;
    result = s.d.vkQueuePresentKHR(s.queue, &present);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) s.dirty = true;
    else if (result == VK_ERROR_SURFACE_LOST_KHR) return s.fail("present surface lost", result, SAGE2_GRAPHICS_SURFACE_LOST);
    else if (result != VK_SUCCESS) return s.fail("present", result);
    ++s.stats.frames; s.stats.draw_calls += frame.draw_count;
    frame.frame_index = s.stats.frames; frame.width = s.extent.width; frame.height = s.extent.height;
    if (capture) {
        VK_TRY(s.d.vkWaitForFences(s.device, 1, &s.fence, VK_TRUE, UINT64_MAX)); VK_TRY(vmaInvalidateAllocation(s.allocator, s.readback_memory, 0, VK_WHOLE_SIZE));
        s.completed_serial = s.submission_serial;
        if (s.has_pending_timestamps && s.timestamp_pool) {
            s.render_graph.resolve_gpu_timestamps(s.timestamp_pool);
            const auto pt = s.render_graph.pass_timings();
            s.last_pass_timings.assign(pt.begin(), pt.end());
            s.fx.measured(s.last_pass_timings);
            float total_gpu = 0.0f;
            for (const auto& p : s.last_pass_timings) total_gpu += p.gpu_ms;
            s.last_gpu_total_ms = total_gpu;
            s.last_graph_json = s.render_graph.export_json();
            s.has_pending_timestamps = false;
        }
        frame.captured_bytes = frame.width * frame.height * 4; s.pixels.resize(frame.captured_bytes);
        std::memcpy(s.pixels.data(), s.mapped_readback, s.pixels.size());
        if (s.format == VK_FORMAT_B8G8R8A8_SRGB || s.format == VK_FORMAT_B8G8R8A8_UNORM)
            for (std::size_t n = 0; n < s.pixels.size(); n += 4) std::swap(s.pixels[n], s.pixels[n+2]);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const float ms = std::chrono::duration<float, std::milli>(t1 - t0).count();
    s.lookdev_stats.last_frame_ms = ms;
    s.lookdev_stats.avg_frame_ms = s.lookdev_stats.avg_frame_ms <= 0.0f ? ms : (s.lookdev_stats.avg_frame_ms * 0.9f + ms * 0.1f);
    if (profiler) {
        profiler->record_frame(ms, s.last_gpu_total_ms);
        profiler->record_span(core::TraceCategory::Cpu, "renderer.draw", prof_t0,
                              core::Profiler::now_ns() - prof_t0, s.stats.frames, 0, 0);
    }
    return frame;
}

render::ReshadeFx& Renderer::effects() noexcept { return state_->fx; }

Sage2RenderGraphStats Renderer::render_graph_stats() const noexcept {
    return state_->last_graph_stats;
}

Sage2MemoryStats Renderer::memory_stats() const noexcept {
    auto& s = *state_;
    Sage2MemoryStats out{};
    if (s.allocator) {
        VmaTotalStatistics stats{};
        vmaCalculateStatistics(s.allocator, &stats);
        out.vma_usage_bytes = stats.total.statistics.allocationBytes;
        out.vma_block_bytes = stats.total.statistics.blockBytes;
        out.vma_allocation_count = stats.total.statistics.allocationCount;

        VmaBudget budgets[VK_MAX_MEMORY_HEAPS]{};
        vmaGetHeapBudgets(s.allocator, budgets);
        VkPhysicalDeviceMemoryProperties mp{};
        s.i.vkGetPhysicalDeviceMemoryProperties(s.physical, &mp);
        std::uint64_t total_budget = 0u;
        for (std::uint32_t i = 0; i < mp.memoryHeapCount; ++i) {
            total_budget += budgets[i].budget;
        }
        out.vma_budget_bytes = total_budget;
    }
    out.staging_used_bytes = s.staging_ring.used_bytes();
    out.staging_capacity_bytes = s.staging_ring.capacity();
    if (s.device && s.pipeline_cache) {
        std::size_t pc_bytes = 0;
        if (s.d.vkGetPipelineCacheData(s.device, s.pipeline_cache, &pc_bytes, nullptr) == VK_SUCCESS) {
            out.pipeline_cache_bytes = static_cast<std::uint64_t>(pc_bytes);
        }
    }
    out.deferred_pending_count = s.deferred_destroy.pending_count();
    out.deferred_reclaimed_total = s.deferred_destroy.reclaimed_total();
    return out;
}

Sage2QueueCaps Renderer::queue_caps() const noexcept {
    auto& s = *state_;
    Sage2QueueCaps out{};
    out.graphics_family = s.family;
    out.compute_family = s.compute_family;
    out.transfer_family = s.transfer_family;
    out.has_async_compute = s.has_async_compute ? 1u : 0u;
    out.has_dedicated_transfer = s.has_dedicated_transfer ? 1u : 0u;
    out.has_timestamps = s.has_timestamps ? 1u : 0u;
    out.has_device_fault = s.fault_state.supported ? 1u : 0u;
    out.device_lost = (s.lost || s.fault_state.device_lost) ? 1u : 0u;
    out.timestamp_period_ns = s.timestamp_period_ns;
    return out;
}

std::vector<Sage2GpuPassTiming> Renderer::pass_timings() const {
    return state_->last_pass_timings;
}

std::string Renderer::export_graph_json() const {
    return state_->last_graph_json;
}

// ------------------------------------------------------------------ M6 Visibility Buffer API
Sage2VisBufSettings Renderer::visbuf_settings() const noexcept { return state_->visbuf.settings(); }
Result<void> Renderer::set_visbuf_settings(const Sage2VisBufSettings& s) {
    state_->visbuf.set_settings(s);
    return {};
}
Sage2VisBufStats Renderer::visbuf_stats() const noexcept {
    return state_->world_drawn && state_->world_renderer ? state_->world_renderer->visbuf().stats() : state_->visbuf.stats();
}
Result<void> Renderer::set_visbuf_streaming_foci(std::span<const Sage2Vec3> foci) {
    state_->visbuf.set_streaming_foci(foci);
    return {};
}
void Renderer::visbuf_decal_clear() noexcept { state_->visbuf.clear_decals(); }
Result<void> Renderer::visbuf_decal_add(const Sage2DecalDesc& decal) {
    return state_->visbuf.add_decal(decal) ? Result<void>{} : std::unexpected(SAGE2_ERROR_CAPACITY);
}
Result<std::uint32_t> Renderer::visbuf_cook_mesh(const Assets& assets, Sage2AssetHandle mesh) {
    const auto m = assets.meshes.get(mesh);
    if (!m || !(*m)->gpu || (*m)->gpu->bvh.triangles.empty()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    const std::uint32_t pages = state_->visbuf.register_mesh(mesh, (*m)->gpu->bvh.triangles);
    return pages;
}
Result<void> Renderer::visbuf_build_courtyard_showcase(std::uint32_t target_millions_tris) {
    auto& s = *state_;
    if (auto w = idle(); !w) return w;
    s.camera = s.visbuf.build_courtyard_showcase(target_millions_tris);
    s.m7_hybrid_active = false;
    s.render_settings.render_mode = SAGE2_RENDER_MODE_VISBUF;
    s.render_settings.exposure_ev = -0.35f;
    s.atmosphere_settings.enabled = 1u;
    s.atmosphere_settings.sun_elevation_deg = 22.0f;
    s.atmosphere_settings.sun_azimuth_deg = 32.0f;
    s.atmosphere_settings.sun_intensity = 22.0f;
    s.last_atmo_hash = 0;
    s.last_aerial_hash = 0;
    return {};
}
std::vector<Sage2ClusterPageInfo> Renderer::visbuf_page_snapshot() const {
    std::vector<Sage2ClusterPageInfo> out;
    state_->visbuf.page_snapshot(out);
    return out;
}

// ------------------------------------------------------------------ M7 Toggleable Hybrid Lighting & RT GI API
Sage2LightingCaps Renderer::lighting_caps() const noexcept { return state_->lighting.caps(); }
Sage2LightingSettings Renderer::lighting_settings() const noexcept { return state_->lighting.settings(); }
Result<void> Renderer::set_lighting_settings(const Sage2LightingSettings& ls) {
    auto& s = *state_;
    s.lighting.set_settings(ls);
    s.m7_hybrid_active = true;
    if (s.render_settings.render_mode == SAGE2_RENDER_MODE_HYBRID_RT_OFF ||
        s.render_settings.render_mode == SAGE2_RENDER_MODE_HYBRID_RT_ON) {
        s.render_settings.render_mode = ls.rt_enabled ? SAGE2_RENDER_MODE_HYBRID_RT_ON : SAGE2_RENDER_MODE_HYBRID_RT_OFF;
    }
    return {};
}
Sage2LightingStats Renderer::lighting_stats() const noexcept {
    return state_->world_drawn && state_->world_renderer ? state_->world_renderer->lighting().stats() : state_->lighting.stats();
}
Result<void> Renderer::set_lighting_rt_enabled(bool enabled) {
    auto& s = *state_;
    s.lighting.set_rt_enabled(enabled);
    s.m7_hybrid_active = true;
    s.render_settings.render_mode = enabled ? SAGE2_RENDER_MODE_HYBRID_RT_ON : SAGE2_RENDER_MODE_HYBRID_RT_OFF;
    return {};
}
void Renderer::lighting_light_clear() noexcept { state_->lighting.clear_lights(); }
Result<void> Renderer::lighting_light_add(const Sage2LightDesc& light) {
    return state_->lighting.add_light(light) ? Result<void>{} : std::unexpected(SAGE2_ERROR_CAPACITY);
}
Result<void> Renderer::lighting_build_firelit_courtyard_showcase(Assets& assets, Scene& scene, std::uint32_t target_millions_tris) {
    auto& s = *state_;
    if (auto w = idle(); !w) return w;
    // 1. Build 20M+ virtual-polygon Asian Pagoda Courtyard geometry in M6 VisBuf
    s.camera = s.visbuf.build_courtyard_showcase(target_millions_tris);
    // 2. Build compact world-space GPU SAH Proxy BVH + glowing fire braziers
    render::SceneProxyBvh proxy_bvh;
    s.visbuf.build_proxy_bvh(proxy_bvh, true);
    s.lighting.set_proxy_bvh(std::move(proxy_bvh));
    s.lighting.populate_firelit_courtyard_lights();

    // 3. Configure dramatic twilight rain-slicked courtyard atmosphere & lighting (notes/thoughts.md §6!)
    auto ls = render::HybridLightingPipeline::default_settings();
    ls.rt_enabled = 0u; // Start in RT-OFF; live toggle switches cleanly to RT-ON with 0 reallocs!
    ls.rain_wetness = 0.85f;
    ls.fire_intensity_scale = 1.25f;
    ls.gi_intensity = 1.35f;
    ls.enable_acescg = 1u;
    ls.enable_svgf = 1u;
    ls.enable_taa = 1u;
    s.lighting.set_settings(ls);
    s.m7_hybrid_active = true;

    s.render_settings.render_mode = SAGE2_RENDER_MODE_HYBRID_RT_OFF;
    s.render_settings.exposure_ev = 0.30f;
    s.render_settings.tonemap_mode = SAGE2_TONEMAP_AGX;
    s.render_settings.rays_per_pixel = 4u;
    s.render_settings.bounces_per_ray = 4u;
    s.render_settings.accumulate = 1u;
    s.atmosphere_settings.enabled = 1u;
    s.atmosphere_settings.sun_elevation_deg = 3.8f;
    s.atmosphere_settings.sun_azimuth_deg = 36.0f;
    s.atmosphere_settings.sun_intensity = 14.0f;
    s.atmosphere_settings.aerial_strength = 0.85f;
    s.last_atmo_hash = 0;
    s.last_aerial_hash = 0;

    // 4. Populate matching symmetrical Reference Path Tracer (M1) proxy courtyard in Assets/Scene so live
    //    HYBRID_RT_OFF <-> HYBRID_RT_ON <-> REFERENCE_PT switching compares the SAME firelit courtyard!
    release_demo(assets, scene);
    auto unit_box_res = create_primitive_mesh(assets, 0x4D37000100000001ULL, SAGE2_PRIMITIVE_BOX);
    if (unit_box_res) {
        s.owned_assets.push_back(*unit_box_res);
        // Create 5 representative courtyard PBR materials matching the proxy BVH (stone, roof, vermilion, fire, wet floor)
        struct MatSpec { std::uint64_t id; Sage2MaterialParams p; };
        const std::array<MatSpec, 5> mspecs{{
            {1u, {{0.24f, 0.25f, 0.24f, 1.0f}, {0,0,0,0}, {0,0,0,0}, 0.0f, 0.14f, 1.5f, 0}}, // wet flagstone/stone
            {2u, {{0.11f, 0.16f, 0.21f, 1.0f}, {0,0,0,0}, {0,0,0,0}, 0.08f, 0.22f, 1.5f, 0}}, // wet roof tile
            {3u, {{0.48f, 0.11f, 0.08f, 1.0f}, {0,0,0,0}, {0,0,0,0}, 0.02f, 0.28f, 1.5f, 0}}, // vermilion pillar
            {4u, {{1.00f, 0.55f, 0.15f, 1.0f}, {1.00f, 0.44f, 0.10f, 26.0f}, {0,0,0,0}, 0.0f, 0.20f, 1.5f, 0}}, // fire flame
            {5u, {{0.36f, 0.35f, 0.33f, 1.0f}, {0,0,0,0}, {0,0,0,0}, 0.0f, 0.48f, 1.5f, 0}}, // granite wall/plinth
        }};
        std::array<Sage2AssetHandle, 5> mhandles{};
        for (std::size_t i = 0; i < mspecs.size(); ++i) {
            if (auto mh = assets.create(0x4D37000200000000ULL + mspecs[i].id, SAGE2_ASSET_MATERIAL, {sizeof(Sage2MaterialParams), 0})) {
                mhandles[i] = *mh;
                s.owned_assets.push_back(*mh);
                (void)set_material_params(assets, *mh, mspecs[i].p);
            }
        }
        // Sort hero proxy boxes by distance to courtyard focal point (0, 5, -9) (with emitters & central pagoda first!)
        // so Reference PT renders the complete symmetrical firelit courtyard (central pagoda, both watchtowers, bridge, walls, floor & braziers).
        std::vector<render::GpuProxyBox> sorted_boxes(s.lighting.proxy_bvh().boxes().begin(),
                                                      s.lighting.proxy_bvh().boxes().end());
        auto box_score = [](const render::GpuProxyBox& bx) noexcept {
            const float cx = 0.5f * (bx.bmin_rough[0] + bx.bmax_metal[0]);
            const float cy = 0.5f * (bx.bmin_rough[1] + bx.bmax_metal[1]);
            const float cz = 0.5f * (bx.bmin_rough[2] + bx.bmax_metal[2]);
            const float dx = cx;
            const float dy = (cy - 5.0f) * 0.5f;
            const float dz = cz + 9.0f;
            float d2 = dx * dx + dy * dy + dz * dz;
            if (bx.emissive_pad[3] > 0.5f) d2 *= 0.25f; // prioritize glowing fire braziers
            return d2;
        };
        std::sort(sorted_boxes.begin(), sorted_boxes.end(),
                  [&](const render::GpuProxyBox& a, const render::GpuProxyBox& b) {
                      return box_score(a) < box_score(b);
                  });

        std::uint32_t spawned = 0u;
        for (const auto& bx : sorted_boxes) {
            if (spawned >= 180u) break;
            const float cx = 0.5f * (bx.bmin_rough[0] + bx.bmax_metal[0]);
            const float cy = 0.5f * (bx.bmin_rough[1] + bx.bmax_metal[1]);
            const float cz = 0.5f * (bx.bmin_rough[2] + bx.bmax_metal[2]);
            const float sx = std::max(0.05f, bx.bmax_metal[0] - bx.bmin_rough[0]);
            const float sy = std::max(0.05f, bx.bmax_metal[1] - bx.bmin_rough[1]);
            const float sz = std::max(0.05f, bx.bmax_metal[2] - bx.bmin_rough[2]);
            if (cx * cx + cz * cz > 45.0f * 45.0f) continue;
            auto ent = scene.create();
            if (!ent) break;
            s.owned_entities.push_back(*ent);
            (void)scene.set_transform(*ent, {{cx, cy, cz}, {0, 0, 0, 1}, {sx, sy, sz}});
            std::size_t mi = 0u;
            if (bx.emissive_pad[3] > 0.5f) mi = 3u;
            else if (bx.albedo_style[3] == 1.0f) mi = 1u;
            else if (bx.albedo_style[3] == 2.0f) mi = 2u;
            else if (bx.albedo_style[3] == 0.0f || bx.albedo_style[3] == 4.0f) mi = 4u;
            (void)scene.set_renderable(*ent, {*unit_box_res, mhandles[mi]});
            ++spawned;
        }
    }
    s.lookdev_stats.accumulated_frames = 0;
    return {};
}

void Renderer::release_demo(Assets& assets, Scene& scene) {
    (void)idle();
    for (auto entity : state_->owned_entities) (void)scene.destroy(entity);
    for (auto handle : state_->owned_assets) (void)assets.erase(handle);
    state_->owned_entities.clear(); state_->owned_assets.clear();
}

Sage2GraphicsInfo Renderer::info() const {
    auto& s = *state_; auto result = s.stats;
    result.instance = reinterpret_cast<std::uintptr_t>(s.instance);
    result.validation_errors = s.errors.load(); result.validation_warnings = s.warnings.load();
    if (s.allocator) { VmaTotalStatistics statistics{}; vmaCalculateStatistics(s.allocator, &statistics); result.vma_bytes = statistics.total.statistics.allocationBytes; }
    { const std::lock_guard lock{s.diagnostic_mutex}; std::snprintf(result.diagnostic, sizeof(result.diagnostic), "%s", s.diagnostic.c_str()); }
    return result;
}

const std::vector<std::uint8_t>& Renderer::pixels() const { return state_->pixels; }

// ------------------------------------------------------------------ M1 Look-Dev API
Sage2RenderSettings Renderer::settings() const noexcept { return state_->render_settings; }

Result<void> Renderer::set_settings(const Sage2RenderSettings& s) {
    if (s.render_mode > SAGE2_RENDER_MODE_HYBRID_RT_ON || s.debug_mode > SAGE2_DEBUG_DEPTH ||
        s.rays_per_pixel == 0 || s.rays_per_pixel > 32 || s.bounces_per_ray == 0 || s.bounces_per_ray > 16 ||
        s.accumulate > 1 || s.tonemap_mode > SAGE2_TONEMAP_LINEAR || s.reserved != 0 ||
        !std::isfinite(s.exposure_ev) || !std::isfinite(s.sky_intensity) ||
        !std::isfinite(s.render_scale) || s.render_scale < 0.25f || s.render_scale > 1.0f) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    state_->render_settings = s;
    if (s.render_mode == SAGE2_RENDER_MODE_HYBRID_RT_ON) {
        state_->lighting.set_rt_enabled(true);
        state_->m7_hybrid_active = true;
    } else if (s.render_mode == SAGE2_RENDER_MODE_HYBRID_RT_OFF && state_->m7_hybrid_active) {
        state_->lighting.set_rt_enabled(false);
    }
    state_->lookdev_stats.accumulated_frames = 0;
    return {};
}

Sage2PostSettings Renderer::post_settings() const noexcept { return state_->post_settings; }

Result<void> Renderer::set_post_settings(const Sage2PostSettings& p) {
    if (p.reserved != 0 || p.denoise_enabled > 1 || p.auto_exposure > 1 || p.fog_enabled > 1 ||
        !std::isfinite(p.bloom_intensity) || p.bloom_intensity < 0.0f || p.bloom_intensity > 4.0f ||
        !std::isfinite(p.bloom_threshold) || p.bloom_threshold < 0.1f || p.bloom_threshold > 20.0f ||
        !std::isfinite(p.fog_density) || p.fog_density < 0.0f || p.fog_density > 2.0f ||
        !std::isfinite(p.fog_height_falloff) || p.fog_height_falloff < 0.05f || p.fog_height_falloff > 10.0f) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    state_->post_settings = p;
    return {};
}

Sage2Camera Renderer::camera() const noexcept { return state_->camera; }

Result<void> Renderer::set_camera(const Sage2Camera& cam) {
    if (!valid_camera(cam)) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    state_->camera = cam;
    state_->lookdev_stats.accumulated_frames = 0;
    return {};
}

Result<Sage2MaterialParams> Renderer::material_params(const Assets& assets, Sage2AssetHandle material) const {
    const auto rec = assets.materials.get(material);
    if (!rec) return std::unexpected(rec.error());
    if (!(*rec)->gpu) {
        return Sage2MaterialParams{{0.82f, 0.82f, 0.82f, 1.0f}, {0, 0, 0, 0}, {0, 0, 0, 0}, 0.0f, 0.45f, 1.5f, SAGE2_MAT_FLAG_DEFAULT};
    }
    return (*rec)->gpu->pbr;
}

Result<void> Renderer::set_material_params(Assets& assets, Sage2AssetHandle material, const Sage2MaterialParams& params) {
    if (params.flags > SAGE2_MAT_FLAG_GLASS || !std::isfinite(params.metallic) || !std::isfinite(params.roughness) ||
        !std::isfinite(params.ior) || params.ior < 1.0f || params.ior > 4.0f) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    for (int i = 0; i < 4; ++i) {
        if (!std::isfinite(params.base_color[i]) || !std::isfinite(params.emission[i]) || !std::isfinite(params.absorption[i]))
            return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    auto rec = assets.materials.edit(material);
    if (!rec) return std::unexpected(rec.error());
    if (!(*rec)->gpu) {
        auto gm = std::make_shared<GpuMaterial>();
        gm->texture = state_->texture_handle;
        gm->shader = state_->shader_handle;
        (*rec)->gpu = std::move(gm);
    }
    (*rec)->gpu->pbr = params;
    (*rec)->gpu->tint = {params.base_color[0], params.base_color[1], params.base_color[2], params.base_color[3]};
    state_->lookdev_stats.accumulated_frames = 0;
    return {};
}

void Renderer::reset_accumulation() noexcept {
    state_->lookdev_stats.accumulated_frames = 0;
}

Result<Sage2AssetHandle> Renderer::create_custom_mesh(Assets& assets, Sage2AssetGuid guid,
                                                      std::uint64_t user_tag,
                                                      std::vector<render::GpuTriangle> triangles) {
    if (triangles.empty()) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    auto bvh = render::build_bvh(std::move(triangles));
    const std::uint64_t bytes = bvh.triangles.size() * sizeof(render::GpuTriangle) +
                                bvh.nodes.size() * sizeof(render::BvhNode) +
                                bvh.indices.size() * sizeof(std::uint32_t);
    auto mh = assets.create(guid, SAGE2_ASSET_MESH, {bytes, user_tag});
    if (!mh) return std::unexpected(mh.error());
    auto gm = std::make_shared<GpuMesh>();
    gm->state = state_;
    gm->bvh = std::move(bvh);
    (*assets.meshes.edit(*mh))->gpu = std::move(gm);
    ++state_->geometry_revision;
    return *mh;
}

Result<Sage2AssetHandle> Renderer::create_primitive_mesh(Assets& assets, Sage2AssetGuid guid, std::uint32_t kind) {
    if (kind > SAGE2_PRIMITIVE_QUAD) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    std::vector<render::GpuTriangle> tris;
    if (kind == SAGE2_PRIMITIVE_SPHERE) tris = render::make_uv_sphere(0.55f, 24, 36);
    else if (kind == SAGE2_PRIMITIVE_BOX) tris = render::make_box(0.5f, 0.5f, 0.5f);
    else tris = render::make_quad_xz(7.5f, 7.5f);
    return create_custom_mesh(assets, guid, kind, std::move(tris));
}

Result<std::pair<Sage2AssetHandle, Sage2AssetHandle>> Renderer::load_gltf_mesh(
    Assets& assets, Sage2AssetGuid guid, std::string_view path) {
    auto loaded = render::load_gltf_mesh(path, true);
    if (!loaded) {
        state_->set_diagnostic(loaded.error());
        return std::unexpected(SAGE2_GRAPHICS_ERROR);
    }
    const std::uint64_t bytes = loaded->bvh.triangles.size() * sizeof(render::GpuTriangle) +
                                loaded->bvh.nodes.size() * sizeof(render::BvhNode) +
                                loaded->bvh.indices.size() * sizeof(std::uint32_t);
    auto mh = assets.create(guid, SAGE2_ASSET_MESH, {bytes, 0x474C5446ULL});
    if (!mh) return std::unexpected(mh.error());
    auto gm = std::make_shared<GpuMesh>();
    gm->state = state_;
    gm->bvh = std::move(loaded->bvh);
    (*assets.meshes.edit(*mh))->gpu = std::move(gm);

    const Sage2AssetGuid mat_guid = guid ^ 0xA5A5000000000001ULL;
    auto mat_h = assets.create(mat_guid, SAGE2_ASSET_MATERIAL, {sizeof(GpuMaterial), 0x474C5446ULL});
    if (!mat_h) {
        (void)assets.erase(*mh);
        return std::unexpected(mat_h.error());
    }
    auto gmat = std::make_shared<GpuMaterial>();
    gmat->texture = state_->texture_handle;
    gmat->shader = state_->shader_handle;
    std::memcpy(gmat->pbr.base_color, loaded->material.base_color, sizeof(gmat->pbr.base_color));
    std::memcpy(gmat->pbr.emission, loaded->material.emission, sizeof(gmat->pbr.emission));
    gmat->pbr.metallic = loaded->material.metallic;
    gmat->pbr.roughness = loaded->material.roughness;
    gmat->pbr.ior = loaded->material.ior;
    if (state_->device) {
        if (!loaded->material.base_color_tex.rgba8.empty()) {
            if (auto idx = upload_material_texture(loaded->material.base_color_tex.width,
                                                   loaded->material.base_color_tex.height,
                                                   true, loaded->material.base_color_tex.rgba8)) {
                gmat->base_color_tex = *idx;
            }
        }
        if (!loaded->material.metallic_roughness_tex.rgba8.empty()) {
            if (auto idx = upload_material_texture(loaded->material.metallic_roughness_tex.width,
                                                   loaded->material.metallic_roughness_tex.height,
                                                   false, loaded->material.metallic_roughness_tex.rgba8)) {
                gmat->mr_tex = *idx;
            }
        }
        if (!loaded->material.normal_tex.rgba8.empty()) {
            if (auto idx = upload_material_texture(loaded->material.normal_tex.width,
                                                   loaded->material.normal_tex.height,
                                                   false, loaded->material.normal_tex.rgba8)) {
                gmat->normal_tex = *idx;
            }
        }
    }
    (*assets.materials.edit(*mat_h))->gpu = std::move(gmat);

    ++state_->geometry_revision;
    state_->set_diagnostic("Loaded glTF mesh: " + loaded->name);
    return std::pair{*mh, *mat_h};
}


Result<Sage2Entity> Renderer::import_gltf_scene(Assets& assets, Scene& scene, Sage2AssetGuid guid,
                                               std::string_view path, float meters_per_unit) {
    auto loaded=render::load_gltf_scene(path);
    if (!loaded) { state_->set_diagnostic(loaded.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }
    if (auto ready=idle(); !ready) return std::unexpected(ready.error());
    auto& registry=scene.registry();
    std::vector<Sage2AssetHandle> handles;
    std::vector<Sage2Entity> entities;
    std::vector<std::uint32_t> uploaded_textures;
    auto rollback=[&](Sage2Result error) -> Result<Sage2Entity> {
        scene.destroy_many(entities);
        for (auto handle : handles) (void)assets.erase(handle);
        for (auto index : uploaded_textures) release_material_texture(index);
        return std::unexpected(error);
    };
    std::uint64_t serial=0;
    if (guid>UINT64_MAX-loaded->materials.size()-loaded->primitives.size()-1)
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    std::vector<Sage2AssetHandle> materials;
    for (const auto& source : loaded->materials) {
        auto handle=assets.create(guid+(++serial),SAGE2_ASSET_MATERIAL,{sizeof(GpuMaterial),0x5343454EULL});
        if (!handle) return rollback(handle.error());
        handles.push_back(*handle); materials.push_back(*handle);
        auto material=std::make_shared<GpuMaterial>();
        material->texture=state_->texture_handle; material->shader=state_->shader_handle;
        std::copy(std::begin(source.base_color),std::end(source.base_color),material->pbr.base_color);
        std::copy(std::begin(source.emission),std::end(source.emission),material->pbr.emission);
        material->pbr.metallic=source.metallic; material->pbr.roughness=source.roughness; material->pbr.ior=source.ior;
        material->alpha_mode=source.alpha_mode; material->alpha_cutoff=source.alpha_cutoff;
        material->double_sided=source.double_sided; material->normal_scale=source.normal_scale;
        material->occlusion_strength=source.occlusion_strength; material->transmission=source.transmission;
        auto upload=[&](const render::LoadedTexture2D& texture,std::uint32_t& slot) -> Result<void> {
            if (texture.rgba8.empty()) return {};
            if (!state_->device) return std::unexpected(SAGE2_GRAPHICS_STATE);
            auto index=upload_material_texture(texture.width,texture.height,texture.srgb,texture.rgba8);
            if (!index) return std::unexpected(index.error());
            slot=*index; uploaded_textures.push_back(*index); return {};
        };
        if (auto r=upload(source.base_color_tex,material->base_color_tex);!r) return rollback(r.error());
        if (auto r=upload(source.metallic_roughness_tex,material->mr_tex);!r) return rollback(r.error());
        if (auto r=upload(source.normal_tex,material->normal_tex);!r) return rollback(r.error());
        if (auto r=upload(source.emissive_tex,material->emissive_tex);!r) return rollback(r.error());
        if (auto r=upload(source.occlusion_tex,material->occlusion_tex);!r) return rollback(r.error());
        if (auto r=upload(source.transmission_tex,material->transmission_tex);!r) return rollback(r.error());
        (*assets.materials.edit(*handle))->gpu=std::move(material);
    }
    const auto empty=std::count_if(loaded->primitives.begin(),loaded->primitives.end(),[](const auto& primitive){return primitive.bvh.triangles.empty();});
    std::vector<Sage2AssetHandle> meshes;
    for (auto& primitive : loaded->primitives) {
        auto handle=assets.create(guid+(++serial),SAGE2_ASSET_MESH,{primitive.bvh.triangles.size()*sizeof(render::GpuTriangle),0x5343454EULL});
        if (!handle) return rollback(handle.error());
        handles.push_back(*handle); meshes.push_back(*handle);
        auto mesh=std::make_shared<GpuMesh>(); mesh->state=state_; mesh->bvh=std::move(primitive.bvh);
        (*assets.meshes.edit(*handle))->gpu=std::move(mesh);
    }
    auto root=scene.create();
    if (!root) return rollback(root.error());
    entities.push_back(*root);
    Transform root_transform=identity_transform;
    root_transform.scale={meters_per_unit,meters_per_unit,meters_per_unit};
    (void)scene.set_transform(*root,root_transform);
    registry.emplace<ImportedNode>(*root,*root,UINT32_MAX,UINT32_MAX);
    std::vector<Sage2Entity> node_entities;
    ankerl::unordered_dense::map<std::uint32_t,Sage2Entity> by_index;
    ankerl::unordered_dense::map<std::uint32_t,std::vector<std::size_t>> mesh_primitives;
    for (std::size_t p=0;p<loaded->primitives.size();++p) mesh_primitives[loaded->primitives[p].mesh_index].push_back(p);
    for (const auto& node : loaded->nodes) {
        auto entity=scene.create();
        if (!entity) return rollback(entity.error());
        entities.push_back(*entity); node_entities.push_back(*entity); by_index.emplace(node.node_index,*entity);
        if (auto r=scene.set_transform(*entity,node.transform);!r) return rollback(r.error());
        registry.emplace<LocalMatrix>(*entity,node.local);
        registry.emplace<ImportedNode>(*entity,*root,node.node_index,UINT32_MAX);
    }
    for (std::size_t i=0;i<loaded->nodes.size();++i) {
        const auto& node=loaded->nodes[i];
        Sage2Entity parent=*root;
        if (node.parent_index!=UINT32_MAX) parent=by_index.at(node.parent_index);
        (void)scene.set_parent(node_entities[i],parent);
        const auto primitives=mesh_primitives.find(node.mesh_index);
        if (primitives==mesh_primitives.end()) continue;
        for (auto p : primitives->second) {
            const auto& primitive=loaded->primitives[p];
            auto entity=scene.create();
            if (!entity) return rollback(entity.error());
            entities.push_back(*entity);
            (void)scene.set_parent(*entity,node_entities[i]);
            (void)scene.set_renderable(*entity,{meshes[p],materials[primitive.material_index]});
            registry.emplace<ImportedNode>(*entity,*root,node.node_index,primitive.primitive_index);
        }
    }
    registry.emplace<ImportAssets>(*root,std::move(handles));
    ++state_->geometry_revision;
    reset_accumulation();
    state_->set_diagnostic("Imported authored glTF scene without normalization; "+std::to_string(empty)+" empty primitives retained");
    return *root;
}

void Renderer::release_material_texture(std::uint32_t index) {
    auto& s=*state_;
    if (!s.device || index==0 || index>=s.material_textures.size()) return;
    auto& slot=s.material_textures[index];
    const VkDescriptorImageInfo image{VK_NULL_HANDLE,s.material_textures[0].view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet=s.pt_descriptor_set; write.dstBinding=11; write.dstArrayElement=index;
    write.descriptorCount=1; write.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; write.pImageInfo=&image;
    s.d.vkUpdateDescriptorSets(s.device,1,&write,0,nullptr);
    if (slot.view) s.d.vkDestroyImageView(s.device,slot.view,nullptr);
    if (slot.image) vmaDestroyImage(s.allocator,slot.image,slot.memory);
    slot={};
}
void Renderer::release_import_textures(const Assets& assets,std::span<const Sage2AssetHandle> handles) {
    for (auto handle : handles) {
        if (auto material=assets.materials.get(handle);material && (*material)->gpu) {
            const auto& gpu=*(*material)->gpu;
            release_material_texture(gpu.base_color_tex);
            release_material_texture(gpu.mr_tex);
            release_material_texture(gpu.normal_tex);
            release_material_texture(gpu.emissive_tex);
            release_material_texture(gpu.occlusion_tex);
            release_material_texture(gpu.transmission_tex);
        }
    }
    ++state_->geometry_revision;
    reset_accumulation();
}

Result<void> Renderer::load_skybox_hdr(std::string_view path) {
    if (!state_->device) return std::unexpected(SAGE2_GRAPHICS_STATE);
    auto loaded = render::load_hdr_skybox(path);
    if (!loaded) {
        state_->set_diagnostic(loaded.error());
        return std::unexpected(SAGE2_GRAPHICS_ERROR);
    }
    auto up = upload_skybox(loaded->width, loaded->height, loaded->rgba32f);
    if (up) state_->set_diagnostic("Loaded HDR skybox: " + std::string{path});
    return up;
}

Result<void> Renderer::load_showcase(Assets& assets, Scene& scene, std::string_view gltf_path, std::string_view hdr_path) {
    auto& s = *state_;
    if (auto w = idle(); !w) return w;

    // Remove previous demo/showcase entities (keep base shader/texture handles alive).
    for (auto e : s.owned_entities) (void)scene.destroy(e);
    s.owned_entities.clear();

    // Release only this showcase's textures. Imported scene materials retain
    // independent descriptor slots when the look-dev showcase changes.
    release_import_textures(assets,s.owned_assets);

    // Erase any prior showcase assets (GUID range 0x534147454D310000..0x534147454D3100FF)
    constexpr std::uint64_t kBaseGuid = 0x534147454D310000ULL;
    for (std::uint64_t off = 0; off < 32; ++off) {
        for (Sage2AssetType ty : {SAGE2_ASSET_MESH, SAGE2_ASSET_MATERIAL}) {
            if (auto found = assets.find(kBaseGuid + off, ty)) {
                (void)assets.erase(*found);
                s.owned_assets.erase(std::remove(s.owned_assets.begin(), s.owned_assets.end(), *found), s.owned_assets.end());
            }
        }
    }

    auto make_mat = [&](std::uint64_t offset, Sage2MaterialParams pbr) -> Result<Sage2AssetHandle> {
        auto h = assets.create(kBaseGuid + offset, SAGE2_ASSET_MATERIAL, {sizeof(GpuMaterial), 0});
        if (!h) return std::unexpected(h.error());
        s.owned_assets.push_back(*h);
        auto gm = std::make_shared<GpuMaterial>();
        gm->texture = s.texture_handle;
        gm->shader = s.shader_handle;
        gm->pbr = pbr;
        gm->tint = {pbr.base_color[0], pbr.base_color[1], pbr.base_color[2], pbr.base_color[3]};
        (*assets.materials.edit(*h))->gpu = std::move(gm);
        return *h;
    };

    auto floor_m = create_primitive_mesh(assets, kBaseGuid + 1, SAGE2_PRIMITIVE_QUAD);
    if (!floor_m) return std::unexpected(floor_m.error());
    s.owned_assets.push_back(*floor_m);

    auto sphere_m = create_primitive_mesh(assets, kBaseGuid + 2, SAGE2_PRIMITIVE_SPHERE);
    if (!sphere_m) return std::unexpected(sphere_m.error());
    s.owned_assets.push_back(*sphere_m);

    auto box_m = create_primitive_mesh(assets, kBaseGuid + 3, SAGE2_PRIMITIVE_BOX);
    if (!box_m) return std::unexpected(box_m.error());
    s.owned_assets.push_back(*box_m);

    // Optional glTF hero asset (e.g. Stanford Bunny / Dragon PBR), else procedural hero sphere.
    Sage2AssetHandle hero_mesh = *sphere_m;
    Sage2AssetHandle hero_mat{};
    bool loaded_gltf = false;
    if (!gltf_path.empty()) {
        if (auto g = load_gltf_mesh(assets, kBaseGuid + 4, gltf_path)) {
            hero_mesh = g->first;
            hero_mat = g->second;
            s.owned_assets.push_back(g->first);
            s.owned_assets.push_back(g->second);
            // Only tune untextured neutral glTF defaults; textured PBR models use their own maps.
            const auto mat_rec = assets.materials.get(hero_mat);
            const bool has_tex = mat_rec && (*mat_rec)->gpu && (*mat_rec)->gpu->base_color_tex != kNoTex;
            if (!has_tex) {
                if (auto p = material_params(assets, hero_mat)) {
                    auto tuned = *p;
                    if (tuned.base_color[0] > 0.85f && tuned.base_color[1] > 0.85f && tuned.base_color[2] > 0.85f) {
                        tuned.base_color[0] = 0.78f; tuned.base_color[1] = 0.58f; tuned.base_color[2] = 0.34f;
                        tuned.metallic = 0.72f;
                        tuned.roughness = 0.24f;
                    } else {
                        tuned.roughness = std::clamp(tuned.roughness, 0.16f, 0.50f);
                    }
                    (void)set_material_params(assets, hero_mat, tuned);
                }
            }
            loaded_gltf = true;
        }
    }
    if (!loaded_gltf) {
        auto m = make_mat(10, {{0.88f, 0.72f, 0.42f, 1.0f}, {0, 0, 0, 0}, {0, 0, 0, 0}, 0.85f, 0.18f, 1.5f, SAGE2_MAT_FLAG_DEFAULT});
        if (!m) return std::unexpected(m.error());
        hero_mat = *m;
    }

    auto floor_mat = make_mat(11, {{0.14f, 0.15f, 0.18f, 1.0f}, {0, 0, 0, 0}, {0.07f, 0.08f, 0.10f, 1.25f}, 0.05f, 0.62f, 1.5f, SAGE2_MAT_FLAG_CHECKERED});
    auto chrome_mat = make_mat(12, {{0.90f, 0.92f, 0.96f, 1.0f}, {0, 0, 0, 0}, {0, 0, 0, 0}, 0.98f, 0.07f, 1.5f, SAGE2_MAT_FLAG_DEFAULT});
    auto clay_mat = make_mat(13, {{0.68f, 0.22f, 0.16f, 1.0f}, {0, 0, 0, 0}, {0, 0, 0, 0}, 0.0f, 0.78f, 1.5f, SAGE2_MAT_FLAG_DEFAULT});
    auto glass_mat = make_mat(16, {{0.95f, 0.99f, 0.98f, 1.0f}, {0, 0, 0, 0}, {0.82f, 0.14f, 0.24f, 2.2f}, 0.0f, 0.03f, 1.52f, SAGE2_MAT_FLAG_GLASS});
    auto key_light_mat = make_mat(14, {{1.0f, 0.94f, 0.86f, 1.0f}, {1.0f, 0.90f, 0.74f, 6.5f}, {0, 0, 0, 0}, 0.0f, 0.5f, 1.5f, SAGE2_MAT_FLAG_DEFAULT});
    auto rim_light_mat = make_mat(15, {{0.55f, 0.78f, 1.0f, 1.0f}, {0.38f, 0.68f, 1.0f, 4.5f}, {0, 0, 0, 0}, 0.0f, 0.5f, 1.5f, SAGE2_MAT_FLAG_DEFAULT});
    if (!floor_mat || !chrome_mat || !clay_mat || !glass_mat || !key_light_mat || !rim_light_mat)
        return std::unexpected(SAGE2_ERROR_ENGINE);

    auto spawn = [&](Sage2AssetHandle mesh, Sage2AssetHandle mat, Sage2Vec3 pos, Sage2Vec3 scale) -> Result<void> {
        auto e = scene.create();
        if (!e) return std::unexpected(e.error());
        s.owned_entities.push_back(*e);
        auto xf = identity_transform;
        xf.position = pos;
        xf.scale = scale;
        (void)scene.set_transform(*e, xf);
        (void)scene.set_renderable(*e, {mesh, mat});
        return {};
    };

    if (auto r = spawn(*floor_m, *floor_mat, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}); !r) return r;
    if (auto r = spawn(hero_mesh, hero_mat, {0.0f, loaded_gltf ? 0.0f : 0.78f, 0.0f},
                       loaded_gltf ? Sage2Vec3{1.0f, 1.0f, 1.0f} : Sage2Vec3{1.42f, 1.42f, 1.42f}); !r) return r;
    if (auto r = spawn(*sphere_m, *chrome_mat, {-1.65f, 0.55f, -0.35f}, {1.0f, 1.0f, 1.0f}); !r) return r;
    if (auto r = spawn(*sphere_m, *clay_mat, {1.65f, 0.55f, -0.25f}, {1.0f, 1.0f, 1.0f}); !r) return r;
    if (auto r = spawn(*sphere_m, *glass_mat, {-0.88f, 0.40f, 1.15f}, {0.72f, 0.72f, 0.72f}); !r) return r;
    if (auto r = spawn(*box_m, *key_light_mat, {-2.6f, 3.15f, 1.95f}, {1.5f, 0.12f, 1.5f}); !r) return r;
    if (auto r = spawn(*box_m, *rim_light_mat, {3.1f, 2.95f, -1.95f}, {1.2f, 0.8f, 0.12f}); !r) return r;

    if (!hdr_path.empty() && s.device) {
        (void)load_skybox_hdr(hdr_path);
    }

    s.camera = default_camera();
    s.render_settings.render_mode = SAGE2_RENDER_MODE_PATH_TRACE;
    s.render_settings.rays_per_pixel = 4;
    s.render_settings.bounces_per_ray = 6;
    s.render_settings.exposure_ev = -0.75f;
    s.render_settings.sky_intensity = 0.65f;
    s.lookdev_stats.accumulated_frames = 0;
    ++s.geometry_revision;
    return {};
}

Result<void> Renderer::reload_shaders() {
    auto& s = *state_;
    if (!s.device || !s.lookdev_ready) return std::unexpected(SAGE2_GRAPHICS_STATE);
#if !defined(SAGE2_SHADER_SOURCE_DIR)
    return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#else
    const std::filesystem::path dir{SAGE2_SHADER_SOURCE_DIR};
    auto pt = compile_slang_stage(dir / "pathtrace.slang", "compute_main", "compute");
    if (!pt) { s.set_diagnostic(pt.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }
    auto post = compile_slang_stage(dir / "postprocess.slang", "compute_main", "compute");
    if (!post) { s.set_diagnostic(post.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }
    auto pv = compile_slang_stage(dir / "present.slang", "vertex_main", "vertex");
    if (!pv) { s.set_diagnostic(pv.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }
    auto pf = compile_slang_stage(dir / "present.slang", "fragment_main", "fragment");
    if (!pf) { s.set_diagnostic(pf.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }
    auto at = compile_slang_stage(dir / "atmosphere_lut.slang", "transmittance_main", "compute");
    if (!at) { s.set_diagnostic(at.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }
    auto as = compile_slang_stage(dir / "atmosphere_lut.slang", "sky_main", "compute");
    if (!as) { s.set_diagnostic(as.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }
    auto aa = compile_slang_stage(dir / "atmosphere_lut.slang", "aerial_main", "compute");
    if (!aa) { s.set_diagnostic(aa.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }
    auto osv = compile_slang_stage(dir / "overlay2d.slang", "sdf_vertex_main", "vertex");
    if (!osv) { s.set_diagnostic(osv.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }
    auto osf = compile_slang_stage(dir / "overlay2d.slang", "sdf_fragment_main", "fragment");
    if (!osf) { s.set_diagnostic(osf.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }
    auto otv = compile_slang_stage(dir / "overlay2d.slang", "text_vertex_main", "vertex");
    if (!otv) { s.set_diagnostic(otv.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }
    auto otf = compile_slang_stage(dir / "overlay2d.slang", "text_fragment_main", "fragment");
    if (!otf) { s.set_diagnostic(otf.error()); return std::unexpected(SAGE2_GRAPHICS_ERROR); }

    auto rebuilt = build_lookdev_pipelines(*pt, *post, *pv, *pf, *at, *as, *aa, *osv, *osf, *otv, *otf);
    if (!rebuilt) return rebuilt;

    s.pt_spv = std::move(*pt);
    s.post_spv = std::move(*post);
    s.pv_spv = std::move(*pv);
    s.pf_spv = std::move(*pf);
    s.atmo_trans_spv = std::move(*at);
    s.atmo_sky_spv = std::move(*as);
    s.atmo_aerial_spv = std::move(*aa);
    s.ov_sdf_v_spv = std::move(*osv);
    s.ov_sdf_f_spv = std::move(*osf);
    s.ov_txt_v_spv = std::move(*otv);
    s.ov_txt_f_spv = std::move(*otf);
    s.last_atmo_hash = 0;
    s.last_aerial_hash = 0;
    ++s.lookdev_stats.shader_reloads;
    s.lookdev_stats.accumulated_frames = 0;
    s.set_diagnostic("Hot-reloaded Look-Dev + Atmosphere + Overlay shaders cleanly");
    return {};
#endif
}

Sage2LookDevStats Renderer::lookdev_stats() const noexcept { return state_->lookdev_stats; }

Sage2AtmosphereSettings Renderer::atmosphere_settings() const noexcept {
    return state_->atmosphere_settings;
}

Result<void> Renderer::set_atmosphere_settings(const Sage2AtmosphereSettings& settings) {
    if (!render::validate_atmosphere_settings(settings)) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    state_->atmosphere_settings = settings;
    state_->last_atmo_hash = 0;
    state_->last_aerial_hash = 0;
    state_->lookdev_stats.accumulated_frames = 0;
    return {};
}

void Renderer::set_overlay_batch(std::span<const Sage2OverlayShape> shapes,
                                 std::span<const render::GpuGlyphInstance> glyphs,
                                 std::span<const render::GpuQuadBezier> curves,
                                 std::uint64_t curves_revision) {
    auto& s = *state_;
    s.overlay_shapes.assign(shapes.begin(), shapes.end());
    s.overlay_glyphs.assign(glyphs.begin(), glyphs.end());
    if (s.overlay_curves_revision != curves_revision) {
        s.overlay_curves.assign(curves.begin(), curves.end());
        s.overlay_curves_revision = curves_revision;
    }
}

// ------------------------------------------------------------------ M3 Viewport Picking & 3D Gizmo
namespace {
// Everything here is relative to the 64-bit eye: the ray starts at zero and pivots
// are subtracted in doubles before they become floats.
struct CameraRay {
    math::Vec3 origin{};
    math::Vec3 dir;
};

CameraRay make_camera_ray(const Sage2Camera& cam, float nx, float ny, float aspect) noexcept {
    const math::Mat4 cam_xf = math::camera_transform({}, cam.yaw_deg, cam.pitch_deg);
    const float fov_y = math::resolve_fov_y_deg(cam.fov_y_deg, cam.focal_length_mm);
    const float focal_len = 1.0f / std::tan(fov_y * 0.5f * math::kDegToRad);
    const math::Vec3 right{cam_xf.m[0], cam_xf.m[1], cam_xf.m[2]};
    const math::Vec3 up{cam_xf.m[4], cam_xf.m[5], cam_xf.m[6]};
    const math::Vec3 forward{-cam_xf.m[8], -cam_xf.m[9], -cam_xf.m[10]};
    const float ndc_x = nx * 2.0f - 1.0f;
    const float ndc_y = 1.0f - ny * 2.0f;
    return {{}, math::normalize(right * (ndc_x * aspect) + up * ndc_y + forward * focal_len)};
}

math::Vec3 axis_unit(std::uint32_t axis) noexcept {
    if (axis == SAGE2_GIZMO_AXIS_X) return {1.0f, 0.0f, 0.0f};
    if (axis == SAGE2_GIZMO_AXIS_Y) return {0.0f, 1.0f, 0.0f};
    return {0.0f, 0.0f, 1.0f};
}

float ray_axis_closest_s(const CameraRay& ray, math::Vec3 pivot, math::Vec3 axis, float& out_ray_t, float& out_dist) noexcept {
    const math::Vec3 w0 = ray.origin - pivot;
    const float b = math::dot(ray.dir, axis);
    const float denom = std::max(1.0f - b * b, 1e-5f);
    const float d_w0 = math::dot(ray.dir, w0);
    const float a_w0 = math::dot(axis, w0);
    const float t_ray = std::max((b * a_w0 - d_w0) / denom, 0.0f);
    const float s_axis = (a_w0 - b * d_w0) / denom;
    const math::Vec3 p_ray = ray.origin + ray.dir * t_ray;
    const math::Vec3 p_axis = pivot + axis * s_axis;
    out_ray_t = t_ray;
    out_dist = math::length(p_ray - p_axis);
    return s_axis;
}

Sage2Quat quat_mul(Sage2Quat a, Sage2Quat b) noexcept {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}
} // namespace

Sage2ViewportOverlay Renderer::viewport_overlay() const noexcept {
    return state_->viewport_overlay;
}

Result<void> Renderer::set_viewport_overlay(const Sage2ViewportOverlay& overlay) {
    if (overlay.gizmo_mode > SAGE2_GIZMO_MODE_SCALE ||
        overlay.hovered_axis > SAGE2_GIZMO_AXIS_Z ||
        overlay.active_axis > SAGE2_GIZMO_AXIS_Z ||
        overlay.show_outline > 1u || overlay.reserved != 0u ||
        !std::isfinite(overlay.gizmo_scale) || overlay.gizmo_scale <= 0.0f || overlay.gizmo_scale > 10.0f) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    state_->viewport_overlay = overlay;
    return {};
}

math::Vec3 Renderer::view_ray(float norm_x, float norm_y, float aspect) const noexcept {
    return make_camera_ray(state_->camera, norm_x, norm_y, aspect).dir;
}

Result<Sage2WorldPickResult> Renderer::pick_ray(const Assets& assets, Scene& scene,
                                                float norm_x, float norm_y, float aspect) const {
    if (!std::isfinite(norm_x) || !std::isfinite(norm_y) || !std::isfinite(aspect) || aspect <= 1e-4f) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    const auto& s = *state_;
    const CameraRay ray = make_camera_ray(s.camera, norm_x, norm_y, aspect);
    const PrecisePosition at = eye();
    const auto absolute = [&](math::Vec3 p) { return Sage2WorldPosition{at.x + double{p.x}, at.y + double{p.y}, at.z + double{p.z}}; };
    Sage2WorldPickResult result{};
    result.entity = SAGE2_INVALID_ENTITY;
    result.distance = 1e30f;

    // 1. Test active 3D Gizmo handles first so gizmo manipulation always takes priority.
    const auto& ov = s.viewport_overlay;
    if (ov.gizmo_mode != SAGE2_GIZMO_MODE_NONE &&
        ov.selected_entity != 0 && ov.selected_entity != SAGE2_INVALID_ENTITY) {
        math::Vec3 pivot{};
        if (gizmo_pivot(assets, scene, ov.selected_entity, at, pivot)) {
            const float L = gizmo_length(pivot, ov.gizmo_scale);
            float best_t = 1e30f;
            std::uint32_t hit_axis = SAGE2_GIZMO_AXIS_NONE;
            math::Vec3 hit_p{};
            for (std::uint32_t k = 1u; k <= 3u; ++k) {
                const math::Vec3 ax = axis_unit(k);
                if (ov.gizmo_mode == SAGE2_GIZMO_MODE_TRANSLATE || ov.gizmo_mode == SAGE2_GIZMO_MODE_SCALE) {
                    float t_ray = 0.0f, dist = 0.0f;
                    const float s_ax = ray_axis_closest_s(ray, pivot, ax, t_ray, dist);
                    if (s_ax >= L * 0.08f && s_ax <= L * 1.30f && dist <= L * 0.13f && t_ray > 0.0f && t_ray < best_t) {
                        best_t = t_ray;
                        hit_axis = k;
                        hit_p = pivot + ax * s_ax;
                    }
                } else if (ov.gizmo_mode == SAGE2_GIZMO_MODE_ROTATE) {
                    const float denom = math::dot(ray.dir, ax);
                    if (std::abs(denom) > 1e-4f) {
                        const float t_pl = math::dot(pivot - ray.origin, ax) / denom;
                        if (t_pl > 0.0f && t_pl < best_t) {
                            const math::Vec3 hp = ray.origin + ray.dir * t_pl;
                            const float r = math::length(hp - pivot);
                            if (std::abs(r - L * 0.88f) <= L * 0.13f) {
                                best_t = t_pl;
                                hit_axis = k;
                                hit_p = hp;
                            }
                        }
                    }
                }
            }
            if (hit_axis != SAGE2_GIZMO_AXIS_NONE) {
                result.entity = ov.selected_entity;
                result.position = absolute(hit_p);
                const math::Vec3 ax = axis_unit(hit_axis);
                result.normal = {ax.x, ax.y, ax.z};
                result.distance = best_t;
                result.gizmo_axis = hit_axis;
                result.hit = SAGE2_PICK_GIZMO;
                return result;
            }
        }
    }

    const auto cameraTransform=math::camera_transform({},s.camera.yaw_deg,s.camera.pitch_deg);
    const math::Vec3 forward{-cameraTransform.m[8],-cameraTransform.m[9],-cameraTransform.m[10]};
    const float cosine=std::max(math::dot(ray.dir,forward),1e-4f);
    const float nearDistance=std::max(s.camera.near_plane,0.0f)/cosine;
    const float farDistance=std::max(s.camera.far_plane,s.camera.near_plane+0.001f)/cosine;
    const auto clippedOrigin=ray.origin+ray.dir*nearDistance;
    struct PickFilter {
        const GpuMaterial* material{};
        const VulkanState::MaterialTexSlot* texture{};
        math::Vec3 direction{};
    };
    auto visible=[](const render::GpuTriangle& tri,float u,float v,void* pointer) noexcept {
        const auto& f=*static_cast<PickFilter*>(pointer);
        if (!f.material) return true;
        const auto& m=*f.material;
        if (!m.double_sided) {
            const math::Vec3 a{tri.v1[0]-tri.v0[0],tri.v1[1]-tri.v0[1],tri.v1[2]-tri.v0[2]};
            const math::Vec3 b{tri.v2[0]-tri.v0[0],tri.v2[1]-tri.v0[1],tri.v2[2]-tri.v0[2]};
            if (math::dot(math::cross(a,b),f.direction)>=0) return false;
        }
        if (!m.alpha_mode) return true;
        float alpha=m.pbr.base_color[3];
        if (f.texture && !f.texture->alpha.empty()) {
            const auto& t=*f.texture; const float w=1-u-v;
            const float x=(tri.v0[3]*w+tri.v1[3]*u+tri.v2[3]*v)*t.width-0.5f;
            const float y=(tri.n0[3]*w+tri.n1[3]*u+tri.n2[3]*v)*t.height-0.5f;
            const int ix=static_cast<int>(std::floor(x)),iy=static_cast<int>(std::floor(y));
            const float fx=x-std::floor(x),fy=y-std::floor(y);
            auto at=[&](int a,int b) {
                a=(a%static_cast<int>(t.width)+static_cast<int>(t.width))%static_cast<int>(t.width);
                b=(b%static_cast<int>(t.height)+static_cast<int>(t.height))%static_cast<int>(t.height);
                return t.alpha[static_cast<std::size_t>(b)*t.width+a]/255.0f;
            };
            alpha*=std::lerp(std::lerp(at(ix,iy),at(ix+1,iy),fx),std::lerp(at(ix,iy+1),at(ix+1,iy+1),fx),fy);
        }
        // Blend picking is deterministic: select coverage >=10%; mask uses
        // the authored cutoff. It must never randomly flicker with the render.
        return alpha >= (m.alpha_mode==1 ? m.alpha_cutoff : 0.1f);
    };
    // 2. Exact SAH BVH raycast across all EnTT <Transform, Renderable> entities.
    auto view = scene.registry().view<Transform, Renderable>();
    for (auto entity : view) {
        const auto& binding = view.get<Renderable>(entity);
        const auto mesh = assets.meshes.get(binding.mesh);
        if (!mesh || !(*mesh)->gpu || (*mesh)->gpu->bvh.triangles.empty()) continue;

        const math::Mat4 model = scene.relative_matrix(entity, at);
        const math::Mat4 inv_model = math::mat4_inverse(model);
        const math::Vec3 local_orig = math::transform_point(inv_model, clippedOrigin);
        const math::Vec3 local_dir = math::transform_vector(inv_model, ray.dir);

        PickFilter filter{}; filter.direction=local_dir;
        if (const auto material=assets.materials.get(binding.material);material && (*material)->gpu) {
            filter.material=(*material)->gpu.get();
            const auto texture=filter.material->base_color_tex;
            if (texture<s.material_textures.size()) filter.texture=&s.material_textures[texture];
        }
        const auto hit = render::trace_bvh_cpu((*mesh)->gpu->bvh, local_orig, local_dir,
            std::min(result.distance,farDistance)-nearDistance,visible,&filter);
        if (!hit.hit) continue;

        const math::Vec3 hit_local = local_orig + local_dir * hit.t;
        const math::Vec3 hit_world = math::transform_point(model, hit_local);
        const float world_t = math::length(hit_world - ray.origin);
        if (world_t < result.distance) {
            math::Vec3 wn = math::normalize({
                inv_model.m[0] * hit.normal.x + inv_model.m[1] * hit.normal.y + inv_model.m[2] * hit.normal.z,
                inv_model.m[4] * hit.normal.x + inv_model.m[5] * hit.normal.y + inv_model.m[6] * hit.normal.z,
                inv_model.m[8] * hit.normal.x + inv_model.m[9] * hit.normal.y + inv_model.m[10] * hit.normal.z,
            });
            if (math::dot(wn, ray.dir) > 0.0f) wn = wn * -1.0f;
            result.entity = entity;
            result.position = absolute(hit_world);
            result.normal = {wn.x, wn.y, wn.z};
            result.distance = world_t;
            result.hit = SAGE2_PICK_ENTITY;
        }
    }

    if (result.entity == SAGE2_INVALID_ENTITY) result.distance = 0.0f;
    return result;
}

Result<Sage2WorldTransform> Renderer::gizmo_drag(const Assets& assets, const Scene& scene, Sage2Entity entity,
                                                 std::uint32_t gizmo_mode, std::uint32_t gizmo_axis,
                                                 float prev_nx, float prev_ny,
                                                 float cur_nx, float cur_ny, float aspect) const {
    if (gizmo_mode < SAGE2_GIZMO_MODE_TRANSLATE || gizmo_mode > SAGE2_GIZMO_MODE_SCALE ||
        gizmo_axis < SAGE2_GIZMO_AXIS_X || gizmo_axis > SAGE2_GIZMO_AXIS_Z ||
        !std::isfinite(prev_nx) || !std::isfinite(prev_ny) ||
        !std::isfinite(cur_nx) || !std::isfinite(cur_ny) ||
        !std::isfinite(aspect) || aspect <= 1e-4f) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    const auto cur = scene.transform(entity);
    if (!cur) return std::unexpected(cur.error());
    const auto exact = scene.position(entity);
    Sage2WorldTransform out{{exact->x, exact->y, exact->z}, cur->rotation, cur->scale, 0u};

    const auto& s = *state_;
    const CameraRay r0 = make_camera_ray(s.camera, prev_nx, prev_ny, aspect);
    const CameraRay r1 = make_camera_ray(s.camera, cur_nx, cur_ny, aspect);
    math::Vec3 pivot{}; // the drawn one, so a handle stays under the cursor
    if (!gizmo_pivot(assets, scene, entity, eye(), pivot)) return std::unexpected(SAGE2_ERROR_HANDLE);
    const math::Vec3 ax = axis_unit(gizmo_axis);
    const float L = gizmo_length(pivot, s.viewport_overlay.gizmo_scale);

    if (gizmo_mode == SAGE2_GIZMO_MODE_TRANSLATE || gizmo_mode == SAGE2_GIZMO_MODE_SCALE) {
        float t0 = 0.0f, d0 = 0.0f, t1 = 0.0f, d1 = 0.0f;
        const float s0 = ray_axis_closest_s(r0, pivot, ax, t0, d0);
        const float s1 = ray_axis_closest_s(r1, pivot, ax, t1, d1);
        const float reach = std::max(20.0f, math::length(pivot)); // a ray almost along the axis must not fling the entity
        const float ds = std::clamp(s1 - s0, -reach, reach);
        if (gizmo_mode == SAGE2_GIZMO_MODE_TRANSLATE) {
            auto delta=ax*ds;
            const auto parent=scene.parent(entity);
            if (parent!=SAGE2_INVALID_ENTITY) delta=math::transform_vector(math::mat4_inverse(scene.world_matrix(parent)),delta);
            out.position.x += double{delta.x};
            out.position.y += double{delta.y};
            out.position.z += double{delta.z};
        } else {
            const float factor = std::clamp(1.0f + ds / std::max(L, 0.25f), 0.1f, 5.0f);
            if (gizmo_axis == SAGE2_GIZMO_AXIS_X) out.scale.x = std::clamp(out.scale.x * factor, 0.05f, 50.0f);
            else if (gizmo_axis == SAGE2_GIZMO_AXIS_Y) out.scale.y = std::clamp(out.scale.y * factor, 0.05f, 50.0f);
            else out.scale.z = std::clamp(out.scale.z * factor, 0.05f, 50.0f);
        }
    } else if (gizmo_mode == SAGE2_GIZMO_MODE_ROTATE) {
        float angle = (cur_nx - prev_nx) * 4.0f;
        const float den0 = math::dot(r0.dir, ax);
        const float den1 = math::dot(r1.dir, ax);
        if (std::abs(den0) > 0.08f && std::abs(den1) > 0.08f) {
            const float tp0 = math::dot(pivot - r0.origin, ax) / den0;
            const float tp1 = math::dot(pivot - r1.origin, ax) / den1;
            if (tp0 > 0.0f && tp1 > 0.0f) {
                const math::Vec3 v0 = math::normalize((r0.origin + r0.dir * tp0) - pivot);
                const math::Vec3 v1 = math::normalize((r1.origin + r1.dir * tp1) - pivot);
                angle = std::atan2(math::dot(math::cross(v0, v1), ax), std::clamp(math::dot(v0, v1), -1.0f, 1.0f));
            }
        }
        const float half = angle * 0.5f;
        const float sh = std::sin(half), ch = std::cos(half);
        const Sage2Quat dq{ax.x * sh, ax.y * sh, ax.z * sh, ch};
        Sage2Quat q = quat_mul(dq, out.rotation);
        const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        if (len > 1e-6f) { q.x /= len; q.y /= len; q.z /= len; q.w /= len; }
        out.rotation = q;
    }
    return out;
}

#undef VK_TRY
} // namespace sage2
