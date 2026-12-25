// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_input_gamepad.c (914034f1880b).
// Copyright (c) 2013-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

using namespace sample;

struct Demo final : Example {
    Rect vibrate{25, 348, 120, 36};
    Input state;
    Demo() { controls.gamepad = true; }
    void update(const Input &i) override {
        controls.padIndex = std::max(0, controls.padIndex + i.pressed[SDL_SCANCODE_RIGHT] -
                                            i.pressed[SDL_SCANCODE_LEFT]);
        state = i;
        for (int j = 0; j < 6; j++) {
            float &a = state.axes[j];
            if (j < 4) {
                if (std::abs(a) < .1f)
                    a = 0;
            } else
                a = a < .05f ? -1.f : 2 * a - 1;
        }
        controls.rumble = !state.padName.empty() && clicked(i, vibrate);
    }
    void fixture(Input &i, unsigned) override {
        i.padName = "Scripted controller";
        i.axes = {.25f, -.6f, 0, .3f, .8f, 0};
        i.pad.set(0);
    }
    void draw(Canvas &c) const override {
        heading(c,
                std::format("Gamepad {}     {}", controls.padIndex,
                            state.padName.empty() ? "Disconnected" : state.padName),
                "Left / Right   Select controller");
        constexpr const char *labels[]{"Left X",  "Left Y",       "Right X",
                                       "Right Y", "Left trigger", "Right trigger"};
        for (int j = 0; j < 6; j++)
            c.text({24, 106.f + j * 33}, std::format("{}    {:.2f}", labels[j], state.axes[j]), 18);
        c.rect({255, 103, 490, 242}, pale, 74);
        for (int j = 0; j < 2; j++) {
            Point origin{365.f + j * 265, 190};
            c.circle(origin, 61, ink);
            c.circle(origin + Point{state.axes[2 * j], state.axes[2 * j + 1]} * 39, 21, blue);
        }
        for (int j = 0; j < 21; j++)
            c.circle({300.f + 20 * j, 296}, 8, state.pad[j] ? red : gray);
        button(c, vibrate, "Vibrate", !state.padName.empty());
    }
    void verify() override {
        Input i;
        fixture(i, 0);
        i.axes[0] = .04f;
        i.mouse = {60, 360};
        i.clicked.set(1);
        step(i);
        require(state.axes[0] == 0 && state.axes[1] == -.6f && state.axes[5] == -1 && controls.rumble,
                "dead zones and rumble");
        step(key(SDL_SCANCODE_LEFT));
        require(!controls.padIndex && !controls.rumble, "disconnected");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_input_gamepad", demo);
}
