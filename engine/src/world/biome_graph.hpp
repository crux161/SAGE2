// SPDX-License-Identifier: Apache-2.0
// Biomes as data: a text file of expressions for borders, landform, weathering, ground cover, growth,
// scatter and sky, compiled once into flat register programs. docs/BIOMES.md describes the language.
#pragma once
#include "world_types.hpp"
#include "river.hpp"
#include <sage2/sage2_world_abi.h>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sage2::world {
inline constexpr std::size_t kBiomeTextMax = 256u << 10;
// Rocks that a biome's boulders and stones are picked from, as biome files name them.
enum class Rock : std::uint8_t { Strata, Boulder, Shard, Tidal, Slab, Tor, Cut, Column };
inline constexpr const char* kRockNames[] = {"strata", "boulder", "shard", "tidal", "slab", "tor", "cut", "column"};
inline constexpr const char* kBiomeNames[SAGE2_BIOME_COUNT] = {"coast", "forest", "mountain", "city", "islands"};

// Per-biome sky and grade, blended by the camera's smoothed biome weights.
struct BiomeLook {
    float sun_elevation, sun_azimuth, sun_intensity, rayleigh, mie, aerial, exposure_ev;
    float gain[3], lift[3], saturation, contrast;
    float fog_density, fog_base, fog_falloff; // extinction per metre at and below fog_base (absolute y, m), 1/e height above it (m)
};

// Straight-line code over up to kLanes points at a time. Operands are inputs, constants or work
// registers, in that numbering; the only jump skips a select() branch that none of the points needs.
class BiomeProgram {
public:
    static constexpr std::size_t kLanes = 16, kWork = 128; // points per run; work registers
    using Lane = std::array<double, kLanes>;
    void run(const Lane* in, Lane* out, std::size_t points, std::uint32_t seed) const noexcept;
    [[nodiscard]] std::size_t operations() const noexcept { return ops_.size(); }
private:
    friend class BiomeCompiler;
    struct Op { std::uint16_t code{}, to{}, a{}, b{}, c{}; std::uint32_t salt{}; };
    std::uint32_t inputs_{};
    std::vector<Lane> constants_;
    std::vector<Op> ops_;
    std::vector<std::uint16_t> outputs_;
};

struct BiomeGraph {
    // What every program reads and writes, in the order of the lanes passed to run().
    enum BorderIn { BX, BZ, kBorderIn };
    enum LandIn { LX, LZ, LHeight, LCoast, LForest, LMountain, LCity, LIslands, kLandIn };
    enum SurfaceIn { SX, SZ, SHeight, SCoast, SForest, SMountain, SCity, SIslands, SFlow, SSoil, SCurvature, SRoad, SBridge, SRiver, SWater, SGrain, SMapped, kSurfaceIn };
    enum SurfaceOut { OSand, OGrass, OLitter, ORock, OSnow, OPaved, ODirt, OWet, ONeedles, OMoss, OMud, OScree, OMoisture, OCover, kSurfaceOut }; // the splat channels in order, then two more
    enum PlaceIn { PX, PZ, PHeight, PCoast, PForest, PMountain, PCity, PIslands, PSand, PGrass, PLitter, PRock, PSnow, PPaved, PDirt, PWet, PNeedles, PMoss, PMud, PScree,
                   PSoil, PMoisture, PCover, PRoad, PRiver, PWater, PGrain, PSlope, PLight, kPlaceIn };
    enum GrowthOut { GWind, GPine, GBroadleaf, GCedar, GMaple, GShrub, kGrowthOut };
    enum ScatterOut { CBoulders, CLogs, CStones, CTussocks, CDryness, kScatterOut };

    // Null with "line N: what is wrong" in `error` when the text does not describe five biomes.
    [[nodiscard]] static std::shared_ptr<const BiomeGraph> parse(std::string_view text, std::string& error);
    [[nodiscard]] static const std::shared_ptr<const BiomeGraph>& standard();

    std::string text;
    std::array<double, SAGE2_BIOME_COUNT - 1> border{}, blend{}; // where the next biome takes over, and half the width of the change
    std::array<BiomeLook, SAGE2_BIOME_COUNT> look{};
    std::array<std::vector<Rock>, SAGE2_BIOME_COUNT> rocks;    // never empty; a name given twice is picked twice as often
    std::vector<RiverDesc> rivers;                             // in the order of the file
    BiomeProgram along;                                        // position along the route, before the borders
    std::array<BiomeProgram, SAGE2_BIOME_COUNT> height;        // each biome's own landform
    std::array<BiomeProgram, SAGE2_BIOME_COUNT> grade;         // colours after tone mapping, where graded
    std::array<bool, SAGE2_BIOME_COUNT> graded{};
    BiomeProgram land;                                         // the blended landform's last word
    BiomeProgram city;                                         // from x and z: how many terraces up the city hill
    BiomeProgram weathering;                                   // erosion strength and fertility
    BiomeProgram surface, growth;
    std::array<BiomeProgram, kScatterOut> scatter;             // one for each output: nobody asks for two at the same place
};
[[nodiscard]] BiomeLook blend_look(const std::array<float, SAGE2_BIOME_COUNT>& weights, const BiomeGraph& graph = *BiomeGraph::standard()) noexcept;
// Appends the biome's grade as a cube for the present pass (render/color_lut.hpp); without one, colours stay as they are.
void append_grade(std::vector<std::uint64_t>& out, const BiomeGraph& graph, std::uint32_t biome);
} // namespace sage2::world
