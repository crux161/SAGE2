// SPDX-License-Identifier: Apache-2.0
// Turns chunks of the voxel store into SAGE2 triangles. Knows the store only through voxel_dig.h.
#pragma once

#include "render/bvh.hpp"
#include "voxel_dig.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <vector>

namespace dig {

using Coord = std::array<std::int32_t, 3>;
using Voxels = std::array<VxMaterial, VX_CHUNK_VOXELS>;

// The store is z-up and SAGE2 is y-up: (x, y, z) becomes (x, z, -y), a turn that mirrors nothing.
[[nodiscard]] inline sage2::math::Vec3 to_engine(float x, float y, float z) { return {x, z, -y}; }

struct ChunkMesh {
    Coord chunk{};
    std::vector<sage2::render::GpuTriangle> triangles; // metres, relative to the chunk's origin; uv.x = material
    std::vector<sage2::math::Vec3> soup;               // the same triangles, for the collider
};

// Chunks read once and shared by the meshes that need them.
class Snapshot {
public:
    explicit Snapshot(VxWorld world) : world_{world} {}
    // Reads the chunk and its six neighbours. False if the chunk is not in the world.
    [[nodiscard]] bool load(const Coord& chunk);
    // Puts voxels from elsewhere in the place of a chunk of the world.
    void put(const Coord& chunk, std::unique_ptr<Voxels> voxels) { chunks_[chunk] = std::move(voxels); }
    [[nodiscard]] const Voxels* find(const Coord& chunk) const;
    [[nodiscard]] std::size_t chunks_read() const { return chunks_.size(); }
private:
    bool read(const Coord& chunk);
    VxWorld world_;
    std::map<Coord, std::unique_ptr<Voxels>> chunks_; // null: outside the world
};

// Visible faces, merged into rectangles of one material. The outside of the world counts as solid,
// unless cut_out asks for the chunk as a block cut out of the ground.
[[nodiscard]] ChunkMesh build_mesh(const Snapshot& voxels, const Coord& chunk, float voxel_size, bool cut_out = false);

// Chunks whose mesh can change when voxels in these inclusive bounds change: a face belongs to the
// solid voxel, so digging at a chunk's edge uncovers faces next door.
[[nodiscard]] std::vector<Coord> chunks_to_rebuild(const VxDigResult& dug);

} // namespace dig
