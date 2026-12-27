/* SPDX-License-Identifier: Apache-2.0
 * Uses the library from C only. `model` is a plain copy of the ground dug by brute force; the
 * library must agree with it on every voxel. */
#include "voxel_dig.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

#ifdef VX_TEST_PANIC
VxResult vx_test_panic(VxWorld world);
#endif

/* 2 x 2 x 2 chunks around the origin, so negative coordinates and chunk edges are covered. */
enum { HALF = 64, SIDE = 128, CHUNKS = 8 };
static const VxWorldDesc ground = {sizeof(VxWorldDesc), 0, {-1, -1, -1}, {1, 1, 1}, 20, 4, -50, 0};
static VxMaterial model[SIDE][SIDE][SIDE]; /* z, y, x */
static VxMaterial chunk_voxels[VX_CHUNK_VOXELS];
static VxMaterial before[CHUNKS][VX_CHUNK_VOXELS];

static uint32_t random_state = 12345;
static uint32_t random_below(uint32_t n) {
    random_state ^= random_state << 13; random_state ^= random_state >> 17; random_state ^= random_state << 5;
    return random_state % n;
}

static void model_reset(void) {
    for (int z = 0; z < SIDE; ++z)
        for (int y = 0; y < SIDE; ++y)
            for (int x = 0; x < SIDE; ++x) {
                const int v = z - HALF;
                model[z][y][x] = v >= 20 ? VX_AIR : v >= 4 ? VX_SOIL : v >= -50 ? VX_ROCK : VX_BEDROCK;
            }
}

static VxDigResult model_dig(const int64_t c[3], int64_t r) {
    VxDigResult out;
    memset(&out, 0, sizeof out);
    int touched[CHUNKS] = {0}, any = 0;
    for (int z = 0; z < SIDE; ++z)
        for (int y = 0; y < SIDE; ++y)
            for (int x = 0; x < SIDE; ++x) {
                const int v[3] = {x - HALF, y - HALF, z - HALF};
                int64_t d2 = 0;
                for (int k = 0; k < 3; ++k) {
                    const int64_t d = (int64_t)v[k] * VX_FIXED_ONE + VX_FIXED_ONE / 2 - c[k];
                    d2 += d * d;
                }
                VxMaterial* m = &model[z][y][x];
                if (d2 > r * r || *m == VX_AIR || *m == VX_BEDROCK) continue;
                ++out.removed[*m];
                *m = VX_AIR;
                touched[(z >= HALF) * 4 + (y >= HALF) * 2 + (x >= HALF)] = 1;
                for (int k = 0; k < 3; ++k) {
                    if (!any || v[k] < out.voxel_min[k]) out.voxel_min[k] = v[k];
                    if (!any || v[k] > out.voxel_max[k]) out.voxel_max[k] = v[k];
                }
                any = 1;
            }
    for (int i = 0; i < CHUNKS; ++i) out.chunks_touched += (uint32_t)touched[i];
    return out;
}

static void chunk_of(int i, int32_t c[3]) { c[0] = (i & 1) - 1; c[1] = (i >> 1 & 1) - 1; c[2] = (i >> 2) - 1; }

static void check_equals_model(VxWorld w) {
    for (int i = 0; i < CHUNKS; ++i) {
        int32_t c[3];
        chunk_of(i, c);
        CHECK(vx_world_read_chunk(w, c, chunk_voxels, VX_CHUNK_VOXELS) == VX_OK);
        for (int z = 0; z < 64; ++z)
            for (int y = 0; y < 64; ++y)
                CHECK(memcmp(&chunk_voxels[z * 4096 + y * 64],
                             &model[(c[2] + 1) * 64 + z][(c[1] + 1) * 64 + y][(c[0] + 1) * 64],
                             64 * sizeof(VxMaterial)) == 0);
    }
}

static uint64_t hash_of(VxWorld w) {
    uint64_t h = 0;
    CHECK(vx_world_hash(w, &h) == VX_OK);
    return h;
}

static VxWorld new_world(void) {
    VxWorld w = 0;
    CHECK(vx_world_create(&ground, &w) == VX_OK && w != 0);
    return w;
}

static uint8_t* save_world(VxWorld w, size_t* size) {
    CHECK(vx_world_save(w, NULL, 0, size) == VX_ERROR_BUFFER_SIZE && *size > 0);
    uint8_t* bytes = malloc(*size); /* exactly the size asked for, so ASan sees one byte too many */
    CHECK(bytes);
    size_t again = 0;
    CHECK(vx_world_save(w, bytes, *size - 1, &again) == VX_ERROR_BUFFER_SIZE && again == *size);
    CHECK(vx_world_save(w, bytes, *size, &again) == VX_OK && again == *size);
    return bytes;
}

