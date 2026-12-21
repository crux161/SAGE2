// SPDX-License-Identifier: Apache-2.0
// Unit tests for Cubic Bezier curves, exact quadratic-root AABBs (including degenerate
// quadratics), Wang et al. Double-Reflection RMF frames (open, closed, vertical, and
// FlipNormals regression), arc-length sampling, closest-point projection, road/tube
// mesh extrusion into SAH BVH, and the C11 Sage2SplineApi.
#include "geom/spline.hpp"
#include "render/bvh.hpp"
#include "check.h"
#include <cmath>
#include <cstdio>

using namespace sage2::geom;
using namespace sage2::math;

static bool near_f(float a, float b, float eps = 1e-4f) {
    return std::abs(a - b) <= eps;
}

static bool near_v3(Vec3 a, Vec3 b, float eps = 1e-4f) {
    return length(a - b) <= eps;
}

int main() {
    // 1. Cubic Bezier evaluation, finite-difference derivative checks, and De Casteljau split identity.
    {
        const Vec3 p0{0.0f, 0.0f, 0.0f};
        const Vec3 p1{1.0f, 3.0f, -1.0f};
        const Vec3 p2{3.0f, -2.0f, 2.0f};
        const Vec3 p3{4.0f, 1.0f, 0.0f};
        CHECK(near_v3(cubic_eval(p0, p1, p2, p3, 0.0f), p0));
        CHECK(near_v3(cubic_eval(p0, p1, p2, p3, 1.0f), p3));

        const float t = 0.37f;
        const float h = 1e-3f;
        const Vec3 fd1 = (cubic_eval(p0, p1, p2, p3, t + h) - cubic_eval(p0, p1, p2, p3, t - h)) * (0.5f / h);
        CHECK(near_v3(cubic_deriv(p0, p1, p2, p3, t), fd1, 5e-3f));

        const Vec3 fd2 = (cubic_deriv(p0, p1, p2, p3, t + h) - cubic_deriv(p0, p1, p2, p3, t - h)) * (0.5f / h);
        CHECK(near_v3(cubic_second_deriv(p0, p1, p2, p3, t), fd2, 2e-2f));

        const auto [left, right] = cubic_split(p0, p1, p2, p3, t);
        CHECK(near_v3(left.p3, cubic_eval(p0, p1, p2, p3, t)));
        CHECK(near_v3(right.p0, left.p3));
        CHECK(near_v3(cubic_eval(left.p0, left.p1, left.p2, left.p3, 0.5f),
                      cubic_eval(p0, p1, p2, p3, t * 0.5f)));
        CHECK(near_v3(cubic_eval(right.p0, right.p1, right.p2, right.p3, 0.5f),
                      cubic_eval(p0, p1, p2, p3, t + (1.0f - t) * 0.5f)));
    }

    // 2. Exact AABB including degenerate quadratic (a == 0, b != 0) regression test!
    {
        // Symmetric quadratic arch in Y: p0=(0,0,0), p1=(1,2,0), p2=(2,2,0), p3=(3,0,0)
        // Here -p0 + 3*p1 - 3*p2 + p3 has Y = 0 + 6 - 6 + 0 = 0 (cubic term a.y == 0!).
        // True max Y occurs at t = 0.5 with Y = 1.5.
        const Vec3 q0{0.0f, 0.0f, 0.0f};
        const Vec3 q1{1.0f, 2.0f, 0.0f};
        const Vec3 q2{2.0f, 2.0f, 0.0f};
        const Vec3 q3{3.0f, 0.0f, 0.0f};
        const Aabb3 box = cubic_exact_bounds(q0, q1, q2, q3);
        CHECK(near_f(box.min_pt.y, 0.0f));
        CHECK(near_f(box.max_pt.y, 1.5f, 1e-4f));
    }

    // 3. Double-Reflection RMF smoothness on 3D vertical/helical loop + closed-loop twist & FlipNormals fix.
    {
        // 3D tilted trefoil-like closed loop (non-planar, non-zero geometric torsion!)
        std::vector<Vec3> anchors;
        constexpr int kAnchors = 12;
        for (int i = 0; i < kAnchors; ++i) {
            const float a = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(kAnchors);
            anchors.push_back({
                3.0f * std::cos(a) + 0.8f * std::cos(2.0f * a),
                1.2f * std::sin(3.0f * a),
                3.0f * std::sin(a) - 0.8f * std::sin(2.0f * a),
            });
        }
        const auto spline = BezierSpline::from_anchors_auto(anchors, true, 0.35f);
        const auto baked_norm = bake_spline_uniform(spline, 0.12f, 0.0f, false);
        const auto baked_flip = bake_spline_uniform(spline, 0.12f, 0.0f, true);
        CHECK(baked_norm.valid());
        CHECK(baked_norm.points.size() == baked_flip.points.size());
        CHECK(baked_norm.points.size() > 80);

        // Every frame is orthonormal and finite; closed-loop join normal matches start normal;
        // FlipNormals negates ALL vertices consistently (including vertex 0 and vertices 1..N-1).
        CHECK(near_v3(baked_norm.normals.front(), baked_norm.normals.back(), 1e-3f));
        CHECK(near_v3(baked_flip.normals.front(), baked_flip.normals.back(), 1e-3f));
        for (std::size_t i = 0; i < baked_norm.points.size(); ++i) {
            const Vec3 t = baked_norm.tangents[i];
            const Vec3 n = baked_norm.normals[i];
            const Vec3 b = baked_norm.binormals[i];
            CHECK(near_f(length(t), 1.0f, 1e-3f));
            CHECK(near_f(length(n), 1.0f, 1e-3f));
            CHECK(near_f(length(b), 1.0f, 1e-3f));
            CHECK(std::abs(dot(t, n)) < 1e-3f);
            CHECK(std::abs(dot(t, b)) < 1e-3f);
            CHECK(std::abs(dot(n, b)) < 1e-3f);
            // Regression check for Path-Creator double-FlipNormals bug on closed 3D loops:
            CHECK(near_v3(baked_flip.normals[i], -baked_norm.normals[i], 1e-3f));
            if (i > 0) {
                // Smooth RMF continuity (no sudden 180-degree inflection flip)
                CHECK(dot(baked_norm.normals[i], baked_norm.normals[i - 1u]) > 0.90f);
            }
        }
    }

    // 4. Vertical straight-up segment aligned with +Y (tests singularity guard: zero NaNs).
    {
        const std::vector<Vec3> vertical{{0.0f, 0.0f, 0.0f}, {0.0f, 5.0f, 0.0f}};
        const auto spline = BezierSpline::from_anchors_auto(vertical, false, 0.35f);
        const auto baked = bake_spline_uniform(spline, 0.25f);
        CHECK(baked.valid());
        CHECK(near_f(baked.total_length, 5.0f, 0.05f));
        for (std::size_t i = 0; i < baked.points.size(); ++i) {
            CHECK(std::isfinite(baked.normals[i].x) && std::isfinite(baked.normals[i].y) && std::isfinite(baked.normals[i].z));
            CHECK(near_f(length(baked.normals[i]), 1.0f, 1e-3f));
            CHECK(std::abs(dot(baked.tangents[i], baked.normals[i])) < 1e-3f);
        }

        // Arc-length sampling & Stop / Loop / Reverse wrap modes
        const auto s_mid = baked.sample_at_distance(2.5f, SAGE2_SPLINE_WRAP_STOP);
        CHECK(near_v3({s_mid.position.x, s_mid.position.y, s_mid.position.z}, {0.0f, 2.5f, 0.0f}, 0.05f));
        const auto s_clamp = baked.sample_at_distance(99.0f, SAGE2_SPLINE_WRAP_STOP);
        CHECK(near_f(s_clamp.time, 1.0f, 1e-4f));
        const auto s_loop = baked.sample_at_time(1.25f, SAGE2_SPLINE_WRAP_LOOP);
        CHECK(near_f(s_loop.time, 0.25f, 1e-4f));
        const auto s_rev = baked.sample_at_time(1.25f, SAGE2_SPLINE_WRAP_REVERSE);
        CHECK(near_f(s_rev.time, 0.75f, 1e-4f));

        // Closest-point projection
        const auto cp = baked.closest_point({2.0f, 3.0f, 0.0f});
        CHECK(near_f(cp.closest_distance, 2.0f, 0.05f));
        CHECK(near_f(cp.position.y, 3.0f, 0.05f));
    }

    // 5. Road & Tube mesh extrusion -> SAH BVH build & CPU ray-hit verification.
    {
        const std::vector<Vec3> track{
            {-3.0f, 0.0f, 0.0f},
            {-1.0f, 0.0f, 0.0f},
            { 1.0f, 0.0f, 0.0f},
            { 3.0f, 0.0f, 0.0f},
        };
        const auto spline = BezierSpline::from_anchors_auto(track, false, 0.35f);
        const auto baked = bake_spline_uniform(spline, 0.2f);

        const auto road_tris = extrude_road_mesh(baked, 0.75f, 0.2f, 1.0f, true);
        CHECK(road_tris.size() > 100);
        const auto road_bvh = sage2::render::build_bvh(road_tris);
        const auto road_hit = sage2::render::trace_bvh_cpu(road_bvh, {0.0f, 3.0f, 0.0f}, {0.0f, -1.0f, 0.0f});
        CHECK(road_hit.hit && road_hit.t > 2.5f && road_hit.t < 3.5f);

        const auto tube_tris = extrude_tube_mesh(baked, 0.35f, 12, 1.0f, true);
        CHECK(tube_tris.size() > 200);
        const auto tube_bvh = sage2::render::build_bvh(tube_tris);
        const auto tube_hit = sage2::render::trace_bvh_cpu(tube_bvh, {0.0f, 3.0f, 0.0f}, {0.0f, -1.0f, 0.0f});
        CHECK(tube_hit.hit && near_f(tube_hit.t, 3.0f - 0.35f, 0.08f));
    }

    // 6. C11 Sage2SplineApi end-to-end test via Engine handle.
    {
        Sage2EngineApi eng_api{};
        CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(eng_api), &eng_api) == SAGE2_OK);
        Sage2SplineApi sp_api{};
        CHECK(sage2_get_spline_api(SAGE2_SPLINE_ABI_VERSION + 1u, sizeof(sp_api), &sp_api) == SAGE2_ERROR_ABI_VERSION);
        CHECK(sage2_get_spline_api(SAGE2_SPLINE_ABI_VERSION, sizeof(sp_api), &sp_api) == SAGE2_OK);

        Sage2EngineConfig cfg{SAGE2_ABI_VERSION, sizeof(cfg), 64, 64, nullptr, nullptr};
        Sage2Engine eng = SAGE2_INVALID_ENGINE;
        CHECK(eng_api.create(&cfg, &eng) == SAGE2_OK);

        const Sage2Vec3 pts[3]{{0, 0, 0}, {2, 1, 0}, {4, 0, 0}};
        Sage2SplineDesc desc{0, 0, 0.1f, 0.35f, 0.0f, 0.0f, 0, 0};
        Sage2SplineId sp = SAGE2_INVALID_SPLINE;
        CHECK(sp_api.create_from_anchors(eng, pts, 3, &desc, &sp) == SAGE2_OK);
        CHECK(sp != SAGE2_INVALID_SPLINE);

        Sage2SplineBounds bounds{};
        CHECK(sp_api.bounds_get(eng, sp, &bounds) == SAGE2_OK);
        CHECK(bounds.total_length > 4.0f && bounds.sample_count >= 20);

        Sage2SplineSample s{};
        CHECK(sp_api.sample_time(eng, sp, 0.5f, SAGE2_SPLINE_WRAP_STOP, &s) == SAGE2_OK);
        CHECK(near_f(s.position.x, 2.0f, 0.1f) && near_f(s.position.y, 1.0f, 0.1f));

        const Sage2Vec3 query{2.0f, 3.0f, 0.0f};
        CHECK(sp_api.closest_point(eng, sp, &query, &s) == SAGE2_OK);
        CHECK(near_f(s.closest_distance, 2.0f, 0.1f));

        CHECK(sp_api.destroy(eng, sp) == SAGE2_OK);
        CHECK(sp_api.bounds_get(eng, sp, &bounds) == SAGE2_ERROR_HANDLE);
        CHECK(eng_api.destroy(eng) == SAGE2_OK);
    }

    std::printf("PASS spline_test: Cubic Bezier, degenerate AABB, RMF 3D frames, FlipNormals fix, road/tube BVH, C11 ABI\n");
    return 0;
}
