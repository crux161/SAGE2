// SPDX-License-Identifier: Apache-2.0
// M8 deterministic world generator: hybrid 2.5D terrain + SDF volumes, five blended
// biomes, terrain-conforming splines, seeded PCG scatter and non-destructive
// artist overrides. Every result is a pure function of (seed, overrides, position).
#pragma once
#include "world_types.hpp"
#include "erosion.hpp"
#include "growth.hpp"
#include "../geom/spline.hpp"
#include "../render/cluster_dag.hpp"
#include <sage2/sage2_world_abi.h>
#include <array>
#include <memory>
#include <span>
#include <vector>

namespace sage2::world {

inline constexpr std::uint32_t kGeneratorVersion = 8;
inline constexpr std::uint32_t kBiomes = SAGE2_BIOME_COUNT;
inline constexpr double kWorldMinX = -2048.0, kWorldMaxX = 12288.0, kWorldMinZ = -4096.0, kWorldMaxZ = 4096.0;
inline constexpr double kSeaLevel = 0.0;

// Splat channels, also the byte order in the GPU surface clipmap.
enum SurfaceChannel : std::uint32_t { kSand, kGrass, kForestFloor, kRock, kSnow, kPaved, kDirt, kWet, kNeedles, kMoss, kMud, kScree, kSurfaceChannels };

struct SurfacePoint {
    double height{};
    std::array<float, kBiomes> biome{};
    std::array<float, kSurfaceChannels> splat{};
    float road_distance{1e6f};
    float soil{}, moisture{}, cover{}; // metres; 0..1; share of the ground a mature stand would cover
};

struct Override {
    std::uint64_t id{};
    Sage2WorldOverride desc{};
};
using OverrideSet = std::vector<Override>;

// Prop meshes known to both the generator (placement) and renderer (geometry).
enum PropMesh : std::uint32_t {
    kPropRoof, kPropPillar, kPropWall, kPropBridge, kPropLantern, kPropPier,
    kPropRockA, kPropRockB, kPropRockC, kPropPlatform, kPropFacade,
    kPropParapet, kPropGate, kPropShrine, kPropFinial,
    kPropSekisho, kPropIchirizuka, kPropDohyo, kPropJoyato, kPropIshigaki, kPropIshigakiCorner,
    kPropNurseLog, kPropSplitLog, kPropSnag, kPropErratic, kPropShelf, kPropScree, kPropMeshCount // count is also in shaders/world_geometry.slang
};
// 48 bytes, position relative to the owning node's origin.
struct PropInstance {
    float px{}, py{}, pz{}, yaw{};
    float sx{1}, sy{1}, sz{1}, pitch{};
    std::uint32_t mesh{};
    std::uint32_t palette{};
    std::uint32_t style{};
    std::uint32_t seed{};
};
static_assert(sizeof(PropInstance) == 48);

// Everything one streamed node owns once resident.
struct NodeData {
    WorldPos origin{};
    std::vector<render::GpuClusterDesc> clusters; // page_id = local page index
    std::vector<std::uint32_t> pages;             // N * 16384 words
    std::vector<PropInstance> props;
    std::vector<FoliagePoint> foliage;
    std::vector<float> heights;                   // 64x64, level-0 terrain only
    std::uint32_t triangles{};
    [[nodiscard]] std::uint32_t page_count() const noexcept { return static_cast<std::uint32_t>(pages.size() / render::kClusterPageWords); }
};

struct NodeDesc {
    NodeKey key{};
    WorldAabb bounds{};
    WorldPos origin{};
    std::uint32_t parent{UINT32_MAX};
    std::uint32_t first_child{}, child_count{};
    std::uint32_t island{UINT32_MAX};
};

// Something beside or across the road, placed once per world so that every node agrees on it.
struct RoadFeature {
    enum Kind : std::uint32_t { Milestone, Shrine, Checkpoint, Bridgehead } kind{}; // a milestone is a pair of mounds
    std::uint32_t point{};  // index into route()
    double side{1.0};       // shrines: +1 right of the direction of travel, -1 left
    double x{}, z{}, clear_m{}; // no trees or boulders within clear_m of (x, z)
};

struct Island {
    WorldPos center{};
    double radius{}, thickness{};
    std::uint32_t seed{};
    std::uint32_t kind{}; // 0 floating island, 1 sea arch, 2 cliff overhang
};

class Generator {
public:
    // Without maps this is the bare landform that erosion starts from; the world is Generator{seed, maps}.
    explicit Generator(std::uint64_t seed, std::shared_ptr<const TerrainMaps> maps = {});
    [[nodiscard]] ErosionInput erosion_input(core::JobSystem* jobs) const;
    [[nodiscard]] const std::shared_ptr<const TerrainMaps>& maps() const noexcept { return maps_; }
    // How far beyond its edge a node looks at the ground: an edit within this distance can change it.
    [[nodiscard]] static double outlook(const NodeDesc& node) noexcept;
    [[nodiscard]] double landform(double x, double z) const noexcept; // height before erosion, road and edits
    [[nodiscard]] std::vector<GrowthSite> growth_sites(std::int32_t tx, std::int32_t tz, const OverrideSet& overrides) const; // what the ground offers a growth tile
    [[nodiscard]] std::uint64_t seed() const noexcept { return seed_; }
    [[nodiscard]] SurfacePoint sample(double x, double z, const OverrideSet& overrides) const;
    [[nodiscard]] double height(double x, double z, const OverrideSet& overrides) const;
    [[nodiscard]] std::array<float, kBiomes> biome_weights(double x, double z) const noexcept;
    [[nodiscard]] double volume_sdf(const Island& island, WorldPos p) const noexcept;
    // Standing height including floating-island tops; `below` limits the search ceiling.
    [[nodiscard]] double standing_height(double x, double z, double below, const OverrideSet& overrides) const;
    [[nodiscard]] std::span<const Island> islands() const noexcept { return islands_; }
    // Volume cells are kept when they may hold surface; cook_world drops those that cook empty.
    [[nodiscard]] std::vector<NodeDesc> build_tree() const;
    [[nodiscard]] NodeData cook(const NodeDesc& node, const OverrideSet& overrides) const;
    [[nodiscard]] const geom::BakedSpline& route() const noexcept { return route_; }
    [[nodiscard]] std::span<const RoadFeature> road_features() const noexcept { return features_; }
    // Point on the traversal route at world x (y = road surface).
    [[nodiscard]] WorldPos route_point(double x) const noexcept;

private:
    [[nodiscard]] double natural_height(double x, double z, const std::array<float, kBiomes>& w) const noexcept;
    [[nodiscard]] double ground(double x, double z) const noexcept; // landform and erosion
    [[nodiscard]] double fertility(const std::array<float, kBiomes>& w, double height) const noexcept;
    struct Terrace { double base{}, step{}; };
    [[nodiscard]] Terrace terrace(double x, double z) const noexcept;
    struct RoadHit { double distance{1e9}, height{}, bridge{}; };
    [[nodiscard]] RoadHit road(double x, double z) const noexcept;
    [[nodiscard]] double needle_stand(double x, double z, double moisture, double height) const noexcept;
    void cook_terrain(const NodeDesc&, const OverrideSet&, NodeData&) const;
    void cook_volume(const NodeDesc&, NodeData&) const;
    void scatter(const NodeDesc&, const OverrideSet&, NodeData&) const;
    std::uint64_t seed_{};
    std::uint32_t s_{};
    std::shared_ptr<const TerrainMaps> maps_;
    geom::BakedSpline route_;
    std::vector<float> route_bridge_; // per baked point: 1 where the deck leaves the ground
    std::vector<Island> islands_;
    std::vector<RoadFeature> features_; // sorted by x
    void place_road_features();
    [[nodiscard]] WorldPos beside(std::size_t point, double offset) const noexcept;
    [[nodiscard]] bool kept_clear(double x, double z) const noexcept;
};

// The finished world of a seed: erodes its landform, which takes seconds without workers.
[[nodiscard]] Generator make_generator(std::uint64_t seed, core::JobSystem* jobs);
[[nodiscard]] std::vector<render::GpuTriangle> make_prop_mesh(PropMesh mesh);
} // namespace sage2::world
