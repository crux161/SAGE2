/* SPDX-License-Identifier: Apache-2.0
 *
 * A diggable block of ground made of cube voxels. Trial interface: nothing in SAGE2 uses it.
 * It names no implementation, so another store can stand behind it.
 *
 * Voxel v spans [v, v + 1) on each axis, and z points up. A chunk is 64 voxels on each edge.
 * Positions and radii are integers in 1/256 voxel, so a dig gives the same result on every
 * machine. The caller chooses how large a voxel is.
 *
 * Handles are plain numbers, never reused. A stale, zero or wrong handle returns VX_ERROR_HANDLE.
 * All memory passed in belongs to the caller and is not kept. When a call fails, its outputs are
 * untouched unless stated otherwise. Every function may be called from any thread; digs in one
 * world take turns, in the order they arrive. A read during a dig sees each chunk as it was
 * before or after that dig, never half dug.
 */
#ifndef VOXEL_DIG_H
#define VOXEL_DIG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#  define VX_STATIC_ASSERT static_assert
#else
#  define VX_STATIC_ASSERT _Static_assert
#endif

#define VX_ABI_VERSION UINT32_C(1)

#define VX_CHUNK_EDGE   64
#define VX_CHUNK_VOXELS (64 * 64 * 64)
#define VX_FIXED_ONE    256
#define VX_MAX_CHUNKS   UINT32_C(16384)

typedef uint32_t VxResult;
#define VX_OK                 UINT32_C(0)
#define VX_ERROR_ARGUMENT     UINT32_C(1) /* null pointer, wrong struct_size, bad extent or value */
#define VX_ERROR_HANDLE       UINT32_C(2)
#define VX_ERROR_OUTSIDE      UINT32_C(3) /* the dig or chunk leaves the world; nothing changed */
#define VX_ERROR_BUFFER_SIZE  UINT32_C(4)
#define VX_ERROR_CORRUPT      UINT32_C(5) /* these bytes are not a complete saved world */
#define VX_ERROR_INTERNAL     UINT32_C(6) /* a bug inside the library, which stopped the call */

typedef uint16_t VxMaterial;
#define VX_AIR            0
#define VX_SOIL           1
#define VX_ROCK           2
#define VX_BEDROCK        3 /* cannot be dug */
#define VX_MATERIAL_COUNT 4

typedef uint64_t VxWorld;
typedef uint64_t VxCursor;

/* Flat ground: soil on rock on bedrock, air above. */
typedef struct VxWorldDesc {
    uint32_t struct_size;
    uint32_t reserved;     /* 0 */
    int32_t chunk_min[3];  /* inclusive */
    int32_t chunk_max[3];  /* exclusive; at most VX_MAX_CHUNKS chunks in all */
    int32_t ground_z;      /* first air voxel above the ground */
    int32_t rock_z;        /* first soil voxel, at most ground_z */
    int32_t bedrock_z;     /* first rock voxel, at most rock_z */
    int32_t reserved2;     /* 0 */
} VxWorldDesc;

typedef struct VxDigResult {
    uint32_t removed[VX_MATERIAL_COUNT]; /* voxels dug, by material */
    uint32_t chunks_touched;
    int32_t voxel_min[3];                /* bounds of the change, inclusive; */
    int32_t voxel_max[3];                /* all zero when nothing changed */
} VxDigResult;

typedef struct VxChunkChange {
    int32_t chunk[3];
    uint32_t whole;     /* 1: read the whole chunk; bricks is then all ones */
    uint64_t bricks[8]; /* bit s of word s / 64: brick s = x + 8 y + 64 z changed (8 voxels per edge) */
} VxChunkChange;

VX_STATIC_ASSERT(sizeof(VxWorldDesc) == 48, "VxWorldDesc layout");
VX_STATIC_ASSERT(sizeof(VxDigResult) == 44, "VxDigResult layout");
VX_STATIC_ASSERT(sizeof(VxChunkChange) == 80, "VxChunkChange layout");

uint32_t vx_abi_version(void);

VxResult vx_world_create(const VxWorldDesc* desc, VxWorld* out_world);
VxResult vx_world_destroy(VxWorld world); /* also ends its cursors */

/* Removes every voxel whose centre lies in the sphere, except bedrock. out_result may be null. */
VxResult vx_world_dig_sphere(VxWorld world, const int64_t center[3], int64_t radius, VxDigResult* out_result);

/* Copies one chunk, x fastest, then y, then z. voxel_count must be VX_CHUNK_VOXELS. */
VxResult vx_world_read_chunk(VxWorld world, const int32_t chunk[3], VxMaterial* out_voxels, size_t voxel_count);

/* A cursor remembers what one reader has seen. A new one starts by listing every chunk. */
VxResult vx_cursor_create(VxWorld world, VxCursor* out_cursor);
VxResult vx_cursor_destroy(VxCursor cursor);
/* Lists up to capacity changed chunks, each once, and moves on. out_more is 1 if some remain. */
VxResult vx_cursor_next(VxCursor cursor, VxChunkChange* out_changes, uint32_t capacity,
                        uint32_t* out_count, uint32_t* out_more);

/* Writes the ground's description and every dug chunk. Always sets out_size to the size needed;
 * with too little capacity it returns VX_ERROR_BUFFER_SIZE and writes no bytes. */
VxResult vx_world_save(VxWorld world, uint8_t* out_bytes, size_t capacity, size_t* out_size);
VxResult vx_world_load(const uint8_t* bytes, size_t size, VxWorld* out_world);

/* A number for the exact contents, equal on every machine for equal worlds. */
VxResult vx_world_hash(VxWorld world, uint64_t* out_hash);

#ifdef __cplusplus
}
#endif
#endif
