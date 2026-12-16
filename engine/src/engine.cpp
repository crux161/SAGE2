// SPDX-License-Identifier: Apache-2.0
#include "scene.hpp"
#include <sage2/sage2_graphics_abi.h>
#include <sage2/sage2_lookdev_abi.h>
#ifdef SAGE2_WITH_GRAPHICS
#include "render/renderer.hpp"
#endif
#include <algorithm>
#include <cstdio>
#include <string>
#include <cmath>
#include <memory>
#include <mutex>
#include <thread>

namespace sage2 {
namespace {
struct Engine {
    Engine(const Sage2EngineConfig& settings, GenerationSource& generations)
        : owner{std::this_thread::get_id()}, config{settings},
          assets{generations, settings.max_assets_per_type}, scene{generations, settings.max_entities} {}
    const std::thread::id owner;
    const Sage2EngineConfig config;
    Assets assets;
    Scene scene;
    Sage2Timing timing{};
    std::string graphics_diagnostic;
#ifdef SAGE2_WITH_GRAPHICS
    std::unique_ptr<Renderer> renderer;
    ~Engine() { if (renderer) { renderer->release_demo(assets, scene); renderer.reset(); } }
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
Sage2Result SAGE2_CDECL entity_destroy(Sage2Engine token, Sage2Entity entity) noexcept {
    return access(token, [&](Engine& engine) { return engine.scene.destroy(entity); });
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
        engine.renderer = std::move(renderer); return {};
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
Sage2Result SAGE2_CDECL graphics_draw(Sage2Engine token, std::uint32_t width, std::uint32_t height,
                                      std::uint32_t capture, Sage2GraphicsFrame* output) noexcept {
    if (!output || capture > 1) return SAGE2_ERROR_ARGUMENT;
    return access(token, [&](Engine& engine) -> Result<void> {
#ifdef SAGE2_WITH_GRAPHICS
        if (!engine.renderer) return std::unexpected(SAGE2_GRAPHICS_STATE);
        return copy_result(engine.renderer->draw(engine.assets, engine.scene, width, height, capture != 0), output);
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
} // namespace
} // namespace sage2

extern "C" {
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
