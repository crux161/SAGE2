// SPDX-License-Identifier: Apache-2.0
// M8 GPU owner of the streamed world. Nodes land in a fixed 64 KiB page pool; the
// GPU expands props and foliage into visibility-buffer instances and impostor
// cards, rasterises three shadow cascades, and hands everything to the M6/M7
// passes. All GPU coordinates are relative to World::render_origin().
#pragma once
#ifdef SAGE2_WITH_GRAPHICS
#include "../core/jobs.hpp"
#include "../world/weather.hpp"
#include "../world/world.hpp"
#include "air_grid.hpp"
#include "atmosphere.hpp"
#include "bloom.hpp"
#include "clouds.hpp"
#include "ocean.hpp"
#include "near_water.hpp"
#include "hangings.hpp"
#include "water_mirror.hpp"
#include "ground_pages.hpp"
#include "hybrid_lighting.hpp"
#include "visbuf_pipeline.hpp"
#include "volume_fog.hpp"
#include <atomic>
#include <map>
#include <memory>
#include <vector>

namespace sage2::render {

struct WorldShadersSpv {
    std::span<const std::uint32_t> reset_cs, expand_cs, args_cs, shadow_cull_cs, ground_page_cs, field_wind_cs, field_marks_cs, fog_scatter_cs, fog_integrate_cs, air_move_cs, air_gather_cs, air_solve_cs, air_settle_cs;
    std::span<const std::uint32_t> shadow_vs, card_vs, card_fs, card_shadow_vs, card_shadow_fs;
    VisBufShadersSpv visbuf;
    LightingShadersSpv lighting;
    BloomShadersSpv bloom;
    CloudShadersSpv clouds;
    OceanShadersSpv ocean;
    NearWaterShadersSpv near_water;
    ClothShadersSpv cloth;
    std::span<const std::uint32_t> cloth_vs, cloth_fs, cloth_shadow_vs;
    MirrorShadersSpv mirror;
    VkFormat blended{}; // of the picture, if things can be blended into it
};

// A scene entity drawn inside the world. rows are relative to the render origin.
struct WorldSceneMesh {
    Sage2AssetHandle mesh{};
    std::span<const GpuTriangle> triangles;
    float rows[3][4]{};
    float color_rough[4]{};
    float metallic{};
};

// Sky, sun and grade for this frame; biome looks when enabled, else the user's own.
struct WorldLook {
    Sage2AtmosphereSettings atmosphere{};
    float exposure_ev{};
    bool grade{};
    float gain_sat[4]{1, 1, 1, 1};
    float lift_con[4]{0, 0, 0, 1};
    float cubes[8]{}; // how much of each biome's colour cube
    HeightFog fog{};
};
[[nodiscard]] WorldLook world_look(const world::World& world, const Sage2AtmosphereSettings& user, world::WorldPos camera) noexcept;

class WorldRenderer final : public world::NodeSink {
public:
    struct Frame {
        world::World* world{};
        world::FieldBus* fields{};   // never null
        const Sage2Camera* camera{}; // position already relative to the render origin
        const WorldLook* look{};
        const Sage2LightingSettings* lighting{};
        std::span<const Sage2LightDesc> lights; // the host's own, in world coordinates
        std::span<const WorldSceneMesh> scene;
        StagingRingBuffer* staging{};
        std::uint64_t serial{};
        std::uint32_t width{}, height{};
        float exposure_ev{};
        float bloom_gain{}, bloom_knee{1.6f};
        GraphResourceId post{}, sky{}, aerial{};
        VkImageView post_view{}, sky_view{}, aerial_view{};
        VkSampler sampler{};
    };

    ~WorldRenderer() { destroy(); }
    WorldRenderer() = default;
    WorldRenderer(const WorldRenderer&) = delete;
    WorldRenderer& operator=(const WorldRenderer&) = delete;

    [[nodiscard]] bool initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache,
                                  const WorldShadersSpv& spv, core::JobSystem* jobs, std::uint32_t page_budget, std::uint32_t sky_width, std::uint32_t sky_height);
    void destroy() noexcept;
    [[nodiscard]] std::uint32_t page_budget() const noexcept { return page_budget_; }

