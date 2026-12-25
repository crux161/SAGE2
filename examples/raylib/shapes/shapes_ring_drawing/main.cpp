// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_ring_drawing.c (914034f1880b).
// Example contributed by Vlad Adrian (@demizdor) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2018-2025 Vlad Adrian (@demizdor) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Panel ui{{"Start angle", 0, -450, 450}, {"End angle", 360, -450, 450}, {"Inside", 80, 0, 100},
             {"Outside", 190, 0, 200},      {"Segments", 0, 0, 100, true}, {"Fill ring", 1},
             {"Outline ring", 0},           {"Outline sector", 0}};
    void update(const Input &i) override { ui.update(i); }
    void draw(Canvas &c) const override {
        Point p{260, 225};
        auto shape = sector(p, ui[2], ui[3], ui[0], ui[1], int(ui[4]));
        if (ui[5])
            fill(c, shape, red);
        if (ui[6])
            stroke(c, shape, ink, 2, true);
        if (ui[7])
            stroke(c, sector(p, 0, ui[3], ui[0], ui[1], int(ui[4])), blue, 2, true);
        ui.draw(c, "Ring");
        c.text({544, 386},
               ui[4] < std::ceil(std::abs(ui[1] - ui[0]) / 90) ? "Automatic segments"
                                                               : "Manual segments",
               16, paper);
    }
    void verify() override {
        auto path = sector({}, 80, 30, 180, 0, 6);
        require(path.size() == 14 && path.front().x == 80 && path.back().x == 30,
                "reverse angles and radii");
        step(click({552, 248}));
        require(!ui[5], "toggle fill");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_ring_drawing", demo);
}
