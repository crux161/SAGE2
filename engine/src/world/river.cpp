// SPDX-License-Identifier: Apache-2.0
#include "river.hpp"
#include "noise.hpp"
#include "../geom/spline.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace sage2::world {
namespace {
constexpr double kOriginX = -2048.0, kOriginZ = -4096.0; // the world's corner
}

RiverNet::RiverNet(std::span<const RiverDesc> rivers) {
    if (rivers.empty()) return;
    std::vector<std::pair<std::uint32_t, Segment>> found; // cell, segment
    for (const auto& r : rivers) {
        std::vector<math::Vec3> anchors;
        for (const auto& p : r.points) anchors.push_back({static_cast<float>(p.x), static_cast<float>(p.bed), static_cast<float>(p.z)});
        const auto baked = geom::bake_spline_uniform(geom::BezierSpline::from_anchors_auto(anchors, false, 0.33f), 12.0f);
        const auto river = static_cast<std::uint32_t>(rivers_.size());
        rivers_.push_back({0.5 * r.width, r.depth, r.banks, static_cast<std::uint32_t>(points_.size()), static_cast<std::uint32_t>(baked.points.size())});
        double bed = r.points.front().bed;
        for (const auto& p : baked.points) points_.push_back({p.x, p.z, bed = std::min(bed, std::max(double{p.y}, r.points.back().bed))}); // the curve may overshoot
        const double reach = 0.5 * r.width + r.banks;
        const auto cell = [](double v, double origin, std::uint32_t n) { return static_cast<std::uint32_t>(std::clamp(std::floor((v - origin) / kCell), 0.0, n - 1.0)); };
        for (std::uint32_t i = rivers_.back().first; i + 1 < points_.size(); ++i) {
            const auto &a = points_[i], &b = points_[i + 1];
            for (auto z = cell(std::min(a.z, b.z) - reach, kOriginZ, kCellsZ); z <= cell(std::max(a.z, b.z) + reach, kOriginZ, kCellsZ); ++z)
                for (auto x = cell(std::min(a.x, b.x) - reach, kOriginX, kCellsX); x <= cell(std::max(a.x, b.x) + reach, kOriginX, kCellsX); ++x)
                    found.push_back({z * kCellsX + x, {i, river}});
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    cells_.assign(std::size_t{kCellsX} * kCellsZ + 1, 0);
    for (const auto& f : found) { ++cells_[f.first + 1]; segments_.push_back(f.second); }
    for (std::size_t i = 1; i < cells_.size(); ++i) cells_[i] += cells_[i - 1];
}

RiverNet::Bed RiverNet::at(double x, double z) const noexcept {
    Bed out;
    if (rivers_.empty()) return out;
    const double cx = std::floor((x - kOriginX) / kCell), cz = std::floor((z - kOriginZ) / kCell);
    if (!(cx >= 0 && cx < kCellsX && cz >= 0 && cz < kCellsZ)) return out;
    const std::size_t cell = static_cast<std::size_t>(cz) * kCellsX + static_cast<std::size_t>(cx);
    double deepest = 1.0; // edge / banks
    for (std::uint32_t s = cells_[cell]; s < cells_[cell + 1]; ++s) {
        const auto& r = rivers_[segments_[s].river];
        const auto &a = points_[segments_[s].point], &b = points_[segments_[s].point + 1];
        const double ex = b.x - a.x, ez = b.z - a.z;
        const double u = std::clamp(((x - a.x) * ex + (z - a.z) * ez) / std::max(ex * ex + ez * ez, 1e-9), 0.0, 1.0);
        const double dx = a.x + ex * u - x, dz = a.z + ez * u - z, edge = std::sqrt(dx * dx + dz * dz) - r.half;
        if (edge >= deepest * r.banks) continue;
        deepest = edge / r.banks;
        out = {edge, r.half, r.depth, r.banks, noise::lerp(a.bed, b.bed, u)};
    }
    return out;
}

double RiverNet::carve(double ground, const Bed& b) noexcept {
    if (b.edge >= b.banks) return ground;
    const double across = std::min(b.edge / b.half + 1.0, 1.0); // 0 in the middle, 1 at the edge
    const double bed = std::min(b.height + b.depth * across * across, ground);
    return noise::lerp(bed, ground, noise::smooth(0.0, b.banks, b.edge));
}
} // namespace sage2::world
