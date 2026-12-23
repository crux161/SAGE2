/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_LIGHTING_ABI_H
#define SAGE2_LIGHTING_ABI_H
#include "sage2_abi.h"

#define SAGE2_LIGHTING_ABI_VERSION UINT32_C(1)

/* Dynamic local light kinds for the 16x9x24 clustered many-light grid. */
#define SAGE2_LIGHT_KIND_POINT      UINT32_C(0)
#define SAGE2_LIGHT_KIND_SPOT       UINT32_C(1)
#define SAGE2_LIGHT_KIND_FIRE_AREA  UINT32_C(2)

/* M7 Hybrid Lighting, RT GI, Temporal & Color-Management debug/validator views. */
#define SAGE2_LIGHTING_DEBUG_LIT            UINT32_C(0)
#define SAGE2_LIGHTING_DEBUG_SHADOWS        UINT32_C(1)
#define SAGE2_LIGHTING_DEBUG_GTAO           UINT32_C(2)
#define SAGE2_LIGHTING_DEBUG_INDIRECT_GI    UINT32_C(3)
#define SAGE2_LIGHTING_DEBUG_REFLECTIONS    UINT32_C(4)
#define SAGE2_LIGHTING_DEBUG_MOTION_VECTORS UINT32_C(5)
#define SAGE2_LIGHTING_DEBUG_PBR_VALIDATOR  UINT32_C(6)
#define SAGE2_LIGHTING_DEBUG_LIGHT_CLUSTERS UINT32_C(7)
#define SAGE2_LIGHTING_DEBUG_SVGF_VARIANCE  UINT32_C(8)

typedef struct Sage2LightDesc {
    float position[3];
    float radius;
    float color[3];
    float intensity;
    float direction[3];
    float cone_cos;      /* cos(half_angle) for spot; area radius for fire_area */
    uint32_t kind;       /* SAGE2_LIGHT_KIND_* */
    float flicker_phase; /* deterministic fire flicker seed */
    uint32_t cast_shadow;
    uint32_t reserved;
} Sage2LightDesc;

typedef struct Sage2LightingSettings {
    uint32_t rt_enabled;            /* 0 = HYBRID_RT_OFF, 1 = HYBRID_RT_ON */
    uint32_t enable_shadows;        /* 3-cascade Reverse-Z CSM + local shadows */
    uint32_t enable_gtao;           /* Ground-Truth Ambient Occlusion */
    uint32_t enable_ssgi;           /* Screen-Space GI (RT-OFF tier) */
    uint32_t enable_ssr;            /* Hi-Z Screen-Space Reflections (RT-OFF tier) */
    uint32_t enable_ddgi_probes;    /* L1 SH + Chebyshev octahedral visibility probes */
    uint32_t enable_rt_shadows;     /* RT-ON soft fire & sun area shadows */
    uint32_t enable_rt_reflections; /* RT-ON glossy rain/metal reflections */
    uint32_t enable_rt_gi;          /* RT-ON multi-bounce ReSTIR-style GI + RT DDGI */
    uint32_t enable_svgf;           /* Lobe-demodulated SVGF spatiotemporal + a-trous */
    uint32_t enable_taa;            /* Halton-jittered TAA / TAAU resolve */
    uint32_t enable_taau;           /* Temporal upscaling when render_scale < 1.0 */
    uint32_t enable_dof;            /* Physical thin-lens depth of field */
    uint32_t enable_motion_blur;    /* Per-pixel velocity motion blur */
    uint32_t enable_acescg;         /* ACEScg (AP1) working color space transform */
    uint32_t debug_mode;            /* SAGE2_LIGHTING_DEBUG_* */
    float rain_wetness;             /* [0, 1] dynamic courtyard puddles & glossy wetness */
    float fire_intensity_scale;     /* [0, 4] multiplier for fire/lantern lights */
    float gi_intensity;             /* [0, 4] indirect illumination gain */
    float ao_radius_m;              /* GTAO world radius in meters */
    float taa_blend_factor;         /* [0.02, 0.5] temporal blend alpha */
    float taa_sharpen;              /* [0, 1] neighborhood-limited unsharp mask */
    float svgf_temporal_alpha;      /* [0.05, 0.5] SVGF temporal feedback */
    float render_scale_min;         /* [0.5, 1.0] dynamic resolution floor */
} Sage2LightingSettings;

