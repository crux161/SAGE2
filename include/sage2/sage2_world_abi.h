/* SPDX-License-Identifier: Apache-2.0 */
/* M8 64-bit large-world, streaming and biome ABI. All positions are doubles in
 * metres; nothing here exposes the camera-relative float space the GPU uses.
 * Calls are creating-thread only unless stated otherwise. */
#ifndef SAGE2_WORLD_ABI_H
#define SAGE2_WORLD_ABI_H
#include "sage2_abi.h"
#include "sage2_gameplay_abi.h"
#include "sage2_lookdev_abi.h"
#define SAGE2_WORLD_ABI_VERSION UINT32_C(1)
#define SAGE2_WORLD_MAX_FOCI UINT32_C(8)
#define SAGE2_WORLD_MAX_OVERRIDES UINT32_C(4096)

#define SAGE2_BIOME_COAST UINT32_C(0)
#define SAGE2_BIOME_FOREST UINT32_C(1)
#define SAGE2_BIOME_MOUNTAIN UINT32_C(2)
#define SAGE2_BIOME_CITY UINT32_C(3)
#define SAGE2_BIOME_ISLANDS UINT32_C(4)
#define SAGE2_BIOME_COUNT UINT32_C(5)

#define SAGE2_WORLD_OVERRIDE_RAISE UINT32_C(0)          /* strength = metres added at the centre */
#define SAGE2_WORLD_OVERRIDE_FLATTEN UINT32_C(1)        /* strength = target height */
#define SAGE2_WORLD_OVERRIDE_CLEAR_FOLIAGE UINT32_C(2)  /* strength = 0..1 fraction removed */
#define SAGE2_WORLD_OVERRIDE_ADD_FOLIAGE UINT32_C(3)    /* strength = 0..1 added density */
#define SAGE2_WORLD_OVERRIDE_PAINT_BIOME UINT32_C(4)    /* strength = 0..1 blend towards `biome` */

typedef struct Sage2WorldPosition { double x, y, z; } Sage2WorldPosition;

typedef struct Sage2WorldTransform {
    Sage2WorldPosition position;
    Sage2Quat rotation;
    Sage2Vec3 scale;
    uint32_t reserved;
} Sage2WorldTransform;

typedef struct Sage2WorldCookDesc {
    uint64_t seed;
    uint32_t flags;      /* must be 0 */
    uint32_t reserved;
    Sage2StringView utf8_biomes; /* text of a biome file (docs/BIOMES.md); all zero: the built-in biomes */
} Sage2WorldCookDesc;

typedef struct Sage2WorldCookResult {
    uint64_t raw_bytes;
    uint64_t file_bytes;
    uint64_t triangles;
    uint32_t nodes;
    uint32_t volume_nodes;
    uint32_t chunks;
    uint32_t reserved;
    double seconds;
} Sage2WorldCookResult;

typedef struct Sage2WorldSettings {
    float detail;                    /* 0.5 .. 2.0, scales every refinement distance */
    float commit_budget_ms;          /* main-thread budget per frame, 0.1 .. 4.0 */
    float foliage_density;           /* 0 .. 1 */
    float foliage_mesh_distance_m;   /* full geometry inside, impostors outside */
    float foliage_far_distance_m;
    float grass_distance_m;
    uint32_t max_inflight_nodes;     /* 1 .. 64 */
    uint32_t eviction_grace_frames;
    uint32_t vram_page_budget;       /* 64 KiB pages reserved for streamed nodes */
    uint32_t biome_atmosphere;       /* 1 = blend sky, haze and grade per biome */
    uint32_t terrain_sun_shadows;    /* long-range heightfield shadows (both RT modes) */
    uint32_t terrain_direct;         /* bits: 1 = shade the ground from scratch in every pixel, not from cached pages;
                                        2 = rock faces without relief, 4 = calm water without a mirrored view
                                        of its own (2 and 4 are there to compare) */
} Sage2WorldSettings;

