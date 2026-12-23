/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_LOOKDEV_ABI_H
#define SAGE2_LOOKDEV_ABI_H
#include "sage2_graphics_abi.h"

#define SAGE2_LOOKDEV_ABI_VERSION UINT32_C(1)

#define SAGE2_RENDER_MODE_RASTER_PREVIEW UINT32_C(0)
#define SAGE2_RENDER_MODE_PATH_TRACE     UINT32_C(1)
#define SAGE2_RENDER_MODE_REFERENCE_PT   SAGE2_RENDER_MODE_PATH_TRACE
#define SAGE2_RENDER_MODE_VISBUF         UINT32_C(2)
#define SAGE2_RENDER_MODE_HYBRID_RT_OFF  SAGE2_RENDER_MODE_VISBUF
#define SAGE2_RENDER_MODE_HYBRID_RT_ON   UINT32_C(3)

#define SAGE2_DEBUG_LIT                  UINT32_C(0)
#define SAGE2_DEBUG_AABB_HEATMAP         UINT32_C(1)
#define SAGE2_DEBUG_TRI_HEATMAP          UINT32_C(2)
#define SAGE2_DEBUG_NORMALS              UINT32_C(3)
#define SAGE2_DEBUG_ALBEDO               UINT32_C(4)
#define SAGE2_DEBUG_ROUGHNESS_METALLIC   UINT32_C(5)
#define SAGE2_DEBUG_DEPTH                UINT32_C(6)

#define SAGE2_TONEMAP_AGX                UINT32_C(0)
#define SAGE2_TONEMAP_ACES               UINT32_C(1)
#define SAGE2_TONEMAP_REINHARD           UINT32_C(2)
#define SAGE2_TONEMAP_LINEAR             UINT32_C(3)

#define SAGE2_PRIMITIVE_SPHERE           UINT32_C(0)
#define SAGE2_PRIMITIVE_BOX              UINT32_C(1)
#define SAGE2_PRIMITIVE_QUAD             UINT32_C(2)

#define SAGE2_MAT_FLAG_DEFAULT           UINT32_C(0)
#define SAGE2_MAT_FLAG_CHECKERED         UINT32_C(1)
#define SAGE2_MAT_FLAG_GLASS             UINT32_C(2)

typedef struct Sage2RenderSettings {
    uint32_t render_mode;
    uint32_t debug_mode;
    uint32_t rays_per_pixel;
    uint32_t bounces_per_ray;
    uint32_t accumulate;
    uint32_t aabb_heatmap_cutoff;
    uint32_t tri_heatmap_cutoff;
    uint32_t tonemap_mode;
    float exposure_ev;
    float sky_intensity;
    float render_scale;
    uint32_t reserved;
} Sage2RenderSettings;

typedef struct Sage2Camera {
    Sage2Vec3 position;
    float fov_y_deg;
    float yaw_deg;
    float pitch_deg;
    float near_plane;
    float far_plane;
    float focal_length_mm;
    float aperture_fstop;
    float focus_distance_m;
    uint32_t reserved;
} Sage2Camera;

typedef struct Sage2MaterialParams {
    float base_color[4];
    float emission[4];    /* xyz: linear RGB, w: strength */
    float absorption[4];  /* glass: xyz=Beer-Lambert RGB, w=strength; checkered: xyz=alt RGB, w=scale */
    float metallic;
    float roughness;
    float ior;
    uint32_t flags;       /* SAGE2_MAT_FLAG_* */
} Sage2MaterialParams;

typedef struct Sage2LookDevStats {
    uint64_t accumulated_frames;
    uint32_t total_triangles;
    uint32_t total_bvh_nodes;
    uint32_t active_instances;
    uint32_t skybox_width;
    uint32_t skybox_height;
    uint32_t shader_reloads;
    float last_frame_ms;
    float avg_frame_ms;
    uint32_t render_width;
    uint32_t render_height;
} Sage2LookDevStats;

typedef struct Sage2PostSettings {
    float bloom_intensity;
    float bloom_threshold;
    float fog_density;
    float fog_height_falloff;
    uint32_t denoise_enabled;
    uint32_t auto_exposure;
    uint32_t fog_enabled;
    uint32_t reserved;
} Sage2PostSettings;

typedef struct Sage2LookDevApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *settings_get)(Sage2Engine, Sage2RenderSettings*);
    Sage2Result (SAGE2_CDECL *settings_set)(Sage2Engine, const Sage2RenderSettings*);
    Sage2Result (SAGE2_CDECL *camera_get)(Sage2Engine, Sage2Camera*);
    Sage2Result (SAGE2_CDECL *camera_set)(Sage2Engine, const Sage2Camera*);
    Sage2Result (SAGE2_CDECL *material_get)(Sage2Engine, Sage2AssetHandle material, Sage2MaterialParams*);
    Sage2Result (SAGE2_CDECL *material_set)(Sage2Engine, Sage2AssetHandle material, const Sage2MaterialParams*);
    Sage2Result (SAGE2_CDECL *reset_accumulation)(Sage2Engine);
    Sage2Result (SAGE2_CDECL *load_showcase)(Sage2Engine, Sage2StringView gltf_path, Sage2StringView hdr_path);
    Sage2Result (SAGE2_CDECL *load_gltf_mesh)(Sage2Engine, Sage2AssetGuid guid, Sage2StringView path,
                                              Sage2AssetHandle* out_mesh, Sage2AssetHandle* out_material);
    Sage2Result (SAGE2_CDECL *load_skybox_hdr)(Sage2Engine, Sage2StringView path);
    Sage2Result (SAGE2_CDECL *reload_shaders)(Sage2Engine);
    Sage2Result (SAGE2_CDECL *stats_get)(Sage2Engine, Sage2LookDevStats*);
    Sage2Result (SAGE2_CDECL *create_primitive_mesh)(Sage2Engine, Sage2AssetGuid guid, uint32_t kind,
                                                     Sage2AssetHandle* out_mesh);
    Sage2Result (SAGE2_CDECL *post_get)(Sage2Engine, Sage2PostSettings*);
    Sage2Result (SAGE2_CDECL *post_set)(Sage2Engine, const Sage2PostSettings*);
} Sage2LookDevApi;

#ifdef __cplusplus
extern "C" {
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_lookdev_api(uint32_t, uint32_t, Sage2LookDevApi*) noexcept;
}
static_assert(sizeof(Sage2RenderSettings) == 48 && sizeof(Sage2Camera) == 48, "LookDev POD layout");
static_assert(sizeof(Sage2MaterialParams) == 64 && sizeof(Sage2LookDevStats) == 48 && sizeof(Sage2PostSettings) == 32, "LookDev stats/material/post layout");
static_assert(sizeof(Sage2LookDevApi) == 128, "LookDev table layout");
#else
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_lookdev_api(uint32_t, uint32_t, Sage2LookDevApi*);
_Static_assert(sizeof(Sage2RenderSettings) == 48 && sizeof(Sage2Camera) == 48, "LookDev POD layout");
_Static_assert(sizeof(Sage2MaterialParams) == 64 && sizeof(Sage2LookDevStats) == 48 && sizeof(Sage2PostSettings) == 32, "LookDev stats/material/post layout");
_Static_assert(sizeof(Sage2LookDevApi) == 128, "LookDev table layout");
#endif
#endif
