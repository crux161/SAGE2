// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_circle_sector_drawing.c (914034f1880b).
// Example contributed by Vlad Adrian (@demizdor) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2018-2025 Vlad Adrian (@demizdor) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Panel ui{{"Start angle", 0, 0, 720},
             {"End angle", 180, 0, 720},
             {"Radius", 180, 0, 200},
             {"Segments", 10, 0, 100, true}};
    Path path() const { return sector({260, 225}, 0, ui[2], ui[0], ui[1], int(ui[3])); }
    void update(const Input &i) override { ui.update(i); }
    void draw(Canvas &c) const override {
        auto points = path();
        fill(c, points, 0xf2bec8);
        stroke(c, points, red, 2, true);
        ui.draw(c, "Circle sector");
        c.text({543, 230},
               ui[3] < std::ceil(std::abs(ui[1] - ui[0]) / 90) ? "Automatic segments"
                                                               : "Manual segments",
               16, paper);
    }
    void verify() override {
        require(path().size() == 12, "manual fan");
        step(click({544, 190}));
        require(path().size() > 12, "automatic fan");
        step(click({544, 114}));
        require(path().empty(), "zero sweep");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_circle_sector_drawing", demo);
}