    bool commit_node(std::uint32_t node, world::NodeData& data) override;
    std::shared_ptr<world::PageArena> arena() override;
    void release_node(std::uint32_t node) override;
    [[nodiscard]] float usage() const override;

    // After the frame fence: counters from the finished frame.
    void readback(world::World& world, world::FieldBus& fields, std::uint64_t completed_frame);
    [[nodiscard]] Sage2Result record(RenderGraph& rg, const Frame& frame);

    [[nodiscard]] VisBufPipeline& visbuf() noexcept { return visbuf_; }
    [[nodiscard]] HybridLightingPipeline& lighting() noexcept { return lighting_; }

private:
    static constexpr std::uint32_t kMeshCount = std::uint32_t{world::kPropMeshCount} + std::uint32_t{world::kFoliageSpeciesCount};
    struct Buf { VkBuffer buffer{}; VmaAllocation alloc{}; void* mapped{}; VkDeviceSize size{}; };
    enum class Memory { Gpu, Upload, Readback };
    // First-fit ranges over one large buffer.
    class Ranges {
    public:
        void reset(std::uint32_t capacity) { free_.clear(); free_[0] = capacity; capacity_ = left_ = capacity; }
        [[nodiscard]] float usage() const noexcept { return capacity_ ? 1.0f - static_cast<float>(left_) / static_cast<float>(capacity_) : 0.0f; }
        [[nodiscard]] std::uint32_t allocate(std::uint32_t count);
        void release(std::uint32_t first, std::uint32_t count);
    private:
        std::map<std::uint32_t, std::uint32_t> free_;
        std::uint32_t capacity_{}, left_{};
    };
    struct MeshRange { std::uint32_t cluster_first{}, cluster_count{}; float radius{}; std::uint32_t pad{}; }; // GPU layout: WorldMesh
    static_assert(sizeof(MeshRange) == 16);
    struct SceneMesh { MeshRange range; std::uint32_t page_first{}, page_count{}; std::uint64_t used_frame{}; };
    struct MeshPages { std::uint32_t first{}; std::vector<std::uint32_t> words; };
    struct NodeGpu { std::vector<std::uint32_t> slots; std::uint32_t clusters{}, cluster_count{}, props{}, prop_count{}, foliage{}, foliage_count{}; bool live{}; };
    struct Lamp { world::WorldPos p; float phase; };
    struct ProxyBuild { // gathered over some frames on the main thread, then built by a job
        SceneProxyBvh bvh; world::WorldPos origin{}; std::atomic<bool> done{false};
        std::vector<std::uint32_t> pending; std::size_t next{}, item{}; std::uint32_t boxes{}; std::vector<Lamp> lamps; std::vector<ClothItem> cloths; bool submitted{};
    };
    struct Upload { std::uint32_t node{}, slot{}; const std::uint32_t* words{}; bool staged{}; };
    struct Held { std::uint32_t node{}; std::vector<std::uint32_t> heap; world::StagedPages staged; }; // page words until the GPU has them
    class StagingPages;
    struct Copy { VkBuffer src{}; VkDeviceSize src_offset{}, dst_offset{}, bytes{}; };

