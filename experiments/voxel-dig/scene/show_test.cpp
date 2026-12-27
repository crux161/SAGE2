// SPDX-License-Identifier: Apache-2.0
// Trial step 3: dug chunks become SAGE2 triangles and SAGE2's own Jolt colliders, and the two agree
// with the voxels. A ball dropped into the hole lands on its floor, and falls on when it is dug deeper.
// With an argument, also writes the triangles of a block of ground for a picture.
#include "chunk_mesh.hpp"
#include "physics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

namespace {
using namespace dig;
using sage2::math::Vec3;
constexpr float kVoxel = 0.1f, kChunk = kVoxel * VX_CHUNK_EDGE;
constexpr int kHalf = 64, kGround = 20; // 2 x 2 x 2 chunks about the origin
constexpr float kRadius = 0.25f; // the ball

struct Chunks { // what a host keeps per chunk
    std::map<Coord, ChunkMesh> meshes;
    std::map<Coord, std::uint64_t> colliders;
};

VxMaterial material(const Snapshot& s, int x, int y, int z) { // solid outside, as the mesher has it
    if (std::min({x, y, z}) < -kHalf || std::max({x, y, z}) >= kHalf) return VX_BEDROCK;
    const Voxels* v = s.find({x < 0 ? -1 : 0, y < 0 ? -1 : 0, z < 0 ? -1 : 0});
    CHECK(v);
    return (*v)[static_cast<std::size_t>(((z & 63) * 64 + (y & 63)) * 64 + (x & 63))];
}

Vec3 origin_of(const Coord& c) {
    return to_engine(static_cast<float>(c[0]) * kChunk, static_cast<float>(c[1]) * kChunk, static_cast<float>(c[2]) * kChunk);
}

void rebuild(VxWorld world, const std::vector<Coord>& which, Chunks& chunks, sage2::PhysicsWorld& physics) {
    Snapshot snapshot{world};
    for (const auto& c : which) CHECK(snapshot.load(c));
    for (const auto& c : which) {
        ChunkMesh mesh = build_mesh(snapshot, c, kVoxel);
        const auto old = chunks.colliders.find(c);
        if (old != chunks.colliders.end()) { physics.remove_static(old->second); chunks.colliders.erase(old); }
        if (!mesh.soup.empty()) {
            const auto shape = sage2::PhysicsWorld::build_mesh_shape(mesh.soup);
            CHECK(shape);
            const Vec3 o = origin_of(c);
            const auto id = physics.add_static(shape, {o.x, o.y, o.z});
            CHECK(id);
            chunks.colliders[c] = id;
        }
        chunks.meshes[c] = std::move(mesh);
    }
}

std::vector<Coord> all_chunks() {
    std::vector<Coord> out;
    for (int i = 0; i < 8; ++i) out.push_back({(i & 1) - 1, (i >> 1 & 1) - 1, (i >> 2) - 1});
    return out;
}

Snapshot whole(VxWorld world) {
    Snapshot s{world};
    for (const auto& c : all_chunks()) CHECK(s.load(c));
    return s;
}

// Every uncovered voxel face is covered once, by triangles of its material that face outwards.
void check_mesh(const Snapshot& voxels, const Chunks& chunks) {
    constexpr int dirs[6][3] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
    std::size_t triangles = 0, faces = 0;
    for (const auto& [c, mesh] : chunks.meshes) {
        double want[6][VX_MATERIAL_COUNT]{}, have[6][VX_MATERIAL_COUNT]{};
        for (int z = 0; z < 64; ++z) for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
            const int p[3] = {c[0] * 64 + x, c[1] * 64 + y, c[2] * 64 + z};
            const VxMaterial m = material(voxels, p[0], p[1], p[2]);
            if (m == VX_AIR) continue;
            for (int k = 0; k < 6; ++k)
                if (material(voxels, p[0] + dirs[k][0], p[1] + dirs[k][1], p[2] + dirs[k][2]) == VX_AIR) { want[k][m] += 1; ++faces; }
        }
        for (const auto& t : mesh.triangles) {
            const Vec3 a{t.v0[0], t.v0[1], t.v0[2]}, b{t.v1[0], t.v1[1], t.v1[2]}, d{t.v2[0], t.v2[1], t.v2[2]};
            const Vec3 n = sage2::math::cross(b - a, d - a);
            const float area = 0.5f * sage2::math::length(n);
            CHECK(area > 0 && std::abs(n.x * t.n0[0] + n.y * t.n0[1] + n.z * t.n0[2] - 2 * area) < 1e-5f);
            bool found = false;
            for (int k = 0; k < 6; ++k) {
                const Vec3 e = to_engine(static_cast<float>(dirs[k][0]), static_cast<float>(dirs[k][1]), static_cast<float>(dirs[k][2]));
                if (e.x * t.n0[0] + e.y * t.n0[1] + e.z * t.n0[2] < 0.5f) continue;
                have[k][static_cast<int>(t.v0[3])] += double{area} / (double{kVoxel} * kVoxel);
                found = true;
            }
            CHECK(found);
        }
        for (int k = 0; k < 6; ++k) for (int m = 0; m < VX_MATERIAL_COUNT; ++m) CHECK(std::abs(want[k][m] - have[k][m]) < 0.01 + want[k][m] * 1e-5);
        CHECK(mesh.soup.size() == mesh.triangles.size() * 3);
        triangles += mesh.triangles.size();
    }
    std::printf("  mesh: %zu uncovered voxel faces in %zu triangles, all accounted for\n", faces, triangles);
}

