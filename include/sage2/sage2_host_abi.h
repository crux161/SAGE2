/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_HOST_ABI_H
#define SAGE2_HOST_ABI_H
#include "sage2_abi.h"

#define SAGE2_HOST_ABI_VERSION UINT32_C(1)
#define SAGE2_HOST_ERROR_UNLOAD ((Sage2Result)100)
#define SAGE2_HOST_ERROR_MANAGED ((Sage2Result)101)
#define SAGE2_HOST_ERROR_STATE ((Sage2Result)102)

/* CoreCLR development-host extension; not part of the shipping engine table.
 * All operations are confined to the thread that acquired this host table.
 * load copies a UTF-8 absolute assembly path, returns a game table, and never
 * calls game init. One game ALC may be active. No engine pointers are stored.
 * unload requires a completely zeroed native game table AFTER shutdown and
 * quiescence. It proves collection of the previous ALC before another load.
 * Outputs are unchanged on error; a failed unload remains pending and can be
 * retried, but cannot be bypassed by loading another game. */
typedef struct Sage2ScriptHostStats {
    uint64_t loads;
    uint64_t unloads;
    uint64_t failures;
    uint32_t active;
    uint32_t collectible_alive;
    uint32_t last_gc_cycles;
    uint32_t reserved;
} Sage2ScriptHostStats;
typedef struct Sage2ScriptHostApi {
    uint32_t abi_version;
    uint32_t struct_size;
    Sage2Result (SAGE2_CDECL *load)(Sage2StringView, Sage2GameApi*);
    Sage2Result (SAGE2_CDECL *unload)(const Sage2GameApi*, uint32_t* out_gc_cycles);
    Sage2Result (SAGE2_CDECL *stats)(Sage2ScriptHostStats*);
} Sage2ScriptHostApi;
#ifdef __cplusplus
static_assert(sizeof(Sage2ScriptHostApi) == 32 && sizeof(Sage2ScriptHostStats) == 40, "Host ABI sizes");
static_assert(offsetof(Sage2ScriptHostApi, load) == 8 && offsetof(Sage2ScriptHostApi, stats) == 24, "Host ABI offsets");
#else
_Static_assert(sizeof(Sage2ScriptHostApi) == 32 && sizeof(Sage2ScriptHostStats) == 40, "Host ABI sizes");
_Static_assert(offsetof(Sage2ScriptHostApi, load) == 8 && offsetof(Sage2ScriptHostApi, stats) == 24, "Host ABI offsets");
#endif
#endif
