/* SPDX-License-Identifier: Apache-2.0
 * Trial step 2: one log of 10,000 digs gives the same world every time.
 *   repeat_test write LOG   makes the log
 *   repeat_test replay LOG  replays it twice here, compares with a brute-force copy, prints the hash
 * build.py replays it in two processes as well. EXPECTED_HASH is what macOS arm64 gave; every
 * other machine must give the same. */
#include "voxel_dig.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

enum { DIGS = 10000, RECORD = 16, WIDE = 512, TALL = 128 };
#define EXPECTED_HASH UINT64_C(0xc856349e8da5e73c)

/* 51.2 m x 51.2 m x 12.8 m with 10 cm voxels. */
static const VxWorldDesc ground = {sizeof(VxWorldDesc), 0, {-4, -4, -1}, {4, 4, 1}, 30, 10, -60, 0};
static uint8_t log_bytes[DIGS * RECORD];
static VxMaterial chunk_voxels[VX_CHUNK_VOXELS];

/* A dig in 16 bytes: centre and radius as 32-bit little-endian numbers in 1/256 voxel. */
static void put(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t get(const uint8_t* p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void read_dig(int i, int64_t c[3], int64_t* r) {
    const uint8_t* p = log_bytes + i * RECORD;
    for (int k = 0; k < 3; ++k) c[k] = (int32_t)get(p + 4 * k);
    *r = get(p + 12);
}

static void write_log(const char* path) {
    uint32_t s = 20261227;
    for (int i = 0; i < DIGS; ++i) {
        uint32_t n[4];
        for (int k = 0; k < 4; ++k) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; n[k] = s; }
        /* Radius 0.2 m to 1.5 m; centres anywhere the sphere still fits, near the surface or below. */
        const int32_t r = (int32_t)(2 * 256 + n[3] % (13 * 256)), side = 240 * 256;
        put(log_bytes + i * RECORD, (uint32_t)((int32_t)(n[0] % (2 * (uint32_t)side)) - side));
        put(log_bytes + i * RECORD + 4, (uint32_t)((int32_t)(n[1] % (2 * (uint32_t)side)) - side));
        put(log_bytes + i * RECORD + 8, (uint32_t)((int32_t)(n[2] % (80 * 256)) - 45 * 256));
        put(log_bytes + i * RECORD + 12, (uint32_t)r);
    }
    FILE* f = fopen(path, "wb");
    CHECK(f && fwrite(log_bytes, 1, sizeof log_bytes, f) == sizeof log_bytes && fclose(f) == 0);
}

static uint64_t replay(VxWorld* out, uint64_t removed[VX_MATERIAL_COUNT]) {
    CHECK(vx_world_create(&ground, out) == VX_OK);
    memset(removed, 0, VX_MATERIAL_COUNT * sizeof *removed);
    for (int i = 0; i < DIGS; ++i) {
        int64_t c[3], r;
        VxDigResult result;
        read_dig(i, c, &r);
        CHECK(vx_world_dig_sphere(*out, c, r, &result) == VX_OK);
        for (int m = 0; m < VX_MATERIAL_COUNT; ++m) removed[m] += result.removed[m];
    }
    uint64_t hash = 0;
    CHECK(vx_world_hash(*out, &hash) == VX_OK);
    return hash;
}

static int64_t floor_div(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

static void check_against_copy(VxWorld w, const uint64_t removed[VX_MATERIAL_COUNT]) {
    VxMaterial* copy = malloc((size_t)WIDE * WIDE * TALL * sizeof *copy);
    CHECK(copy);
#define AT(x, y, z) copy[((size_t)((z) + TALL / 2) * WIDE + (size_t)((y) + WIDE / 2)) * WIDE + (size_t)((x) + WIDE / 2)]
    for (int z = -TALL / 2; z < TALL / 2; ++z)
        for (int y = -WIDE / 2; y < WIDE / 2; ++y)
            for (int x = -WIDE / 2; x < WIDE / 2; ++x)
                AT(x, y, z) = z >= 30 ? VX_AIR : z >= 10 ? VX_SOIL : z >= -60 ? VX_ROCK : VX_BEDROCK;
    uint64_t gone[VX_MATERIAL_COUNT] = {0};
    for (int i = 0; i < DIGS; ++i) {
        int64_t c[3], r;
        read_dig(i, c, &r);
        int lo[3], hi[3];
        for (int k = 0; k < 3; ++k) { lo[k] = (int)floor_div(c[k] - r, 256) - 1; hi[k] = (int)floor_div(c[k] + r, 256) + 1; }
        for (int z = lo[2]; z <= hi[2]; ++z)
            for (int y = lo[1]; y <= hi[1]; ++y)
                for (int x = lo[0]; x <= hi[0]; ++x) {
                    if (x < -WIDE / 2 || x >= WIDE / 2 || y < -WIDE / 2 || y >= WIDE / 2 || z < -TALL / 2 || z >= TALL / 2) continue;
                    const int64_t dx = x * 256 + 128 - c[0], dy = y * 256 + 128 - c[1], dz = z * 256 + 128 - c[2];
                    VxMaterial* m = &AT(x, y, z);
                    if (dx * dx + dy * dy + dz * dz > r * r || *m == VX_AIR || *m == VX_BEDROCK) continue;
                    ++gone[*m];
                    *m = VX_AIR;
                }
    }
    CHECK(memcmp(gone, removed, sizeof gone) == 0);
    for (int32_t cz = -1; cz < 1; ++cz)
        for (int32_t cy = -4; cy < 4; ++cy)
            for (int32_t cx = -4; cx < 4; ++cx) {
                const int32_t c[3] = {cx, cy, cz};
                CHECK(vx_world_read_chunk(w, c, chunk_voxels, VX_CHUNK_VOXELS) == VX_OK);
                for (int z = 0; z < 64; ++z)
                    for (int y = 0; y < 64; ++y)
                        CHECK(memcmp(&chunk_voxels[z * 4096 + y * 64], &AT(cx * 64, cy * 64 + y, cz * 64 + z), 64 * sizeof(VxMaterial)) == 0);
            }
#undef AT
    free(copy);
}

int main(int argc, char** argv) {
    CHECK(argc == 3);
    if (strcmp(argv[1], "write") == 0) { write_log(argv[2]); return 0; }
    FILE* f = fopen(argv[2], "rb");
    CHECK(f && fread(log_bytes, 1, sizeof log_bytes, f) == sizeof log_bytes && fgetc(f) == EOF && fclose(f) == 0);

    VxWorld a = 0, b = 0;
    uint64_t removed_a[VX_MATERIAL_COUNT], removed_b[VX_MATERIAL_COUNT];
    const uint64_t hash = replay(&a, removed_a);
    CHECK(replay(&b, removed_b) == hash && memcmp(removed_a, removed_b, sizeof removed_a) == 0);
    check_against_copy(a, removed_a);
    size_t size = 0;
    CHECK(vx_world_save(a, NULL, 0, &size) == VX_ERROR_BUFFER_SIZE);
    CHECK(vx_world_destroy(a) == VX_OK && vx_world_destroy(b) == VX_OK);
    printf("hash %016llx  digs %d  bytes per dig %d  log %zu  voxels removed %llu  saved world %zu\n", (unsigned long long)hash, DIGS,
           RECORD, sizeof log_bytes, (unsigned long long)(removed_a[VX_SOIL] + removed_a[VX_ROCK]), size);
    CHECK(hash == EXPECTED_HASH);
    return 0;
}
