// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_polygon_lines.c (914034f1880b).
// Example contributed by Matthew Roush (@MatthewRoush) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2026 Matthew Roush (@MatthewRoush)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    int thickness = 2;
    float angle{};
    void update(const Input &i) override {
        thickness =
            std::clamp(thickness + i.pressed[SDL_SCANCODE_UP] - i.pressed[SDL_SCANCODE_DOWN], 1, 60);
        angle = wrap(angle + 36 * i.dt);
    }
    void draw(Canvas &c) const override {
        banner(c,
               std::format("Up / Down    Thickness {} px      /      Rotating polygons, 3 to 10 sides",
                           thickness));
        for (int n = 0; n < 2; n++) {
            auto box = polygon({312, 102}, 35.355f, 4, 45);
            if (n) {
                stroke(c, box, red, thickness, true);
                stroke(c, polygon({482, 102}, 25, 36), red, thickness, true);
            } else {
                c.outline({117, 77, 50, 50}, red, thickness);
                ring(c, {650, 102}, 25, thickness, red);
            }
        }
        for (int n = 0; n < 8; n++) {
            auto path = polygon({142.f + 169 * (n % 4), 221.f + 143 * (n / 4)}, 52, n + 3, angle);
            fill(c, path, pale);
            stroke(c, path, blue, thickness, true);
        }
    }
    void verify() override {
        Input i = key(SDL_SCANCODE_UP);
        i.dt = 1;
        step(i);
        require(thickness == 3 && angle == 36, "rotation rate");
        for (int j = 0; j < 61; j++)
            step(i);
        require(thickness == 60, "maximum");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_polygon_lines", demo);
}
