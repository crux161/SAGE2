/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_ABI_H
#define SAGE2_ABI_H

#include <stddef.h>
#include <stdint.h>
#include <float.h>
#include <limits.h>

#if defined(_WIN32)
#  define SAGE2_CDECL __cdecl
#  if defined(SAGE2_ENGINE_BUILD)
#    define SAGE2_EXPORT __declspec(dllexport)
#  else
#    define SAGE2_EXPORT __declspec(dllimport)
#  endif
#else
#  define SAGE2_CDECL
#  define SAGE2_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#  define SAGE2_STATIC_ASSERT static_assert
#  define SAGE2_NOEXCEPT noexcept
#  define SAGE2_ALIGNOF alignof
#else
#  define SAGE2_STATIC_ASSERT _Static_assert
#  define SAGE2_NOEXCEPT
#  define SAGE2_ALIGNOF _Alignof
#endif

#define SAGE2_ABI_VERSION UINT32_C(1)
#define SAGE2_INVALID_ENGINE UINT64_C(0)
#define SAGE2_INVALID_ENTITY UINT64_MAX
#define SAGE2_INVALID_ASSET UINT64_C(0)

typedef uint64_t Sage2Engine;
typedef uint64_t Sage2Entity;
typedef uint64_t Sage2AssetHandle;
typedef uint64_t Sage2AssetGuid;
typedef int32_t Sage2Result;
typedef uint32_t Sage2AssetType;
typedef uint32_t Sage2LogLevel;

#define SAGE2_OK ((Sage2Result)0)
#define SAGE2_ERROR_ARGUMENT ((Sage2Result)1)
#define SAGE2_ERROR_ABI_VERSION ((Sage2Result)2)
#define SAGE2_ERROR_BUFFER_SIZE ((Sage2Result)3)
#define SAGE2_ERROR_NOT_FOUND ((Sage2Result)4)
#define SAGE2_ERROR_HANDLE ((Sage2Result)5)
#define SAGE2_ERROR_ASSET_TYPE ((Sage2Result)6)
#define SAGE2_ERROR_ALREADY_EXISTS ((Sage2Result)7)
#define SAGE2_ERROR_CAPACITY ((Sage2Result)8)
#define SAGE2_ERROR_THREAD ((Sage2Result)9)
#define SAGE2_ERROR_ENGINE ((Sage2Result)10)

#define SAGE2_ASSET_MESH ((Sage2AssetType)1)
#define SAGE2_ASSET_TEXTURE ((Sage2AssetType)2)
#define SAGE2_ASSET_MATERIAL ((Sage2AssetType)3)
#define SAGE2_ASSET_SHADER ((Sage2AssetType)4)
#define SAGE2_LOG_INFO ((Sage2LogLevel)0)
#define SAGE2_LOG_WARNING ((Sage2LogLevel)1)
#define SAGE2_LOG_ERROR ((Sage2LogLevel)2)

/* All reserved fields must be zero. Strings are borrowed for the call only;
 * data may be NULL iff len is zero. No NUL terminator is required. */
typedef struct Sage2StringView {
    const char* data;
    uint32_t len;
    uint32_t reserved;
} Sage2StringView;

typedef struct Sage2Vec3 { float x, y, z; } Sage2Vec3;
typedef struct Sage2Quat { float x, y, z, w; } Sage2Quat;
typedef struct Sage2Transform {
    Sage2Vec3 position;
    Sage2Quat rotation;
    Sage2Vec3 scale;
} Sage2Transform;

typedef struct Sage2Renderable {
    Sage2AssetHandle mesh;
    Sage2AssetHandle material;
} Sage2Renderable;

/* M0 CPU metadata, copied into engine-owned typed pools. These records do not
 * allocate GPU resources or adopt pointers. Real resource loading is M0.3/M1. */
typedef struct Sage2AssetData {
    uint64_t byte_size;
    uint64_t user_tag;
} Sage2AssetData;
typedef struct Sage2AssetInfo {
    Sage2AssetGuid guid;
    Sage2AssetHandle handle;
    Sage2AssetData data;
    Sage2AssetType type;
    uint32_t reserved;
} Sage2AssetInfo;

typedef struct Sage2Timing {
    double elapsed_seconds; /* Host-supplied simulation time, initially zero. */
    uint64_t tick_index;
    float delta_seconds;
    uint32_t reserved;
} Sage2Timing;

typedef void (SAGE2_CDECL *Sage2LogFn)(void* user_data, Sage2LogLevel level,
                                     Sage2StringView message);
typedef struct Sage2EngineConfig {
    uint32_t abi_version;
    uint32_t struct_size;
    uint32_t max_entities;        /* > 0; bounded work/capacity, not preallocated. */
    uint32_t max_assets_per_type; /* 1 .. 2^24; not preallocated. */
    Sage2LogFn log_callback;      /* Optional; callback/user_data borrowed until destroy. */
    void* log_user_data;
} Sage2EngineConfig;

