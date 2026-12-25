// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_math_angle_rotation.c (914034f1880b).
// Example contributed by Kris (@krispy-snacc) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Kris (@krispy-snacc)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    float angle{};
    void update(const Input &) override { angle = wrap(angle + 1); }
    void draw(Canvas &c) const override {
        banner(c, std::format("Clockwise rotation     /     {:.0f} degrees", angle));
        Point p{400, 238};
        ring(c, p, 150, 2, pale);
        for (int a : {0, 30, 60, 90}) {
            c.line(p, p + polar(a, 150), 3, gray);
            c.text(p + polar(a, 178), std::format("{}°", a), 18, ink, true);
        }
        auto tip = p + polar(angle, 150);
        auto color = hsv(angle, .8, .9);
        c.line(p, tip, 5, color);
        c.circle(tip, 8, color);
        c.circle(p, 7, ink);
    }
    void verify() override {
        for (int n = 0; n < 90; n++)
            step({});
        require((polar(angle, 150) - Point{0, 150}).length() < .001, "quarter rotation");
        angle = 359;
        step({});
        require(angle == 0 && hsv(360) == hsv(0), "cycle");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_math_angle_rotation", demo);
}
