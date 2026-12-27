// SPDX-License-Identifier: Apache-2.0
// Unit tests for pure C++23 TrueType SFNT parsing, all-off-curve contour handling,
// De Casteljau Y-monotonic quadratic Bezier splitting, CPU analytical coverage
// evaluation, UTF-8 text layout/measurement, and the C11 Sage2OverlayApi.
#include "render/truetype.hpp"
#include "check.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

using namespace sage2::render;

int main() {
    // 1. Direct Y-monotonic quadratic Bezier splitting & all-off-curve contour test.
    {
        std::vector<GpuQuadBezier> curves;
        // Non-monotonic arch: p0=(0,0), p1=(0.5, 1.0), p2=(1, 0) -> turning point at t=0.5, y=0.5
        ttf_detail::append_monotonic_quad(curves, 0.0f, 0.0f, 0.5f, 1.0f, 1.0f, 0.0f);
        CHECK(curves.size() == 2u);
        for (const auto& c : curves) {
            const float lo = std::min(c.p0y, c.p2y);
            const float hi = std::max(c.p0y, c.p2y);
            CHECK(c.p1y >= lo - 1e-5f && c.p1y <= hi + 1e-5f);
            CHECK(std::abs(c.min_y - lo) < 1e-5f && std::abs(c.max_y - hi) < 1e-5f);
        }
        CHECK(std::abs(curves[0].p2y - 0.5f) < 1e-5f);
        CHECK(std::abs(curves[1].p0y - 0.5f) < 1e-5f);

        // Synthetic all-off-curve contour (4 off-curve points forming a rounded diamond/circle, CW outer winding)
        ttf_detail::RawGlyph circle_g{};
        circle_g.points = {
            {-100.0f,  100.0f, false},
            { 100.0f,  100.0f, false},
            { 100.0f, -100.0f, false},
            {-100.0f, -100.0f, false},
        };
        circle_g.contour_ends = {3u};
        circle_g.min_x = -100.0f; circle_g.max_x = 100.0f;
        circle_g.min_y = -100.0f; circle_g.max_y = 100.0f;
        circle_g.has_outline = true;

        VectorFont synth{};
        synth.units_per_em = 200u;
        ttf_detail::build_glyph_curves(circle_g, 1.0f / 200.0f, 0.0f, 0.0f, synth.curves);
        CHECK(synth.curves.size() >= 4u);
        VectorGlyphInfo gi{};
        gi.curve_offset = 0;
        gi.curve_count = static_cast<std::uint32_t>(synth.curves.size());
        synth.glyphs.push_back(gi);

        // Center of CW all-off-curve shape must be solid (~1.0); far outside must be 0.0.
        const float cov_in = evaluate_glyph_coverage_cpu(synth, gi, 0.0f, 0.0f, 0.02f);
        const float cov_out = evaluate_glyph_coverage_cpu(synth, gi, 0.9f, 0.0f, 0.02f);
        CHECK(cov_in > 0.95f);
        CHECK(cov_out < 0.05f);
    }

    // 2. Compound glyphs that refer to themselves or to each other end, and keep what is good in them.
    {
        std::vector<std::uint8_t> glyf;
        std::vector<std::uint32_t> loca{0u};
        const auto put = [&](std::initializer_list<int> values) {
            for (const int v : values) {
                glyf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xff));
                glyf.push_back(static_cast<std::uint8_t>(v & 0xff));
            }
        };
        const auto end_glyph = [&] { loca.push_back(static_cast<std::uint32_t>(glyf.size())); };
        constexpr int kWordsXY = 0x0003, kMore = 0x0020;
        // 0: a triangle, three points on the curve.
        put({1, 0, 0, 100, 100, 2, 0});
        glyf.insert(glyf.end(), {0x01, 0x01, 0x01});
        put({0, 100, -50, 0, 0, 100});
        end_glyph();
        put({-1, 0, 0, 100, 100, kWordsXY | kMore, 1, 0, 0, kWordsXY, 0, 10, 20}); end_glyph(); // 1: itself, then the triangle
        put({-1, 0, 0, 100, 100, kWordsXY, 3, 0, 0}); end_glyph();                               // 2 and 3: each other
        put({-1, 0, 0, 100, 100, kWordsXY, 2, 0, 0}); end_glyph();

        ttf_detail::RawGlyph own{}, ring{};
        CHECK(ttf_detail::read_glyph_recursive(glyf, 0u, loca, 1u, own));
        CHECK(own.points.size() == 3u && own.contour_ends.size() == 1u);
        CHECK(own.points[1].x == 110.0f && own.points[2].x == 60.0f && own.points[2].y == 120.0f);
        (void)ttf_detail::read_glyph_recursive(glyf, 0u, loca, 2u, ring);
        CHECK(ring.points.empty());
    }

    // 3. The vendored font, which must be there: without it this test would check nothing real.
    {
        const std::filesystem::path font_path{SAGE2_SOURCE_DIR "/vendor/Inter/docs/font-files/InterVariable.ttf"};
        auto parsed = parse_truetype_file(font_path.string());
        CHECK(parsed.has_value());
        const auto& font = *parsed;
        CHECK(font.units_per_em > 0u);
        CHECK(font.glyphs.size() > 100u);
        CHECK(font.curves.size() > 1000u);

        // Every single preprocessed curve in the entire font must be strictly Y-monotonic!
        for (const auto& c : font.curves) {
            const float lo = std::min(c.p0y, c.p2y);
            const float hi = std::max(c.p0y, c.p2y);
            CHECK(std::isfinite(c.p0x) && std::isfinite(c.p0y) &&
                  std::isfinite(c.p1x) && std::isfinite(c.p1y) &&
                  std::isfinite(c.p2x) && std::isfinite(c.p2y));
            CHECK(c.p1y >= lo - 1e-4f && c.p1y <= hi + 1e-4f);
        }

        // Verify 'I' has solid center and empty exterior; 'O' has hollow center (<= 0.05) and solid left/right walls!
        const auto* gI = font.find_codepoint('I');
        const auto* gO = font.find_codepoint('O');
        CHECK(gI && gI->curve_count > 0u);
        CHECK(gO && gO->curve_count > 4u);

        const float covI_mid = evaluate_glyph_coverage_cpu(font, *gI, 0.0f, 0.0f, 0.01f);
        const float covI_out = evaluate_glyph_coverage_cpu(font, *gI, 0.6f, 0.0f, 0.01f);
        CHECK(covI_mid > 0.95f && covI_out < 0.05f);

        const float covO_hole = evaluate_glyph_coverage_cpu(font, *gO, 0.0f, 0.0f, 0.01f);
        const float covO_out = evaluate_glyph_coverage_cpu(font, *gO, 0.9f, 0.0f, 0.01f);
        CHECK(covO_hole < 0.05f && covO_out < 0.05f);
        // Probe across horizontal midline of 'O': must hit solid stroke (coverage > 0.9) on left and right sides
        float max_left = 0.0f, max_right = 0.0f;
        for (int i = 1; i <= 40; ++i) {
            const float x = static_cast<float>(i) * 0.012f;
            max_left = std::max(max_left, evaluate_glyph_coverage_cpu(font, *gO, -x, 0.0f, 0.01f));
            max_right = std::max(max_right, evaluate_glyph_coverage_cpu(font, *gO, x, 0.0f, 0.01f));
        }
        CHECK(max_left > 0.9f && max_right > 0.9f);

        // 4. C11 Sage2OverlayApi end-to-end test via Engine handle
        Sage2EngineApi eng_api{};
        CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(eng_api), &eng_api) == SAGE2_OK);
        Sage2OverlayApi ov_api{};
        CHECK(sage2_get_overlay_api(SAGE2_OVERLAY_ABI_VERSION + 1u, sizeof(ov_api), &ov_api) == SAGE2_ERROR_ABI_VERSION);
        CHECK(sage2_get_overlay_api(SAGE2_OVERLAY_ABI_VERSION, sizeof(ov_api), &ov_api) == SAGE2_OK);

        Sage2EngineConfig cfg{SAGE2_ABI_VERSION, sizeof(cfg), 64, 64, nullptr, nullptr};
        Sage2Engine eng = SAGE2_INVALID_ENGINE;
        CHECK(eng_api.create(&cfg, &eng) == SAGE2_OK);

        const std::string path_s = font_path.string();
        const Sage2StringView path_sv{path_s.data(), static_cast<std::uint32_t>(path_s.size()), 0u};
        Sage2FontId fid = SAGE2_INVALID_FONT;
        CHECK(ov_api.load_font_file(eng, path_sv, &fid) == SAGE2_OK);
        CHECK(fid != SAGE2_INVALID_FONT);

        Sage2FontMetrics fm{};
        CHECK(ov_api.font_metrics(eng, fid, &fm) == SAGE2_OK);
        CHECK(fm.units_per_em == font.units_per_em && fm.glyph_count == font.glyphs.size());

        const std::string sample_text = "SAGE2 HUD\n60.0 FPS";
        const Sage2StringView text_sv{sample_text.data(), static_cast<std::uint32_t>(sample_text.size()), 0u};
        float tw = 0.0f, th = 0.0f;
        CHECK(ov_api.measure_text(eng, fid, 24.0f, text_sv, &tw, &th) == SAGE2_OK);
        CHECK(tw > 60.0f && th > 40.0f);

        Sage2OverlayShape rect{};
        rect.type = SAGE2_OVERLAY_RECT;
        rect.param0 = 6.0f;
        rect.a[0] = 120.0f; rect.a[1] = 48.0f;
        rect.b[0] = 100.0f; rect.b[1] = 32.0f;
        rect.color[0] = 0.08f; rect.color[1] = 0.10f; rect.color[2] = 0.14f; rect.color[3] = 0.85f;
        CHECK(ov_api.push_shape(eng, &rect) == SAGE2_OK);

        Sage2OverlayTextDesc td{};
        td.font = fid;
        td.x = 32.0f; td.y = 24.0f; td.font_size_px = 20.0f;
        td.color[0] = 1.0f; td.color[1] = 0.96f; td.color[2] = 0.90f; td.color[3] = 1.0f;
        td.align = SAGE2_TEXT_ALIGN_LEFT;
        CHECK(ov_api.push_text(eng, &td, text_sv) == SAGE2_OK);

        std::uint32_t sc = 0, gc = 0;
        CHECK(ov_api.stats_get(eng, &sc, &gc) == SAGE2_OK);
        CHECK(sc == 1u && gc >= 14u); // 15 non-whitespace chars across 2 lines

        CHECK(ov_api.clear(eng) == SAGE2_OK);
        CHECK(ov_api.stats_get(eng, &sc, &gc) == SAGE2_OK);
        CHECK(sc == 0u && gc == 0u);

        CHECK(ov_api.destroy_font(eng, fid) == SAGE2_OK);
        CHECK(ov_api.font_metrics(eng, fid, &fm) == SAGE2_ERROR_HANDLE);
        CHECK(eng_api.destroy(eng) == SAGE2_OK);
    }

    std::printf("PASS overlay_text_test: TrueType SFNT parser, Y-monotonic curves, CPU Bezier coverage, C11 Sage2OverlayApi\n");
    return 0;
}
