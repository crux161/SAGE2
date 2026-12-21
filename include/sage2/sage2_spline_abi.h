/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_SPLINE_ABI_H
#define SAGE2_SPLINE_ABI_H
#include "sage2_abi.h"

#ifdef __cplusplus
extern "C" {
#  define SAGE2_SP_STATIC_ASSERT static_assert
#  define SAGE2_SP_NOEXCEPT noexcept
#else
#  define SAGE2_SP_STATIC_ASSERT _Static_assert
#  define SAGE2_SP_NOEXCEPT
#endif

#define SAGE2_SPLINE_ABI_VERSION UINT32_C(1)

#define SAGE2_SPLINE_WRAP_STOP    UINT32_C(0)
#define SAGE2_SPLINE_WRAP_LOOP    UINT32_C(1)
#define SAGE2_SPLINE_WRAP_REVERSE UINT32_C(2)

#define SAGE2_SPLINE_EXTRUDE_ROAD UINT32_C(0)
#define SAGE2_SPLINE_EXTRUDE_TUBE UINT32_C(1)

typedef uint64_t Sage2SplineId;
#define SAGE2_INVALID_SPLINE UINT64_C(0)

typedef struct Sage2SplineDesc {
    uint32_t closed;              /* 0 = open, 1 = closed loop */
    uint32_t flip_normals;        /* 0 = default RMF normal, 1 = negated RMF normal */
    float spacing;                /* uniform arc-length sample spacing (> 0, default 0.15) */
    float auto_control_length;    /* smooth tangent scale in (0, 1] (default 0.35) */
    float global_twist_deg;       /* global roll angle around tangent in degrees */
    float reserved0;
    uint32_t reserved1;
    uint32_t reserved2;
} Sage2SplineDesc;

typedef struct Sage2SplineBounds {
    Sage2Vec3 min_pt;
    float total_length;
    Sage2Vec3 max_pt;
    uint32_t sample_count;
} Sage2SplineBounds;

typedef struct Sage2SplineSample {
    Sage2Vec3 position;
    float distance;
    Sage2Vec3 tangent;
    float time;
    Sage2Vec3 normal;
    float closest_distance;
    Sage2Vec3 binormal;
    uint32_t reserved;
} Sage2SplineSample;

typedef struct Sage2SplineExtrudeDesc {
    uint32_t kind;            /* SAGE2_SPLINE_EXTRUDE_ROAD or SAGE2_SPLINE_EXTRUDE_TUBE */
    uint32_t radial_segments; /* tube cross-section sides (>= 3, default 12) */
    uint32_t cap_ends;        /* 0 = open ends, 1 = planar end caps (open splines only) */
    uint32_t reserved;
    float width_or_radius;    /* road half-width or tube radius (> 0) */
    float thickness;          /* road slab thickness (> 0; ignored for tube) */
    float uv_scale;           /* world-units per V tile (> 0, default 1.0) */
    float reserved_f;
} Sage2SplineExtrudeDesc;

typedef struct Sage2SplineApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *create_from_anchors)(Sage2Engine, const Sage2Vec3* anchors, uint32_t anchor_count,
                                                   const Sage2SplineDesc* desc, Sage2SplineId* out_spline);
    Sage2Result (SAGE2_CDECL *destroy)(Sage2Engine, Sage2SplineId spline);
    Sage2Result (SAGE2_CDECL *bounds_get)(Sage2Engine, Sage2SplineId spline, Sage2SplineBounds* out_bounds);
    Sage2Result (SAGE2_CDECL *sample_distance)(Sage2Engine, Sage2SplineId spline, float distance, uint32_t wrap_mode,
                                               Sage2SplineSample* out_sample);
    Sage2Result (SAGE2_CDECL *sample_time)(Sage2Engine, Sage2SplineId spline, float t, uint32_t wrap_mode,
                                           Sage2SplineSample* out_sample);
    Sage2Result (SAGE2_CDECL *closest_point)(Sage2Engine, Sage2SplineId spline, const Sage2Vec3* query,
                                             Sage2SplineSample* out_sample);
    Sage2Result (SAGE2_CDECL *create_mesh_asset)(Sage2Engine, Sage2SplineId spline, Sage2AssetGuid guid,
                                                 const Sage2SplineExtrudeDesc* desc, Sage2AssetHandle* out_mesh);
    Sage2Result (SAGE2_CDECL *evaluate_cubic_cpu)(const Sage2Vec3* p0, const Sage2Vec3* p1,
                                                  const Sage2Vec3* p2, const Sage2Vec3* p3,
                                                  float t, Sage2Vec3* out_pos, Sage2Vec3* out_tangent);
} Sage2SplineApi;

SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_spline_api(
    uint32_t abi_version, uint32_t struct_size, Sage2SplineApi* out_api) SAGE2_SP_NOEXCEPT;

SAGE2_SP_STATIC_ASSERT(sizeof(Sage2SplineDesc) == 32, "Sage2SplineDesc size");
SAGE2_SP_STATIC_ASSERT(sizeof(Sage2SplineBounds) == 32, "Sage2SplineBounds size");
SAGE2_SP_STATIC_ASSERT(sizeof(Sage2SplineSample) == 64, "Sage2SplineSample size");
SAGE2_SP_STATIC_ASSERT(sizeof(Sage2SplineExtrudeDesc) == 32, "Sage2SplineExtrudeDesc size");
SAGE2_SP_STATIC_ASSERT(sizeof(Sage2SplineApi) == 72, "Sage2SplineApi size");

#undef SAGE2_SP_STATIC_ASSERT
#undef SAGE2_SP_NOEXCEPT
#ifdef __cplusplus
}
#endif
#endif
