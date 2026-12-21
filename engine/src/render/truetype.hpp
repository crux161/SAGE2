// SPDX-License-Identifier: Apache-2.0
// Pure C++23 TrueType (.ttf) SFNT Binary Parser, Y-Monotonic Quadratic Bezier
// Preprocessor, GPU Curve Packing, and Reference CPU Coverage Evaluator.
//
// Adapted from reference/Text-Rendering (SebText) with fixes:
//   - All-off-curve TrueType contours handled cleanly (implied start midpoint)
//   - De Casteljau exact Y-turning-point splitting (zero tangent-slope divisions)
//   - Full 2.14 fixed-point 2x2 affine matrix support for compound glyphs + recursion guard
//   - Precomputed per-curve [min_y, max_y] bounds for fast GPU scanline culling
//   - UTF-8 decoding with BMP & supplementary plane support (cmap Format 4 & Format 12)
//
// Pure C++23, zero exceptions, zero RTTI, zero external dependencies.
#pragma once

#include <sage2/sage2_overlay_abi.h>
#include <ankerl/unordered_dense.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <expected>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sage2::render {

// std430 — 32 bytes exact. Strictly Y-monotonic quadratic Bezier curve in glyph-centered EM space.
struct alignas(16) GpuQuadBezier {
    float p0x{}, p0y{};
    float p1x{}, p1y{};
    float p2x{}, p2y{};
    float min_y{}, max_y{};
};
static_assert(sizeof(GpuQuadBezier) == 32);

// std430 — 48 bytes exact. Per-character GPU text instance.
struct alignas(16) GpuGlyphInstance {
    float pos[2]{};        // top-left quad position in screen pixels
    float size[2]{};       // quad width, height in screen pixels
    float glyph_size[2]{}; // glyph local EM bounding size (padded for AA)
    std::uint32_t curve_offset{};
    std::uint32_t curve_count{};
    float color[4]{1.0f, 1.0f, 1.0f, 1.0f};
};
static_assert(sizeof(GpuGlyphInstance) == 48);

struct VectorGlyphInfo {
    std::uint32_t glyph_index{};
    std::uint32_t curve_offset{};
    std::uint32_t curve_count{};
    float min_x_em{};
    float min_y_em{};
    float max_x_em{};
    float max_y_em{};
    float advance_em{0.5f};
    float lsb_em{0.0f};
};

struct VectorFont {
    std::uint32_t units_per_em{1000};
    float ascender_em{0.8f};
    float descender_em{-0.2f};
    float line_height_em{1.2f};
    float space_advance_em{0.333f};
    std::vector<GpuQuadBezier> curves;
    std::vector<VectorGlyphInfo> glyphs; // indexed by glyph_index
    ankerl::unordered_dense::map<std::uint32_t, std::uint32_t> codepoint_to_glyph;

    [[nodiscard]] const VectorGlyphInfo* find_codepoint(std::uint32_t cp) const noexcept {
        if (glyphs.empty()) return nullptr;
        const auto it = codepoint_to_glyph.find(cp);
        if (it != codepoint_to_glyph.end() && it->second < glyphs.size()) {
            return &glyphs[it->second];
        }
        return &glyphs[0]; // .notdef missing glyph
    }

    [[nodiscard]] Sage2FontMetrics metrics() const noexcept {
        return Sage2FontMetrics{
            units_per_em,
            static_cast<std::uint32_t>(glyphs.size()),
            ascender_em,
            descender_em,
            line_height_em,
            space_advance_em,
            static_cast<std::uint32_t>(curves.size()),
            0u,
        };
    }
};

namespace ttf_detail {

struct ByteReader {
    std::span<const std::uint8_t> data;
    std::size_t pos{0};

    [[nodiscard]] bool can_read(std::size_t n) const noexcept {
        return pos <= data.size() && n <= data.size() - pos;
    }
    [[nodiscard]] bool seek(std::size_t offset) noexcept {
        if (offset > data.size()) return false;
        pos = offset;
        return true;
    }
    [[nodiscard]] bool skip(std::size_t n) noexcept {
        if (!can_read(n)) return false;
        pos += n;
        return true;
    }
    [[nodiscard]] bool read_u8(std::uint8_t& out) noexcept {
        if (!can_read(1)) return false;
        out = data[pos++];
        return true;
    }
    [[nodiscard]] bool read_u16(std::uint16_t& out) noexcept {
        if (!can_read(2)) return false;
        out = static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[pos]) << 8) | data[pos + 1]);
        pos += 2;
        return true;
    }
    [[nodiscard]] bool read_i16(std::int16_t& out) noexcept {
        std::uint16_t u{};
        if (!read_u16(u)) return false;
        out = static_cast<std::int16_t>(u);
        return true;
    }
    [[nodiscard]] bool read_u32(std::uint32_t& out) noexcept {
        if (!can_read(4)) return false;
        out = (static_cast<std::uint32_t>(data[pos]) << 24) |
              (static_cast<std::uint32_t>(data[pos + 1]) << 16) |
              (static_cast<std::uint32_t>(data[pos + 2]) << 8) |
              static_cast<std::uint32_t>(data[pos + 3]);
        pos += 4;
        return true;
    }
    [[nodiscard]] bool read_f2dot14(float& out) noexcept {
        std::int16_t raw{};
        if (!read_i16(raw)) return false;
        out = static_cast<float>(raw) / 16384.0f;
        return true;
    }
};

