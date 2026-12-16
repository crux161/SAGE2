// SPDX-License-Identifier: Apache-2.0
// Minimal C++23 3D math, physical-lens camera helpers (adapted from legacy
// SAGE sage_r3d_cinematic.c), and PBR/tonemapping reference math (adapted from
// legacy SAGE sage_material.c) — zero exceptions, zero RTTI, zero external deps.
#pragma once

#include <sage2/sage2_abi.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace sage2::math {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kInvPi = 0.31830988618379067154f;
inline constexpr float kDegToRad = kPi / 180.0f;

struct Vec3 {
    float x{}, y{}, z{};
    constexpr float operator[](int i) const noexcept { return i == 0 ? x : (i == 1 ? y : z); }
    constexpr float& operator[](int i) noexcept { return i == 0 ? x : (i == 1 ? y : z); }
};

struct Vec4 {
    float x{}, y{}, z{}, w{};
};

struct Mat4 {
    // Column-major 4x4 matrix (m[col * 4 + row]), matching Vulkan/Slang/GLSL.
    float m[16]{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
};

[[nodiscard]] constexpr Vec3 operator+(Vec3 a, Vec3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
[[nodiscard]] constexpr Vec3 operator-(Vec3 a, Vec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
[[nodiscard]] constexpr Vec3 operator-(Vec3 a) noexcept { return {-a.x, -a.y, -a.z}; }
[[nodiscard]] constexpr Vec3 operator*(Vec3 a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
[[nodiscard]] constexpr Vec3 operator*(float s, Vec3 a) noexcept { return a * s; }
[[nodiscard]] constexpr Vec3 operator*(Vec3 a, Vec3 b) noexcept { return {a.x * b.x, a.y * b.y, a.z * b.z}; }

[[nodiscard]] constexpr float dot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
[[nodiscard]] constexpr Vec3 cross(Vec3 a, Vec3 b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
[[nodiscard]] inline float length(Vec3 a) noexcept { return std::sqrt(dot(a, a)); }
[[nodiscard]] inline Vec3 normalize(Vec3 a) noexcept {
    const float len = length(a);
    return len > 1e-7f ? a * (1.0f / len) : Vec3{0.0f, 1.0f, 0.0f};
}
[[nodiscard]] constexpr Vec3 min3(Vec3 a, Vec3 b) noexcept {
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
}
[[nodiscard]] constexpr Vec3 max3(Vec3 a, Vec3 b) noexcept {
    return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
}

[[nodiscard]] inline Mat4 mat4_identity() noexcept { return Mat4{}; }

[[nodiscard]] inline Mat4 mat4_mul(const Mat4& a, const Mat4& b) noexcept {
    Mat4 r{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a.m[k * 4 + row] * b.m[col * 4 + k];
            r.m[col * 4 + row] = sum;
        }
    }
    return r;
}

[[nodiscard]] inline Vec3 transform_point(const Mat4& m, Vec3 p) noexcept {
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14],
    };
}

[[nodiscard]] inline Vec3 transform_vector(const Mat4& m, Vec3 v) noexcept {
    return {
        m.m[0] * v.x + m.m[4] * v.y + m.m[8] * v.z,
        m.m[1] * v.x + m.m[5] * v.y + m.m[9] * v.z,
        m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z,
    };
}

[[nodiscard]] inline Mat4 mat4_from_trs(const Sage2Transform& t) noexcept {
    const float qlen = std::sqrt(t.rotation.x * t.rotation.x + t.rotation.y * t.rotation.y +
                                 t.rotation.z * t.rotation.z + t.rotation.w * t.rotation.w);
    const float inv = qlen > 1e-7f ? 1.0f / qlen : 1.0f;
    const float x = qlen > 1e-7f ? t.rotation.x * inv : 0.0f;
    const float y = qlen > 1e-7f ? t.rotation.y * inv : 0.0f;
    const float z = qlen > 1e-7f ? t.rotation.z * inv : 0.0f;
    const float w = qlen > 1e-7f ? t.rotation.w * inv : 1.0f;

    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;

    const float sx = t.scale.x, sy = t.scale.y, sz = t.scale.z;
    Mat4 out{};
    out.m[0]  = (1.0f - 2.0f * (yy + zz)) * sx;
    out.m[1]  = (2.0f * (xy + wz)) * sx;
    out.m[2]  = (2.0f * (xz - wy)) * sx;
    out.m[3]  = 0.0f;

    out.m[4]  = (2.0f * (xy - wz)) * sy;
    out.m[5]  = (1.0f - 2.0f * (xx + zz)) * sy;
    out.m[6]  = (2.0f * (yz + wx)) * sy;
    out.m[7]  = 0.0f;

    out.m[8]  = (2.0f * (xz + wy)) * sz;
    out.m[9]  = (2.0f * (yz - wx)) * sz;
    out.m[10] = (1.0f - 2.0f * (xx + yy)) * sz;
    out.m[11] = 0.0f;

    out.m[12] = t.position.x;
    out.m[13] = t.position.y;
    out.m[14] = t.position.z;
    out.m[15] = 1.0f;
    return out;
}

// General affine / 4x4 inverse (Gauss-Jordan with partial pivoting).
[[nodiscard]] inline Mat4 mat4_inverse(const Mat4& src) noexcept {
    double a[4][8]{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            a[row][col] = static_cast<double>(src.m[col * 4 + row]);
            a[row][col + 4] = (row == col) ? 1.0 : 0.0;
        }
    }
    for (int i = 0; i < 4; ++i) {
        int pivot = i;
        double best = std::abs(a[i][i]);
        for (int r = i + 1; r < 4; ++r) {
            if (std::abs(a[r][i]) > best) { best = std::abs(a[r][i]); pivot = r; }
        }
        if (best < 1e-12) return mat4_identity();
        if (pivot != i) {
            for (int c = 0; c < 8; ++c) std::swap(a[i][c], a[pivot][c]);
        }
        const double inv = 1.0 / a[i][i];
        for (int c = 0; c < 8; ++c) a[i][c] *= inv;
        for (int r = 0; r < 4; ++r) {
            if (r == i) continue;
            const double factor = a[r][i];
            for (int c = 0; c < 8; ++c) a[r][c] -= factor * a[i][c];
        }
    }
    Mat4 out{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            out.m[col * 4 + row] = static_cast<float>(a[row][col + 4]);
        }
    }
    return out;
}