    [[nodiscard]] bool make_buffer(Buf& b, VkDeviceSize bytes, VkBufferUsageFlags usage, Memory memory);
    void free_buffer(Buf& b) noexcept;
    [[nodiscard]] bool make_pipelines(const WorldShadersSpv& spv);
    [[nodiscard]] bool make_shadow_map();
    [[nodiscard]] bool make_ground(std::span<const std::uint32_t> spv);
    void plan_ground(world::WorldPos eye, world::WorldPos origin);
    [[nodiscard]] bool make_fields(const WorldShadersSpv& spv);
    bool make_fog(const WorldShadersSpv& spv);
    bool make_air(const WorldShadersSpv& spv);
    void plan_air(const Frame& frame, world::WorldPos eye, world::WorldPos origin);
    void record_air(RenderGraph& rg, GraphResourceId state);
    void plan_fog(const Frame& frame, world::WorldPos eye, world::WorldPos origin, world::WorldPos moved, math::Vec3 sun);
    void record_fog(RenderGraph& rg, GraphResourceId csm, GraphResourceId sky);
    [[nodiscard]] bool plan_sea(const Frame& frame, world::WorldPos eye, world::WorldPos origin);
    [[nodiscard]] bool plan_near(const Frame& frame, world::WorldPos eye, world::WorldPos origin);
    void plan_cloth(const Frame& frame, world::WorldPos eye, world::WorldPos origin);
    [[nodiscard]] bool in_cascade(std::uint32_t cascade, math::Vec3 middle, float reach) const noexcept; // from the render origin
    [[nodiscard]] bool plan_clouds(const Frame& frame, world::WorldPos eye, world::WorldPos origin, world::WorldPos moved, math::Vec3 sun, const float* sunlight);
    [[nodiscard]] bool plan_mirror(const Frame& frame, world::WorldPos eye);
    void record_mirror(RenderGraph& rg, GraphResourceId visible, GraphResourceId csm, GraphResourceId sky);
    void plan_fields(const Frame& frame, world::WorldPos eye, world::WorldPos origin);
    void record_fields(RenderGraph& rg);
    [[nodiscard]] bool cook_meshes();
    [[nodiscard]] SceneMesh add_mesh(const CookedClusterMesh& mesh);
    void trim_scene_meshes();
    void requeue_unsubmitted(std::uint64_t serial);
    void bake_cards(const std::vector<std::vector<GpuTriangle>>& trees);
    void write_sets();
    void build_cascades(const Sage2Camera& cam, float aspect, math::Vec3 sun, world::WorldPos origin) noexcept;
    void gather_lights_and_proxies(world::World& world, world::WorldPos camera);
    [[nodiscard]] std::uint32_t build_instances(world::World& world, const Frame& frame);

    VkDevice device_{};
    const VolkDeviceTable* d_{};
    VmaAllocator allocator_{};
    VkPipelineCache cache_{};
    core::JobSystem* jobs_{};
    std::uint32_t page_budget_{}, pool_slots_{};

    Buf ubo_, uniforms_, pool_, clusters_, page_table_, meshes_, props_, foliage_, batches_, chunks_, cpu_instances_, instances_;
    Buf args_, cards_, shadow_cards_, shadow_visible_, atlas_, surface_, surface_keys_, burst_;
    VkImage csm_{};
    VmaAllocation csm_alloc_{};
    VkImageView csm_view_{}, csm_layer_[3]{};
    VkSampler csm_sampler_{};
    bool csm_ready_{};

    struct Image { VkImage image{}; VmaAllocation alloc{}; VkImageView view{}; };
    GroundPages ground_;
    Image ground_color_, ground_tilt_;
    Buf ground_table_, ground_marks_, ground_work_;
    VkSampler ground_sampler_{};
    VkDescriptorSetLayout ground_layout_{};
    VkPipelineLayout ground_pl_{};
    VkDescriptorSet ground_set_{};
    VkPipeline ground_pipe_{};
    std::uint32_t ground_count_{};
    bool ground_ready_{}, ground_was_ready_{}; // the atlas holds pages; what that was before the last recorded frame

    // M9 field bus: the push field has two copies, one read while the other is written.
    Image field_push_[2], field_air_, field_marks_;
    Buf field_ubo_, field_sources_;
    VkSampler field_clamp_{}, field_wrap_{};
    VkDescriptorSetLayout field_layout_{};
    VkPipelineLayout field_pl_{};
    VkDescriptorSet field_set_[2]{};
    VkPipeline field_wind_pipe_{}, field_marks_pipe_{};
    std::array<std::array<std::int64_t, 3>, 3> wind_corner_{}, wind_corner_was_{};
    std::array<std::array<std::int64_t, 2>, 3> mark_corner_{}, mark_corner_was_{};
    std::uint32_t field_flip_{}, field_source_count_{};
    bool field_history_{}, field_history_was_{}, field_images_ready_{}, field_images_were_ready_{}, field_run_{}, field_was_run_{};
    world::WorldPos field_eye_{};
    GraphResourceId rg_field_air_{}, rg_field_marks_{}, rg_field_push_{};

    // M9 fog volume. The cells of two frames take turns; a set is chosen by whose turn it is here and in field_push_.
    Image fog_cells_[2], fog_sums_;
    Buf fog_ubo_;
    VkDescriptorSetLayout fog_layout_{};
    VkPipelineLayout fog_pl_{};
    VkDescriptorSet fog_set_[2][2]{};
    VkPipeline fog_scatter_pipe_{}, fog_integrate_pipe_{};
    VkImageView fog_sky_{}; // the sky the sets point at
    std::uint32_t fog_flip_{}, fog_settled_{};
    bool fog_run_{}, fog_images_ready_{}, fog_images_were_ready_{};
    FogView fog_view_was_{};

