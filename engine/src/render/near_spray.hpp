// SPDX-License-Identifier: Apache-2.0
// M9 water, near field, GPU half: parcels of water that leave the grid of near_water.hpp close to the player and fall back
// into it. The model is in shaders/world_spray.slang. NearWater owns one of these and says when it runs.
#pragma once
#include "volume_fog.hpp"
#include <cstdint>
#include <span>
#if defined(SAGE2_WITH_GRAPHICS)
#include "render_graph.hpp"
#include <vk_mem_alloc.h>
#include <volk.h>
#endif

namespace sage2::render {

inline constexpr std::uint32_t kSprayDrops = 16384, kSprayBuckets = 16384, kSprayFoci = 4; // world_spray.slang
inline constexpr double kSprayVolume = 0.25e-3;  // m^3 of a parcel
inline constexpr double kSprayWidth = 0.0629961; // m, its cube root
inline constexpr double kSprayReach = 28.0;      // m from a focus; the last four fade out
inline constexpr double kSprayLongest = 5.0;     // s that a parcel may stay out, world_spray.slang
inline constexpr std::uint32_t kSprayRounds = 2; // of the pressure solver in each step; even, so that the result lies on side 0

struct SprayUniforms { float foci[kSprayFoci][4], moved[4], step[4], wind[4]; std::uint32_t info[4]; float fixture[4]; };
struct SprayView { float eye[4], right[4], up[4], forward[4], sun[4], screen[4], csm[3][4][4]; };
static_assert(sizeof(SprayUniforms) == 144 && sizeof(SprayView) == 288);

// How drops are lit and drawn. The scene's distances and the picture have the same size.
struct SprayPicture {
    FogView view;
    math::Vec3 sun{0, 1, 0};
    const float (*cascades)[4][4]{};
    std::uint32_t width{}, height{};
};

#if defined(SAGE2_WITH_GRAPHICS)
struct NearSprayShadersSpv { std::span<const std::uint32_t> born_cs, args_cs, clear_cs, step_cs, link_cs, press_cs, shift_cs, settle_cs, land_cs, light_cs, draw_vs, draw_fs; };

class NearSpray {
public:
    struct Grid { VkBuffer uniforms{}, kept{}, cells{}, back{}; };
    NearSpray() = default;
    NearSpray(const NearSpray&) = delete;
    NearSpray& operator=(const NearSpray&) = delete;
    ~NearSpray() { destroy(); }
    // `world` as in NearWater. Without light and drawing shaders, or a picture that cannot be blended into, nothing is drawn.
    [[nodiscard]] bool initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const NearSprayShadersSpv& spv, VkDescriptorSetLayout world, const Grid& grid, VkFormat picture);
    void destroy() noexcept;

    // Once per frame with no frame in flight. `steps` of the grid pass; nothing is left of the last frame unless `history`.
    void plan(const SprayUniforms& u, std::uint32_t steps, bool history) noexcept;
    void look(const SprayPicture& p) noexcept;
    // After the grid has moved. `reads` are the resources of set 1 that the wind comes from.
    void record(RenderGraph& rg, VkDescriptorSet world, GraphResourceId grid);
    // Into the finished picture, before it blooms.
    [[nodiscard]] bool draw(RenderGraph& rg, VkDescriptorSet world, std::span<const std::pair<GraphResourceId, GraphAccess>> reads, GraphResourceId scene, VkImageView scene_view, GraphResourceId sky, VkImageView sky_view, GraphResourceId picture, VkImageView picture_view);
    [[nodiscard]] bool ready() const noexcept { return pipes_[0] != VK_NULL_HANDLE; }
    [[nodiscard]] VkBuffer drops() const noexcept { return drops_[now_].buffer; } // what is out after the last recorded frame
    [[nodiscard]] VkBuffer args() const noexcept { return args_.buffer; }

private:
    struct Buffer { VkBuffer buffer{}; VmaAllocation memory{}; void* mapped{}; VkDeviceSize size{}; };
    [[nodiscard]] bool make(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host);
    [[nodiscard]] bool make_draw(VkPipelineCache cache, const NearSprayShadersSpv& spv, VkFormat picture);
    void solve(VkCommandBuffer cmd) const;
    VkDevice device_{}; const VolkDeviceTable* d_{}; VmaAllocator allocator_{};
    VkDescriptorSetLayout layout_{}; VkDescriptorPool pool_{}; VkDescriptorSet sets_[2]{}, world_{}; // set i reads list i and writes the other
    VkPipelineLayout pl_{}, draw_pl_{};
    VkPipeline pipes_[10]{}, draw_{};
    VkSampler sampler_{};
    Buffer ubo_, view_, drops_[2], places_, press_, links_, args_, lit_;
    VkBuffer back_{};
    VkImageView picture_{};
    std::uint32_t now_{}, steps_{}, width_{}, height_{};
    bool history_{}, has_world_{}, args_used_{}, lit_used_{};
    GraphResourceId rg_args_{}, rg_lit_{};
};
#endif

} // namespace sage2::render
