// SPDX-License-Identifier: Apache-2.0
#include "scene.hpp"
#include "manifest.hpp"
#include "physics.hpp"
#include "core/jobs.hpp"
#include "core/profiler.hpp"
#include "geom/spline.hpp"
#include "render/atmosphere.hpp"
#include "render/truetype.hpp"
#include "render/visbuf_pipeline.hpp"
#include "render/hybrid_lighting.hpp"
#include <sage2/sage2_atmosphere_abi.h>
#include <sage2/sage2_overlay_abi.h>
#include <sage2/sage2_spline_abi.h>
#include <sage2/sage2_telemetry_abi.h>
#include <sage2/sage2_visbuf_abi.h>
#include <sage2/sage2_lighting_abi.h>
#include <sage2/sage2_gameplay_abi.h>
#include <sage2/sage2_graphics_abi.h>
#include <sage2/sage2_lookdev_abi.h>
#include <sage2/sage2_viewport_abi.h>
#include <sage2/sage2_scene_abi.h>
#include "world/world.hpp"
#include <sage2/sage2_world_abi.h>
#include <sage2/sage2_fields_abi.h>
#include "world/weather.hpp"
#include <sage2/sage2_fx_abi.h>
#include <chrono>
#ifdef SAGE2_WITH_GRAPHICS
#include "render/renderer.hpp"
#include "render/reshade_fx.hpp"
#endif
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <cmath>
#include <memory>
#include <mutex>
#include <thread>

namespace sage2 {
namespace {
struct RegisteredScriptType {
    Sage2ScriptTypeDesc desc{};
    std::vector<Sage2PropertyDesc> props;
    std::vector<float> values;
};

// Streamed world colliders: shapes are built on workers, placed at double precision.
class WorldColliders final : public world::ColliderSink {
public:
    explicit WorldColliders(PhysicsWorld& physics) : physics_{physics} {}
    [[nodiscard]] Shape build_heights(std::span<const float> heights, std::uint32_t side, float size) const override { return PhysicsWorld::build_height_shape(heights, side, size); }
    [[nodiscard]] Shape build_mesh(std::span<const math::Vec3> soup) const override { return PhysicsWorld::build_mesh_shape(soup); }
    [[nodiscard]] Shape build_props(std::span<const world::PropInstance> props) const override {
        // One mesh shape per prop model, shared by every instance through scaled references.
        std::call_once(models_once_, [this] {
            for (std::uint32_t m = 0; m < world::kPropMeshCount; ++m) {
                std::vector<math::Vec3> soup;
                for (const auto& t : world::make_prop_mesh(static_cast<world::PropMesh>(m)))
                    for (const float* v : {t.v0, t.v1, t.v2}) soup.push_back({v[0], v[1], v[2]});
                models_[m] = PhysicsWorld::build_mesh_shape(soup);
            }
        });
        std::vector<PhysicsWorld::ShapePart> parts;
        for (const auto& p : props) {
            if (p.style == 9u && std::max({p.sx, p.sy, p.sz}) < 0.5f) continue; // pebbles
            if (world::lies_flat(p.mesh) || ((p.mesh == world::kPropRiverBoulder || p.mesh == world::kPropRiverBlock) && p.sx < 0.24f)) continue;
            // The same rotation world_geometry.slang draws: masonry pitches along its length, the rest across it.
            const float cy = std::cos(p.yaw * 0.5f), sy = std::sin(p.yaw * 0.5f), cp = std::cos(p.pitch * 0.5f), sp = std::sin(p.pitch * 0.5f);
            const Sage2Quat q = p.style == 5u || p.style == 0u || p.style == 10u ? Sage2Quat{sy * sp, sy * cp, cy * sp, cy * cp} : Sage2Quat{cy * sp, sy * cp, -sy * sp, cy * cp};
            parts.push_back({models_[p.mesh].get(), {p.px, p.py, p.pz}, {p.sx, p.sy, p.sz}, q});
        }
        return PhysicsWorld::build_compound_shape(parts);
    }
    [[nodiscard]] std::uint64_t add(const Shape& shape, world::WorldPos origin) override {
        return physics_.add_static(std::const_pointer_cast<PhysicsWorld::StaticShape>(std::static_pointer_cast<const PhysicsWorld::StaticShape>(shape)),
                                   {origin.x, origin.y, origin.z});
    }
    void remove(std::uint64_t id) override { physics_.remove_static(id); }
private:
    PhysicsWorld& physics_;
    mutable std::once_flag models_once_;
    mutable std::array<std::shared_ptr<PhysicsWorld::StaticShape>, world::kPropMeshCount> models_;
};

struct Engine {
    Engine(const Sage2EngineConfig& settings, GenerationSource& generations)
        : owner{std::this_thread::get_id()}, config{settings},
          jobs{core::JobSystemConfig{std::min<std::uint32_t>(core::JobSystem::recommended_workers(), 4u), 2048u, 8192u, 1u}},
          assets{generations, settings.max_assets_per_type}, scene{generations, settings.max_entities},
          physics{&jobs} {}
    const std::thread::id owner;
    const Sage2EngineConfig config;
    core::JobSystem jobs;
    core::Profiler profiler;
    render::VisBufPipeline visbuf_cpu;
    render::HybridLightingPipeline lighting_cpu;
    Assets assets;
    Scene scene;
    PhysicsWorld physics;
    WorldColliders colliders{physics};
    std::unique_ptr<world::World> world;
    world::WorldPos world_camera{};
    world::FieldBus fields;             // M9; the renderer keeps a pointer to it
    world::Sea sea;                     // M9; the surface that bodies float on
    Sage2Camera world_lens{};           // used headless; the renderer owns the live one
    std::chrono::steady_clock::time_point world_drawn{};
    Sage2InputState input{};
    std::vector<RegisteredScriptType> script_types;
    ankerl::unordered_dense::map<std::string, float> persisted_props;
    Sage2Timing timing{};
    std::uint64_t next_spline_id{1};
    ankerl::unordered_dense::map<Sage2SplineId, geom::BakedSpline> splines;
    std::uint64_t next_font_id{1};
    struct LoadedFont {
        render::VectorFont font;
        std::uint32_t curve_base{0};
    };
    ankerl::unordered_dense::map<Sage2FontId, LoadedFont> fonts;
    std::vector<render::GpuQuadBezier> packed_font_curves;
    std::uint64_t font_curves_revision{1};
    std::vector<Sage2OverlayShape> overlay_shapes;
    std::vector<render::GpuGlyphInstance> overlay_glyphs;
    std::string graphics_diagnostic;
#ifdef SAGE2_WITH_GRAPHICS
    std::unique_ptr<Renderer> renderer;
    ~Engine() {
        close_world();
        physics.destroy_all();
        if (renderer) { renderer->release_demo(assets, scene); renderer.reset(); }
    }
#else
    ~Engine() { close_world(); physics.destroy_all(); }
#endif
    // The renderer holds the world's GPU nodes, so it lets go first; the world then joins its workers.
    void close_world() {
        if (!world) return;
#ifdef SAGE2_WITH_GRAPHICS
        if (renderer) { renderer->idle_for_world(); renderer->attach_world(nullptr); }
#endif
        world.reset();
    }
    // The surface of the sea or of a river over (x, z), the same on every machine. `depth` is not above zero on dry land.
    [[nodiscard]] world::SeaPoint water_at(double x, double z) {
        world::SeaPoint out;
        if (!world) return out;
        if (!world->shore().empty()) out = sea.sample(world->shore(), fields.weather(), x, z);
        const auto river = world->rivers().at(x, z);
        if (!river.water) return out;
        const auto deep = static_cast<float>(river.level - world->generator().height(x, z, world->overrides()));
        if (deep <= 0.0f) return out;
        const float speed = river.pace * world::two_thirds(deep), vx = river.way_x * speed, vz = river.way_z * speed;
        const math::Vec3 flow{vx, vx * river.fall_x + vz * river.fall_z, vz};
        if (out.depth > 0.0f) { // the mouth: the river runs on under the waves of the sea
            if (river.level > out.height) { out.depth += static_cast<float>(river.level - out.height); out.height = river.level; }
            out.velocity.x += flow.x; out.velocity.y += flow.y; out.velocity.z += flow.z;
            return out;
        }
        const float l = 1.0f / std::sqrt(1.0f + river.fall_x * river.fall_x + river.fall_z * river.fall_z);
        out.height = river.level; out.depth = deep; out.normal = {-river.fall_x * l, l, -river.fall_z * l}; out.velocity = flow; out.open = 0.0f;
        return out;
    }
#ifdef SAGE2_WITH_GRAPHICS
    // What moves around the camera, and what of it is in water, for the picture only.
    void show_moving() {
        physics.moving_near({world_camera.x, world_camera.y, world_camera.z}, world::kSwimReach, moving);
        fields.clear_swimmers(); fields.clear_bodies();
        for (const auto& b : moving) {
            fields.add_body({b.id, {b.low.x, b.low.y, b.low.z}, {b.high.x, b.high.y, b.high.z}});
            const double x = 0.5 * (b.low.x + b.high.x), z = 0.5 * (b.low.z + b.high.z);
            const auto water = water_at(x, z);
            const auto sunk = static_cast<float>(std::clamp(water.height - b.low.y, 0.0, b.high.y - b.low.y));
            if (!(water.depth > 0.0f) || sunk <= 0.0f) continue;
            fields.add_swimmer({b.id, {x, b.low.y, z}, static_cast<float>(0.25 * (b.high.x - b.low.x + b.high.z - b.low.z)), std::min(sunk, water.depth), b.velocity});
        }
    }
    std::vector<PhysicsWorld::MovingBody> moving;
    // The renderer draws from a float camera; give it the 64-bit one it would otherwise overwrite.
    void push_world_camera() {
        if (!renderer || !world) return;
        auto lens = renderer->camera();
        lens.position = {static_cast<float>(world_camera.x), static_cast<float>(world_camera.y), static_cast<float>(world_camera.z)};
        (void)renderer->set_camera(lens);
        renderer->set_world_camera(world_camera);
    }
#endif
};

GenerationSource generations;
std::mutex engines_mutex;
std::uint64_t next_engine = 1;
ankerl::unordered_dense::map<Sage2Engine, std::shared_ptr<Engine>> engines;

Result<std::shared_ptr<Engine>> lookup(Sage2Engine token) {
    std::shared_ptr<Engine> engine;
    {
        const std::lock_guard lock{engines_mutex};
        const auto it = engines.find(token);
        if (it == engines.end()) { return std::unexpected(SAGE2_ERROR_ENGINE); }
        engine = it->second;
    }
    if (engine->owner != std::this_thread::get_id()) { return std::unexpected(SAGE2_ERROR_THREAD); }
    return engine;
}

Sage2Result status(const Result<void>& result) noexcept {
    return result ? SAGE2_OK : result.error();
}
template<class F> Sage2Result access(Sage2Engine token, F&& operation) {
    const auto engine = lookup(token);
    if (!engine) { return engine.error(); }
    return status(operation(**engine));
}
template<class T> Result<void> copy_result(Result<T> result, T* output) {
    if (!result) { return std::unexpected(result.error()); }
    *output = *result;
    return {};
}

Sage2Result SAGE2_CDECL create(const Sage2EngineConfig* config, Sage2Engine* output) noexcept {
    if (!config || !output) { return SAGE2_ERROR_ARGUMENT; }
    if (config->abi_version != SAGE2_ABI_VERSION) { return SAGE2_ERROR_ABI_VERSION; }
    if (config->struct_size < sizeof(Sage2EngineConfig)) { return SAGE2_ERROR_BUFFER_SIZE; }
    if (config->max_entities == 0 || config->max_entities == UINT32_MAX
        || config->max_assets_per_type == 0 || config->max_assets_per_type > asset_slot_count) {
        return SAGE2_ERROR_ARGUMENT;
    }
    auto engine = std::make_shared<Engine>(*config, generations);
    const std::lock_guard lock{engines_mutex};
    if (next_engine == UINT64_MAX) { return SAGE2_ERROR_CAPACITY; }
    const auto token = next_engine++;
    engines.try_emplace(token, std::move(engine));
    *output = token;
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL destroy(Sage2Engine token) noexcept {
    const auto engine = lookup(token);
    if (!engine) { return engine.error(); }
    // Keep the local shared reference until after releasing the table lock.
    const std::lock_guard lock{engines_mutex};
    engines.erase(token);
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL log(Sage2Engine token, Sage2LogLevel level, Sage2StringView message) noexcept {
    if (level > SAGE2_LOG_ERROR || message.reserved != 0 || (message.len && !message.data)) {
        return SAGE2_ERROR_ARGUMENT;
    }
    return access(token, [&](Engine& engine) -> Result<void> {
        // No registry lock is held while foreign code runs; reentrant engine
        // calls (including destruction) do not deadlock or destroy this borrow.
        if (engine.config.log_callback) {
            engine.config.log_callback(engine.config.log_user_data, level, message);
        }
        return {};
    });
}
Sage2Result SAGE2_CDECL entity_create(Sage2Engine token, Sage2Entity* output) noexcept {
    if (!output) { return SAGE2_ERROR_ARGUMENT; }
    return access(token, [&](Engine& engine) { return copy_result(engine.scene.create(), output); });
}
Sage2Result SAGE2_CDECL scene_unload(Sage2Engine,Sage2Entity) noexcept;
Sage2Result SAGE2_CDECL entity_destroy(Sage2Engine token, Sage2Entity entity) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
        if (engine.scene.registry().valid(entity) && engine.scene.registry().all_of<ImportAssets>(entity)) {
            const auto result=scene_unload(token,entity);
            return result==SAGE2_OK ? Result<void>{} : std::unexpected(result);
        }
        const auto children=engine.scene.subtree(entity);
        for (auto child : children)
            if (engine.physics.has_body(child)) (void)engine.physics.remove_body(child);
        return engine.scene.destroy(entity);
    });
}
Sage2Result SAGE2_CDECL transform_get(Sage2Engine token, Sage2Entity entity, Sage2Transform* output) noexcept {
    if (!output) { return SAGE2_ERROR_ARGUMENT; }
    return access(token, [&](Engine& engine) { return copy_result(engine.scene.transform(entity), output); });
}
Sage2Result SAGE2_CDECL transform_set(Sage2Engine token, Sage2Entity entity, const Sage2Transform* value) noexcept {
    if (!value) { return SAGE2_ERROR_ARGUMENT; }
    return access(token, [&](Engine& engine) { return engine.scene.set_transform(entity, *value); });
}
Sage2Result SAGE2_CDECL renderable_get(Sage2Engine token, Sage2Entity entity, Sage2Renderable* output) noexcept {
    if (!output) { return SAGE2_ERROR_ARGUMENT; }
    return access(token, [&](Engine& engine) { return copy_result(engine.scene.renderable(entity), output); });
}
Sage2Result SAGE2_CDECL renderable_set(Sage2Engine token, Sage2Entity entity, const Sage2Renderable* value) noexcept {
    if (!value) { return SAGE2_ERROR_ARGUMENT; }
    return access(token, [&](Engine& engine) -> Result<void> {
        const auto mesh = engine.assets.meshes.get(value->mesh);
        if (!mesh) { return std::unexpected(mesh.error()); }
        const auto material = engine.assets.materials.get(value->material);
        if (!material) { return std::unexpected(material.error()); }
        return engine.scene.set_renderable(entity, *value);
    });
}
Sage2Result SAGE2_CDECL transforms_read(Sage2Engine token, const Sage2Entity* entities_data,
                                      std::uint32_t count, Sage2Transform* output) noexcept {
    if (count && (!entities_data || !output)) { return SAGE2_ERROR_ARGUMENT; }
    return access(token, [&](Engine& engine) {
        return engine.scene.read_transforms(std::span{entities_data, count}, std::span{output, count});
    });
}
Sage2Result SAGE2_CDECL asset_create(Sage2Engine token, Sage2AssetGuid guid, Sage2AssetType type,
                                   const Sage2AssetData* data, Sage2AssetHandle* output) noexcept {
    if (!data || !output) { return SAGE2_ERROR_ARGUMENT; }
    return access(token, [&](Engine& engine) { return copy_result(engine.assets.create(guid, type, *data), output); });
}
Sage2Result SAGE2_CDECL asset_destroy(Sage2Engine token, Sage2AssetHandle handle) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) { const auto ready = engine.renderer->idle(); if (!ready) return ready; }
#endif
        return engine.assets.erase(handle);
    });
}
Sage2Result SAGE2_CDECL asset_find(Sage2Engine token, Sage2AssetGuid guid, Sage2AssetType type,
                                 Sage2AssetHandle* output) noexcept {
    if (!output) { return SAGE2_ERROR_ARGUMENT; }
    return access(token, [&](Engine& engine) { return copy_result(engine.assets.find(guid, type), output); });
}
Sage2Result SAGE2_CDECL asset_get_info(Sage2Engine token, Sage2AssetHandle handle, Sage2AssetInfo* output) noexcept {
    if (!output) { return SAGE2_ERROR_ARGUMENT; }
    return access(token, [&](Engine& engine) { return copy_result(engine.assets.info(handle), output); });
}
Sage2Result SAGE2_CDECL advance_time(Sage2Engine token, float dt) noexcept {
    if (!std::isfinite(dt) || dt < 0) { return SAGE2_ERROR_ARGUMENT; }
    return access(token, [&](Engine& engine) -> Result<void> {
        if (engine.timing.tick_index == UINT64_MAX) { return std::unexpected(SAGE2_ERROR_CAPACITY); }
        ++engine.timing.tick_index;
        engine.timing.elapsed_seconds += dt;
        engine.timing.delta_seconds = dt;
        return {};
    });
}
Sage2Result SAGE2_CDECL timing_get(Sage2Engine token, Sage2Timing* output) noexcept {
    if (!output) { return SAGE2_ERROR_ARGUMENT; }
    return access(token, [&](Engine& engine) -> Result<void> { *output = engine.timing; return {}; });
}