typedef struct Sage2WorldStats {
    uint64_t bytes_read;
    uint64_t nodes_streamed_in;
    uint64_t nodes_evicted;
    uint64_t nodes_generated;        /* rebuilt from the generator because of overrides */
    uint64_t budget_stalls;          /* commits postponed because VRAM pages were full */
    uint64_t decode_failures;
    uint64_t io_deadline_missed;
    uint64_t coarse_fallback_frames; /* frames that drew a parent for a wanted child */
    uint32_t total_nodes;
    uint32_t resident_nodes;
    uint32_t inflight_nodes;
    uint32_t drawn_nodes;
    uint32_t resident_pages;
    uint32_t peak_resident_pages;
    uint32_t page_budget;
    uint32_t prop_instances;
    uint32_t foliage_instances;
    uint32_t foliage_meshes_drawn;
    uint32_t impostors_drawn;
    uint32_t grass_drawn;
    uint32_t colliders;
    uint32_t foci;
    uint32_t origin_rebases;
    uint32_t surface_tiles_uploaded;
    float main_ms_last;              /* total main-thread streaming cost */
    float main_ms_p50;
    float main_ms_p95;
    float main_ms_p99;
    float main_ms_max;
    float io_p50_ms;
    float io_p95_ms;
    float io_max_ms;
    uint64_t pages_decoded_in_place; /* 64 KiB pages workers wrote straight into GPU staging memory */
    uint64_t pages_copied;           /* pages that needed a main-thread copy instead */
    uint64_t ground_pages_composed;  /* pages of the ground's virtual texture the GPU has made */
    uint32_t ground_pages_resident;
    uint32_t ground_pages_waiting;   /* in view but not made yet */
} Sage2WorldStats;

typedef struct Sage2WorldSurfaceSample {
    double height;                   /* 2.5D terrain */
    double standing_height;          /* highest ground at or below `y`: terrain, bridge decks, floating islands */
    float biome_weights[SAGE2_BIOME_COUNT];
    float slope_deg;
    float snow;
    float road_distance_m;
    uint32_t dominant_biome;
    uint32_t reserved;
} Sage2WorldSurfaceSample;

typedef struct Sage2WorldOverride {
    Sage2WorldPosition center;
    float radius_m;
    float strength;
    uint32_t kind;
    uint32_t biome;
} Sage2WorldOverride;

typedef struct Sage2WorldRay {
    Sage2WorldPosition origin;
    Sage2Vec3 direction;             /* need not be normalised */
    float max_distance_m;            /* > 0, at most 100000 */
} Sage2WorldRay;

typedef struct Sage2WorldRayHit {
    Sage2WorldPosition position;
    Sage2Vec3 normal;
    float distance_m;
    Sage2Entity entity;              /* SAGE2_INVALID_ENTITY when the streamed world was hit */
    uint32_t hit;                    /* 0 = nothing in range, other fields are then zero */
    uint32_t reserved;
} Sage2WorldRayHit;

typedef struct Sage2WorldNodeInfo {
    Sage2WorldPosition bounds_min;
    Sage2WorldPosition bounds_max;
    uint32_t level;
    uint32_t kind;                   /* 0 terrain tile, 1 volumetric 3D cell */
    uint32_t state;                  /* 0 unloaded, 1 loading, 2 resident, 3 drawn */
    uint32_t pages;
    uint32_t foci_mask;              /* which foci currently want this node */
    uint32_t has_collider;
} Sage2WorldNodeInfo;