constexpr std::uint32_t make_tag(char a, char b, char c, char d) noexcept {
    return (static_cast<std::uint32_t>(static_cast<std::uint8_t>(a)) << 24) |
           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(b)) << 16) |
           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(c)) << 8) |
           static_cast<std::uint32_t>(static_cast<std::uint8_t>(d));
}

struct RawPoint {
    float x{};
    float y{};
    bool on_curve{};
};

struct RawGlyph {
    std::vector<RawPoint> points;
    std::vector<std::uint32_t> contour_ends;
    float min_x{}, min_y{}, max_x{}, max_y{};
    bool has_outline{};
};

inline bool read_glyph_recursive(std::span<const std::uint8_t> bytes,
                                 std::uint32_t glyf_offset,
                                 std::span<const std::uint32_t> loca_offsets,
                                 std::uint32_t glyph_index,
                                 RawGlyph& out,
                                 int depth = 0) {
    if (depth > 8 || glyph_index + 1 >= loca_offsets.size()) return false;
    const std::uint32_t g_start = loca_offsets[glyph_index];
    const std::uint32_t g_end = loca_offsets[glyph_index + 1];
    if (g_end <= g_start) return true; // Empty glyph (e.g. space)

    ByteReader r{bytes, 0};
    if (!r.seek(static_cast<std::size_t>(glyf_offset) + g_start)) return false;

    std::int16_t num_contours{}, x_min{}, y_min{}, x_max{}, y_max{};
    if (!r.read_i16(num_contours) || !r.read_i16(x_min) || !r.read_i16(y_min) ||
        !r.read_i16(x_max) || !r.read_i16(y_max)) {
        return false;
    }
    out.min_x = static_cast<float>(x_min);
    out.min_y = static_cast<float>(y_min);
    out.max_x = static_cast<float>(x_max);
    out.max_y = static_cast<float>(y_max);

    if (num_contours >= 0) {
        if (num_contours == 0) return true;
        out.contour_ends.resize(static_cast<std::size_t>(num_contours));
        std::uint16_t max_pt = 0;
        for (int c = 0; c < num_contours; ++c) {
            std::uint16_t end_idx{};
            if (!r.read_u16(end_idx)) return false;
            out.contour_ends[static_cast<std::size_t>(c)] = end_idx;
            if (end_idx > max_pt) max_pt = end_idx;
        }
        const std::size_t num_points = static_cast<std::size_t>(max_pt) + 1u;

        std::uint16_t inst_len{};
        if (!r.read_u16(inst_len) || !r.skip(inst_len)) return false;

        std::vector<std::uint8_t> flags;
        flags.reserve(num_points);
        while (flags.size() < num_points) {
            std::uint8_t f{};
            if (!r.read_u8(f)) return false;
            flags.push_back(f);
            if ((f & 0x08u) != 0u) {
                std::uint8_t repeat{};
                if (!r.read_u8(repeat)) return false;
                for (std::uint32_t k = 0; k < repeat && flags.size() < num_points; ++k) {
                    flags.push_back(f);
                }
            }
        }

        out.points.resize(num_points);
        std::int32_t cur_x = 0;
        for (std::size_t i = 0; i < num_points; ++i) {
            const std::uint8_t f = flags[i];
            const bool short_x = (f & 0x02u) != 0u;
            const bool same_or_pos = (f & 0x10u) != 0u;
            if (short_x) {
                std::uint8_t dx{};
                if (!r.read_u8(dx)) return false;
                cur_x += same_or_pos ? static_cast<std::int32_t>(dx) : -static_cast<std::int32_t>(dx);
            } else if (!same_or_pos) {
                std::int16_t dx{};
                if (!r.read_i16(dx)) return false;
                cur_x += dx;
            }
            out.points[i].x = static_cast<float>(cur_x);
            out.points[i].on_curve = (f & 0x01u) != 0u;
        }

        std::int32_t cur_y = 0;
        for (std::size_t i = 0; i < num_points; ++i) {
            const std::uint8_t f = flags[i];
            const bool short_y = (f & 0x04u) != 0u;
            const bool same_or_pos = (f & 0x20u) != 0u;
            if (short_y) {
                std::uint8_t dy{};
                if (!r.read_u8(dy)) return false;
                cur_y += same_or_pos ? static_cast<std::int32_t>(dy) : -static_cast<std::int32_t>(dy);
            } else if (!same_or_pos) {
                std::int16_t dy{};
                if (!r.read_i16(dy)) return false;
                cur_y += dy;
            }
            out.points[i].y = static_cast<float>(cur_y);
        }
        out.has_outline = !out.points.empty();
        return true;
    }

    // Compound glyph (num_contours < 0): resolve all component transforms
    constexpr std::uint16_t kArg1And2AreWords = 0x0001u;
    constexpr std::uint16_t kArgsAreXYValues = 0x0002u;
    constexpr std::uint16_t kWeHaveAScale = 0x0008u;
    constexpr std::uint16_t kMoreComponents = 0x0020u;
    constexpr std::uint16_t kWeHaveAnXAndYScale = 0x0040u;
    constexpr std::uint16_t kWeHaveATwoByTwo = 0x0080u;

    for (int guard = 0; guard < 64; ++guard) {
        std::uint16_t flags{}, comp_idx{};
        if (!r.read_u16(flags) || !r.read_u16(comp_idx)) return false;

        float dx = 0.0f, dy = 0.0f;
        if ((flags & kArg1And2AreWords) != 0u) {
            std::int16_t a1{}, a2{};
            if (!r.read_i16(a1) || !r.read_i16(a2)) return false;
            if ((flags & kArgsAreXYValues) != 0u) { dx = static_cast<float>(a1); dy = static_cast<float>(a2); }
        } else {
            std::uint8_t a1{}, a2{};
            if (!r.read_u8(a1) || !r.read_u8(a2)) return false;
            if ((flags & kArgsAreXYValues) != 0u) {
                dx = static_cast<float>(static_cast<std::int8_t>(a1));
                dy = static_cast<float>(static_cast<std::int8_t>(a2));
            }
        }

        float m00 = 1.0f, m01 = 0.0f, m10 = 0.0f, m11 = 1.0f;
        if ((flags & kWeHaveAScale) != 0u) {
            if (!r.read_f2dot14(m00)) return false;
            m11 = m00;
        } else if ((flags & kWeHaveAnXAndYScale) != 0u) {
            if (!r.read_f2dot14(m00) || !r.read_f2dot14(m11)) return false;
        } else if ((flags & kWeHaveATwoByTwo) != 0u) {
            if (!r.read_f2dot14(m00) || !r.read_f2dot14(m01) || !r.read_f2dot14(m10) || !r.read_f2dot14(m11)) return false;
        }

        if (comp_idx != glyph_index) {
            RawGlyph sub{};
            if (read_glyph_recursive(bytes, glyf_offset, loca_offsets, comp_idx, sub, depth + 1) && sub.has_outline) {
                const std::uint32_t base_pt = static_cast<std::uint32_t>(out.points.size());
                for (const auto& p : sub.points) {
                    const float tx = m00 * p.x + m10 * p.y + dx;
                    const float ty = m01 * p.x + m11 * p.y + dy;
                    out.points.push_back({tx, ty, p.on_curve});
                }
                for (const auto ce : sub.contour_ends) {
                    out.contour_ends.push_back(base_pt + ce);
                }
                out.has_outline = true;
            }
        }
        if ((flags & kMoreComponents) == 0u) break;
    }
    return true;
}

