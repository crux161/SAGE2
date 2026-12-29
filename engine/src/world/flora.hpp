// SPDX-License-Identifier: Apache-2.0
// Plants: species, the packed streamed instance and their procedural meshes.
#pragma once
#include "../render/cluster_dag.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sage2::world {

// The order is also in shaders/world_common.slangh (foliage_albedo) and world_geometry.slang.
enum FoliageSpecies : std::uint32_t {
    kFoliagePine, kFoliageBroadleaf, kFoliageSnowPine, kFoliageGrass, kFoliageCedar, kFoliageMaple, kFoliageShrub, kFoliageFern, kFoliageReed, kFoliagePondweed, kFoliageSpeciesCount
};
enum class Stratum : std::uint32_t { Canopy, SubCanopy, Shrub, Ground };

// Size of each species' mesh at scale 1, in metres. Placement works in metres; make_tree_mesh() must match.
struct SpeciesForm { float height, crown_radius; Stratum stratum; };
inline constexpr std::array<SpeciesForm, kFoliageSpeciesCount> kSpeciesForm{{
    {9.0f, 2.3f, Stratum::Canopy},     // pine: ridges, thin soil, coast
    {12.0f, 5.0f, Stratum::Canopy},    // broadleaf: zelkova, forks into a vase
    {9.0f, 2.3f, Stratum::Canopy},     // the same pine under snow
    {0.7f, 0.7f, Stratum::Ground},     // grass tussock
    {20.0f, 3.4f, Stratum::Canopy},    // cedar: tall, bare lower bole, deep moist soil
    {6.0f, 3.2f, Stratum::SubCanopy},  // maple: layered, leans into openings
    {1.3f, 0.9f, Stratum::Shrub},      // evergreen shrub
    {0.6f, 0.7f, Stratum::Ground},     // sword fern
    {1.9f, 0.54f, Stratum::Shrub},     // reeds: a tuft on the edge of slow water
    {0.5f, 1.05f, Stratum::Ground}}};  // pondweed: ribbons that stream along +x, the way the water goes (shaders/world_geometry.slang)

// 16 bytes, relative to the owning node's origin; nodes with plants are at most 1024 m wide.
struct FoliagePoint {
    std::uint16_t x{}, z{};   // 1/64 m
    float y{};
    std::uint32_t packed{};   // species(4) | yaw(10) | tint(8) | scale(10, 0..4)
    std::uint32_t traits{};   // age(8) | stress(8) | lean x(8) | lean z(8); lean is a signed shear, +-kMaxLean
};
static_assert(sizeof(FoliagePoint) == 16);
inline constexpr float kMaxLean = 0.35f; // sideways metres per metre of height

struct PlantTraits { float age{0.5f}, stress{}, lean_x{}, lean_z{}; }; // age and stress 0..1
[[nodiscard]] inline FoliagePoint pack_plant(FoliageSpecies species, double x, double y, double z, double height_m, std::uint32_t hash, const PlantTraits& t) noexcept {
    const auto u8 = [](float v) { return static_cast<std::uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    const auto s8 = [&](float v) { return u8(v / kMaxLean * 0.5f + 0.5f); };
    const auto pos = [](double v) { return static_cast<std::uint16_t>(std::clamp(std::floor(v * 64.0 + 0.5), 0.0, 65535.0)); };
    const double scale = std::clamp(height_m / double{kSpeciesForm[species].height} / 4.0, 0.0, 1.0);
    return {pos(x), pos(z), static_cast<float>(y),
            static_cast<std::uint32_t>(species) | ((hash & 1023u) << 4) | (((hash >> 10) & 255u) << 14) | (static_cast<std::uint32_t>(scale * 1023.0 + 0.5) << 22),
            u8(t.age) | (u8(t.stress) << 8) | (s8(t.lean_x) << 16) | (s8(t.lean_z) << 24)};
}
[[nodiscard]] inline float foliage_x(const FoliagePoint& f) noexcept { return static_cast<float>(f.x) * (1.0f / 64.0f); }
[[nodiscard]] inline float foliage_z(const FoliagePoint& f) noexcept { return static_cast<float>(f.z) * (1.0f / 64.0f); }
[[nodiscard]] inline FoliageSpecies foliage_species(const FoliagePoint& f) noexcept { return static_cast<FoliageSpecies>(f.packed & 15u); }
[[nodiscard]] inline float foliage_scale(const FoliagePoint& f) noexcept { return static_cast<float>(f.packed >> 22) * (4.0f / 1023.0f); }

// v encodes the material: v < 0 bark, 0..1 leaf with a height gradient; u is the leaf's shade.
[[nodiscard]] std::vector<render::GpuTriangle> make_tree_mesh(FoliageSpecies species);
// Roots that hang out of a bank: from the origin along +x, 2 m long, half in the ground. uv as the sculpted props have it: bark.
[[nodiscard]] std::vector<render::GpuTriangle> make_root_mesh();
} // namespace sage2::world
