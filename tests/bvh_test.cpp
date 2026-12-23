// SPDX-License-Identifier: Apache-2.0
// Unit tests for Laura-inspired SAH 32-byte Linear BVH and salvaged legacy SAGE
// PBR/tonemapping/physical-lens math.
#include "render/bvh.hpp"
#include "render/math.hpp"
#include <cmath>
#include <cstdio>

namespace {
#define REQUIRE(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)

sage2::render::CpuRayHit brute_force(const sage2::render::BvhMesh& mesh,
                                     sage2::math::Vec3 origin, sage2::math::Vec3 dir) {
    using namespace sage2::math;
    sage2::render::CpuRayHit best{};
    for (std::uint32_t i = 0; i < mesh.triangles.size(); ++i) {
        const auto& tri = mesh.triangles[i];
        const Vec3 v0{tri.v0[0], tri.v0[1], tri.v0[2]};
        const Vec3 v1{tri.v1[0], tri.v1[1], tri.v1[2]};
        const Vec3 v2{tri.v2[0], tri.v2[1], tri.v2[2]};
        const Vec3 e1 = v1 - v0, e2 = v2 - v0;
        const Vec3 pvec = cross(dir, e2);
        const float det = dot(e1, pvec);
        if (std::abs(det) < 1e-7f) continue;
        const float inv_det = 1.0f / det;
        const Vec3 tvec = origin - v0;
        const float u = dot(tvec, pvec) * inv_det;
        if (u < 0.0f || u > 1.0f) continue;
        const Vec3 qvec = cross(tvec, e1);
        const float v = dot(dir, qvec) * inv_det;
        if (v < 0.0f || u + v > 1.0f) continue;
        const float t = dot(e2, qvec) * inv_det;
        if (t > 1e-5f && t < best.t) {
            const float w = 1.0f - u - v;
            const Vec3 n0{tri.n0[0], tri.n0[1], tri.n0[2]};
            const Vec3 n1{tri.n1[0], tri.n1[1], tri.n1[2]};
            const Vec3 n2{tri.n2[0], tri.n2[1], tri.n2[2]};
            best.hit = true;
            best.t = t;
            best.normal = normalize(n0 * w + n1 * u + n2 * v);
            best.triangle_index = i;
        }
    }
    return best;
}
} // namespace

int main() {
    using namespace sage2::math;
    using namespace sage2::render;

    // 1. Empty & single-triangle edge cases
    {
        const auto empty = build_bvh({});
        REQUIRE(empty.nodes.empty() && empty.triangles.empty());
        const auto miss = trace_bvh_cpu(empty, {0, 0, 3}, {0, 0, -1});
        REQUIRE(!miss.hit);

        const auto one = build_bvh(make_demo_triangle_3d());
        REQUIRE(one.nodes.size() == 1 && one.indices.size() == 1);
        const auto hit = trace_bvh_cpu(one, {0.0f, 0.0f, 2.0f}, {0.0f, 0.0f, -1.0f});
        REQUIRE(hit.hit && std::abs(hit.t - 2.0f) < 1e-4f);
    }

    // 2. SAH BVH vs brute-force exact agreement across 256 rays on UV sphere
    {
        const auto sphere = build_bvh(make_uv_sphere(1.0f, 16, 24));
        REQUIRE(sphere.triangles.size() > 500);
        REQUIRE(sphere.nodes.size() > 50);
        std::uint32_t hits = 0;
        std::uint64_t total_tri_tests = 0;
        for (int iy = 0; iy < 16; ++iy) {
            for (int ix = 0; ix < 16; ++ix) {
                const float x = (static_cast<float>(ix) / 15.0f) * 2.4f - 1.2f;
                const float y = (static_cast<float>(iy) / 15.0f) * 2.4f - 1.2f;
                const Vec3 origin{x, y, 3.0f};
                const Vec3 dir = normalize({-x * 0.15f, -y * 0.15f, -1.0f});
                const auto a = trace_bvh_cpu(sphere, origin, dir);
                const auto b = brute_force(sphere, origin, dir);
                REQUIRE(a.hit == b.hit);
                if (a.hit) {
                    ++hits;
                    REQUIRE(std::abs(a.t - b.t) < 1e-4f);
                    REQUIRE(dot(a.normal, b.normal) > 0.999f);
                }
                total_tri_tests += a.tri_tests;
            }
        }
        REQUIRE(hits > 80);
        // BVH must prune the vast majority of triangles compared to brute force.
        const double avg_tests = static_cast<double>(total_tri_tests) / 256.0;
        REQUIRE(avg_tests < static_cast<double>(sphere.triangles.size()) * 0.15);
    }

    // 3. Salvaged legacy SAGE math checks (matrix inverse, physical lens, Oren-Nayar, AgX)
    {
        Sage2Transform xf{};
        xf.position = {1.5f, -2.0f, 3.25f};
        xf.rotation = {0.0f, 0.3826834f, 0.0f, 0.9238795f}; // 45 deg Y
        xf.scale = {2.0f, 0.5f, 1.5f};
        const Mat4 m = mat4_from_trs(xf);
        const Mat4 inv = mat4_inverse(m);
        const Mat4 id = mat4_mul(m, inv);
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                const float expected = (r == c) ? 1.0f : 0.0f;
                REQUIRE(std::abs(id.m[c * 4 + r] - expected) < 1e-4f);
            }
        }

        // Physical lens: 50mm lens on 24mm sensor height => ~26.99 deg vertical FOV
        const float fov50 = resolve_fov_y_deg(60.0f, 50.0f);
        REQUIRE(fov50 > 26.5f && fov50 < 27.5f);

        // Oren-Nayar: smooth surface (r=0) equals Lambertian 1.0; rough surface stays positive & bounded
        REQUIRE(std::abs(oren_nayar_diffuse(0.8f, 0.8f, 1.0f, 0.0f) - 1.0f) < 1e-5f);
        const float rough = oren_nayar_diffuse(0.6f, 0.7f, 0.4f, 0.9f);
        REQUIRE(rough > 0.5f && rough < 1.5f);

        // AgX filmic tonemapper: monotonic, bounded [0,1], compresses HDR highlights cleanly
        const Vec3 lo = tonemap_agx({0.18f, 0.18f, 0.18f});
        const Vec3 hi = tonemap_agx({10.0f, 10.0f, 10.0f});
        REQUIRE(lo.x > 0.1f && lo.x < hi.x && hi.x <= 1.0f);
    }

    {
        GpuTriangle tiny{};
        tiny.v0[0]=-1e-5f; tiny.v0[1]=-1e-5f;
        tiny.v1[0]=1e-5f; tiny.v1[1]=-1e-5f;
        tiny.v2[1]=1e-5f;
        tiny.n0[2]=tiny.n1[2]=tiny.n2[2]=1;
        const auto bvh=build_bvh({tiny});
        const auto hit=trace_bvh_cpu(bvh,{0,0,1},{0,0,-1});
        REQUIRE(hit.hit && std::abs(hit.t-1)<1e-5f);
    }

    std::puts("PASS M1 SAH 32-byte Linear BVH and salvaged PBR/AgX/lens math");
    return 0;
}
