// SPDX-License-Identifier: Apache-2.0
#include "bvh.hpp"
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>

namespace sage2::render {
namespace {

struct Aabb {
    math::Vec3 bmin{FLT_MAX, FLT_MAX, FLT_MAX};
    math::Vec3 bmax{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    void grow(math::Vec3 p) noexcept {
        bmin = math::min3(bmin, p);
        bmax = math::max3(bmax, p);
    }
    void grow_box(const Aabb& other) noexcept {
        if (other.bmin.x > other.bmax.x) return;
        bmin = math::min3(bmin, other.bmin);
        bmax = math::max3(bmax, other.bmax);
    }
    [[nodiscard]] float half_area() const noexcept {
        if (bmin.x > bmax.x) return 0.0f;
        const math::Vec3 s = bmax - bmin;
        return std::max(0.0f, s.x * s.y + s.y * s.z + s.z * s.x);
    }
};

struct Builder {
    static constexpr std::size_t kBins = 8;
    static constexpr std::uint32_t kMaxDepth = 56; // Guarantees GPU stack[64] never overflows.
    static constexpr std::uint32_t kLeafMax = 2;

    const std::vector<GpuTriangle>& tris;
    std::vector<math::Vec3> centroids;
    std::vector<BvhNode> nodes;
    std::vector<std::uint32_t> indices;
    std::uint32_t nodes_used{};

    explicit Builder(const std::vector<GpuTriangle>& input) : tris{input} {
        const std::size_t n = tris.size();
        centroids.resize(n);
        indices.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            const auto& t = tris[i];
            centroids[i] = {
                (t.v0[0] + t.v1[0] + t.v2[0]) * (1.0f / 3.0f),
                (t.v0[1] + t.v1[1] + t.v2[1]) * (1.0f / 3.0f),
                (t.v0[2] + t.v1[2] + t.v2[2]) * (1.0f / 3.0f),
            };
            indices[i] = static_cast<std::uint32_t>(i);
        }
        nodes.resize(std::max<std::size_t>(1, 2 * n));
    }

    void update_bounds(BvhNode& node) noexcept {
        Aabb box;
        for (std::uint32_t i = 0; i < node.tri_count; ++i) {
            const auto& t = tris[indices[node.left_or_first + i]];
            box.grow({t.v0[0], t.v0[1], t.v0[2]});
            box.grow({t.v1[0], t.v1[1], t.v1[2]});
            box.grow({t.v2[0], t.v2[1], t.v2[2]});
        }
        node.bmin[0] = box.bmin.x; node.bmin[1] = box.bmin.y; node.bmin[2] = box.bmin.z;
        node.bmax[0] = box.bmax.x; node.bmax[1] = box.bmax.y; node.bmax[2] = box.bmax.z;
    }

    float find_best_split(const BvhNode& node, int& best_axis, float& best_pos) const noexcept {
        float best_cost = FLT_MAX;
        best_axis = -1;
        best_pos = 0.0f;

        for (int axis = 0; axis < 3; ++axis) {
            float cmin = FLT_MAX, cmax = -FLT_MAX;
            for (std::uint32_t i = 0; i < node.tri_count; ++i) {
                const float c = centroids[indices[node.left_or_first + i]][axis];
                cmin = std::min(cmin, c);
                cmax = std::max(cmax, c);
            }
            const float extent = cmax - cmin;
            if (extent <= 1e-7f) continue;

            struct Bin { Aabb box; std::uint32_t count{}; };
            std::array<Bin, kBins> bins{};
            const float inv_extent = static_cast<float>(kBins) / extent;
            for (std::uint32_t i = 0; i < node.tri_count; ++i) {
                const std::uint32_t ti = indices[node.left_or_first + i];
                const auto& t = tris[ti];
                std::size_t bi = static_cast<std::size_t>((centroids[ti][axis] - cmin) * inv_extent);
                if (bi >= kBins) bi = kBins - 1;
                bins[bi].count++;
                bins[bi].box.grow({t.v0[0], t.v0[1], t.v0[2]});
                bins[bi].box.grow({t.v1[0], t.v1[1], t.v1[2]});
                bins[bi].box.grow({t.v2[0], t.v2[1], t.v2[2]});
            }

            std::array<float, kBins - 1> left_area{}, right_area{};
            std::array<std::uint32_t, kBins - 1> left_count{}, right_count{};
            Aabb lbox, rbox;
            std::uint32_t lsum = 0, rsum = 0;
            for (std::size_t i = 0; i < kBins - 1; ++i) {
                lsum += bins[i].count;
                lbox.grow_box(bins[i].box);
                left_count[i] = lsum;
                left_area[i] = lbox.half_area();

                const std::size_t ri = kBins - 1 - i;
                rsum += bins[ri].count;
                rbox.grow_box(bins[ri].box);
                right_count[kBins - 2 - i] = rsum;
                right_area[kBins - 2 - i] = rbox.half_area();
            }

            const float step = extent / static_cast<float>(kBins);
            for (std::size_t i = 0; i < kBins - 1; ++i) {
                if (left_count[i] == 0 || right_count[i] == 0) continue;
                const float cost = static_cast<float>(left_count[i]) * left_area[i] +
                                   static_cast<float>(right_count[i]) * right_area[i];
                if (cost < best_cost) {
                    best_cost = cost;
                    best_axis = axis;
                    best_pos = cmin + step * static_cast<float>(i + 1);
                }
            }
        }
        return best_cost;
    }

