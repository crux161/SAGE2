/* SPDX-License-Identifier: Apache-2.0 */
/* M9 world field bus: the weather that every moving thing shares.
 *
 * Two halves, kept apart on purpose (ADR 0002 section 6):
 *   - Sage2WeatherState is AUTHORITATIVE. It advances only on the fixed gameplay tick
 *     (physics_step) or by `advance`, never by drawing, and is the same on every machine that
 *     feeds it the same ticks. Ground friction and `sample` read nothing else. Copying the
 *     state to another engine makes that engine continue identically.
 *   - Impulses and the GPU clipmaps are COSMETIC. They bend leaves and mark the ground of the
 *     local view, nothing in here reads them back, and a headless host may ignore them.
 * Calls are creating-thread only. */
#ifndef SAGE2_FIELDS_ABI_H
#define SAGE2_FIELDS_ABI_H
#include "sage2_abi.h"
#include "sage2_world_abi.h"
#define SAGE2_FIELDS_ABI_VERSION UINT32_C(4) /* 2: clouds; 3: the sea; 4: rivers, and impulses that pour water */
#define SAGE2_FIELDS_MAX_IMPULSES UINT32_C(64)

/* What the game asks the weather to become. */
typedef struct Sage2WeatherTarget {
    float wind_speed_mps;      /* 0 .. 60, mean at 10 m above ground */
    float wind_heading_deg;    /* where it blows to: 0 = +X, 90 = +Z */
    float gustiness;           /* 0 .. 1, slow swings of speed and heading */
    float turbulence;          /* 0 .. 1, small eddies */
    float rain;                /* 0 .. 1; it falls as snow below 1 degree */
    float temperature_c;       /* -60 .. 60 */
    float transition_s;        /* 0 .. 86400, time to get there; 0 = at the next tick, and the sea with it */
    float mist;                /* 0 .. 1, ground mist: 0 = none, 1 = some 40 m of sight, far less in the lowest half metre */
    float clouds;              /* 0 .. 1, share of the sky they cover; rain brings its own */
    uint32_t reserved;         /* 0 */
} Sage2WeatherTarget;

typedef struct Sage2WeatherState {
    double time_s;             /* sum of the ticks */
    double drift_x, drift_z;   /* how far the air has travelled; gusts ride on it */
    float wind_x, wind_z;      /* mean wind, m/s */
    float gustiness, turbulence, rain, temperature_c;
    float wetness;             /* 0 .. 1, water film on open ground */
    float standing_water;      /* 0 .. 1, puddles */
    float snow_depth_m;
    float ice;                 /* 0 .. 1 */
    float transition_left_s;
    float mist;
    float clouds;
    uint32_t reserved;         /* 0 */
    float sea_wind_x, sea_wind_z; /* the wind that the sea has answered to, m/s: waves follow a change within minutes */
    Sage2WeatherTarget target;
} Sage2WeatherState;

typedef struct Sage2FieldSample {
    Sage2Vec3 wind;            /* m/s, with gusts and eddies, without cosmetic impulses */
    float wetness, standing_water, snow_depth_m, ice;
    float friction_scale;      /* what Jolt multiplies the friction of the streamed ground by */
} Sage2FieldSample;

/* The surface of the sea of the open world above or below a point. */
typedef struct Sage2WaterSample {
    double height;             /* world y of the surface of the sea or a river, waves included */
    float depth_m;             /* water between the surface and the ground, below zero where the ground is dry */
    float openness;            /* 0 .. 1, how much of the open sea's waves arrive here */
    Sage2Vec3 normal;
    Sage2Vec3 velocity;        /* m/s of the water at the surface */
    uint32_t water;            /* 1 = there is water at (x, z); 0 = dry land, or no world with a sea is open */
    uint32_t reserved;
} Sage2WaterSample;

/* A push on the air, with an optional mark on the ground below it. Anything that keeps moving
 * sends one per tick. */
typedef struct Sage2FieldImpulse {
    Sage2WorldPosition position;
    Sage2Vec3 velocity;        /* m/s that the air is dragged to at the centre */
    float outward_mps;         /* blast away from the centre; negative sucks in */
    float lift_mps;            /* rising hot air */
    float radius_m;            /* 0.1 .. 200 */
    float duration_s;          /* 0 .. 60, fades linearly; 0 = one frame */
    float heat;                /* 0 .. 1, dries, melts and scorches the ground */
    float press;               /* 0 .. 1, tramples snow and undergrowth */
    float water_mps;           /* 0 .. 10, water poured at the centre, metres of depth per second; it runs over the ground near the camera */
} Sage2FieldImpulse;

