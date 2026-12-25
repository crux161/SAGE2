// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_rectangle_advanced.c (914034f1880b).
// Example contributed by Everton Jr. (@evertonse) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2024-2025 Everton Jr. (@evertonse) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    static float inset(float x, float left, float right) {
        float r = 40 * (x < 300 ? left : right), dx = std::max(0.f, r - std::min(x, 600 - x));
        return r - std::sqrt(std::max(0.f, r * r - dx * dx));
    }
    void draw(Canvas &c) const override {
        constexpr float sides[][2]{{.8f, .8f}, {.5f, 1}, {1, .5f}, {0, 1}, {1, 0}};
        constexpr Color from[]{blue, red, red, blue, blue}, to[]{red, 0xff6dc2, blue, ink, 0xff6dc2};
        for (int n = 0; n < 5; n++)
            for (int x = 0; x < 600; x++) {
                float d = inset(x + .5f, sides[n][0], sides[n][1]);
                c.rect({100.f + x, 16 + n * 84 + d, 1.75f, 80 - 2 * d},
                       blend(from[n], to[n], x / 599.f));
            }
    }
    void verify() override {
        require(inset(0, 0, 1) == 0 && inset(600, 0, 1) == 40 && inset(300, 1, 1) == 0,
                "independent end radii");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_rectangle_advanced", demo);
}