    // M9 air grid. A set is chosen by whose turn it is in field_push_.
    Image air_state_, air_moved_, air_wind_;
    Buf air_ubo_, air_cells_, air_pressure_;
    VkDescriptorSetLayout air_layout_{};
    VkPipelineLayout air_pl_{};
    VkDescriptorSet air_set_[2]{};
    VkPipeline air_move_pipe_{}, air_gather_pipe_{}, air_solve_pipe_{}, air_settle_pipe_{};
    AirCorner air_corner_{};
    bool air_run_{}, air_history_{};

    VkDescriptorSetLayout set_layout_{}, light_layout_{};
    VkDescriptorPool pool_desc_{};
    VkDescriptorSet set_{}, light_set_{};
    VkPipelineLayout layout_{};
    VkPipeline reset_{}, expand_{}, args_pipe_{}, shadow_cull_{}, shadow_{}, card_{}, card_shadow_{}, cloth_draw_{}, cloth_shadow_{}, mirror_cull_{}, mirror_draw_{}, mirror_card_{}, mirror_cloth_{};

    std::vector<std::uint32_t> free_slots_;
    Ranges cluster_ranges_, prop_ranges_, foliage_ranges_, static_ranges_;
    std::vector<NodeGpu> nodes_;
    std::vector<std::uint8_t> mirror_finer_; // per node of this frame's draw list: the mirrored view draws its children instead
    std::vector<Upload> uploads_, recorded_; // recorded_ waits for proof that its frame was submitted
    std::vector<Held> held_, recorded_held_;
    std::shared_ptr<StagingPages> staging_pages_;
    std::uint64_t recorded_serial_{}, frame_{};
    std::vector<MeshPages> mesh_pages_; // source words, kept so an unsubmitted upload can be repeated
    std::map<Sage2AssetHandle, SceneMesh> scene_meshes_;
    MeshRange mesh_ranges_[3 * kMeshCount]{}; // full, then two coarse proxies for props
    math::Vec3 mesh_min_[kMeshCount]{}, mesh_max_[kMeshCount]{};
    float card_extent_[world::kFoliageSpeciesCount][4]{};

    std::vector<Copy> copies_;
    VkDeviceSize instance_bytes_{};
    std::uint32_t chunk_count_{};
    float cascades_[3][4][4]{}, cascade_texel_[3]{};
    world::WorldPos previous_origin_{};
    bool has_previous_{};
    double time_{};

    std::unique_ptr<ProxyBuild> proxy_build_;
    world::WorldPos proxy_origin_{}, proxy_center_{};
    std::uint64_t proxy_revision_{}, light_revision_{}, proxy_frame_{};
    bool has_proxy_{};
    std::vector<Lamp> lamps_;
    world::WorldPos lamp_center_{};

    VisBufPipeline visbuf_;
    HybridLightingPipeline lighting_;
    Bloom bloom_;
    Clouds clouds_;
    Ocean ocean_;
    NearWater near_;
    Cloth cloth_;
    WaterMirror mirror_;
    CalmWater calm_;
    Buf water_seen_;           // written by the lighting pass, read after the frame
    double seen_from_{};       // height of the eye in the last frame
    std::uint32_t seen_of_{};  // samples it took, 0 = none
    std::vector<ClothItem> cloths_, cloths_near_; // what hangs around the camera, and the nearest of it
    std::vector<std::pair<double, std::uint32_t>> cloth_order_;
    std::vector<ClothBodyNow> cloth_bodies_;
    std::array<bool, kClothSlots> cloth_seen_{}; // by place in cloth_.drawn(): in the picture
    std::vector<world::FieldBus::Source> near_sources_;
    double near_poured_{-1e9}; // when water was last poured somewhere, s
    VisBufPipeline::ExternalGeometry geometry_{};
    HybridLightingPipeline::WorldInputs light_inputs_{};
    GraphResourceId rg_pool_{}, rg_instances_{}, rg_args_{}, rg_cards_{};
};

} // namespace sage2::render
#endif