typedef struct Sage2FieldSettings {
    uint32_t cosmetic_fields;  /* 1 = GPU clipmaps drive the picture, 0 = mean wind and weather only */
    uint32_t plain_haze;       /* 0 = the lit fog volume, 1 = distance haze alone: cheaper, without mist, shafts or glow */
    uint32_t clear_sky;        /* 1 = draw no clouds and no shadows of them, whatever the weather */
    uint32_t reserved;         /* 0 */
} Sage2FieldSettings;

typedef struct Sage2FieldStats {
    uint64_t ticks;            /* authoritative steps taken */
    uint64_t impulses;         /* accepted since the engine was made */
    uint64_t impulses_dropped; /* replaced because SAGE2_FIELDS_MAX_IMPULSES were alive */
    uint64_t gpu_updates;      /* frames that updated the clipmaps */
    uint32_t impulses_alive;
    uint32_t probe_valid;      /* 1 once a finished frame has reported the values below */
    /* The clipmaps at the camera in the last finished frame, for tests and debug views only. */
    Sage2WorldPosition probe_position;
    Sage2Vec3 probe_wind;
    float probe_heat;          /* in the air */
    float probe_wetness, probe_snow, probe_scorch, probe_press; /* on the ground below */
} Sage2FieldStats;

typedef struct Sage2FieldsApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *weather_target_set)(Sage2Engine, const Sage2WeatherTarget*);
    Sage2Result (SAGE2_CDECL *weather_state_get)(Sage2Engine, Sage2WeatherState*);
    /* Restores a saved or replicated state, target included. */
    Sage2Result (SAGE2_CDECL *weather_state_set)(Sage2Engine, const Sage2WeatherState*);
    /* Skips time in ticks of 1/60 s without stepping physics; 0 .. 86400 s. */
    Sage2Result (SAGE2_CDECL *weather_advance)(Sage2Engine, float seconds);
    /* Authoritative weather at a point. Needs no open world; without one the ground is at y = 0. */
    Sage2Result (SAGE2_CDECL *sample)(Sage2Engine, const Sage2WorldPosition*, Sage2FieldSample*);
    /* All or none: one bad entry refuses the whole list. */
    Sage2Result (SAGE2_CDECL *impulses_add)(Sage2Engine, const Sage2FieldImpulse*, uint32_t count);
    Sage2Result (SAGE2_CDECL *settings_get)(Sage2Engine, Sage2FieldSettings*);
    Sage2Result (SAGE2_CDECL *settings_set)(Sage2Engine, const Sage2FieldSettings*);
    Sage2Result (SAGE2_CDECL *stats_get)(Sage2Engine, Sage2FieldStats*);
    /* Authoritative, like `sample`: bodies float on the same surface. Reads x and z of the position. */
    Sage2Result (SAGE2_CDECL *water_sample)(Sage2Engine, const Sage2WorldPosition*, Sage2WaterSample*);
} Sage2FieldsApi;

#ifdef __cplusplus
extern "C" {
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_fields_api(uint32_t abi_version, uint32_t struct_size,
                                                          Sage2FieldsApi* out_api) noexcept;
}
static_assert(sizeof(Sage2WeatherTarget) == 40, "Sage2WeatherTarget layout");
static_assert(sizeof(Sage2WeatherState) == 128, "Sage2WeatherState layout");
static_assert(sizeof(Sage2FieldSample) == 32, "Sage2FieldSample layout");
static_assert(sizeof(Sage2WaterSample) == 48, "Sage2WaterSample layout");
static_assert(sizeof(Sage2FieldImpulse) == 64, "Sage2FieldImpulse layout");
static_assert(sizeof(Sage2FieldStats) == 96, "Sage2FieldStats layout");
static_assert(sizeof(Sage2FieldsApi) == 88, "Sage2FieldsApi layout");
#else
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_fields_api(uint32_t abi_version, uint32_t struct_size,
                                                          Sage2FieldsApi* out_api);
_Static_assert(sizeof(Sage2WeatherTarget) == 40, "Sage2WeatherTarget layout");
_Static_assert(sizeof(Sage2WeatherState) == 128, "Sage2WeatherState layout");
_Static_assert(sizeof(Sage2FieldSample) == 32, "Sage2FieldSample layout");
_Static_assert(sizeof(Sage2WaterSample) == 48, "Sage2WaterSample layout");
_Static_assert(sizeof(Sage2FieldImpulse) == 64, "Sage2FieldImpulse layout");
_Static_assert(sizeof(Sage2FieldStats) == 96, "Sage2FieldStats layout");
_Static_assert(sizeof(Sage2FieldsApi) == 88, "Sage2FieldsApi layout");
#endif
#endif
