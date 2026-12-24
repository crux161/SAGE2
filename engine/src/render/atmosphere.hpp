// SPDX-License-Identifier: Apache-2.0
// Physically-based Hillaire EGSR 2020 Atmosphere (Rayleigh + Cornette-Shanks Mie +
// Ozone tent absorption + energy-conserving step integral) and exact symmetric
// triangular-PDF blue-noise dithering (adapted from reference/Geographical-Adventures
// with Rayleigh phase restored and triangular-PDF bias fixed).
// Pure C++23, zero exceptions, zero RTTI, zero external dependencies.
#pragma once

#include "math.hpp"
#include <sage2/sage2_atmosphere_abi.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sage2::render {

struct MediumSample {
    math::Vec3 rayleigh_scattering{};
    float mie_scattering{};
    math::Vec3 extinction{};
};

[[nodiscard]] inline Sage2AtmosphereSettings default_atmosphere_settings() noexcept {
    Sage2AtmosphereSettings s{};
    s.enabled = 0u; // Off by default so existing HDR-skybox Look-Dev scenes stay unchanged until enabled
    s.dither_enabled = 1u;
    s.sun_azimuth_deg = 35.0f;
    s.sun_elevation_deg = 22.0f;
    s.sun_intensity = 20.0f;
    s.sun_disc_radius_deg = 0.54f;
    s.planet_radius_km = 6360.0f;
    s.atmosphere_thickness_km = 100.0f;
    s.camera_altitude_km = 0.1f;
    s.rayleigh_scale = 1.0f;
    s.mie_scale = 1.0f;
    s.mie_anisotropy = 0.8f;
    s.ozone_scale = 1.0f;
    s.aerial_strength = 1.0f;
    s.aerial_max_distance_km = 32.0f;
    s.dither_strength = 1.0f;
    return s;
}

[[nodiscard]] inline bool validate_atmosphere_settings(const Sage2AtmosphereSettings& s) noexcept {
    if (s.enabled > 1u || s.dither_enabled > 1u) return false;
    const float vals[] = {
        s.sun_azimuth_deg, s.sun_elevation_deg, s.sun_intensity, s.sun_disc_radius_deg,
        s.planet_radius_km, s.atmosphere_thickness_km, s.camera_altitude_km,
        s.rayleigh_scale, s.mie_scale, s.mie_anisotropy, s.ozone_scale,
        s.aerial_strength, s.aerial_max_distance_km, s.dither_strength
    };
    for (float v : vals) {
        if (!std::isfinite(v)) return false;
    }
    if (s.sun_elevation_deg < -90.0f || s.sun_elevation_deg > 90.0f) return false;
    if (s.sun_intensity < 0.0f || s.sun_intensity > 1000.0f) return false;
    if (s.sun_disc_radius_deg < 0.05f || s.sun_disc_radius_deg > 15.0f) return false;
    if (s.planet_radius_km < 10.0f || s.atmosphere_thickness_km < 1.0f) return false;
    if (s.camera_altitude_km < 0.0f || s.camera_altitude_km >= s.atmosphere_thickness_km) return false;
    if (s.rayleigh_scale < 0.0f || s.mie_scale < 0.0f || s.ozone_scale < 0.0f) return false;
    if (s.mie_anisotropy < -0.95f || s.mie_anisotropy > 0.95f) return false;
    if (s.aerial_strength < 0.0f || s.aerial_strength > 2.0f) return false;
    if (s.aerial_max_distance_km < 0.1f || s.aerial_max_distance_km > 500.0f) return false;
    if (s.dither_strength < 0.0f || s.dither_strength > 2.0f) return false;
    return true;
}

[[nodiscard]] inline math::Vec3 sun_direction_from_angles(float azimuth_deg, float elevation_deg) noexcept {
    const float az = azimuth_deg * math::kDegToRad;
    const float el = elevation_deg * math::kDegToRad;
    const float ce = std::cos(el);
    return math::normalize({std::sin(az) * ce, std::sin(el), std::cos(az) * ce});
}