/* Function tables are immutable copies owned by the caller, usable across
 * engine lifetimes. Every engine operation must run on its creating thread.
 * Engine tokens and entity/asset handles are not pointers or persistent GUIDs.
 * Invalid/destroyed engine tokens fail even if an API copy survives destruction.
 * Output parameters/buffers are unchanged on any error. Caller provides valid,
 * nonoverlapping readable/writable memory for each documented extent.
 * No function returns memory that the caller must free. */
typedef struct Sage2EngineApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *create)(const Sage2EngineConfig*, Sage2Engine*);
    Sage2Result (SAGE2_CDECL *destroy)(Sage2Engine);
    Sage2Result (SAGE2_CDECL *log)(Sage2Engine, Sage2LogLevel, Sage2StringView);
    Sage2Result (SAGE2_CDECL *entity_create)(Sage2Engine, Sage2Entity*);
    Sage2Result (SAGE2_CDECL *entity_destroy)(Sage2Engine, Sage2Entity);
    Sage2Result (SAGE2_CDECL *transform_get)(Sage2Engine, Sage2Entity, Sage2Transform*);
    Sage2Result (SAGE2_CDECL *transform_set)(Sage2Engine, Sage2Entity, const Sage2Transform*);
    Sage2Result (SAGE2_CDECL *renderable_get)(Sage2Engine, Sage2Entity, Sage2Renderable*);
    Sage2Result (SAGE2_CDECL *renderable_set)(Sage2Engine, Sage2Entity, const Sage2Renderable*);
    /* count <= max_entities; count==0 accepts NULL arrays. Validate all entities
     * before writing any transforms. Arrays are flat caller-owned spans. */
    Sage2Result (SAGE2_CDECL *transforms_read)(Sage2Engine, const Sage2Entity*,
                                           uint32_t count, Sage2Transform*);
    Sage2Result (SAGE2_CDECL *asset_create)(Sage2Engine, Sage2AssetGuid,
                                         Sage2AssetType, const Sage2AssetData*, Sage2AssetHandle*);
    Sage2Result (SAGE2_CDECL *asset_destroy)(Sage2Engine, Sage2AssetHandle);
    Sage2Result (SAGE2_CDECL *asset_find)(Sage2Engine, Sage2AssetGuid,
                                       Sage2AssetType expected_type, Sage2AssetHandle*);
    Sage2Result (SAGE2_CDECL *asset_get_info)(Sage2Engine, Sage2AssetHandle, Sage2AssetInfo*);
    Sage2Result (SAGE2_CDECL *advance_time)(Sage2Engine, float dt);
    Sage2Result (SAGE2_CDECL *timing_get)(Sage2Engine, Sage2Timing*);
} Sage2EngineApi;

typedef struct Sage2GameApi {
    uint32_t abi_version;
    uint32_t struct_size;
    void* user_data;
    Sage2Result (SAGE2_CDECL *init)(void*, const Sage2EngineApi*, Sage2Engine);
    void (SAGE2_CDECL *shutdown)(void*);
    Sage2Result (SAGE2_CDECL *update)(void*, float dt);
    Sage2Result (SAGE2_CDECL *fixed_update)(void*, float dt);
} Sage2GameApi;

/* V1 requires at least the full V1 size; larger caller buffers are accepted.
 * Only sizeof(Sage2EngineApi) bytes are written, trailing bytes are untouched.
 * On failure no output is written. Foreign tables/configs must expose a
 * readable 8-byte version/size prefix; other fields are read only after checks.
 * This validates layout/callback presence, not the lifetime of foreign code. */
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_engine_api(
    uint32_t abi_version, uint32_t struct_size, Sage2EngineApi* out_api) SAGE2_NOEXCEPT;
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_validate_game_api(const Sage2GameApi* api) SAGE2_NOEXCEPT;

/* V1 supports 64-bit hosts only (x64 / arm64); natural alignment, no packing.
 * Keep these checks synchronized with the C# mirrors introduced in M0.2. */
SAGE2_STATIC_ASSERT(sizeof(void*) == 8, "SAGE2 ABI v1 requires a 64-bit host");
SAGE2_STATIC_ASSERT(CHAR_BIT == 8 && FLT_RADIX == 2 && FLT_MANT_DIG == 24 && DBL_MANT_DIG == 53,
                    "SAGE2 requires 8-bit bytes and binary32/binary64 floats");
