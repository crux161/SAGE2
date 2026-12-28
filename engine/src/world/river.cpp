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
double ragged(double x, double z) noexcept { return 0.7 * noise::noise2(x / 13.0, z / 13.0, 7177u) + 0.4 * noise::noise2(x / 5.0, z / 5.0, 7193u); }
}

// Turns an even spline into a river. One bend follows the other, each two to three widths long on either side of its middle.
// The current runs along the outside of a bend and digs there; what it carries comes to rest on the inside and at the
// crossing below. The steeper the bed, the less of that is left: a torrent has its boulders instead.
void RiverNet::wind(const River& r, std::uint32_t seed) {
    auto* p = points_.data() + r.first;
    const std::size_t n = r.count;
    std::vector<double> along(n, 0.0), aside(n), bent(n), calm(n), narrow(n);
    for (std::size_t i = 1; i < n; ++i) { const double x = p[i].x - p[i - 1].x, z = p[i].z - p[i - 1].z; along[i] = along[i - 1] + std::sqrt(x * x + z * z); }
    double from = 0.0, to = 0.0, strong = 0.0, side = 1.0;
    std::int32_t bend = 0;
    for (std::size_t i = 0; i < n; ++i) {
        while (along[i] >= to) {
            const auto h = hash_cell(seed + 977u, bend++, 0, 0);
            from = to; to += 2.0 * r.half * (4.4 + 2.2 * noise::unit(h)); side = -side; strong = 0.45 + 0.55 * noise::unit(mix(h + 1u));
            if (to > along[n - 1] - 5.0 * r.half) to = 1e9; // the last stretch runs straight
        }
        double fall = 0.0; // the steepest 50 m within 150
        for (std::size_t k = i > 12 ? i - 12 : 0; k + 4 < std::min(i + 13, n); ++k) fall = std::max(fall, (p[k].bed - p[k + 4].bed) / std::max(along[k + 4] - along[k], 1.0));
        calm[i] = noise::smooth(0.060, 0.028, fall);
        const double t = to > 1e8 ? 0.0 : (along[i] - from) / (to - from), arch = 4.0 * t * (1.0 - t);
        bent[i] = 16.0 * t * t * (1.0 - t) * (1.0 - t) * strong; // 0 at the crossings, strong in the middle of the bend
        aside[i] = side * strong * arch * r.half * 2.0 * noise::lerp(0.22, 1.0, calm[i]) * noise::smooth(0.0, 8.0 * r.half, along[i]);
        narrow[i] = noise::noise2(along[i] / (r.half * 9.0), 0.37, seed + 311u);
    }
    // Rounds off where one bend meets the next.
    for (int round = 0; round < 3; ++round) {
        double last = aside[0];
        for (std::size_t i = 1; i + 1 < n; ++i) { const double here = aside[i]; aside[i] = 0.25 * last + 0.5 * here + 0.25 * aside[i + 1]; last = here; }
    }
    std::vector<RiverPoint> moved(p, p + n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto &a = p[i > 0 ? i - 1 : i], &b = p[std::min(i + 1, n - 1)];
        const double x = b.x - a.x, z = b.z - a.z, l = std::max(std::sqrt(x * x + z * z), 1e-9);
        moved[i].x -= z / l * aside[i]; moved[i].z += x / l * aside[i];
    }
    std::copy(moved.begin(), moved.end(), p);
    for (std::size_t i = 0; i < n; ++i) {
        // How the line really turns here, over some 70 m, the spline's own bends with it: half the width over the bend's radius.
        const std::size_t a = i > 3 ? i - 3 : 0, b = std::min(i + 3, n - 1);
        const double ax = p[i].x - p[a].x, az = p[i].z - p[a].z, bx = p[b].x - p[i].x, bz = p[b].z - p[i].z;
        const double la = std::max(std::sqrt(ax * ax + az * az), 1e-6), lb = std::max(std::sqrt(bx * bx + bz * bz), 1e-6);
        const double turn = a < i && i < b ? (ax * bz - az * bx) / (la * lb) / (0.5 * (la + lb)) * r.half : 0.0;
        const double inner = turn < 0.0 ? -1.0 : 1.0, sharp = noise::smooth(0.015, 0.10, std::abs(turn));
        Shape s;
        s.bar = static_cast<float>(inner * sharp * (0.55 + 0.45 * bent[i]) * calm[i]);
        s.bend = static_cast<float>(-inner * sharp * noise::lerp(0.35, 1.0, calm[i]));
        const double deep = bent[i] * noise::lerp(0.5, 1.0, sharp);
        s.pool = static_cast<float>(r.depth * noise::lerp(0.35, 1.0, calm[i]) * noise::lerp(-0.22, 1.0, deep));
        shapes_.push_back(s);
        p[i].half = r.half * std::clamp(noise::lerp(0.86, 1.0, calm[i]) * noise::lerp(1.22, 0.92, std::min(1.4 * bent[i], 1.0)) * (1.0 + 0.30 * narrow[i]), 0.70, 1.45);
    }
}