Sage2Result SAGE2_CDECL graphics_create(Sage2Engine token, const Sage2GraphicsConfig* config) noexcept {
    if (!config) return SAGE2_ERROR_ARGUMENT;
    if (config->abi_version != SAGE2_GRAPHICS_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (config->struct_size < sizeof(Sage2GraphicsConfig)) return SAGE2_ERROR_BUFFER_SIZE;
    if (!config->get_instance_proc_addr || config->extension_count > 64 ||
        (config->extension_count && !config->extensions) || config->enable_validation > 1) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        auto renderer = std::make_unique<Renderer>();
        const auto result = renderer->initialize(*config);
        engine.graphics_diagnostic = renderer->info().diagnostic;
        if (!result) return result;
        engine.renderer = std::move(renderer);
        engine.renderer->set_fields(&engine.fields);
        if (engine.world) { engine.renderer->attach_world(engine.world.get()); engine.push_world_camera(); }
        return {};
#else
        engine.graphics_diagnostic = "Vulkan support was not built";
        return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL graphics_destroy(Sage2Engine token) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        if (engine.world) { engine.renderer->idle_for_world(); engine.renderer->attach_world(nullptr); }
        engine.renderer->release_demo(engine.assets, engine.scene); engine.renderer.reset(); return {};
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL graphics_attach(Sage2Engine token, std::uint64_t surface) noexcept {
    if (!surface) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return engine.renderer->attach(surface, engine.assets, engine.scene);
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL graphics_detach(Sage2Engine token) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return engine.renderer->detach();
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
// The float camera stays authoritative for legacy callers: if one moved it, the
// 64-bit camera follows; otherwise the 64-bit value is the precise one.
void update_world(Engine& engine, float dt) {
#ifdef SAGE2_WITH_GRAPHICS
    if (engine.renderer) {
        const auto lens = engine.renderer->camera();
        const auto& c = engine.world_camera;
        if (static_cast<float>(c.x) != lens.position.x || static_cast<float>(c.y) != lens.position.y || static_cast<float>(c.z) != lens.position.z)
            engine.world_camera = {lens.position.x, lens.position.y, lens.position.z};
        engine.renderer->idle_for_world(); // node commits write memory the last frame may still read
        engine.world->update(engine.world_camera, dt);
        engine.renderer->set_world_camera(engine.world_camera);
        engine.show_moving();
        return;
    }
#endif
    engine.world->update(engine.world_camera, dt);
}
Sage2Result SAGE2_CDECL graphics_draw(Sage2Engine token, std::uint32_t width, std::uint32_t height,
                                      std::uint32_t capture, Sage2GraphicsFrame* output) noexcept {
    if (!output || capture > 1) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        if (engine.world) {
            const auto now = std::chrono::steady_clock::now();
            const float dt = std::clamp(std::chrono::duration<float>(now - engine.world_drawn).count(), 0.0f, 0.1f);
            engine.world_drawn = now;
            update_world(engine, dt);
        }
        engine.renderer->set_overlay_batch(engine.overlay_shapes, engine.overlay_glyphs,
                                           engine.packed_font_curves, engine.font_curves_revision);
        return copy_result(engine.renderer->draw(engine.assets, engine.scene, width, height, capture != 0, &engine.profiler), output);
#else
        (void)engine; (void)width; (void)height; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL graphics_info(Sage2Engine token, Sage2GraphicsInfo* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        Sage2GraphicsInfo info{}; info.abi_version = SAGE2_GRAPHICS_ABI_VERSION; info.struct_size = sizeof(info);
        std::snprintf(info.diagnostic, sizeof(info.diagnostic), "%s", engine.graphics_diagnostic.c_str());
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) info = engine.renderer->info();
#endif
        *output = info; return {};
    });
}
Sage2Result SAGE2_CDECL graphics_pixels(Sage2Engine token, std::uint8_t* output,
                                        std::uint32_t capacity, std::uint32_t* required) noexcept {
    if (!required || (!output && capacity)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        const auto& pixels = engine.renderer->pixels();
        if (!output && !capacity) { *required = static_cast<std::uint32_t>(pixels.size()); return {}; }
        if (capacity < pixels.size()) return std::unexpected(SAGE2_ERROR_BUFFER_SIZE);
        std::copy(pixels.begin(), pixels.end(), output); *required = static_cast<std::uint32_t>(pixels.size()); return {};
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
template<class T> Result<void> snapshot_copy(const std::vector<T>& values, T* output, std::uint32_t capacity, std::uint32_t* required) {
    if (!output && !capacity) { *required = static_cast<std::uint32_t>(values.size()); return {}; }
    if (capacity < values.size()) return std::unexpected(SAGE2_ERROR_BUFFER_SIZE);
    std::copy(values.begin(), values.end(), output); *required = static_cast<std::uint32_t>(values.size()); return {};
}
Sage2Result SAGE2_CDECL graphics_scene(Sage2Engine token, Sage2SceneItem* output,
                                       std::uint32_t capacity, std::uint32_t* required) noexcept {
    if (!required || (!output && capacity)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        std::vector<Sage2SceneItem> values;
        auto view = engine.scene.registry().view<Transform>();
        for (auto entity : view) {
            Sage2SceneItem item{}; item.entity = entity; item.transform = view.get<Transform>(entity);
            if (const auto* renderable = engine.scene.registry().try_get<Renderable>(entity)) { item.renderable = *renderable; item.has_renderable = 1; }
            values.push_back(item);
        }
        return snapshot_copy(values, output, capacity, required);
    });
}
Sage2Result SAGE2_CDECL graphics_assets(Sage2Engine token, Sage2AssetInfo* output,
                                        std::uint32_t capacity, std::uint32_t* required) noexcept {
    if (!required || (!output && capacity)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) { return snapshot_copy(engine.assets.snapshot(), output, capacity, required); });
}

bool valid_string_view(Sage2StringView view) noexcept {
    return view.reserved == 0 && (view.len == 0 || view.data != nullptr);
}
Sage2Result SAGE2_CDECL lookdev_settings_get(Sage2Engine token, Sage2RenderSettings* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        *output = engine.renderer->settings();
        return {};
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_settings_set(Sage2Engine token, const Sage2RenderSettings* value) noexcept {
    if (!value) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return engine.renderer->set_settings(*value);
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_camera_get(Sage2Engine token, Sage2Camera* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        *output = engine.renderer->camera();
        return {};
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_camera_set(Sage2Engine token, const Sage2Camera* value) noexcept {
    if (!value) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return engine.renderer->set_camera(*value);
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_material_get(Sage2Engine token, Sage2AssetHandle material,
                                             Sage2MaterialParams* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return copy_result(engine.renderer->material_params(engine.assets, material), output);
#else
        (void)engine; (void)material; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_material_set(Sage2Engine token, Sage2AssetHandle material,
                                             const Sage2MaterialParams* value) noexcept {
    if (!value) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return engine.renderer->set_material_params(engine.assets, material, *value);
#else
        (void)engine; (void)material; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_reset_accumulation(Sage2Engine token) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        engine.renderer->reset_accumulation();
        return {};
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_load_showcase(Sage2Engine token, Sage2StringView gltf_path,
                                              Sage2StringView hdr_path) noexcept {
    if (!valid_string_view(gltf_path) || !valid_string_view(hdr_path)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        const std::string_view gp = gltf_path.len ? std::string_view{gltf_path.data, gltf_path.len} : std::string_view{};
        const std::string_view hp = hdr_path.len ? std::string_view{hdr_path.data, hdr_path.len} : std::string_view{};
        return engine.renderer->load_showcase(engine.assets, engine.scene, gp, hp);
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_load_gltf_mesh(Sage2Engine token, Sage2AssetGuid guid, Sage2StringView path,
                                               Sage2AssetHandle* out_mesh, Sage2AssetHandle* out_material) noexcept {
    if (!valid_string_view(path) || !path.len || !out_mesh || !out_material) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        auto res = engine.renderer->load_gltf_mesh(engine.assets, guid, {path.data, path.len});
        if (!res) return std::unexpected(res.error());
        *out_mesh = res->first;
        *out_material = res->second;
        return {};
#else
        (void)engine; (void)guid; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_load_skybox_hdr(Sage2Engine token, Sage2StringView path) noexcept {
    if (!valid_string_view(path) || !path.len) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return engine.renderer->load_skybox_hdr({path.data, path.len});
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_reload_shaders(Sage2Engine token) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return engine.renderer->reload_shaders();
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_stats_get(Sage2Engine token, Sage2LookDevStats* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        *output = engine.renderer->lookdev_stats();
        return {};
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_create_primitive_mesh(Sage2Engine token, Sage2AssetGuid guid,
                                                      std::uint32_t kind, Sage2AssetHandle* out_mesh) noexcept {
    if (!out_mesh) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return copy_result(engine.renderer->create_primitive_mesh(engine.assets, guid, kind), out_mesh);
#else
        (void)engine; (void)guid; (void)kind; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_post_get(Sage2Engine token, Sage2PostSettings* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        *output = engine.renderer->post_settings();
        return {};
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL lookdev_post_set(Sage2Engine token, const Sage2PostSettings* value) noexcept {
    if (!value) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return engine.renderer->set_post_settings(*value);
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}

// ------------------------------------------------------------------ M2 Gameplay & Physics API
std::string prop_persist_key(const char* type_name, const char* prop_name) {
    return std::string{type_name} + "." + std::string{prop_name};
}

Sage2Result SAGE2_CDECL gp_physics_body_add(Sage2Engine token, Sage2Entity entity,
                                            const Sage2PhysicsBodyDesc* desc) noexcept {
    if (!desc) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) { return engine.physics.add_body(engine.scene, entity, *desc); });
}
Sage2Result SAGE2_CDECL gp_physics_body_remove(Sage2Engine token, Sage2Entity entity) noexcept {
    return access(token, [&](Engine& engine) { return engine.physics.remove_body(entity); });
}
Sage2Result SAGE2_CDECL gp_physics_body_exists(Sage2Engine token, Sage2Entity entity,
                                               std::uint32_t* out_exists) noexcept {
    if (!out_exists) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out_exists = engine.physics.has_body(entity) ? 1u : 0u;
        return {};
    });
}
Sage2Result SAGE2_CDECL gp_physics_reset_pose(Sage2Engine token, Sage2Entity entity,
                                              const Sage2Transform* pose,
                                              const Sage2Vec3* lin_vel,
                                              const Sage2Vec3* ang_vel) noexcept {
    if (!pose || !lin_vel || !ang_vel) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) {
        return engine.physics.reset_pose(engine.scene, entity, *pose, *lin_vel, *ang_vel);
    });
}
Sage2Result SAGE2_CDECL gp_physics_get_velocities(Sage2Engine token, Sage2Entity entity,
                                                  Sage2Vec3* out_lin, Sage2Vec3* out_ang) noexcept {
    if (!out_lin || !out_ang) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) { return engine.physics.get_velocities(entity, *out_lin, *out_ang); });
}
Sage2Result SAGE2_CDECL gp_physics_add_force(Sage2Engine token, Sage2Entity entity,
                                             const Sage2Vec3* force) noexcept {
    if (!force) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) { return engine.physics.add_force(entity, *force); });
}
Sage2Result SAGE2_CDECL gp_physics_add_impulse(Sage2Engine token, Sage2Entity entity,
                                               const Sage2Vec3* impulse) noexcept {
    if (!impulse) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) { return engine.physics.add_impulse(entity, *impulse); });
}
Sage2Result SAGE2_CDECL gp_physics_step(Sage2Engine token, float fixed_dt) noexcept {
    return access(token, [&](Engine& engine) {
        const auto ready = [](const void* user, const PrecisePosition& p) noexcept { return static_cast<const world::World*>(user)->ground_ready({p.x, p.y, p.z}); };
        // The ground is as wet as the last tick left it; the weather moves on only if the bodies did.
        engine.physics.set_ground_friction(world::friction_scale(engine.fields.weather()));
        if (engine.world && !(engine.world->shore().empty() && engine.world->rivers().empty()))
            engine.physics.float_bodies(fixed_dt, [](void* user, double x, double z) {
                auto& e = *static_cast<Engine*>(user);
                const double sea = e.world->shore().empty() ? -1e9 : world::kSeaLevel + double{e.sea.model(e.world->shore(), e.fields.weather()).reach};
                const auto river = e.world->rivers().at(x, z);
                return river.water ? std::max(sea, river.level) : sea;
            }, [](void* user, double x, double z) {
                const auto p = static_cast<Engine*>(user)->water_at(x, z);
                return PhysicsWorld::WaterSurface{p.height, p.normal, p.velocity, p.depth > 0.0f};
            }, &engine);
        auto stepped = engine.physics.step(engine.scene, fixed_dt, engine.world ? +ready : nullptr, engine.world.get());
        if (stepped) engine.fields.step(fixed_dt);
        return stepped;
    });
}
Sage2Result SAGE2_CDECL gp_physics_drain_contacts(Sage2Engine token, Sage2ContactEvent* out_events,
                                                  std::uint32_t capacity, std::uint32_t* out_count) noexcept {
    if (!out_count || (capacity > 0 && !out_events)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out_count = engine.physics.drain_contacts(std::span{out_events, capacity});
        return {};
    });
}
Sage2Result SAGE2_CDECL gp_physics_quiesce(Sage2Engine token) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
        engine.physics.quiesce();
        return {};
    });
}
Sage2Result SAGE2_CDECL gp_input_set(Sage2Engine token, const Sage2InputState* state) noexcept {
    if (!state || state->reserved0 != 0 || state->reserved1 != 0 || state->reserved2 != 0 ||
        !std::isfinite(state->move_x) || !std::isfinite(state->move_y) ||
        !std::isfinite(state->look_x) || !std::isfinite(state->look_y)) {
        return SAGE2_ERROR_ARGUMENT;
    }
    return access(token, [&](Engine& engine) -> Result<void> {
        engine.input = *state;
        return {};
    });
}
Sage2Result SAGE2_CDECL gp_input_get(Sage2Engine token, Sage2InputState* out_state) noexcept {
    if (!out_state) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out_state = engine.input;
        return {};
    });
}
Sage2Result SAGE2_CDECL gp_manifest_load(Sage2Engine token, Sage2StringView manifest_path,
                                         std::uint32_t* out_loaded_count) noexcept {
    if (manifest_path.reserved != 0 || !manifest_path.data || manifest_path.len == 0) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        const std::string_view sv{manifest_path.data, manifest_path.len};
        auto items = load_binary_manifest(engine.assets, sv);
        if (!items) return std::unexpected(items.error());
        if (out_loaded_count) *out_loaded_count = static_cast<std::uint32_t>(items->size());
        return {};
    });
}
Sage2Result SAGE2_CDECL gp_script_clear_registry(Sage2Engine token) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
        engine.script_types.clear();
        return {};
    });
}
Sage2Result SAGE2_CDECL gp_script_register_type(Sage2Engine token, const Sage2ScriptTypeDesc* desc,
                                                const Sage2PropertyDesc* props,
                                                std::uint32_t prop_count) noexcept {
    if (!desc || (prop_count > 0 && !props) || desc->property_count != prop_count || prop_count > 128u) {
        return SAGE2_ERROR_ARGUMENT;
    }
    return access(token, [&](Engine& engine) -> Result<void> {
        RegisteredScriptType entry{};
        entry.desc = *desc;
        entry.desc.name[31] = '\0';
        entry.props.resize(prop_count);
        entry.values.resize(prop_count);
        for (std::uint32_t i = 0; i < prop_count; ++i) {
            entry.props[i] = props[i];
            entry.props[i].name[31] = '\0';
            const auto key = prop_persist_key(entry.desc.name, entry.props[i].name);
            const auto it = engine.persisted_props.find(key);
            entry.values[i] = (it != engine.persisted_props.end()) ? it->second : entry.props[i].default_value;
        }
        for (auto& existing : engine.script_types) {
            if (existing.desc.type_id == entry.desc.type_id) {
                existing = std::move(entry);
                return {};
            }
        }
        engine.script_types.push_back(std::move(entry));
        return {};
    });
}
Sage2Result SAGE2_CDECL gp_script_type_count(Sage2Engine token, std::uint32_t* out_count) noexcept {
    if (!out_count) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out_count = static_cast<std::uint32_t>(engine.script_types.size());
        return {};
    });
}
Sage2Result SAGE2_CDECL gp_script_get_type(Sage2Engine token, std::uint32_t index,
                                           Sage2ScriptTypeDesc* out_desc) noexcept {
    if (!out_desc) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        if (index >= engine.script_types.size()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
        *out_desc = engine.script_types[index].desc;
        return {};
    });
}
Sage2Result SAGE2_CDECL gp_script_get_property(Sage2Engine token, std::uint32_t type_id,
                                               std::uint32_t prop_index,
                                               Sage2PropertyDesc* out_desc) noexcept {
    if (!out_desc) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        for (const auto& t : engine.script_types) {
            if (t.desc.type_id == type_id) {
                if (prop_index >= t.props.size()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
                *out_desc = t.props[prop_index];
                return {};
            }
        }
        return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    });
}
Sage2Result SAGE2_CDECL gp_script_property_get_f32(Sage2Engine token, std::uint32_t type_id,
                                                   std::uint32_t prop_index,
                                                   float* out_value) noexcept {
    if (!out_value) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        for (const auto& t : engine.script_types) {
            if (t.desc.type_id == type_id) {
                if (prop_index >= t.values.size()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
                *out_value = t.values[prop_index];
                return {};
            }
        }
        return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    });
}
Sage2Result SAGE2_CDECL gp_script_property_set_f32(Sage2Engine token, std::uint32_t type_id,
                                                   std::uint32_t prop_index, float value) noexcept {
    if (!std::isfinite(value)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        for (auto& t : engine.script_types) {
            if (t.desc.type_id == type_id) {
                if (prop_index >= t.values.size()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
                const auto& p = t.props[prop_index];
                const float clamped = std::clamp(value, p.min_value, p.max_value);
                t.values[prop_index] = clamped;
                engine.persisted_props[prop_persist_key(t.desc.name, p.name)] = clamped;
                return {};
            }
        }
        return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    });
}