static void test_dig_and_read(void) {
    const VxWorld w = new_world();
    model_reset();
    check_equals_model(w);

    /* Radius 2 around a voxel's centre holds 33 voxel centres. */
    const int64_t at[3] = {128, 128, 128};
    VxDigResult r;
    CHECK(vx_world_dig_sphere(w, at, 2 * VX_FIXED_ONE, &r) == VX_OK);
    CHECK(r.removed[VX_ROCK] == 33 && r.removed[VX_SOIL] == 0 && r.chunks_touched == 8);
    const VxDigResult first = model_dig(at, 2 * VX_FIXED_ONE);
    CHECK(memcmp(&r, &first, sizeof r) == 0);
    CHECK(vx_world_dig_sphere(w, at, 2 * VX_FIXED_ONE, &r) == VX_OK); /* already empty */
    const VxDigResult nothing = {{0}, 0, {0}, {0}};
    CHECK(memcmp(&r, &nothing, sizeof r) == 0);

    for (int i = 0; i < 60; ++i) {
        const int64_t radius = 1 + (int64_t)random_below(14 * VX_FIXED_ONE);
        int64_t c[3];
        for (int k = 0; k < 3; ++k) c[k] = (int64_t)random_below(96 * VX_FIXED_ONE) - 48 * VX_FIXED_ONE;
        const VxDigResult expected = model_dig(c, radius);
        CHECK(vx_world_dig_sphere(w, c, radius, &r) == VX_OK);
        CHECK(memcmp(&r, &expected, sizeof r) == 0);
    }
    check_equals_model(w);
    CHECK(vx_world_destroy(w) == VX_OK);
}

static void test_changes(void) {
    const VxWorld w = new_world();
    VxCursor a = 0, b = 0;
    CHECK(vx_cursor_create(w, &a) == VX_OK && vx_cursor_create(w, &b) == VX_OK && a != b);
    VxChunkChange changes[CHUNKS];
    uint32_t count = 0, more = 0, total = 0;
    do { /* a new cursor lists every chunk, here three at a time */
        CHECK(vx_cursor_next(a, changes, 3, &count, &more) == VX_OK && count <= 3);
        for (uint32_t i = 0; i < count; ++i) CHECK(changes[i].whole == 1 && changes[i].bricks[7] == UINT64_MAX);
        total += count;
    } while (more);
    CHECK(total == CHUNKS);
    CHECK(vx_cursor_next(a, changes, CHUNKS, &count, &more) == VX_OK && count == 0 && more == 0);

    for (int i = 0; i < CHUNKS; ++i) {
        int32_t c[3];
        chunk_of(i, c);
        CHECK(vx_world_read_chunk(w, c, before[i], VX_CHUNK_VOXELS) == VX_OK);
    }
    const int64_t at[2][3] = {{0, 0, 0}, {30 * 256, 5 * 256, 18 * 256}};
    for (int i = 0; i < 2; ++i) CHECK(vx_world_dig_sphere(w, at[i], 5 * VX_FIXED_ONE, NULL) == VX_OK);
    CHECK(vx_cursor_next(a, changes, CHUNKS, &count, &more) == VX_OK && more == 0);

    /* The bricks reported are exactly those whose voxels differ. */
    uint64_t reported[CHUNKS][8] = {{0}};
    for (uint32_t i = 0; i < count; ++i) {
        const int32_t* c = changes[i].chunk;
        CHECK(changes[i].whole == 0);
        memcpy(reported[(c[2] + 1) * 4 + (c[1] + 1) * 2 + c[0] + 1], changes[i].bricks, sizeof reported[0]);
    }
    for (int i = 0; i < CHUNKS; ++i) {
        int32_t c[3];
        uint64_t differ[8] = {0};
        chunk_of(i, c);
        CHECK(vx_world_read_chunk(w, c, chunk_voxels, VX_CHUNK_VOXELS) == VX_OK);
        for (int v = 0; v < VX_CHUNK_VOXELS; ++v)
            if (chunk_voxels[v] != before[i][v]) {
                const int brick = (v % 64) / 8 + (v / 64 % 64) / 8 * 8 + (v / 4096) / 8 * 64;
                differ[brick / 64] |= UINT64_C(1) << (brick % 64);
            }
        CHECK(memcmp(differ, reported[i], sizeof differ) == 0);
    }
    CHECK(vx_cursor_next(b, changes, CHUNKS, &count, &more) == VX_OK && count == CHUNKS); /* its own place */

    CHECK(vx_cursor_destroy(a) == VX_OK && vx_cursor_destroy(a) == VX_ERROR_HANDLE);
    CHECK(vx_world_destroy(w) == VX_OK);
    CHECK(vx_cursor_next(b, changes, CHUNKS, &count, &more) == VX_ERROR_HANDLE);
    CHECK(vx_cursor_destroy(b) == VX_ERROR_HANDLE);
}

