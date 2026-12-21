/* SPDX-License-Identifier: Apache-2.0 */
#include <sage2/sage2_abi.h>
#include <sage2/sage2_atmosphere_abi.h>
#include <sage2/sage2_spline_abi.h>
#include <sage2/sage2_overlay_abi.h>
#include "check.h"
#include <math.h>
#include <string.h>

#if !defined(__STDC_VERSION__) || __STDC_VERSION__ < 201112L
#error "This consumer must be compiled as C11"
#endif
#ifdef __cplusplus
#error "This consumer must not be compiled as C++"
#endif

struct LogCapture { char bytes[8]; uint32_t len; uint32_t calls; };
static void SAGE2_CDECL capture(void* user, Sage2LogLevel level, Sage2StringView message) {
    struct LogCapture* log = user;
    CHECK(level == SAGE2_LOG_WARNING && message.len <= sizeof(log->bytes));
    memcpy(log->bytes, message.data, message.len);
    log->len = message.len;
    ++log->calls;
}
static Sage2Result SAGE2_CDECL game_init(void* user, const Sage2EngineApi* api, Sage2Engine engine) {
    (void)user; (void)api; (void)engine; return SAGE2_OK;
}
static void SAGE2_CDECL game_shutdown(void* user) { (void)user; }
static Sage2Result SAGE2_CDECL game_update(void* user, float dt) {
    (void)user; (void)dt; return SAGE2_OK;
}