RiverNet::RiverNet(std::span<const RiverDesc> rivers, std::uint32_t seed) {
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
        wind(rivers_.back(), seed + river * 131u);
        const double reach = 0.5 * r.width * 1.6 + r.banks;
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
    // No bank is drawn with a ruler: its edge wanders by a tenth of the bed's half width.
    const double wander = cells_[cell] < cells_[cell + 1] ? 0.11 * ragged(x, z) : 0.0;
    struct Near { double u, dx, dz, half, edge; };
    const auto near = [&](const Segment& s) {
        const auto &a = points_[s.point], &b = points_[s.point + 1];
        const double ex = b.x - a.x, ez = b.z - a.z;
        const double u = std::clamp(((x - a.x) * ex + (z - a.z) * ez) / std::max(ex * ex + ez * ez, 1e-9), 0.0, 1.0);
        const double dx = a.x + ex * u - x, dz = a.z + ez * u - z, from = std::sqrt(dx * dx + dz * dz), half = noise::lerp(a.half, b.half, u);
        return Near{u, dx, dz, half, from - half * (1.0 + wander * std::min(from / half, 1.0))};
    };
    double deepest = 1.0; // edge / banks
    for (std::uint32_t s = cells_[cell]; s < cells_[cell + 1]; ++s) {
        const auto& r = rivers_[segments_[s].river];
        const auto n = near(segments_[s]);
        if (n.edge >= deepest * r.banks) continue;
        deepest = n.edge / r.banks;
        const std::uint32_t k = segments_[s].point;
        const auto &a = points_[k], &b = points_[k + 1];
        const auto &p = shapes_[k], &q = shapes_[k + 1];
        const auto between = [&](float v, float w) { return noise::lerp(double{v}, double{w}, n.u); };
        const double away = (n.edge + n.half) / n.half;
        out = {n.edge, n.half, r.depth, r.banks, noise::lerp(a.bed, b.bed, n.u), (b.x - a.x) * -n.dz + (b.z - a.z) * n.dx < 0.0 ? -away : away, between(p.bar, q.bar), between(p.bend, q.bend), between(p.pool, q.pool)};
    }
    // Inside a bend a place may be as near to one stretch as to another, and those lie at different heights. The valley's
    // side takes the mean of all that are about as near, or a step would run along the line where they change over.
    if (const double wide = 0.6 * out.edge; out.edge > 0.0 && out.edge < out.banks) {
        double sum = 0.0, share = 0.0;
        for (std::uint32_t s = cells_[cell]; s < cells_[cell + 1]; ++s) {
            const auto n = near(segments_[s]);
            const double w = 1.0 - (n.edge - out.edge) / wide;
            if (w <= 0.0) continue;
            sum += w * w * noise::lerp(points_[segments_[s].point].bed, points_[segments_[s].point + 1].bed, n.u); share += w * w;
        }
        if (share > 0.0) out.height = sum / share;
    }
    return out;
}

double RiverNet::carve(double ground, const Bed& b) noexcept {
    if (b.edge >= b.banks) return ground;
    // Across: 0 on the deepest line, 1 at the edges. That line lies outside the middle of a bend, and beyond it the bank is steep.
    const double side = std::clamp(b.side, -1.0, 1.0), line = 0.55 * b.bend, t = side < line ? (line - side) / (1.0 + line) : (side - line) / (1.0 - line);
    const double steep = std::abs(b.bend) * ((side - line) * b.bend > 0.0 ? 1.0 : 0.0);
    double rise = t * t * noise::lerp(1.0, t * t, steep);
    if (const double strong = std::abs(b.bar), on = b.bar < 0.0 ? -b.side : b.side; strong > 0.0 && on > 0.0)
        rise = std::max(rise, noise::lerp(rise, 0.90, strong * noise::smooth(0.10, 0.62, on))); // its back lies just above the water
    const double bed = std::min(b.height + b.depth * rise - b.pool * (1.0 - rise), ground);
    return noise::lerp(bed, ground, noise::smooth(0.0, b.banks, b.edge));
}
} // namespace sage2::world
