// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_drag_puzzle.c (914034f1880b).
// Example contributed by Gabriel Piangers (@gabriel-piangers) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2026 Gabriel Piangers (@gabriel-piangers)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Point pos[3]{{200, 325}, {400, 325}, {600, 282}}, offset;
    int drag = -1;
    Path tri() const { return {pos[2], pos[2] + Point{-50, 87}, pos[2] + Point{50, 87}}; }
    const Path target{{600, 115}, {540, 222}, {660, 222}};
    static bool inside(const Path &t, Point p) {
        for (int j = 0; j < 3; j++)
            if (cross(t[(j + 1) % 3] - t[j], p - t[j]) > .001f)
                return false;
        return true;
    }
    Rect box() const { return {pos[0].x - 50, pos[0].y - 50, 100, 100}; }
    bool placed(int j) const {
        if (j == 0)
            return std::abs(pos[0].x - 395) <= 5 && std::abs(pos[0].y - 170) <= 5;
        if (j == 1)
            return (pos[1] - Point{205, 170}).length() < 5;
        return std::ranges::all_of(tri(), [&](Point p) { return inside(target, p); });
    }
    void update(const Input &i) override {
        if (i.clicked[1]) {
            drag = box().contains(i.mouse)             ? 0
                   : (pos[1] - i.mouse).length() <= 50 ? 1
                   : inside(tri(), i.mouse)            ? 2
                                                       : -1;
            if (drag >= 0)
                offset = i.mouse - pos[drag];
        }
        if (drag >= 0)
            pos[drag] = i.mouse - offset;
        if (!i.buttons[1])
            drag = -1;
    }
    void draw(Canvas &c) const override {
        banner(c, "Drag each shape into its matching outline");
        c.outline({340, 115, 110, 110}, placed(0) ? green : red, 3);
        ring(c, {205, 170}, 55, 3, placed(1) ? green : red);
        stroke(c, target, placed(2) ? green : red, 3, true);
        auto piece = [&](int j) {
            if (j == 0)
                c.rect(box(), gold);
            else if (j == 1)
                c.circle(pos[1], 50, blue);
            else
                fill(c, tri(), purple);
        };
        for (int n = 2; n >= 0; n--)
            if (n != drag)
                piece(n);
        if (drag >= 0)
            piece(drag);
    }
    void verify() override {
        step(click({210, 325}));
        Input i;
        i.mouse = {405, 170};
        step(i);
        require(placed(0) && drag == -1, "offset placement");
        pos[1] = {205, 170};
        pos[2] = {600, 130};
        require(placed(1) && placed(2), "contained targets");
        pos[2].x += 15;
        require(!placed(2), "outside triangle");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_drag_puzzle", demo);
}