inline void append_monotonic_quad(std::vector<GpuQuadBezier>& dst,
                                  float p0x, float p0y,
                                  float p1x, float p1y,
                                  float p2x, float p2y) {
    auto push_seg = [&](float ax, float ay, float bx, float by, float cx, float cy) {
        if (std::abs(ay - by) < 1e-7f && std::abs(by - cy) < 1e-7f) return; // Horizontal segment contributes 0 crossings
        const float lo = std::min(ay, cy);
        const float hi = std::max(ay, cy);
        dst.push_back(GpuQuadBezier{ax, ay, bx, by, cx, cy, lo, hi});
    };

    const float lo = std::min(p0y, p2y);
    const float hi = std::max(p0y, p2y);
    if (p1y < lo - 1e-6f || p1y > hi + 1e-6f) {
        // Exact De Casteljau split at vertical turning point B'_y(t) = 0:
        //   t = (p0y - p1y) / (p0y - 2*p1y + p2y)
        const float denom = p0y - 2.0f * p1y + p2y;
        if (std::abs(denom) > 1e-7f) {
            const float t = std::clamp((p0y - p1y) / denom, 0.0f, 1.0f);
            const float q0x = p0x + (p1x - p0x) * t;
            const float q0y = p0y + (p1y - p0y) * t;
            const float q1x = p1x + (p2x - p1x) * t;
            const float q1y = p1y + (p2y - p1y) * t;
            const float mx = q0x + (q1x - q0x) * t;
            const float my = q0y + (q1y - q0y) * t;
            push_seg(p0x, p0y, q0x, q0y, mx, my);
            push_seg(mx, my, q1x, q1y, p2x, p2y);
            return;
        }
    }
    push_seg(p0x, p0y, p1x, p1y, p2x, p2y);
}

