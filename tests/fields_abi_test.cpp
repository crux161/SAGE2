// SPDX-License-Identifier: Apache-2.0
// M9 field bus through the C table, without graphics or an open world.
#include <sage2/sage2_fields_abi.h>
#include "check.h"
#include <cmath>
#include <cstdio>
#include <cstring>

int main() {
    Sage2EngineApi core{}; Sage2GameplayApi gameplay{}; Sage2FieldsApi fields{};
    CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof core, &core) == SAGE2_OK);
    CHECK(sage2_get_gameplay_api(SAGE2_GAMEPLAY_ABI_VERSION, sizeof gameplay, &gameplay) == SAGE2_OK);
    CHECK(sage2_get_fields_api(SAGE2_FIELDS_ABI_VERSION, sizeof fields, nullptr) == SAGE2_ERROR_ARGUMENT);
    CHECK(sage2_get_fields_api(99, sizeof fields, &fields) == SAGE2_ERROR_ABI_VERSION);
    CHECK(sage2_get_fields_api(SAGE2_FIELDS_ABI_VERSION, 8, &fields) == SAGE2_ERROR_BUFFER_SIZE && fields.struct_size == 0);
    CHECK(sage2_get_fields_api(SAGE2_FIELDS_ABI_VERSION, sizeof fields, &fields) == SAGE2_OK && fields.struct_size == sizeof fields);

    const Sage2EngineConfig config{SAGE2_ABI_VERSION, sizeof config, 16, 16, nullptr, nullptr};
    Sage2Engine one{}, two{};
    CHECK(core.create(&config, &one) == SAGE2_OK && core.create(&config, &two) == SAGE2_OK);
    Sage2WeatherState a{}, b{};
    CHECK(fields.weather_state_get(one, nullptr) == SAGE2_ERROR_ARGUMENT && fields.weather_state_get(0, &a) == SAGE2_ERROR_ENGINE);

    // Only physics ticks and advance() move the weather.
    CHECK(gameplay.physics_step(one, 1.0f / 60.0f) == SAGE2_OK);
    CHECK(gameplay.physics_step(one, -1.0f) != SAGE2_OK);
    Sage2WaterSample dry{}; const Sage2WorldPosition origin{};
    CHECK(fields.water_sample(one, &origin, &dry) == SAGE2_OK && dry.water == 0u && dry.normal.y == 1.0f); // no world, no sea
    CHECK(fields.weather_state_get(one, &a) == SAGE2_OK && std::abs(a.time_s - 1.0 / 60.0) < 1e-6);
    CHECK(fields.weather_advance(one, 86401.0f) == SAGE2_ERROR_ARGUMENT && fields.weather_advance(one, NAN) == SAGE2_ERROR_ARGUMENT);

    // A replica that is given the state and the same ticks stays identical.
    const Sage2WeatherTarget storm{22.0f, 200.0f, 0.8f, 0.7f, 1.0f, 9.0f, 8.0f, 0.6f, 0.7f, 0u};
    CHECK(fields.weather_target_set(one, &storm) == SAGE2_OK && fields.weather_advance(one, 3.0f) == SAGE2_OK);
    CHECK(fields.weather_state_get(one, &a) == SAGE2_OK && fields.weather_state_set(two, &a) == SAGE2_OK);
    for (int i = 0; i < 1200; ++i) CHECK(gameplay.physics_step(one, 1.0f / 60.0f) == SAGE2_OK && gameplay.physics_step(two, 1.0f / 60.0f) == SAGE2_OK);
    CHECK(fields.weather_state_get(one, &a) == SAGE2_OK && fields.weather_state_get(two, &b) == SAGE2_OK && std::memcmp(&a, &b, sizeof a) == 0);
    CHECK(a.wetness > 0.8f && std::abs(a.mist - 0.6f) < 1e-3f && std::abs(std::hypot(a.wind_x, a.wind_z) - 22.0f) < 1e-3f);

    // Bad values are refused and change nothing.
    auto bad = storm; bad.wind_speed_mps = 61.0f;
    CHECK(fields.weather_target_set(one, &bad) == SAGE2_ERROR_ARGUMENT);
    auto state = a; state.ice = -0.1f;
    CHECK(fields.weather_state_set(one, &state) == SAGE2_ERROR_ARGUMENT);
    const Sage2WorldPosition here{12.0, 5.0, -7.0}, nowhere{NAN, 0, 0};
    Sage2FieldSample before{}, after{};
    CHECK(fields.sample(one, &nowhere, &before) == SAGE2_ERROR_ARGUMENT && fields.sample(one, &here, &before) == SAGE2_OK);
    CHECK(before.friction_scale < 0.8f && before.wetness == a.wetness && std::hypot(before.wind.x, before.wind.z) > 2.0f);

    Sage2FieldImpulse hits[2]{};
    for (auto& h : hits) { h.position = here; h.outward_mps = 60.0f; h.radius_m = 10.0f; h.duration_s = 1.0f; h.heat = 1.0f; }
    CHECK(fields.impulses_add(one, hits, 2) == SAGE2_OK);
    hits[1].radius_m = 0.0f;
    CHECK(fields.impulses_add(one, hits, 2) == SAGE2_ERROR_ARGUMENT && fields.impulses_add(one, nullptr, 1) == SAGE2_ERROR_ARGUMENT && fields.impulses_add(one, nullptr, 0) == SAGE2_OK);
    CHECK(fields.impulses_add(one, hits, SAGE2_FIELDS_MAX_IMPULSES + 1) == SAGE2_ERROR_ARGUMENT);
    Sage2FieldStats stats{};
    CHECK(fields.stats_get(one, &stats) == SAGE2_OK && stats.impulses == 2 && stats.impulses_alive == 2 && stats.probe_valid == 0 && stats.gpu_updates == 0);
    CHECK(fields.sample(one, &here, &after) == SAGE2_OK && std::memcmp(&before, &after, sizeof before) == 0); // gameplay does not feel them

    Sage2FieldSettings settings{};
    CHECK(fields.settings_get(one, &settings) == SAGE2_OK && settings.cosmetic_fields == 1);
    settings.cosmetic_fields = 2;
    CHECK(fields.settings_set(one, &settings) == SAGE2_ERROR_ARGUMENT);
    settings.cosmetic_fields = 0; settings.plain_haze = 2;
    CHECK(fields.settings_set(one, &settings) == SAGE2_ERROR_ARGUMENT);
    settings.plain_haze = 1; settings.clear_sky = 2;
    CHECK(fields.settings_set(one, &settings) == SAGE2_ERROR_ARGUMENT);
    settings.clear_sky = 1;
    CHECK(fields.settings_set(one, &settings) == SAGE2_OK);
    CHECK(core.destroy(one) == SAGE2_OK && core.destroy(two) == SAGE2_OK);
    std::puts("fields ABI ok");
}
