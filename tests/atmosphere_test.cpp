// SPDX-License-Identifier: Apache-2.0
// Unit tests for Hillaire EGSR 2020 Atmosphere physics, triangular-PDF blue-noise
// dithering, and the C11 Sage2AtmosphereApi contract.
#include "render/atmosphere.hpp"
#include "check.h"
#include <cmath>
#include <cstdio>

using namespace sage2::math;
using namespace sage2::render;

int main() {
    // 1. Phase functions integrate to 1.0 over the unit sphere (2*pi * int_{-1}^1 P(mu) dmu = 1).
    {
        constexpr int kN = 2000;
        double rayleigh_int = 0.0;
        double mie_int = 0.0;
        const double dmu = 2.0 / kN;
        for (int i = 0; i < kN; ++i) {
            const float mu = static_cast<float>(-1.0 + (i + 0.5) * dmu);
            rayleigh_int += rayleigh_phase(mu) * dmu * (2.0 * kPi);
            mie_int += cornette_shanks_mie_phase(mu, 0.8f) * dmu * (2.0 * kPi);
        }
        CHECK(std::abs(rayleigh_int - 1.0) < 1e-3);
        CHECK(std::abs(mie_int - 1.0) < 5e-3);
        // Forward scattering dominates for Mie g = 0.8
        CHECK(cornette_shanks_mie_phase(0.95f, 0.8f) > cornette_shanks_mie_phase(-0.95f, 0.8f) * 20.0f);
    }

    // 2. Transmittance physics: zenith > horizon, red > blue at sea level, high altitude -> ~1.
    {
        auto s = default_atmosphere_settings();
        const Vec3 sea_origin{0.0f, s.planet_radius_km, 0.0f};
        const Vec3 tr_zenith = compute_sun_transmittance(sea_origin, {0.0f, 1.0f, 0.0f}, s);
        const Vec3 tr_horizon = compute_sun_transmittance(sea_origin, {1.0f, 0.0f, 0.0f}, s);
        const Vec3 tr_space = compute_sun_transmittance({0.0f, s.planet_radius_km + s.atmosphere_thickness_km * 0.99f, 0.0f},
                                                        {0.0f, 1.0f, 0.0f}, s);
        CHECK(tr_zenith.x > 0.85f && tr_zenith.x <= 1.0f);
        CHECK(tr_zenith.x > tr_zenith.y && tr_zenith.y > tr_zenith.z); // Blue scatters more than red
        CHECK(tr_zenith.z > tr_horizon.z * 5.0f);                      // Horizon strongly attenuates blue
        CHECK(tr_horizon.x > tr_horizon.z);                            // Sunset red dominates transmittance
        CHECK(tr_space.x > 0.99f && tr_space.y > 0.99f && tr_space.z > 0.99f);
    }

    // 3. Sky radiance physics: blue zenith sky at midday, warmer sunset horizon, bright solar disc.
    {
        auto s = default_atmosphere_settings();
        s.sun_azimuth_deg = 0.0f;
        s.sun_elevation_deg = 45.0f;
        const auto zenith = evaluate_sky_cpu(s, {0.0f, 1.0f, 0.0f});
        CHECK(zenith.radiance[2] > zenith.radiance[0]); // Midday zenith is blue
        CHECK(zenith.radiance[2] > 0.05f);

        const Vec3 sun_dir = sun_direction_from_angles(s.sun_azimuth_deg, s.sun_elevation_deg);
        const auto toward_sun = evaluate_sky_cpu(s, sun_dir);
        CHECK(toward_sun.radiance[0] > zenith.radiance[0] * 10.0f); // Solar disc visible

        // Sunset near horizon: red/orange overtakes blue along horizon toward setting sun
        s.sun_elevation_deg = 1.5f;
        const auto sunset_horizon = evaluate_sky_cpu(s, {0.0f, 0.03f, 0.9995f});
        CHECK(sunset_horizon.radiance[0] > sunset_horizon.radiance[2]);
    }

    // 4. Triangular-PDF blue-noise remapping: continuous at 0.5, exact range [-1, 1], zero mean, variance 1/6.
    {
        CHECK(std::abs(remap_noise_triangular(0.0f) - (-1.0f)) < 1e-6f);
        CHECK(std::abs(remap_noise_triangular(0.5f)) < 1e-6f);
        CHECK(std::abs(remap_noise_triangular(1.0f) - 1.0f) < 1e-6f);
        CHECK(std::abs(remap_noise_triangular(0.49999f) - remap_noise_triangular(0.50001f)) < 1e-2f);

        double sum = 0.0, sum2 = 0.0;
        constexpr int kSamples = 10000;
        for (int i = 0; i < kSamples; ++i) {
            const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(kSamples);
            const float t = remap_noise_triangular(u);
            CHECK(t >= -1.0f && t <= 1.0f);
            sum += t;
            sum2 += t * t;
        }
        const double mean = sum / kSamples;
        const double var = sum2 / kSamples;
        CHECK(std::abs(mean) < 1e-4);
        CHECK(std::abs(var - (1.0 / 6.0)) < 2e-3);

        // Interleaved gradient noise spans [0, 1) cleanly across pixels
        float min_ign = 1.0f, max_ign = 0.0f;
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 32; ++x) {
                const float v = interleaved_gradient_noise(static_cast<float>(x), static_cast<float>(y));
                CHECK(v >= 0.0f && v < 1.0f);
                min_ign = std::min(min_ign, v);
                max_ign = std::max(max_ign, v);
            }
        }
        CHECK(min_ign < 0.05f && max_ign > 0.95f);
    }

    // Ground haze: the closed form agrees with summing density along the ray, whichever way it crosses the layer.
    for (const HeightFog f : {HeightFog{1.0f / 1500.0f, 22.0f, 16.0f}, HeightFog{1.0f / 11000.0f, 60.0f, 160.0f}})
        for (float height : {-5.0f, 20.0f, 40.0f, 300.0f}) for (float dir : {-0.8f, -0.05f, -0.001f, 0.0f, 0.001f, 0.05f, 0.8f}) for (float distance : {10.0f, 400.0f, 5000.0f}) {
            double sum = 0;
            constexpr int steps = 20000;
            for (int i = 0; i < steps; ++i) {
                const double above = height - f.base + static_cast<double>(dir) * distance * (i + 0.5) / steps;
                sum += std::exp(-std::max(above, 0.0) / f.falloff) * f.density * distance / steps;
            }
            CHECK(std::abs(height_fog_depth(f, height, dir, distance) - sum) < 0.01 * sum + 1e-5);
        }

    // 5. C11 ABI table negotiation, argument validation, and CPU evaluation round-trip.
    {
        Sage2AtmosphereApi api{};
        CHECK(sage2_get_atmosphere_api(SAGE2_ATMOSPHERE_ABI_VERSION + 1u, sizeof(api), &api) == SAGE2_ERROR_ABI_VERSION);
        CHECK(sage2_get_atmosphere_api(SAGE2_ATMOSPHERE_ABI_VERSION, sizeof(api) - 1u, &api) == SAGE2_ERROR_BUFFER_SIZE);
        CHECK(sage2_get_atmosphere_api(SAGE2_ATMOSPHERE_ABI_VERSION, sizeof(api), &api) == SAGE2_OK);
        CHECK(api.settings_get && api.settings_set && api.evaluate_sky_cpu && api.evaluate_transmittance_cpu);

        auto s = default_atmosphere_settings();
        const Sage2Vec3 up{0.0f, 1.0f, 0.0f};
        Sage2AtmosphereSample sample{};
        CHECK(api.evaluate_sky_cpu(&s, &up, &sample) == SAGE2_OK);
        CHECK(sample.radiance[2] > 0.0f && sample.transmittance[3] > 0.5f);

        Sage2Vec3 tr{};
        CHECK(api.evaluate_transmittance_cpu(&s, 0.1f, 1.0f, &tr) == SAGE2_OK);
        CHECK(tr.x > tr.z && tr.z > 0.5f);

        // Reject out-of-range settings
        s.mie_anisotropy = 1.5f;
        CHECK(api.evaluate_sky_cpu(&s, &up, &sample) == SAGE2_ERROR_ARGUMENT);
        s = default_atmosphere_settings();
        const Sage2Vec3 zero{0.0f, 0.0f, 0.0f};
        CHECK(api.evaluate_sky_cpu(&s, &zero, &sample) == SAGE2_ERROR_ARGUMENT);
    }

    std::printf("PASS atmosphere_test: Hillaire sky/transmittance, phase normalization, triangular dither PDF, C11 ABI\n");
    return 0;
}
