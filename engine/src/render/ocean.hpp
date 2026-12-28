// SPDX-License-Identifier: Apache-2.0
// M9 water, far field, GPU half: solves the waves of engine/src/world/ocean.hpp for the picture. It reads the wind and the
// clock, and nothing reads it back. What is drawn with it is in shaders/world_ocean.slangh.
#pragma once
#include "../world/ocean.hpp"
#if defined(SAGE2_WITH_GRAPHICS)
#include "render_graph.hpp"
#include <span>
#include <vk_mem_alloc.h>
#include <volk.h>
#endif

namespace sage2::render {

inline constexpr std::uint32_t kSeaMips = 7, kSeaMipTexels = 21844; // 128^2 + ... + 2^2

struct SeaUniforms { // world_ocean.slangh
    float wind[4], swell[4], energy[4], open_wind[8], open_swell[8], foam[4];
    float place[world::kSeaCascades][4], shore[4];
    std::uint32_t shore_size[4];
    float surf[4];
    std::uint32_t surf_count[4];
    float draw[4];
};
static_assert(sizeof(SeaUniforms) == 256);

struct SeaFrame {
    const world::ShoreMap* shore{};
    world::SeaModel model{};
    double time{};        // s, of the sea
    double origin[3]{};   // the render origin
    double eye[3]{};
};
[[nodiscard]] SeaUniforms sea_uniforms(const SeaFrame& f, float foam_left) noexcept;

#if defined(SAGE2_WITH_GRAPHICS)
struct OceanShadersSpv { std::span<const std::uint32_t> rows_cs, columns_cs, surface_cs, slopes_cs, texels_cs; };

class Ocean {
public:
    Ocean() = default;
    Ocean(const Ocean&) = delete;
    Ocean& operator=(const Ocean&) = delete;
    ~Ocean() { destroy(); }
    [[nodiscard]] bool initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const OceanShadersSpv& spv);
    void destroy() noexcept;
    [[nodiscard]] bool plan(const SeaFrame& f); // once per frame, with no frame in flight; may make another shore buffer
    void record(RenderGraph& rg);
    void release(RenderGraph& rg) const; // after the last reader was added
    void frame_lost() noexcept { ready_ = were_ready_; shore_sent_ = shore_was_sent_; } // the last recorded frame was never drawn

    [[nodiscard]] VkBuffer uniforms() const noexcept { return ubo_.buffer; }
    [[nodiscard]] VkBuffer shore() const noexcept { return shore_.buffer; }
    [[nodiscard]] VkImageView waves_view() const noexcept { return images_[0].view; }
    [[nodiscard]] VkImageView foam_view() const noexcept { return images_[1].view; }
    [[nodiscard]] VkImage waves_image() const noexcept { return images_[0].image; }
    [[nodiscard]] VkSampler sampler() const noexcept { return sampler_; }
    GraphResourceId rg_waves{}, rg_foam{}, rg_shore{};

private:
    struct Buffer { VkBuffer buffer{}; VmaAllocation memory{}; void* mapped{}; VkDeviceSize size{}; };
    struct Image { VkImage image{}; VmaAllocation memory{}; VkImageView view{}; };
    [[nodiscard]] bool make(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host);
    void drop(Buffer& b) noexcept;
    void solve(VkCommandBuffer cmd) const;
    VkDevice device_{}; const VolkDeviceTable* d_{}; VmaAllocator allocator_{};
    VkSampler sampler_{}; VkDescriptorSetLayout layout_{}; VkDescriptorPool pool_{}; VkDescriptorSet set_{}; VkPipelineLayout pl_{};
    VkPipeline pipes_[5]{};
    Buffer ubo_, rates_, waves_, surface_, slopes_, texels_, shore_, shore_upload_;
    Image images_[2];
    std::uint64_t shore_serial_{};
    double time_was_{};
    bool runs_{}, ready_{}, were_ready_{}, shore_sent_{}, shore_was_sent_{};
    GraphResourceId rg_texels_{};
};
#endif

} // namespace sage2::render
