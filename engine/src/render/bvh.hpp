// SPDX-License-Identifier: Apache-2.0
// Laura-inspired 32-byte SAH-binned Linear BVH (also aligned with legacy SAGE
// sage_rt.c 32-byte BVH nodes). Pure C++23, zero exceptions/RTTI, GPU std430 layout.
#pragma once

#include "math.hpp"
#include <cstdint>
#include <span>
#include <vector>

namespace sage2::render {

// std430 — 32 bytes exact. If tri_count == 0, left_or_first is the left child
// node index (and right child is left_or_first + 1); otherwise left_or_first is
// the starting offset into the mesh's triangle index array.
struct alignas(16) BvhNode {
    float bmin[3]{};
    std::uint32_t left_or_first{};
    float bmax[3]{};
    std::uint32_t tri_count{};
};
static_assert(sizeof(BvhNode) == 32);

// std430 — 96 bytes exact. Smooth-normal triangle payload:
// v0.xyz, v1.xyz, v2.xyz = object-space positions; v*.w = uv.x
// n0.xyz, n1.xyz, n2.xyz = object-space smooth normals; n*.w = uv.y
struct alignas(16) GpuTriangle {
    float v0[4]{};
    float v1[4]{};
    float v2[4]{};
    float n0[4]{};
    float n1[4]{};
    float n2[4]{};
};
static_assert(sizeof(GpuTriangle) == 96);

struct BvhMesh {
    std::vector<GpuTriangle> triangles;
    std::vector<BvhNode> nodes;
    std::vector<std::uint32_t> indices;
    math::Vec3 bounds_min{};
    math::Vec3 bounds_max{};
};

struct CpuRayHit {
    bool hit{};
    float t{1e30f};
    math::Vec3 normal{};
    std::uint32_t triangle_index{};
    std::uint32_t aabb_tests{};
    std::uint32_t tri_tests{};
};

// Builds an 8-bin SAH linear BVH for the provided triangles.
// Safe for empty meshes, single triangles, coincident centroids, and deep meshes
// (depth capped to guarantee GPU stack[64] never overflows).
[[nodiscard]] BvhMesh build_bvh(std::vector<GpuTriangle> triangles);

// A rejected candidate must not hide farther triangles in the same primitive.
using CpuHitFilter = bool (*)(const GpuTriangle&, float u, float v, void*) noexcept;
// CPU reference traversal (mirrors shaders/pathtrace.slang) for unit tests.
[[nodiscard]] CpuRayHit trace_bvh_cpu(const BvhMesh& mesh, math::Vec3 origin, math::Vec3 dir,
                                      float t_max = 1e30f, CpuHitFilter filter = nullptr, void* context = nullptr) noexcept;

// Procedural geometry builders for the M1 look-dev showcase (unit-tested, zero asset deps).
[[nodiscard]] std::vector<GpuTriangle> make_uv_sphere(float radius, std::uint32_t stacks = 24,
                                                      std::uint32_t slices = 36);
[[nodiscard]] std::vector<GpuTriangle> make_box(float hx, float hy, float hz);
[[nodiscard]] std::vector<GpuTriangle> make_quad_xz(float hx, float hz);
[[nodiscard]] std::vector<GpuTriangle> make_demo_triangle_3d();

} // namespace sage2::render
