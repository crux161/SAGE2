// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_window_should_close.c (914034f1880b).
// Copyright (c) 2013-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    bool prompt{};
    void closeRequested() override { prompt = true; }
    void update(const Input &in) override {
        if (!prompt)
            return;
        if (in.pressed[SDL_SCANCODE_Y])
            controls.quit = true;
        else if (in.pressed[SDL_SCANCODE_N])
            prompt = false;
    }
    void draw(Canvas &c) const override {
        if (prompt)
            c.rect({0, 125, 800, 200}, ink);
        c.text({400, 208}, prompt ? "Close this window?    Y / N" : "Press Escape or close the window",
               28, prompt ? paper : ink, true);
    }
    void verify() override {
        Input in;
        in.close = true;
        step(in);
        require(prompt && !controls.quit, "close should prompt");
        in.close = false;
        in.pressed.set(SDL_SCANCODE_N);
        step(in);
        require(!prompt && !controls.quit, "cancel");
        in.pressed.reset().set(SDL_SCANCODE_ESCAPE);
        step(in);
        require(prompt, "escape");
        in.pressed.reset().set(SDL_SCANCODE_Y);
        step(in);
        require(controls.quit, "confirm");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_window_should_close", demo);
}
