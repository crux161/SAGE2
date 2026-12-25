// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_input_mouse.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    Point ball = center;
    Color color = blue;
    void update(const Input &in) override {
        if (in.pressed[SDL_SCANCODE_H])
            controls.hideCursor = !controls.hideCursor;
        ball = in.mouse;
        constexpr Color choices[]{red, green, blue, purple, gold, 0xea7a30, 0xc5ac88};
        for (int i = 1; i <= 7; ++i)
            if (in.clicked[i]) {
                color = choices[i - 1];
                break;
            }
    }
    void draw(Canvas &c) const override {
        c.circle(ball, 40, color);
        c.text({24, 22}, "Click different mouse buttons to change color");
        c.text({24, 51}, controls.hideCursor ? "H   Show cursor" : "H   Hide cursor", 18, gray);
    }
    void verify() override {
        Input in;
        in.mouse = {15, 25};
        in.clicked.set(2);
        in.pressed.set(SDL_SCANCODE_H);
        step(in);
        require(color == green && controls.hideCursor && ball == in.mouse, "mouse event");
        step({});
        require(color == green && controls.hideCursor, "persist between clicks");
        in.clicked.set(1);
        step(in);
        require(color == red && !controls.hideCursor, "button priority");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_input_mouse", demo);
}
