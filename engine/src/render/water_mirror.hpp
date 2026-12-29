// SPDX-License-Identifier: Apache-2.0
// M9 calm water: a planar reflection for the one level of calm water in view, without ray tracing. The lighting pass
// reports at what heights it saw water; CalmWater picks a level from that; the world renderer draws the world turned over at
// that level into a small picture, clipped at the water (world_geometry.slang), and WaterMirror lights it (world_mirror.slang).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#if defined(SAGE2_WITH_GRAPHICS)
#include "render_graph.hpp"
#include <vk_mem_alloc.h>
#endif

namespace sage2::render {

inline constexpr std::uint32_t kMirrorBins = 128, kMirrorSeen = kMirrorBins * 3; // half metres below the eye; world_common.slangh
inline constexpr std::uint32_t kMirrorStep = 8;                                  // every so many pixels both ways report
inline constexpr double kMirrorBin = 0.5;
inline constexpr float kMirrorReach = 1.6f;   // water farther than this from the level keeps the other reflections (m)
inline constexpr std::uint32_t kMirrorCards = 8192; // plants that only the mirrored view draws as cards; world_geometry.slang

// Which calm water is mirrored. One level at a time: the one that fills most of the picture.
class CalmWater {
public:
    // What the last picture saw from the height `eye` (m, absolute): samples of water per bin, then the sums of their places in it (0 .. 1024),
    // then how far away the farthest was (1/16 m).
    void see(std::span<const std::uint32_t, kMirrorSeen> seen, double eye, std::uint32_t samples) noexcept {
        const auto pair = [&](std::uint32_t i) { return static_cast<double>(seen[i]) + (i + 1 < kMirrorBins ? static_cast<double>(seen[i + 1]) : 0.0); }; // over a metre
        double all = 0.0, best = 0.0;
        std::uint32_t at = 0;
        for (std::uint32_t i = 0; i < kMirrorBins; ++i) {
            all += seen[i];
            const double two = pair(i);
            if (two > best) { best = two; at = i; }
        }
        // Water at the level that is mirrored already keeps it while it is not far behind the largest.
        if (visible()) {
            const double down = (eye - level_) / kMirrorBin;
            if (down >= 0.0 && down < kMirrorBins) {
                const auto here = static_cast<std::uint32_t>(std::max(0.0, std::floor(down - 0.5)));
                const double two = pair(here);
                if (two >= best * 0.6) { best = two; at = here; }
            }
        }
        // Too little of it, or water at all heights: a rough sea, rapids, a fall.
        const bool calm = best >= samples * (visible() ? 0.004 : 0.012) && best >= all * (visible() ? 0.30 : 0.42) && best > 0.0;
        double level = level_;
        if (calm) {
            double down = 0.0;
            for (std::uint32_t i = at; i < std::min(at + 2, kMirrorBins); ++i) down += (static_cast<double>(seen[i]) * i + seen[kMirrorBins + i] / 1024.0) * kMirrorBin;
            level = eye - down / best;
        }
        if (calm && (strength_ <= 0.0f || std::abs(level - level_) <= kJump)) {
            level_ = strength_ <= 0.0f ? level : level_ + (level - level_) * 0.12;
            strength_ = std::min(1.0f, strength_ + kFade);
        } else strength_ = std::max(0.0f, strength_ - kFade); // the new level begins once the old one has faded
        if (strength_ < kFade * 0.5f) strength_ = 0.0f;
        // How far that water goes. More of it counts at once, less of it only little by little: the next picture may show it again.
        double far = 0.0;
        if (calm) for (std::uint32_t i = at; i < std::min(at + 2, kMirrorBins); ++i) far = std::max(far, seen[kMirrorBins * 2 + i] / 16.0);
        far_ = visible() ? std::max(far * 1.25 + 4.0, far_ * 0.97) : 0.0;
    }
    void forget() noexcept { strength_ = 0.0f; far_ = 0.0; }
    [[nodiscard]] bool visible() const noexcept { return strength_ > 0.0f; }
    [[nodiscard]] double level() const noexcept { return level_; }
    [[nodiscard]] float strength() const noexcept { return strength_; }
    [[nodiscard]] double farthest() const noexcept { return far_; } // m, with something to spare; nothing whose reflection would lie beyond has one
private:
    static constexpr float kFade = 1.0f / 12.0f; // per frame
    static constexpr double kJump = 0.9;         // m
    double level_{}, far_{};
    float strength_{};
};
[[nodiscard]] inline std::uint32_t mirror_side(std::uint32_t full) noexcept { return std::max(1u, (full + 1) / 2); }

#if defined(SAGE2_WITH_GRAPHICS)
struct MirrorShadersSpv { std::span<const std::uint32_t> cull_cs, vs, fs, card_vs, card_fs, cloth_vs, shade_cs; };

class WaterMirror {
public:
    static constexpr VkFormat kColor = VK_FORMAT_R8G8B8A8_UNORM, kDepth = VK_FORMAT_D32_SFLOAT, kLight = VK_FORMAT_R16G16B16A16_SFLOAT, kDistance = VK_FORMAT_R32_SFLOAT;
    WaterMirror() = default;
    WaterMirror(const WaterMirror&) = delete;
    WaterMirror& operator=(const WaterMirror&) = delete;
    ~WaterMirror() { destroy(); }
    [[nodiscard]] bool initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, std::span<const std::uint32_t> shade_cs, VkDescriptorSetLayout light_layout);
    void destroy() noexcept;
    // Once per frame, with no frame in flight. The pictures exist at every size, since their readers always have them bound;
    // while nothing is mirrored they are a single texel.
    [[nodiscard]] bool plan(bool on, std::uint32_t width, std::uint32_t height, VkBuffer camera, VkBuffer pass, VkImageView clear_sky, VkSampler clamped);
    [[nodiscard]] bool on() const noexcept { return on_; }
    // Imports the pictures; clears new ones. Then, if on(): draw between begin() and end() in a pass that uses the three targets, and light it.
    void import(RenderGraph& rg);
    void begin(VkCommandBuffer cmd) const;
    void end(VkCommandBuffer cmd) const { d_->vkCmdEndRendering(cmd); }
    void shade(RenderGraph& rg, VkDescriptorSet light, std::span<const std::pair<GraphResourceId, GraphAccess>> reads);
    void release(RenderGraph& rg) const; // after the last reader was added
    void frame_lost() noexcept { ready_ = false; } // the last recorded frame was never drawn
    [[nodiscard]] VkImageView light_view() const noexcept { return light_.view; }
    [[nodiscard]] VkImageView distance_view() const noexcept { return distance_.view; }
    GraphResourceId rg_color{}, rg_normal{}, rg_depth{}, rg_light{}, rg_distance{};

private:
    struct Image { VkImage image{}; VmaAllocation memory{}; VkImageView view{}; VkFormat format{}; VkExtent2D extent{}; };
    [[nodiscard]] bool make(Image& image, VkFormat format, VkExtent2D extent, VkImageUsageFlags usage);
    void drop(Image& image) noexcept;
    VkDevice device_{}; const VolkDeviceTable* d_{}; VmaAllocator allocator_{};
    VkDescriptorSetLayout layout_{}; VkDescriptorPool pool_{}; VkDescriptorSet set_{}, light_set_{}; VkPipelineLayout pl_{}; VkPipeline pipe_{};
    Image color_, normal_, depth_, light_, distance_;
    bool on_{}, ready_{};
};
#endif

} // namespace sage2::render
