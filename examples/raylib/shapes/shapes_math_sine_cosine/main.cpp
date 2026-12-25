// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_math_sine_cosine.c (914034f1880b).
// Example contributed by Jopestpe (@jopestpe) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Jopestpe (@jopestpe)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Panel ui{{"Angle", 0, 0, 360}, {"Pause", 0}};
    void update(const Input &i) override {
        if (!ui[1])
            ui.items[0].value = wrap(ui[0] + 1);
        ui.update(i);
    }
    Point wave(float a) const { return polar(-a); }
    void draw(Canvas &c) const override {
        Point p{260, 146};
        auto v = wave(ui[0]);
        Point t = p + v * 111;
        ring(c, p, 111, 2, pale);
        c.line({100, p.y}, {420, p.y}, 2, pale);
        c.line({p.x, 14}, {p.x, 278}, 2, pale);
        dashed(c, t, {p.x, t.y}, 6, 4, blue);
        dashed(c, t, {t.x, p.y}, 6, 4, red);
        c.line(p, {t.x, p.y}, 5, blue);
        c.line(p, {p.x, t.y}, 5, red);
        c.line(p, t, 3, ink);
        c.circle(t, 6, green);
        c.line({30, 361}, {490, 361}, 2, pale);
        for (int j = 0; j < 2; j++) {
            Path curve;
            for (int n = 0; n < 36; n++) {
                auto q = wave(n * 360.f / 35);
                curve.push_back({30 + n * 460.f / 35, 361 + 61 * (j ? -q.x : q.y)});
            }
            stroke(c, curve, j ? blue : red, 3);
            c.circle({30 + 460 * ui[0] / 360, 361 + 61 * (j ? -v.x : v.y)}, 6, j ? blue : red);
        }
        ui.draw(c, "Sine and cosine");
        float tan = std::clamp(std::tan(ui[0] * rad), -10.f, 10.f);
        float values[]{-v.y,       v.x,
                       tan,        std::abs(tan) > .001f ? std::clamp(1 / tan, -111.f, 111.f) : 0.f,
                       90 - ui[0], 180 - ui[0],
                       360 - ui[0]};
        const char *names[]{"Sine",       "Cosine",     "Tangent",  "Cotangent",
                            "Complement", "Supplement", "Explement"};
        for (int n = 0; n < 7; n++) {
            float y = 142 + 39 * n;
            c.text({545, y}, names[n], 17, n == 0 ? 0xff8894 : n == 1 ? 0x82b6ff : paper);
            c.text({731, y}, std::format("{:.2f}", values[n]), 17, gold, true);
        }
    }
    void verify() override {
        step(click({600, 104}));
        step(click({600.5, 75}));
        step({});
        require(ui[1] && (wave(ui[0]) - Point{0, -1}).length() < .001, "paused at 90");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_math_sine_cosine", demo);
}
