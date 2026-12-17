// SPDX-License-Identifier: Apache-2.0
#include <sage2/sage2_abi.h>
#include "check.h"
#include <array>
#include <cstdint>
#include <thread>
#include <type_traits>

static_assert(std::is_standard_layout_v<Sage2EngineApi> && std::is_trivially_copyable_v<Sage2EngineApi>);
static_assert(std::is_standard_layout_v<Sage2GameApi> && std::is_trivially_copyable_v<Sage2GameApi>);
static_assert(std::is_standard_layout_v<Sage2Transform> && std::is_trivially_copyable_v<Sage2Transform>);
struct ReentrantLog { Sage2EngineApi api; Sage2Engine engine; int calls{}; };
static void SAGE2_CDECL reentrant(void* user, Sage2LogLevel, Sage2StringView) {
    auto& state = *static_cast<ReentrantLog*>(user);
    Sage2Timing timing{};
    CHECK(state.api.timing_get(state.engine, &timing) == SAGE2_OK);
    CHECK(state.api.destroy(state.engine) == SAGE2_OK);
    ++state.calls;
}
int main() {
    Sage2EngineApi api{};
    CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(api), &api) == SAGE2_OK);
    Sage2EngineConfig config{SAGE2_ABI_VERSION, sizeof(config), 2, 1, nullptr, nullptr};
    // These allocations expose only the readable version/size prefix. ASan
    // catches implementations that read callbacks/config fields before sizing.
    alignas(Sage2GameApi) const std::array<std::uint32_t, 2> short_game{SAGE2_ABI_VERSION, 8};
    CHECK(sage2_validate_game_api(reinterpret_cast<const Sage2GameApi*>(short_game.data()))
        == SAGE2_ERROR_BUFFER_SIZE);
    alignas(Sage2EngineConfig) const std::array<std::uint32_t, 2> short_config{SAGE2_ABI_VERSION, 8};
    Sage2Engine unchanged = 999;
    CHECK(api.create(reinterpret_cast<const Sage2EngineConfig*>(short_config.data()), &unchanged)
        == SAGE2_ERROR_BUFFER_SIZE && unchanged == 999);
    Sage2Engine first{}, second{};
    CHECK(api.create(&config, &first) == SAGE2_OK && api.create(&config, &second) == SAGE2_OK);
    Sage2Entity a{}, b{};
    CHECK(api.entity_create(first, &a) == SAGE2_OK && api.entity_create(second, &b) == SAGE2_OK);
    CHECK(a != b);
    Sage2Transform output{};
    CHECK(api.transform_get(first, b, &output) == SAGE2_ERROR_HANDLE);
    CHECK(api.transform_get(second, a, &output) == SAGE2_ERROR_HANDLE);
    Sage2AssetData data{8, 1};
    Sage2AssetHandle x{}, y{};
    CHECK(api.asset_create(first, 1, SAGE2_ASSET_MESH, &data, &x) == SAGE2_OK);
    CHECK(api.asset_create(second, 1, SAGE2_ASSET_MESH, &data, &y) == SAGE2_OK);
    CHECK(x != y);
    Sage2AssetInfo info{};
    CHECK(api.asset_get_info(first, y, &info) == SAGE2_ERROR_HANDLE);
    CHECK(api.asset_get_info(second, x, &info) == SAGE2_ERROR_HANDLE);
    Sage2Entity sentinel = 999;
    std::thread worker{[&] {
        CHECK(api.entity_create(first, &sentinel) == SAGE2_ERROR_THREAD && sentinel == 999);
        CHECK(api.asset_destroy(first, x) == SAGE2_ERROR_THREAD);
        CHECK(api.destroy(first) == SAGE2_ERROR_THREAD);
    }};
    worker.join();
    CHECK(api.transform_get(first, a, &output) == SAGE2_OK);
    CHECK(api.destroy(first) == SAGE2_OK && api.destroy(second) == SAGE2_OK);
    // Repeated teardown/recreation must not resurrect tokens or the old slot-0 IDs.
    for (int i = 0; i < 100; ++i) {
        Sage2Engine current{};
        CHECK(api.create(&config, &current) == SAGE2_OK && current != first);
        CHECK(api.entity_create(current, &b) == SAGE2_OK && b != a);
        CHECK(api.asset_create(current, 1, SAGE2_ASSET_MESH, &data, &y) == SAGE2_OK && y != x);
        CHECK(api.transform_get(current, a, &output) == SAGE2_ERROR_HANDLE);
        CHECK(api.asset_get_info(current, x, &info) == SAGE2_ERROR_HANDLE);
        CHECK(api.timing_get(first, nullptr) == SAGE2_ERROR_ARGUMENT);
        CHECK(api.transform_get(first, a, &output) == SAGE2_ERROR_ENGINE);
        CHECK(api.destroy(current) == SAGE2_OK);
    }
    // Engine tables are synchronized across independent owner threads.
    std::array<std::thread, 4> workers;
    for (auto& thread : workers) {
        thread = std::thread{[&] {
            for (int i = 0; i < 50; ++i) {
                Sage2Engine current{};
                Sage2Entity entity{};
                CHECK(api.create(&config, &current) == SAGE2_OK);
                CHECK(api.entity_create(current, &entity) == SAGE2_OK);
                CHECK(api.destroy(current) == SAGE2_OK);
            }
        }};
    }
    for (auto& thread : workers) { thread.join(); }
    ReentrantLog state{api, 0};
    config.log_callback = reentrant; config.log_user_data = &state;
    CHECK(api.create(&config, &state.engine) == SAGE2_OK);
    CHECK(api.log(state.engine, SAGE2_LOG_INFO, Sage2StringView{nullptr, 0, 0}) == SAGE2_OK);
    CHECK(state.calls == 1 && api.destroy(state.engine) == SAGE2_ERROR_ENGINE);
    puts("C++ ABI consumer: cross-engine lifetimes, owner threads and reentrant logging passed");
}
