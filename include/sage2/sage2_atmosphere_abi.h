/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_ATMOSPHERE_ABI_H
#define SAGE2_ATMOSPHERE_ABI_H
#include "sage2_abi.h"

#ifdef __cplusplus
extern "C" {
#  define SAGE2_ATMO_STATIC_ASSERT static_assert
#  define SAGE2_ATMO_NOEXCEPT noexcept
#else
#  define SAGE2_ATMO_STATIC_ASSERT _Static_assert
#  define SAGE2_ATMO_NOEXCEPT
#endif

#define SAGE2_ATMOSPHERE_ABI_VERSION UINT32_C(1)

/* Hillaire EGSR 2020 physically-based sky / aerial-perspective settings and
 * triangular-PDF blue-noise dithering controls for the present pass. */
typedef struct Sage2AtmosphereSettings {
    uint32_t enabled;                /* 0 = use loaded HDR skybox, 1 = physical sky LUT + aerial perspective */
    uint32_t dither_enabled;         /* 0 = off, 1 = triangular-PDF blue-noise dithering before 8-bit output */
    float sun_azimuth_deg;           /* [0, 360) horizontal sun angle around +Y */
    float sun_elevation_deg;         /* [-90, 90] elevation above horizon */
    float sun_intensity;             /* solar irradiance scale (> 0, default 20.0) */
    float sun_disc_radius_deg;       /* angular radius of solar disc (default 0.54 deg) */
    float planet_radius_km;          /* planet radius in km (Earth = 6360.0) */
    float atmosphere_thickness_km;   /* atmosphere shell thickness in km (Earth = 100.0) */
    float camera_altitude_km;        /* observer altitude above sea level in km (default 0.1) */
    float rayleigh_scale;            /* Rayleigh scattering multiplier (>= 0, default 1.0) */
    float mie_scale;                 /* Mie scattering/extinction multiplier (>= 0, default 1.0) */
    float mie_anisotropy;            /* Cornette-Shanks phase g in [-0.95, 0.95] (default 0.8) */
    float ozone_scale;               /* Ozone absorption multiplier (>= 0, default 1.0) */
    float aerial_strength;           /* 3D aerial-perspective blend weight [0, 2] (default 1.0) */
    float aerial_max_distance_km;    /* maximum frustum froxel range in km (> 0, default 32.0) */
    float dither_strength;           /* triangular dither amplitude in 8-bit LSBs [0, 2] (default 1.0) */
} Sage2AtmosphereSettings;

typedef struct Sage2AtmosphereSample {
    float radiance[4];      /* linear HDR RGB sky radiance, w = 1.0 */
    float transmittance[4]; /* linear RGB optical transmittance [0, 1], w = mean */
} Sage2AtmosphereSample;

typedef struct Sage2AtmosphereApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *settings_get)(Sage2Engine, Sage2AtmosphereSettings*);
    Sage2Result (SAGE2_CDECL *settings_set)(Sage2Engine, const Sage2AtmosphereSettings*);
    Sage2Result (SAGE2_CDECL *evaluate_sky_cpu)(const Sage2AtmosphereSettings*,
                                                const Sage2Vec3* view_dir,
                                                Sage2AtmosphereSample* out_sample);
    Sage2Result (SAGE2_CDECL *evaluate_transmittance_cpu)(const Sage2AtmosphereSettings*,
                                                          float altitude_km,
                                                          float cos_zenith,
                                                          Sage2Vec3* out_transmittance);
} Sage2AtmosphereApi;

SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_atmosphere_api(
    uint32_t abi_version, uint32_t struct_size, Sage2AtmosphereApi* out_api) SAGE2_ATMO_NOEXCEPT;

SAGE2_ATMO_STATIC_ASSERT(sizeof(Sage2AtmosphereSettings) == 64, "Sage2AtmosphereSettings size");
SAGE2_ATMO_STATIC_ASSERT(sizeof(Sage2AtmosphereSample) == 32, "Sage2AtmosphereSample size");
SAGE2_ATMO_STATIC_ASSERT(sizeof(Sage2AtmosphereApi) == 40, "Sage2AtmosphereApi size");

#undef SAGE2_ATMO_STATIC_ASSERT
#undef SAGE2_ATMO_NOEXCEPT
#ifdef __cplusplus
}
#endif
#endif