    void subdivide(std::uint32_t node_idx, std::uint32_t depth) noexcept {
        BvhNode& node = nodes[node_idx];
        if (node.tri_count <= kLeafMax || depth >= kMaxDepth) return;

        int axis = -1;
        float split_pos = 0.0f;
        const float best_cost = find_best_split(node, axis, split_pos);
        if (axis < 0) return;

        const Aabb parent_box{{node.bmin[0], node.bmin[1], node.bmin[2]},
                              {node.bmax[0], node.bmax[1], node.bmax[2]}};
        const float parent_cost = static_cast<float>(node.tri_count) * parent_box.half_area();
        if (best_cost >= parent_cost) return;

        // Safe signed partition loop (avoids uint32_t underflow at index 0).
        std::int64_t left = static_cast<std::int64_t>(node.left_or_first);
        std::int64_t right = left + static_cast<std::int64_t>(node.tri_count) - 1;
        while (left <= right) {
            if (centroids[indices[static_cast<std::size_t>(left)]][axis] < split_pos) {
                ++left;
            } else {
                std::swap(indices[static_cast<std::size_t>(left)],
                          indices[static_cast<std::size_t>(right)]);
                --right;
            }
        }

        const std::uint32_t left_count = static_cast<std::uint32_t>(left - static_cast<std::int64_t>(node.left_or_first));
        if (left_count == 0 || left_count == node.tri_count) return;
        if (nodes_used + 2 > nodes.size()) return;

        const std::uint32_t left_child = nodes_used++;
        const std::uint32_t right_child = nodes_used++;
        const std::uint32_t first_tri = node.left_or_first;
        const std::uint32_t total_tris = node.tri_count;

        nodes[left_child].left_or_first = first_tri;
        nodes[left_child].tri_count = left_count;
        nodes[right_child].left_or_first = first_tri + left_count;
        nodes[right_child].tri_count = total_tris - left_count;

        node.left_or_first = left_child;
        node.tri_count = 0;

        update_bounds(nodes[left_child]);
        update_bounds(nodes[right_child]);

        subdivide(left_child, depth + 1);
        subdivide(right_child, depth + 1);
    }
};

float intersect_aabb_cpu(math::Vec3 origin, math::Vec3 inv_dir, const float bmin[3],
                         const float bmax[3], float t_max) noexcept {
    const float tx1 = (bmin[0] - origin.x) * inv_dir.x;
    const float tx2 = (bmax[0] - origin.x) * inv_dir.x;
    const float ty1 = (bmin[1] - origin.y) * inv_dir.y;
    const float ty2 = (bmax[1] - origin.y) * inv_dir.y;
    const float tz1 = (bmin[2] - origin.z) * inv_dir.z;
    const float tz2 = (bmax[2] - origin.z) * inv_dir.z;

    const float tmin = std::max({std::min(tx1, tx2), std::min(ty1, ty2), std::min(tz1, tz2)});
    const float tmax = std::min({std::max(tx1, tx2), std::max(ty1, ty2), std::max(tz1, tz2)});
    return (tmax >= tmin && tmin < t_max && tmax > 0.0f) ? tmin : 1e30f;
}

GpuTriangle make_tri(math::Vec3 p0, math::Vec3 p1, math::Vec3 p2,
                     math::Vec3 n0, math::Vec3 n1, math::Vec3 n2,
                     float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 0, float u2 = 0, float v2 = 1) noexcept {
    GpuTriangle t{};
    t.v0[0] = p0.x; t.v0[1] = p0.y; t.v0[2] = p0.z; t.v0[3] = u0;
    t.v1[0] = p1.x; t.v1[1] = p1.y; t.v1[2] = p1.z; t.v1[3] = u1;
    t.v2[0] = p2.x; t.v2[1] = p2.y; t.v2[2] = p2.z; t.v2[3] = u2;
    t.n0[0] = n0.x; t.n0[1] = n0.y; t.n0[2] = n0.z; t.n0[3] = v0;
    t.n1[0] = n1.x; t.n1[1] = n1.y; t.n1[2] = n1.z; t.n1[3] = v1;
    t.n2[0] = n2.x; t.n2[1] = n2.y; t.n2[2] = n2.z; t.n2[3] = v2;
    return t;
}

} // namespace

BvhMesh build_bvh(std::vector<GpuTriangle> triangles) {
    BvhMesh out{};
    out.triangles = std::move(triangles);
    if (out.triangles.empty()) return out;

    Builder builder{out.triangles};
    builder.nodes_used = 1;
    builder.nodes[0].left_or_first = 0;
    builder.nodes[0].tri_count = static_cast<std::uint32_t>(out.triangles.size());
    builder.update_bounds(builder.nodes[0]);
    builder.subdivide(0, 0);
    builder.nodes.resize(builder.nodes_used);

    out.bounds_min = {builder.nodes[0].bmin[0], builder.nodes[0].bmin[1], builder.nodes[0].bmin[2]};
    out.bounds_max = {builder.nodes[0].bmax[0], builder.nodes[0].bmax[1], builder.nodes[0].bmax[2]};
    out.nodes = std::move(builder.nodes);
    out.indices = std::move(builder.indices);
    return out;
}

CpuRayHit trace_bvh_cpu(const BvhMesh& mesh, math::Vec3 origin, math::Vec3 dir, float t_max, CpuHitFilter filter, void* context) noexcept {
    CpuRayHit best{};
    best.t = t_max;
    if (mesh.nodes.empty() || mesh.triangles.empty()) return best;

    const math::Vec3 inv_dir{
        std::abs(dir.x) > 1e-12f ? 1.0f / dir.x : (dir.x < 0.0f ? -1e12f : 1e12f),
        std::abs(dir.y) > 1e-12f ? 1.0f / dir.y : (dir.y < 0.0f ? -1e12f : 1e12f),
        std::abs(dir.z) > 1e-12f ? 1.0f / dir.z : (dir.z < 0.0f ? -1e12f : 1e12f),
    };
    if (intersect_aabb_cpu(origin, inv_dir, mesh.nodes[0].bmin, mesh.nodes[0].bmax, best.t) >= 1e29f) {
        return best;
    }

    std::array<std::uint32_t, 64> stack{};
    std::uint32_t sp = 0;
    std::uint32_t idx = 0;
    while (true) {
        const BvhNode& node = mesh.nodes[idx];
        if (node.tri_count > 0) {
            for (std::uint32_t i = 0; i < node.tri_count; ++i) {
                const std::uint32_t ti = mesh.indices[node.left_or_first + i];
                const GpuTriangle& tri = mesh.triangles[ti];
                best.tri_tests++;
                const math::Vec3 v0{tri.v0[0], tri.v0[1], tri.v0[2]};
                const math::Vec3 v1{tri.v1[0], tri.v1[1], tri.v1[2]};
                const math::Vec3 v2{tri.v2[0], tri.v2[1], tri.v2[2]};
                const math::Vec3 e1 = v1 - v0;
                const math::Vec3 e2 = v2 - v0;
                const math::Vec3 pvec = math::cross(dir, e2);
                const float det = math::dot(e1, pvec);
                const double determinant_scale=std::sqrt(double(math::dot(e1,e1))*math::dot(e2,e2)*math::dot(dir,dir));
                if (std::abs(det) <= determinant_scale*1e-7) continue;
                const float inv_det = 1.0f / det;
                const math::Vec3 tvec = origin - v0;
                const float u = math::dot(tvec, pvec) * inv_det;
                if (u < 0.0f || u > 1.0f) continue;
                const math::Vec3 qvec = math::cross(tvec, e1);
                const float v = math::dot(dir, qvec) * inv_det;
                if (v < 0.0f || u + v > 1.0f) continue;
                const float t = math::dot(e2, qvec) * inv_det;
                if (t > 1e-5f && t < best.t) {
                    if (filter && !filter(tri,u,v,context)) continue;
                    const float w = 1.0f - u - v;
                    const math::Vec3 n0{tri.n0[0], tri.n0[1], tri.n0[2]};
                    const math::Vec3 n1{tri.n1[0], tri.n1[1], tri.n1[2]};
                    const math::Vec3 n2{tri.n2[0], tri.n2[1], tri.n2[2]};
                    best.hit = true;
                    best.t = t;
                    best.normal = math::normalize(n0 * w + n1 * u + n2 * v);
                    best.triangle_index = ti;
                }
            }
            if (sp == 0) break;
            idx = stack[--sp];
            continue;
        }
        std::uint32_t c1 = node.left_or_first;
        std::uint32_t c2 = node.left_or_first + 1;
        float d1 = intersect_aabb_cpu(origin, inv_dir, mesh.nodes[c1].bmin, mesh.nodes[c1].bmax, best.t);
        float d2 = intersect_aabb_cpu(origin, inv_dir, mesh.nodes[c2].bmin, mesh.nodes[c2].bmax, best.t);
        best.aabb_tests += 2;
        if (d1 > d2) { std::swap(d1, d2); std::swap(c1, c2); }
        if (d1 >= 1e29f) {
            if (sp == 0) break;
            idx = stack[--sp];
        } else {
            idx = c1;
            if (d2 < 1e29f && sp < stack.size()) stack[sp++] = c2;
        }
    }
    return best;
}

std::vector<GpuTriangle> make_uv_sphere(float radius, std::uint32_t stacks, std::uint32_t slices) {
    std::vector<GpuTriangle> tris;
    tris.reserve(stacks * slices * 2);
    auto point = [&](std::uint32_t st, std::uint32_t sl) -> std::pair<math::Vec3, math::Vec3> {
        const float phi = math::kPi * static_cast<float>(st) / static_cast<float>(stacks);
        const float theta = 2.0f * math::kPi * static_cast<float>(sl) / static_cast<float>(slices);
        const math::Vec3 n{std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta)};
        return {n * radius, n};
    };
    for (std::uint32_t st = 0; st < stacks; ++st) {
        for (std::uint32_t sl = 0; sl < slices; ++sl) {
            const auto [p00, n00] = point(st, sl);
            const auto [p10, n10] = point(st + 1, sl);
            const auto [p11, n11] = point(st + 1, sl + 1);
            const auto [p01, n01] = point(st, sl + 1);
            if (st > 0) tris.push_back(make_tri(p00, p10, p01, n00, n10, n01));
            if (st + 1 < stacks) tris.push_back(make_tri(p01, p10, p11, n01, n10, n11));
        }
    }
    return tris;
}

