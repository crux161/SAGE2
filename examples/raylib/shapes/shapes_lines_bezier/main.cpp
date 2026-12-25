// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_lines_bezier.c (914034f1880b).
// Copyright (c) 2017-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    Point ends[2]{{30, 30}, {770, 420}}, mouse{};
    int drag = -1;
    bool nearEnd(int i) const { return (mouse - ends[i]).length() <= 10; }
    void update(const Input &in) override {
        mouse = in.mouse;
        if (drag < 0 && in.buttons[1])
            drag = nearEnd(0) ? 0 : nearEnd(1) ? 1 : -1;
        if (drag >= 0)
            ends[drag] = mouse;
        if (!in.buttons[1])
            drag = -1;
    }
    Point curve(float t) const {
        // As in DrawLineBezier, x advances linearly while y eases in and out.
        float u = t < .5f ? t : 1 - t;
        float eased = 4 * u * u * u;
        Point d = ends[1] - ends[0];
        return ends[0] + Point{d.x * t, d.y * (t < .5f ? eased : 1 - eased)};
    }
    void draw(Canvas &c) const override {
        c.text({400, 20}, "Drag either endpoint", 21, gray, true);
        for (int i = 0; i < 64; ++i)
            c.line(curve(i / 64.f), curve((i + 1) / 64.f), 4, blue);
        for (int i = 0; i < 2; ++i) {
            c.circle(ends[i], nearEnd(i) ? 14 : 8, i == drag ? red : blue);
            c.circle(ends[i], 4, paper);
        }
    }
    void verify() override {
        require(curve(.25f) == Point{215, 54.375f} && curve(.5f) == center, "cubic easing");
        Input in;
        in.mouse = ends[1];
        in.buttons.set(1);
        step(in);
        in.mouse = {90, 180};
        step(in);
        in.buttons.reset();
        step(in);
        step({});
        require(drag == -1 && curve(1) == in.mouse && curve(0) == Point{30, 30}, "drag and release");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_lines_bezier", demo);
}
