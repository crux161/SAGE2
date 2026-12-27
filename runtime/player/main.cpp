// SPDX-License-Identifier: Apache-2.0
#include "script_host.hpp"
#include <sage2/sage2_gameplay_abi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef SAGE2_WITH_GRAPHICS
int run_window(int, char**);
int run_world_tour(int, char**);
int run_fx_self_test(int argc, char** argv);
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

struct M2Fixture {
    Sage2EngineApi core{};
    Sage2GameplayApi gp{};
    Sage2Engine engine{};
    std::vector<std::string> logs;

    explicit M2Fixture(const std::filesystem::path& manifest_path) {
        ok(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(core), &core), "M2 engine API");
        ok(sage2_get_gameplay_api(SAGE2_GAMEPLAY_ABI_VERSION, sizeof(gp), &gp), "M2 gameplay API");
        const Sage2EngineConfig config{SAGE2_ABI_VERSION, sizeof(config), 256, 256, &logger, this};
        ok(core.create(&config, &engine), "M2 engine create");
        const std::string mp = manifest_path.string();
        std::uint32_t loaded = 0;
        ok(gp.manifest_load(engine, {mp.data(), static_cast<std::uint32_t>(mp.size()), 0}, &loaded), "M2 manifest_load");
        check(loaded >= 1, "M2 manifest must populate AssetRegistry without SQLite");
        std::printf("M2 manifest loaded (zero SQLite): entries=%u path=%s\n", loaded, mp.c_str());
    }
    ~M2Fixture() { if (engine) (void)core.destroy(engine); }
    static void SAGE2_CDECL logger(void* user, Sage2LogLevel, Sage2StringView text) noexcept {
        auto& f = *static_cast<M2Fixture*>(user);
        f.logs.emplace_back(text.data, text.len);
        std::printf("m2-managed: %.*s\n", static_cast<int>(text.len), text.data);
    }
    bool has_log(const char* needle) const {
        return std::find(logs.begin(), logs.end(), needle) != logs.end();
    }
    void verify_generated_inspector(float expected_roll_force, float next_roll_force) {
        std::uint32_t type_count = 0;
        ok(gp.script_type_count(engine, &type_count), "script_type_count");
        check(type_count == 1, "SourceGen must register MarbleController");
        Sage2ScriptTypeDesc td{};
        ok(gp.script_get_type(engine, 0, &td), "script_get_type");
        check(std::string_view{td.name} == "MarbleController" && td.property_count == 4,
              "MarbleController generated metadata mismatch");
        Sage2PropertyDesc prop0{};
        ok(gp.script_get_property(engine, td.type_id, 0, &prop0), "script_get_property(0)");
        check(std::string_view{prop0.name} == "Roll Force", "property 0 must be Roll Force");
        float cur = 0.0f;
        ok(gp.script_property_get_f32(engine, td.type_id, 0, &cur), "script_property_get_f32");
        check(std::abs(cur - expected_roll_force) < 1e-3f, "authored Roll Force must persist/initialize accurately");
        ok(gp.script_property_set_f32(engine, td.type_id, 0, next_roll_force), "script_property_set_f32");
    }
    void drive_marble(const Sage2GameApi& game, void* user) {
        constexpr float dt = 1.0f / 60.0f;
        // Let marble drop onto floor and settle (30 ticks), then roll +X into goal trigger (120 ticks).
        Sage2InputState input{};
        for (int i = 0; i < 150; ++i) {
            input.move_x = (i >= 20) ? 1.0f : 0.0f;
            input.move_y = 0.0f;
            input.buttons = (i == 35) ? SAGE2_INPUT_BTN_JUMP : 0u;
            ok(gp.input_set(engine, &input), "input_set");
            ok(core.advance_time(engine, dt), "advance_time");
            ok(game.update(user, dt), "marble update");
            ok(game.fixed_update(user, dt), "marble fixed_update");
        }
        // Trigger explicit reset -> pose & both linear/angular velocities reset cleanly.
        input = {};
        input.buttons = SAGE2_INPUT_BTN_RESET;
        ok(gp.input_set(engine, &input), "input_set reset");
        ok(game.fixed_update(user, dt), "marble reset tick");
        input.buttons = 0;
        ok(gp.input_set(engine, &input), "input_set clear");
    }
};

