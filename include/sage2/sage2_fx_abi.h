/* SPDX-License-Identifier: Apache-2.0 */
/* ReShade FX effects as passes of the render graph. Effects run on the tonemapped image, before
 * the gizmo and HUD, and are included in captures. They apply to the path-traced, visibility
 * buffer, hybrid and streamed-world routes; the M0.3 raster preview ignores them.
 * Calls are creating-thread only and need graphics.create first (SAGE2_GRAPHICS_STATE otherwise).
 * In a build without the ReShade FX compiler every call returns SAGE2_GRAPHICS_UNSUPPORTED.
 * Snapshots use the two-call pattern: capacity 0 with a null buffer returns the count. */
#ifndef SAGE2_FX_ABI_H
#define SAGE2_FX_ABI_H
#include "sage2_abi.h"
#include "sage2_graphics_abi.h"
#define SAGE2_FX_ABI_VERSION UINT32_C(1)
#define SAGE2_FX_INVALID_EFFECT UINT64_C(0)

#define SAGE2_FX_TYPE_BOOL UINT32_C(0)
#define SAGE2_FX_TYPE_INT UINT32_C(1)
#define SAGE2_FX_TYPE_UINT UINT32_C(2)
#define SAGE2_FX_TYPE_FLOAT UINT32_C(3)

typedef uint64_t Sage2FxEffect;

/* 32-bit components; booleans are 0 or 1 in as_uint. */
typedef union Sage2FxValue {
    float as_float[16];
    int32_t as_int[16];
    uint32_t as_uint[16];
} Sage2FxValue;

typedef struct Sage2FxSettings {
    uint32_t enabled;            /* 0 bypasses every technique at no cost */
    uint32_t auto_reload;        /* recompile when the effect or an include changes on disk */
    float depth_far_plane;       /* metres mapped to linear depth 1, 1 .. 100000; default 1000 */
    uint32_t overlay_open;       /* value of uniforms with source = "overlay_open" */
} Sage2FxSettings;

/* Values for uniforms with a mousepoint, mousedelta, mousebutton or mousewheel source. */
typedef struct Sage2FxPointer {
    float x, y;                  /* back buffer pixels */
    float wheel;                 /* movement since the previous call */
    uint32_t buttons;            /* bit 0 left, 1 right, 2 middle */
} Sage2FxPointer;

typedef struct Sage2FxEffectInfo {
    Sage2FxEffect id;
    uint32_t compiled;           /* 0: the last compile failed, see log */
    uint32_t running;            /* 1: usable, possibly from an earlier successful compile */
    uint32_t techniques;
    uint32_t uniforms;
    uint32_t textures;
    float compile_ms;
    char name[64];               /* file name */
} Sage2FxEffectInfo;

typedef struct Sage2FxTechniqueInfo {
    Sage2FxEffect effect;
    uint32_t enabled;
    uint32_t passes;
    uint32_t hidden;             /* annotated hidden: do not list in a user interface */
    float gpu_ms;                /* last measured frame, 0 while disabled */
    char name[64];
    char label[64];
    char tooltip[256];
} Sage2FxTechniqueInfo;

typedef struct Sage2FxUniformInfo {
    uint32_t type;               /* SAGE2_FX_TYPE_* */
    uint32_t rows;               /* vector size, or matrix rows */
    uint32_t cols;               /* 1 unless a matrix */
    uint32_t array_length;       /* 0 when not an array */
    uint32_t components;         /* total over all array elements */
    uint32_t engine_driven;      /* has a source annotation: set every frame, not editable */
    float min_value;             /* min == max: no range given */
    float max_value;
    float step_value;
    uint32_t reserved;
    Sage2FxValue default_value;  /* the first 16 components */
    char name[64];
    char label[64];
    char type_hint[16];          /* ui_type: slider, drag, combo, radio, list, color, input or empty */
    char category[64];
    char tooltip[256];
    char items[512];             /* combo/radio/list entries separated by '\n' */
} Sage2FxUniformInfo;

typedef struct Sage2FxStats {
    uint32_t effects;
    uint32_t failed_effects;
    uint32_t techniques;
    uint32_t enabled_techniques;
    uint32_t passes;             /* shader passes recorded in the last frame */
    uint32_t backbuffer_copies;  /* copies the last frame needed besides ping-pong swaps */
    uint32_t textures;
    uint32_t reloads;
    uint64_t texture_bytes;
    float gpu_ms;                /* all effect work of the last measured frame */
    float compile_ms;            /* most recent compile */
} Sage2FxStats;

