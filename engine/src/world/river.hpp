// SPDX-License-Identifier: Apache-2.0
// Riverbeds: splines through points with a bed height, cut into the landform before erosion. The river winds about its
// spline in alternate bends. Each bend has a pool under its outer bank and a gravel bar on its inside, and where one bend
// goes over into the next the bed is wide and shallow: a riffle. Torrents run straighter and more evenly.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace sage2::world {
struct RiverPoint { double x{}, z{}, bed{}, half{}; }; // half: of the bed's width here; 0 in a description, which has one for all
struct RiverDesc {
    double width{}, depth{}, banks{}; // of the bed; from its middle to its edge; from its edge to untouched ground. Metres
    double silt{}, algae{};           // what its water carries, each 0 (clear) to 1; only the picture asks
    std::vector<RiverPoint> points;   // from the source down
};
// Baked beds with a grid over them, so that a point far from any river costs one look-up.
class RiverNet {
public:
    // edge: metres beyond the bed's edge, negative inside it. side: across the river, 0 in the middle and -1 or 1 at the edges.
    // bar: how strong the gravel bar beside the middle is, 0 to 1, with the sign of the side it lies on.
    // bend: how far the deepest line has moved from the middle, 0 to 1, with the sign of the side it moved to: the outer one.
    // pool: metres that the bed lies below its even fall, less than 0 on a riffle.
    struct Bed { double edge{1e6}, half{}, depth{}, banks{1.0}, height{}, side{}, bar{}, bend{}, pool{}; };
    RiverNet() = default;
    explicit RiverNet(std::span<const RiverDesc> rivers, std::uint32_t seed = 0);
    // The bed whose valley reaches (x, z) furthest; edge is 1e6 where none does.
    [[nodiscard]] Bed at(double x, double z) const noexcept;
    // Cuts the valley: only ever lowers the ground.
    [[nodiscard]] static double carve(double ground, const Bed& bed) noexcept;
    // Baked middle line of river i, from the source down. Its bed is the even fall, without pools and riffles, and never rises.
    [[nodiscard]] std::span<const RiverPoint> line(std::size_t i) const noexcept { return {points_.data() + rivers_[i].first, rivers_[i].count}; }
    [[nodiscard]] double half(std::size_t i) const noexcept { return rivers_[i].half; } // as described; the river itself is wider and narrower
    [[nodiscard]] std::size_t size() const noexcept { return rivers_.size(); }
private:
    static constexpr double kCell = 128.0;
    static constexpr std::uint32_t kCellsX = 112, kCellsZ = 64; // the whole world
    struct River { double half{}, depth{}, banks{}; std::uint32_t first{}, count{}; };
    struct Segment { std::uint32_t point{}, river{}; };
    std::vector<River> rivers_;
    std::vector<RiverPoint> points_;
    struct Shape { float bar{}, bend{}, pool{}; }; // like those of Bed
    std::vector<Shape> shapes_;          // by point
    void wind(const River& river, std::uint32_t seed);
    std::vector<std::uint32_t> cells_;   // where each cell's segments start; one more at the end
    std::vector<Segment> segments_;
};
} // namespace sage2::world
