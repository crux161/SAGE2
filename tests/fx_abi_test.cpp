// SPDX-License-Identifier: Apache-2.0
// The effects table without a GPU: version negotiation, argument checks and status codes.
#include <sage2/sage2_fx_abi.h>
#include "check.h"
#include <cstdint>
#include <cstdio>
#include <initializer_list>

int main() {
    Sage2FxApi fx{};
    CHECK(sage2_get_fx_api(SAGE2_FX_ABI_VERSION, sizeof(fx), nullptr) == SAGE2_ERROR_ARGUMENT);
    CHECK(sage2_get_fx_api(SAGE2_FX_ABI_VERSION + 1, sizeof(fx), &fx) == SAGE2_ERROR_ABI_VERSION);
    CHECK(sage2_get_fx_api(SAGE2_FX_ABI_VERSION, sizeof(fx) - 1, &fx) == SAGE2_ERROR_BUFFER_SIZE);
    CHECK(sage2_get_fx_api(SAGE2_FX_ABI_VERSION, sizeof(fx), &fx) == SAGE2_OK);
    CHECK(fx.abi_version == SAGE2_FX_ABI_VERSION && fx.struct_size == sizeof(fx));

    Sage2EngineApi core{};
    CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(core), &core) == SAGE2_OK);
    const Sage2EngineConfig config{SAGE2_ABI_VERSION, sizeof(config), 16, 16, nullptr, nullptr};
    Sage2Engine engine{};
    CHECK(core.create(&config, &engine) == SAGE2_OK);
#ifdef EXPECT_RESHADE_FX
    const Sage2Result expected = SAGE2_GRAPHICS_STATE; // no graphics device yet
#else
    const Sage2Result expected = SAGE2_GRAPHICS_UNSUPPORTED;
#endif
    const Sage2StringView text{"a", 1, 0}, empty{nullptr, 0, 0}, reserved{"a", 1, 1}, zero{"a\0b", 3, 0};
    Sage2FxSettings settings{};
    Sage2FxStats stats{};
    Sage2FxEffect effect{};
    Sage2FxValue value{};
    std::uint32_t count{};
    CHECK(fx.settings_get(engine, &settings) == expected && fx.settings_get(engine, nullptr) == SAGE2_ERROR_ARGUMENT);
    CHECK(fx.stats(engine, &stats) == expected && fx.stats(engine, nullptr) == SAGE2_ERROR_ARGUMENT);
    CHECK(fx.load(engine, text, &effect) == expected && fx.load(engine, text, nullptr) == SAGE2_ERROR_ARGUMENT);
    for (const auto& bad : {empty, reserved, zero}) {
        CHECK(fx.load(engine, bad, &effect) == SAGE2_ERROR_ARGUMENT);
        CHECK(fx.add_search_path(engine, bad) == SAGE2_ERROR_ARGUMENT);
        CHECK(fx.preset_load(engine, bad) == SAGE2_ERROR_ARGUMENT);
        CHECK(fx.technique_enable(engine, 1, bad, 1) == SAGE2_ERROR_ARGUMENT);
    }
    CHECK(fx.technique_enable(engine, 1, text, 2) == SAGE2_ERROR_ARGUMENT);
    CHECK(fx.effects(engine, nullptr, 0, &count) == expected && fx.effects(engine, nullptr, 1, &count) == SAGE2_ERROR_ARGUMENT);
    CHECK(fx.techniques(engine, nullptr, 0, nullptr) == SAGE2_ERROR_ARGUMENT);
    CHECK(fx.uniform_get(engine, 1, 0, 0, 1, &value) == expected && fx.uniform_set(engine, 1, 0, 0, 1, nullptr) == SAGE2_ERROR_ARGUMENT);
    CHECK(fx.log(engine, 0, nullptr, 0, &count) == expected);
    CHECK(fx.reload(engine, 0) == expected && fx.unload(engine, 1) == expected);
    CHECK(fx.stats(engine + 99, &stats) == SAGE2_ERROR_ENGINE);
    CHECK(core.destroy(engine) == SAGE2_OK);
    std::puts("PASS fx abi");
    return 0;
}
