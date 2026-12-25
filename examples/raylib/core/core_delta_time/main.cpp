// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_delta_time.c (914034f1880b).
// Example contributed by Robin (@RobinsAviary) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Robin (@RobinsAviary)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    float timed{}, perFrame{}, dt{};
    void update(const Input &in) override {
        controls.fps = std::max(0, controls.fps + int(in.wheel));
        dt = in.dt;
        timed += 60 * dt;
        perFrame += 1;
        if (timed > 800)
            timed = 0;
        if (perFrame > 800)
            perFrame = 0;
        if (in.pressed[SDL_SCANCODE_R])
            timed = perFrame = 0;
    }
    void draw(Canvas &c) const override {
        c.text({24, 20}, std::format("Target   {}      Frame   {:.2f} ms      {:.0f} fps",
                                     controls.fps ? std::to_string(controls.fps) : "uncapped", dt * 1000,
                                     dt > 0 ? 1 / dt : 0));
        c.text({24, 70}, "60 pixels per second", 18, red);
        c.text({24, 220}, "1 pixel per frame", 18, blue);
        c.circle({timed, 150}, 32, red);
        c.circle({perFrame, 300}, 32, blue);
        c.text({24, 398}, "Wheel   Adjust frame limit          R   Reset", 18, gray);
    }
    void verify() override {
        Input in;
        in.dt = 1.f / 30;
        for (int i = 0; i < 30; ++i)
            step(in);
        require(std::abs(timed - 60) < .001f && perFrame == 30, "30 Hz comparison");
        in.wheel = -80;
        in.pressed.set(SDL_SCANCODE_R);
        step(in);
        require(!timed && !perFrame && !controls.fps, "reset and uncap");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_delta_time", demo);
}