// Walks the voxels along a ray in engine space. Returns the distance to the first solid one, or -1.
float walk(const Snapshot& voxels, Vec3 from, Vec3 dir, float max) {
    const double o[3] = {from.x / double{kVoxel}, -from.z / double{kVoxel}, from.y / double{kVoxel}}, d[3] = {dir.x, -dir.z, dir.y};
    int cell[3];
    for (int k = 0; k < 3; ++k) cell[k] = static_cast<int>(std::floor(o[k]));
    double t = 0;
    while (t * double{kVoxel} < double{max}) {
        double best = 1e30; int axis = 0;
        for (int k = 0; k < 3; ++k) {
            if (d[k] == 0) continue;
            const double edge = (cell[k] + (d[k] > 0 ? 1 : 0) - o[k]) / d[k];
            if (edge < best) { best = edge; axis = k; }
        }
        t = best;
        cell[axis] += d[axis] > 0 ? 1 : -1;
        if (cell[axis] < -kHalf || cell[axis] >= kHalf) return -1; // left the world
        if (material(voxels, cell[0], cell[1], cell[2]) != VX_AIR) return static_cast<float>(t * double{kVoxel});
    }
    return -1;
}

void check_colliders(const Snapshot& voxels, const Chunks& chunks, const sage2::PhysicsWorld& physics) {
    std::map<Coord, sage2::render::BvhMesh> trees; // what SAGE2 traces for the picture
    for (const auto& [c, m] : chunks.meshes) if (!m.triangles.empty()) trees[c] = sage2::render::build_bvh(m.triangles);
    std::mt19937 random{7};
    std::uniform_real_distribution<float> unit{-1, 1};
    int hits = 0, misses = 0;
    for (int i = 0; i < 20000; ++i) {
        // From the open air above the ground or in the hole, in any direction.
        const Vec3 from = to_engine(unit(random) * (i % 2 ? 6.0f : 1.0f), unit(random) * (i % 2 ? 6.0f : 1.0f), 1.0f + (unit(random) + 1) * 1.5f);
        if (material(voxels, static_cast<int>(std::floor(from.x / kVoxel)), static_cast<int>(std::floor(-from.z / kVoxel)), static_cast<int>(std::floor(from.y / kVoxel))) != VX_AIR) continue;
        Vec3 dir{unit(random), unit(random), unit(random)};
        const float len = sage2::math::length(dir);
        if (len < 0.1f) continue;
        dir = dir * (1 / len);
        const float want = walk(voxels, from, dir, 20);
        sage2::PhysicsWorld::RayHit hit{};
        const bool got = physics.raycast({from.x, from.y, from.z}, dir, 20, hit);
        if (got && hit.entity != SAGE2_INVALID_ENTITY) continue; // a ball is in the way
        float drawn = 1e30f;
        for (const auto& [c, tree] : trees) {
            const auto h = sage2::render::trace_bvh_cpu(tree, from - origin_of(c), dir, 20);
            if (h.hit) drawn = std::min(drawn, h.t);
        }
        if (want < 0) { CHECK(!got && drawn > 1e29f); ++misses; continue; }
        CHECK(got && std::abs(hit.distance - want) < 2e-3f && std::abs(drawn - want) < 2e-3f);
        ++hits;
    }
    CHECK(hits > 5000 && misses > 100);
    std::printf("  rays: %d hits and %d misses agree between the voxels, the collider and the mesh\n", hits, misses);
}

int floor_under(const Snapshot& voxels, int x, int y) { // first air voxel above the ground below z = kGround
    int z = kGround;
    while (material(voxels, x, y, z - 1) == VX_AIR) --z;
    return z;
}
} // namespace

