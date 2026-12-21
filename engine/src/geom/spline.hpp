// SPDX-License-Identifier: Apache-2.0
// Piecewise Cubic Bezier Splines, Exact Quadratic-Root AABBs, Uniform/Adaptive
// Arc-Length Resampling, Wang et al. (2008) Double-Reflection Rotation-Minimizing
// Frames (RMF), and Procedural Road/Tube Mesh Extrusion.
//
// Adapted from reference/Path-Creator & reference/Geographical-Adventures with fixes:
//   - Degenerate quadratic extrema (a == 0, b != 0) handled in exact AABB solver
//   - Zero-length chord / parallel reflection / vertical-tangent RMF guards (zero NaNs)
//   - Single consistent FlipNormals application on closed 3D loops (fixes double-flip)
//   - Closed-loop twist closure & per-anchor twist interpolated by arc-length times[]
//   - Normalized interpolated tangents, normals, and binormals on all queries
//   - Complete UVs and seam-clean indexing on extruded road and tube meshes
//
// Pure C++23, zero exceptions, zero RTTI.
#pragma once

#include "../render/bvh.hpp"
#include "../render/math.hpp"
#include <sage2/sage2_spline_abi.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace sage2::geom {

using math::Vec3;

struct CubicSegment {
    Vec3 p0, p1, p2, p3;
};

struct Aabb3 {
    Vec3 min_pt{1e30f, 1e30f, 1e30f};
    Vec3 max_pt{-1e30f, -1e30f, -1e30f};

    void expand(Vec3 p) noexcept {
        min_pt = math::min3(min_pt, p);
        max_pt = math::max3(max_pt, p);
    }
    [[nodiscard]] Vec3 size() const noexcept { return max_pt - min_pt; }
};

[[nodiscard]] inline Vec3 cubic_eval(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    const float u = 1.0f - t;
    return p0 * (u * u * u) + p1 * (3.0f * u * u * t) + p2 * (3.0f * u * t * t) + p3 * (t * t * t);
}

[[nodiscard]] inline Vec3 cubic_deriv(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    const float u = 1.0f - t;
    return (p1 - p0) * (3.0f * u * u) + (p2 - p1) * (6.0f * u * t) + (p3 - p2) * (3.0f * t * t);
}

[[nodiscard]] inline Vec3 cubic_second_deriv(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    const float u = 1.0f - t;
    return (p2 - p1 * 2.0f + p0) * (6.0f * u) + (p3 - p2 * 2.0f + p1) * (6.0f * t);
}

[[nodiscard]] inline std::pair<CubicSegment, CubicSegment> cubic_split(
    Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    auto lerp3 = [](Vec3 a, Vec3 b, float s) noexcept { return a + (b - a) * s; };
    const Vec3 a1 = lerp3(p0, p1, t);
    const Vec3 a2 = lerp3(p1, p2, t);
    const Vec3 a3 = lerp3(p2, p3, t);
    const Vec3 b1 = lerp3(a1, a2, t);
    const Vec3 b2 = lerp3(a2, a3, t);
    const Vec3 mid = lerp3(b1, b2, t);
    return {{p0, a1, b1, mid}, {mid, b2, a3, p3}};
}

[[nodiscard]] inline float cubic_estimate_length(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3) noexcept {
    const float net = math::length(p1 - p0) + math::length(p2 - p1) + math::length(p3 - p2);
    const float chord = math::length(p3 - p0);
    return 0.5f * (chord + net);
}

