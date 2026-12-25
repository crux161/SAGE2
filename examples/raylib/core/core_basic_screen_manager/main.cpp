// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_basic_screen_manager.c (914034f1880b).
// Copyright (c) 2021-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    enum Screen { logo, title, gameplay, ending } screen = logo;
    int ticks{};
    void update(const Input &in) override {
        if (screen == logo) {
            if (++ticks > 120)
                screen = title;
        } else if (in.pressed[SDL_SCANCODE_RETURN] || in.clicked[1]) {
            screen = screen == title ? gameplay : screen == gameplay ? ending : title;
        }
    }
    void draw(Canvas &c) const override {
        constexpr Color colors[]{ink, green, purple, blue};
        constexpr const char *names[]{"SAGE2", "Title", "Gameplay", "Ending"};
        c.rect({0, 0, 800, 450}, colors[screen]);
        c.text({400, 147}, names[screen], 58, paper, true);
        c.text({400, 246}, screen == logo ? "Wait two seconds" : "Enter or tap to continue", 22, paper,
               true);
    }
    void verify() override {
        for (int i = 0; i < 120; ++i)
            step({});
        require(screen == logo, "early skip");
        step({});
        require(screen == title, "logo timeout");
        Input key;
        key.pressed.set(SDL_SCANCODE_RETURN);
        step(key);
        require(screen == gameplay, "enter");
        Input tap;
        tap.clicked.set(1);
        step(tap);
        require(screen == ending, "tap");
        step(key);
        require(screen == title, "return");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_basic_screen_manager", demo);
}
