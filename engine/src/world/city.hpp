// SPDX-License-Identifier: Apache-2.0
// The city, planned once per world: a citadel on the summit, a town in rows along the terraces inside
// its wall, and what fills the gaps. The plan fixes where things stand; their heights are taken from the
// ground when a node is cooked, so an artist's edit moves a house up or down but never along the street.
#pragma once
#include "world_types.hpp"
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace sage2::world {
class Generator;
struct Override;

struct CityPiece {
    enum Footing : std::uint32_t {
        Floor,     // its floor on the highest ground under it
        Tower,     // a pagoda on a podium of its own: `storeys` high, `sx` wide
        Retaining, // holds the terrace above: top at the upper ground, between two ends
        Curtain,   // city wall: rises above the highest ground, reaches below the lowest
        Stair,     // from the lower terrace to the upper one
        Gate,      // across the road
        Lamp, Tree // on the ground
    } footing{};
    std::uint32_t mesh{};    // PropMesh; for a tree its FoliageSpecies
    double x{}, z{}, yaw{};  // the front looks along (sin yaw, cos yaw)
    double hx{}, hz{};       // half the footprint, along the front and into the depth
    double sx{1}, sy{1}, sz{1};
    double height{};         // of a tree, m; of a gate's road
    std::uint32_t storeys{}, palette{}, seed{};
};
// Where a piece ends up on a given ground.
struct CitySite {
    WorldPos p{};
    double pitch{}, sy{1};
    double low{}, high{};    // ground under the footprint
    bool built{};            // the ground carries it as it is
};

class CityPlan {
public:
    static constexpr double kReach = 1000.0;  // of everything, from the middle of the city
    static constexpr double kTerraces = 800.0; // of the terraces: ground that needs a fine mesh even from afar
    static constexpr double kLargest = 24.0;  // no footprint reaches further from its middle
    CityPlan() = default;
    explicit CityPlan(const Generator& g);
    [[nodiscard]] std::span<const CityPiece> pieces() const noexcept { return pieces_; }
    // Pieces whose middle has x in [from, to).
    [[nodiscard]] std::span<const CityPiece> between(double from, double to) const noexcept;
    // Is (x, z) within `margin` of a footprint?
    [[nodiscard]] bool covers(double x, double z, double margin) const noexcept;
    [[nodiscard]] static bool covers(const CityPiece& p, double x, double z, double margin) noexcept;
    // How deep a piece's walls go below its floor.
    [[nodiscard]] static double skirt(std::uint32_t mesh) noexcept;
    [[nodiscard]] static CitySite settle(const CityPiece& p, const Generator& g, const std::vector<Override>& overrides);
private:
    std::vector<CityPiece> pieces_; // sorted by x
};
} // namespace sage2::world
