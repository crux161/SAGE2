// SPDX-License-Identifier: Apache-2.0
// M8 deterministic world generator: hybrid 2.5D terrain + SDF volumes, five blended
// biomes, terrain-conforming splines, seeded PCG scatter and non-destructive
// artist overrides. Every result is a pure function of (seed, overrides, position).
#pragma once
#include "biome_graph.hpp"
#include "world_types.hpp"
#include "erosion.hpp"
#include "growth.hpp"
#include "city.hpp"
#include "../geom/spline.hpp"
#include "../render/cluster_dag.hpp"
#include <sage2/sage2_world_abi.h>
#include <array>
#include <memory>
#include <span>
#include <vector>

namespace sage2::world {

inline constexpr std::uint32_t kGeneratorVersion = 14;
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
    float river_distance{1e6f}; // from the edge of the nearest bed, negative in it; 1e6 outside every valley
    float water{-1e3f}, grain{}; // metres of a river's calm water that stand here, below 0 on dry ground; size of the stones it leaves (river_grain), 0 beyond its reach
    float soil{}, moisture{}, cover{}; // metres; 0..1; share of the ground a mature stand would cover
};

struct Override {
    std::uint64_t id{};
    Sage2WorldOverride desc{};
};
using OverrideSet = std::vector<Override>;

// Prop meshes known to both the generator (placement) and renderer (geometry).
enum PropMesh : std::uint32_t {
    // The lanterns' numbers are also in shaders/lighting_gbuffer.slang.
    kPropRoof, kPropPillar, kPropWall, kPropBridge, kPropLantern, kPropPier,
    kPropRockA, kPropRockB, kPropRockC, kPropPlatform, kPropFacade,
    kPropParapet, kPropGate, kPropShrine, kPropFinial,
    kPropSekisho, kPropIchirizuka, kPropDohyo, kPropJoyato, kPropIshigaki, kPropIshigakiCorner,
    kPropNurseLog, kPropSplitLog, kPropSnag, kPropErratic, kPropShelf, kPropScree,
    kPropKeep, kPropWaterTower, kPropMarket, kPropHoistDepot, kPropShopfront, kPropGranary, kPropRowHouse, kPropTenement, kPropCourtyard,
    kPropSlopeHouse, kPropDuplex, kPropStiltHouse, kPropCurtain, kPropBastion, kPropSpireTower, kPropPalace, kPropGrandStair, kPropCityGate, kPropTerraceWall,
    kPropRockTidal, kPropRockSlab, kPropRockTor, kPropRockCut, kPropRockColumn,
    kPropRiverBoulder, kPropRiverBlock, kPropRiverCobbles, kPropRiverShingle, kPropDriftwood, kPropDriftPile, kPropRoots,
    kPropMeshCount // count is also in shaders/world_geometry.slang
};
// Things to walk over: they stop nobody, hold back no water and cast no light around.
[[nodiscard]] constexpr bool lies_flat(std::uint32_t mesh) noexcept { return mesh == kPropRiverCobbles || mesh == kPropRiverShingle || mesh == kPropRoots; }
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
// Memory the renderer can copy from directly, lent to workers so pages are decoded in place.
// Both calls are thread-safe and never block on the GPU.
class PageArena {
public:
    [[nodiscard]] virtual std::uint32_t* acquire(std::uint32_t pages) noexcept = 0; // contiguous; null when full
    virtual void release(std::uint32_t* words, std::uint32_t pages) noexcept = 0;
protected:
    ~PageArena() = default;
};
class StagedPages {
public:
    StagedPages() = default;
    StagedPages(const std::shared_ptr<PageArena>& arena, std::uint32_t pages) {
        if (arena && pages) words_ = arena->acquire(pages);
        if (words_) { arena_ = arena; pages_ = pages; }
    }
    StagedPages(StagedPages&& o) noexcept { swap(o); }
    StagedPages& operator=(StagedPages&& o) noexcept { StagedPages old{std::move(*this)}; swap(o); return *this; }
    ~StagedPages() { if (words_) arena_->release(words_, pages_); }
    [[nodiscard]] explicit operator bool() const noexcept { return words_ != nullptr; }
    [[nodiscard]] std::uint32_t* words() const noexcept { return words_; }
    [[nodiscard]] std::uint32_t pages() const noexcept { return pages_; }
private:
    void swap(StagedPages& o) noexcept { std::swap(arena_, o.arena_); std::swap(words_, o.words_); std::swap(pages_, o.pages_); }
    std::shared_ptr<PageArena> arena_;
    std::uint32_t* words_{};
    std::uint32_t pages_{};
};