int main(int argc, char** argv) {
    const VxWorldDesc ground{sizeof(VxWorldDesc), 0, {-1, -1, -1}, {1, 1, 1}, kGround, 4, -50, 0};
    VxWorld world = 0;
    CHECK(vx_world_create(&ground, &world) == VX_OK);
    sage2::GenerationSource generations;
    sage2::Scene scene{generations, 16};
    sage2::PhysicsWorld physics;
    Chunks chunks;
    rebuild(world, all_chunks(), chunks, physics);

    // Two balls: one over the hole to be dug where four chunks meet, one on whole ground.
    Sage2Entity ball[2];
    Sage2PhysicsBodyDesc desc{};
    desc.shape_type = SAGE2_SHAPE_SPHERE; desc.motion_type = SAGE2_MOTION_DYNAMIC;
    desc.half_extents = {kRadius, 0, 0}; desc.mass = 5; desc.friction = 0.6f; desc.linear_damping = desc.angular_damping = 0.3f;
    for (int i = 0; i < 2; ++i) {
        const auto e = scene.create();
        CHECK(e);
        ball[i] = *e;
        sage2::Transform at = sage2::identity_transform;
        const Vec3 p = to_engine(i ? 4.0f : 0.0f, 0, 4.0f);
        at.position = {p.x, p.y, p.z};
        CHECK(scene.set_transform(ball[i], at));
        CHECK(physics.add_body(scene, ball[i], desc));
    }
    const auto settle = [&] { for (int i = 0; i < 360; ++i) CHECK(physics.step(scene, 1.0f / 60)); };
    const auto height = [&](int i) { return scene.transform(ball[i])->position.y; };
    const auto dig_at = [&](std::int64_t x, std::int64_t y, std::int64_t z, std::int64_t r) {
        const std::int64_t c[3] = {x * 256, y * 256, z * 256};
        VxDigResult dug;
        CHECK(vx_world_dig_sphere(world, c, r * 256, &dug) == VX_OK);
        const auto which = chunks_to_rebuild(dug);
        rebuild(world, which, chunks, physics);
        return which.size();
    };

    CHECK(dig_at(0, 0, kGround, 10) == 4); // 1 m radius, where four chunks meet
    {
        const Snapshot voxels = whole(world);
        check_mesh(voxels, chunks);
        check_colliders(voxels, chunks, physics);
        settle();
        const float floor = static_cast<float>(floor_under(voxels, 0, 0)) * kVoxel;
        CHECK(floor < 1.05f); // the ground was at 2 m
        std::printf("  ball: rests %.3f m above the hole's floor at %.1f m; the other on whole ground at %.3f m\n",
                    height(0) - floor, floor, height(1) - kGround * kVoxel);
        CHECK(std::abs(height(0) - floor - kRadius) < 0.03f && std::abs(height(1) - kGround * kVoxel - kRadius) < 0.03f);
    }
    // Dig under the resting ball: it must follow the new floor, and the untouched one must stay.
    CHECK(dig_at(0, 0, 8, 10) == 8);
    settle();
    {
        const Snapshot voxels = whole(world);
        const float floor = static_cast<float>(floor_under(voxels, 0, 0)) * kVoxel;
        CHECK(floor < 0.0f && std::abs(height(0) - floor - kRadius) < 0.03f);
        CHECK(std::abs(height(1) - kGround * kVoxel - kRadius) < 0.03f);
        std::printf("  dug deeper: the ball fell to the new floor at %.1f m\n", floor);
        // More digs, rebuilding only what chunks_to_rebuild names, must equal building everything anew.
        std::mt19937 random{3};
        for (int i = 0; i < 40; ++i) {
            const auto any = [&](int n) { return static_cast<int>(random() % static_cast<unsigned>(2 * n)) - n; };
            (void)dig_at(any(50), any(50), any(50), 2 + static_cast<int>(random() % 9));
        }
        const Snapshot after = whole(world);
        for (const auto& c : all_chunks()) {
            const ChunkMesh fresh = build_mesh(after, c, kVoxel);
            const auto& kept = chunks.meshes[c];
            CHECK(fresh.triangles.size() == kept.triangles.size());
            for (std::size_t i = 0; i < fresh.soup.size(); ++i)
                CHECK(fresh.soup[i].x == kept.soup[i].x && fresh.soup[i].y == kept.soup[i].y && fresh.soup[i].z == kept.soup[i].z);
            for (std::size_t i = 0; i < fresh.triangles.size(); ++i) CHECK(fresh.triangles[i].v0[3] == kept.triangles[i].v0[3]);
        }
        check_mesh(after, chunks);
        check_colliders(after, chunks, physics);
    }
    CHECK(vx_world_destroy(world) == VX_OK);

    if (argc > 1) { // one chunk with a shaft and a cave, cut open at the front
        const VxWorldDesc block{sizeof(VxWorldDesc), 0, {0, -1, 0}, {1, 1, 1}, 46, 30, 3, 0};
        CHECK(vx_world_create(&block, &world) == VX_OK);
        const std::int64_t digs[][4] = {{18, 2, 46, 11}, {22, 2, 34, 9}, {30, 3, 24, 10}, {42, 3, 18, 10}, {46, 36, 48, 13}, {14, 46, 46, 8}};
        for (const auto& d : digs) {
            const std::int64_t c[3] = {d[0] * 256, d[1] * 256, d[2] * 256};
            const VxResult r = vx_world_dig_sphere(world, c, d[3] * 256, nullptr);
            CHECK(r == VX_OK);
        }
        Snapshot s{world};
        CHECK(s.load({0, 0, 0}));
        const ChunkMesh mesh = build_mesh(s, {0, 0, 0}, kVoxel, true);
        std::FILE* f = std::fopen(argv[1], "wb");
        CHECK(f && std::fwrite(mesh.triangles.data(), sizeof(mesh.triangles[0]), mesh.triangles.size(), f) == mesh.triangles.size());
        CHECK(std::fclose(f) == 0 && vx_world_destroy(world) == VX_OK);
    }
    std::puts("PASS show_test");
}
