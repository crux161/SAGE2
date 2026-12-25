// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_logo_raylib_anim.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    int tick{};
    void update(const Input &i) override {
        if (tick < 409)
            ++tick;
        else if (i.pressed[SDL_SCANCODE_R])
            tick = 0;
    }
    int edge(int start) const { return std::clamp(16 + 4 * (tick - start), 16, 256); }
    int letters() const { return std::clamp((tick - 240) / 12, 0, 6); }
    void fixture(Input &, unsigned n) override {
        if (!n)
            tick = 240;
    }
    void draw(Canvas &c) const override {
        if (tick == 409) {
            c.text(center, "R   Replay", 20, gray, true);
            return;
        }
        if (tick < 120) {
            if (!(tick / 15 % 2))
                c.rect({272, 97, 16, 16}, 0);
            return;
        }
        Color color = blend(0, paper, std::clamp((tick - 359) / 50.f, 0.f, 1.f));
        float first = edge(120), second = edge(180);
        c.rect({272, 97, first, 16}, color);
        c.rect({272, 97, 16, first}, color);
        if (tick >= 180) {
            c.rect({512, 97, 16, second}, color);
            c.rect({272, 337, second, 16}, color);
        }
        c.text({356, 273}, std::string_view("raylib").substr(0, letters()), 50, color);
    }
    void verify() override {
        for (int n = 0; n < 180; n++)
            step({});
        require(edge(120) == 256 && edge(180) == 16, "first edges");
        for (int j = 0; j < 132; j++)
            step({});
        require(letters() == 6, "typing");
        for (int j = 0; j < 100; j++)
            step({});
        step(key(SDL_SCANCODE_R));
        require(!tick, "restart");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_logo_raylib_anim", demo);
}
