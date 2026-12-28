// SPDX-License-Identifier: Apache-2.0
// M9 air grid, CPU half: where the box of moving air lies and what is solid in it. Shared by the world renderer
// and tests/air_grid_vk_test.cpp; the GPU half is shaders/world_air.slang.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>

namespace sage2::render {

inline constexpr std::uint32_t kAirWide = 96, kAirTall = 32, kAirCount = kAirWide * kAirTall * kAirWide; // kAirCells
inline constexpr std::uint32_t kAirBoxes = 64;
inline constexpr double kAirCell = 0.5;          // metres
inline constexpr std::uint32_t kAirRounds = 12;  // of the pressure solve; each round is two dispatches
inline constexpr float kAirRelax = 1.7f;
inline constexpr int kAirBelow = 10;             // cells below the ground at the camera

struct AirUniforms {
    float corner[4];
    std::int32_t shift[4];
    float step[4], mist[4], fixture[4];
    float box_min[kAirBoxes][4], box_max[kAirBoxes][4];
};
static_assert(sizeof(AirUniforms) == 80 + kAirBoxes * 32);
inline constexpr std::uint32_t kAirCellBytes = 16; // AirCell

using AirCorner = std::array<std::int64_t, 3>; // in cells from the world's zero
[[nodiscard]] inline AirCorner air_corner(double x, double ground, double z) noexcept {
    const auto cell = [](double v) { return static_cast<std::int64_t>(std::floor(v / kAirCell)); };
    return {cell(x) - kAirWide / 2, cell(ground) - kAirBelow, cell(z) - kAirWide / 2};
}
// `origin` is the render origin; it lies on whole cells.
inline void air_place(AirUniforms& u, const AirCorner& now, const AirCorner& was, bool history, const double (&origin)[3]) noexcept {
    bool near = history;
    for (std::size_t i = 0; i < 3; ++i) {
        u.corner[i] = static_cast<float>(static_cast<double>(now[i]) * kAirCell - origin[i]);
        const std::int64_t moved = now[i] - was[i];
        near = near && std::abs(moved) < static_cast<std::int64_t>(kAirWide);
        u.shift[i] = near ? static_cast<std::int32_t>(moved) : 0;
    }
    u.corner[3] = static_cast<float>(kAirCell);
    u.shift[3] = near ? 1 : 0;
}

} // namespace sage2::render
