// SPDX-License-Identifier: Apache-2.0
#include "script_host.hpp"
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef SAGE2_WITH_GRAPHICS
int run_window(int, char**);
#endif

namespace {
using namespace sage2::player;
constexpr std::uint64_t fixture_guid = UINT64_C(0xfedcba9876543210);
void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
void ok(Sage2Result result, const char* message) {
    if (result != SAGE2_OK) { std::fprintf(stderr, "%s: status %d\n", message, result); throw std::runtime_error(message); }
}
struct Fixture {
    inline static Fixture* active{};
    Sage2EngineApi real{}, bridge{};
    Sage2Engine engine{};
    Sage2AssetHandle mesh{};
    std::vector<Sage2Entity> entities;
    std::vector<std::string> logs;
    unsigned lookups{};
    Fixture() {
        ok(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(real), &real), "engine API");
        const Sage2EngineConfig config{SAGE2_ABI_VERSION, sizeof(config), 16, 16, &logger, this};
        ok(real.create(&config, &engine), "engine create");
        const Sage2AssetData data{128, 42};
        ok(real.asset_create(engine, fixture_guid, SAGE2_ASSET_MESH, &data, &mesh), "fixture asset");
        bridge = real; bridge.entity_create = &entity_create; bridge.asset_find = &asset_find;
        active = this;
    }
    ~Fixture() { if (engine) (void)real.destroy(engine); active = nullptr; }
    static void SAGE2_CDECL logger(void* user, Sage2LogLevel, Sage2StringView text) noexcept {
        auto& fixture = *static_cast<Fixture*>(user);
        fixture.logs.emplace_back(text.data, text.len);
        std::printf("managed: %.*s\n", static_cast<int>(text.len), text.data);
    }
    static Sage2Result SAGE2_CDECL entity_create(Sage2Engine token, Sage2Entity* out) noexcept {
        const auto result = active->real.entity_create(token, out);
        if (result == SAGE2_OK) active->entities.push_back(*out);
        return result;
    }
    static Sage2Result SAGE2_CDECL asset_find(Sage2Engine token, Sage2AssetGuid guid,
                                            Sage2AssetType type, Sage2AssetHandle* out) noexcept {
        ++active->lookups;
        return active->real.asset_find(token, guid, type, out);
    }
    void ticks(const Sage2GameApi& game, int revision, std::size_t before, unsigned prior_lookups) {
        check(entities.size() == before + 1 && lookups == prior_lookups + 1, "game init must create entity and query GUID");
        const auto entity = entities.back();
        check(entity > UINT32_MAX && (mesh >> 56) == SAGE2_ASSET_MESH, "64-bit handles must be lossless");
        Sage2Transform transform{};
        ok(real.transform_get(engine, entity, &transform), "initial transform");
        check(transform.position.x == 0 && transform.position.y == 0, "reload must start fresh");
        check(game.update(game.user_data, std::numeric_limits<float>::quiet_NaN()) == SAGE2_ERROR_ARGUMENT,
              "game must reject invalid variable delta");
        check(game.fixed_update(game.user_data, -1) == SAGE2_ERROR_ARGUMENT, "game must reject invalid fixed delta");
        for (int i = 0; i < 60; ++i) {
            constexpr float dt = 1.0f / 60.0f;
            ok(real.advance_time(engine, dt), "advance time");
            ok(game.update(game.user_data, dt), "game update");
            ok(game.fixed_update(game.user_data, dt), "game fixed update");
        }
        ok(real.transform_get(engine, entity, &transform), "final native transform");
        check(std::abs(transform.position.x - revision) < 0.00001f && std::abs(transform.position.y - 2) < 0.00001f,
              "60 ticks must match the actual loaded game revision");
        Sage2Timing timing{};
        ok(real.timing_get(engine, &timing), "native timing");
        check(timing.tick_index == entities.size() * 60, "exact native tick count");
        std::printf("60-tick verification: revision=%d entity=%llu x=%.6f y=%.6f tick=%llu\n", revision,
                    static_cast<unsigned long long>(entity), transform.position.x, transform.position.y,
                    static_cast<unsigned long long>(timing.tick_index));
    }
    void cleaned(std::size_t cycles) {
        Sage2Transform transform{};
        check(real.transform_get(engine, entities.back(), &transform) == SAGE2_ERROR_HANDLE, "shutdown must destroy entity");
        Sage2AssetInfo info{};
        ok(real.asset_get_info(engine, mesh, &info), "native assets survive game reload");
        check(logs.size() == cycles * 3, "init/complete/shutdown lifecycle counts");
        check(logs[logs.size() - 2] == "game:60-ticks", "game must confirm both 60-tick callback counts");
    }
};
void verify_init_guards(const Sage2GameApi& game, Fixture& fixture) {
    auto bad = fixture.bridge; bad.abi_version = 99;
    check(game.init(game.user_data, &bad, fixture.engine) == SAGE2_ERROR_ABI_VERSION, "game engine-version rejection");
    bad.abi_version = SAGE2_ABI_VERSION; bad.struct_size = 8;
    check(game.init(game.user_data, &bad, fixture.engine) == SAGE2_ERROR_BUFFER_SIZE, "game engine-size rejection");
    check(game.init(game.user_data, nullptr, fixture.engine) == SAGE2_ERROR_ARGUMENT, "game null engine rejection");
    check(fixture.entities.empty(), "rejected game init must not mutate the scene");
}
void run_aot(const std::filesystem::path& path) {
    Fixture fixture;
    check(!coreclr_loaded(), "shipping process must start without CoreCLR");
    auto* library = open_library(path);
    using GetApi = Sage2Result(SAGE2_CDECL*)(std::uint32_t, std::uint32_t, Sage2GameApi*);
    const auto get_api = reinterpret_cast<GetApi>(library_symbol(library, "sage2_game_get_api"));
    Sage2GameApi game{};
    check(get_api(99, sizeof(game), &game) == SAGE2_ERROR_ABI_VERSION && game.abi_version == 0, "AOT API version guard");
    check(get_api(SAGE2_ABI_VERSION, 8, &game) == SAGE2_ERROR_BUFFER_SIZE && game.abi_version == 0, "AOT API size guard");
    ok(get_api(SAGE2_ABI_VERSION, sizeof(game), &game), "AOT game export");
    ok(sage2_validate_game_api(&game), "AOT game ABI");
    verify_init_guards(game, fixture);
    ok(game.init(game.user_data, &fixture.bridge, fixture.engine), "AOT init");
    fixture.ticks(game, 1, 0, 0);
    game.shutdown(game.user_data); game = {};
    fixture.cleaned(1);
    check(!coreclr_loaded(), "Native AOT shipping path must not load CoreCLR");
    std::puts("PASS Native AOT: 60 ticks, lifecycle cleanup, no CoreCLR loaded; library retained until process exit");
}
void run_coreclr(const std::filesystem::path& root, const std::filesystem::path& bootstrap,
                 const std::filesystem::path& v1, const std::filesystem::path& v2, const std::filesystem::path& bad) {
    Fixture fixture;
    CoreClrHost host{root, bootstrap};
    check(coreclr_loaded(), "development process must actually load CoreCLR");
    check(host.load(v1.parent_path() / "missing-game.dll") == SAGE2_ERROR_NOT_FOUND, "missing game rejection");
    check(host.load(bad) == SAGE2_ERROR_ABI_VERSION, "incompatible game table rejection");
    check(host.game().init == nullptr, "failed load must leave native table empty");
    check(host.load(v1) == SAGE2_HOST_ERROR_STATE, "pending failed-load ALC blocks another load");
    std::uint32_t cycles{};
    ok(host.unload(&cycles), "failed-load ALC collection");
    for (int i = 0; i < 6; ++i) {
        const int revision = i % 2 + 1;
        const auto before = fixture.entities.size();
        const auto lookups = fixture.lookups;
        ok(host.load(revision == 1 ? v1 : v2), "collectible game load");
        if (i == 0) verify_init_guards(host.game(), fixture);
        check(host.load(v1) == SAGE2_HOST_ERROR_STATE, "cannot replace a running ALC");
        ok(host.initialize(fixture.bridge, fixture.engine), "JIT game init");
        if (i == 0) {
            std::thread wrong_owner{[&] {
                std::uint32_t untouched = 999;
                check(host.unload(&untouched) == SAGE2_ERROR_THREAD && untouched == 999,
                      "native wrapper must reject wrong-thread unload before calling shutdown");
                check(host.initialize(fixture.bridge, fixture.engine) == SAGE2_ERROR_THREAD,
                      "native wrapper must reject wrong-thread init");
                check(host.load(v1) == SAGE2_ERROR_THREAD, "native wrapper must reject wrong-thread load");
            }};
            wrong_owner.join();
        }
        auto unchanged = UINT32_MAX;
        check(host.api().unload(&host.game(), &unchanged) == SAGE2_HOST_ERROR_STATE && unchanged == UINT32_MAX,
              "host must refuse unload while native pointers are live");
        fixture.ticks(host.game(), revision, before, lookups);
        ok(host.unload(&cycles), "shutdown -> zero pointers -> collectible unload");
        check(host.game().init == nullptr && host.game().shutdown == nullptr && host.game().update == nullptr &&
              host.game().fixed_update == nullptr && host.game().user_data == nullptr, "all native pointers cleared");
        fixture.cleaned(static_cast<std::size_t>(i + 1));
        Sage2ScriptHostStats stats{};
        ok(host.api().stats(&stats), "host stats");
        check(stats.active == 0 && stats.collectible_alive == 0 && stats.loads == static_cast<unsigned>(i + 1) &&
              stats.unloads == static_cast<unsigned>(i + 2) && cycles > 0 && cycles <= 20, "ALC collection must be proven");
        std::printf("ALC collected: reload=%d gc_cycles=%u loads=%llu unloads=%llu\n", i + 1, cycles,
                    static_cast<unsigned long long>(stats.loads), static_cast<unsigned long long>(stats.unloads));
    }
    std::thread wrong_thread{[&] {
        Sage2ScriptHostStats stats{};
        check(host.api().stats(&stats) == SAGE2_ERROR_THREAD, "host owner-thread enforcement");
    }};
    wrong_thread.join();
    std::puts("PASS CoreCLR: six 60-tick runs, changed DLL behavior, failed-load cleanup, zeroed tables and seven collected ALCs");
}
}
int main(int argc, char** argv) {
    try {
#ifdef SAGE2_WITH_GRAPHICS
        if (argc == 1 || std::string{argv[1]} == "--window") return run_window(argc, argv);
#endif
        if (argc == 3 && std::string{argv[1]} == "--aot") run_aot(std::filesystem::absolute(argv[2]));
        else if (argc == 7 && std::string{argv[1]} == "--coreclr")
            run_coreclr(std::filesystem::absolute(argv[2]), std::filesystem::absolute(argv[3]),
                        std::filesystem::absolute(argv[4]), std::filesystem::absolute(argv[5]), std::filesystem::absolute(argv[6]));
        else throw std::runtime_error("usage: sage2_player --aot LIBRARY | --coreclr DOTNET_ROOT HOST_DLL GAME_V1 GAME_V2 BAD_GAME");
        return 0;
    } catch (const std::exception& error) { std::fprintf(stderr, "player: %s\n", error.what()); return 1; }
}
