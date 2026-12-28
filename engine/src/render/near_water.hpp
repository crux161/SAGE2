// SPDX-License-Identifier: Apache-2.0
// M9 water, middle field, GPU half: the moving water around the player. It starts from the rivers of
// engine/src/world/river_flow.hpp and the level of the sea, and nothing reads it back. The model is in shaders/world_near.slang.
#pragma once
#include "../world/river_flow.hpp"
#include "../world/weather.hpp"
#include "near_spray.hpp"
#include <array>
#include <span>
#if defined(SAGE2_WITH_GRAPHICS)
#include "render_graph.hpp"
#include <vk_mem_alloc.h>
#include <volk.h>
#endif

namespace sage2::render {

inline constexpr std::uint32_t kNearSide = 256, kNearPushes = 128, kNearBoxes = 64; // world_near.slangh
inline constexpr double kNearCell = 0.5;           // metres
inline constexpr double kNearHalf = kNearSide * kNearCell * 0.5;
inline constexpr double kNearStep = 1.0 / 120.0;   // seconds
inline constexpr std::uint32_t kNearMostSteps = 6; // in one frame; below 20 frames a second the water slows down
inline constexpr double kNearSettle = 24.0, kNearFade = 3.0; // s of its own time that a river runs before it is all shown, and that it fades in for

struct NearPush { float at[4], was[4], velocity[4], effect[4]; };
struct NearUniforms { // world_near.slangh
    float corner[4];
    std::int32_t shift[4];
    float step[4], sea[4], river[4];
    std::uint32_t river_size[4];
    float bed[4], fixture[4];
    NearPush pushes[kNearPushes];
    float box_min[kNearBoxes][4], box_max[kNearBoxes][4];
};
static_assert(sizeof(NearUniforms) == 128 + kNearPushes * 64 + kNearBoxes * 32);
struct NearBox { float low[3], high[3]; }; // solid, from the render origin

struct NearFrame {
    const world::RiverFlow* rivers{};
    std::span<const world::FieldBus::Swimmer> swimmers;
    std::span<const world::FieldBus::Source> sources;
    std::span<const NearBox> boxes;
    double origin[3]{}; // the render origin
    double eye[3]{};
    double time{};      // s, of the picture's weather
    double sea{};       // y of the sea level
    bool has_sea{};
    bool runs{};        // there is water within reach, and the ground under the whole grid is known
    float seep{0.0004f};             // m/s that the ground drinks
    bool settles{};                  // there is a river: its way round the boulders is worked out before it is shown
    float rough{world::kRiverRough}; // Manning's n of the ground
    float fixture[4]{}; // tests only
    std::span<const world::WorldPos> foci; // whoever is close enough to see water thrown up; at most kSprayFoci
    float spray_fixture[4]{}, spray_wind[4]{0.0f, 0.0f, 0.12f, 1.3f}; // tests; wind x and z (tests), how strongly the air takes sheets and drops along (1/s)
};

#if defined(SAGE2_WITH_GRAPHICS)
struct NearWaterShadersSpv { std::span<const std::uint32_t> prepare_cs, push_cs, flow_cs, show_cs, slopes_cs; NearSprayShadersSpv spray; };

class NearWater {
public:
    NearWater() = default;
    NearWater(const NearWater&) = delete;
    NearWater& operator=(const NearWater&) = delete;
    ~NearWater() { destroy(); }
    // `world` is the layout of set 1, which the ground and the sea are read from; tests have none. `picture` is what spray is drawn into.
    [[nodiscard]] bool initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const NearWaterShadersSpv& spv, VkDescriptorSetLayout world, VkFormat picture = VK_FORMAT_UNDEFINED);
    void destroy() noexcept;
    [[nodiscard]] bool plan(const NearFrame& f); // once per frame, with no frame in flight; may make other river buffers
    // `reads` are the resources of set 1 that the solver looks at.
    void record(RenderGraph& rg, VkDescriptorSet world, std::span<const std::pair<GraphResourceId, GraphAccess>> reads);
    void release(RenderGraph& rg) const;
    void frame_lost() noexcept { ready_ = were_ready_; history_ = false; sprayed_ = back_full_ = false; fresh_ = true; }

    [[nodiscard]] bool runs() const noexcept { return runs_; }
    [[nodiscard]] bool sprays() const noexcept { return spray_runs_; } // parcels may be out, so they have to be drawn
    [[nodiscard]] NearSpray& spray() noexcept { return spray_; }
    [[nodiscard]] VkBuffer uniforms() const noexcept { return ubo_.buffer; }
    [[nodiscard]] VkBuffer river_nodes() const noexcept { return nodes_.buffer; }
    [[nodiscard]] VkBuffer river_table() const noexcept { return table_.buffer; }
    [[nodiscard]] VkBuffer shown() const noexcept { return shown_.buffer; }
    [[nodiscard]] VkBuffer kept() const noexcept { return kept_.buffer; }
    [[nodiscard]] VkBuffer back() const noexcept { return back_.buffer; }
    [[nodiscard]] VkBuffer cells() const noexcept { return cells_.buffer; }
    [[nodiscard]] VkImageView pictures() const noexcept { return view_; }
    GraphResourceId rg_shown{}, rg_pictures{};

private:
    struct Buffer { VkBuffer buffer{}; VmaAllocation memory{}; void* mapped{}; VkDeviceSize size{}; };
    [[nodiscard]] bool make(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host);
    void drop(Buffer& b) noexcept;
    void write_set() noexcept;
    void solve(VkCommandBuffer cmd) const;
    VkDevice device_{}; const VolkDeviceTable* d_{}; VmaAllocator allocator_{};
    VkDescriptorSetLayout layout_{}; VkDescriptorPool pool_{}; VkDescriptorSet set_{}, world_{}; VkPipelineLayout pl_{};
    VkPipeline pipes_[5]{};
    Buffer ubo_, kept_, now_, next_, cells_, shown_, nodes_, table_, back_;
    NearSpray spray_;
    world::WorldPos spray_origin_{};
    double awake_until_{-1e9};
    VkImage image_{}; VmaAllocation image_memory_{}; VkImageView view_{};
    std::uint64_t river_serial_{};
    double river_origin_[3]{};
    std::array<std::int64_t, 2> corner_{};
    std::array<world::FieldBus::Swimmer, world::kSwimmers> swam_{}; // in the last frame
    std::size_t swam_count_{};
    double time_was_{}, owed_{}, hidden_{};
    std::uint32_t steps_{};
    bool runs_{}, history_{}, ready_{}, were_ready_{}, has_world_{};
    bool spray_runs_{}, spray_solves_{}, sprayed_{}, back_full_{}, fresh_{true}, empty_first_{}, empty_after_{};
    std::uint32_t spray_frame_{};
};
#endif

} // namespace sage2::render