inline void build_glyph_curves(const RawGlyph& raw, float inv_upm, float cx_em, float cy_em,
                               std::vector<GpuQuadBezier>& dst) {
    std::size_t start_idx = 0;
    for (const std::uint32_t end_u : raw.contour_ends) {
        const std::size_t end_idx = static_cast<std::size_t>(end_u);
        if (end_idx < start_idx || end_idx >= raw.points.size()) {
            start_idx = end_idx + 1u;
            continue;
        }
        const std::size_t len = end_idx - start_idx + 1u;
        if (len < 2) {
            start_idx = end_idx + 1u;
            continue;
        }

        // Reconstruct explicit (on, off, on, off, ...) sequence, including all-off-curve contours!
        std::vector<RawPoint> expanded;
        expanded.reserve(len * 2u + 2u);

        int first_on = -1;
        for (std::size_t i = 0; i < len; ++i) {
            if (raw.points[start_idx + i].on_curve) {
                first_on = static_cast<int>(i);
                break;
            }
        }

        auto scaled = [&](const RawPoint& p) noexcept -> RawPoint {
            return {p.x * inv_upm - cx_em, p.y * inv_upm - cy_em, p.on_curve};
        };

        if (first_on < 0) {
            // All-off-curve contour: start at implied midpoint between last and first control points.
            const RawPoint p_last = scaled(raw.points[start_idx + len - 1u]);
            const RawPoint p_first = scaled(raw.points[start_idx]);
            const RawPoint start_mid{(p_last.x + p_first.x) * 0.5f, (p_last.y + p_first.y) * 0.5f, true};
            expanded.push_back(start_mid);
            for (std::size_t i = 0; i < len; ++i) {
                const RawPoint cur = scaled(raw.points[start_idx + i]);
                const RawPoint nxt = scaled(raw.points[start_idx + ((i + 1u) % len)]);
                expanded.push_back(cur);
                expanded.push_back({(cur.x + nxt.x) * 0.5f, (cur.y + nxt.y) * 0.5f, true});
            }
        } else {
            const std::size_t base = static_cast<std::size_t>(first_on);
            for (std::size_t i = 0; i < len; ++i) {
                const RawPoint cur = scaled(raw.points[start_idx + ((base + i) % len)]);
                const RawPoint nxt = scaled(raw.points[start_idx + ((base + i + 1u) % len)]);
                expanded.push_back(cur);
                if ((!cur.on_curve && !nxt.on_curve) || (cur.on_curve && nxt.on_curve)) {
                    expanded.push_back({(cur.x + nxt.x) * 0.5f, (cur.y + nxt.y) * 0.5f, !cur.on_curve});
                }
            }
            expanded.push_back(expanded.front());
        }

        for (std::size_t i = 0; i + 2 < expanded.size(); i += 2) {
            append_monotonic_quad(dst,
                                  expanded[i].x, expanded[i].y,
                                  expanded[i + 1u].x, expanded[i + 1u].y,
                                  expanded[i + 2u].x, expanded[i + 2u].y);
        }
        start_idx = end_idx + 1u;
    }
}

} // namespace ttf_detail