void run_m2_aot(const std::filesystem::path& aot_lib, const std::filesystem::path& manifest_path) {
    check(!coreclr_loaded(), "M2 Native AOT player must start without CoreCLR");
    M2Fixture fix{manifest_path};
    auto* lib = open_library(aot_lib);
    using GetApi = Sage2Result(SAGE2_CDECL*)(std::uint32_t, std::uint32_t, Sage2GameApi*);
    const auto get_api = reinterpret_cast<GetApi>(library_symbol(lib, "sage2_game_get_api"));
    Sage2GameApi game{};
    ok(get_api(SAGE2_ABI_VERSION, sizeof(game), &game), "M2 AOT game export");
    ok(sage2_validate_game_api(&game), "M2 AOT validate");
    ok(game.init(&fix.gp, &fix.core, fix.engine), "M2 AOT marble init");
    fix.verify_generated_inspector(18.0f, 32.0f);
    fix.drive_marble(game, &fix.gp);
    game.shutdown(&fix.gp);
    check(fix.has_log("marble:init:v1"), "M2 AOT init log");
    check(fix.has_log("marble:goal"), "M2 AOT marble must trigger Jolt goal sensor");
    check(fix.has_log("marble:reset"), "M2 AOT marble must execute pose+velocity reset");
    check(fix.has_log("marble:contacts"), "M2 AOT must drain Jolt contacts on scripting thread");
    check(!coreclr_loaded(), "M2 Native AOT player must finish without CoreCLR");
    std::puts("PASS M2 Native AOT: cooked manifest (zero SQLite), SourceGen metadata, Jolt MarbleCourse goal/contacts/reset");
}

void run_m2_coreclr(const std::filesystem::path& root, const std::filesystem::path& bootstrap,
                    const std::filesystem::path& v1, const std::filesystem::path& v2,
                    const std::filesystem::path& manifest_path) {
    M2Fixture fix{manifest_path};
    CoreClrHost host{root, bootstrap};
    check(coreclr_loaded(), "M2 CoreCLR host must load CoreCLR");
    std::uint32_t cycles{};
    for (int run = 0; run < 2; ++run) {
        const bool is_v2 = (run == 1);
        ok(host.load(is_v2 ? v2 : v1), "M2 CoreCLR load");
        ok(host.initialize(fix.core, fix.engine, &fix.gp), "M2 CoreCLR marble init");
        // Verify authored Roll Force persists across hot-reload (18.0 -> 34.0 on v1, still 34.0 on v2!).
        fix.verify_generated_inspector(is_v2 ? 34.0f : 18.0f, 34.0f);
        fix.drive_marble(host.game(), &fix.gp);
        ok(host.unload(&cycles), "M2 CoreCLR quiesce + unload");
        Sage2ScriptHostStats stats{};
        ok(host.api().stats(&stats), "M2 host stats");
        check(stats.active == 0 && stats.collectible_alive == 0 && cycles > 0 && cycles <= 20,
              "M2 collectible ALC must unload cleanly after physics quiesce");
        std::printf("M2 reload cycle %d complete: gc_cycles=%u\n", run + 1, cycles);
    }
    check(fix.has_log("marble:init:v1") && fix.has_log("marble:init:v2"), "M2 CoreCLR v1->v2 reload logs");
    check(fix.has_log("marble:goal") && fix.has_log("marble:reset"), "M2 CoreCLR goal + reset logs");
    std::puts("PASS M2 CoreCLR: SourceGen persistence across reload, Jolt MarbleCourse, clean ALC unload");
}

