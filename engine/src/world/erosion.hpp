// SPDX-License-Identifier: Apache-2.0
// Cook-time erosion: water carves and deposits, loose material slides, and the result is
// kept as four coarse maps over the whole world (docs/OPEN_WORLD_LOOK.md, terrain maps).
#pragma once
#include "../core/jobs.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sage2::world {

// One value per 8 m; sample (i, j) stands at (kMapMinX + 8 i, kMapMinZ + 8 j). Row-major, x runs fastest.
inline constexpr std::uint32_t kMapWidth = 1792, kMapDepth = 1024;
inline constexpr double kMapCell = 8.0, kMapMinX = -2048.0, kMapMinZ = -4096.0;
inline constexpr std::size_t kMapCells = std::size_t{kMapWidth} * kMapDepth;

struct TerrainMaps {
    std::vector<std::int16_t> height_delta; // 1/64 m: deposition minus erosion
    std::vector<std::uint8_t> flow;         // 12 log2(upstream area in cells, itself included)
    std::vector<std::uint8_t> soil;         // 1/32 m of loose material over rock
    std::vector<std::int8_t> curvature;     // Laplacian of the height, 1/1024 per metre; positive in hollows

    // C1-smooth (quadratic B-spline), so that low sun shows no 8 m facets.
    [[nodiscard]] double height_at(double x, double z) const noexcept;
    [[nodiscard]] double flow_at(double x, double z) const noexcept;      // log2(cells), 0 on a crest; bilinear
    [[nodiscard]] double soil_at(double x, double z) const noexcept;      // metres; bilinear
    [[nodiscard]] double curvature_at(double x, double z) const noexcept; // 1/m; bilinear
};

struct ErosionInput {
    std::vector<float> height;    // the landform before erosion, metres
    std::vector<float> strength;  // 0 keeps a cell's height exactly; 1 erodes and deposits freely
    std::vector<float> fertility; // 0..1: how much the climate lets grow there (0 in the sea and above the tree line)
};

// How wet the ground is, 0..1: water collects along streams and in hollows.
[[nodiscard]] inline double ground_moisture(double flow_log2, double curvature) noexcept {
    const auto s = [](double a, double b, double v) { const double t = std::clamp((v - a) / (b - a), 0.0, 1.0); return t * t * (3.0 - 2.0 * t); };
    return std::clamp(0.12 + 0.62 * s(1.5, 11.0, flow_log2) + 0.30 * s(-0.012, 0.030, curvature), 0.0, 1.0);
}
// Share of the ground that a mature stand covers, 0..1. The erosion feedback, the splat and the growth all use it.
[[nodiscard]] inline double stand_cover(double fertility, double soil_m, double moisture) noexcept {
    const double rooted = std::clamp(soil_m / 0.6, 0.0, 1.0);
    return std::clamp(fertility * rooted * (0.72 + 0.55 * moisture), 0.0, 1.0);
}

// The same input gives the same maps, with any number of workers. Sizes must be kMapCells.
[[nodiscard]] TerrainMaps erode(const ErosionInput& input, core::JobSystem* jobs);
} // namespace sage2::world