typedef struct Sage2LightingCaps {
    uint32_t vk_ray_query_supported;
    uint32_t vk_accel_struct_supported;
    uint32_t compute_bvh_rt_active;
    uint32_t csm_cascades;
    uint32_t csm_resolution;
    uint32_t probe_grid_x;
    uint32_t probe_grid_y;
    uint32_t probe_grid_z;
    uint32_t max_lights;
    uint32_t reserved;
} Sage2LightingCaps;

typedef struct Sage2LightingStats {
    uint32_t rt_active;
    uint32_t rt_mode_switches;
    uint32_t rt_switch_reallocs;
    uint32_t active_lights;
    uint32_t shadow_casting_lights;
    uint32_t probe_count;
    uint32_t active_probes;
    uint32_t rt_rays_traced_k;
    float taa_accept_ratio;
    float svgf_variance_reduction;
    float psnr_rtoff_vs_ref_db;
    float psnr_rton_vs_ref_db;
    float ssim_rtoff_vs_ref;
    float ssim_rton_vs_ref;
    float rt_delta_rmse;
    float pbr_out_of_range_pct;
    float last_gbuffer_ms;
    float last_lighting_ms;
    float last_svgf_ms;
    float last_taa_ms;
    uint64_t temporal_frame_index;
    uint64_t reserved;
} Sage2LightingStats;

typedef struct Sage2LightingApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *caps_get)(Sage2Engine, Sage2LightingCaps* out_caps);
    Sage2Result (SAGE2_CDECL *settings_get)(Sage2Engine, Sage2LightingSettings* out_settings);
    Sage2Result (SAGE2_CDECL *settings_set)(Sage2Engine, const Sage2LightingSettings* settings);
    Sage2Result (SAGE2_CDECL *stats_get)(Sage2Engine, Sage2LightingStats* out_stats);
    Sage2Result (SAGE2_CDECL *set_rt_enabled)(Sage2Engine, uint32_t enabled);
    Sage2Result (SAGE2_CDECL *light_clear)(Sage2Engine);
    Sage2Result (SAGE2_CDECL *light_add)(Sage2Engine, const Sage2LightDesc* light);
    Sage2Result (SAGE2_CDECL *build_firelit_courtyard_showcase)(Sage2Engine, uint32_t target_millions_tris);
    Sage2Result (SAGE2_CDECL *compare_images_psnr_ssim)(const uint8_t* rgb_a, const uint8_t* rgb_b,
                                                        uint32_t width, uint32_t height,
                                                        float* out_rmse, float* out_psnr_db, float* out_ssim);
} Sage2LightingApi;

#ifdef __cplusplus
extern "C" {
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_lighting_api(uint32_t abi_version, uint32_t struct_size,
                                                            Sage2LightingApi* out_api) noexcept;
}
static_assert(sizeof(Sage2LightDesc) == 64, "Sage2LightDesc layout");
static_assert(sizeof(Sage2LightingSettings) == 96, "Sage2LightingSettings layout");
static_assert(sizeof(Sage2LightingCaps) == 40, "Sage2LightingCaps layout");
static_assert(sizeof(Sage2LightingStats) == 96, "Sage2LightingStats layout");
static_assert(sizeof(Sage2LightingApi) == 80, "Sage2LightingApi layout");
#else
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_lighting_api(uint32_t abi_version, uint32_t struct_size,
                                                            Sage2LightingApi* out_api);
_Static_assert(sizeof(Sage2LightDesc) == 64, "Sage2LightDesc layout");
_Static_assert(sizeof(Sage2LightingSettings) == 96, "Sage2LightingSettings layout");
_Static_assert(sizeof(Sage2LightingCaps) == 40, "Sage2LightingCaps layout");
_Static_assert(sizeof(Sage2LightingStats) == 96, "Sage2LightingStats layout");
_Static_assert(sizeof(Sage2LightingApi) == 80, "Sage2LightingApi layout");
#endif
#endif
