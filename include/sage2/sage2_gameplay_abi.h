/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_GAMEPLAY_ABI_H
#define SAGE2_GAMEPLAY_ABI_H
#include "sage2_abi.h"

#ifdef __cplusplus
extern "C" {
#  define SAGE2_GP_STATIC_ASSERT static_assert
#  define SAGE2_GP_NOEXCEPT noexcept
#else
#  define SAGE2_GP_STATIC_ASSERT _Static_assert
#  define SAGE2_GP_NOEXCEPT
#endif

#define SAGE2_GAMEPLAY_ABI_VERSION UINT32_C(1)

#define SAGE2_SHAPE_SPHERE         UINT32_C(0)
#define SAGE2_SHAPE_BOX            UINT32_C(1)
#define SAGE2_SHAPE_CAPSULE        UINT32_C(2)

#define SAGE2_MOTION_STATIC        UINT32_C(0)
#define SAGE2_MOTION_KINEMATIC     UINT32_C(1)
#define SAGE2_MOTION_DYNAMIC       UINT32_C(2)

#define SAGE2_INPUT_BTN_JUMP       UINT32_C(1)
#define SAGE2_INPUT_BTN_RESET      UINT32_C(2)
#define SAGE2_INPUT_BTN_ACTION     UINT32_C(4)

#define SAGE2_PROP_FLOAT           UINT32_C(0)
#define SAGE2_PROP_INT             UINT32_C(1)
#define SAGE2_PROP_BOOL            UINT32_C(2)

#define SAGE2_MANIFEST_VERSION     UINT32_C(1)
#define SAGE2_MANIFEST_MAGIC       "SAGE2M2"

typedef struct Sage2PhysicsBodyDesc {
    uint32_t shape_type;   /* SAGE2_SHAPE_* */
    uint32_t motion_type;  /* SAGE2_MOTION_* */
    uint32_t is_sensor;    /* 0 = solid collider, 1 = trigger volume */
    uint32_t reserved;
    Sage2Vec3 half_extents; /* sphere: x=radius; box: xyz=half-extents; capsule: x=radius, y=half-height */
    float mass;             /* > 0 for dynamic bodies */
    float friction;         /* [0, 2] */
    float restitution;      /* [0, 1] */
    float linear_damping;   /* >= 0 */
    float angular_damping;  /* >= 0 */
} Sage2PhysicsBodyDesc;

typedef struct Sage2ContactEvent {
    Sage2Entity entity_a;      /* SAGE2_INVALID_ENTITY on one side = the streamed M8 world */
    Sage2Entity entity_b;
    Sage2Vec3 point;
    Sage2Vec3 normal;
    float impulse;
    uint32_t is_trigger;
} Sage2ContactEvent;

typedef struct Sage2InputState {
    float move_x;
    float move_y;
    float look_x;
    float look_y;
    uint32_t buttons;
    uint32_t reserved0;
    uint32_t reserved1;
    uint32_t reserved2;
} Sage2InputState;

typedef struct Sage2PropertyDesc {
    char name[32];
    uint32_t type;           /* SAGE2_PROP_* */
    uint32_t property_index;
    float min_value;
    float max_value;
    float step_value;
    float default_value;
    uint32_t reserved0;
    uint32_t reserved1;
} Sage2PropertyDesc;

typedef struct Sage2ScriptTypeDesc {
    char name[32];
    uint32_t type_id;
    uint32_t property_count;
} Sage2ScriptTypeDesc;

/* Deterministic flat binary manifest written by sage2_cooker / SAGE·Lab and
 * loaded directly into AssetRegistry + AssetPool at runtime (zero SQLite). */
typedef struct Sage2ManifestHeader {
    char magic[8]; /* "SAGE2M2\0" */
    uint32_t version;
    uint32_t entry_count;
    uint64_t string_table_bytes;
    uint64_t content_checksum; /* FNV-1a 64-bit over entries + string table */
} Sage2ManifestHeader;

typedef struct Sage2ManifestEntry {
    Sage2AssetGuid guid;
    Sage2AssetType type;
    uint32_t path_offset;
    uint32_t path_len;
    uint32_t flags;
    uint64_t byte_size;
    uint64_t user_tag;
    uint64_t content_hash_lo;
} Sage2ManifestEntry;

typedef struct Sage2GameplayApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *physics_body_add)(Sage2Engine, Sage2Entity, const Sage2PhysicsBodyDesc*);
    Sage2Result (SAGE2_CDECL *physics_body_remove)(Sage2Engine, Sage2Entity);
    Sage2Result (SAGE2_CDECL *physics_body_exists)(Sage2Engine, Sage2Entity, uint32_t* out_exists);
    Sage2Result (SAGE2_CDECL *physics_reset_pose)(Sage2Engine, Sage2Entity,
                                                  const Sage2Transform* pose,
                                                  const Sage2Vec3* linear_vel,
                                                  const Sage2Vec3* angular_vel);
    Sage2Result (SAGE2_CDECL *physics_get_velocities)(Sage2Engine, Sage2Entity,
                                                      Sage2Vec3* out_linear,
                                                      Sage2Vec3* out_angular);
    Sage2Result (SAGE2_CDECL *physics_add_force)(Sage2Engine, Sage2Entity, const Sage2Vec3* force);
    Sage2Result (SAGE2_CDECL *physics_add_impulse)(Sage2Engine, Sage2Entity, const Sage2Vec3* impulse);
    Sage2Result (SAGE2_CDECL *physics_step)(Sage2Engine, float fixed_dt);
    Sage2Result (SAGE2_CDECL *physics_drain_contacts)(Sage2Engine, Sage2ContactEvent* out_events,
                                                      uint32_t capacity, uint32_t* out_count);
    Sage2Result (SAGE2_CDECL *physics_quiesce)(Sage2Engine);
    Sage2Result (SAGE2_CDECL *input_set)(Sage2Engine, const Sage2InputState*);
    Sage2Result (SAGE2_CDECL *input_get)(Sage2Engine, Sage2InputState*);
    Sage2Result (SAGE2_CDECL *manifest_load)(Sage2Engine, Sage2StringView manifest_path,
                                             uint32_t* out_loaded_count);
    Sage2Result (SAGE2_CDECL *script_clear_registry)(Sage2Engine);
    Sage2Result (SAGE2_CDECL *script_register_type)(Sage2Engine, const Sage2ScriptTypeDesc*,
                                                    const Sage2PropertyDesc*, uint32_t prop_count);
    Sage2Result (SAGE2_CDECL *script_type_count)(Sage2Engine, uint32_t* out_count);
    Sage2Result (SAGE2_CDECL *script_get_type)(Sage2Engine, uint32_t index, Sage2ScriptTypeDesc* out_desc);
    Sage2Result (SAGE2_CDECL *script_get_property)(Sage2Engine, uint32_t type_id, uint32_t prop_index,
                                                   Sage2PropertyDesc* out_desc);
    Sage2Result (SAGE2_CDECL *script_property_get_f32)(Sage2Engine, uint32_t type_id, uint32_t prop_index,
                                                       float* out_value);
    Sage2Result (SAGE2_CDECL *script_property_set_f32)(Sage2Engine, uint32_t type_id, uint32_t prop_index,
                                                       float value);
} Sage2GameplayApi;

SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_gameplay_api(
    uint32_t abi_version, uint32_t struct_size, Sage2GameplayApi* out_api) SAGE2_GP_NOEXCEPT;

SAGE2_GP_STATIC_ASSERT(sizeof(Sage2PhysicsBodyDesc) == 48, "Sage2PhysicsBodyDesc size");
SAGE2_GP_STATIC_ASSERT(sizeof(Sage2ContactEvent) == 48, "Sage2ContactEvent size");
SAGE2_GP_STATIC_ASSERT(sizeof(Sage2InputState) == 32, "Sage2InputState size");
SAGE2_GP_STATIC_ASSERT(sizeof(Sage2PropertyDesc) == 64, "Sage2PropertyDesc size");
SAGE2_GP_STATIC_ASSERT(sizeof(Sage2ScriptTypeDesc) == 40, "Sage2ScriptTypeDesc size");
SAGE2_GP_STATIC_ASSERT(sizeof(Sage2ManifestHeader) == 32, "Sage2ManifestHeader size");
SAGE2_GP_STATIC_ASSERT(sizeof(Sage2ManifestEntry) == 48, "Sage2ManifestEntry size");
SAGE2_GP_STATIC_ASSERT(sizeof(Sage2GameplayApi) == 168, "Sage2GameplayApi size");

#undef SAGE2_GP_STATIC_ASSERT
#undef SAGE2_GP_NOEXCEPT
#ifdef __cplusplus
}
#endif
#endif
