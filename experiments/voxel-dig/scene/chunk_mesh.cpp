// SPDX-License-Identifier: Apache-2.0
#include "chunk_mesh.hpp"

#include <bit>

namespace dig {
namespace {
constexpr int N = VX_CHUNK_EDGE;
constexpr std::array<Coord, 6> kNeighbours{{{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}}};

int index(int x, int y, int z) { return (z * N + y) * N + x; }
int floor_div(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
} // namespace

bool Snapshot::read(const Coord& chunk) {
    const auto [it, added] = chunks_.try_emplace(chunk);
    if (added) {
        auto voxels = std::make_unique<Voxels>();
        if (vx_world_read_chunk(world_, chunk.data(), voxels->data(), voxels->size()) == VX_OK) it->second = std::move(voxels);
    }
    return it->second != nullptr;
}

bool Snapshot::load(const Coord& c) {
    if (!read(c)) return false;
    for (const auto& n : kNeighbours) (void)read({c[0] + n[0], c[1] + n[1], c[2] + n[2]});
    return true;
}

const Voxels* Snapshot::find(const Coord& chunk) const {
    const auto it = chunks_.find(chunk);
    return it == chunks_.end() ? nullptr : it->second.get();
}

ChunkMesh build_mesh(const Snapshot& snapshot, const Coord& chunk, float voxel_size, bool cut_out) {
    ChunkMesh mesh{chunk, {}, {}};
    const Voxels* own = snapshot.find(chunk);
    if (!own) return mesh;
    const Voxels& voxels = *own;

    // solid[axis][v][u]: bit d is set when the voxel at depth d along the axis is solid, where
    // (u, v) are the next two axes in turn: x -> (y, z), y -> (z, x), z -> (x, y).
    static thread_local std::array<std::array<std::array<std::uint64_t, N>, N>, 3> solid;
    solid = {};
    for (int z = 0; z < N; ++z)
        for (int y = 0; y < N; ++y) {
            const VxMaterial* row = &voxels[static_cast<std::size_t>(index(0, y, z))];
            std::uint64_t bits = 0;
            for (int x = 0; x < N; ++x) bits |= std::uint64_t{row[x] != VX_AIR} << x;
            solid[0][static_cast<std::size_t>(z)][static_cast<std::size_t>(y)] = bits;
            for (std::uint64_t b = bits; b; b &= b - 1) {
                const auto x = static_cast<std::size_t>(std::countr_zero(b));
                solid[1][x][static_cast<std::size_t>(z)] |= std::uint64_t{1} << y;
                solid[2][static_cast<std::size_t>(y)][x] |= std::uint64_t{1} << z;
            }
        }

    static thread_local std::array<std::array<std::uint64_t, N>, N> slices; // [depth][v], bit u
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const std::size_t ua = (axis + 1) % 3, va = (axis + 2) % 3;
        const auto at = [&](int d, int u, int v) {
            int p[3];
            p[axis] = d; p[ua] = u; p[va] = v;
            return static_cast<std::size_t>(index(p[0], p[1], p[2]));
        };
        for (int side = 0; side < 2; ++side) { // 0: faces the negative direction, 1: the positive
            Coord beside = chunk;
            beside[axis] += side ? 1 : -1;
            const Voxels* next = snapshot.find(beside);
            slices = {};
            for (int v = 0; v < N; ++v)
                for (int u = 0; u < N; ++u) {
                    const std::uint64_t s = solid[axis][static_cast<std::size_t>(v)][static_cast<std::size_t>(u)];
                    if (!s) continue;
                    const bool blocked = !cut_out && (!next || (*next)[at(side ? 0 : N - 1, u, v)] != VX_AIR);
                    const std::uint64_t cover = side ? (s >> 1 | std::uint64_t{blocked} << (N - 1)) : (s << 1 | std::uint64_t{blocked});
                    for (std::uint64_t faces = s & ~cover; faces; faces &= faces - 1)
                        slices[static_cast<std::size_t>(std::countr_zero(faces))][static_cast<std::size_t>(v)] |= std::uint64_t{1} << u;
                }
            sage2::math::Vec3 normal{};
            {
                float n[3]{};
                n[axis] = side ? 1.0f : -1.0f;
                normal = to_engine(n[0], n[1], n[2]);
            }
            for (int d = 0; d < N; ++d) {
                auto& rows = slices[static_cast<std::size_t>(d)];
                for (int v = 0; v < N; ++v)
                    while (rows[static_cast<std::size_t>(v)]) {
                        const std::uint64_t row = rows[static_cast<std::size_t>(v)];
                        const int u = std::countr_zero(row);
                        const VxMaterial material = voxels[at(d, u, v)];
                        int w = 1;
                        while (u + w < N && (row >> (u + w) & 1) && voxels[at(d, u + w, v)] == material) ++w;
                        const std::uint64_t mask = (w == N ? ~std::uint64_t{0} : (std::uint64_t{1} << w) - 1) << u;
                        int h = 1;
                        for (; v + h < N && (rows[static_cast<std::size_t>(v + h)] & mask) == mask; ++h) {
                            bool same = true;
                            for (int i = 0; i < w && same; ++i) same = voxels[at(d, u + i, v + h)] == material;
                            if (!same) break;
                        }
                        for (int i = 0; i < h; ++i) rows[static_cast<std::size_t>(v + i)] &= ~mask;

                        const auto corner = [&](int cu, int cv) {
                            float p[3];
                            p[axis] = static_cast<float>(d + side) * voxel_size;
                            p[ua] = static_cast<float>(cu) * voxel_size;
                            p[va] = static_cast<float>(cv) * voxel_size;
                            return to_engine(p[0], p[1], p[2]);
                        };
                        // Counter-clockwise seen from outside.
                        std::array<sage2::math::Vec3, 4> q{corner(u, v), corner(u + w, v), corner(u + w, v + h), corner(u, v + h)};
                        if (!side) std::swap(q[1], q[3]);
                        for (const auto& t : {std::array{q[0], q[1], q[2]}, std::array{q[0], q[2], q[3]}}) {
                            sage2::render::GpuTriangle out{};
                            float* vertex[3] = {out.v0, out.v1, out.v2};
                            float* normals[3] = {out.n0, out.n1, out.n2};
                            for (std::size_t i = 0; i < 3; ++i) {
                                vertex[i][0] = t[i].x; vertex[i][1] = t[i].y; vertex[i][2] = t[i].z; vertex[i][3] = material;
                                normals[i][0] = normal.x; normals[i][1] = normal.y; normals[i][2] = normal.z;
                                mesh.soup.push_back(t[i]);
                            }
                            mesh.triangles.push_back(out);
                        }
                    }
            }
        }
    }
    return mesh;
}

std::vector<Coord> chunks_to_rebuild(const VxDigResult& dug) {
    std::vector<Coord> out;
    if (!dug.chunks_touched) return out;
    Coord lo{}, hi{};
    for (std::size_t k = 0; k < 3; ++k) { lo[k] = floor_div(dug.voxel_min[k] - 1, N); hi[k] = floor_div(dug.voxel_max[k] + 1, N); }
    for (std::int32_t z = lo[2]; z <= hi[2]; ++z)
        for (std::int32_t y = lo[1]; y <= hi[1]; ++y)
            for (std::int32_t x = lo[0]; x <= hi[0]; ++x) out.push_back({x, y, z});
    return out;
}

} // namespace dig