// Camera world-from-local matrix from position + yaw/pitch (right-handed, +Y up, -Z forward).
[[nodiscard]] inline Mat4 camera_transform(Vec3 pos, float yaw_deg, float pitch_deg) noexcept {
    const float yaw = yaw_deg * kDegToRad;
    const float pitch = std::clamp(pitch_deg, -89.0f, 89.0f) * kDegToRad;
    const float cy = std::cos(yaw), sy = std::sin(yaw);
    const float cp = std::cos(pitch), sp = std::sin(pitch);

    const Vec3 forward = normalize({sy * cp, sp, -cy * cp});
    const Vec3 right = normalize(cross(forward, {0.0f, 1.0f, 0.0f}));
    const Vec3 up = cross(right, forward);

    Mat4 out{};
    out.m[0] = right.x;   out.m[1] = right.y;   out.m[2] = right.z;   out.m[3] = 0.0f;
    out.m[4] = up.x;      out.m[5] = up.y;      out.m[6] = up.z;      out.m[7] = 0.0f;
    out.m[8] = -forward.x;out.m[9] = -forward.y;out.m[10] = -forward.z;out.m[11] = 0.0f;
    out.m[12] = pos.x;    out.m[13] = pos.y;    out.m[14] = pos.z;    out.m[15] = 1.0f;
    return out;
}

// Physical-lens vertical FOV from focal length (35mm full-frame 24mm sensor height),
// adapted from legacy SAGE sage_r3d_cinematic.c.
[[nodiscard]] inline float resolve_fov_y_deg(float fov_y_deg, float focal_length_mm) noexcept {
    if (focal_length_mm > 1e-3f) {
        constexpr float sensor_height_mm = 24.0f;
        const float fov = 2.0f * std::atan(sensor_height_mm * 0.5f / focal_length_mm) * (180.0f / kPi);
        return std::clamp(fov, 5.0f, 150.0f);
    }
    return std::clamp(fov_y_deg > 1.0f ? fov_y_deg : 50.0f, 5.0f, 150.0f);
}

// Reference Oren-Nayar qualitative diffuse factor (from legacy SAGE sage_material.c).
[[nodiscard]] inline float oren_nayar_diffuse(float n_dot_l, float n_dot_v, float l_dot_v, float roughness) noexcept {
    const float sigma2 = roughness * roughness;
    const float a = 1.0f - 0.5f * (sigma2 / (sigma2 + 0.33f));
    const float b = 0.45f * (sigma2 / (sigma2 + 0.09f));
    const float s = l_dot_v - n_dot_l * n_dot_v;
    const float t = s > 0.0f ? std::max(n_dot_l, n_dot_v) : 1.0f;
    return std::max(0.0f, a + b * (s / std::max(t, 1e-4f)));
}

// Reference AgX filmic tonemapper (matches shaders/present.slang).
[[nodiscard]] inline Vec3 tonemap_agx(Vec3 x) noexcept {
    x = {std::max(0.0f, x.x), std::max(0.0f, x.y), std::max(0.0f, x.z)};
    // Inset matrix (AgX default)
    Vec3 v{
        0.842479062253094f * x.x + 0.0784335999999992f * x.y + 0.0792237451477643f * x.z,
        0.0423282422610123f * x.x + 0.878468636469772f * x.y + 0.0791661274605434f * x.z,
        0.0423756549057051f * x.x + 0.0784336f * x.y + 0.879142973793104f * x.z,
    };
    constexpr float min_ev = -12.47393f;
    constexpr float max_ev = 4.026069f;
    auto log_encode = [](float c) {
        const float l = std::log2(std::max(c, 1e-10f));
        return std::clamp((l - min_ev) / (max_ev - min_ev), 0.0f, 1.0f);
    };
    auto sigmoid = [](float t) {
        const float t2 = t * t;
        const float t4 = t2 * t2;
        return 15.5f * t4 * t2 - 40.14f * t4 * t + 31.96f * t4 - 6.868f * t2 * t + 0.4298f * t2 + 0.1191f * t - 0.00232f;
    };
    v = {sigmoid(log_encode(v.x)), sigmoid(log_encode(v.y)), sigmoid(log_encode(v.z))};
    // Outset matrix
    Vec3 out{
        1.19687900512017f * v.x - 0.0980208811401368f * v.y - 0.0990297440797205f * v.z,
        -0.0528968517574562f * v.x + 1.15190312990417f * v.y - 0.0989611768448433f * v.z,
        -0.0529716355144438f * v.x - 0.0980434501171241f * v.y + 1.15107367264116f * v.z,
    };
    // AgX sigmoid produces display-encoded sRGB; linearize to match shaders/present.slang.
    auto lin = [](float c) { return std::pow(std::clamp(c, 0.0f, 1.0f), 2.2f); };
    return {lin(out.x), lin(out.y), lin(out.z)};
}

} // namespace sage2::math