typedef struct Sage2WorldApi {
    uint32_t abi_version;
    uint32_t struct_size;
    /* Cooks the deterministic world to a chunk file. Blocking; uses engine workers. */
    Sage2Result (SAGE2_CDECL *cook)(Sage2Engine, Sage2StringView utf8_path, const Sage2WorldCookDesc*, Sage2WorldCookResult*);
    /* Replaces an open world only once the new file has been read and checked. */
    Sage2Result (SAGE2_CDECL *open)(Sage2Engine, Sage2StringView utf8_path);
    Sage2Result (SAGE2_CDECL *close)(Sage2Engine);
    Sage2Result (SAGE2_CDECL *settings_get)(Sage2Engine, Sage2WorldSettings*);
    Sage2Result (SAGE2_CDECL *settings_set)(Sage2Engine, const Sage2WorldSettings*);
    Sage2Result (SAGE2_CDECL *stats_get)(Sage2Engine, Sage2WorldStats*);
    /* The camera is always a focus. These are the extra ones (remote players, spectators). */
    Sage2Result (SAGE2_CDECL *set_foci)(Sage2Engine, const Sage2WorldPosition*, uint32_t count);
    /* position replaces the float position in lens, which is otherwise applied unchanged. */
    Sage2Result (SAGE2_CDECL *camera_set)(Sage2Engine, const Sage2WorldPosition*, const Sage2Camera* lens);
    Sage2Result (SAGE2_CDECL *camera_get)(Sage2Engine, Sage2WorldPosition*, Sage2WorldPosition* render_origin);
    /* Advances streaming without drawing. Drawing calls this implicitly. */
    Sage2Result (SAGE2_CDECL *update)(Sage2Engine, float dt_seconds);
    Sage2Result (SAGE2_CDECL *entity_transform_get)(Sage2Engine, Sage2Entity, Sage2WorldTransform*);
    /* Also teleports the entity's physics body, if it has one, at full precision. */
    Sage2Result (SAGE2_CDECL *entity_transform_set)(Sage2Engine, Sage2Entity, const Sage2WorldTransform*);
    Sage2Result (SAGE2_CDECL *sample_surface)(Sage2Engine, const Sage2WorldPosition*, Sage2WorldSurfaceSample*);
    Sage2Result (SAGE2_CDECL *route_point)(Sage2Engine, double x, Sage2WorldPosition*);
    /* SAGE2_ERROR_CAPACITY once SAGE2_WORLD_MAX_OVERRIDES are active. */
    Sage2Result (SAGE2_CDECL *override_add)(Sage2Engine, const Sage2WorldOverride*, uint64_t* id);
    Sage2Result (SAGE2_CDECL *override_remove)(Sage2Engine, uint64_t id);
    /* Two-call pattern: capacity 0 with a null buffer returns the required count. */
    Sage2Result (SAGE2_CDECL *nodes_snapshot)(Sage2Engine, Sage2WorldNodeInfo*, uint32_t capacity, uint32_t* count);
    /* Same pattern; both buffers take `capacity` items, oldest edit first. Overrides live in
     * memory only: a host that wants them back saves this list and adds it again after open. */
    Sage2Result (SAGE2_CDECL *overrides_snapshot)(Sage2Engine, Sage2WorldOverride*, uint64_t* ids, uint32_t capacity, uint32_t* count);
    /* 64-bit ray against physics bodies and every streamed collider (level-0 ground, solid props). */
    Sage2Result (SAGE2_CDECL *raycast)(Sage2Engine, const Sage2WorldRay*, Sage2WorldRayHit*);
    /* SAGE2_ERROR_ARGUMENT if the text is not a usable biome file. `message` then says why, with the
     * line, cut to capacity - 1 bytes and terminated; it is empty otherwise and may be null. */
    Sage2Result (SAGE2_CDECL *biomes_check)(Sage2StringView utf8_biomes, char* message, uint32_t capacity);
    /* The open world's biome file, or the built-in one if no world is open. Two-call pattern; no terminator. */
    Sage2Result (SAGE2_CDECL *biomes_text)(Sage2Engine, char* utf8, uint32_t capacity, uint32_t* length);
    /* Grades one biome of the open world with an Adobe .cube text (3D, 2 to 64 a side, display-encoded
     * sRGB) instead of the biome file's own grade; an empty view brings that back. Kept until the world
     * closes. A text that is not a cube gives SAGE2_ERROR_ARGUMENT and a message as in biomes_check. */
    Sage2Result (SAGE2_CDECL *grade_cube_set)(Sage2Engine, uint32_t biome, Sage2StringView utf8_cube, char* message, uint32_t capacity);
} Sage2WorldApi;

#ifdef __cplusplus
extern "C" {
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_world_api(uint32_t abi_version, uint32_t struct_size,
                                                         Sage2WorldApi* out_api) noexcept;
}
static_assert(sizeof(Sage2WorldTransform) == 56, "Sage2WorldTransform layout");
static_assert(sizeof(Sage2WorldSettings) == 48, "Sage2WorldSettings layout");
static_assert(sizeof(Sage2WorldApi) == 184, "Sage2WorldApi layout");
#else
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_world_api(uint32_t abi_version, uint32_t struct_size,
                                                         Sage2WorldApi* out_api);
_Static_assert(sizeof(Sage2WorldTransform) == 56, "Sage2WorldTransform layout");
_Static_assert(sizeof(Sage2WorldSettings) == 48, "Sage2WorldSettings layout");
_Static_assert(sizeof(Sage2WorldApi) == 184, "Sage2WorldApi layout");
#endif
#endif
