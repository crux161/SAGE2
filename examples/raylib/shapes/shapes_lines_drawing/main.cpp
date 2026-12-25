// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_lines_drawing.c (914034f1880b).
// Example contributed by Robin (@RobinsAviary) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Robin (@RobinsAviary)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    struct Segment {
        Point a, b;
        float width;
        Color color;
    };
    std::deque<Segment> strokes;
    float width = 8, hue{};
    Point last = center;
    bool started{};
    void fixture(Input &i, unsigned n) override {
        i.buttons.set(1);
        i.mouse = {65.f + 9 * n, 225 + 100 * std::sin(n * .21f)};
        if (!n)
            i.clicked.set(1);
    }
    void update(const Input &i) override {
        if (i.clicked[2]) {
            strokes.clear();
            started = false;
        }
        if (i.clicked[1] || i.clicked[3])
            last = i.mouse;
        if (i.buttons[1] || i.buttons[3]) {
            if (i.buttons[1]) {
                hue = wrap(hue + (i.mouse - last).length() / 3);
                started = true;
            }
            if (strokes.size() == 64000)
                strokes.pop_front();
            strokes.push_back({last, i.mouse, width, i.buttons[1] ? hsv(hue) : paper});
        }
        width = std::clamp(width + i.wheel, 1.f, 500.f);
        last = i.mouse;
    }
    void draw(Canvas &c) const override {
        for (auto &line : strokes)
            c.line(line.a, line.b, line.width, line.color);
        ring(c, last, width / 2, 1, gray);
        if (!started)
            c.text({400, 206}, "Left   Paint      Right   Erase      Middle   Clear      Wheel   Width",
                   20, ink, true);
    }
    void verify() override {
        step(click(center));
        Input i;
        i.mouse = {430, 225};
        i.buttons.set(1);
        step(i);
        require(strokes.size() == 2 && hue == 10, "distance hue");
        step(click(center, 3));
        require(strokes.back().color == paper, "eraser");
        step(click(center, 2));
        require(strokes.empty(), "clear");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_lines_drawing", demo);
}
