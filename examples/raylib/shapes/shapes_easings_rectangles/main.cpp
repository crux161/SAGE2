// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_easings_rectangles.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "easing.hpp"

using namespace sample;

struct Demo final : Example {
    int frames{};
    void update(const Input &i) override {
        if (frames < 240)
            ++frames;
        else if (i.pressed[SDL_SCANCODE_SPACE])
            frames = 0;
    }
    float side() const { return 50 * (1 - motion::ease(motion::circOut, frames / 240.f)); }
    void draw(Canvas &c) const override {
        if (frames == 240) {
            c.text(center, "Space   Play again", 24, gray, true);
            return;
        }
        for (int y = 0; y < 9; y++)
            for (int x = 0; x < 16; x++)
                fill(c,
                     polygon({25.f + x * 50, 25.f + y * 50}, side() * .70710678f, 4, 45 + 1.5f * frames),
                     red);
    }
    void verify() override {
        require(side() == 50, "full grid");
        for (int j = 0; j < 240; j++)
            step({});
        require(side() == 0, "finished");
        step(key(SDL_SCANCODE_SPACE));
        require(frames == 0, "replay");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_easings_rectangles", demo);
}
