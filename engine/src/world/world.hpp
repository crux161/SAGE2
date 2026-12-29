// SPDX-License-Identifier: Apache-2.0
// M8 streamed world: chunk file, multi-focus 3D partition, bounded residency,
// budgeted main-thread commits and the surface clipmap (runtime virtual texture).
#pragma once
#include "../render/color_lut.hpp"
#include "async_io.hpp"
#include "generator.hpp"
#include "ocean.hpp"
#include "river_flow.hpp"
#include "../core/jobs.hpp"
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>

namespace sage2::world {

[[nodiscard]] Result<Sage2WorldCookResult> cook_world(const std::string& path, const Sage2WorldCookDesc& desc, core::JobSystem* jobs);
[[nodiscard]] Sage2WorldSettings default_world_settings() noexcept;
[[nodiscard]] bool valid_world_settings(const Sage2WorldSettings& s) noexcept;
[[nodiscard]] bool valid_override(const Sage2WorldOverride& o) noexcept;

// GPU-side owner of node geometry. Called on the engine thread only.
class NodeSink {
public:
    // On success the sink has taken the pages out of `data`; on failure it has touched nothing.
    virtual bool commit_node(std::uint32_t node, NodeData& data) = 0;
    virtual void release_node(std::uint32_t node) = 0;
    // Where workers should decode pages for this sink, if anywhere in particular.
    [[nodiscard]] virtual std::shared_ptr<PageArena> arena() { return nullptr; }
    // Fill level 0..1 of the scarcest pool besides pages, so detail is not raised into a refusal.
    [[nodiscard]] virtual float usage() const { return 0.0f; }
protected:
    ~NodeSink() = default;
};

// Physics-side owner of streamed static colliders. build_* run on workers and must
// be thread-safe; add/remove run on the engine thread.
class ColliderSink {
public:
    using Shape = std::shared_ptr<const void>;
    [[nodiscard]] virtual Shape build_heights(std::span<const float> heights, std::uint32_t side, float size) const = 0;
    [[nodiscard]] virtual Shape build_mesh(std::span<const math::Vec3> triangle_soup) const = 0;
    // The solid props of one node as one shape; null when none of them can be stood on or hit.
    [[nodiscard]] virtual Shape build_props(std::span<const PropInstance> props) const = 0;
    [[nodiscard]] virtual std::uint64_t add(const Shape& shape, WorldPos origin) = 0;
    virtual void remove(std::uint64_t id) = 0;
protected:
    ~ColliderSink() = default;
};

// ---- Surface clipmap ---------------------------------------------------------
inline constexpr std::uint32_t kSurfaceLevels = 3, kSurfaceTiles = 8, kSurfaceTileTexels = 64;
inline constexpr double kSurfaceTexel[kSurfaceLevels] = {1.0, 4.0, 16.0};
struct SurfaceTexel { float height{}; std::uint32_t splat[3]{}; };
struct SurfaceTile {
    std::uint32_t level{};
    std::int32_t x{INT32_MIN}, z{INT32_MIN};
    std::uint64_t serial{}; // order of request; the newest tile of a slot wins
    std::vector<SurfaceTexel> texels;
};

struct DrawItem { std::uint32_t node{}; bool mesh{}; };

struct GroundHit { WorldPos position; math::Vec3 normal{}; float distance{}; };

class World {
public:
    // Whether the children of a node take its place in a view from there that needs only `share` of the picture's detail.
    [[nodiscard]] bool refined_from(std::uint32_t node, const WorldPos& eye, double share) const noexcept { return nodes_[node].bounds.distance(eye) < refine_distance(nodes_[node]) * share; }
    [[nodiscard]] static Result<std::unique_ptr<World>> open(const std::string& path, core::JobSystem* jobs, ColliderSink* physics, NodeSink* sink);
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    void update(WorldPos camera, float dt);
    void set_foci(std::span<const Sage2WorldPosition> foci);
    // Swaps the GPU owner (graphics created or destroyed while a world is open). Page data is
    // not kept once it is on the GPU, so resident nodes stream again for a new sink; their
    // colliders stay meanwhile. Waits for decodes that still write to the old owner's memory.
    void set_sink(NodeSink* sink);
    void set_settings(const Sage2WorldSettings& s) noexcept { settings_ = s; fit_ceiling_ = 1.0; ++draw_revision_; }
    [[nodiscard]] const Sage2WorldSettings& settings() const noexcept { return settings_; }
    [[nodiscard]] core::JobSystem* jobs() const noexcept { return jobs_; }
    // 0 when SAGE2_WORLD_MAX_OVERRIDES are already active.
    [[nodiscard]] std::uint64_t add_override(const Sage2WorldOverride& o);
    [[nodiscard]] bool remove_override(std::uint64_t id);
    [[nodiscard]] const OverrideSet& overrides() const noexcept { return *overrides_; }
    [[nodiscard]] bool ground_ready(WorldPos p) const noexcept;
    [[nodiscard]] Sage2WorldStats stats() const;
    void nodes_snapshot(std::vector<Sage2WorldNodeInfo>& out) const;
    [[nodiscard]] Sage2WorldSurfaceSample sample_surface(WorldPos p) const;
    // First crossing of the generated ground and its edits, resident or not. Direction must be unit length.
    [[nodiscard]] bool raycast_ground(WorldPos from, math::Vec3 direction, float max_distance, GroundHit& out) const;