std::vector<GpuTriangle> make_box(float hx, float hy, float hz) {
    std::vector<GpuTriangle> tris;
    tris.reserve(12);
    auto face = [&](math::Vec3 a, math::Vec3 b, math::Vec3 c, math::Vec3 d, math::Vec3 n) {
        tris.push_back(make_tri(a, b, c, n, n, n, 0, 0, 1, 0, 1, 1));
        tris.push_back(make_tri(a, c, d, n, n, n, 0, 0, 1, 1, 0, 1));
    };
    face({-hx,-hy, hz}, { hx,-hy, hz}, { hx, hy, hz}, {-hx, hy, hz}, { 0, 0, 1});
    face({ hx,-hy,-hz}, {-hx,-hy,-hz}, {-hx, hy,-hz}, { hx, hy,-hz}, { 0, 0,-1});
    face({ hx,-hy, hz}, { hx,-hy,-hz}, { hx, hy,-hz}, { hx, hy, hz}, { 1, 0, 0});
    face({-hx,-hy,-hz}, {-hx,-hy, hz}, {-hx, hy, hz}, {-hx, hy,-hz}, {-1, 0, 0});
    face({-hx, hy, hz}, { hx, hy, hz}, { hx, hy,-hz}, {-hx, hy,-hz}, { 0, 1, 0});
    face({-hx,-hy,-hz}, { hx,-hy,-hz}, { hx,-hy, hz}, {-hx,-hy, hz}, { 0,-1, 0});
    return tris;
}

std::vector<GpuTriangle> make_quad_xz(float hx, float hz) {
    const math::Vec3 n{0, 1, 0};
    return {
        make_tri({-hx, 0,  hz}, { hx, 0,  hz}, { hx, 0, -hz}, n, n, n, 0, 0, 1, 0, 1, 1),
        make_tri({-hx, 0,  hz}, { hx, 0, -hz}, {-hx, 0, -hz}, n, n, n, 0, 0, 1, 1, 0, 1),
    };
}

std::vector<GpuTriangle> make_demo_triangle_3d() {
    const math::Vec3 n{0, 0, 1};
    return {
        make_tri({0.0f, 0.72f, 0.0f}, {0.72f, -0.65f, 0.0f}, {-0.72f, -0.65f, 0.0f}, n, n, n, 0.5f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f),
    };
}

} // namespace sage2::render
