// SPDX-License-Identifier: Apache-2.0
// M8 64-bit large-world vocabulary: double-precision positions, the snapped GPU
// render origin, Morton locality keys and streaming node identities.
#pragma once

#include <sage2/sage2_abi.h>
#include "../render/math.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sage2::world {

// Authoritative simulation/streaming coordinate. Never uploaded to the GPU.
struct WorldPos {
    double x{}, y{}, z{};
    [[nodiscard]] constexpr bool operator==(const WorldPos&) const noexcept = default;
};
[[nodiscard]] constexpr WorldPos operator+(WorldPos a, WorldPos b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
[[nodiscard]] constexpr WorldPos operator-(WorldPos a, WorldPos b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
[[nodiscard]] constexpr WorldPos operator*(WorldPos a, double s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
[[nodiscard]] inline double length(WorldPos a) noexcept { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
[[nodiscard]] inline bool finite(WorldPos p) noexcept { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
// The ONLY narrowing point: subtract in double, then round once to float.
[[nodiscard]] inline math::Vec3 to_render(WorldPos p, WorldPos origin) noexcept {
    return {static_cast<float>(p.x - origin.x), static_cast<float>(p.y - origin.y), static_cast<float>(p.z - origin.z)};
}

struct WorldAabb {
    WorldPos min{}, max{};
    [[nodiscard]] double distance(WorldPos p) const noexcept {
        const double dx = std::max({min.x - p.x, 0.0, p.x - max.x});
        const double dy = std::max({min.y - p.y, 0.0, p.y - max.y});
        const double dz = std::max({min.z - p.z, 0.0, p.z - max.z});
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    [[nodiscard]] WorldPos center() const noexcept { return (min + max) * 0.5; }
};

// GPU render origin: snapped to a 256 m lattice with hysteresis, so instance
// translations only change on a rebase and are exact lattice differences.
inline constexpr double kOriginSnap = 256.0;
inline constexpr double kOriginHysteresis = 288.0;
[[nodiscard]] inline bool rebase_origin(WorldPos& origin, WorldPos camera) noexcept {
    if (std::abs(camera.x - origin.x) <= kOriginHysteresis && std::abs(camera.y - origin.y) <= kOriginHysteresis &&
        std::abs(camera.z - origin.z) <= kOriginHysteresis) return false;
    origin = {std::round(camera.x / kOriginSnap) * kOriginSnap, std::round(camera.y / kOriginSnap) * kOriginSnap,
              std::round(camera.z / kOriginSnap) * kOriginSnap};
    return true;
}

[[nodiscard]] constexpr std::uint64_t morton_spread3(std::uint64_t v) noexcept {
    v &= 0x1fffffULL;
    v = (v | (v << 32)) & 0x1f00000000ffffULL;
    v = (v | (v << 16)) & 0x1f0000ff0000ffULL;
    v = (v | (v << 8)) & 0x100f00f00f00f00fULL;
    v = (v | (v << 4)) & 0x10c30c30c30c30c3ULL;
    v = (v | (v << 2)) & 0x1249249249249249ULL;
    return v;
}
[[nodiscard]] constexpr std::uint64_t morton3(std::int32_t x, std::int32_t y, std::int32_t z) noexcept {
    constexpr std::int32_t bias = 1 << 20;
    return morton_spread3(static_cast<std::uint64_t>(x + bias)) |
           (morton_spread3(static_cast<std::uint64_t>(y + bias)) << 1) |
           (morton_spread3(static_cast<std::uint64_t>(z + bias)) << 2);
}

// The one hash behind every random choice in the world: a well-mixed function of the seed and a lattice cell.
[[nodiscard]] constexpr std::uint32_t mix(std::uint32_t h) noexcept {
    h ^= h >> 16; h *= 0x85ebca6bu; h ^= h >> 13; h *= 0xc2b2ae35u; return h ^ (h >> 16);
}
[[nodiscard]] constexpr std::uint32_t hash_cell(std::uint32_t seed, std::int32_t x, std::int32_t y, std::int32_t z) noexcept {
    std::uint32_t h = seed * 0x9e3779b1u;
    h ^= static_cast<std::uint32_t>(x) * 0x8da6b343u;
    h = (h << 13) | (h >> 19);
    h ^= static_cast<std::uint32_t>(y) * 0xd8163841u;
    h = (h << 13) | (h >> 19);
    h ^= static_cast<std::uint32_t>(z) * 0xcb1ab31fu;
    return mix(h);
}

enum class NodeKind : std::uint32_t { Terrain = 0, Volume = 1 };

// Terrain nodes are quadtree tiles (iy = 0); volume nodes are true 3D cells.
struct NodeKey {
    NodeKind kind{NodeKind::Terrain};
    std::uint32_t level{};
    std::int32_t x{}, y{}, z{};
    [[nodiscard]] constexpr bool operator==(const NodeKey&) const noexcept = default;
};

inline constexpr double kCellSize = 128.0;       // level-0 cell edge, metres
inline constexpr std::uint32_t kTerrainLevels = 5; // 128 m .. 2048 m
inline constexpr std::uint32_t kTerrainQuads = 63;
[[nodiscard]] constexpr double level_size(std::uint32_t level) noexcept { return kCellSize * static_cast<double>(1u << level); }

} // namespace sage2::world
