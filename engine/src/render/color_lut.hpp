// SPDX-License-Identifier: Apache-2.0
// Colour-grading cubes: display-encoded sRGB in, display-encoded sRGB out, red fastest.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sage2::render {
struct ColorLut {
    static constexpr std::uint32_t kSize = 32, kMaxFileSize = 64; // edge on the GPU; largest edge read from a file
    std::uint32_t size{};
    std::array<float, 3> low{0, 0, 0}, high{1, 1, 1}; // the input range the cube spans
    std::vector<std::array<float, 3>> texels;         // size^3
    [[nodiscard]] std::array<float, 3> sample(std::array<float, 3> color) const noexcept; // trilinear, clamped
};
// Adobe/Iridas .cube text, 3D only. False with "line N: what is wrong" in `error`.
[[nodiscard]] bool parse_cube(std::string_view text, ColorLut& out, std::string& error);
// One texel of R16G16B16A16_SFLOAT, for values in 0..1.
[[nodiscard]] std::uint64_t lut_texel(std::array<float, 3> color) noexcept;
// Appends kSize^3 of them, as the present pass samples them.
void append_lut(std::vector<std::uint64_t>& out, const ColorLut& lut);
} // namespace sage2::render