    [[nodiscard]] const Generator& generator() const noexcept { return generator_; }
    [[nodiscard]] const ShoreMap& shore() const noexcept { return shore_; }
    [[nodiscard]] const RiverFlow& rivers() const noexcept { return generator_.water(); }
    [[nodiscard]] WorldPos render_origin() const noexcept { return origin_; }
    [[nodiscard]] std::span<const DrawItem> draw_list() const noexcept { return draw_; }
    [[nodiscard]] std::uint64_t draw_revision() const noexcept { return draw_revision_; }
    [[nodiscard]] const NodeData* resident(std::uint32_t node) const noexcept { return state_[node].phase == Phase::Resident ? state_[node].data.get() : nullptr; }
    [[nodiscard]] const NodeDesc& desc(std::uint32_t node) const noexcept { return nodes_[node]; }
    [[nodiscard]] std::uint32_t node_count() const noexcept { return static_cast<std::uint32_t>(nodes_.size()); }
    [[nodiscard]] std::vector<SurfaceTile> take_surface_tiles(std::uint32_t max);
    [[nodiscard]] const std::array<float, kBiomes>& camera_biome() const noexcept { return camera_biome_; }
    // Grades of all biomes, one cube after another. A cube set here replaces the biome file's own; null brings that back.
    void set_grade(std::uint32_t biome, const render::ColorLut* cube);
    [[nodiscard]] std::vector<std::uint64_t> grade_texels() const;
    [[nodiscard]] std::uint32_t grade_revision() const noexcept { return grade_revision_; }
    // Extra main-thread streaming work done by the renderer on this frame's behalf.
    void account_main_ns(std::uint64_t ns) noexcept { frame_ns_ += ns; }
    void set_draw_counters(std::uint32_t meshes, std::uint32_t impostors, std::uint32_t grass) noexcept { meshes_drawn_ = meshes; impostors_drawn_ = impostors; grass_drawn_ = grass; }
    void set_ground_counters(std::uint64_t composed, std::uint32_t resident, std::uint32_t waiting) noexcept { ground_composed_ = composed; ground_resident_ = resident; ground_waiting_ = waiting; }

private:
    enum class Phase : std::uint8_t { Unloaded, Loading, Resident };
    struct NodeState {
        Phase phase{Phase::Unloaded};
        bool drawn{}, stale{}, overridden{}, on_gpu{};
        std::uint32_t foci{}, ticket{}, pages{};
        std::uint8_t failures{};
        std::uint64_t last_wanted{}, deadline_ns{}, retry_frame{};
        std::unique_ptr<NodeData> data;
        std::uint64_t collider{}, prop_collider{};
    };
    struct Record { std::uint64_t offset{}; std::uint32_t stored{}, raw{}, first_chunk{}, chunks{}, pages{}, clusters{}, props{}, foliage{}, heights{}, triangles{}; };
    struct Chunk { std::uint32_t stored{}, checksum{}; };
    struct Load {
        World* world{};
        std::uint32_t node{}, ticket{};
        bool generate{}, wants_collider{}, ok{};
        std::shared_ptr<const OverrideSet> overrides;
        std::shared_ptr<PageArena> arena;
        std::unique_ptr<std::byte[]> stored; // not zeroed: the I/O thread takes the page faults
        std::unique_ptr<NodeData> data;
        ColliderSink::Shape shape, prop_shape;
    };
    struct SurfaceJob { World* world{}; SurfaceTile tile; std::uint32_t revision{}; std::shared_ptr<const OverrideSet> overrides; };