// ------------------------------------------------------------------ M3 Viewport Picking & Gizmo API
Sage2Result SAGE2_CDECL vp_overlay_get(Sage2Engine token, Sage2ViewportOverlay* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        *out = engine.renderer->viewport_overlay();
        return {};
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL vp_overlay_set(Sage2Engine token, const Sage2ViewportOverlay* value) noexcept {
    if (!value) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return engine.renderer->set_viewport_overlay(*value);
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL vp_pick_ray(Sage2Engine token, float norm_x, float norm_y, float aspect,
                                    Sage2PickResult* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        const auto hit = engine.renderer->pick_ray(engine.assets, engine.scene, norm_x, norm_y, aspect);
        if (!hit) return std::unexpected(hit.error());
        *out = {hit->entity, {static_cast<float>(hit->position.x), static_cast<float>(hit->position.y), static_cast<float>(hit->position.z)}, hit->normal, hit->distance, hit->gizmo_axis};
        return {};
#else
        (void)engine; (void)norm_x; (void)norm_y; (void)aspect; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL vp_gizmo_drag(Sage2Engine token, Sage2Entity entity,
                                      std::uint32_t mode, std::uint32_t axis,
                                      float prev_nx, float prev_ny, float cur_nx, float cur_ny,
                                      float aspect, Sage2Transform* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        const auto t = engine.renderer->gizmo_drag(engine.assets, engine.scene, entity, mode, axis, prev_nx, prev_ny, cur_nx, cur_ny, aspect);
        if (!t) return std::unexpected(t.error());
        *out = {{static_cast<float>(t->position.x), static_cast<float>(t->position.y), static_cast<float>(t->position.z)}, t->rotation, t->scale};
        return {};
#else
        (void)engine; (void)entity; (void)mode; (void)axis; (void)prev_nx; (void)prev_ny;
        (void)cur_nx; (void)cur_ny; (void)aspect; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL vp_pick_ray_world(Sage2Engine token, float norm_x, float norm_y, float aspect,
                                          Sage2WorldPickResult* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        const auto picked = engine.renderer->pick_ray(engine.assets, engine.scene, norm_x, norm_y, aspect);
        if (!picked) return std::unexpected(picked.error());
        *out = *picked;
        if (!engine.world || out->hit == SAGE2_PICK_GIZMO) return {}; // handles draw over the ground
        const auto eye = engine.renderer->eye();
        const auto dir = engine.renderer->view_ray(norm_x, norm_y, aspect);
        // An entity standing on the ground touches it: the ground has to be clearly in front to win.
        const bool on_entity = out->hit == SAGE2_PICK_ENTITY;
        const float far = std::min(engine.renderer->camera().far_plane, 20000.0f);
        const float reach = on_entity ? std::max(out->distance - 0.05f - out->distance * 0.002f, 0.0f) : far;
        world::GroundHit ground{};
        bool found = engine.world->raycast_ground({eye.x, eye.y, eye.z}, dir, reach, ground);
        PhysicsWorld::RayHit solid{};
        if (reach > 0.0f && engine.physics.raycast(eye, dir, reach, solid) && solid.entity == SAGE2_INVALID_ENTITY && (!found || solid.distance < ground.distance)) {
            ground = {{solid.position.x, solid.position.y, solid.position.z}, solid.normal, solid.distance};
            found = true;
        }
        if (found) *out = {SAGE2_INVALID_ENTITY, {ground.position.x, ground.position.y, ground.position.z}, {ground.normal.x, ground.normal.y, ground.normal.z},
                           ground.distance, SAGE2_GIZMO_AXIS_NONE, SAGE2_PICK_WORLD};
        return {};
#else
        (void)engine; (void)norm_x; (void)norm_y; (void)aspect; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL vp_gizmo_drag_world(Sage2Engine token, Sage2Entity entity,
                                            std::uint32_t mode, std::uint32_t axis,
                                            float prev_nx, float prev_ny, float cur_nx, float cur_ny,
                                            float aspect, Sage2WorldTransform* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return copy_result(engine.renderer->gizmo_drag(engine.assets, engine.scene, entity, mode, axis,
                                                       prev_nx, prev_ny, cur_nx, cur_ny, aspect), out);
#else
        (void)engine; (void)entity; (void)mode; (void)axis; (void)prev_nx; (void)prev_ny;
        (void)cur_nx; (void)cur_ny; (void)aspect; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
// ------------------------------------------------------------------ M4 Physical Atmosphere API
Sage2Result SAGE2_CDECL atmo_settings_get(Sage2Engine token, Sage2AtmosphereSettings* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        *out = engine.renderer->atmosphere_settings();
        return {};
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL atmo_settings_set(Sage2Engine token, const Sage2AtmosphereSettings* value) noexcept {
    if (!value) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return engine.renderer->set_atmosphere_settings(*value);
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL atmo_evaluate_sky_cpu(const Sage2AtmosphereSettings* settings,
                                              const Sage2Vec3* view_dir,
                                              Sage2AtmosphereSample* out_sample) noexcept {
    if (!settings || !view_dir || !out_sample || !render::validate_atmosphere_settings(*settings)) {
        return SAGE2_ERROR_ARGUMENT;
    }
    if (!std::isfinite(view_dir->x) || !std::isfinite(view_dir->y) || !std::isfinite(view_dir->z)) {
        return SAGE2_ERROR_ARGUMENT;
    }
    const math::Vec3 dir{view_dir->x, view_dir->y, view_dir->z};
    if (math::dot(dir, dir) < 1e-10f) return SAGE2_ERROR_ARGUMENT;
    *out_sample = render::evaluate_sky_cpu(*settings, dir);
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL atmo_evaluate_transmittance_cpu(const Sage2AtmosphereSettings* settings,
                                                        float altitude_km, float cos_zenith,
                                                        Sage2Vec3* out_transmittance) noexcept {
    if (!settings || !out_transmittance || !render::validate_atmosphere_settings(*settings) ||
        !std::isfinite(altitude_km) || !std::isfinite(cos_zenith) ||
        altitude_km < 0.0f || altitude_km > settings->atmosphere_thickness_km ||
        cos_zenith < -1.0f || cos_zenith > 1.0f) {
        return SAGE2_ERROR_ARGUMENT;
    }
    const float sin_z = std::sqrt(std::max(0.0f, 1.0f - cos_zenith * cos_zenith));
    const math::Vec3 origin{0.0f, settings->planet_radius_km + altitude_km, 0.0f};
    const math::Vec3 dir{sin_z, cos_zenith, 0.0f};
    const math::Vec3 tr = render::compute_sun_transmittance(origin, dir, *settings);
    *out_transmittance = {tr.x, tr.y, tr.z};
    return SAGE2_OK;
}

// ------------------------------------------------------------------ M4 Cubic Bezier & RMF Spline API
Sage2Result SAGE2_CDECL sp_create_from_anchors(Sage2Engine token, const Sage2Vec3* anchors,
                                               std::uint32_t anchor_count,
                                               const Sage2SplineDesc* desc,
                                               Sage2SplineId* out_spline) noexcept {
    if (!anchors || anchor_count < 2 || anchor_count > 4096 || !desc || !out_spline) return SAGE2_ERROR_ARGUMENT;
    if (desc->closed > 1u || desc->flip_normals > 1u || desc->reserved1 != 0u || desc->reserved2 != 0u ||
        !std::isfinite(desc->spacing) || desc->spacing <= 0.0f ||
        !std::isfinite(desc->auto_control_length) || desc->auto_control_length <= 0.0f || desc->auto_control_length > 1.0f ||
        !std::isfinite(desc->global_twist_deg)) {
        return SAGE2_ERROR_ARGUMENT;
    }
    std::vector<math::Vec3> pts(anchor_count);
    for (std::uint32_t i = 0; i < anchor_count; ++i) {
        if (!std::isfinite(anchors[i].x) || !std::isfinite(anchors[i].y) || !std::isfinite(anchors[i].z)) {
            return SAGE2_ERROR_ARGUMENT;
        }
        pts[i] = {anchors[i].x, anchors[i].y, anchors[i].z};
    }
    return access(token, [&](Engine& engine) -> Result<void> {
        if (engine.next_spline_id == UINT64_MAX) return std::unexpected(SAGE2_ERROR_CAPACITY);
        auto bz = geom::BezierSpline::from_anchors_auto(pts, desc->closed != 0u, desc->auto_control_length);
        auto baked = geom::bake_spline_uniform(bz, desc->spacing, desc->global_twist_deg, desc->flip_normals != 0u);
        if (!baked.valid()) return std::unexpected(SAGE2_ERROR_ARGUMENT);
        const Sage2SplineId id = engine.next_spline_id++;
        engine.splines.emplace(id, std::move(baked));
        *out_spline = id;
        return {};
    });
}
Sage2Result SAGE2_CDECL sp_destroy(Sage2Engine token, Sage2SplineId spline) noexcept {
    if (spline == SAGE2_INVALID_SPLINE) return SAGE2_ERROR_HANDLE;
    return access(token, [&](Engine& engine) -> Result<void> {
        if (engine.splines.erase(spline) == 0) return std::unexpected(SAGE2_ERROR_HANDLE);
        return {};
    });
}
Sage2Result SAGE2_CDECL sp_bounds_get(Sage2Engine token, Sage2SplineId spline, Sage2SplineBounds* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        const auto it = engine.splines.find(spline);
        if (it == engine.splines.end()) return std::unexpected(SAGE2_ERROR_HANDLE);
        const auto& b = it->second;
        out->min_pt = {b.bounds.min_pt.x, b.bounds.min_pt.y, b.bounds.min_pt.z};
        out->total_length = b.total_length;
        out->max_pt = {b.bounds.max_pt.x, b.bounds.max_pt.y, b.bounds.max_pt.z};
        out->sample_count = static_cast<std::uint32_t>(b.points.size());
        return {};
    });
}
Sage2Result SAGE2_CDECL sp_sample_distance(Sage2Engine token, Sage2SplineId spline, float distance,
                                           std::uint32_t wrap_mode, Sage2SplineSample* out) noexcept {
    if (!out || !std::isfinite(distance) || wrap_mode > SAGE2_SPLINE_WRAP_REVERSE) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        const auto it = engine.splines.find(spline);
        if (it == engine.splines.end()) return std::unexpected(SAGE2_ERROR_HANDLE);
        *out = it->second.sample_at_distance(distance, wrap_mode);
        return {};
    });
}
Sage2Result SAGE2_CDECL sp_sample_time(Sage2Engine token, Sage2SplineId spline, float t,
                                       std::uint32_t wrap_mode, Sage2SplineSample* out) noexcept {
    if (!out || !std::isfinite(t) || wrap_mode > SAGE2_SPLINE_WRAP_REVERSE) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        const auto it = engine.splines.find(spline);
        if (it == engine.splines.end()) return std::unexpected(SAGE2_ERROR_HANDLE);
        *out = it->second.sample_at_time(t, wrap_mode);
        return {};
    });
}
Sage2Result SAGE2_CDECL sp_closest_point(Sage2Engine token, Sage2SplineId spline,
                                         const Sage2Vec3* query, Sage2SplineSample* out) noexcept {
    if (!query || !out || !std::isfinite(query->x) || !std::isfinite(query->y) || !std::isfinite(query->z)) {
        return SAGE2_ERROR_ARGUMENT;
    }
    return access(token, [&](Engine& engine) -> Result<void> {
        const auto it = engine.splines.find(spline);
        if (it == engine.splines.end()) return std::unexpected(SAGE2_ERROR_HANDLE);
        *out = it->second.closest_point({query->x, query->y, query->z});
        return {};
    });
}
Sage2Result SAGE2_CDECL sp_create_mesh_asset(Sage2Engine token, Sage2SplineId spline, Sage2AssetGuid guid,
                                             const Sage2SplineExtrudeDesc* desc, Sage2AssetHandle* out_mesh) noexcept {
    if (!desc || !out_mesh || desc->kind > SAGE2_SPLINE_EXTRUDE_TUBE || desc->cap_ends > 1u || desc->reserved != 0u ||
        !std::isfinite(desc->width_or_radius) || desc->width_or_radius <= 1e-4f ||
        !std::isfinite(desc->uv_scale) || desc->uv_scale <= 1e-4f ||
        (desc->kind == SAGE2_SPLINE_EXTRUDE_ROAD && (!std::isfinite(desc->thickness) || desc->thickness <= 1e-4f))) {
        return SAGE2_ERROR_ARGUMENT;
    }
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        const auto it = engine.splines.find(spline);
        if (it == engine.splines.end()) return std::unexpected(SAGE2_ERROR_HANDLE);
        std::vector<render::GpuTriangle> tris = (desc->kind == SAGE2_SPLINE_EXTRUDE_ROAD)
            ? geom::extrude_road_mesh(it->second, desc->width_or_radius, desc->thickness, desc->uv_scale, desc->cap_ends != 0u)
            : geom::extrude_tube_mesh(it->second, desc->width_or_radius,
                                      desc->radial_segments >= 3u ? desc->radial_segments : 12u,
                                      desc->uv_scale, desc->cap_ends != 0u);
        if (tris.empty()) return std::unexpected(SAGE2_ERROR_ARGUMENT);
        return copy_result(engine.renderer->create_custom_mesh(engine.assets, guid, 0x53504C4EULL, std::move(tris)), out_mesh);
#else
        (void)engine; (void)spline; (void)guid; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL sp_evaluate_cubic_cpu(const Sage2Vec3* p0, const Sage2Vec3* p1,
                                              const Sage2Vec3* p2, const Sage2Vec3* p3,
                                              float t, Sage2Vec3* out_pos, Sage2Vec3* out_tangent) noexcept {
    if (!p0 || !p1 || !p2 || !p3 || !out_pos || !std::isfinite(t)) return SAGE2_ERROR_ARGUMENT;
    const math::Vec3 v0{p0->x, p0->y, p0->z}, v1{p1->x, p1->y, p1->z}, v2{p2->x, p2->y, p2->z}, v3{p3->x, p3->y, p3->z};
    const math::Vec3 p = geom::cubic_eval(v0, v1, v2, v3, t);
    *out_pos = {p.x, p.y, p.z};
    if (out_tangent) {
        const math::Vec3 d = geom::cubic_deriv(v0, v1, v2, v3, t);
        *out_tangent = {d.x, d.y, d.z};
    }
    return SAGE2_OK;
}

// ------------------------------------------------------------------ M4 2D SDF Overlay & GPU Vector Text API
void rebuild_packed_font_curves(Engine& engine) {
    engine.packed_font_curves.clear();
    for (auto& [id, entry] : engine.fonts) {
        (void)id;
        entry.curve_base = static_cast<std::uint32_t>(engine.packed_font_curves.size());
        engine.packed_font_curves.insert(engine.packed_font_curves.end(),
                                         entry.font.curves.begin(), entry.font.curves.end());
    }
    ++engine.font_curves_revision;
}

Sage2Result SAGE2_CDECL ov_load_font_file(Sage2Engine token, Sage2StringView path, Sage2FontId* out_font) noexcept {
    if (!out_font || !valid_string_view(path) || path.len == 0) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        if (engine.next_font_id == UINT64_MAX) return std::unexpected(SAGE2_ERROR_CAPACITY);
        auto parsed = render::parse_truetype_file({path.data, path.len});
        if (!parsed) {
            engine.graphics_diagnostic = parsed.error();
            return std::unexpected(SAGE2_ERROR_ARGUMENT);
        }
        const Sage2FontId id = engine.next_font_id++;
        Engine::LoadedFont entry{};
        entry.curve_base = static_cast<std::uint32_t>(engine.packed_font_curves.size());
        engine.packed_font_curves.insert(engine.packed_font_curves.end(),
                                         parsed->curves.begin(), parsed->curves.end());
        entry.font = std::move(*parsed);
        engine.fonts.emplace(id, std::move(entry));
        ++engine.font_curves_revision;
        *out_font = id;
        return {};
    });
}
Sage2Result SAGE2_CDECL ov_load_font_memory(Sage2Engine token, const std::uint8_t* bytes,
                                            std::uint32_t byte_len, Sage2FontId* out_font) noexcept {
    if (!bytes || byte_len == 0 || !out_font) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        if (engine.next_font_id == UINT64_MAX) return std::unexpected(SAGE2_ERROR_CAPACITY);
        auto parsed = render::parse_truetype_memory(std::span{bytes, byte_len});
        if (!parsed) {
            engine.graphics_diagnostic = parsed.error();
            return std::unexpected(SAGE2_ERROR_ARGUMENT);
        }
        const Sage2FontId id = engine.next_font_id++;
        Engine::LoadedFont entry{};
        entry.curve_base = static_cast<std::uint32_t>(engine.packed_font_curves.size());
        engine.packed_font_curves.insert(engine.packed_font_curves.end(),
                                         parsed->curves.begin(), parsed->curves.end());
        entry.font = std::move(*parsed);
        engine.fonts.emplace(id, std::move(entry));
        ++engine.font_curves_revision;
        *out_font = id;
        return {};
    });
}
Sage2Result SAGE2_CDECL ov_destroy_font(Sage2Engine token, Sage2FontId font) noexcept {
    if (font == SAGE2_INVALID_FONT) return SAGE2_ERROR_HANDLE;
    return access(token, [&](Engine& engine) -> Result<void> {
        if (engine.fonts.erase(font) == 0) return std::unexpected(SAGE2_ERROR_HANDLE);
        engine.overlay_glyphs.clear();
        rebuild_packed_font_curves(engine);
        return {};
    });
}
Sage2Result SAGE2_CDECL ov_font_metrics(Sage2Engine token, Sage2FontId font, Sage2FontMetrics* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        const auto it = engine.fonts.find(font);
        if (it == engine.fonts.end()) return std::unexpected(SAGE2_ERROR_HANDLE);
        *out = it->second.font.metrics();
        return {};
    });
}
Sage2Result SAGE2_CDECL ov_clear(Sage2Engine token) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
        engine.overlay_shapes.clear();
        engine.overlay_glyphs.clear();
        return {};
    });
}
Sage2Result SAGE2_CDECL ov_push_shape(Sage2Engine token, const Sage2OverlayShape* shape) noexcept {
    if (!shape || shape->type > SAGE2_OVERLAY_LINE || shape->flags != 0u ||
        !std::isfinite(shape->param0) || !std::isfinite(shape->param1) ||
        !std::isfinite(shape->a[0]) || !std::isfinite(shape->a[1]) ||
        !std::isfinite(shape->b[0]) || !std::isfinite(shape->b[1])) {
        return SAGE2_ERROR_ARGUMENT;
    }
    for (int i = 0; i < 4; ++i) {
        if (!std::isfinite(shape->color[i]) || !std::isfinite(shape->clip_min_max[i])) return SAGE2_ERROR_ARGUMENT;
    }
    return access(token, [&](Engine& engine) -> Result<void> {
        if (engine.overlay_shapes.size() >= 65536u) return std::unexpected(SAGE2_ERROR_CAPACITY);
        engine.overlay_shapes.push_back(*shape);
        return {};
    });
}
Sage2Result SAGE2_CDECL ov_push_text(Sage2Engine token, const Sage2OverlayTextDesc* desc,
                                     Sage2StringView utf8_text) noexcept {
    if (!desc || !valid_string_view(utf8_text) || desc->align > SAGE2_TEXT_ALIGN_RIGHT || desc->reserved != 0u ||
        !std::isfinite(desc->x) || !std::isfinite(desc->y) ||
        !std::isfinite(desc->font_size_px) || desc->font_size_px <= 0.0f ||
        !std::isfinite(desc->max_width_px) || desc->max_width_px < 0.0f) {
        return SAGE2_ERROR_ARGUMENT;
    }
    for (int i = 0; i < 4; ++i) {
        if (!std::isfinite(desc->color[i])) return SAGE2_ERROR_ARGUMENT;
    }
    return access(token, [&](Engine& engine) -> Result<void> {
        const auto it = engine.fonts.find(desc->font);
        if (it == engine.fonts.end()) return std::unexpected(SAGE2_ERROR_HANDLE);
        if (utf8_text.len == 0) return {};
        render::layout_vector_text(it->second.font, *desc, {utf8_text.data, utf8_text.len},
                                   it->second.curve_base, engine.overlay_glyphs);
        return {};
    });
}
Sage2Result SAGE2_CDECL ov_measure_text(Sage2Engine token, Sage2FontId font, float font_size_px,
                                        Sage2StringView utf8_text, float* out_w, float* out_h) noexcept {
    if (!valid_string_view(utf8_text) || !out_w || !out_h || !std::isfinite(font_size_px) || font_size_px <= 0.0f) {
        return SAGE2_ERROR_ARGUMENT;
    }
    return access(token, [&](Engine& engine) -> Result<void> {
        const auto it = engine.fonts.find(font);
        if (it == engine.fonts.end()) return std::unexpected(SAGE2_ERROR_HANDLE);
        const std::string_view sv = utf8_text.len ? std::string_view{utf8_text.data, utf8_text.len} : std::string_view{};
        render::measure_vector_text(it->second.font, font_size_px, sv, *out_w, *out_h);
        return {};
    });
}
Sage2Result SAGE2_CDECL ov_stats_get(Sage2Engine token, std::uint32_t* out_shapes,
                                     std::uint32_t* out_glyphs) noexcept {
    if (!out_shapes || !out_glyphs) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out_shapes = static_cast<std::uint32_t>(engine.overlay_shapes.size());
        *out_glyphs = static_cast<std::uint32_t>(engine.overlay_glyphs.size());
        return {};
    });
}

