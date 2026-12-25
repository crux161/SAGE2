// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_basic_shapes.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    float angle{};
    void update(const Input &) override { angle = wrap(angle + .2f); }
    void draw(Canvas &c) const override {
        banner(c, "Basic shapes     /     Fill, gradient and stroke");
        c.circle({160, 111}, 35, blue);
        for (int j = 60; j > 0; --j)
            c.circle({160, 216}, j, blend(green, 0x87ceec, j / 60.f));
        ring(c, {160, 354}, 70, 2, blue);
        c.rect({340, 87, 120, 60}, red);
        for (int j = 0; j < 180; ++j)
            c.rect({310.f + j, 168, 2, 130}, blend(red, gold, j / 179.f));
        c.outline({360, 325, 80, 60}, 0xec7924);
        fill(c, polygon({610, 110}, 51, 3, -90), purple);
        stroke(c, polygon({610, 188}, 51, 3, -90), purple, 2, true);
        fill(c, polygon({610, 329}, 77, 6, angle), 0x966345);
        stroke(c, polygon({610, 329}, 84, 6, angle), gold, 5, true);
        stroke(c, polygon({610, 329}, 91, 6, angle), 0x966345, 2, true);
    }
    void verify() override {
        step({});
        require(angle == .2f && polygon({}, 77, 6, angle).size() == 6, "hexagon rotation");
        require(blend(red, gold, 1) == gold, "gradient end");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_basic_shapes", demo);
}
