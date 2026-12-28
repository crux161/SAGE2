// SPDX-License-Identifier: Apache-2.0
// Riverbeds: splines through points with a bed height, cut into the landform before erosion.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace sage2::world {
struct RiverPoint { double x{}, z{}, bed{}; };
struct RiverDesc {
    double width{}, depth{}, banks{}; // of the bed; from its middle to its edge; from its edge to untouched ground. Metres
    std::vector<RiverPoint> points;   // from the source down
};
// Baked beds with a grid over them, so that a point far from any river costs one look-up.
class RiverNet {
public:
    // edge: metres beyond the bed's edge, negative inside it. side: across the river, 0 in the middle and -1 or 1 at the edges.
    // bar: how strong the gravel bar beside the middle is, 0 to 1, with the sign of the side it lies on.
    struct Bed { double edge{1e6}, half{}, depth{}, banks{1.0}, height{}, side{}, bar{}; };
    RiverNet() = default;
    explicit RiverNet(std::span<const RiverDesc> rivers, std::uint32_t seed = 0);
    // The bed whose valley reaches (x, z) furthest; edge is 1e6 where none does.
    [[nodiscard]] Bed at(double x, double z) const noexcept;
    // Cuts the valley: only ever lowers the ground. Bars rise from the bed on one side of it.
    [[nodiscard]] static double carve(double ground, const Bed& bed) noexcept;
    // Baked middle line of river i, from the source down. The bed never rises.
    [[nodiscard]] std::span<const RiverPoint> line(std::size_t i) const noexcept { return {points_.data() + rivers_[i].first, rivers_[i].count}; }
    [[nodiscard]] std::size_t size() const noexcept { return rivers_.size(); }
private:
    static constexpr double kCell = 128.0;
    static constexpr std::uint32_t kCellsX = 112, kCellsZ = 64; // the whole world
    struct River { double half{}, depth{}, banks{}; std::uint32_t first{}, count{}; };
    struct Segment { std::uint32_t point{}, river{}; };
    std::vector<River> rivers_;
    std::vector<RiverPoint> points_;
    std::vector<float> bars_;            // by point, like Bed::bar
    void lay_bars(const River& river, std::uint32_t seed);
    std::vector<std::uint32_t> cells_;   // where each cell's segments start; one more at the end
    std::vector<Segment> segments_;
};
} // namespace sage2::world