// ------------------------------------------------------------------ M5 Telemetry API (editor-agnostic)
Sage2Result SAGE2_CDECL tel_job_stats(Sage2Engine token, Sage2JobStats* out_stats) noexcept {
    if (!out_stats) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out_stats = engine.jobs.stats();
        return {};
    });
}
Sage2Result SAGE2_CDECL tel_frame_pacing(Sage2Engine token, Sage2FramePacingStats* out_stats) noexcept {
    if (!out_stats) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out_stats = engine.profiler.pacing_stats();
        return {};
    });
}
Sage2Result SAGE2_CDECL tel_memory_stats(Sage2Engine token, Sage2MemoryStats* out_stats) noexcept {
    if (!out_stats) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out_stats = Sage2MemoryStats{};
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) *out_stats = engine.renderer->memory_stats();
#else
        (void)engine;
#endif
        return {};
    });
}
Sage2Result SAGE2_CDECL tel_render_graph_stats(Sage2Engine token, Sage2RenderGraphStats* out_stats) noexcept {
    if (!out_stats) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out_stats = Sage2RenderGraphStats{};
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) *out_stats = engine.renderer->render_graph_stats();
#else
        (void)engine;
#endif
        return {};
    });
}
Sage2Result SAGE2_CDECL tel_queue_caps(Sage2Engine token, Sage2QueueCaps* out_caps) noexcept {
    if (!out_caps) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out_caps = Sage2QueueCaps{};
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) *out_caps = engine.renderer->queue_caps();
#else
        (void)engine;
