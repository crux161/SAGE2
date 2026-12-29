// SPDX-License-Identifier: Apache-2.0
// M9 water: the steady flow of a world's rivers. Made once from the generated ground when the world opens, so that every
// machine gets the same water: bodies float on it and `water_sample` reports it. shaders/world_near.slangh evaluates the
// same tables for the picture, and the moving water around the player (world_near.slang) starts from them.
//
// Every river carries the same amount of water past each of its nodes. Its level there is the one at which that amount
// runs off through the ground's real cross-section by Manning's law; behind a flat reach or the sea it backs up. Where a
// bank is broken for a few metres the river goes on as if it held; the water around the player does run out there.
#pragma once
#include "generator.hpp"
#include <span>
#include <vector>

namespace sage2::world {

// ---- Shared with shaders/world_near.slangh ------------------------------------------
inline constexpr double kRiverCell = 32.0;    // metres, of the grid that finds a river
inline constexpr double kRiverReach = 18.0;   // metres beyond the bed's edge that its water may flood
inline constexpr float kRiverRough = 0.045f;  // Manning's n of a bed of cobbles, s/m^(1/3)
inline constexpr float kRiverFlood = 0.6f;    // metres that the floods which laid the bed stood above today's water
struct RiverNode {
    double x{}, z{}, level{};       // world; the water's surface
    float pace{};                   // m/s where the water is 1 m deep; it goes with depth^(2/3)
    float way_x{}, way_z{};         // downstream
    float reach{};                  // metres from the middle that its water may stand; just the bed where a gully breaks the bank
    float spring{};                 // 1 at the ends of the river, where water comes or goes; 0 between them
    float slope{};                  // fall of the water per metre, over some 70 m
    float steep{};                  // the same over 24 m; only the picture asks, for where the water breaks
    float silt{}, algae{};          // 0 to 1, see RiverDesc; only the picture asks
};
// The largest stones, as a diameter in metres, that a flood over a place could still move: what lies there is about that size,
// because the finer went on and the coarser never came. `depth`: of today's water, below 0 on dry ground.
// Shields' law with the threshold of Lamb et al. (2008), 0.15 slope^(1/4): depth slope / (1.65 threshold).
[[nodiscard]] float river_grain(float depth, float slope) noexcept;
// ---- End of the shared part ----------------------------------------------------------

struct RiverPoint3 { bool water{}; double level{}; float fall_x{}, fall_z{}; float pace{}, way_x{}, way_z{}; float spring{}, slope{}; }; // fall: change of the level per metre
[[nodiscard]] float two_thirds(float x) noexcept; // x^(2/3) for x >= 0; the same bits everywhere

class RiverFlow {
public:
    static RiverFlow build(const Generator& generator);
    // For tests: `ground(x, z)` of any landform; each river's middle line runs from the source down and carries `discharge` m^3/s.
    // `half_width`: of the bed, where a point has none of its own.
    using Ground = double (*)(const void* user, double x, double z);
    void add(std::span<const RiverPoint> line, double half_width, double discharge, Ground ground, const void* user, double sea);
    void index(); // after the last add()

    [[nodiscard]] bool empty() const noexcept { return nodes_.empty(); }
    // The river's surface over (x, z); whether that is above the ground there is for the caller to see.
    [[nodiscard]] RiverPoint3 at(double x, double z) const noexcept;
    [[nodiscard]] std::span<const RiverNode> nodes() const noexcept { return nodes_; }
    // Where each cell's stretches start, one more at the end, then the stretches: the index of their first node.
    [[nodiscard]] std::span<const std::uint32_t> table() const noexcept { return table_; }
    [[nodiscard]] double corner_x() const noexcept { return corner_x_; }
    [[nodiscard]] double corner_z() const noexcept { return corner_z_; }
    [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t depth() const noexcept { return depth_; }
    [[nodiscard]] std::uint64_t serial() const noexcept { return serial_; } // another number for every one made; 0 = none

private:
    std::vector<RiverNode> nodes_;
    std::vector<std::uint8_t> last_; // by node: a river ends here
    std::vector<std::uint32_t> table_;
    double corner_x_{}, corner_z_{};
    std::uint32_t width_{}, depth_{};
    std::uint64_t serial_{};
};

} // namespace sage2::world