typedef struct Sage2FxApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *settings_get)(Sage2Engine, Sage2FxSettings*);
    Sage2Result (SAGE2_CDECL *settings_set)(Sage2Engine, const Sage2FxSettings*);
    /* Directories searched for includes and texture files. An effect may read from these and
     * from its own directory only. */
    Sage2Result (SAGE2_CDECL *add_search_path)(Sage2Engine, Sage2StringView utf8_directory);
    /* Preprocessor definition for all effects; an empty value removes it. Recompiles. */
    Sage2Result (SAGE2_CDECL *set_definition)(Sage2Engine, Sage2StringView name, Sage2StringView value);
    /* Compiles an effect. On failure the effect is not kept and log(0) explains why. Techniques
     * start disabled unless annotated enabled. SAGE2_ERROR_ALREADY_EXISTS returns the existing id. */
    Sage2Result (SAGE2_CDECL *load)(Sage2Engine, Sage2StringView utf8_path, Sage2FxEffect* effect);
    Sage2Result (SAGE2_CDECL *unload)(Sage2Engine, Sage2FxEffect);
    /* A failed reload keeps the previous version running. Effect 0 reloads all. */
    Sage2Result (SAGE2_CDECL *reload)(Sage2Engine, Sage2FxEffect);
    Sage2Result (SAGE2_CDECL *effects)(Sage2Engine, Sage2FxEffectInfo*, uint32_t capacity, uint32_t* count);
    /* In execution order. */
    Sage2Result (SAGE2_CDECL *techniques)(Sage2Engine, Sage2FxTechniqueInfo*, uint32_t capacity, uint32_t* count);
    Sage2Result (SAGE2_CDECL *technique_enable)(Sage2Engine, Sage2FxEffect, Sage2StringView technique, uint32_t enabled);
    /* Moves a technique to a position in the execution order. */
    Sage2Result (SAGE2_CDECL *technique_move)(Sage2Engine, Sage2FxEffect, Sage2StringView technique, uint32_t position);
    /* The index within this snapshot addresses the uniform until the effect is reloaded. */
    Sage2Result (SAGE2_CDECL *uniforms)(Sage2Engine, Sage2FxEffect, Sage2FxUniformInfo*, uint32_t capacity, uint32_t* count);
    Sage2Result (SAGE2_CDECL *uniform_find)(Sage2Engine, Sage2FxEffect, Sage2StringView name, uint32_t* index);
    /* count components (1 .. 16) starting at component first. */
    Sage2Result (SAGE2_CDECL *uniform_get)(Sage2Engine, Sage2FxEffect, uint32_t index, uint32_t first, uint32_t count, Sage2FxValue*);
    Sage2Result (SAGE2_CDECL *uniform_set)(Sage2Engine, Sage2FxEffect, uint32_t index, uint32_t first, uint32_t count, const Sage2FxValue*);
    Sage2Result (SAGE2_CDECL *uniform_reset)(Sage2Engine, Sage2FxEffect, uint32_t index);
    Sage2Result (SAGE2_CDECL *pointer_set)(Sage2Engine, const Sage2FxPointer*);
    /* UTF-8 without a terminator. Effect 0: the log of the most recent operation. */
    Sage2Result (SAGE2_CDECL *log)(Sage2Engine, Sage2FxEffect, char* utf8, uint32_t capacity, uint32_t* length);
    Sage2Result (SAGE2_CDECL *stats)(Sage2Engine, Sage2FxStats*);
    /* ReShade preset ini: Techniques=, TechniqueSorting= and one section per effect file. Loading
     * applies to loaded effects; entries for others are reported in log(0). */
    Sage2Result (SAGE2_CDECL *preset_save)(Sage2Engine, Sage2StringView utf8_path);
    Sage2Result (SAGE2_CDECL *preset_load)(Sage2Engine, Sage2StringView utf8_path);
} Sage2FxApi;

#ifdef __cplusplus
extern "C" {
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_fx_api(uint32_t abi_version, uint32_t struct_size,
                                                      Sage2FxApi* out_api) noexcept;
}
static_assert(sizeof(Sage2FxValue) == 64, "Sage2FxValue layout");
static_assert(sizeof(Sage2FxSettings) == 16, "Sage2FxSettings layout");
static_assert(sizeof(Sage2FxPointer) == 16, "Sage2FxPointer layout");
static_assert(sizeof(Sage2FxEffectInfo) == 96, "Sage2FxEffectInfo layout");
static_assert(sizeof(Sage2FxTechniqueInfo) == 408, "Sage2FxTechniqueInfo layout");
static_assert(sizeof(Sage2FxUniformInfo) == 1080, "Sage2FxUniformInfo layout");
static_assert(sizeof(Sage2FxStats) == 48, "Sage2FxStats layout");
static_assert(sizeof(Sage2FxApi) == 176, "Sage2FxApi layout");
#else
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_fx_api(uint32_t abi_version, uint32_t struct_size,
                                                      Sage2FxApi* out_api);
_Static_assert(sizeof(Sage2FxValue) == 64, "Sage2FxValue layout");
_Static_assert(sizeof(Sage2FxSettings) == 16, "Sage2FxSettings layout");
_Static_assert(sizeof(Sage2FxPointer) == 16, "Sage2FxPointer layout");
_Static_assert(sizeof(Sage2FxEffectInfo) == 96, "Sage2FxEffectInfo layout");
_Static_assert(sizeof(Sage2FxTechniqueInfo) == 408, "Sage2FxTechniqueInfo layout");
_Static_assert(sizeof(Sage2FxUniformInfo) == 1080, "Sage2FxUniformInfo layout");
_Static_assert(sizeof(Sage2FxStats) == 48, "Sage2FxStats layout");
_Static_assert(sizeof(Sage2FxApi) == 176, "Sage2FxApi layout");
#endif
#endif
