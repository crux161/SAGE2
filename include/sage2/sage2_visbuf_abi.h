/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_VISBUF_ABI_H
#define SAGE2_VISBUF_ABI_H
#include "sage2_abi.h"

/* Strict C11 GPU-Driven Visibility Buffer, Virtualized Geometry & Clustered
 * Decal ABI (M6). Editor-agnostic: consumed identically by shipping players,
 * C# scripts, CLI benchmarks, and SAGE·Lab. */
#define SAGE2_VISBUF_ABI_VERSION           UINT32_C(1)
#define SAGE2_CLUSTER_PAGE_BYTES           UINT32_C(65536)
#define SAGE2_MESHLET_MAX_VERTS            UINT32_C(64)
#define SAGE2_MESHLET_MAX_TRIS             UINT32_C(124)

#define SAGE2_VISBUF_DEBUG_LIT             UINT32_C(0)
#define SAGE2_VISBUF_DEBUG_CLUSTERS        UINT32_C(1)
#define SAGE2_VISBUF_DEBUG_TRIANGLES       UINT32_C(2)
#define SAGE2_VISBUF_DEBUG_LOD_LEVEL       UINT32_C(3)
#define SAGE2_VISBUF_DEBUG_PAGE_RESIDENCY  UINT32_C(4)
#define SAGE2_VISBUF_DEBUG_RASTER_PATH     UINT32_C(5)
#define SAGE2_VISBUF_DEBUG_DISPLACEMENT    UINT32_C(6)
#define SAGE2_VISBUF_DEBUG_DECALS          UINT32_C(7)

#define SAGE2_DECAL_CHANNEL_ALBEDO         UINT32_C(1)
#define SAGE2_DECAL_CHANNEL_ROUGHNESS      UINT32_C(2)
#define SAGE2_DECAL_CHANNEL_METALLIC       UINT32_C(4)
#define SAGE2_DECAL_CHANNEL_NORMAL         UINT32_C(8)
#define SAGE2_DECAL_CHANNEL_ALL            UINT32_C(15)

#define SAGE2_DECAL_PATTERN_MOSS           UINT32_C(0)
#define SAGE2_DECAL_PATTERN_WEATHERING     UINT32_C(1)
#define SAGE2_DECAL_PATTERN_SCORCH         UINT32_C(2)
#define SAGE2_DECAL_PATTERN_RAIN_STAIN     UINT32_C(3)

typedef struct Sage2VisBufSettings {
    uint32_t debug_mode;                /* SAGE2_VISBUF_DEBUG_* */
    uint32_t enable_hiz_culling;        /* 0/1: Reverse-Z Hi-Z occlusion culling */
    uint32_t enable_two_pass_hiz;       /* 0/1: Pass 2 disocclusion re-test */
    uint32_t enable_cone_culling;       /* 0/1: Backface normal-cone cluster culling */
    uint32_t enable_sw_micro_raster;    /* 0/1: Compute software rasterizer for micro-clusters */
    uint32_t enable_micro_displacement; /* 0/1: Adaptive compute micro-displacement */
    uint32_t enable_decals;             /* 0/1: Single-pass clustered projected PBR decals */
    uint32_t enable_svt_feedback;       /* 0/1: Virtual texture tile feedback & LRU cache */
    float lod_error_threshold_px;       /* Monotonic DAG screen-space error cutoff (px) */
    float sw_raster_pixel_threshold;    /* Projected screen extent routing cluster to SW raster */
    float displacement_scale;           /* World-space micro-displacement amplitude (m) */
    float displacement_error_px;        /* Screen-space error threshold activating displacement */
    uint32_t max_uploads_per_frame;     /* Bounded 64 KiB page uploads per frame */
    uint32_t eviction_grace_frames;     /* Unreferenced frames before cold page eviction */
    uint64_t vram_page_budget_bytes;    /* Fixed VRAM geometry page pool cap (bytes) */
    uint64_t svt_cache_budget_bytes;    /* Fixed virtual texture LRU tile budget (bytes) */
} Sage2VisBufSettings;