int main(void) {
    struct Extended { Sage2EngineApi api; uint64_t canary; } table;
    struct Extended before;
    Sage2EngineApi api;
    struct LogCapture logs = {{0}, 0, 0};
    Sage2EngineConfig config = {SAGE2_ABI_VERSION, sizeof(Sage2EngineConfig), 4, 2, capture, &logs};
    Sage2Engine engine = 123;
    Sage2Entity entity, other, replacement;
    Sage2Transform transform = {{1, 2, 3}, {0, 0, 0, 1}, {2, 3, 4}};
    Sage2Transform output;
    Sage2AssetData data = {128, UINT64_C(0xfedcba9876543210)};
    Sage2AssetHandle mesh, material, found;
    Sage2AssetInfo info;
    Sage2Renderable renderable, render_output;
    Sage2Timing timing;
    Sage2GameApi game = {SAGE2_ABI_VERSION, sizeof(Sage2GameApi), NULL,
        game_init, game_shutdown, game_update, game_update};
    char message[] = {'A', '\0', 'B'};
    Sage2StringView slice = {message, sizeof(message), 0};
    memset(&table, 0xa5, sizeof(table)); before = table;
    CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION + 1, sizeof(table.api), &table.api) == SAGE2_ERROR_ABI_VERSION);
    CHECK(memcmp(&table, &before, sizeof(table)) == 0);
    CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION, 8, &table.api) == SAGE2_ERROR_BUFFER_SIZE);
    CHECK(memcmp(&table, &before, sizeof(table)) == 0);
    CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(api), NULL) == SAGE2_ERROR_ARGUMENT);
    CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(table), &table.api) == SAGE2_OK);
    CHECK(table.api.struct_size == 136 && table.canary == before.canary);
    api = table.api;
    CHECK(api.abi_version == SAGE2_ABI_VERSION);
    CHECK(sage2_validate_game_api(&game) == SAGE2_OK);
    game.struct_size = 8;
    CHECK(sage2_validate_game_api(&game) == SAGE2_ERROR_BUFFER_SIZE);
    game.abi_version = 0;
    CHECK(sage2_validate_game_api(&game) == SAGE2_ERROR_ABI_VERSION);
    game.abi_version = SAGE2_ABI_VERSION; game.struct_size = sizeof(game); game.update = NULL;
    CHECK(sage2_validate_game_api(&game) == SAGE2_ERROR_ARGUMENT);
    CHECK(sage2_validate_game_api(NULL) == SAGE2_ERROR_ARGUMENT);

    config.struct_size = 8;
    CHECK(api.create(&config, &engine) == SAGE2_ERROR_BUFFER_SIZE && engine == 123);
    config.struct_size = sizeof(config); config.abi_version = 0;
    CHECK(api.create(&config, &engine) == SAGE2_ERROR_ABI_VERSION && engine == 123);
    config.abi_version = SAGE2_ABI_VERSION; config.max_assets_per_type = (1u << 24) + 1u;
    CHECK(api.create(&config, &engine) == SAGE2_ERROR_ARGUMENT && engine == 123);
    config.max_assets_per_type = 2;
    CHECK(api.create(NULL, &engine) == SAGE2_ERROR_ARGUMENT);
    CHECK(api.create(&config, NULL) == SAGE2_ERROR_ARGUMENT);
    CHECK(api.create(&config, &engine) == SAGE2_OK && engine != 0);
    CHECK(api.entity_create(engine, &entity) == SAGE2_OK && entity > UINT32_MAX);
    CHECK(api.entity_create(engine, &other) == SAGE2_OK && entity != other);
    CHECK(api.transform_get(engine, entity, &output) == SAGE2_OK);
    CHECK(output.rotation.w == 1 && output.scale.x == 1 && output.position.x == 0);
    CHECK(api.transform_set(engine, entity, &transform) == SAGE2_OK);
    transform.position.x = 99; /* Input was copied, not retained. */
    CHECK(api.transform_get(engine, entity, &output) == SAGE2_OK && output.position.x == 1);
    transform.position.x = NAN;
    CHECK(api.transform_set(engine, entity, &transform) == SAGE2_ERROR_ARGUMENT);
    CHECK(api.transform_get(engine, entity, &output) == SAGE2_OK && output.position.x == 1);
    CHECK(api.transform_get(engine, entity, NULL) == SAGE2_ERROR_ARGUMENT);
    CHECK(api.transform_set(engine, entity, NULL) == SAGE2_ERROR_ARGUMENT);
    CHECK(api.renderable_get(engine, entity, &render_output) == SAGE2_ERROR_NOT_FOUND);
    {
        Sage2Entity ids[2] = {entity, other};
        Sage2Transform outputs[2];
        memset(outputs, 0, sizeof(outputs));
        CHECK(api.transforms_read(engine, ids, 2, outputs) == SAGE2_OK);
        CHECK(outputs[0].position.x == 1 && outputs[1].rotation.w == 1);
        outputs[0].position.x = 77;
        ids[1] = SAGE2_INVALID_ENTITY;
        CHECK(api.transforms_read(engine, ids, 2, outputs) == SAGE2_ERROR_HANDLE);
        CHECK(outputs[0].position.x == 77); /* All-or-nothing writes. */
        CHECK(api.transforms_read(engine, NULL, 0, NULL) == SAGE2_OK);
        CHECK(api.transforms_read(engine, NULL, 1, outputs) == SAGE2_ERROR_ARGUMENT);
    }
    CHECK(api.asset_create(engine, UINT64_MAX, SAGE2_ASSET_MESH, &data, &mesh) == SAGE2_OK);
    CHECK(api.asset_create(engine, 2, SAGE2_ASSET_MATERIAL, &data, &material) == SAGE2_OK);
    found = UINT64_MAX;
    CHECK(api.asset_find(engine, 77, SAGE2_ASSET_MESH, &found) == SAGE2_ERROR_NOT_FOUND && found == UINT64_MAX);
    CHECK(api.asset_find(engine, UINT64_MAX, SAGE2_ASSET_TEXTURE, &found) == SAGE2_ERROR_ASSET_TYPE && found == UINT64_MAX);
    CHECK(api.asset_find(engine, UINT64_MAX, SAGE2_ASSET_MESH, &found) == SAGE2_OK && found == mesh);
    CHECK(api.asset_create(engine, UINT64_MAX, SAGE2_ASSET_MESH, &data, &found) == SAGE2_ERROR_ALREADY_EXISTS);
    CHECK(found == mesh);
    data.user_tag = 0;
    CHECK(api.asset_get_info(engine, mesh, &info) == SAGE2_OK);
    CHECK(info.guid == UINT64_MAX && info.data.user_tag == UINT64_C(0xfedcba9876543210));
    CHECK(info.type == SAGE2_ASSET_MESH && info.reserved == 0);
    renderable.mesh = mesh; renderable.material = material;
    CHECK(api.renderable_set(engine, entity, &renderable) == SAGE2_OK);
    renderable.mesh = material;
    CHECK(api.renderable_set(engine, entity, &renderable) == SAGE2_ERROR_ASSET_TYPE);
    CHECK(api.renderable_get(engine, entity, &render_output) == SAGE2_OK && render_output.mesh == mesh);
    CHECK(api.asset_destroy(engine, mesh) == SAGE2_OK);
    CHECK(api.asset_get_info(engine, mesh, &info) == SAGE2_ERROR_HANDLE);
    CHECK(api.asset_find(engine, UINT64_MAX, SAGE2_ASSET_MESH, &found) == SAGE2_ERROR_NOT_FOUND);
    CHECK(api.asset_create(engine, UINT64_MAX, SAGE2_ASSET_MESH, &data, &found) == SAGE2_OK && found != mesh);
    CHECK(api.asset_get_info(engine, mesh, &info) == SAGE2_ERROR_HANDLE);
    CHECK(api.asset_get_info(engine, UINT64_C(0x010000000100abcd), &info) == SAGE2_ERROR_HANDLE);
    CHECK(api.asset_create(engine, 0, SAGE2_ASSET_MESH, &data, &found) == SAGE2_ERROR_ARGUMENT);
    CHECK(api.asset_get_info(engine, found, NULL) == SAGE2_ERROR_ARGUMENT);

    CHECK(api.log(engine, SAGE2_LOG_WARNING, slice) == SAGE2_OK);
    CHECK(logs.calls == 1 && logs.len == 3 && memcmp(logs.bytes, message, 3) == 0);
    message[0] = 'Z'; CHECK(logs.bytes[0] == 'A');
    slice.data = NULL;
    CHECK(api.log(engine, SAGE2_LOG_WARNING, slice) == SAGE2_ERROR_ARGUMENT);
    CHECK(api.timing_get(engine, &timing) == SAGE2_OK && timing.tick_index == 0);
    CHECK(api.advance_time(engine, 0.25f) == SAGE2_OK);
    CHECK(api.advance_time(engine, 0.5f) == SAGE2_OK);
    CHECK(api.advance_time(engine, NAN) == SAGE2_ERROR_ARGUMENT);
    CHECK(api.advance_time(engine, -1) == SAGE2_ERROR_ARGUMENT);
    CHECK(api.timing_get(engine, &timing) == SAGE2_OK);
    CHECK(timing.tick_index == 2 && timing.elapsed_seconds == 0.75 && timing.delta_seconds == 0.5f);
    CHECK(api.entity_destroy(engine, entity) == SAGE2_OK);
    CHECK(api.entity_create(engine, &replacement) == SAGE2_OK && replacement != entity);
    output.position.x = 55;
    CHECK(api.transform_get(engine, entity, &output) == SAGE2_ERROR_HANDLE && output.position.x == 55);
    CHECK(api.entity_destroy(engine, entity) == SAGE2_ERROR_HANDLE);
    CHECK(api.destroy(engine) == SAGE2_OK);
    CHECK(api.destroy(engine) == SAGE2_ERROR_ENGINE);
    CHECK(api.transform_get(engine, replacement, &output) == SAGE2_ERROR_ENGINE);
    CHECK(api.entity_create(0, &replacement) == SAGE2_ERROR_ENGINE);
    CHECK(api.destroy(UINT64_MAX) == SAGE2_ERROR_ENGINE);
    puts("Strict C11 ABI: layout, negotiation, copied buffers, handles, logging and timing passed");
    return EXIT_SUCCESS;
}