static void test_save_and_load(void) {
    const VxWorld w = new_world();
    const int64_t at[3][3] = {{0, 0, 0}, {-9000, 4000, 3000}, {700, -300, -13000}};
    for (int i = 0; i < 3; ++i) CHECK(vx_world_dig_sphere(w, at[i], 2000, NULL) == VX_OK);
    size_t size = 0;
    uint8_t* bytes = save_world(w, &size);
    VxWorld copy = 0;
    CHECK(vx_world_load(bytes, size, &copy) == VX_OK && copy != w);
    CHECK(hash_of(copy) == hash_of(w));
    size_t size2 = 0;
    uint8_t* bytes2 = save_world(copy, &size2);
    CHECK(size2 == size && memcmp(bytes, bytes2, size) == 0);

    /* A loaded world digs like the original, and neither changes the other. */
    const uint64_t old = hash_of(w);
    CHECK(vx_world_dig_sphere(copy, at[0], 4000, NULL) == VX_OK);
    CHECK(hash_of(w) == old && hash_of(copy) != old);
    CHECK(vx_world_dig_sphere(w, at[0], 4000, NULL) == VX_OK && hash_of(w) == hash_of(copy));

    /* Damaged saves are refused or load as some valid world; they never crash. */
    VxWorld bad = 77;
    for (size_t n = 0; n < size; n += n < 200 ? 1 : 997) {
        uint8_t* cut = malloc(n ? n : 1);
        CHECK(cut);
        memcpy(cut, bytes, n);
        CHECK(vx_world_load(cut, n, &bad) == VX_ERROR_CORRUPT && bad == 77);
        free(cut);
    }
    int refused = 0, loaded = 0;
    for (int i = 0; i < 400; ++i) {
        const size_t where = i < 120 ? (size_t)i : random_below((uint32_t)size);
        const uint8_t good = bytes2[where];
        bytes2[where] ^= (uint8_t)(1u << random_below(8));
        const VxResult r = vx_world_load(bytes2, size, &bad);
        CHECK(r == VX_OK || r == VX_ERROR_CORRUPT);
        if (r == VX_OK) { ++loaded; CHECK(where < 48 && vx_world_destroy(bad) == VX_OK); } else ++refused;
        bytes2[where] = good;
    }
    CHECK(refused > 300);
    printf("  damaged saves: %d refused, %d loaded as other valid ground\n", refused, loaded);
    free(bytes);
    free(bytes2);
    CHECK(vx_world_destroy(w) == VX_OK && vx_world_destroy(copy) == VX_OK);
}

static void test_refusals(void) {
    const VxWorld w = new_world();
    const uint64_t untouched = hash_of(w);
    const int64_t inside[3] = {0, 0, 0}, edge[3] = {63 * 256, 0, 0}, far_away[3] = {INT64_MAX, INT64_MIN, 0};
    const int32_t chunk[3] = {0, 0, 0}, no_chunk[3] = {1, 0, 0}, wild[3] = {INT32_MIN, INT32_MAX, 0};
    VxDigResult r;
    memset(&r, 0x5a, sizeof r);
    const VxDigResult kept = r;
    CHECK(vx_world_dig_sphere(w, edge, 3 * 256, &r) == VX_ERROR_OUTSIDE);
    CHECK(vx_world_dig_sphere(w, far_away, 256, &r) == VX_ERROR_OUTSIDE);
    CHECK(vx_world_dig_sphere(w, inside, INT64_MAX, &r) == VX_ERROR_OUTSIDE);
    CHECK(vx_world_dig_sphere(w, inside, -1, &r) == VX_ERROR_ARGUMENT);
    CHECK(vx_world_dig_sphere(w, NULL, 256, &r) == VX_ERROR_ARGUMENT);
    CHECK(vx_world_dig_sphere(0, inside, 256, &r) == VX_ERROR_HANDLE);
    CHECK(vx_world_dig_sphere(w + 1000, inside, 256, &r) == VX_ERROR_HANDLE);
    CHECK(memcmp(&r, &kept, sizeof r) == 0 && hash_of(w) == untouched);

    CHECK(vx_world_read_chunk(w, no_chunk, chunk_voxels, VX_CHUNK_VOXELS) == VX_ERROR_OUTSIDE);
    CHECK(vx_world_read_chunk(w, wild, chunk_voxels, VX_CHUNK_VOXELS) == VX_ERROR_OUTSIDE);
    CHECK(vx_world_read_chunk(w, chunk, chunk_voxels, VX_CHUNK_VOXELS - 1) == VX_ERROR_BUFFER_SIZE);
    CHECK(vx_world_read_chunk(w, chunk, NULL, VX_CHUNK_VOXELS) == VX_ERROR_ARGUMENT);
    CHECK(vx_world_hash(w, NULL) == VX_ERROR_ARGUMENT && vx_world_save(w, NULL, 0, NULL) == VX_ERROR_ARGUMENT);

    VxWorld out = 77;
    VxWorldDesc d = ground;
    CHECK(vx_world_create(NULL, &out) == VX_ERROR_ARGUMENT && vx_world_create(&d, NULL) == VX_ERROR_ARGUMENT);
    d.struct_size = 4; CHECK(vx_world_create(&d, &out) == VX_ERROR_ARGUMENT);
    d = ground; d.reserved = 1; CHECK(vx_world_create(&d, &out) == VX_ERROR_ARGUMENT);
    d = ground; d.chunk_max[1] = -1; CHECK(vx_world_create(&d, &out) == VX_ERROR_ARGUMENT);
    d = ground; d.chunk_min[0] = INT32_MIN; CHECK(vx_world_create(&d, &out) == VX_ERROR_ARGUMENT);
    d = ground; d.chunk_max[0] = d.chunk_max[1] = d.chunk_max[2] = 60000; CHECK(vx_world_create(&d, &out) == VX_ERROR_ARGUMENT);
    d = ground; d.rock_z = 21; CHECK(vx_world_create(&d, &out) == VX_ERROR_ARGUMENT);
    CHECK(out == 77);
    CHECK(vx_world_destroy(w) == VX_OK && vx_world_destroy(w) == VX_ERROR_HANDLE && vx_world_destroy(0) == VX_ERROR_HANDLE);
}

