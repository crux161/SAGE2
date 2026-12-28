// SPDX-License-Identifier: Apache-2.0
// M9 bloom: spreads a share of the bright light of a finished HDR picture, in place. See shaders/bloom.slang.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#if defined(SAGE2_WITH_GRAPHICS)
#include "render_graph.hpp"
#include <span>
#include <vk_mem_alloc.h>
#include <volk.h>
#endif

namespace sage2::render {

inline constexpr std::uint32_t kBloomLevels = 7;
inline constexpr float kBloomSpread = 0.72f;
struct BloomPush { std::int32_t from[2], to[2]; float exposure, knee, share, spread; };
static_assert(sizeof(BloomPush) == 32);

// The gain has no upper end in meaning, the share of light that leaves its pixel has one: 0 is off, 0.22 gives two fifths.
[[nodiscard]] inline float bloom_share(float gain) noexcept { return gain > 0.0f ? 1.0f - std::exp(-2.4f * gain) : 0.0f; }
// Half the size each time, down to some ten rows, so that the glow covers the same part of any picture.
[[nodiscard]] inline std::uint32_t bloom_levels(std::uint32_t width, std::uint32_t height) noexcept {
    std::uint32_t n = 0;
    for (std::uint32_t side = std::min(width, height) / 2; side >= 8 && n < kBloomLevels; side /= 2) ++n;
    return n;
}
[[nodiscard]] inline std::uint32_t bloom_side(std::uint32_t full, std::uint32_t level) noexcept { return std::max(1u, full >> (level + 1)); }

#if defined(SAGE2_WITH_GRAPHICS)
struct BloomShadersSpv { std::span<const std::uint32_t> take_cs, shrink_cs, grow_cs, give_cs; };

class Bloom {
public:
    Bloom() = default;
    Bloom(const Bloom&) = delete;
    Bloom& operator=(const Bloom&) = delete;
    ~Bloom() { destroy(); }
    [[nodiscard]] bool initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const BloomShadersSpv& spv);
    void destroy() noexcept;
    // picture: rgba32f with storage use. Adds nothing to the graph when the gain is 0. No frame may be in flight.
    [[nodiscard]] Sage2Result record(RenderGraph& rg, GraphResourceId picture, VkImageView view, std::uint32_t width, std::uint32_t height, float exposure_ev, float gain, float knee);

private:
    [[nodiscard]] bool resize(std::uint32_t width, std::uint32_t height);
    void drop_image() noexcept;
    void run(VkCommandBuffer cmd) const;
    VkDevice device_{}; const VolkDeviceTable* d_{}; VmaAllocator allocator_{};
    VkSampler sampler_{}; VkDescriptorSetLayout layout_{}; VkDescriptorPool pool_{}; VkPipelineLayout pl_{};
    VkPipeline take_{}, shrink_{}, grow_{}, give_{};
    VkDescriptorSet sets_[kBloomLevels * 2]{}; // reads level i and writes i + 1; from kBloomLevels on: reads i + 1 and writes i
    VkImage image_{}; VmaAllocation memory_{}; VkImageView views_[kBloomLevels]{};
    std::uint32_t width_{}, height_{}, levels_{};
    BloomPush push_{};
};
#endif

} // namespace sage2::render
