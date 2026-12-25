// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_rounded_rectangle_drawing.c (914034f1880b).
// Example contributed by Vlad Adrian (@demizdor) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2018-2025 Vlad Adrian (@demizdor) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Panel ui{{"Width", 200, 0, 500},  {"Height", 100, 0, 400},      {"Roundness", .2f, 0, 1},
             {"Thickness", 1, 0, 20}, {"Segments", 0, 0, 60, true}, {"Rounded fill", 1},
             {"Outline", 0},          {"Reference box", 0}};
    Rect bounds() const { return {260 - ui[0] / 2, 225 - ui[1] / 2, ui[0], ui[1]}; }
    void update(const Input &i) override { ui.update(i); }
    void draw(Canvas &c) const override {
        auto box = bounds();
        auto curve = rounded(box, ui[2], int(ui[4]));
        if (ui[7])
            c.rect(box, gold);
        if (ui[5])
            fill(c, curve, ui[7] ? 0xe98964 : red);
        if (ui[6])
            stroke(c, curve, ink, ui[3], true);
        ui.draw(c, "Rounded rectangle");
        c.text({544, 385}, ui[4] < 4 ? "Automatic segments" : "Manual segments", 16, paper);
    }
    void verify() override {
        step(click({770, 76}));
        require(bounds().x == 10 && bounds().w == 500, "centered resize");
        step(click({770, 153}));
        auto path = rounded(bounds(), ui[2], 5);
        require(path.size() == 24 && path.front() == Point{460, 175}, "corner radius");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_rounded_rectangle_drawing", demo);
}