// Ground haze: constant density up to `base`, then thinning by 1/e every `falloff` metres. height_fog_depth()
// is its exact optical depth along a straight ray; fog_depth() in shaders/lighting_svgf.slang is the same code.
struct HeightFog { float density{}, base{}, falloff{50.0f}; };
[[nodiscard]] inline float height_fog_depth(const HeightFog& f, float height, float dir_y, float distance) noexcept {
    const float a = height - f.base, b = a + dir_y * distance;
    const auto column = [&](float h) { return h <= 0.0f ? h : f.falloff * (1.0f - std::exp(-h / f.falloff)); };
    const float mean = std::abs(b - a) > 0.05f * f.falloff ? (column(b) - column(a)) / (b - a) : std::exp(-std::max(0.5f * (a + b), 0.0f) / f.falloff);
    return f.density * distance * mean;
}

// Rayleigh phase function normalized over the unit sphere (integral = 1).
[[nodiscard]] inline float rayleigh_phase(float cos_theta) noexcept {
    return (3.0f / (16.0f * math::kPi)) * (1.0f + cos_theta * cos_theta);
}

// Cornette-Shanks Mie phase function normalized over the unit sphere (integral = 1).
[[nodiscard]] inline float cornette_shanks_mie_phase(float cos_theta, float g) noexcept {
    const float g2 = g * g;
    const float num = (1.0f - g2) * (1.0f + cos_theta * cos_theta);
    const float base = std::max(1.0f + g2 - 2.0f * g * cos_theta, 1e-5f);
    const float denom = (2.0f + g2) * base * std::sqrt(base);
    return (3.0f / (8.0f * math::kPi)) * (num / denom);
}

// Ray-sphere intersection centered at origin.
// Returns {t_near (clamped >= 0 if inside), segment_length} or {1e30, 0} on miss.
struct SphereHit {
    float t_near{1e30f};
    float t_through{0.0f};
};

[[nodiscard]] inline SphereHit ray_sphere_origin(math::Vec3 origin, math::Vec3 dir, float radius) noexcept {
    const float b = math::dot(origin, dir);
    const float c = math::dot(origin, origin) - radius * radius;
    const float disc = b * b - c;
    if (disc <= 0.0f) return {};
    const float s = std::sqrt(disc);
    const float t0 = -b - s;
    const float t1 = -b + s;
    if (t1 < 0.0f) return {};
    const float near_t = std::max(0.0f, t0);
    return {near_t, std::max(0.0f, t1 - near_t)};
}

// Returns nearest positive intersection distance to sphere centered at origin, or -1 on miss.
[[nodiscard]] inline float ray_intersect_sphere_nearest(math::Vec3 origin, math::Vec3 dir, float radius) noexcept {
    const float b = math::dot(origin, dir);
    const float c = math::dot(origin, origin) - radius * radius;
    if (c > 0.0f && b > 0.0f) return -1.0f;
    const float disc = b * b - c;
    if (disc < 0.0f) return -1.0f;
    const float s = std::sqrt(disc);
    if (disc > b * b) return -b + s;
    return -b - s;
}

// Hillaire EGSR 2020 Earth atmospheric scattering/absorption coefficients in km^-1.
[[nodiscard]] inline MediumSample sample_atmosphere_medium(float altitude_km,
                                                           const Sage2AtmosphereSettings& s) noexcept {
    const float thickness = std::max(s.atmosphere_thickness_km, 1.0f);
    const float h01 = std::clamp(altitude_km / thickness, 0.0f, 1.0f);

    // Scale heights relative to 100 km nominal shell (8 km Rayleigh, 1.2 km Mie, 25 km +/- 15 km Ozone)
    const float rayleigh_density = std::exp(-h01 / 0.08f);
    const float mie_density = std::exp(-h01 / 0.012f);
    const float ozone_density = std::clamp(1.0f - std::abs(h01 - 0.25f) / 0.15f, 0.0f, 1.0f);

    // Earth sea-level coefficients (km^-1) scaled by user multipliers
    const math::Vec3 rayleigh_base{5.802e-3f, 13.558e-3f, 33.1e-3f};
    const float mie_scat_base = 3.996e-3f;
    const float mie_abs_base = 4.40e-3f;
    const math::Vec3 ozone_abs_base{0.650e-3f, 1.881e-3f, 0.085e-3f};

    MediumSample out{};
    out.rayleigh_scattering = rayleigh_base * (rayleigh_density * s.rayleigh_scale);
    out.mie_scattering = mie_scat_base * (mie_density * s.mie_scale);
    const float mie_ext = (mie_scat_base + mie_abs_base) * (mie_density * s.mie_scale);
    const math::Vec3 ozone_ext = ozone_abs_base * (ozone_density * s.ozone_scale);
    out.extinction = out.rayleigh_scattering + math::Vec3{mie_ext, mie_ext, mie_ext} + ozone_ext;
    return out;
}