#endif
        return {};
    });
}
Sage2Result SAGE2_CDECL tel_pass_timings(Sage2Engine token, Sage2GpuPassTiming* out_passes,
                                         std::uint32_t capacity, std::uint32_t* out_required) noexcept {
    if (!out_required || (!out_passes && capacity)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        std::vector<Sage2GpuPassTiming> items;
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) items = engine.renderer->pass_timings();
#else
        (void)engine;
#endif
        return snapshot_copy(items, out_passes, capacity, out_required);
    });
}
Sage2Result copy_string_out(const std::string& text, char* out_buf, std::uint32_t capacity, std::uint32_t* out_required) noexcept {
    const auto needed = static_cast<std::uint32_t>(text.size() + 1u);
    if (!out_buf && capacity == 0u) { *out_required = needed; return SAGE2_OK; }
    if (capacity < needed) { *out_required = needed; return SAGE2_ERROR_BUFFER_SIZE; }
    std::memcpy(out_buf, text.c_str(), needed);
    *out_required = needed;
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL tel_export_trace_json(Sage2Engine token, char* out_buf,
                                              std::uint32_t capacity, std::uint32_t* out_required) noexcept {
    if (!out_required || (!out_buf && capacity)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        const std::string json = engine.profiler.export_chrome_trace_json();
        const Sage2Result r = copy_string_out(json, out_buf, capacity, out_required);
        return r == SAGE2_OK ? Result<void>{} : std::unexpected(r);
    });
}
Sage2Result SAGE2_CDECL tel_export_graph_json(Sage2Engine token, char* out_buf,
                                              std::uint32_t capacity, std::uint32_t* out_required) noexcept {
    if (!out_required || (!out_buf && capacity)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        std::string json = "{}";
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) json = engine.renderer->export_graph_json();
#else
        (void)engine;
#endif
        const Sage2Result r = copy_string_out(json, out_buf, capacity, out_required);
        return r == SAGE2_OK ? Result<void>{} : std::unexpected(r);
    });
}
Sage2Result SAGE2_CDECL tel_reset_pacing(Sage2Engine token) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
        engine.profiler.reset_pacing();
        return {};
    });
}

// ------------------------------------------------------------------ M6 Visibility Buffer C11 API
Sage2Result SAGE2_CDECL vb_settings_get(Sage2Engine token, Sage2VisBufSettings* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) { *out = engine.renderer->visbuf_settings(); return {}; }
#endif
        *out = engine.visbuf_cpu.settings();
        return {};
    });
}
Sage2Result SAGE2_CDECL vb_settings_set(Sage2Engine token, const Sage2VisBufSettings* s) noexcept {
    if (!s) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) return engine.renderer->set_visbuf_settings(*s);
#endif
        engine.visbuf_cpu.set_settings(*s);
        return {};
    });
}
Sage2Result SAGE2_CDECL vb_stats_get(Sage2Engine token, Sage2VisBufStats* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) { *out = engine.renderer->visbuf_stats(); return {}; }
#endif
        *out = engine.visbuf_cpu.stats();
        return {};
    });
}
Sage2Result SAGE2_CDECL vb_set_streaming_foci(Sage2Engine token, const Sage2Vec3* foci, std::uint32_t count) noexcept {
    if (!foci && count > 0u) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        const std::span<const Sage2Vec3> sp{foci, count};
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) return engine.renderer->set_visbuf_streaming_foci(sp);
#endif
        engine.visbuf_cpu.set_streaming_foci(sp);
        return {};
    });
}
Sage2Result SAGE2_CDECL vb_decal_clear(Sage2Engine token) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) { engine.renderer->visbuf_decal_clear(); return {}; }
#endif
        engine.visbuf_cpu.clear_decals();
        return {};
    });
}
Sage2Result SAGE2_CDECL vb_decal_add(Sage2Engine token, const Sage2DecalDesc* decal) noexcept {
    if (!decal) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) return engine.renderer->visbuf_decal_add(*decal);
#endif
        return engine.visbuf_cpu.add_decal(*decal) ? Result<void>{} : std::unexpected(SAGE2_ERROR_CAPACITY);
    });
}
Sage2Result SAGE2_CDECL vb_cook_mesh(Sage2Engine token, Sage2AssetHandle mesh, std::uint32_t* out_pages) noexcept {
    if (!out_pages) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) {
            auto r = engine.renderer->visbuf_cook_mesh(engine.assets, mesh);
            if (!r) return std::unexpected(r.error());
            *out_pages = *r;
            return {};
        }
#else
        (void)engine; (void)mesh;
#endif
        return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    });
}
Sage2Result SAGE2_CDECL vb_build_courtyard(Sage2Engine token, std::uint32_t target_millions) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) return engine.renderer->visbuf_build_courtyard_showcase(target_millions);
#endif
        (void)engine.visbuf_cpu.build_courtyard_showcase(target_millions);
        return {};
    });
}
Sage2Result SAGE2_CDECL vb_page_snapshot(Sage2Engine token, Sage2ClusterPageInfo* out_pages,
                                         std::uint32_t capacity, std::uint32_t* out_required) noexcept {
    if (!out_required || (!out_pages && capacity)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        std::vector<Sage2ClusterPageInfo> items;
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) items = engine.renderer->visbuf_page_snapshot();
        else
#endif
            engine.visbuf_cpu.page_snapshot(items);
        return snapshot_copy(items, out_pages, capacity, out_required);
    });
}
Sage2Result SAGE2_CDECL lt_caps_get(Sage2Engine token, Sage2LightingCaps* out_caps) noexcept {
    if (!out_caps) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) { *out_caps = engine.renderer->lighting_caps(); return {}; }
#endif
        *out_caps = engine.lighting_cpu.caps();
        return {};
    });
}
Sage2Result SAGE2_CDECL lt_settings_get(Sage2Engine token, Sage2LightingSettings* out_settings) noexcept {
    if (!out_settings) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) { *out_settings = engine.renderer->lighting_settings(); return {}; }
#endif
        *out_settings = engine.lighting_cpu.settings();
        return {};
    });
}
Sage2Result SAGE2_CDECL lt_settings_set(Sage2Engine token, const Sage2LightingSettings* settings) noexcept {
    if (!settings) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) return engine.renderer->set_lighting_settings(*settings);
#endif
        engine.lighting_cpu.set_settings(*settings);
        return {};
    });
}
Sage2Result SAGE2_CDECL lt_stats_get(Sage2Engine token, Sage2LightingStats* out_stats) noexcept {
    if (!out_stats) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) { *out_stats = engine.renderer->lighting_stats(); return {}; }
#endif
        *out_stats = engine.lighting_cpu.stats();
        return {};
    });
}
Sage2Result SAGE2_CDECL lt_set_rt_enabled(Sage2Engine token, std::uint32_t enabled) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) return engine.renderer->set_lighting_rt_enabled(enabled != 0u);
#endif
        engine.lighting_cpu.set_rt_enabled(enabled != 0u);
        return {};
    });
}
Sage2Result SAGE2_CDECL lt_light_clear(Sage2Engine token) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) { engine.renderer->lighting_light_clear(); return {}; }
#endif
        engine.lighting_cpu.clear_lights();
        return {};
    });
}
Sage2Result SAGE2_CDECL lt_light_add(Sage2Engine token, const Sage2LightDesc* light) noexcept {
    if (!light) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) return engine.renderer->lighting_light_add(*light);
#endif
        return engine.lighting_cpu.add_light(*light) ? Result<void>{} : std::unexpected(SAGE2_ERROR_CAPACITY);
    });
}
Sage2Result SAGE2_CDECL lt_build_firelit_courtyard(Sage2Engine token, std::uint32_t target_millions) noexcept {
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) {
            return engine.renderer->lighting_build_firelit_courtyard_showcase(engine.assets, engine.scene, target_millions);
        }
