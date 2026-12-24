// SPDX-License-Identifier: Apache-2.0
#include "color_lut.hpp"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>

namespace sage2::render {
std::array<float, 3> ColorLut::sample(std::array<float, 3> color) const noexcept {
    std::array<std::uint32_t, 3> at{};
    std::array<float, 3> part{}, out{};
    for (std::size_t c = 0; c < 3; ++c) {
        const float v = (color[c] - low[c]) / (high[c] - low[c]), scaled = (v > 0.0f ? std::min(v, 1.0f) : 0.0f) * static_cast<float>(size - 1u);
        at[c] = std::min(static_cast<std::uint32_t>(scaled), size - 2u);
        part[c] = scaled - static_cast<float>(at[c]);
    }
    for (std::uint32_t k = 0; k < 8; ++k) {
        const std::uint32_t r = k & 1u, g = (k >> 1) & 1u, b = k >> 2;
        const float w = (r ? part[0] : 1 - part[0]) * (g ? part[1] : 1 - part[1]) * (b ? part[2] : 1 - part[2]);
        const auto& t = texels[((at[2] + b) * std::size_t{size} + at[1] + g) * size + at[0] + r];
        for (std::size_t c = 0; c < 3; ++c) out[c] += w * t[c];
    }
    return out;
}

bool parse_cube(std::string_view text, ColorLut& out, std::string& error) {
    ColorLut lut;
    int line = 0;
    const auto fail = [&](const char* what) { error = "line " + std::to_string(line) + ": " + what; return false; };
    while (!text.empty()) {
        ++line;
        const auto end = std::min(text.find('\n'), text.size());
        std::string_view row = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (line == 1 && row.starts_with("\xEF\xBB\xBF")) row.remove_prefix(3);
        const auto word = [&] {
            const auto from = std::min(row.find_first_not_of(" \t\r"), row.size());
            row.remove_prefix(from);
            const auto w = row.substr(0, std::min(row.find_first_of(" \t\r"), row.size()));
            row.remove_prefix(w.size());
            return w;
        };
        const auto number = [](std::string_view w, float& v) {
            if (w.starts_with('+')) w.remove_prefix(1);
            const auto r = std::from_chars(w.data(), w.data() + w.size(), v);
            return !w.empty() && r.ec == std::errc{} && r.ptr == w.data() + w.size() && std::isfinite(v);
        };
        const auto first = word();
        if (first.empty() || first.front() == '#' || first == "TITLE") continue;
        if (first == "LUT_1D_SIZE") return fail("only 3D cubes are supported");
        if (first == "LUT_3D_SIZE") {
            const auto w = word();
            const auto r = std::from_chars(w.data(), w.data() + w.size(), lut.size);
            if (lut.texels.capacity() || w.empty() || r.ec != std::errc{} || r.ptr != w.data() + w.size() || lut.size < 2 || lut.size > ColorLut::kMaxFileSize) return fail("the size has to be 2 to 64, once");
            lut.texels.reserve(std::size_t{lut.size} * lut.size * lut.size);
            continue;
        }
        std::array<float, 3> v{};
        const bool low = first == "DOMAIN_MIN", high = first == "DOMAIN_MAX";
        const bool letter = (first.front() >= 'A' && first.front() <= 'Z') || (first.front() >= 'a' && first.front() <= 'z');
        if (letter && !low && !high) continue; // a keyword of some other program
        bool ok = low || high ? number(word(), v[0]) : number(first, v[0]);
        ok = ok && number(word(), v[1]) && number(word(), v[2]) && word().empty();
        if (!ok) return fail("expected three numbers");
        if (low) lut.low = v;
        else if (high) lut.high = v;
        else if (!lut.size) return fail("LUT_3D_SIZE has to come first");
        else if (lut.texels.size() == std::size_t{lut.size} * lut.size * lut.size) return fail("more colours than the size says");
        else lut.texels.push_back(v);
    }
    if (!lut.size || lut.texels.size() != std::size_t{lut.size} * lut.size * lut.size) return fail("fewer colours than the size says");
    for (std::size_t c = 0; c < 3; ++c) if (!(lut.high[c] > lut.low[c])) return fail("DOMAIN_MAX has to be above DOMAIN_MIN");
    out = std::move(lut);
    return true;
}

std::uint64_t lut_texel(std::array<float, 3> color) noexcept {
    const auto half = [](float v) -> std::uint64_t {
        v = v > 0.0f ? std::min(v, 1.0f) : 0.0f;
        if (v < 6.103515625e-05f) return static_cast<std::uint64_t>(v * 16777216.0f + 0.5f); // subnormal
        const auto bits = std::bit_cast<std::uint32_t>(v) + 0x1000u; // round to 10 bits
        return ((bits >> 13) - (112u << 10)) & 0x7fffu;
    };
    return half(color[0]) | half(color[1]) << 16 | half(color[2]) << 32 | std::uint64_t{0x3c00} << 48;
}
void append_lut(std::vector<std::uint64_t>& out, const ColorLut& lut) {
    constexpr float step = 1.0f / static_cast<float>(ColorLut::kSize - 1u);
    for (std::uint32_t b = 0; b < ColorLut::kSize; ++b) for (std::uint32_t g = 0; g < ColorLut::kSize; ++g) for (std::uint32_t r = 0; r < ColorLut::kSize; ++r)
        out.push_back(lut_texel(lut.sample({static_cast<float>(r) * step, static_cast<float>(g) * step, static_cast<float>(b) * step})));
}
} // namespace sage2::render
