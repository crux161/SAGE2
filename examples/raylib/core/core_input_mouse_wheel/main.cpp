// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_input_mouse_wheel.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    int y = 185;
    void update(const Input &in) override { y -= int(in.wheel * 4); }
    void draw(Canvas &c) const override {
        c.rect({360, float(y), 80, 80}, red);
        c.text({24, 22}, "Scroll to move the box");
        c.text({24, 51}, std::format("Y   {:03}", y), 20, gray);
    }
    void verify() override {
        Input in;
        in.wheel = 1.6f;
        step(in);
        require(y == 179, "fractional scroll");
        in.wheel = -2;
        step(in);
        require(y == 187, "reverse scroll");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_input_mouse_wheel", demo);
}