#endif
        (void)engine.visbuf_cpu.build_courtyard_showcase(target_millions);
        engine.lighting_cpu.populate_firelit_courtyard_lights();
        render::SceneProxyBvh bvh;
        engine.visbuf_cpu.build_proxy_bvh(bvh, true);
        engine.lighting_cpu.set_proxy_bvh(std::move(bvh));
        engine.lighting_cpu.bake_probes_now(math::normalize({0.35f, 0.25f, -0.88f}), 16.0f);
        return {};
    });
}
Sage2Result SAGE2_CDECL lt_compare_psnr_ssim(const std::uint8_t* rgb_a, const std::uint8_t* rgb_b,
                                             std::uint32_t width, std::uint32_t height,
                                             float* out_rmse, float* out_psnr_db, float* out_ssim) noexcept {
    if (!rgb_a || !rgb_b || width == 0u || height == 0u) return SAGE2_ERROR_ARGUMENT;
    float rmse = 0.0f, psnr = 0.0f, ssim = 0.0f;
    if (!render::compute_psnr_ssim_rgb8(rgb_a, rgb_b, width, height, rmse, psnr, ssim)) return SAGE2_ERROR_ARGUMENT;
    if (out_rmse) *out_rmse = rmse;
    if (out_psnr_db) *out_psnr_db = psnr;
    if (out_ssim) *out_ssim = ssim;
    return SAGE2_OK;
}

Sage2Result SAGE2_CDECL scene_import(Sage2Engine token, Sage2AssetGuid guid, Sage2StringView path,
                                     float meters_per_unit, Sage2Entity* output) noexcept {
    if (!output || !valid_string_view(path) || !path.len || !guid || !std::isfinite(meters_per_unit) || meters_per_unit<=0)
        return SAGE2_ERROR_ARGUMENT;
    return access(token,[&](Engine& engine)->Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return copy_result(engine.renderer->import_gltf_scene(engine.assets,engine.scene,guid,{path.data,path.len},meters_per_unit),output);
#else
        (void)engine; return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED);
#endif
    });
}
Sage2Result SAGE2_CDECL scene_nodes(Sage2Engine token,Sage2Entity root,Sage2SceneNode* output,
                                    std::uint32_t capacity,std::uint32_t* required) noexcept {
    if (!required || (!output && capacity)) return SAGE2_ERROR_ARGUMENT;
    return access(token,[&](Engine& engine)->Result<void> {
        auto& registry=engine.scene.registry();
        if (root!=SAGE2_INVALID_ENTITY && (!registry.valid(root) || !registry.all_of<ImportAssets>(root)))
            return std::unexpected(SAGE2_ERROR_HANDLE);
        std::vector<Sage2SceneNode> items;
        for (auto entity : registry.view<Transform>()) {
            const auto* imported=registry.try_get<ImportedNode>(entity);
            if (root!=SAGE2_INVALID_ENTITY && (!imported || imported->root!=root)) continue;
            Sage2SceneNode item{};
            item.entity=entity; item.parent=engine.scene.parent(entity);
            item.node_index=imported ? imported->node_index : UINT32_MAX;
            item.primitive_index=imported ? imported->primitive_index : UINT32_MAX;
            const auto local=engine.scene.local_matrix(entity),world=engine.scene.world_matrix(entity);
            std::copy(std::begin(local.m),std::end(local.m),item.local_matrix);
            std::copy(std::begin(world.m),std::end(world.m),item.world_matrix);
            items.push_back(item);
        }
        return snapshot_copy(items,output,capacity,required);
    });
}
Sage2Result SAGE2_CDECL scene_parent(Sage2Engine token,Sage2Entity entity,Sage2Entity parent) noexcept {
    return access(token,[&](Engine& engine){ return engine.scene.set_parent(entity,parent); });
}
Sage2Result SAGE2_CDECL scene_metadata_set(Sage2Engine token,Sage2Entity entity,Sage2StringView text) noexcept {
    if (!valid_string_view(text) || text.len>1048576) return SAGE2_ERROR_ARGUMENT;
    return access(token,[&](Engine& engine)->Result<void> {
        auto& registry=engine.scene.registry();
        if (!registry.valid(entity)) return std::unexpected(SAGE2_ERROR_HANDLE);
        registry.emplace_or_replace<ImportMetadata>(entity,std::string{text.data ? text.data : "",text.len});
        return {};
    });
}
Sage2Result SAGE2_CDECL scene_metadata_read(Sage2Engine token,Sage2Entity entity,char* output,
                                            std::uint32_t capacity,std::uint32_t* required) noexcept {
    if (!required || (!output && capacity)) return SAGE2_ERROR_ARGUMENT;
    return access(token,[&](Engine& engine)->Result<void> {
        auto& registry=engine.scene.registry();
        if (!registry.valid(entity)) return std::unexpected(SAGE2_ERROR_HANDLE);
        const auto* meta=registry.try_get<ImportMetadata>(entity);
        if (!meta) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
        const auto size=static_cast<std::uint32_t>(meta->json.size()+1);
        if (!output && !capacity) { *required=size; return {}; }
        if (capacity<size) return std::unexpected(SAGE2_ERROR_BUFFER_SIZE);
        std::memcpy(output,meta->json.c_str(),size); *required=size; return {};
    });
}
Sage2Result SAGE2_CDECL scene_tags_get(Sage2Engine token,Sage2Entity entity,Sage2SceneTags* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    return access(token,[&](Engine& engine)->Result<void> {
        const auto& registry=engine.scene.registry();
        if (!registry.valid(entity)) return std::unexpected(SAGE2_ERROR_HANDLE);
        const auto* value=registry.try_get<ImportedTags>(entity);
        if (!value) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
        *output=*value; return {};
    });
}
Sage2Result SAGE2_CDECL scene_tags_set(Sage2Engine token,Sage2Entity entity,const Sage2SceneTags* value) noexcept {
    if (!value || value->reserved || (value->flags&~3u) ||
        ((value->flags&SAGE2_SCENE_TAG_COLLIDER) && (value->collider_shape<1 || value->collider_shape>5)) ||
        ((value->flags&SAGE2_SCENE_TAG_LOD) && value->lod_tier>31)) return SAGE2_ERROR_ARGUMENT;
    return access(token,[&](Engine& engine)->Result<void> {
        auto& registry=engine.scene.registry();
        if (!registry.valid(entity)) return std::unexpected(SAGE2_ERROR_HANDLE);
        registry.emplace_or_replace<ImportedTags>(entity,*value); return {};
    });
}
Sage2Result SAGE2_CDECL scene_unload(Sage2Engine token,Sage2Entity root) noexcept {
    return access(token,[&](Engine& engine)->Result<void> {
        auto& registry=engine.scene.registry();
        if (!registry.valid(root) || !registry.all_of<ImportAssets>(root)) return std::unexpected(SAGE2_ERROR_HANDLE);
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) { if (auto ready=engine.renderer->idle();!ready) return ready; }
#endif
        const auto handles=registry.get<ImportAssets>(root).handles;
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) engine.renderer->release_import_textures(engine.assets,handles);
#endif
        std::vector<Sage2Entity> entities;
        for (auto entity : registry.view<ImportedNode>())
            if (registry.get<ImportedNode>(entity).root==root) entities.push_back(entity);
        const auto descendants=engine.scene.subtree(entities);
        for (auto entity : descendants)
            if (engine.physics.has_body(entity)) (void)engine.physics.remove_body(entity);
        engine.scene.destroy_many(entities);
        for (auto handle : handles) (void)engine.assets.erase(handle);
        return {};
    });
}

// ---- M9 world field bus --------------------------------------------------------
Sage2Result SAGE2_CDECL fd_target_set(Sage2Engine token, const Sage2WeatherTarget* value) noexcept {
    if (!value || !world::valid(*value)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> { engine.fields.set_target(*value); return {}; });
}
Sage2Result SAGE2_CDECL fd_state_get(Sage2Engine token, Sage2WeatherState* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> { *out = engine.fields.weather(); return {}; });
}
Sage2Result SAGE2_CDECL fd_state_set(Sage2Engine token, const Sage2WeatherState* value) noexcept {
    if (!value || !world::valid(*value)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> { engine.fields.set_state(*value); return {}; });
}
Sage2Result SAGE2_CDECL fd_advance(Sage2Engine token, float seconds) noexcept {
    if (!(seconds >= 0.0f && seconds <= 86400.0f)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> { engine.fields.advance(seconds); return {}; });
}
Sage2Result SAGE2_CDECL fd_sample(Sage2Engine token, const Sage2WorldPosition* p, Sage2FieldSample* out) noexcept {
    if (!p || !out || !(std::abs(p->x) < 1e9 && std::abs(p->y) < 1e9 && std::abs(p->z) < 1e9)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        const world::WorldPos at{p->x, p->y, p->z};
        *out = engine.fields.sample(at, engine.world ? engine.world->sample_surface(at).height : 0.0);
        return {};
    });
}
Sage2Result SAGE2_CDECL fd_impulses_add(Sage2Engine token, const Sage2FieldImpulse* list, std::uint32_t count) noexcept {
    if (count > SAGE2_FIELDS_MAX_IMPULSES || (count && !list)) return SAGE2_ERROR_ARGUMENT;
    for (std::uint32_t i = 0; i < count; ++i) if (!world::valid(list[i])) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> { engine.fields.add({list, count}); return {}; });
}
Sage2Result SAGE2_CDECL fd_settings_get(Sage2Engine token, Sage2FieldSettings* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> { *out = engine.fields.settings(); return {}; });
}
Sage2Result SAGE2_CDECL fd_settings_set(Sage2Engine token, const Sage2FieldSettings* value) noexcept {
    if (!value || value->cosmetic_fields > 1u || value->plain_haze > 1u || value->clear_sky > 1u || value->reserved != 0u) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> { engine.fields.set_settings(*value); return {}; });
}
Sage2Result SAGE2_CDECL fd_stats_get(Sage2Engine token, Sage2FieldStats* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> { *out = engine.fields.stats(); return {}; });
}

Sage2Result SAGE2_CDECL fd_water_sample(Sage2Engine token, const Sage2WorldPosition* p, Sage2WaterSample* out) noexcept {
    if (!p || !out || !(std::abs(p->x) < 1e9 && std::abs(p->y) < 1e9 && std::abs(p->z) < 1e9)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out = {};
        out->normal.y = 1.0f;
        if (!engine.world) return {};
        const auto s = engine.water_at(p->x, p->z);
        *out = {s.height, s.depth, s.open, {s.normal.x, s.normal.y, s.normal.z}, {s.velocity.x, s.velocity.y, s.velocity.z}, s.depth > 0.0f ? 1u : 0u, 0u};
        return {};
    });
}