struct NodeData {
    WorldPos origin{};
    std::vector<render::GpuClusterDesc> clusters; // page_id = local page index
    std::vector<std::uint32_t> pages;             // N * 16384 words, unless they are staged
    StagedPages staged;                           // the same words in the renderer's staging memory
    std::vector<PropInstance> props;
    std::vector<FoliagePoint> foliage;
    std::vector<float> heights;                   // 64x64, level-0 terrain only
    std::uint32_t triangles{};
    [[nodiscard]] std::uint32_t page_count() const noexcept { return staged ? staged.pages() : static_cast<std::uint32_t>(pages.size() / render::kClusterPageWords); }
    [[nodiscard]] const std::uint32_t* page_words() const noexcept { return staged ? staged.words() : pages.data(); }
    // Moves heap pages into the arena, or staged ones back to the heap.
    void stage(const std::shared_ptr<PageArena>& arena) {
        StagedPages to{arena, page_count()};
        if (!to || staged) return;
        std::copy(pages.begin(), pages.end(), to.words());
        staged = std::move(to); pages = {};
    }
    void unstage() { if (staged) { pages.assign(staged.words(), staged.words() + std::size_t{staged.pages()} * render::kClusterPageWords); staged = {}; } }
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

class RiverFlow;
class Generator {
public:
    // Without maps this is the bare landform that erosion starts from; the world is Generator{seed, maps}.
    explicit Generator(std::uint64_t seed, std::shared_ptr<const TerrainMaps> maps = {}, std::shared_ptr<const BiomeGraph> biomes = {}); // no biomes: the standard ones
    [[nodiscard]] const BiomeGraph& biomes() const noexcept { return *biomes_; }
    [[nodiscard]] ErosionInput erosion_input(core::JobSystem* jobs) const;
    [[nodiscard]] const std::shared_ptr<const TerrainMaps>& maps() const noexcept { return maps_; }
    // How far beyond its edge a node looks at the ground: an edit within this distance can change it.
    [[nodiscard]] static double outlook(const NodeDesc& node) noexcept;
    [[nodiscard]] const RiverNet& rivers() const noexcept { return *rivers_; }
    [[nodiscard]] const RiverFlow& water() const noexcept { return *water_; } // what runs in them; empty without maps
    [[nodiscard]] double landform(double x, double z) const noexcept; // height before erosion, road and edits
    [[nodiscard]] std::vector<GrowthSite> growth_sites(std::int32_t tx, std::int32_t tz, const OverrideSet& overrides) const; // what the ground offers a growth tile
    [[nodiscard]] std::uint64_t seed() const noexcept { return seed_; }
    [[nodiscard]] SurfacePoint sample(double x, double z, const OverrideSet& overrides) const;
    [[nodiscard]] double height(double x, double z, const OverrideSet& overrides) const;
    // The same for many points, several times faster: out[i] belongs to (x[i], z[i]).
    void sample_batch(std::span<const double> x, std::span<const double> z, const OverrideSet& overrides, std::span<SurfacePoint> out) const;
    void height_batch(std::span<const double> x, std::span<const double> z, const OverrideSet& overrides, std::span<double> out) const;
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
    [[nodiscard]] const CityPlan& city() const noexcept { return *city_; } // empty without maps
    [[nodiscard]] std::uint32_t noise_seed() const noexcept { return s_; }
    [[nodiscard]] double road_distance(double x, double z) const noexcept { return road(x, z).distance; }
    [[nodiscard]] bool on_bridge(std::size_t point) const noexcept { return route_bridge_[point] > 0.02f; }
    [[nodiscard]] WorldPos beside(std::size_t point, double offset) const noexcept; // metres to the right of a point of route(), at the road's height
    [[nodiscard]] bool kept_clear(double x, double z) const noexcept; // for something at the roadside
    // Point on the traversal route at world x (y = road surface).
    [[nodiscard]] WorldPos route_point(double x) const noexcept;

private:
    static constexpr std::size_t kLanes = BiomeProgram::kLanes;
    using Lane = BiomeProgram::Lane;
    using Weights = std::array<Lane, kBiomes>; // rounded to float
    [[nodiscard]] Weights weights(const Lane& x, const Lane& z, std::size_t n) const noexcept;
    [[nodiscard]] Lane natural_heights(const Lane& x, const Lane& z, const Weights& w, std::size_t n, Lane* river = nullptr) const noexcept; // river: metres from the nearest bed
    [[nodiscard]] double ground(double x, double z) const noexcept; // landform and erosion
    struct RoadHit { double distance{1e9}, height{}, bridge{}; };
    [[nodiscard]] RoadHit road(double x, double z) const noexcept;
    [[nodiscard]] Lane finished_heights(const Lane& x, const Lane& z, const Weights& w, const OverrideSet& overrides, std::size_t n, Lane* roads) const noexcept; // roads: distance, bridge, distance to a river
    static void place(Lane* in, std::size_t i, double x, double z, const SurfacePoint& p, double slope, double light) noexcept;
    [[nodiscard]] double chance(BiomeGraph::ScatterOut what, double x, double z, const SurfacePoint& p) const noexcept;
    void cook_terrain(const NodeDesc&, const OverrideSet&, NodeData&) const;
    void cook_volume(const NodeDesc&, NodeData&) const;
    void scatter(const NodeDesc&, const OverrideSet&, NodeData&) const;
    std::uint64_t seed_{};
    std::uint32_t s_{};
    std::shared_ptr<const TerrainMaps> maps_;
    std::shared_ptr<const BiomeGraph> biomes_;
    std::shared_ptr<const RiverNet> rivers_;
    std::shared_ptr<const RiverFlow> water_;
    geom::BakedSpline route_;
    std::vector<float> route_bridge_; // per baked point: 1 where the deck leaves the ground
    std::vector<Island> islands_;
    std::vector<RoadFeature> features_; // sorted by x
    void place_road_features();
    std::shared_ptr<const CityPlan> city_;
};

// The finished world of a seed: erodes its landform, which takes seconds without workers.
[[nodiscard]] Generator make_generator(std::uint64_t seed, core::JobSystem* jobs, std::shared_ptr<const BiomeGraph> biomes = {});
[[nodiscard]] std::vector<render::GpuTriangle> make_prop_mesh(PropMesh mesh);
} // namespace sage2::world