// Parses an in-memory TrueType (.ttf) file into a GPU-ready VectorFont.
[[nodiscard]] inline std::expected<VectorFont, std::string> parse_truetype_memory(
    std::span<const std::uint8_t> bytes) {
    using namespace ttf_detail;
    ByteReader r{bytes, 0};

    std::uint32_t sfnt_ver{};
    std::uint16_t num_tables{};
    if (!r.read_u32(sfnt_ver) || !r.read_u16(num_tables) || !r.skip(6)) {
        return std::unexpected("Invalid SFNT header");
    }
    if (sfnt_ver != 0x00010000u && sfnt_ver != make_tag('t', 'r', 'u', 'e')) {
        return std::unexpected("Unsupported font format (TrueType quadratic outlines required)");
    }

    ankerl::unordered_dense::map<std::uint32_t, std::uint32_t> tables;
    for (std::uint16_t i = 0; i < num_tables; ++i) {
        std::uint32_t tag{}, checksum{}, offset{}, length{};
        if (!r.read_u32(tag) || !r.read_u32(checksum) || !r.read_u32(offset) || !r.read_u32(length)) {
            return std::unexpected("Truncated SFNT table directory");
        }
        tables[tag] = offset;
    }

    auto require_table = [&](std::uint32_t tag) -> std::expected<std::uint32_t, std::string> {
        const auto it = tables.find(tag);
        if (it == tables.end()) return std::unexpected("Missing required TrueType table");
        return it->second;
    };

    const auto head_off = require_table(make_tag('h', 'e', 'a', 'd'));
    const auto maxp_off = require_table(make_tag('m', 'a', 'x', 'p'));
    const auto loca_off = require_table(make_tag('l', 'o', 'c', 'a'));
    const auto glyf_off = require_table(make_tag('g', 'l', 'y', 'f'));
    const auto cmap_off = require_table(make_tag('c', 'm', 'a', 'p'));
    const auto hhea_off = require_table(make_tag('h', 'h', 'e', 'a'));
    const auto hmtx_off = require_table(make_tag('h', 'm', 't', 'x'));
    if (!head_off || !maxp_off || !loca_off || !glyf_off || !cmap_off || !hhea_off || !hmtx_off) {
        return std::unexpected("TrueType font is missing one or more required tables (head/maxp/loca/glyf/cmap/hhea/hmtx)");
    }

    // 1. head: unitsPerEm & indexToLocFormat
    VectorFont font{};
    std::uint16_t upm = 1000;
    std::int16_t index_to_loc_format = 0;
    if (!r.seek(*head_off + 18u) || !r.read_u16(upm) || !r.seek(*head_off + 50u) || !r.read_i16(index_to_loc_format)) {
        return std::unexpected("Failed to read head table");
    }
    if (upm == 0) return std::unexpected("Invalid unitsPerEm == 0");
    font.units_per_em = upm;
    const float inv_upm = 1.0f / static_cast<float>(upm);

    // 2. maxp: numGlyphs
    std::uint16_t num_glyphs = 0;
    if (!r.seek(*maxp_off + 4u) || !r.read_u16(num_glyphs) || num_glyphs == 0) {
        return std::unexpected("Failed to read maxp numGlyphs");
    }

    // 3. hhea: ascender, descender, lineGap, numOfLongHorMetrics
    std::int16_t ascender{}, descender{}, line_gap{};
    std::uint16_t num_hmetrics{};
    if (!r.seek(*hhea_off + 4u) || !r.read_i16(ascender) || !r.read_i16(descender) ||
        !r.read_i16(line_gap) || !r.seek(*hhea_off + 34u) || !r.read_u16(num_hmetrics)) {
        return std::unexpected("Failed to read hhea table");
    }
    font.ascender_em = static_cast<float>(ascender) * inv_upm;
    font.descender_em = static_cast<float>(descender) * inv_upm;
    font.line_height_em = std::max(0.5f, static_cast<float>(ascender - descender + line_gap) * inv_upm);

    // 4. loca: glyph offsets
    std::vector<std::uint32_t> loca(static_cast<std::size_t>(num_glyphs) + 1u);
    if (!r.seek(*loca_off)) return std::unexpected("Invalid loca offset");
    for (std::size_t i = 0; i < loca.size(); ++i) {
        if (index_to_loc_format == 0) {
            std::uint16_t half{};
            if (!r.read_u16(half)) return std::unexpected("Truncated short loca table");
            loca[i] = static_cast<std::uint32_t>(half) * 2u;
        } else {
            std::uint32_t full{};
            if (!r.read_u32(full)) return std::unexpected("Truncated long loca table");
            loca[i] = full;
        }
    }

    // 5. cmap: select best Unicode Format 12 or Format 4 subtable
    std::uint16_t cmap_tables = 0;
    if (!r.seek(*cmap_off + 2u) || !r.read_u16(cmap_tables)) {
        return std::unexpected("Failed to read cmap header");
    }
    std::uint32_t best_subtable = 0;
    int best_score = -1;
    for (std::uint16_t i = 0; i < cmap_tables; ++i) {
        std::uint16_t platform{}, encoding{};
        std::uint32_t sub_rel{};
        if (!r.read_u16(platform) || !r.read_u16(encoding) || !r.read_u32(sub_rel)) break;
        int score = -1;
        if (platform == 0 && (encoding == 4 || encoding == 3 || encoding == 1 || encoding == 0)) score = 10 + encoding;
        else if (platform == 3 && encoding == 10) score = 20;
        else if (platform == 3 && encoding == 1) score = 12;
        if (score > best_score) {
            best_score = score;
            best_subtable = *cmap_off + sub_rel;
        }
    }
    if (best_score < 0 || !r.seek(best_subtable)) {
        return std::unexpected("No supported Unicode cmap subtable found");
    }

    std::uint16_t cmap_format{};
    if (!r.read_u16(cmap_format)) return std::unexpected("Failed to read cmap format");
    if (cmap_format == 4) {
        std::uint16_t seg_count_x2{};
        if (!r.skip(4) || !r.read_u16(seg_count_x2) || !r.skip(6)) return std::unexpected("Truncated cmap format 4");
        const std::size_t seg_count = seg_count_x2 / 2u;
        std::vector<std::uint16_t> end_codes(seg_count), start_codes(seg_count), id_range_off(seg_count);
        std::vector<std::int16_t> id_delta(seg_count);
        for (std::size_t i = 0; i < seg_count; ++i) if (!r.read_u16(end_codes[i])) return std::unexpected("cmap4 end");
        if (!r.skip(2)) return std::unexpected("cmap4 pad");
        for (std::size_t i = 0; i < seg_count; ++i) if (!r.read_u16(start_codes[i])) return std::unexpected("cmap4 start");
        for (std::size_t i = 0; i < seg_count; ++i) if (!r.read_i16(id_delta[i])) return std::unexpected("cmap4 delta");
        const std::size_t range_off_base = r.pos;
        for (std::size_t i = 0; i < seg_count; ++i) if (!r.read_u16(id_range_off[i])) return std::unexpected("cmap4 range");

        for (std::size_t s = 0; s < seg_count; ++s) {
            if (start_codes[s] == 0xFFFFu && end_codes[s] == 0xFFFFu) break;
            for (std::uint32_t cp = start_codes[s]; cp <= end_codes[s]; ++cp) {
                std::uint32_t gid = 0;
                if (id_range_off[s] == 0) {
                    gid = (cp + static_cast<std::uint32_t>(static_cast<std::uint16_t>(id_delta[s]))) & 0xFFFFu;
                } else {
                    const std::size_t addr = range_off_base + s * 2u + id_range_off[s] + (cp - start_codes[s]) * 2u;
                    ByteReader gr{bytes, 0};
                    std::uint16_t raw_g{};
                    if (gr.seek(addr) && gr.read_u16(raw_g) && raw_g != 0) {
                        gid = (static_cast<std::uint32_t>(raw_g) + static_cast<std::uint32_t>(static_cast<std::uint16_t>(id_delta[s]))) & 0xFFFFu;
                    }
                }
                if (gid < num_glyphs) font.codepoint_to_glyph.try_emplace(cp, gid);
            }
        }
    } else if (cmap_format == 12) {
        std::uint32_t num_groups{};
        if (!r.skip(10) || !r.read_u32(num_groups)) return std::unexpected("Truncated cmap format 12");
        for (std::uint32_t g = 0; g < num_groups; ++g) {
            std::uint32_t start_cp{}, end_cp{}, start_gid{};
            if (!r.read_u32(start_cp) || !r.read_u32(end_cp) || !r.read_u32(start_gid)) break;
            const std::uint32_t span_n = std::min<std::uint32_t>(end_cp - start_cp, 65535u);
            for (std::uint32_t k = 0; k <= span_n; ++k) {
                if (start_gid + k < num_glyphs) {
                    font.codepoint_to_glyph.try_emplace(start_cp + k, start_gid + k);
                }
            }
        }
    } else {
        return std::unexpected("Unsupported cmap subtable format");
    }

    // 6. hmtx: horizontal advance & LSB per glyph
    font.glyphs.resize(num_glyphs);
    if (!r.seek(*hmtx_off)) return std::unexpected("Invalid hmtx offset");
    std::uint16_t last_adv = static_cast<std::uint16_t>(upm / 2u);
    for (std::uint32_t gid = 0; gid < num_glyphs; ++gid) {
        font.glyphs[gid].glyph_index = gid;
        if (gid < num_hmetrics) {
            std::uint16_t adv{};
            std::int16_t lsb{};
            if (!r.read_u16(adv) || !r.read_i16(lsb)) break;
            last_adv = adv;
            font.glyphs[gid].advance_em = static_cast<float>(adv) * inv_upm;
            font.glyphs[gid].lsb_em = static_cast<float>(lsb) * inv_upm;
        } else {
            std::int16_t lsb{};
            if (!r.read_i16(lsb)) break;
            font.glyphs[gid].advance_em = static_cast<float>(last_adv) * inv_upm;
            font.glyphs[gid].lsb_em = static_cast<float>(lsb) * inv_upm;
        }
    }
    if (const auto* space = font.find_codepoint(' ')) {
        if (space->advance_em > 0.05f) font.space_advance_em = space->advance_em;
    }

    // 7. Parse glyf outlines & pack strictly Y-monotonic quadratic Bezier curves
    for (std::uint32_t gid = 0; gid < num_glyphs; ++gid) {
        RawGlyph raw{};
        if (!read_glyph_recursive(bytes, *glyf_off, loca, gid, raw) || !raw.has_outline) continue;
        auto& g = font.glyphs[gid];
        g.min_x_em = raw.min_x * inv_upm;
        g.min_y_em = raw.min_y * inv_upm;
        g.max_x_em = raw.max_x * inv_upm;
        g.max_y_em = raw.max_y * inv_upm;
        const float cx = 0.5f * (g.min_x_em + g.max_x_em);
        const float cy = 0.5f * (g.min_y_em + g.max_y_em);

        g.curve_offset = static_cast<std::uint32_t>(font.curves.size());
        build_glyph_curves(raw, inv_upm, cx, cy, font.curves);
        g.curve_count = static_cast<std::uint32_t>(font.curves.size()) - g.curve_offset;
    }

    return font;
}

