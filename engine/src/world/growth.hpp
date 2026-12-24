// SPDX-License-Identifier: Apache-2.0
// Cook-time forest growth: four strata of plants compete for light and water over forty years.
#pragma once
#include "flora.hpp"
#include "world_types.hpp"
#include <cstdint>
#include <span>
#include <vector>

namespace sage2::world {

inline constexpr double kGrowthTile = 128.0;  // the simulated unit, aligned with level-0 cells
inline constexpr double kGrowthApron = 12.0;  // simulated around a tile so that neighbours agree closely
inline constexpr double kGrowthLattice = 4.0; // spacing of GrowthSite samples
inline constexpr std::uint32_t kGrowthSide = 39; // samples per side: 152 m / 4 m + 1

// What the ground offers. Everything is final: roads, edits and foliage masks are already in it.
struct GrowthSite {
    float height{};     // metres
    float slope{};      // rise over run
    float soil{};       // metres
    float moisture{};   // 0..1, ground_moisture()
    float cover{};      // 0..1, stand_cover() after masks: 0 grows nothing, 1 a closed forest
    float snow{};       // 0..1
    float wind{};       // 0..1: exposure on the coast and on crests; stunts trees and leans them inland (-z)
    float wood[5]{};    // affinity 0..1 per canopy guild: pine, broadleaf, cedar, then maple and shrub
};

struct Plant {
    double x{}, z{};        // world
    FoliageSpecies species{};
    float height{};         // metres
    PlantTraits traits{};
    std::uint32_t hash{};
};

struct GrownTile {
    std::vector<Plant> plants;  // roots inside the tile, sorted by (stratum, lattice row, lattice column)
    // Light that reaches the ground, 0..1, every 2 m over the tile, 65 x 65 samples; x runs fastest.
    std::vector<float> light;
    double x0{}, z0{};
    [[nodiscard]] float light_at(double x, double z) const noexcept; // bilinear, clamped to the tile
};

// sites: kGrowthSide^2 samples starting at (tx * 128 - 12, tz * 128 - 12), x fastest. Pure and thread-safe.
// The same seed, tile and sites give the same plants; a tile never looks at its neighbours' results.
[[nodiscard]] GrownTile grow_tile(std::uint32_t seed, std::int32_t tx, std::int32_t tz, std::span<const GrowthSite> sites);
} // namespace sage2::world
