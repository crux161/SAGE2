// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_dashed_line.c (914034f1880b).
// Example contributed by Luís Almeida (@luis605)
// Copyright (c) 2025 Luís Almeida (@luis605)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    float dash = 25, gap = 15;
    size_t index{};
    static constexpr Color colors[]{red, 0xf58623, gold, green, blue, purple, 0xff6dc2, ink};
    void update(const Input &i) override {
        auto d = direction(i, true);
        dash = std::max(1.f, dash - d.y);
        gap = std::max(1.f, gap + d.x);
        if (i.pressed[SDL_SCANCODE_C])
            index = (index + 1) % std::size(colors);
    }
    void draw(Canvas &c) const override {
        dashed(c, {20, 50}, {780, 400}, dash, gap, colors[index], 3);
        banner(c, std::format("Up / Down    Dash {:.0f} px        Left / Right    Gap {:.0f} px        "
                              "C    Change color",
                              dash, gap));
    }
    void verify() override {
        for (int j = 0; j < 30; j++)
            step(key(SDL_SCANCODE_DOWN));
        step(key(SDL_SCANCODE_C));
        step(key(SDL_SCANCODE_RIGHT));
        require(dash == 1 && gap == 16 && index == 1, "length bounds and palette");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_dashed_line", demo);
}
