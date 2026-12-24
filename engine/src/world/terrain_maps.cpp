// SPDX-License-Identifier: Apache-2.0
#include "erosion.hpp"

namespace sage2::world {
namespace {
struct Cell { std::int32_t i, j; double u, v; };
Cell locate(double x, double z, double shift) noexcept {
    const double a = std::clamp((x - kMapMinX) / kMapCell, 0.0, kMapWidth - 1.0) + shift, b = std::clamp((z - kMapMinZ) / kMapCell, 0.0, kMapDepth - 1.0) + shift;
    const double i = std::floor(a), j = std::floor(b);
    return {static_cast<std::int32_t>(i), static_cast<std::int32_t>(j), a - i, b - j};
}
std::size_t index(std::int32_t i, std::int32_t j) noexcept {
    return static_cast<std::size_t>(std::clamp(j, 0, static_cast<std::int32_t>(kMapDepth) - 1)) * kMapWidth + static_cast<std::size_t>(std::clamp(i, 0, static_cast<std::int32_t>(kMapWidth) - 1));
}
template<class T> double bilinear(const std::vector<T>& map, double x, double z) noexcept {
    const Cell c = locate(x, z, 0.0);
    const auto at = [&](std::int32_t a, std::int32_t b) { return static_cast<double>(map[index(c.i + a, c.j + b)]); };
    return (at(0, 0) * (1.0 - c.u) + at(1, 0) * c.u) * (1.0 - c.v) + (at(0, 1) * (1.0 - c.u) + at(1, 1) * c.u) * c.v;
}
} // namespace

double TerrainMaps::height_at(double x, double z) const noexcept {
    const Cell c = locate(x, z, 0.5); // c.i is the nearest sample, u its offset + 0.5
    const auto weights = [](double t, double (&w)[3]) { const double s = 1.0 - t; w[0] = 0.5 * s * s; w[2] = 0.5 * t * t; w[1] = 1.0 - w[0] - w[2]; };
    double a[3], b[3], sum = 0.0;
    weights(c.u, a); weights(c.v, b);
    for (std::int32_t j = 0; j < 3; ++j) for (std::int32_t i = 0; i < 3; ++i) sum += a[i] * b[j] * height_delta[index(c.i + i - 1, c.j + j - 1)];
    return sum * (1.0 / 64.0);
}
double TerrainMaps::flow_at(double x, double z) const noexcept { return bilinear(flow, x, z) * (1.0 / 12.0); }
double TerrainMaps::soil_at(double x, double z) const noexcept { return bilinear(soil, x, z) * (1.0 / 32.0); }
double TerrainMaps::curvature_at(double x, double z) const noexcept { return bilinear(curvature, x, z) * (1.0 / 1024.0); }
} // namespace sage2::world
