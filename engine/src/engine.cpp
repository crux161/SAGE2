// SPDX-License-Identifier: Apache-2.0
#include "scene.hpp"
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
    return access(token, [&](Engine& engine) { return engine.assets.erase(handle); });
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
} // namespace
} // namespace sage2

extern "C" {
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