typedef struct Sage2VisBufStats {
    uint64_t total_virtual_triangles;
    uint64_t total_virtual_clusters;
    uint64_t vram_page_pool_bytes;
    uint64_t vram_resident_bytes;
    uint64_t pages_streamed_in;
    uint64_t pages_evicted;
    uint32_t total_instances;
    uint32_t total_pages;
    uint32_t resident_pages;
    uint32_t pinned_root_pages;
    uint32_t pages_requested_last_frame;
    uint32_t pass1_visible_clusters;
    uint32_t pass2_disoccluded_clusters;
    uint32_t frustum_culled_clusters;
    uint32_t cone_culled_clusters;
    uint32_t hiz_culled_clusters;
    uint32_t hw_raster_clusters;
    uint32_t sw_raster_clusters;
    uint32_t displaced_clusters;
    uint32_t svt_resident_tiles;
    uint32_t svt_evicted_tiles;
    uint32_t active_decals;
    uint32_t hiz_mip_count;
    uint32_t reserved;
} Sage2VisBufStats;

typedef struct Sage2DecalDesc {
    Sage2Vec3 position;
    float opacity;
    Sage2Quat rotation;
    Sage2Vec3 half_extents;
    float roughness;
    float tint_rgb[3];
    float metallic;
    float normal_strength;
    float edge_fade;
    float angle_fade_start_deg;
    float angle_fade_end_deg;
    int32_t priority;
    uint32_t channel_mask;  /* SAGE2_DECAL_CHANNEL_* */
    uint32_t pattern_kind;  /* SAGE2_DECAL_PATTERN_* */
    uint32_t layer_mask;    /* Surface layer bitmask */
} Sage2DecalDesc;

typedef struct Sage2ClusterPageInfo {
    Sage2AssetHandle mesh_handle;
    uint32_t page_id;
    uint32_t lod_level;
    uint32_t cluster_count;
    uint32_t vertex_count;
    uint32_t triangle_count;
    uint32_t byte_size;
    uint32_t resident;
    uint32_t is_root;
    uint64_t last_used_frame;
} Sage2ClusterPageInfo;

typedef struct Sage2VisBufApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *settings_get)(Sage2Engine, Sage2VisBufSettings* out_settings);
    Sage2Result (SAGE2_CDECL *settings_set)(Sage2Engine, const Sage2VisBufSettings* settings);
    Sage2Result (SAGE2_CDECL *stats_get)(Sage2Engine, Sage2VisBufStats* out_stats);
    /* Co-op ready multi-source streaming foci (ADR 0002 §6). */
    Sage2Result (SAGE2_CDECL *set_streaming_foci)(Sage2Engine, const Sage2Vec3* foci, uint32_t count);
    Sage2Result (SAGE2_CDECL *decal_clear)(Sage2Engine);
    Sage2Result (SAGE2_CDECL *decal_add)(Sage2Engine, const Sage2DecalDesc* decal);
    Sage2Result (SAGE2_CDECL *cook_mesh)(Sage2Engine, Sage2AssetHandle mesh, uint32_t* out_page_count);
    Sage2Result (SAGE2_CDECL *build_courtyard_showcase)(Sage2Engine, uint32_t target_millions_tris);
    Sage2Result (SAGE2_CDECL *page_snapshot)(Sage2Engine, Sage2ClusterPageInfo* out_pages,
                                             uint32_t capacity, uint32_t* out_required);
} Sage2VisBufApi;

#ifdef __cplusplus
extern "C" {
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_visbuf_api(uint32_t, uint32_t, Sage2VisBufApi*) noexcept;
}
static_assert(sizeof(Sage2VisBufSettings) == 72, "Sage2VisBufSettings size");
static_assert(sizeof(Sage2VisBufStats) == 120, "Sage2VisBufStats size");
static_assert(sizeof(Sage2DecalDesc) == 96, "Sage2DecalDesc size");
static_assert(sizeof(Sage2ClusterPageInfo) == 48, "Sage2ClusterPageInfo size");
static_assert(sizeof(Sage2VisBufApi) == 80, "Sage2VisBufApi size");
#else
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_visbuf_api(uint32_t, uint32_t, Sage2VisBufApi*);
_Static_assert(sizeof(Sage2VisBufSettings) == 72, "Sage2VisBufSettings size");
_Static_assert(sizeof(Sage2VisBufStats) == 120, "Sage2VisBufStats size");
_Static_assert(sizeof(Sage2DecalDesc) == 96, "Sage2DecalDesc size");
_Static_assert(sizeof(Sage2ClusterPageInfo) == 48, "Sage2ClusterPageInfo size");
_Static_assert(sizeof(Sage2VisBufApi) == 80, "Sage2VisBufApi size");
#endif
#endif
