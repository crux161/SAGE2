// SPDX-License-Identifier: Apache-2.0
// M9 fog volume, CPU half: what shaders/world_fog.slangh needs to know about the view. Shared by the world
// renderer and tests/volume_fog_vk_test.cpp, so the test measures the cell layout the game draws with.
#pragma once
#include "math.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sage2::render {

inline constexpr std::uint32_t kFogWide = 160, kFogHigh = 90, kFogDeep = 128; // kFogCells
inline constexpr float kFogBegin = 1.0f, kFogEnd = 768.0f; // metres of depth; plain haze goes on from the end
inline constexpr float kMistPerMetre = 0.15f, kMistHeight = 5.0f; // extinction on the ground at mist = 1, and how high it lies
inline constexpr std::uint32_t kFogFrames = 12; // frames that the picture averages over once it has settled

struct FogUniforms {
    float eye[4], forward[4], across[4], down[4];
    float eye_was[4], forward_was[4], across_was[4], down_was[4];
    float jitter[4], sun[4], cluster[4], mist[4], fixture[4], air[4];
    float csm_vp_r[3][4][4];
};
static_assert(sizeof(FogUniforms) == 416);

struct FogView { // relative to the render origin of its own frame
    math::Vec3 eye{}, forward{0, 0, -1}, right{1, 0, 0}, up{0, 1, 0};
    float tan_x{1}, tan_y{1}; // half the picture at depth 1
};
[[nodiscard]] inline FogView fog_view(math::Vec3 eye, float yaw_deg, float pitch_deg, float fov_y_rad, float aspect) noexcept {
    const auto world = math::camera_transform(eye, yaw_deg, pitch_deg);
    const auto& m = world.m;
    const float t = std::tan(fov_y_rad * 0.5f);
    return {eye, {-m[8], -m[9], -m[10]}, {m[0], m[1], m[2]}, {m[4], m[5], m[6]}, t * aspect, t};
}

[[nodiscard]] inline float fog_radical(std::uint32_t i, std::uint32_t base) noexcept { // Halton, 0 .. 1
    float f = 1.0f, r = 0.0f;
    for (; i; i /= base) { f /= static_cast<float>(base); r += f * static_cast<float>(i % base); }
    return r;
}

// `moved` is this frame's origin minus the last one's; `settled` counts the frames averaged so far, 0 = start over.
inline void fog_look(FogUniforms& u, const FogView& now, const FogView& was, math::Vec3 moved, std::uint32_t settled, std::uint64_t frame) noexcept {
    const auto put = [](float (&o)[4], math::Vec3 v, float k, float w) { o[0] = v.x * k; o[1] = v.y * k; o[2] = v.z * k; o[3] = w; };
    put(u.eye, now.eye, 1.0f, kFogBegin); put(u.forward, now.forward, 1.0f, kFogEnd);
    put(u.across, now.right, now.tan_x, std::log(kFogEnd / kFogBegin));
    put(u.down, now.up, -now.tan_y, 1.0f / static_cast<float>(std::min(settled, kFogFrames - 1) + 1));
    put(u.eye_was, was.eye, 1.0f, settled ? 1.0f : 0.0f);
    u.eye_was[0] -= moved.x; u.eye_was[1] -= moved.y; u.eye_was[2] -= moved.z;
    put(u.forward_was, was.forward, 1.0f, 0.0f);
    put(u.across_was, was.right, 1.0f / was.tan_x, 0.0f); put(u.down_was, was.up, -1.0f / was.tan_y, 0.0f);
    const auto i = static_cast<std::uint32_t>(frame % 16) + 1; // the same 16 frames over and over, like the picture's own jitter
    u.jitter[0] = fog_radical(i, 2); u.jitter[1] = fog_radical(i, 3); u.jitter[2] = fog_radical(i, 5);
}

} // namespace sage2::render
