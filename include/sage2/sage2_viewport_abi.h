/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_VIEWPORT_ABI_H
#define SAGE2_VIEWPORT_ABI_H
#include "sage2_abi.h"

#ifdef __cplusplus
extern "C" {
#  define SAGE2_VP_STATIC_ASSERT static_assert
#  define SAGE2_VP_NOEXCEPT noexcept
#else
#  define SAGE2_VP_STATIC_ASSERT _Static_assert
#  define SAGE2_VP_NOEXCEPT
#endif

#define SAGE2_VIEWPORT_ABI_VERSION UINT32_C(1)

#define SAGE2_GIZMO_MODE_NONE      UINT32_C(0)
#define SAGE2_GIZMO_MODE_TRANSLATE UINT32_C(1)
#define SAGE2_GIZMO_MODE_ROTATE    UINT32_C(2)
#define SAGE2_GIZMO_MODE_SCALE     UINT32_C(3)

#define SAGE2_GIZMO_AXIS_NONE      UINT32_C(0)
#define SAGE2_GIZMO_AXIS_X         UINT32_C(1)
#define SAGE2_GIZMO_AXIS_Y         UINT32_C(2)
#define SAGE2_GIZMO_AXIS_Z         UINT32_C(3)

typedef struct Sage2ViewportOverlay {
    Sage2Entity selected_entity; /* SAGE2_INVALID_ENTITY or 0 when none selected */
    uint32_t gizmo_mode;         /* SAGE2_GIZMO_MODE_* */
    uint32_t hovered_axis;       /* SAGE2_GIZMO_AXIS_* */
    uint32_t active_axis;        /* SAGE2_GIZMO_AXIS_* */
    uint32_t show_outline;       /* 0 or 1 */
    float gizmo_scale;           /* > 0, default 1.0 */
    uint32_t reserved;
} Sage2ViewportOverlay;

typedef struct Sage2PickResult {
    Sage2Entity entity;          /* SAGE2_INVALID_ENTITY on miss */
    Sage2Vec3 world_pos;
    Sage2Vec3 world_normal;
    float distance;
    uint32_t gizmo_axis;         /* Non-zero if ray hit an active 3D gizmo handle */
} Sage2PickResult;

typedef struct Sage2ViewportApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *overlay_get)(Sage2Engine, Sage2ViewportOverlay*);
    Sage2Result (SAGE2_CDECL *overlay_set)(Sage2Engine, const Sage2ViewportOverlay*);
    /* norm_x, norm_y in [0, 1] top-left origin; aspect = width / height (> 0). */
    Sage2Result (SAGE2_CDECL *pick_ray)(Sage2Engine, float norm_x, float norm_y, float aspect,
                                        Sage2PickResult* out_result);
    /* Computes updated entity transform when dragging a 3D gizmo axis in normalized viewport space. */
    Sage2Result (SAGE2_CDECL *gizmo_drag)(Sage2Engine, Sage2Entity entity,
                                          uint32_t gizmo_mode, uint32_t gizmo_axis,
                                          float prev_nx, float prev_ny,
                                          float cur_nx, float cur_ny, float aspect,
                                          Sage2Transform* out_transform);
} Sage2ViewportApi;

SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_viewport_api(
    uint32_t abi_version, uint32_t struct_size, Sage2ViewportApi* out_api) SAGE2_VP_NOEXCEPT;

SAGE2_VP_STATIC_ASSERT(sizeof(Sage2ViewportOverlay) == 32, "Sage2ViewportOverlay size");
SAGE2_VP_STATIC_ASSERT(sizeof(Sage2PickResult) == 40, "Sage2PickResult size");
SAGE2_VP_STATIC_ASSERT(sizeof(Sage2ViewportApi) == 40, "Sage2ViewportApi size");

#undef SAGE2_VP_STATIC_ASSERT
#undef SAGE2_VP_NOEXCEPT
#ifdef __cplusplus
}
#endif
#endif