[[nodiscard]] inline std::expected<VectorFont, std::string> parse_truetype_file(std::string_view path) {
    std::ifstream file{std::string{path}, std::ios::binary | std::ios::ate};
    if (!file) return std::unexpected("Cannot open TrueType font file: " + std::string{path});
    const auto sz = file.tellg();
    if (sz <= 12) return std::unexpected("TrueType font file is empty or too small");
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(buf.data()), sz);
    if (!file) return std::unexpected("Failed reading TrueType font file");
    return parse_truetype_memory(buf);
}

// Decodes next UTF-8 codepoint from `text` starting at `idx`.
[[nodiscard]] inline std::uint32_t next_utf8_codepoint(std::string_view text, std::size_t& idx) noexcept {
    if (idx >= text.size()) return 0;
    const auto b0 = static_cast<std::uint8_t>(text[idx++]);
    if ((b0 & 0x80u) == 0u) return b0;
    if ((b0 & 0xE0u) == 0xC0u && idx < text.size()) {
        const auto b1 = static_cast<std::uint8_t>(text[idx++]);
        return ((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu);
    }
    if ((b0 & 0xF0u) == 0xE0u && idx + 1 < text.size()) {
        const auto b1 = static_cast<std::uint8_t>(text[idx++]);
        const auto b2 = static_cast<std::uint8_t>(text[idx++]);
        return ((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
    }
    if ((b0 & 0xF8u) == 0xF0u && idx + 2 < text.size()) {
        const auto b1 = static_cast<std::uint8_t>(text[idx++]);
        const auto b2 = static_cast<std::uint8_t>(text[idx++]);
        const auto b3 = static_cast<std::uint8_t>(text[idx++]);
        return ((b0 & 0x07u) << 18) | ((b1 & 0x3Fu) << 12) | ((b2 & 0x3Fu) << 6) | (b3 & 0x3Fu);
    }
    return '?';
}

// Reference CPU analytical horizontal-ray quadratic Bezier coverage evaluator
// (exact mirror of shaders/overlay2d.slang text_fragment_main).
[[nodiscard]] inline float evaluate_glyph_coverage_cpu(const VectorFont& font,
                                                       const VectorGlyphInfo& glyph,
                                                       float local_x_em,
                                                       float local_y_em,
                                                       float pixel_size_em) noexcept {
    if (glyph.curve_count == 0 || pixel_size_em <= 1e-7f) return 0.0f;
    const float inv_px = 1.0f / pixel_size_em;

    auto horizontal_cov = [&](float px, float py) noexcept -> float {
        float cov = 0.0f;
        for (std::uint32_t k = 0; k < glyph.curve_count; ++k) {
            const auto& c = font.curves[glyph.curve_offset + k];
            if (py < c.min_y - 1e-5f || py > c.max_y + 1e-5f) continue;

            const float p0x = c.p0x - px, p0y = c.p0y - py;
            const float p1x = c.p1x - px, p1y = c.p1y - py;
            const float p2x = c.p2x - px, p2y = c.p2y - py;

            const bool downward = (p0y > 0.0f) || (p2y < 0.0f);
            if (downward) {
                if ((p0y < 0.0f && p2y <= 0.0f) || (p0y > 0.0f && p2y >= 0.0f)) continue;
            } else {
                if ((p0y <= 0.0f && p2y < 0.0f) || (p0y >= 0.0f && p2y > 0.0f)) continue;
            }

            const float ax = p0x - 2.0f * p1x + p2x;
            const float ay = p0y - 2.0f * p1y + p2y;
            const float bx = 2.0f * (p1x - p0x);
            const float by = 2.0f * (p1y - p0y);

            float r0 = -99999.0f, r1 = -99999.0f;
            if (std::abs(ay) < 1e-5f) {
                if (std::abs(by) > 1e-7f) r0 = -p0y / by;
            } else {
                const float disc = by * by - 4.0f * ay * p0y;
                if (disc > -1e-5f) {
                    const float s = std::sqrt(std::max(0.0f, disc));
                    r0 = (-by + s) / (2.0f * ay);
                    r1 = (-by - s) / (2.0f * ay);
                }
            }

            const float sign = downward ? 1.0f : -1.0f;
            if (r0 >= -1e-4f && r0 <= 1.0001f) {
                const float t = std::clamp(r0, 0.0f, 1.0f);
                const float ix = ax * t * t + bx * t + p0x;
                cov += std::clamp(0.5f + ix * inv_px, 0.0f, 1.0f) * sign;
            }
            if (r1 >= -1e-4f && r1 <= 1.0001f) {
                const float t = std::clamp(r1, 0.0f, 1.0f);
                const float ix = ax * t * t + bx * t + p0x;
                cov += std::clamp(0.5f + ix * inv_px, 0.0f, 1.0f) * sign;
            }
        }
        return std::clamp(cov, 0.0f, 1.0f);
    };

    // 3x vertical supersampling
    float sum = 0.0f;
    for (int yo = -1; yo <= 1; ++yo) {
        sum += horizontal_cov(local_x_em, local_y_em + static_cast<float>(yo) * (pixel_size_em / 3.0f));
    }
    return sum * (1.0f / 3.0f);
}

// Measures multi-line UTF-8 text block in screen pixels.
inline void measure_vector_text(const VectorFont& font, float font_size_px, std::string_view text,
                                float& out_width, float& out_height) noexcept {
    float cur_x = 0.0f;
    float max_x = 0.0f;
    int lines = 1;
    std::size_t idx = 0;
    while (idx < text.size()) {
        const std::uint32_t cp = next_utf8_codepoint(text, idx);
        if (cp == '\n') {
            max_x = std::max(max_x, cur_x);
            cur_x = 0.0f;
            ++lines;
            continue;
        }
        if (cp == '\t') {
            cur_x += font.space_advance_em * 4.0f * font_size_px;
            continue;
        }
        if (const auto* g = font.find_codepoint(cp)) {
            cur_x += g->advance_em * font_size_px;
        } else {
            cur_x += font.space_advance_em * font_size_px;
        }
    }
    out_width = std::max(max_x, cur_x);
    out_height = static_cast<float>(lines) * font.line_height_em * font_size_px;
}

// Layouts UTF-8 text into screen-space GPU glyph instances (top-left pixel origin).
inline void layout_vector_text(const VectorFont& font,
                               const Sage2OverlayTextDesc& desc,
                               std::string_view text,
                               std::uint32_t curve_base_offset,
                               std::vector<GpuGlyphInstance>& out_instances) {
    const float fsz = std::max(desc.font_size_px, 1.0f);
    const float aa_pad_em = 0.02f;
    const float line_step = font.line_height_em * fsz;

    // Split lines to support left/center/right alignment
    std::size_t pos = 0;
    float baseline_y = desc.y + font.ascender_em * fsz;
    while (pos <= text.size()) {
        const std::size_t nl = text.find('\n', pos);
        const std::string_view line = (nl == std::string_view::npos) ? text.substr(pos) : text.substr(pos, nl - pos);

        float line_w = 0.0f, line_h = 0.0f;
        measure_vector_text(font, fsz, line, line_w, line_h);
        float pen_x = desc.x;
        if (desc.align == SAGE2_TEXT_ALIGN_CENTER) pen_x -= line_w * 0.5f;
        else if (desc.align == SAGE2_TEXT_ALIGN_RIGHT) pen_x -= line_w;

        std::size_t idx = 0;
        while (idx < line.size()) {
            const std::uint32_t cp = next_utf8_codepoint(line, idx);
            if (cp == '\t') {
                pen_x += font.space_advance_em * 4.0f * fsz;
                continue;
            }
            const auto* g = font.find_codepoint(cp);
            if (!g) {
                pen_x += font.space_advance_em * fsz;
                continue;
            }
            if (g->curve_count > 0) {
                const float gw_em = (g->max_x_em - g->min_x_em) + aa_pad_em * 2.0f;
                const float gh_em = (g->max_y_em - g->min_y_em) + aa_pad_em * 2.0f;
                const float qx = pen_x + (g->min_x_em - aa_pad_em) * fsz;
                const float qy = baseline_y - (g->max_y_em + aa_pad_em) * fsz;

                GpuGlyphInstance inst{};
                inst.pos[0] = qx;
                inst.pos[1] = qy;
                inst.size[0] = gw_em * fsz;
                inst.size[1] = gh_em * fsz;
                inst.glyph_size[0] = gw_em;
                inst.glyph_size[1] = gh_em;
                inst.curve_offset = curve_base_offset + g->curve_offset;
                inst.curve_count = g->curve_count;
                std::memcpy(inst.color, desc.color, sizeof(inst.color));
                out_instances.push_back(inst);
            }
            pen_x += g->advance_em * fsz;
        }

        if (nl == std::string_view::npos) break;
        pos = nl + 1u;
        baseline_y += line_step;
    }
}

} // namespace sage2::render