[[nodiscard]] inline math::Vec3 exp3(math::Vec3 v) noexcept {
    return {std::exp(v.x), std::exp(v.y), std::exp(v.z)};
}

// Integrates optical depth along ray from `pos_km` to top of atmosphere (40-step midpoint rule).
[[nodiscard]] inline math::Vec3 compute_sun_transmittance(math::Vec3 pos_km, math::Vec3 dir,
                                                          const Sage2AtmosphereSettings& s,
                                                          int steps = 40) noexcept {
    const float atmo_r = s.planet_radius_km + s.atmosphere_thickness_km;
    const auto hit = ray_sphere_origin(pos_km, dir, atmo_r);
    if (hit.t_through <= 0.0f) return {1.0f, 1.0f, 1.0f};
    const float ds = hit.t_through / static_cast<float>(steps);
    math::Vec3 optical_depth{};
    for (int i = 0; i < steps; ++i) {
        const math::Vec3 p = pos_km + dir * ((static_cast<float>(i) + 0.5f) * ds);
        const float h = math::length(p) - s.planet_radius_km;
        const auto m = sample_atmosphere_medium(h, s);
        optical_depth = optical_depth + m.extinction * ds;
    }
    return exp3(-optical_depth);
}

// Evaluates physical sky radiance and transmittance along `view_dir` (mirrors shaders/atmosphere_lut.slang).
[[nodiscard]] inline Sage2AtmosphereSample evaluate_sky_cpu(const Sage2AtmosphereSettings& s,
                                                            math::Vec3 view_dir,
                                                            int steps = 32) noexcept {
    const math::Vec3 dir = math::normalize(view_dir);
    const math::Vec3 sun_dir = sun_direction_from_angles(s.sun_azimuth_deg, s.sun_elevation_deg);
    const math::Vec3 origin{0.0f, s.planet_radius_km + std::max(s.camera_altitude_km, 0.001f), 0.0f};

    const float atmo_r = s.planet_radius_km + s.atmosphere_thickness_km;
    const auto atmo_hit = ray_sphere_origin(origin, dir, atmo_r);
    const float planet_t = ray_intersect_sphere_nearest(origin, dir, s.planet_radius_km);

    float ray_len = atmo_hit.t_through;
    const bool hit_ground = (planet_t > 0.0f && planet_t < atmo_hit.t_near + atmo_hit.t_through);
    if (hit_ground) {
        ray_len = std::max(0.0f, planet_t - atmo_hit.t_near);
    }

    math::Vec3 luminance{};
    math::Vec3 transmittance{1.0f, 1.0f, 1.0f};
    if (ray_len > 1e-5f) {
        const float ds = ray_len / static_cast<float>(steps);
        const float cos_theta = math::dot(dir, sun_dir);
        const float ph_r = rayleigh_phase(cos_theta);
        const float ph_m = cornette_shanks_mie_phase(cos_theta, s.mie_anisotropy);
        const math::Vec3 start = origin + dir * atmo_hit.t_near;

        for (int i = 0; i < steps; ++i) {
            const math::Vec3 p = start + dir * ((static_cast<float>(i) + 0.5f) * ds);
            const float h = math::length(p) - s.planet_radius_km;
            const auto med = sample_atmosphere_medium(h, s);
            const math::Vec3 sample_t = exp3(-med.extinction * ds);

            math::Vec3 sun_t{0.0f, 0.0f, 0.0f};
            if (ray_intersect_sphere_nearest(p, sun_dir, s.planet_radius_km) < 0.0f) {
                sun_t = compute_sun_transmittance(p, sun_dir, s, 16);
            }

            const math::Vec3 scatter =
                (med.rayleigh_scattering * ph_r + math::Vec3{med.mie_scattering, med.mie_scattering, med.mie_scattering} * ph_m)
                * sun_t * s.sun_intensity;

            // Energy-conserving analytical step integral (Hillaire EGSR 2020)
            const math::Vec3 integ{
                (scatter.x - scatter.x * sample_t.x) / std::max(med.extinction.x, 1e-6f),
                (scatter.y - scatter.y * sample_t.y) / std::max(med.extinction.y, 1e-6f),
                (scatter.z - scatter.z * sample_t.z) / std::max(med.extinction.z, 1e-6f),
            };
            luminance = luminance + integ * transmittance;
            transmittance = transmittance * sample_t;
        }
    }

    if (hit_ground) {
        // Subtle Lambertian ground bounce illuminated by sun transmittance
        const math::Vec3 gp = origin + dir * planet_t;
        const math::Vec3 gn = math::normalize(gp);
        const float n_dot_l = std::max(math::dot(gn, sun_dir), 0.0f);
        const math::Vec3 sun_t = n_dot_l > 0.0f ? compute_sun_transmittance(gp + gn * 0.01f, sun_dir, s, 16) : math::Vec3{};
        const math::Vec3 ground_albedo{0.18f, 0.19f, 0.20f};
        luminance = luminance + transmittance * ground_albedo * sun_t * (n_dot_l * s.sun_intensity * math::kInvPi);
    } else {
        // Physical solar disc attenuated by atmospheric transmittance
        const float cos_angle = math::dot(dir, sun_dir);
        const float cos_disc = std::cos(s.sun_disc_radius_deg * math::kDegToRad);
        if (cos_angle > cos_disc) {
            const float edge = std::clamp((cos_angle - cos_disc) / std::max(1.0f - cos_disc, 1e-6f), 0.0f, 1.0f);
            const float disc = edge * edge * (3.0f - 2.0f * edge);
            luminance = luminance + transmittance * (disc * s.sun_intensity * 25.0f);
        }
    }

    Sage2AtmosphereSample res{};
    res.radiance[0] = luminance.x;
    res.radiance[1] = luminance.y;
    res.radiance[2] = luminance.z;
    res.radiance[3] = 1.0f;
    res.transmittance[0] = transmittance.x;
    res.transmittance[1] = transmittance.y;
    res.transmittance[2] = transmittance.z;
    res.transmittance[3] = (transmittance.x + transmittance.y + transmittance.z) / 3.0f;
    return res;
}

// Exact symmetric triangular PDF mapping from uniform u in [0, 1] to [-1, 1]
// with mean = 0 and PDF f(t) = 1 - |t| (fixes the inverted upper branch and +0.5 bias
// in reference/Geographical-Adventures/DrawAtmosphereCommon.hlsl).
[[nodiscard]] inline float remap_noise_triangular(float u) noexcept {
    u = std::clamp(u, 0.0f, 1.0f);
    return (u < 0.5f) ? (std::sqrt(2.0f * u) - 1.0f) : (1.0f - std::sqrt(2.0f * (1.0f - u)));
}

// Jimenez Interleaved Gradient Noise (high-frequency blue-noise-like spatial spectrum).
[[nodiscard]] inline float interleaved_gradient_noise(float px, float py) noexcept {
    const float a = 0.06711056f * px + 0.00583715f * py;
    const float frac_a = a - std::floor(a);
    const float b = 52.9829189f * frac_a;
    return b - std::floor(b);
}

} // namespace sage2::render
