// SPDX-License-Identifier: Apache-2.0
#include "river_flow.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>

namespace sage2::world {
namespace {
constexpr double kDischarge = 24.0; // m^3/s of a river 22 m wide; wider ones carry more
constexpr double kLeastFall = 0.002;
constexpr std::size_t kBreach = 3; // nodes in a row without a bank that a river gets past

// Depth^(5/3) summed over a section, from its middle out to where the ground stands above the level.
double carried(const std::vector<double>& profile, double level, int reach, int side) noexcept {
    double sum = 0.0;
    for (int way = -1; way <= 1; way += 2)
        for (int s = way < 0 ? 0 : 1; std::abs(s) <= side; s += way) {
            const double h = level - profile[static_cast<std::size_t>(s + reach)];
            if (h <= 0.0) break;
            sum += h * double{two_thirds(static_cast<float>(h))};
        }
    return sum;
}
}

float two_thirds(float x) noexcept {
    if (!(x > 0.0f)) return 0.0f;
    float scale = 1.0f; // x / 8^k lies in 1 .. 8, where Newton's steps are few and always the same
    while (x >= 8.0f) { x *= 0.125f; scale *= 4.0f; }
    while (x < 1.0f) { x *= 8.0f; scale *= 0.25f; }
    float r = 1.0f + (x - 1.0f) * (1.0f / 7.0f);
    for (int i = 0; i < 5; ++i) r = (2.0f * r + x / (r * r)) * (1.0f / 3.0f);
    return r * r * scale;
}

float river_grain(float depth, float slope) noexcept {
    const float half = std::sqrt(std::max(slope, 0.0f));
    return 4.04f * std::max(depth + kRiverFlood, 0.0f) * half * std::sqrt(half);
}

RiverFlow RiverFlow::build(const Generator& g) {
    RiverFlow out;
    static const OverrideSet none;
    const auto ground = [](const void* user, double x, double z) { return static_cast<const Generator*>(user)->height(x, z, none); };
    for (std::size_t i = 0; i < g.rivers().size(); ++i) {
        const auto line = g.rivers().line(i);
        const double half = g.rivers().half(i);
        const std::size_t first = out.nodes_.size();
        out.add(line, half, kDischarge * half / 11.0, ground, &g, kSeaLevel);
        const auto& as = g.biomes().rivers[i];
        for (std::size_t k = first; k < out.nodes_.size(); ++k) { out.nodes_[k].silt = static_cast<float>(as.silt); out.nodes_[k].algae = static_cast<float>(as.algae); }
    }
    out.index();
    return out;
}

void RiverFlow::add(std::span<const RiverPoint> line, double half, double discharge, Ground ground, const void* user, double sea) {
    const std::size_t n = line.size();
    if (n < 2) return;
    const auto half_at = [&](std::size_t i) { return line[i].half > 0.0 ? line[i].half : half; };
    double widest = half;
    for (std::size_t i = 0; i < n; ++i) widest = std::max(widest, half_at(i));
    const auto reach = static_cast<int>(widest + kRiverReach);
    std::vector<RiverNode> nodes(n);
    std::vector<double> free(n);
    std::vector<double> profile(static_cast<std::size_t>(2 * reach + 1));
    std::size_t first = 0, loose = 0; // the river can only begin below the last long stretch that does not hold it
    for (std::size_t i = 0; i < n; ++i) {
        auto& o = nodes[i];
        const auto &a = line[i > 0 ? i - 1 : i], &b = line[std::min(i + 1, n - 1)];
        const double dx = b.x - a.x, dz = b.z - a.z, l = std::max(std::sqrt(dx * dx + dz * dz), 1e-6);
        o.x = line[i].x; o.z = line[i].z;
        o.way_x = static_cast<float>(dx / l); o.way_z = static_cast<float>(dz / l);
        // The fall over some 70 m: water does not follow every step of its bed.
        const auto &up = line[i > 2 ? i - 3 : 0], &down = line[std::min(i + 3, n - 1)];
        double run = 0.0;
        for (std::size_t k = i > 2 ? i - 3 : 0; k < std::min(i + 3, n - 1); ++k) { const double x = line[k + 1].x - line[k].x, z = line[k + 1].z - line[k].z; run += std::sqrt(x * x + z * z); }
        const double fall = std::max((up.bed - down.bed) / std::max(run, 1.0), kLeastFall), free_pace = std::sqrt(fall) / double{kRiverRough};
        free[i] = free_pace;
        for (int s = -reach; s <= reach; ++s) profile[static_cast<std::size_t>(s + reach)] = ground(user, o.x - s * double{o.way_z}, o.z + s * double{o.way_x});
        // Only what hangs together with the middle of the bed carries water.
        const int bed = static_cast<int>(half_at(i)) + 1;
        const auto fills = [&](int side) { // the level at which water stands across `side` metres to each side of the middle
            double lo = profile[static_cast<std::size_t>(reach)], hi = lo + 12.0;
            for (int k = 0; k < 28; ++k) {
                const double mid = 0.5 * (lo + hi);
                if (carried(profile, mid, reach, side) * free_pace < discharge) lo = mid; else hi = mid;
            }
            return 0.5 * (lo + hi);
        };
        const auto held = [&](double level) {
            const auto dry = [&](int way) { for (int s = way; std::abs(s) <= reach; s += way) if (profile[static_cast<std::size_t>(s + reach)] >= level) return true; return false; };
            return dry(-1) && dry(1);
        };
        o.level = fills(reach);
        o.reach = static_cast<float>(half_at(i) + kRiverReach);
        if (!held(o.level)) { o.level = fills(bed); o.reach = static_cast<float>(bed); }
        loose = held(o.level) ? 0 : loose + 1;
        if (loose > kBreach) first = i + 1;
    }
    if (first + 1 >= n) return;
    // Water does not run uphill: below a steep reach it backs up from whatever stands lower down.
    nodes[n - 1].level = std::max(nodes[n - 1].level, sea);
    for (std::size_t i = n - 1; i-- > first;) nodes[i].level = std::max(nodes[i].level, nodes[i + 1].level);
    for (std::size_t i = first; i < n; ++i) {
        auto& o = nodes[i];
        for (int k = -reach; k <= reach; ++k) profile[static_cast<std::size_t>(k + reach)] = ground(user, o.x - k * double{o.way_z}, o.z + k * double{o.way_x});
        const double sum = carried(profile, o.level, reach, static_cast<int>(o.reach));
        // Where a bank is broken the level stops at its lip, and what the bed cannot carry runs off over it: the fall sets the pace.
        o.pace = static_cast<float>(std::min(discharge / std::max(sum, 1e-3), 1.05 * free[i]));
        const std::size_t up = i > first + 2 ? i - 3 : first, down = std::min(i + 3, n - 1);
        double run = 0.0;
        for (std::size_t k = up; k < down; ++k) { const double x = line[k + 1].x - line[k].x, z = line[k + 1].z - line[k].z; run += std::sqrt(x * x + z * z); }
        o.slope = static_cast<float>((nodes[up].level - nodes[down].level) / std::max(run, 1.0));
        const auto &above = nodes[i > first ? i - 1 : i], &under = nodes[std::min(i + 1, n - 1)];
        const double sx = under.x - above.x, sz = under.z - above.z;
        o.steep = static_cast<float>((above.level - under.level) / std::max(std::sqrt(sx * sx + sz * sz), 1.0));
        const auto ends = static_cast<float>(std::min(i - first, n - 1 - i));
        o.spring = o.level > sea ? std::max(1.0f - 0.5f * ends, 0.0f) : 0.0f; // where it meets the sea, the sea takes it
        nodes_.push_back(o);
        last_.push_back(i + 1 == n);
    }
}

void RiverFlow::index() {
    table_.clear(); width_ = depth_ = 0; serial_ = 0;
    if (nodes_.empty()) return;
    double lo[2] = {1e18, 1e18}, hi[2] = {-1e18, -1e18}, widest = 0.0;
    for (const auto& n : nodes_) { lo[0] = std::min(lo[0], n.x); lo[1] = std::min(lo[1], n.z); hi[0] = std::max(hi[0], n.x); hi[1] = std::max(hi[1], n.z); widest = std::max(widest, double{n.reach}); }
    const double reach = widest;
    corner_x_ = std::floor((lo[0] - reach) / kRiverCell) * kRiverCell; corner_z_ = std::floor((lo[1] - reach) / kRiverCell) * kRiverCell;
    width_ = static_cast<std::uint32_t>(std::floor((hi[0] + reach - corner_x_) / kRiverCell)) + 1;
    depth_ = static_cast<std::uint32_t>(std::floor((hi[1] + reach - corner_z_) / kRiverCell)) + 1;
    const auto each = [&](auto&& f) { // every cell that a stretch reaches
        for (std::uint32_t i = 0; i + 1 < nodes_.size(); ++i) {
            if (last_[i]) continue;
            const auto &a = nodes_[i], &b = nodes_[i + 1];
            const double r = widest; // also where this stretch is narrow, so that it can say so
            const auto cell = [](double v, double corner) { return static_cast<std::uint32_t>(std::floor((v - corner) / kRiverCell)); };
            for (auto z = cell(std::min(a.z, b.z) - r, corner_z_); z <= cell(std::max(a.z, b.z) + r, corner_z_); ++z)
                for (auto x = cell(std::min(a.x, b.x) - r, corner_x_); x <= cell(std::max(a.x, b.x) + r, corner_x_); ++x) f(z * width_ + x, i);
        }
    };
    const std::uint32_t cells = width_ * depth_;
    std::vector<std::uint32_t> count(cells, 0);
    each([&](std::uint32_t c, std::uint32_t) { ++count[c]; });
    table_.resize(cells + 1);
    table_[0] = cells + 1;
    for (std::uint32_t c = 0; c < cells; ++c) table_[c + 1] = table_[c] + count[c];
    std::vector<std::uint32_t> at(table_.begin(), table_.end() - 1);
    table_.resize(table_[cells]);
    each([&](std::uint32_t c, std::uint32_t i) { table_[at[c]++] = i; });
    static std::atomic<std::uint64_t> made{0};
    serial_ = ++made;
}

RiverPoint3 RiverFlow::at(double x, double z) const noexcept {
    RiverPoint3 out;
    if (table_.empty()) return out;
    const double cx = std::floor((x - corner_x_) / kRiverCell), cz = std::floor((z - corner_z_) / kRiverCell);
    if (!(cx >= 0.0 && cz >= 0.0 && cx < width_ && cz < depth_)) return out;
    const std::uint32_t cell = static_cast<std::uint32_t>(cz) * width_ + static_cast<std::uint32_t>(cx);
    double nearest = std::numeric_limits<double>::max();
    for (std::uint32_t s = table_[cell]; s < table_[cell + 1]; ++s) {
        const auto &a = nodes_[table_[s]], &b = nodes_[table_[s] + 1];
        const double ex = b.x - a.x, ez = b.z - a.z, l2 = std::max(ex * ex + ez * ez, 1e-9);
        const double u = std::clamp(((x - a.x) * ex + (z - a.z) * ez) / l2, 0.0, 1.0);
        const double dx = a.x + ex * u - x, dz = a.z + ez * u - z, away = dx * dx + dz * dz, reach = a.reach + (b.reach - a.reach) * u;
        if (away >= nearest) continue;
        nearest = away; // it decides, also that there is no water: the next stretch does not reach around a broken bank
        if (away > reach * reach) { out = {}; continue; }
        const auto f = static_cast<float>(u), drop = static_cast<float>((b.level - a.level) / l2);
        out = {true, a.level + (b.level - a.level) * u, static_cast<float>(ex) * drop, static_cast<float>(ez) * drop,
               a.pace + (b.pace - a.pace) * f, a.way_x + (b.way_x - a.way_x) * f, a.way_z + (b.way_z - a.way_z) * f, a.spring + (b.spring - a.spring) * f, a.slope + (b.slope - a.slope) * f};
    }
    return out;
}

} // namespace sage2::world