    World(const Generator& g, core::JobSystem* jobs, ColliderSink* physics, NodeSink* sink) : generator_{g}, jobs_{jobs}, physics_{physics}, sink_{sink} { if (sink) arena_ = sink->arena(); }
    [[nodiscard]] bool read_index(const std::string& path);
    [[nodiscard]] bool decode(Load& load) const;
    void run_load(std::unique_ptr<Load> load) noexcept;
    void want(std::uint32_t node, WorldPos focus, WorldPos velocity, std::uint32_t bit);
    [[nodiscard]] double refine_distance(const NodeDesc& n) const noexcept;
    void draw(std::uint32_t node, WorldPos camera, std::uint64_t& hash);
    void request(std::uint32_t node);
    bool commit(Load& load);
    void evict(std::uint32_t node);
    void retire(std::unique_ptr<NodeData> data);
    void update_surface(WorldPos camera);
    void invalidate(const Sage2WorldOverride& region);
    [[nodiscard]] static bool touches(const NodeDesc& n, const Sage2WorldOverride& o) noexcept;

    Generator generator_;
    ShoreMap shore_;   // both of the generated ground
    core::JobSystem* jobs_{};
    ColliderSink* physics_{};
    NodeSink* sink_{};
    std::shared_ptr<PageArena> arena_;
    Sage2WorldSettings settings_{default_world_settings()};
    std::vector<NodeDesc> nodes_;
    std::vector<Record> records_;
    std::vector<Chunk> chunks_;
    std::vector<NodeState> state_;
    std::vector<std::uint32_t> roots_, wanted_, volume_roots_, ground_cells_;
    std::vector<std::pair<double, double>> base_height_; // cooked bounds before RAISE/FLATTEN
    AsyncFile file_;

    std::mutex done_mutex_;
    std::vector<std::unique_ptr<Load>> done_;
    std::deque<std::unique_ptr<Load>> ready_;
    std::vector<SurfaceTile> surface_done_;
    std::atomic<std::uint32_t> jobs_in_flight_{0};
    std::uint32_t loads_in_flight_{0};

    std::array<SurfaceTile, kSurfaceLevels * kSurfaceTiles * kSurfaceTiles> surface_want_{};
    std::uint32_t surface_revision_{0}, surface_in_flight_{0};
    std::uint64_t surface_serial_{0};
    WorldPos surface_centre_{};

    std::shared_ptr<const OverrideSet> overrides_{std::make_shared<OverrideSet>()};
    std::uint64_t next_override_{1};
    std::vector<WorldPos> foci_, focus_velocity_;
    std::uint64_t foci_set_ns_{};
    WorldPos origin_{}, camera_{}, camera_velocity_{};
    bool has_camera_{};
    std::array<float, kBiomes> camera_biome_{1, 0, 0, 0, 0};
    std::array<std::unique_ptr<const render::ColorLut>, kBiomes> grades_;
    std::uint32_t grade_revision_{1};
    std::vector<DrawItem> draw_;
    std::uint64_t draw_hash_{}, draw_revision_{1}, frame_{};
    bool drew_fallback_{}, stalled_{}, refused_{};
    WorldPos fit_from_{};
    double fit_ceiling_{1.0};
    double fit_{1.0}; // refine-distance scale; shrinks while the wanted set exceeds the page budget

    std::uint32_t resident_{}, pages_{}, peak_pages_{}, colliders_{}, rebases_{}, surface_uploaded_{};
    std::uint32_t meshes_drawn_{}, impostors_drawn_{}, grass_drawn_{}, prop_count_{}, foliage_count_{};
    std::uint64_t streamed_{}, evicted_{}, generated_{}, stalls_{}, failures_{}, fallback_frames_{}, pages_direct_{}, pages_copied_{}, ground_composed_{};
    std::uint32_t ground_resident_{}, ground_waiting_{};
    std::uint64_t frame_ns_{};
    std::vector<float> main_ms_;
    std::size_t main_head_{};
    float main_last_{}, main_max_{};
};
} // namespace sage2::world