SAGE2_STATIC_ASSERT(sizeof(float) == 4 && sizeof(double) == 8, "IEEE-width ABI scalars required");
SAGE2_STATIC_ASSERT(sizeof(Sage2Result) == 4, "Sage2Result layout");
SAGE2_STATIC_ASSERT(sizeof(Sage2Entity) == 8 && sizeof(Sage2AssetHandle) == 8, "Handle layout");
#define SAGE2_LAYOUT_SIZE(type, size) SAGE2_STATIC_ASSERT(sizeof(type) == (size), #type " size")
#define SAGE2_LAYOUT_OFFSET(type, field, offset) \
    SAGE2_STATIC_ASSERT(offsetof(type, field) == (offset), #type "." #field " offset")
#define SAGE2_LAYOUT_ALIGN(type, alignment) \
    SAGE2_STATIC_ASSERT(SAGE2_ALIGNOF(type) == (alignment), #type " alignment")
SAGE2_LAYOUT_ALIGN(Sage2Vec3, 4);
SAGE2_LAYOUT_ALIGN(Sage2Quat, 4);
SAGE2_LAYOUT_ALIGN(Sage2StringView, 8);
SAGE2_LAYOUT_ALIGN(Sage2Transform, 4);
SAGE2_LAYOUT_ALIGN(Sage2Renderable, 8);
SAGE2_LAYOUT_ALIGN(Sage2AssetData, 8);
SAGE2_LAYOUT_ALIGN(Sage2AssetInfo, 8);
SAGE2_LAYOUT_ALIGN(Sage2Timing, 8);
SAGE2_LAYOUT_ALIGN(Sage2EngineConfig, 8);
SAGE2_LAYOUT_ALIGN(Sage2EngineApi, 8);
SAGE2_LAYOUT_ALIGN(Sage2GameApi, 8);
SAGE2_LAYOUT_SIZE(Sage2Vec3, 12);
SAGE2_LAYOUT_SIZE(Sage2Quat, 16);
SAGE2_LAYOUT_SIZE(Sage2StringView, 16);
SAGE2_LAYOUT_OFFSET(Sage2StringView, len, 8);
SAGE2_LAYOUT_OFFSET(Sage2StringView, reserved, 12);
SAGE2_LAYOUT_SIZE(Sage2Transform, 40);
SAGE2_LAYOUT_OFFSET(Sage2Transform, rotation, 12);
SAGE2_LAYOUT_OFFSET(Sage2Transform, scale, 28);
SAGE2_LAYOUT_SIZE(Sage2Renderable, 16);
SAGE2_LAYOUT_OFFSET(Sage2Renderable, material, 8);
SAGE2_LAYOUT_SIZE(Sage2AssetData, 16);
SAGE2_LAYOUT_OFFSET(Sage2AssetData, user_tag, 8);
SAGE2_LAYOUT_SIZE(Sage2AssetInfo, 40);
SAGE2_LAYOUT_OFFSET(Sage2AssetInfo, handle, 8);
SAGE2_LAYOUT_OFFSET(Sage2AssetInfo, data, 16);
SAGE2_LAYOUT_OFFSET(Sage2AssetInfo, type, 32);
SAGE2_LAYOUT_OFFSET(Sage2AssetInfo, reserved, 36);
SAGE2_LAYOUT_SIZE(Sage2Timing, 24);
SAGE2_LAYOUT_OFFSET(Sage2Timing, tick_index, 8);
SAGE2_LAYOUT_OFFSET(Sage2Timing, delta_seconds, 16);
SAGE2_LAYOUT_OFFSET(Sage2Timing, reserved, 20);
SAGE2_LAYOUT_SIZE(Sage2EngineConfig, 32);
SAGE2_LAYOUT_OFFSET(Sage2EngineConfig, struct_size, 4);
SAGE2_LAYOUT_OFFSET(Sage2EngineConfig, max_entities, 8);
SAGE2_LAYOUT_OFFSET(Sage2EngineConfig, max_assets_per_type, 12);
SAGE2_LAYOUT_OFFSET(Sage2EngineConfig, log_callback, 16);
SAGE2_LAYOUT_OFFSET(Sage2EngineConfig, log_user_data, 24);
SAGE2_LAYOUT_SIZE(Sage2EngineApi, 136);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, struct_size, 4);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, create, 8);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, destroy, 16);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, log, 24);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, entity_create, 32);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, entity_destroy, 40);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, transform_get, 48);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, transform_set, 56);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, renderable_get, 64);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, renderable_set, 72);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, transforms_read, 80);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, asset_create, 88);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, asset_destroy, 96);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, asset_find, 104);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, asset_get_info, 112);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, advance_time, 120);
SAGE2_LAYOUT_OFFSET(Sage2EngineApi, timing_get, 128);
SAGE2_LAYOUT_SIZE(Sage2GameApi, 48);
SAGE2_LAYOUT_OFFSET(Sage2GameApi, struct_size, 4);
SAGE2_LAYOUT_OFFSET(Sage2GameApi, user_data, 8);
SAGE2_LAYOUT_OFFSET(Sage2GameApi, init, 16);
SAGE2_LAYOUT_OFFSET(Sage2GameApi, shutdown, 24);
SAGE2_LAYOUT_OFFSET(Sage2GameApi, update, 32);
SAGE2_LAYOUT_OFFSET(Sage2GameApi, fixed_update, 40);
#undef SAGE2_LAYOUT_SIZE
#undef SAGE2_LAYOUT_OFFSET
#undef SAGE2_LAYOUT_ALIGN
#undef SAGE2_STATIC_ASSERT
#undef SAGE2_NOEXCEPT
#undef SAGE2_ALIGNOF
#ifdef __cplusplus
}
#endif
#endif
