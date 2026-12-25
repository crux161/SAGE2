// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_triangle_strip.c (914034f1880b).
// Example contributed by Jopestpe (@jopestpe)
// Copyright (c) 2025 Jopestpe (@jopestpe)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Panel ui{{"Segments", 6, 6, 60, true}, {"Outline", 1}};
    Path strip() const {
        Path p;
        for (int j = 0; j < 2 * ui[0]; j++)
            p.push_back(Point{260, 225} + polar(j * 180 / ui[0], j % 2 ? 150 : 100));
        p.push_back(p[0]);
        p.push_back(p[1]);
        return p;
    }
    void update(const Input &i) override { ui.update(i); }
    void draw(Canvas &c) const override {
        auto p = strip();
        for (size_t j = 0; j + 2 < p.size(); j++) {
            std::array tri{p[j], p[j + 1], p[j + 2]};
            fill(c, tri, hsv(j * 180 / ui[0], .85f, .94f));
            if (ui[1])
                stroke(c, tri, ink, 1.5f, true);
        }
        ui.draw(c, "Triangle strip");
    }
    void verify() override {
        step(click({770, 76}));
        auto p = strip();
        require(p.size() == 122 && p[0] == p[120] && p[1] == p[121], "closed maximum strip");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_triangle_strip", demo);
}