// ---- M8 streamed 64-bit world --------------------------------------------------
bool text_view(Sage2StringView v) noexcept { return v.data && v.len && v.len < 4096u && v.reserved == 0; }
bool finite(const Sage2WorldPosition& p) noexcept { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && std::abs(p.x) < 1e9 && std::abs(p.y) < 1e9 && std::abs(p.z) < 1e9; }
template<class F> Sage2Result world_access(Sage2Engine token, F&& operation) {
    return access(token, [&](Engine& engine) -> Result<void> {
        if (!engine.world) return std::unexpected(SAGE2_ERROR_ENGINE);
        return operation(engine, *engine.world);
    });
}
Sage2Result SAGE2_CDECL wd_cook(Sage2Engine token, Sage2StringView path, const Sage2WorldCookDesc* desc, Sage2WorldCookResult* out) noexcept {
    if (!desc || !out || !text_view(path) || desc->flags || (desc->utf8_biomes.len && !desc->utf8_biomes.data)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) { return copy_result(world::cook_world(std::string(path.data, path.len), *desc, &engine.jobs), out); });
}
Sage2Result SAGE2_CDECL wd_open(Sage2Engine token, Sage2StringView path) noexcept {
    if (!text_view(path)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        auto opened = world::World::open(std::string(path.data, path.len), &engine.jobs, &engine.colliders, nullptr);
        if (!opened) return std::unexpected(opened.error()); // a world that was already open stays open
        engine.close_world();
        engine.world = std::move(*opened);
        engine.sea.forget();
        const auto start = engine.world->generator().route_point(0.0);
        engine.world_camera = {start.x, start.y + 2.0, start.z};
        engine.world_drawn = std::chrono::steady_clock::now();
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) { engine.renderer->attach_world(engine.world.get()); engine.push_world_camera(); }
#endif
        return {};
    });
}
Sage2Result SAGE2_CDECL wd_close(Sage2Engine token) noexcept {
    return world_access(token, [](Engine& engine, world::World&) -> Result<void> { engine.close_world(); return {}; });
}
Sage2Result SAGE2_CDECL wd_settings_get(Sage2Engine token, Sage2WorldSettings* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine&, world::World& w) -> Result<void> { *out = w.settings(); return {}; });
}
Sage2Result SAGE2_CDECL wd_settings_set(Sage2Engine token, const Sage2WorldSettings* value) noexcept {
    if (!value || !world::valid_world_settings(*value)) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine&, world::World& w) -> Result<void> { w.set_settings(*value); return {}; });
}
Sage2Result SAGE2_CDECL wd_biomes_check(Sage2StringView text, char* message, std::uint32_t capacity) noexcept {
    if (message && capacity) message[0] = '\0';
    if ((text.len && !text.data) || text.reserved) return SAGE2_ERROR_ARGUMENT;
    std::string error;
    if (world::BiomeGraph::parse({text.data, text.len}, error)) return SAGE2_OK;
    if (message && capacity) message[error.copy(message, capacity - 1u)] = '\0';
    return SAGE2_ERROR_ARGUMENT;
}
Sage2Result SAGE2_CDECL wd_biomes_text(Sage2Engine token, char* out, std::uint32_t capacity, std::uint32_t* length) noexcept {
    if (!length || (capacity && !out)) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        const auto& text = (engine.world ? engine.world->generator().biomes() : *world::BiomeGraph::standard()).text;
        *length = static_cast<std::uint32_t>(text.size());
        if (!capacity) return {};
        if (capacity < text.size()) return std::unexpected(SAGE2_ERROR_CAPACITY);
        text.copy(out, text.size());
        return {};
    });
}
Sage2Result SAGE2_CDECL wd_grade_cube(Sage2Engine token, std::uint32_t biome, Sage2StringView text, char* message, std::uint32_t capacity) noexcept {
    if (message && capacity) message[0] = '\0';
    if (biome >= SAGE2_BIOME_COUNT || (text.len && !text.data) || text.reserved) return SAGE2_ERROR_ARGUMENT;
    render::ColorLut cube;
    if (std::string error; text.len && !render::parse_cube({text.data, text.len}, cube, error)) {
        if (message && capacity) message[error.copy(message, capacity - 1u)] = '\0';
        return SAGE2_ERROR_ARGUMENT;
    }
    return world_access(token, [&](Engine&, world::World& world) -> Result<void> { world.set_grade(biome, text.len ? &cube : nullptr); return {}; });
}
Sage2Result SAGE2_CDECL wd_stats_get(Sage2Engine token, Sage2WorldStats* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine&, world::World& w) -> Result<void> { *out = w.stats(); return {}; });
}
Sage2Result SAGE2_CDECL wd_set_foci(Sage2Engine token, const Sage2WorldPosition* foci, std::uint32_t count) noexcept {
    if (count > SAGE2_WORLD_MAX_FOCI || (count && !foci)) return SAGE2_ERROR_ARGUMENT;
    for (std::uint32_t i = 0; i < count; ++i) if (!finite(foci[i])) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine&, world::World& w) -> Result<void> { w.set_foci({foci, count}); return {}; });
}
Sage2Result SAGE2_CDECL wd_camera_set(Sage2Engine token, const Sage2WorldPosition* position, const Sage2Camera* lens) noexcept {
    if (!position || !lens || !finite(*position)) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine& engine, world::World&) -> Result<void> {
        if (!valid_camera(*lens)) return std::unexpected(SAGE2_ERROR_ARGUMENT); // with or without a renderer
        auto camera = *lens;
        camera.position = {static_cast<float>(position->x), static_cast<float>(position->y), static_cast<float>(position->z)};
#ifdef SAGE2_WITH_GRAPHICS
        if (engine.renderer) {
            if (auto r = engine.renderer->set_camera(camera); !r) return r;
            engine.renderer->set_world_camera({position->x, position->y, position->z}); // picks between frames use it too
        }
#endif
        engine.world_lens = camera;
        engine.world_camera = {position->x, position->y, position->z};
        return {};
    });
}
Sage2Result SAGE2_CDECL wd_camera_get(Sage2Engine token, Sage2WorldPosition* position, Sage2WorldPosition* origin) noexcept {
    if (!position || !origin) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine& engine, world::World& w) -> Result<void> {
        const auto o = w.render_origin();
        *position = {engine.world_camera.x, engine.world_camera.y, engine.world_camera.z};
        *origin = {o.x, o.y, o.z};
        return {};
    });
}
Sage2Result SAGE2_CDECL wd_update(Sage2Engine token, float dt) noexcept {
    if (!std::isfinite(dt) || dt < 0.0f || dt > 1.0f) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine& engine, world::World&) -> Result<void> { update_world(engine, dt); return {}; });
}
// Entity access needs no open world: 64-bit transforms are a property of the scene.
Sage2Result SAGE2_CDECL wd_entity_get(Sage2Engine token, Sage2Entity entity, Sage2WorldTransform* out) noexcept {
    if (!out) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        const auto t = engine.scene.transform(entity);
        if (!t) return std::unexpected(t.error());
        const auto p = engine.scene.position(entity);
        *out = {{p->x, p->y, p->z}, t->rotation, t->scale, 0u};
        return {};
    });
}
Sage2Result SAGE2_CDECL wd_entity_set(Sage2Engine token, Sage2Entity entity, const Sage2WorldTransform* value) noexcept {
    if (!value || !finite(value->position) || value->reserved) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        const PrecisePosition p{value->position.x, value->position.y, value->position.z};
        if (auto r = engine.scene.set_transform_precise(entity, {{}, value->rotation, value->scale}, p); !r) return r;
        engine.physics.sync_position(entity, p, value->rotation);
        return {};
    });
}
Sage2Result SAGE2_CDECL wd_sample(Sage2Engine token, const Sage2WorldPosition* p, Sage2WorldSurfaceSample* out) noexcept {
    if (!p || !out || !finite(*p)) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine&, world::World& w) -> Result<void> { *out = w.sample_surface({p->x, p->y, p->z}); return {}; });
}
Sage2Result SAGE2_CDECL wd_route(Sage2Engine token, double x, Sage2WorldPosition* out) noexcept {
    if (!out || !std::isfinite(x) || std::abs(x) > 1e9) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine&, world::World& w) -> Result<void> { const auto p = w.generator().route_point(x); *out = {p.x, p.y, p.z}; return {}; });
}
Sage2Result SAGE2_CDECL wd_override_add(Sage2Engine token, const Sage2WorldOverride* value, std::uint64_t* id) noexcept {
    if (!value || !id || !world::valid_override(*value)) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine&, world::World& w) -> Result<void> {
        const auto added = w.add_override(*value);
        if (!added) return std::unexpected(SAGE2_ERROR_CAPACITY);
        *id = added;
        return {};
    });
}
Sage2Result SAGE2_CDECL wd_override_remove(Sage2Engine token, std::uint64_t id) noexcept {
    return world_access(token, [&](Engine&, world::World& w) -> Result<void> { if (!w.remove_override(id)) return std::unexpected(SAGE2_ERROR_HANDLE); return {}; });
}
Sage2Result SAGE2_CDECL wd_nodes(Sage2Engine token, Sage2WorldNodeInfo* out, std::uint32_t capacity, std::uint32_t* count) noexcept {
    if (!count || (!out && capacity)) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine&, world::World& w) -> Result<void> {
        *count = w.node_count();
        if (!capacity) return {};
        if (capacity < *count) return std::unexpected(SAGE2_ERROR_BUFFER_SIZE);
        std::vector<Sage2WorldNodeInfo> items;
        w.nodes_snapshot(items);
        std::copy(items.begin(), items.end(), out);
        return {};
    });
}
Sage2Result SAGE2_CDECL wd_overrides(Sage2Engine token, Sage2WorldOverride* out, std::uint64_t* ids, std::uint32_t capacity, std::uint32_t* count) noexcept {
    if (!count || (capacity && (!out || !ids))) return SAGE2_ERROR_ARGUMENT;
    return world_access(token, [&](Engine&, world::World& w) -> Result<void> {
        const auto& all = w.overrides();
        *count = static_cast<std::uint32_t>(all.size());
        if (!capacity) return {};
        if (capacity < *count) return std::unexpected(SAGE2_ERROR_BUFFER_SIZE);
        for (std::size_t i = 0; i < all.size(); ++i) { out[i] = all[i].desc; ids[i] = all[i].id; }
        return {};
    });
}
Sage2Result SAGE2_CDECL wd_raycast(Sage2Engine token, const Sage2WorldRay* ray, Sage2WorldRayHit* out) noexcept {
    if (!ray || !out || !finite(ray->origin) || !std::isfinite(ray->max_distance_m) || ray->max_distance_m <= 0.0f || ray->max_distance_m > 1e5f) return SAGE2_ERROR_ARGUMENT;
    const math::Vec3 d{ray->direction.x, ray->direction.y, ray->direction.z};
    const float l = math::length(d);
    if (!std::isfinite(l) || l < 1e-6f) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
        *out = {};
        out->entity = SAGE2_INVALID_ENTITY;
        PhysicsWorld::RayHit hit;
        if (!engine.physics.raycast({ray->origin.x, ray->origin.y, ray->origin.z}, d * (1.0f / l), ray->max_distance_m, hit)) return {};
        out->position = {hit.position.x, hit.position.y, hit.position.z};
        out->normal = {hit.normal.x, hit.normal.y, hit.normal.z};
        out->distance_m = hit.distance; out->entity = hit.entity; out->hit = 1u;
        return {};
    });
}

// ---- ReShade FX ------------------------------------------------------------------------
bool fx_text(Sage2StringView v) noexcept { return v.reserved == 0 && v.data && v.len && !std::memchr(v.data, 0, v.len); }
#ifdef SAGE2_WITH_RESHADE_FX
template<class F> Sage2Result fx_access(Sage2Engine token, F&& operation) {
    return access(token, [&](Engine& engine) -> Result<void> {
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return operation(engine.renderer->effects());
    });
}
std::string_view fx_view(Sage2StringView v) noexcept { return {v.data, v.len}; }
std::filesystem::path fx_path(Sage2StringView v) { return std::filesystem::path{std::u8string{reinterpret_cast<const char8_t*>(v.data), v.len}}; }
template<class T> Result<void> fx_snapshot(const std::vector<T>& items, T* out, std::uint32_t capacity, std::uint32_t* count) {
    *count = static_cast<std::uint32_t>(items.size());
    if (!capacity) return {};
    if (capacity < items.size()) return std::unexpected(SAGE2_ERROR_BUFFER_SIZE);
    std::copy(items.begin(), items.end(), out);
    return {};
}
#define FX_BODY(token, check, ...) \
    if (!(check)) return SAGE2_ERROR_ARGUMENT; \
    return fx_access(token, [&]([[maybe_unused]] render::ReshadeFx& fx) -> Result<void> { __VA_ARGS__ })
#else
#define FX_BODY(token, check, ...) \
    if (!(check)) return SAGE2_ERROR_ARGUMENT; \
    return access(token, [](Engine&) -> Result<void> { return std::unexpected(SAGE2_GRAPHICS_UNSUPPORTED); })
#endif

Sage2Result SAGE2_CDECL fx_settings_get(Sage2Engine token, Sage2FxSettings* out) noexcept { FX_BODY(token, out, *out = fx.settings(); return {};); }
Sage2Result SAGE2_CDECL fx_settings_set(Sage2Engine token, const Sage2FxSettings* v) noexcept { FX_BODY(token, v, return fx.set_settings(*v);); }
Sage2Result SAGE2_CDECL fx_add_search_path(Sage2Engine token, Sage2StringView path) noexcept { FX_BODY(token, fx_text(path), return fx.add_search_path(fx_path(path));); }
Sage2Result SAGE2_CDECL fx_set_definition(Sage2Engine token, Sage2StringView name, Sage2StringView value) noexcept {
    FX_BODY(token, fx_text(name) && (!value.len || fx_text(value)), return fx.set_definition(fx_view(name), fx_view(value)););
}
Sage2Result SAGE2_CDECL fx_load(Sage2Engine token, Sage2StringView path, Sage2FxEffect* effect) noexcept { FX_BODY(token, effect && fx_text(path), return fx.load(fx_path(path), *effect);); }
Sage2Result SAGE2_CDECL fx_unload(Sage2Engine token, [[maybe_unused]] Sage2FxEffect effect) noexcept { FX_BODY(token, true, return fx.unload(effect);); }
Sage2Result SAGE2_CDECL fx_reload(Sage2Engine token, [[maybe_unused]] Sage2FxEffect effect) noexcept { FX_BODY(token, true, return fx.reload(effect);); }
Sage2Result SAGE2_CDECL fx_effects(Sage2Engine token, Sage2FxEffectInfo* out, std::uint32_t capacity, std::uint32_t* count) noexcept {
    FX_BODY(token, count && (out || !capacity), std::vector<Sage2FxEffectInfo> items; fx.effects(items); return fx_snapshot(items, out, capacity, count););
}
Sage2Result SAGE2_CDECL fx_techniques(Sage2Engine token, Sage2FxTechniqueInfo* out, std::uint32_t capacity, std::uint32_t* count) noexcept {
    FX_BODY(token, count && (out || !capacity), std::vector<Sage2FxTechniqueInfo> items; fx.techniques(items); return fx_snapshot(items, out, capacity, count););
}
Sage2Result SAGE2_CDECL fx_technique_enable(Sage2Engine token, [[maybe_unused]] Sage2FxEffect effect, Sage2StringView technique, std::uint32_t enabled) noexcept {
    FX_BODY(token, fx_text(technique) && enabled <= 1u, return fx.technique_enable(effect, fx_view(technique), enabled != 0u););
}
Sage2Result SAGE2_CDECL fx_technique_move(Sage2Engine token, [[maybe_unused]] Sage2FxEffect effect, Sage2StringView technique, [[maybe_unused]] std::uint32_t position) noexcept {
    FX_BODY(token, fx_text(technique), return fx.technique_move(effect, fx_view(technique), position););
}
Sage2Result SAGE2_CDECL fx_uniforms(Sage2Engine token, [[maybe_unused]] Sage2FxEffect effect, Sage2FxUniformInfo* out, std::uint32_t capacity, std::uint32_t* count) noexcept {
    FX_BODY(token, count && (out || !capacity),
        std::vector<Sage2FxUniformInfo> items;
        if (auto r = fx.uniforms(effect, items); !r) return r;
        return fx_snapshot(items, out, capacity, count););
}
Sage2Result SAGE2_CDECL fx_uniform_find(Sage2Engine token, [[maybe_unused]] Sage2FxEffect effect, Sage2StringView name, std::uint32_t* index) noexcept {
    FX_BODY(token, index && fx_text(name), return copy_result(fx.uniform_find(effect, fx_view(name)), index););
}
Sage2Result SAGE2_CDECL fx_uniform_get(Sage2Engine token, [[maybe_unused]] Sage2FxEffect effect, [[maybe_unused]] std::uint32_t index, [[maybe_unused]] std::uint32_t first, [[maybe_unused]] std::uint32_t count, Sage2FxValue* out) noexcept {
    FX_BODY(token, out, return fx.uniform_get(effect, index, first, count, *out););
}
Sage2Result SAGE2_CDECL fx_uniform_set(Sage2Engine token, [[maybe_unused]] Sage2FxEffect effect, [[maybe_unused]] std::uint32_t index, [[maybe_unused]] std::uint32_t first, [[maybe_unused]] std::uint32_t count, const Sage2FxValue* v) noexcept {
    FX_BODY(token, v, return fx.uniform_set(effect, index, first, count, *v););
}
Sage2Result SAGE2_CDECL fx_uniform_reset(Sage2Engine token, [[maybe_unused]] Sage2FxEffect effect, [[maybe_unused]] std::uint32_t index) noexcept { FX_BODY(token, true, return fx.uniform_reset(effect, index);); }
Sage2Result SAGE2_CDECL fx_pointer_set(Sage2Engine token, const Sage2FxPointer* v) noexcept {
    FX_BODY(token, v && std::isfinite(v->x) && std::isfinite(v->y) && std::isfinite(v->wheel), fx.pointer_set(*v); return {};);
}
Sage2Result SAGE2_CDECL fx_log(Sage2Engine token, [[maybe_unused]] Sage2FxEffect effect, char* out, std::uint32_t capacity, std::uint32_t* length) noexcept {
    FX_BODY(token, length && (out || !capacity),
        const auto text = fx.log(effect);
        if (!text) return std::unexpected(text.error());
        *length = static_cast<std::uint32_t>(text->size());
        if (!capacity) return {};
        if (capacity < text->size()) return std::unexpected(SAGE2_ERROR_BUFFER_SIZE);
        std::memcpy(out, text->data(), text->size());
        return {};);
}
Sage2Result SAGE2_CDECL fx_stats(Sage2Engine token, Sage2FxStats* out) noexcept { FX_BODY(token, out, *out = fx.stats(); return {};); }
Sage2Result SAGE2_CDECL fx_preset_save(Sage2Engine token, Sage2StringView path) noexcept { FX_BODY(token, fx_text(path), return fx.preset_save(fx_path(path));); }
Sage2Result SAGE2_CDECL fx_preset_load(Sage2Engine token, Sage2StringView path) noexcept { FX_BODY(token, fx_text(path), return fx.preset_load(fx_path(path));); }
#undef FX_BODY

} // namespace
} // namespace sage2

