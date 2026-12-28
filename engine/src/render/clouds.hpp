// SPDX-License-Identifier: Apache-2.0
// M9 clouds: a layer above the terrain, drawn at a quarter of the picture's width and height, with its shadows and with
// the sky that surfaces see below it. Cosmetic: it reads the weather and nothing reads it back. See shaders/world_clouds.slangh.
#pragma once
#include "volume_fog.hpp"
#if defined(SAGE2_WITH_GRAPHICS)
#include "render_graph.hpp"
#include <span>
#include <vk_mem_alloc.h>
#include <volk.h>
#endif

namespace sage2::render {

inline constexpr double kCloudPeriod = 49152.0; // metres after which the sky repeats
inline constexpr double kCloudBase = 1400.0, kCloudThick = 1500.0; // metres above the sea; islands and peaks stay below
inline constexpr double kCloudSpeed = 1.8;       // how much faster the air moves up there than at 10 m
inline constexpr float kCloudExtinction = 0.030f; // per metre in the thickest parts; rain adds to it
inline constexpr std::uint32_t kCloudShadowSide = 512, kCloudShapeSide = 128, kCloudDetailSide = 32, kCloudFrames = 16, kCloudDomeWide = 32, kCloudDomeHigh = 16;
inline constexpr double kCloudShadowTexel = 32.0; // metres
inline constexpr float kPlanetRadius = 6371000.0f;

struct CloudUniforms {
    float eye[4], forward[4], across[4], down[4];
    float eye_was[4], forward_was[4], across_was[4], down_was[4];
    float jitter[4], sun[4], light[4], layer[4], drift[4], shadow[4];
    std::uint32_t size[4];
};
static_assert(sizeof(CloudUniforms) == 240);

struct CloudFrame {
    FogView view;                        // relative to the origin
    double origin[3]{}, moved[3]{};      // the render origin, and that minus the last one's
    math::Vec3 sun{0, 1, 0};
    float sunlight[3]{};
    float cover{}, rain{};               // 0 .. 1
    double drift[2]{}, time{};           // metres the air near the ground has travelled along x and z; seconds
    std::uint32_t width{}, height{};     // of the whole picture
    std::uint64_t frame{};
};
// Light left under clouds beyond the shadow map, on average.
[[nodiscard]] inline float cloud_mean_light(float cover) noexcept { return 1.0f - 0.98f * cover; }
// What the noise needs so that this share of the sky is covered; measured, see tests/clouds_vk_test.cpp.
[[nodiscard]] inline float cloud_amount(float cover) noexcept {
    constexpr float at[11] = {0.17f, 0.299f, 0.349f, 0.393f, 0.437f, 0.487f, 0.541f, 0.585f, 0.631f, 0.681f, 0.90f};
    const float c = std::clamp(cover, 0.0f, 1.0f) * 10.0f;
    const int i = std::min(static_cast<int>(c), 9);
    return at[i] + (at[i + 1] - at[i]) * (c - static_cast<float>(i));
}
[[nodiscard]] inline std::uint32_t cloud_side(std::uint32_t full) noexcept { return std::max(1u, (full + 3) / 4); }

#if defined(SAGE2_WITH_GRAPHICS)
struct CloudShadersSpv { std::span<const std::uint32_t> shape_cs, detail_cs, shadow_cs, sky_cs, dome_cs, view_cs; };

class Clouds {
public:
    Clouds() = default;
    Clouds(const Clouds&) = delete;
    Clouds& operator=(const Clouds&) = delete;
    ~Clouds() { destroy(); }
    [[nodiscard]] bool initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const CloudShadersSpv& spv, std::uint32_t sky_width, std::uint32_t sky_height);
    void destroy() noexcept;
    // Once per frame, with no frame in flight. Without cover only the sky is copied.
    [[nodiscard]] bool plan(const CloudFrame& f, VkImageView clear_sky);
    void record(RenderGraph& rg, GraphResourceId clear_sky);
    void release(RenderGraph& rg) const; // after the last reader was added
    void frame_lost() noexcept { ready_ = were_ready_; baked_ = were_baked_; settled_ = 0; } // the last recorded frame was never drawn

    // What readers need: lower and upper side (y), light left far away, 1 = clouds; corner of the shadow map, 1 / its extent, share covered.
    [[nodiscard]] const float* layer() const noexcept { return layer_; }
    [[nodiscard]] const float* shadow() const noexcept { return shadow_place_; }
    [[nodiscard]] VkImageView view_view() const noexcept { return view_[flip_].view; }
    [[nodiscard]] VkImageView shadow_view() const noexcept { return shadow_.view; }
    [[nodiscard]] VkImageView sky_view() const noexcept { return sky_.view; }
    [[nodiscard]] VkImageView dome_view() const noexcept { return dome_.view; }
    [[nodiscard]] VkImageView shape_view() const noexcept { return shape_.view; }
    [[nodiscard]] VkImageView detail_view() const noexcept { return detail_.view; }
    [[nodiscard]] VkBuffer uniforms() const noexcept { return ubo_; }
    [[nodiscard]] VkImage shadow_image() const noexcept { return shadow_.image; }
    [[nodiscard]] VkImage view_image() const noexcept { return view_[flip_].image; }
    [[nodiscard]] VkImage sky_image() const noexcept { return sky_.image; }
    GraphResourceId rg_view{}, rg_shadow{}, rg_sky{}, rg_dome{}, rg_shape{}, rg_detail{};

private:
    struct Image { VkImage image{}; VmaAllocation memory{}; VkImageView view{}; VkFormat format{}; VkExtent3D extent{}; };
    [[nodiscard]] bool make(Image& image, VkFormat format, VkExtent3D extent);
    void drop(Image& image) noexcept;
    void run(VkCommandBuffer cmd, VkPipeline pipeline, std::uint32_t x, std::uint32_t y, std::uint32_t z) const;
    [[nodiscard]] GraphResourceId import(RenderGraph& rg, const char* name, const Image& image, bool ready) const;
    VkDevice device_{}; const VolkDeviceTable* d_{}; VmaAllocator allocator_{};
    VkSampler wrapped_{}, clamped_{}; VkDescriptorSetLayout layout_{}; VkDescriptorPool pool_{}; VkDescriptorSet set_{}; VkPipelineLayout pl_{};
    VkPipeline shape_pipe_{}, detail_pipe_{}, shadow_pipe_{}, sky_pipe_{}, dome_pipe_{}, view_pipe_{};
    VkBuffer ubo_{}; VmaAllocation ubo_memory_{}; void* mapped_{};
    Image shape_, detail_, shadow_, sky_, dome_, view_[2];
    FogView was_{};
    double drift_was_[2]{};
    float layer_[4]{}, shadow_place_[4]{};
    std::uint32_t flip_{}, settled_{};
    bool on_{}, ready_{}, were_ready_{}, baked_{}, were_baked_{};
    GraphResourceId rg_was_{};
};
#endif

} // namespace sage2::render
