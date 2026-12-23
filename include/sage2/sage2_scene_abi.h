/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_SCENE_ABI_H
#define SAGE2_SCENE_ABI_H
#include "sage2_abi.h"
#define SAGE2_SCENE_ABI_VERSION UINT32_C(1)
#define SAGE2_SCENE_NO_INDEX UINT32_MAX
#define SAGE2_SCENE_TAG_COLLIDER UINT32_C(1)
#define SAGE2_SCENE_TAG_LOD UINT32_C(2)
/* Collider intent only; importing an asset does not start a physics solver. */
#define SAGE2_COLLIDER_CONVEX_HULL UINT32_C(1)
#define SAGE2_COLLIDER_MESH UINT32_C(2)
#define SAGE2_COLLIDER_BOX UINT32_C(3)
#define SAGE2_COLLIDER_SPHERE UINT32_C(4)
#define SAGE2_COLLIDER_CAPSULE UINT32_C(5)
typedef struct Sage2SceneTags {
    uint32_t flags;
    uint32_t collider_shape;
    uint32_t lod_tier;
    uint32_t reserved;
} Sage2SceneTags;

/* Column-major affine matrices. TRS in the core API is local to the parent.
 * Original glTF nodes and primitive renderables are separate entities. The
 * import root applies meters_per_unit exactly once; no normalization occurs. */
typedef struct Sage2SceneNode {
    Sage2Entity entity;
    Sage2Entity parent;
    uint32_t node_index;
    uint32_t primitive_index;
    float local_matrix[16];
    float world_matrix[16];
} Sage2SceneNode;

typedef struct Sage2SceneApi {
    uint32_t abi_version;
    uint32_t struct_size;
    /* Atomic on failure, including assets/entities. guid namespaces the assets.
     * Reusing a live namespace fails. Caller owns the returned root handle. */
    Sage2Result (SAGE2_CDECL *import_gltf)(Sage2Engine, Sage2AssetGuid guid, Sage2StringView path,
                                         float meters_per_unit, Sage2Entity* out_root);
    /* root=INVALID_ENTITY returns all entities; otherwise the import group.
     * Null/zero is a size query. No output is changed on insufficient capacity. */
    Sage2Result (SAGE2_CDECL *nodes)(Sage2Engine, Sage2Entity root, Sage2SceneNode*, uint32_t capacity, uint32_t* required);
    Sage2Result (SAGE2_CDECL *parent_set)(Sage2Engine, Sage2Entity, Sage2Entity parent);
    /* UTF-8 JSON is opaque engine-owned import metadata, not executable code
     * or arbitrary component deserialization. Host validates its schema.
     * read reports bytes including NUL; size query uses NULL/zero. */
    Sage2Result (SAGE2_CDECL *metadata_set)(Sage2Engine, Sage2Entity, Sage2StringView json);
    Sage2Result (SAGE2_CDECL *metadata_read)(Sage2Engine, Sage2Entity, char*, uint32_t capacity, uint32_t* required);
    Sage2Result (SAGE2_CDECL *unload)(Sage2Engine, Sage2Entity root);
    Sage2Result (SAGE2_CDECL *tags_get)(Sage2Engine, Sage2Entity, Sage2SceneTags*);
    Sage2Result (SAGE2_CDECL *tags_set)(Sage2Engine, Sage2Entity, const Sage2SceneTags*);
} Sage2SceneApi;

#ifdef __cplusplus
extern "C" {
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_scene_api(uint32_t, uint32_t, Sage2SceneApi*) noexcept;
}
static_assert(sizeof(Sage2SceneNode) == 152 && sizeof(Sage2SceneApi) == 72 && sizeof(Sage2SceneTags) == 16, "Scene ABI layout");
#else
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_scene_api(uint32_t, uint32_t, Sage2SceneApi*);
_Static_assert(sizeof(Sage2SceneNode) == 152 && sizeof(Sage2SceneApi) == 72 && sizeof(Sage2SceneTags) == 16, "Scene ABI layout");
#endif
#endif
