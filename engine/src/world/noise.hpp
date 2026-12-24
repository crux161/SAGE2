// SPDX-License-Identifier: Apache-2.0
// Noise and curves shared by the generator and biome graphs. Include it only from files that are
// built without fused operations (engine/CMakeLists.txt), so every processor grows the same world.
#pragma once
#include "world_types.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sage2::world::noise {
inline double unit(std::uint32_t h) noexcept { return static_cast<double>(h) * (1.0 / 4294967296.0); }
inline double smooth(double a, double b, double x) noexcept {
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}
inline double lerp(double a, double b, double t) noexcept { return a + (b - a) * t; }
inline double fade(double t) noexcept { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }

// Gradient noise, roughly [-1, 1]. Lattice cells are integers, fractions double.
inline double noise2(double x, double z, std::uint32_t seed) noexcept {
    const double fx = std::floor(x), fz = std::floor(z);
    const auto ix = static_cast<std::int32_t>(fx), iz = static_cast<std::int32_t>(fz);
    const double tx = x - fx, tz = z - fz;
    auto g = [&](std::int32_t ox, std::int32_t oz) {
        const std::uint32_t h = hash_cell(seed, ix + ox, 0, iz + oz) & 7u;
        const double a = tx - ox, b = tz - oz;
        constexpr double d = 0.70710678;
        switch (h) {
        case 0: return a; case 1: return -a; case 2: return b; case 3: return -b;
        case 4: return (a + b) * d; case 5: return (a - b) * d; case 6: return (b - a) * d; default: return (-a - b) * d;
        }
    };
    const double u = fade(tx), v = fade(tz);
    return 1.5 * lerp(lerp(g(0, 0), g(1, 0), u), lerp(g(0, 1), g(1, 1), u), v);
}
inline double noise3(double x, double y, double z, std::uint32_t seed) noexcept {
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const auto ix = static_cast<std::int32_t>(fx), iy = static_cast<std::int32_t>(fy), iz = static_cast<std::int32_t>(fz);
    const double u = fade(x - fx), v = fade(y - fy), w = fade(z - fz);
    auto h = [&](int a, int b, int c) { return unit(hash_cell(seed, ix + a, iy + b, iz + c)) * 2.0 - 1.0; };
    return lerp(lerp(lerp(h(0,0,0), h(1,0,0), u), lerp(h(0,1,0), h(1,1,0), u), v),
                lerp(lerp(h(0,0,1), h(1,0,1), u), lerp(h(0,1,1), h(1,1,1), u), v), w);
}
inline double fbm(double x, double z, int octaves, std::uint32_t seed) noexcept {
    double sum = 0, amp = 0.5;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * noise2(x, z, seed + static_cast<std::uint32_t>(i) * 101u);
        const double nx = 1.6 * x + 1.2 * z; // rotate octaves, lacunarity 2
        z = -1.2 * x + 1.6 * z; x = nx; amp *= 0.5;
    }
    return sum;
}
inline double ridged(double x, double z, int octaves, std::uint32_t seed) noexcept {
    double sum = 0, amp = 0.55, prev = 1;
    for (int i = 0; i < octaves; ++i) {
        double r = 1.0 - std::abs(noise2(x, z, seed + static_cast<std::uint32_t>(i) * 131u));
        r *= r;
        sum += r * amp * prev; prev = std::min(1.0, r * 1.4);
        const double nx = 1.6 * x + 1.2 * z;
        z = -1.2 * x + 1.6 * z; x = nx; amp *= 0.5;
    }
    return sum;
}
inline constexpr double kCityX = 7750.0, kCityZ = -170.0; // the middle of the city
// The road follows this line across every world.
inline double route_z(double x) noexcept { return 90.0 * std::sin(x * 0.00115) + 55.0 * std::sin(x * 0.0031 + 1.3); }
} // namespace sage2::world::noise