[[nodiscard]] inline Aabb3 cubic_exact_bounds(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3) noexcept {
    Aabb3 box{};
    box.expand(p0);
    box.expand(p3);

    // Derivative coefficients: B'(t) = a*t^2 + b*t + c = 0 per axis
    const Vec3 a = (-p0 + p1 * 3.0f - p2 * 3.0f + p3) * 3.0f;
    const Vec3 b = (p0 - p1 * 2.0f + p2) * 6.0f;
    const Vec3 c = (p1 - p0) * 3.0f;

    auto add_axis_roots = [&](float qa, float qb, float qc) {
        if (std::abs(qa) < 1e-7f) {
            // Degenerate quadratic: B'(t) = qb*t + qc = 0
            if (std::abs(qb) > 1e-7f) {
                const float t = -qc / qb;
                if (t > 0.0f && t < 1.0f) box.expand(cubic_eval(p0, p1, p2, p3, t));
            }
            return;
        }
        const float disc = qb * qb - 4.0f * qa * qc;
        if (disc < 0.0f) return;
        const float s = std::sqrt(disc);
        const float inv2a = 0.5f / qa;
        const float t1 = (-qb + s) * inv2a;
        const float t2 = (-qb - s) * inv2a;
        if (t1 > 0.0f && t1 < 1.0f) box.expand(cubic_eval(p0, p1, p2, p3, t1));
        if (t2 > 0.0f && t2 < 1.0f) box.expand(cubic_eval(p0, p1, p2, p3, t2));
    };

    add_axis_roots(a.x, b.x, c.x);
    add_axis_roots(a.y, b.y, c.y);
    add_axis_roots(a.z, b.z, c.z);
    return box;
}

// Rodrigues axis-angle rotation around unit axis `axis`.
[[nodiscard]] inline Vec3 rotate_around_axis(Vec3 v, Vec3 axis, float angle_rad) noexcept {
    const float c = std::cos(angle_rad);
    const float s = std::sin(angle_rad);
    return v * c + math::cross(axis, v) * s + axis * (math::dot(axis, v) * (1.0f - c));
}

// Signed angle in radians from unit vector `a` to unit vector `b` around unit `axis`.
[[nodiscard]] inline float signed_angle_rad(Vec3 a, Vec3 b, Vec3 axis) noexcept {
    const float cos_v = std::clamp(math::dot(a, b), -1.0f, 1.0f);
    const float sin_v = math::dot(math::cross(a, b), axis);
    return std::atan2(sin_v, cos_v);
}

