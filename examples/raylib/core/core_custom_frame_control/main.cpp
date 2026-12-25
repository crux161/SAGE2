// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_custom_frame_control.c (914034f1880b).
// Copyright (c) 2021-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

using namespace sample;

struct Demo final : Example {
    float x{}, seconds{}, dt{};
    bool paused{};
    void update(const Input &i) override {
        if (i.pressed[SDL_SCANCODE_SPACE])
            paused = !paused;
        controls.fps =
            std::max(0, controls.fps + 20 * (i.pressed[SDL_SCANCODE_UP] - i.pressed[SDL_SCANCODE_DOWN]));
        dt = i.dt;
        if (!paused) {
            seconds += dt;
            x += 200 * dt;
            if (x >= 800)
                x = seconds = 0;
        }
    }
    void draw(Canvas &c) const override {
        for (int n = 0; n < 4; n++)
            c.line({200.f * n, 100}, {200.f * n, 360}, 2, pale);
        heading(c, "Manual frame pacing", "Up / Down   Adjust limit by 20 fps      Space   Pause");
        c.text({552, 22}, std::format("Target {}    Actual {:.0f}", controls.fps, dt > 0 ? 1 / dt : 0),
               19, green);
        c.circle({x, 225}, 30, red);
        c.text({std::clamp(x, 64.f, 736.f), 140}, std::format("{:.0f} ms", seconds * 1000), 18, ink,
               true);
        c.text({24, 390}, std::format("200 pixels per second      x = {:.1f}     {}", x,
                                      paused ? "Paused" : "Running"));
    }
    void verify() override {
        Input i;
        i.dt = .5f;
        step(i);
        require(x == 100, "elapsed motion");
        step(key(SDL_SCANCODE_SPACE));
        for (int j = 0; j < 4; j++)
            step(key(SDL_SCANCODE_DOWN));
        require(x == 100 && controls.fps == 0, "pause and uncap");
        step(key(SDL_SCANCODE_UP));
        require(controls.fps == 20, "restore pacing");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_custom_frame_control", demo);
}
