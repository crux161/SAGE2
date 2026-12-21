/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_OVERLAY_ABI_H
#define SAGE2_OVERLAY_ABI_H
#include "sage2_abi.h"

#ifdef __cplusplus
extern "C" {
#  define SAGE2_OV_STATIC_ASSERT static_assert
#  define SAGE2_OV_NOEXCEPT noexcept
#else
#  define SAGE2_OV_STATIC_ASSERT _Static_assert
#  define SAGE2_OV_NOEXCEPT
#endif

#define SAGE2_OVERLAY_ABI_VERSION UINT32_C(1)

#define SAGE2_OVERLAY_RECT   UINT32_C(0)
#define SAGE2_OVERLAY_CIRCLE UINT32_C(1)
#define SAGE2_OVERLAY_RING   UINT32_C(2)
#define SAGE2_OVERLAY_LINE   UINT32_C(3)

#define SAGE2_TEXT_ALIGN_LEFT   UINT32_C(0)
#define SAGE2_TEXT_ALIGN_CENTER UINT32_C(1)
#define SAGE2_TEXT_ALIGN_RIGHT  UINT32_C(2)

typedef uint64_t Sage2FontId;
#define SAGE2_INVALID_FONT UINT64_C(0)

/* 64-byte std430-compatible screen-space 2D SDF primitive (top-left pixel origin). */
typedef struct Sage2OverlayShape {
    uint32_t type;         /* SAGE2_OVERLAY_RECT / CIRCLE / RING / LINE */
    float param0;          /* RECT: corner_radius_px; RING/LINE: thickness_px */
    float param1;          /* reserved / feather override (0 = 1px AA) */
    uint32_t flags;        /* reserved (0) */
    float a[2];            /* RECT/CIRCLE/RING: center_px; LINE: start_px */
    float b[2];            /* RECT: half_extents_px; CIRCLE/RING: (radius, radius); LINE: end_px */
    float color[4];        /* RGBA in [0, 1] */
    float clip_min_max[4]; /* (min_x, min_y, max_x, max_y); all 0 = unclipped */
} Sage2OverlayShape;

typedef struct Sage2OverlayTextDesc {
    Sage2FontId font;
    float x;
    float y;
    float font_size_px;
    float max_width_px; /* 0 = single line / explicit newlines only */
    float color[4];     /* RGBA in [0, 1] */
    uint32_t align;     /* SAGE2_TEXT_ALIGN_* */
    uint32_t reserved;
} Sage2OverlayTextDesc;

typedef struct Sage2FontMetrics {
    uint32_t units_per_em;
    uint32_t glyph_count;
    float ascender_em;
    float descender_em;
    float line_height_em;
    float space_advance_em;
    uint32_t total_curves;
    uint32_t reserved;
} Sage2FontMetrics;

typedef struct Sage2OverlayApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *load_font_file)(Sage2Engine, Sage2StringView ttf_path, Sage2FontId* out_font);
    Sage2Result (SAGE2_CDECL *load_font_memory)(Sage2Engine, const uint8_t* bytes, uint32_t byte_len,
                                                Sage2FontId* out_font);
    Sage2Result (SAGE2_CDECL *destroy_font)(Sage2Engine, Sage2FontId font);
    Sage2Result (SAGE2_CDECL *font_metrics)(Sage2Engine, Sage2FontId font, Sage2FontMetrics* out_metrics);
    Sage2Result (SAGE2_CDECL *clear)(Sage2Engine);
    Sage2Result (SAGE2_CDECL *push_shape)(Sage2Engine, const Sage2OverlayShape* shape);
    Sage2Result (SAGE2_CDECL *push_text)(Sage2Engine, const Sage2OverlayTextDesc* desc, Sage2StringView utf8_text);
    Sage2Result (SAGE2_CDECL *measure_text)(Sage2Engine, Sage2FontId font, float font_size_px,
                                            Sage2StringView utf8_text, float* out_width, float* out_height);
    Sage2Result (SAGE2_CDECL *stats_get)(Sage2Engine, uint32_t* out_shape_count, uint32_t* out_glyph_count);
} Sage2OverlayApi;

SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_overlay_api(
    uint32_t abi_version, uint32_t struct_size, Sage2OverlayApi* out_api) SAGE2_OV_NOEXCEPT;

SAGE2_OV_STATIC_ASSERT(sizeof(Sage2OverlayShape) == 64, "Sage2OverlayShape size");
SAGE2_OV_STATIC_ASSERT(sizeof(Sage2OverlayTextDesc) == 48, "Sage2OverlayTextDesc size");
SAGE2_OV_STATIC_ASSERT(sizeof(Sage2FontMetrics) == 32, "Sage2FontMetrics size");
SAGE2_OV_STATIC_ASSERT(sizeof(Sage2OverlayApi) == 80, "Sage2OverlayApi size");

#undef SAGE2_OV_STATIC_ASSERT
#undef SAGE2_OV_NOEXCEPT
#ifdef __cplusplus
}
#endif
#endif