/* Digs only remove, so any order of the same digs ends in the same world. */
enum { DIGGERS = 4, DIGS = 60 };
static int64_t dig_at[DIGGERS * DIGS][3];
static VxWorld shared;
static void* digger(void* arg) {
    for (int i = (int)(intptr_t)arg; i < DIGGERS * DIGS; i += DIGGERS)
        CHECK(vx_world_dig_sphere(shared, dig_at[i], 5 * VX_FIXED_ONE, NULL) == VX_OK);
    return NULL;
}
static void* reader(void* arg) {
    (void)arg;
    VxMaterial* mine = malloc(VX_CHUNK_VOXELS * sizeof *mine);
    VxCursor cursor = 0;
    CHECK(mine && vx_cursor_create(shared, &cursor) == VX_OK);
    for (int round = 0; round < 60; ++round) {
        VxChunkChange changes[CHUNKS];
        uint32_t count = 0, more = 0;
        CHECK(vx_cursor_next(cursor, changes, CHUNKS, &count, &more) == VX_OK);
        for (uint32_t i = 0; i < count; ++i)
            CHECK(vx_world_read_chunk(shared, changes[i].chunk, mine, VX_CHUNK_VOXELS) == VX_OK);
    }
    CHECK(vx_cursor_destroy(cursor) == VX_OK);
    free(mine);
    return NULL;
}
static void test_threads(void) {
    for (int i = 0; i < DIGGERS * DIGS; ++i)
        for (int k = 0; k < 3; ++k) dig_at[i][k] = (int64_t)random_below(100 * VX_FIXED_ONE) - 50 * VX_FIXED_ONE;
    const VxWorld alone = new_world();
    for (int i = 0; i < DIGGERS * DIGS; ++i) CHECK(vx_world_dig_sphere(alone, dig_at[i], 5 * VX_FIXED_ONE, NULL) == VX_OK);
    shared = new_world();
    pthread_t threads[DIGGERS + 2];
    for (int i = 0; i < DIGGERS + 2; ++i)
        CHECK(pthread_create(&threads[i], NULL, i < DIGGERS ? digger : reader, (void*)(intptr_t)i) == 0);
    for (int i = 0; i < DIGGERS + 2; ++i) CHECK(pthread_join(threads[i], NULL) == 0);
    CHECK(hash_of(shared) == hash_of(alone));
    CHECK(vx_world_destroy(alone) == VX_OK && vx_world_destroy(shared) == VX_OK);
}

static void test_panic(void) {
#ifdef VX_TEST_PANIC
    const VxWorld w = new_world(), other = new_world();
    const int64_t at[3] = {0, 0, 0};
    CHECK(vx_test_panic(w) == VX_ERROR_INTERNAL);
    CHECK(vx_world_dig_sphere(w, at, 256, NULL) == VX_ERROR_INTERNAL); /* this world stays refused */
    CHECK(vx_world_dig_sphere(other, at, 256, NULL) == VX_OK);         /* the rest carries on */
    CHECK(vx_world_destroy(w) == VX_OK && vx_world_destroy(other) == VX_OK);
#endif
}

int main(void) {
    CHECK(vx_abi_version() == VX_ABI_VERSION);
    test_dig_and_read();
    test_changes();
    test_save_and_load();
    test_refusals();
    test_threads();
    test_panic();
    puts("PASS voxel_dig_test");
    return 0;
}