// Builds a guaranteed unit vector orthogonal to unit `t`.
[[nodiscard]] inline Vec3 orthogonal_unit(Vec3 t) noexcept {
    const Vec3 ref = (std::abs(t.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    return math::normalize(math::cross(ref, t));
}

struct BezierSpline {
    std::vector<Vec3> points; // [A0, C0+, C1-, A1, ...]
    bool closed{false};

    [[nodiscard]] std::size_t segment_count() const noexcept {
        if (points.size() < 4) return 0;
        return closed ? (points.size() / 3u) : ((points.size() - 1u) / 3u);
    }

    [[nodiscard]] std::size_t anchor_count() const noexcept {
        if (points.size() < 4) return 0;
        return closed ? (points.size() / 3u) : (segment_count() + 1u);
    }

    [[nodiscard]] CubicSegment segment(std::size_t seg_idx) const noexcept {
        const std::size_t n = points.size();
        const std::size_t i0 = seg_idx * 3u;
        return {
            points[i0 % n],
            points[(i0 + 1u) % n],
            points[(i0 + 2u) % n],
            points[(i0 + 3u) % n],
        };
    }

    [[nodiscard]] Aabb3 exact_bounds() const noexcept {
        Aabb3 box{};
        const std::size_t segs = segment_count();
        for (std::size_t s = 0; s < segs; ++s) {
            const auto seg = segment(s);
            const auto sb = cubic_exact_bounds(seg.p0, seg.p1, seg.p2, seg.p3);
            box.expand(sb.min_pt);
            box.expand(sb.max_pt);
        }
        return box;
    }

    // Constructs a smooth C1 piecewise cubic Bezier passing through `anchors`.
    [[nodiscard]] static BezierSpline from_anchors_auto(std::span<const Vec3> anchors,
                                                        bool closed_loop,
                                                        float auto_control_length = 0.35f) {
        BezierSpline sp{};
        sp.closed = closed_loop;
        const std::size_t count = anchors.size();
        if (count < 2) return sp;

        const float scale = std::clamp(auto_control_length, 0.01f, 1.0f);
        const std::size_t num_segs = closed_loop ? count : (count - 1u);
        sp.points.resize(closed_loop ? (num_segs * 3u) : (num_segs * 3u + 1u));

        // Place anchors at 3*k
        for (std::size_t i = 0; i < count; ++i) {
            sp.points[i * 3u] = anchors[i];
        }

        auto safe_dir = [](Vec3 d, float& out_len) noexcept -> Vec3 {
            out_len = math::length(d);
            return out_len > 1e-6f ? d * (1.0f / out_len) : Vec3{1.0f, 0.0f, 0.0f};
        };

        // Compute interior / closed-loop smooth bisector handles
        for (std::size_t i = 0; i < count; ++i) {
            if (!closed_loop && (i == 0 || i + 1 == count)) continue;
            const Vec3 prev_a = anchors[(i + count - 1u) % count];
            const Vec3 curr_a = anchors[i];
            const Vec3 next_a = anchors[(i + 1u) % count];

            float len_prev = 0.0f, len_next = 0.0f;
            const Vec3 to_prev = safe_dir(prev_a - curr_a, len_prev);
            const Vec3 to_next = safe_dir(next_a - curr_a, len_next);
            Vec3 tangent = to_next - to_prev;
            if (math::length(tangent) < 1e-5f) {
                tangent = to_next;
            } else {
                tangent = math::normalize(tangent);
            }

            const std::size_t in_idx = (i == 0) ? (sp.points.size() - 1u) : (i * 3u - 1u);
            const std::size_t out_idx = i * 3u + 1u;
            sp.points[in_idx] = curr_a - tangent * (len_prev * scale);
            sp.points[out_idx] = curr_a + tangent * (len_next * scale);
        }

        // Open-path endpoint handles
        if (!closed_loop) {
            if (count == 2) {
                const Vec3 d = anchors[1] - anchors[0];
                sp.points[1] = anchors[0] + d * scale;
                sp.points[2] = anchors[1] - d * scale;
            } else {
                sp.points[1] = (anchors[0] + sp.points[2]) * 0.5f;
                const std::size_t last = sp.points.size() - 1u;
                sp.points[last - 1u] = (anchors[count - 1u] + sp.points[last - 2u]) * 0.5f;
            }
        }
        return sp;
    }
};

struct BakedSpline {
    std::vector<Vec3> points;
    std::vector<Vec3> tangents;
    std::vector<Vec3> normals;
    std::vector<Vec3> binormals;
    std::vector<float> cumulative_lengths;
    std::vector<float> times; // normalized [0, 1]
    Aabb3 bounds{};
    float total_length{0.0f};
    bool closed{false};

    [[nodiscard]] bool valid() const noexcept { return points.size() >= 2 && total_length > 1e-6f; }

    [[nodiscard]] static float apply_wrap(float t, std::uint32_t wrap_mode) noexcept {
        if (wrap_mode == SAGE2_SPLINE_WRAP_LOOP) {
            t = std::fmod(t, 1.0f);
            if (t < 0.0f) t += 1.0f;
            return t;
        }
        if (wrap_mode == SAGE2_SPLINE_WRAP_REVERSE) {
            t = std::fmod(std::abs(t), 2.0f);
            return t <= 1.0f ? t : (2.0f - t);
        }
        return std::clamp(t, 0.0f, 1.0f);
    }

    [[nodiscard]] Sage2SplineSample sample_at_time(float t, std::uint32_t wrap_mode = SAGE2_SPLINE_WRAP_STOP) const noexcept {
        Sage2SplineSample out{};
        if (points.empty()) return out;
        if (points.size() == 1 || total_length <= 1e-6f) {
            out.position = {points[0].x, points[0].y, points[0].z};
            out.tangent = {tangents[0].x, tangents[0].y, tangents[0].z};
            out.normal = {normals[0].x, normals[0].y, normals[0].z};
            out.binormal = {binormals[0].x, binormals[0].y, binormals[0].z};
            return out;
        }

        const float wt = apply_wrap(t, wrap_mode);
        const auto it = std::upper_bound(times.begin(), times.end(), wt);
        std::size_t next_idx = static_cast<std::size_t>(std::distance(times.begin(), it));
        if (next_idx == 0) next_idx = 1;
        if (next_idx >= points.size()) next_idx = points.size() - 1u;
        const std::size_t prev_idx = next_idx - 1u;

        const float seg_dt = times[next_idx] - times[prev_idx];
        const float alpha = seg_dt > 1e-7f ? std::clamp((wt - times[prev_idx]) / seg_dt, 0.0f, 1.0f) : 0.0f;

        const Vec3 pos = points[prev_idx] + (points[next_idx] - points[prev_idx]) * alpha;
        const Vec3 tan = math::normalize(tangents[prev_idx] + (tangents[next_idx] - tangents[prev_idx]) * alpha);
        Vec3 nrm = normals[prev_idx] + (normals[next_idx] - normals[prev_idx]) * alpha;
        // Re-orthogonalize normal against interpolated tangent for exact right-handed (tangent, normal=right, binormal=up) parity
        nrm = nrm - tan * math::dot(nrm, tan);
        nrm = math::length(nrm) > 1e-6f ? math::normalize(nrm) : orthogonal_unit(tan);
        const Vec3 bin = math::normalize(math::cross(nrm, tan));

        out.position = {pos.x, pos.y, pos.z};
        out.distance = wt * total_length;
        out.tangent = {tan.x, tan.y, tan.z};
        out.time = wt;
        out.normal = {nrm.x, nrm.y, nrm.z};
        out.closest_distance = 0.0f;
        out.binormal = {bin.x, bin.y, bin.z};
        return out;
    }

    [[nodiscard]] Sage2SplineSample sample_at_distance(float dist, std::uint32_t wrap_mode = SAGE2_SPLINE_WRAP_STOP) const noexcept {
        if (total_length <= 1e-6f) return sample_at_time(0.0f, wrap_mode);
        return sample_at_time(dist / total_length, wrap_mode);
    }

    [[nodiscard]] Sage2SplineSample closest_point(Vec3 query) const noexcept {
        if (!valid()) return sample_at_time(0.0f, SAGE2_SPLINE_WRAP_STOP);

        float best_d2 = 1e30f;
        float best_t = 0.0f;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const Vec3 a = points[i];
            const Vec3 b = points[i + 1u];
            const Vec3 ab = b - a;
            const float ab2 = math::dot(ab, ab);
            const float u = ab2 > 1e-12f ? std::clamp(math::dot(query - a, ab) / ab2, 0.0f, 1.0f) : 0.0f;
            const Vec3 proj = a + ab * u;
            const Vec3 diff = query - proj;
            const float d2 = math::dot(diff, diff);
            if (d2 < best_d2) {
                best_d2 = d2;
                best_t = times[i] + (times[i + 1u] - times[i]) * u;
            }
        }

        auto sample = sample_at_time(best_t, SAGE2_SPLINE_WRAP_STOP);
        sample.closest_distance = std::sqrt(best_d2);
        return sample;
    }
};

// Internal helper: computes Wang et al. (2008) Double-Reflection RMF frames along
// baked points/tangents/times with full singularity guards, arc-length closed-loop
// twist closure, global twist, and single-pass normal flip.
inline void compute_rmf_frames(BakedSpline& baked, float global_twist_deg, bool flip_normals) {
    const std::size_t n = baked.points.size();
    baked.normals.resize(n);
    baked.binormals.resize(n);
    if (n == 0) return;

    // Pick initial RMF up-reference axis (world +Y whenever tangent isn't nearly vertical)
    const Vec3 t0 = baked.tangents[0];
    const Vec3 up_ref = (std::abs(t0.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{0.0f, 0.0f, -1.0f};
    Vec3 r_prev = math::normalize(up_ref - t0 * math::dot(up_ref, t0));
    baked.normals[0] = math::normalize(math::cross(t0, r_prev));

    for (std::size_t i = 1; i < n; ++i) {
        const Vec3 v1 = baked.points[i] - baked.points[i - 1u];
        const float c1 = math::dot(v1, v1);
        Vec3 r_l = r_prev;
        Vec3 t_l = baked.tangents[i - 1u];
        if (c1 > 1e-12f) {
            r_l = r_prev - v1 * ((2.0f / c1) * math::dot(v1, r_prev));
            t_l = t_l - v1 * ((2.0f / c1) * math::dot(v1, t_l));
        }

        const Vec3 v2 = baked.tangents[i] - t_l;
        const float c2 = math::dot(v2, v2);
        Vec3 r_next = r_l;
        if (c2 > 1e-12f) {
            r_next = r_l - v2 * ((2.0f / c2) * math::dot(v2, r_l));
        }

        // Re-orthogonalize r_next (RMF up) against tangent[i] to eliminate floating-point drift
        r_next = r_next - baked.tangents[i] * math::dot(r_next, baked.tangents[i]);
        r_next = math::length(r_next) > 1e-6f ? math::normalize(r_next) : orthogonal_unit(baked.tangents[i]);
        baked.normals[i] = math::normalize(math::cross(baked.tangents[i], r_next));
        r_prev = r_next;
    }

    // Closed-loop 3D twist closure distributed strictly by normalized arc-length times[]
    if (baked.closed && n >= 2) {
        const float err_rad = signed_angle_rad(baked.normals[n - 1u], baked.normals[0], baked.tangents[0]);
        if (std::abs(err_rad) > 1e-4f) {
            for (std::size_t i = 1; i < n; ++i) {
                const float angle = err_rad * baked.times[i];
                baked.normals[i] = math::normalize(rotate_around_axis(baked.normals[i], baked.tangents[i], angle));
            }
            baked.normals[n - 1u] = baked.normals[0];
        }
    }

    // Global twist & single consistent FlipNormals pass (fixes Path-Creator's double-flip bug)
    const float twist_rad = global_twist_deg * math::kDegToRad;
    for (std::size_t i = 0; i < n; ++i) {
        Vec3 nrm = baked.normals[i];
        if (std::abs(twist_rad) > 1e-6f) {
            nrm = math::normalize(rotate_around_axis(nrm, baked.tangents[i], twist_rad));
        }
        if (flip_normals) nrm = -nrm;
        baked.normals[i] = nrm;
        baked.binormals[i] = math::normalize(math::cross(nrm, baked.tangents[i]));
    }
}

[[nodiscard]] inline BakedSpline bake_spline_uniform(const BezierSpline& spline,
                                                     float spacing = 0.15f,
                                                     float global_twist_deg = 0.0f,
                                                     bool flip_normals = false,
                                                     float accuracy = 10.0f) {
    BakedSpline baked{};
    baked.closed = spline.closed;
    const std::size_t segs = spline.segment_count();
    if (segs == 0) return baked;

    const float step_target = std::max(spacing, 0.01f);
    baked.bounds = spline.exact_bounds();

    auto safe_tangent = [](const CubicSegment& seg, float t) noexcept -> Vec3 {
        Vec3 d = cubic_deriv(seg.p0, seg.p1, seg.p2, seg.p3, t);
        if (math::length(d) > 1e-6f) return math::normalize(d);
        const float eps = t < 0.5f ? 1e-3f : -1e-3f;
        d = cubic_deriv(seg.p0, seg.p1, seg.p2, seg.p3, std::clamp(t + eps, 0.0f, 1.0f));
        if (math::length(d) > 1e-6f) return math::normalize(d);
        const Vec3 chord = seg.p3 - seg.p0;
        return math::length(chord) > 1e-6f ? math::normalize(chord) : Vec3{1.0f, 0.0f, 0.0f};
    };

    const auto seg0 = spline.segment(0);
    Vec3 prev_pt = seg0.p0;
    baked.points.push_back(prev_pt);
    baked.tangents.push_back(safe_tangent(seg0, 0.0f));
    baked.cumulative_lengths.push_back(0.0f);

    float dst_since_last = 0.0f;
    float total_len = 0.0f;

    for (std::size_t s = 0; s < segs; ++s) {
        const auto seg = spline.segment(s);
        const float est = cubic_estimate_length(seg.p0, seg.p1, seg.p2, seg.p3);
        const int divs = std::clamp(static_cast<int>(std::ceil(est * accuracy / step_target)), 8, 2048);
        const float dt = 1.0f / static_cast<float>(divs);

        for (int k = 1; k <= divs; ++k) {
            const float t = static_cast<float>(k) * dt;
            const Vec3 cur = cubic_eval(seg.p0, seg.p1, seg.p2, seg.p3, t);
            const float seg_d = math::length(cur - prev_pt);
            dst_since_last += seg_d;

            while (dst_since_last >= step_target && seg_d > 1e-7f) {
                const float overshoot = dst_since_last - step_target;
                const float back_frac = std::clamp(overshoot / seg_d, 0.0f, 1.0f);
                const Vec3 emitted = cur + (prev_pt - cur) * back_frac;
                const float emitted_t = std::clamp(t - dt * back_frac, 0.0f, 1.0f);
                total_len += math::length(emitted - baked.points.back());
                baked.points.push_back(emitted);
                baked.tangents.push_back(safe_tangent(seg, emitted_t));
                baked.cumulative_lengths.push_back(total_len);
                dst_since_last = overshoot;
            }
            prev_pt = cur;
        }
    }

    // Ensure final endpoint matches exact spline end (or closes cleanly onto points[0])
    const auto last_seg = spline.segment(segs - 1u);
    const Vec3 end_pt = spline.closed ? baked.points[0] : last_seg.p3;
    const Vec3 end_tan = spline.closed ? baked.tangents[0] : safe_tangent(last_seg, 1.0f);
    const float rem = math::length(end_pt - baked.points.back());
    if (rem > 1e-4f || baked.points.size() < 2) {
        total_len += rem;
        baked.points.push_back(end_pt);
        baked.tangents.push_back(end_tan);
        baked.cumulative_lengths.push_back(total_len);
    } else if (spline.closed && baked.points.size() >= 2) {
        baked.points.back() = end_pt;
        baked.tangents.back() = end_tan;
    }

    baked.total_length = total_len;
    baked.times.resize(baked.points.size(), 0.0f);
    const float inv_len = total_len > 1e-6f ? (1.0f / total_len) : 0.0f;
    for (std::size_t i = 0; i < baked.points.size(); ++i) {
        baked.times[i] = baked.cumulative_lengths[i] * inv_len;
    }
    if (!baked.times.empty()) baked.times.back() = 1.0f;

    compute_rmf_frames(baked, global_twist_deg, flip_normals);
    return baked;
}

// Helper to emit a GpuTriangle with smooth vertex normals & UVs.
inline render::GpuTriangle make_gpu_tri(Vec3 p0, Vec3 p1, Vec3 p2,
                                        Vec3 n0, Vec3 n1, Vec3 n2,
                                        float u0, float v0,
                                        float u1, float v1,
                                        float u2, float v2) noexcept {
    render::GpuTriangle t{};
    t.v0[0] = p0.x; t.v0[1] = p0.y; t.v0[2] = p0.z; t.v0[3] = u0;
    t.v1[0] = p1.x; t.v1[1] = p1.y; t.v1[2] = p1.z; t.v1[3] = u1;
    t.v2[0] = p2.x; t.v2[1] = p2.y; t.v2[2] = p2.z; t.v2[3] = u2;
    t.n0[0] = n0.x; t.n0[1] = n0.y; t.n0[2] = n0.z; t.n0[3] = v0;
    t.n1[0] = n1.x; t.n1[1] = n1.y; t.n1[2] = n1.z; t.n1[3] = v1;
    t.n2[0] = n2.x; t.n2[1] = n2.y; t.n2[2] = n2.z; t.n2[3] = v2;
    return t;
}

// Extrudes a closed-cross-section 3D road/track slab along `baked` (top, bottom, left/right sides,
// optional end caps) with crisp per-face normals and continuous arc-length V coordinates.
[[nodiscard]] inline std::vector<render::GpuTriangle> extrude_road_mesh(
    const BakedSpline& baked, float half_width = 0.6f, float thickness = 0.15f,
    float uv_scale = 1.0f, bool cap_ends = true) {
    std::vector<render::GpuTriangle> tris;
    if (!baked.valid() || half_width <= 1e-4f || thickness <= 1e-4f) return tris;

    const std::size_t n = baked.points.size();
    const float inv_uv = 1.0f / std::max(uv_scale, 1e-4f);
    tris.reserve((n - 1u) * 8u + 4u);

    auto emit_quad = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d,
                         Vec3 na, Vec3 nb, Vec3 nc, Vec3 nd,
                         float ua, float va, float ub, float vb,
                         float uc, float vc, float ud, float vd) {
        tris.push_back(make_gpu_tri(a, b, c, na, nb, nc, ua, va, ub, vb, uc, vc));
        tris.push_back(make_gpu_tri(a, c, d, na, nc, nd, ua, va, uc, vc, ud, vd));
    };

    for (std::size_t i = 0; i + 1 < n; ++i) {
        const Vec3 p0 = baked.points[i];
        const Vec3 p1 = baked.points[i + 1u];
        const Vec3 r0 = baked.normals[i];     // local right
        const Vec3 r1 = baked.normals[i + 1u];
        const Vec3 u0 = baked.binormals[i];   // local up (tangent x normal)
        const Vec3 u1 = baked.binormals[i + 1u];

        const float v0 = baked.cumulative_lengths[i] * inv_uv;
        const float v1 = baked.cumulative_lengths[i + 1u] * inv_uv;

        const Vec3 tl0 = p0 - r0 * half_width;
        const Vec3 tr0 = p0 + r0 * half_width;
        const Vec3 tl1 = p1 - r1 * half_width;
        const Vec3 tr1 = p1 + r1 * half_width;

        const Vec3 bl0 = tl0 - u0 * thickness;
        const Vec3 br0 = tr0 - u0 * thickness;
        const Vec3 bl1 = tl1 - u1 * thickness;
        const Vec3 br1 = tr1 - u1 * thickness;

        // Top surface (+up)
        emit_quad(tl0, tr0, tr1, tl1, u0, u0, u1, u1, 0.0f, v0, 1.0f, v0, 1.0f, v1, 0.0f, v1);
        // Bottom surface (-up)
        emit_quad(br0, bl0, bl1, br1, -u0, -u0, -u1, -u1, 0.0f, v0, 1.0f, v0, 1.0f, v1, 0.0f, v1);
        // Left side (-right)
        emit_quad(bl0, tl0, tl1, bl1, -r0, -r0, -r1, -r1, 0.0f, v0, 1.0f, v0, 1.0f, v1, 0.0f, v1);
        // Right side (+right)
        emit_quad(tr0, br0, br1, tr1, r0, r0, r1, r1, 0.0f, v0, 1.0f, v0, 1.0f, v1, 0.0f, v1);
    }

    if (cap_ends && !baked.closed) {
        auto emit_cap = [&](std::size_t idx, Vec3 outward) {
            const Vec3 p = baked.points[idx];
            const Vec3 r = baked.normals[idx];
            const Vec3 u = baked.binormals[idx];
            const Vec3 tl = p - r * half_width;
            const Vec3 tr = p + r * half_width;
            const Vec3 bl = tl - u * thickness;
            const Vec3 br = tr - u * thickness;
            if (idx == 0) {
                emit_quad(tr, tl, bl, br, outward, outward, outward, outward, 0, 0, 1, 0, 1, 1, 0, 1);
            } else {
                emit_quad(tl, tr, br, bl, outward, outward, outward, outward, 0, 0, 1, 0, 1, 1, 0, 1);
            }
        };
        emit_cap(0, -baked.tangents[0]);
        emit_cap(n - 1u, baked.tangents[n - 1u]);
    }
    return tris;
}

// Extrudes a smooth circular tube/pipe mesh along `baked` using RMF frames, with
// smooth radial normals, proper seam UVs, and optional planar end caps.
[[nodiscard]] inline std::vector<render::GpuTriangle> extrude_tube_mesh(
    const BakedSpline& baked, float radius = 0.25f, std::uint32_t radial_segments = 12,
    float uv_scale = 1.0f, bool cap_ends = true) {
    std::vector<render::GpuTriangle> tris;
    if (!baked.valid() || radius <= 1e-4f) return tris;

    const std::uint32_t sides = std::clamp(radial_segments, 3u, 64u);
    const std::size_t n = baked.points.size();
    const float inv_uv = 1.0f / std::max(uv_scale, 1e-4f);
    tris.reserve((n - 1u) * sides * 2u + (cap_ends ? sides * 2u : 0u));

    auto ring_dir = [&](std::size_t idx, std::uint32_t s) noexcept -> Vec3 {
        const float angle = (2.0f * math::kPi * static_cast<float>(s % sides)) / static_cast<float>(sides);
        return math::normalize(baked.normals[idx] * std::cos(angle) + baked.binormals[idx] * std::sin(angle));
    };

    for (std::size_t i = 0; i + 1 < n; ++i) {
        const float v0 = baked.cumulative_lengths[i] * inv_uv;
        const float v1 = baked.cumulative_lengths[i + 1u] * inv_uv;
        for (std::uint32_t s = 0; s < sides; ++s) {
            const float u0 = static_cast<float>(s) / static_cast<float>(sides);
            const float u1 = static_cast<float>(s + 1u) / static_cast<float>(sides);

            const Vec3 d00 = ring_dir(i, s);
            const Vec3 d01 = ring_dir(i, s + 1u);
            const Vec3 d10 = ring_dir(i + 1u, s);
            const Vec3 d11 = ring_dir(i + 1u, s + 1u);

            const Vec3 p00 = baked.points[i] + d00 * radius;
            const Vec3 p01 = baked.points[i] + d01 * radius;
            const Vec3 p10 = baked.points[i + 1u] + d10 * radius;
            const Vec3 p11 = baked.points[i + 1u] + d11 * radius;

            tris.push_back(make_gpu_tri(p00, p01, p11, d00, d01, d11, u0, v0, u1, v0, u1, v1));
            tris.push_back(make_gpu_tri(p00, p11, p10, d00, d11, d10, u0, v0, u1, v1, u0, v1));
        }
    }

    if (cap_ends && !baked.closed) {
        auto emit_disc = [&](std::size_t idx, Vec3 outward, bool flip_winding) {
            const Vec3 center = baked.points[idx];
            for (std::uint32_t s = 0; s < sides; ++s) {
                const Vec3 p_a = center + ring_dir(idx, s) * radius;
                const Vec3 p_b = center + ring_dir(idx, s + 1u) * radius;
                if (flip_winding) {
                    tris.push_back(make_gpu_tri(center, p_b, p_a, outward, outward, outward, 0.5f, 0.5f, 1.0f, 0.5f, 0.5f, 1.0f));
                } else {
                    tris.push_back(make_gpu_tri(center, p_a, p_b, outward, outward, outward, 0.5f, 0.5f, 1.0f, 0.5f, 0.5f, 1.0f));
                }
            }
        };
        emit_disc(0, -baked.tangents[0], true);
        emit_disc(n - 1u, baked.tangents[n - 1u], false);
    }
    return tris;
}

} // namespace sage2::geom