extern "C" {
Sage2Result SAGE2_CDECL sage2_get_fx_api(uint32_t version, uint32_t size, Sage2FxApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_FX_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2FxApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2FxApi{
        SAGE2_FX_ABI_VERSION, sizeof(Sage2FxApi),
        sage2::fx_settings_get, sage2::fx_settings_set, sage2::fx_add_search_path, sage2::fx_set_definition, sage2::fx_load, sage2::fx_unload,
        sage2::fx_reload, sage2::fx_effects, sage2::fx_techniques, sage2::fx_technique_enable, sage2::fx_technique_move, sage2::fx_uniforms,
        sage2::fx_uniform_find, sage2::fx_uniform_get, sage2::fx_uniform_set, sage2::fx_uniform_reset, sage2::fx_pointer_set, sage2::fx_log,
        sage2::fx_stats, sage2::fx_preset_save, sage2::fx_preset_load,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_world_api(uint32_t version, uint32_t size, Sage2WorldApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_WORLD_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2WorldApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2WorldApi{
        SAGE2_WORLD_ABI_VERSION, sizeof(Sage2WorldApi),
        sage2::wd_cook, sage2::wd_open, sage2::wd_close, sage2::wd_settings_get, sage2::wd_settings_set, sage2::wd_stats_get,
        sage2::wd_set_foci, sage2::wd_camera_set, sage2::wd_camera_get, sage2::wd_update, sage2::wd_entity_get, sage2::wd_entity_set,
        sage2::wd_sample, sage2::wd_route, sage2::wd_override_add, sage2::wd_override_remove, sage2::wd_nodes, sage2::wd_overrides, sage2::wd_raycast, sage2::wd_biomes_check, sage2::wd_biomes_text, sage2::wd_grade_cube,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_fields_api(uint32_t version, uint32_t size, Sage2FieldsApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_FIELDS_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2FieldsApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2FieldsApi{
        SAGE2_FIELDS_ABI_VERSION, sizeof(Sage2FieldsApi),
        sage2::fd_target_set, sage2::fd_state_get, sage2::fd_state_set, sage2::fd_advance, sage2::fd_sample,
        sage2::fd_impulses_add, sage2::fd_settings_get, sage2::fd_settings_set, sage2::fd_stats_get, sage2::fd_water_sample,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_scene_api(uint32_t version,uint32_t size,Sage2SceneApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version!=SAGE2_SCENE_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size<sizeof(Sage2SceneApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output={SAGE2_SCENE_ABI_VERSION,sizeof(Sage2SceneApi),sage2::scene_import,sage2::scene_nodes,
             sage2::scene_parent,sage2::scene_metadata_set,sage2::scene_metadata_read,sage2::scene_unload,
             sage2::scene_tags_get,sage2::scene_tags_set};
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_lighting_api(uint32_t version, uint32_t size, Sage2LightingApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_LIGHTING_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2LightingApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2LightingApi{
        SAGE2_LIGHTING_ABI_VERSION, sizeof(Sage2LightingApi),
        sage2::lt_caps_get, sage2::lt_settings_get, sage2::lt_settings_set, sage2::lt_stats_get,
        sage2::lt_set_rt_enabled, sage2::lt_light_clear, sage2::lt_light_add,
        sage2::lt_build_firelit_courtyard, sage2::lt_compare_psnr_ssim,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_visbuf_api(uint32_t version, uint32_t size, Sage2VisBufApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_VISBUF_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2VisBufApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2VisBufApi{
        SAGE2_VISBUF_ABI_VERSION, sizeof(Sage2VisBufApi),
        sage2::vb_settings_get, sage2::vb_settings_set, sage2::vb_stats_get,
        sage2::vb_set_streaming_foci, sage2::vb_decal_clear, sage2::vb_decal_add,
        sage2::vb_cook_mesh, sage2::vb_build_courtyard, sage2::vb_page_snapshot,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_telemetry_api(uint32_t version, uint32_t size, Sage2TelemetryApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_TELEMETRY_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2TelemetryApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2TelemetryApi{
        SAGE2_TELEMETRY_ABI_VERSION, sizeof(Sage2TelemetryApi),
        sage2::tel_job_stats, sage2::tel_frame_pacing, sage2::tel_memory_stats,
        sage2::tel_render_graph_stats, sage2::tel_queue_caps, sage2::tel_pass_timings,
        sage2::tel_export_trace_json, sage2::tel_export_graph_json, sage2::tel_reset_pacing,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_overlay_api(uint32_t version, uint32_t size, Sage2OverlayApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_OVERLAY_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2OverlayApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2OverlayApi{
        SAGE2_OVERLAY_ABI_VERSION, sizeof(Sage2OverlayApi),
        sage2::ov_load_font_file, sage2::ov_load_font_memory, sage2::ov_destroy_font,
        sage2::ov_font_metrics, sage2::ov_clear, sage2::ov_push_shape,
        sage2::ov_push_text, sage2::ov_measure_text, sage2::ov_stats_get,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_spline_api(uint32_t version, uint32_t size, Sage2SplineApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_SPLINE_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2SplineApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2SplineApi{
        SAGE2_SPLINE_ABI_VERSION, sizeof(Sage2SplineApi),
        sage2::sp_create_from_anchors, sage2::sp_destroy, sage2::sp_bounds_get,
        sage2::sp_sample_distance, sage2::sp_sample_time, sage2::sp_closest_point,
        sage2::sp_create_mesh_asset, sage2::sp_evaluate_cubic_cpu,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_atmosphere_api(uint32_t version, uint32_t size, Sage2AtmosphereApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_ATMOSPHERE_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2AtmosphereApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2AtmosphereApi{
        SAGE2_ATMOSPHERE_ABI_VERSION, sizeof(Sage2AtmosphereApi),
        sage2::atmo_settings_get, sage2::atmo_settings_set,
        sage2::atmo_evaluate_sky_cpu, sage2::atmo_evaluate_transmittance_cpu,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_viewport_api(uint32_t version, uint32_t size, Sage2ViewportApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_VIEWPORT_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2ViewportApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2ViewportApi{
        SAGE2_VIEWPORT_ABI_VERSION, sizeof(Sage2ViewportApi),
        sage2::vp_overlay_get, sage2::vp_overlay_set, sage2::vp_pick_ray, sage2::vp_gizmo_drag,
        sage2::vp_pick_ray_world, sage2::vp_gizmo_drag_world,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_gameplay_api(uint32_t version, uint32_t size, Sage2GameplayApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_GAMEPLAY_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2GameplayApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2GameplayApi{
        SAGE2_GAMEPLAY_ABI_VERSION, sizeof(Sage2GameplayApi),
        sage2::gp_physics_body_add, sage2::gp_physics_body_remove, sage2::gp_physics_body_exists,
        sage2::gp_physics_reset_pose, sage2::gp_physics_get_velocities,
        sage2::gp_physics_add_force, sage2::gp_physics_add_impulse,
        sage2::gp_physics_step, sage2::gp_physics_drain_contacts, sage2::gp_physics_quiesce,
        sage2::gp_input_set, sage2::gp_input_get, sage2::gp_manifest_load,
        sage2::gp_script_clear_registry, sage2::gp_script_register_type,
        sage2::gp_script_type_count, sage2::gp_script_get_type, sage2::gp_script_get_property,
        sage2::gp_script_property_get_f32, sage2::gp_script_property_set_f32,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_lookdev_api(uint32_t version, uint32_t size, Sage2LookDevApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_LOOKDEV_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2LookDevApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2LookDevApi{
        SAGE2_LOOKDEV_ABI_VERSION, sizeof(Sage2LookDevApi),
        sage2::lookdev_settings_get, sage2::lookdev_settings_set,
        sage2::lookdev_camera_get, sage2::lookdev_camera_set,
        sage2::lookdev_material_get, sage2::lookdev_material_set,
        sage2::lookdev_reset_accumulation, sage2::lookdev_load_showcase,
        sage2::lookdev_load_gltf_mesh, sage2::lookdev_load_skybox_hdr,
        sage2::lookdev_reload_shaders, sage2::lookdev_stats_get,
        sage2::lookdev_create_primitive_mesh,
        sage2::lookdev_post_get, sage2::lookdev_post_set,
    };
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_get_graphics_api(uint32_t version, uint32_t size, Sage2GraphicsApi* output) noexcept {
    if (!output) return SAGE2_ERROR_ARGUMENT;
    if (version != SAGE2_GRAPHICS_ABI_VERSION) return SAGE2_ERROR_ABI_VERSION;
    if (size < sizeof(Sage2GraphicsApi)) return SAGE2_ERROR_BUFFER_SIZE;
    *output = Sage2GraphicsApi{SAGE2_GRAPHICS_ABI_VERSION, sizeof(Sage2GraphicsApi),
        sage2::graphics_create, sage2::graphics_destroy, sage2::graphics_attach, sage2::graphics_detach,
        sage2::graphics_draw, sage2::graphics_info, sage2::graphics_pixels, sage2::graphics_scene, sage2::graphics_assets};
    return SAGE2_OK;
}

Sage2Result SAGE2_CDECL sage2_get_engine_api(uint32_t version, uint32_t size, Sage2EngineApi* output) noexcept {
    if (!output) { return SAGE2_ERROR_ARGUMENT; }
    if (version != SAGE2_ABI_VERSION) { return SAGE2_ERROR_ABI_VERSION; }
    if (size < sizeof(Sage2EngineApi)) { return SAGE2_ERROR_BUFFER_SIZE; }
    *output = Sage2EngineApi{
        .abi_version = SAGE2_ABI_VERSION, .struct_size = sizeof(Sage2EngineApi),
        .create = sage2::create, .destroy = sage2::destroy, .log = sage2::log,
        .entity_create = sage2::entity_create, .entity_destroy = sage2::entity_destroy,
        .transform_get = sage2::transform_get, .transform_set = sage2::transform_set,
        .renderable_get = sage2::renderable_get, .renderable_set = sage2::renderable_set,
        .transforms_read = sage2::transforms_read, .asset_create = sage2::asset_create,
        .asset_destroy = sage2::asset_destroy, .asset_find = sage2::asset_find,
        .asset_get_info = sage2::asset_get_info, .advance_time = sage2::advance_time,
        .timing_get = sage2::timing_get};
    return SAGE2_OK;
}
Sage2Result SAGE2_CDECL sage2_validate_game_api(const Sage2GameApi* api) noexcept {
    if (!api) { return SAGE2_ERROR_ARGUMENT; }
    if (api->abi_version != SAGE2_ABI_VERSION) { return SAGE2_ERROR_ABI_VERSION; }
    if (api->struct_size < sizeof(Sage2GameApi)) { return SAGE2_ERROR_BUFFER_SIZE; }
    if (!api->init || !api->shutdown || !api->update || !api->fixed_update) { return SAGE2_ERROR_ARGUMENT; }
    return SAGE2_OK;
}
}
