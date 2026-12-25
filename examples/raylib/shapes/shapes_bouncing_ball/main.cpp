// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_bouncing_ball.c (914034f1880b).
// Example contributed by Ramon Santamaria (@raysan5), reviewed by Jopestpe (@jopestpe)
// Copyright (c) 2013-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    Point p = center, v{5, 4};
    bool gravity = true, paused{};
    unsigned ticks{};
    void update(const Input &in) override {
        if (in.pressed[SDL_SCANCODE_G])
            gravity = !gravity;
        if (in.pressed[SDL_SCANCODE_SPACE])
            paused = !paused;
        if (paused) {
            ++ticks;
            return;
        }
        p = p + v;
        if (gravity)
            v.y += .2f;
        if (p.x >= 780 || p.x <= 20)
            v.x = -v.x;
        if (p.y >= 430 || p.y <= 20)
            v.y *= -.95f;
    }
    void draw(Canvas &c) const override {
        c.circle(p, 20, red);
        c.text({24, 398}, gravity ? "G   Gravity on" : "G   Gravity off", 20, gravity ? green : gray);
        c.text({222, 398}, "Space   Pause or resume");
        if (paused && (ticks / 30) % 2)
            c.text({400, 200}, "Paused", 32, gray, true);
    }
    void verify() override {
        p = {775, 426};
        step({});
        require(v.x == -5 && std::abs(v.y + 3.99f) < .001f, "restitution after gravity");
        Input in;
        in.pressed.set(SDL_SCANCODE_SPACE).set(SDL_SCANCODE_G);
        step(in);
        for (int i = 0; i < 29; ++i)
            step({});
        require(p == Point{780, 430} && !gravity && ticks == 30, "paused simulation");
        in.pressed.reset(SDL_SCANCODE_G);
        auto prior = v.y;
        step(in);
        require(v.y == prior && p.x == 775, "resume without gravity");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_bouncing_ball", demo);
}
