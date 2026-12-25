// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_scissor_test.c (914034f1880b).
// Example contributed by Chris Dill (@MysteriousSpace) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2019-2025 Chris Dill (@MysteriousSpace)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    Rect area{250, 75, 300, 300};
    bool active = true;
    void update(const Input &in) override {
        if (in.pressed[SDL_SCANCODE_S])
            active = !active;
        area.x = in.mouse.x - 150;
        area.y = in.mouse.y - 150;
    }
    void draw(Canvas &c) const override {
        // Only shapes have a clip rectangle in overlay ABI v1.
        Rect clip = active ? area : Rect{};
        c.rect({0, 0, 800, 450}, blue, 0, clip);
        for (int i = 0; i < 12; i++)
            c.circle(center, 220 - 17 * i, i % 2 ? blue : paper, clip);
        c.outline(area, ink);
        c.rect({12, 12, 364, 42}, paper, 6);
        c.text({24, 21},
               active ? "Move to reveal the rings     S   Disable" : "Unclipped     S   Enable", 18);
    }
    void verify() override {
        Input in;
        in.mouse = {20, 10};
        step(in);
        require(area.x == -130 && area.y == -140 && active, "edge clip");
        in.pressed.set(SDL_SCANCODE_S);
        step(in);
        require(!active, "disable");
        step(in);
        require(active, "enable");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_scissor_test", demo);
}