// Runs any project's game library without a window: --run-aot and --run-coreclr.
struct ProjectRun {
    inline static ProjectRun* active{};
    Sage2EngineApi real{}, bridge{};
    Sage2GameplayApi gameplay{};
    Sage2Engine engine{};
    std::vector<Sage2Entity> entities;

    ProjectRun() {
        ok(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(real), &real), "engine API");
        ok(sage2_get_gameplay_api(SAGE2_GAMEPLAY_ABI_VERSION, sizeof(gameplay), &gameplay), "gameplay API");
        const Sage2EngineConfig config{SAGE2_ABI_VERSION, sizeof(config), 4096, 4096, &logger, nullptr};
        ok(real.create(&config, &engine), "engine create");
        bridge = real;
        bridge.entity_create = &entity_create;
        active = this;
    }
    ~ProjectRun() { if (engine) (void)real.destroy(engine); active = nullptr; }
    static void SAGE2_CDECL logger(void*, Sage2LogLevel, Sage2StringView text) noexcept {
        std::printf("game: %.*s\n", static_cast<int>(text.len), text.data);
    }
    static Sage2Result SAGE2_CDECL entity_create(Sage2Engine token, Sage2Entity* out) noexcept {
        const auto result = active->real.entity_create(token, out);
        if (result == SAGE2_OK) active->entities.push_back(*out);
        return result;
    }
    void play(const Sage2GameApi& game, unsigned ticks) {
        constexpr float dt = 1.0f / 60.0f;
        for (unsigned i = 0; i < ticks; ++i) {
            ok(real.advance_time(engine, dt), "advance time");
            ok(game.update(&gameplay, dt), "game update");
            ok(game.fixed_update(&gameplay, dt), "game fixed update");
        }
        Sage2Timing timing{};
        ok(real.timing_get(engine, &timing), "engine timing");
        check(timing.tick_index % ticks == 0 && timing.tick_index != 0, "every tick must reach the engine");
        // Read back from the engine, so this shows what the game really did.
        for (const auto entity : entities) {
            Sage2Transform t{};
            if (real.transform_get(engine, entity, &t) == SAGE2_OK)
                std::printf("entity %llu at %.4f %.4f %.4f\n", static_cast<unsigned long long>(entity), t.position.x, t.position.y, t.position.z);
        }
        ok(gameplay.physics_quiesce(engine), "physics quiesce");
    }
    void left_clean() {
        Sage2Transform t{};
        for (const auto entity : entities)
            if (real.transform_get(engine, entity, &t) == SAGE2_OK) std::printf("warning: the game left entity %llu behind\n", static_cast<unsigned long long>(entity));
        entities.clear();
    }
};
unsigned tick_count(const char* text) {
    const auto value = std::strtoul(text, nullptr, 10);
    check(value > 0 && value <= 1000000, "the number of ticks must be 1 to 1000000");
    return static_cast<unsigned>(value);
}
void run_project_aot(const std::filesystem::path& library, unsigned ticks) {
    ProjectRun run;
    using GetApi = Sage2Result(SAGE2_CDECL*)(std::uint32_t, std::uint32_t, Sage2GameApi*);
    const auto get_api = reinterpret_cast<GetApi>(library_symbol(open_library(library), "sage2_game_get_api"));
    Sage2GameApi game{};
    ok(get_api(SAGE2_ABI_VERSION, sizeof(game), &game), "game export");
    ok(sage2_validate_game_api(&game), "game ABI");
    ok(game.init(&run.gameplay, &run.bridge, run.engine), "game init");
    run.play(game, ticks);
    game.shutdown(&run.gameplay);
    run.left_clean();
    check(!coreclr_loaded(), "a Native AOT game must not load CoreCLR");
    std::printf("PASS project (Native AOT): %u ticks, no CoreCLR loaded\n", ticks);
}
void run_project_coreclr(const std::filesystem::path& root, const std::filesystem::path& bootstrap,
                         const std::filesystem::path& assembly, unsigned ticks) {
    ProjectRun run;
    CoreClrHost host{root, bootstrap};
    // Twice: a project must also survive the reload that SAGE·Lab does.
    for (int pass = 0; pass < 2; ++pass) {
        ok(host.load(assembly), "load the game assembly");
        ok(host.initialize(run.bridge, run.engine, &run.gameplay), "game init");
        run.play(host.game(), ticks);
        std::uint32_t cycles{};
        ok(host.unload(&cycles), "unload the game assembly");
        run.left_clean();
    }
    std::printf("PASS project (CoreCLR): %u ticks, twice, with a clean unload after each\n", ticks);
}
}
int main(int argc, char** argv) {
    try {
#ifdef SAGE2_WITH_GRAPHICS
        if (argc > 1 && (std::string{argv[1]} == "--world" || std::string{argv[1]} == "--world-shots" || std::string{argv[1]} == "--m8-self-test" || std::string{argv[1]} == "--m9-self-test"))
            return run_world_tour(argc, argv);
        if (argc > 1 && std::string{argv[1]} == "--fx-self-test") return run_fx_self_test(argc, argv);
        if (argc == 1 || std::string{argv[1]} == "--window" || std::string{argv[1]} == "--fx" || std::string{argv[1]} == "--play" ||
            std::string{argv[1]} == "--play-self-test" || std::string{argv[1]} == "--play-clock-test" || std::string{argv[1]} == "--m5-self-test" ||
            std::string{argv[1]} == "--m6-self-test" || std::string{argv[1]} == "--m7-self-test" ||
            std::string{argv[1]} == "--m4-self-test") return run_window(argc, argv);
#endif
        if (argc == 3 && std::string{argv[1]} == "--aot") run_aot(std::filesystem::absolute(argv[2]));
        else if (argc == 7 && std::string{argv[1]} == "--coreclr")
            run_coreclr(std::filesystem::absolute(argv[2]), std::filesystem::absolute(argv[3]),
                        std::filesystem::absolute(argv[4]), std::filesystem::absolute(argv[5]), std::filesystem::absolute(argv[6]));
        else if (argc == 4 && std::string{argv[1]} == "--m2-aot")
            run_m2_aot(std::filesystem::absolute(argv[2]), std::filesystem::absolute(argv[3]));
        else if (argc == 7 && std::string{argv[1]} == "--m2-coreclr")
            run_m2_coreclr(std::filesystem::absolute(argv[2]), std::filesystem::absolute(argv[3]),
                           std::filesystem::absolute(argv[4]), std::filesystem::absolute(argv[5]),
                           std::filesystem::absolute(argv[6]));
        else if (argc == 4 && std::string{argv[1]} == "--run-aot")
            run_project_aot(std::filesystem::absolute(argv[2]), tick_count(argv[3]));
        else if (argc == 6 && std::string{argv[1]} == "--run-coreclr")
            run_project_coreclr(std::filesystem::absolute(argv[2]), std::filesystem::absolute(argv[3]),
                                std::filesystem::absolute(argv[4]), tick_count(argv[5]));
        else throw std::runtime_error("usage: sage2_player --run-aot LIBRARY TICKS | --run-coreclr DOTNET HOST ASSEMBLY TICKS | --aot LIBRARY | --coreclr DOTNET HOST V1 V2 BAD | --m2-aot LIB MANIFEST | --m2-coreclr DOTNET HOST V1 V2 MANIFEST");
        return 0;
    // libnethost.a brings private type info for std::exception that never matches the one libc++
    // throws on macOS, so the class our own errors use is named first.
    } catch (const std::runtime_error& error) { std::fprintf(stderr, "player: %s\n", error.what()); return 1;
    } catch (const std::exception& error) { std::fprintf(stderr, "player: %s\n", error.what()); return 1;
    } catch (...) { std::fputs("player: unexpected error\n", stderr); return 1; }
}
