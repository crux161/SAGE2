// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_input_keys.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    Point ball = center;
    void update(const Input &in) override {
        ball.x += 2 * (in.held[SDL_SCANCODE_RIGHT] - in.held[SDL_SCANCODE_LEFT]);
        ball.y += 2 * (in.held[SDL_SCANCODE_DOWN] - in.held[SDL_SCANCODE_UP]);
    }
    void draw(Canvas &c) const override {
        c.text({24, 22}, "Move the ball with the arrow keys");
        c.circle(ball, 50, red);
    }
    void verify() override {
        Input in;
        in.held.set(SDL_SCANCODE_RIGHT).set(SDL_SCANCODE_UP);
        step(in);
        step(in);
        require(ball == Point{404, 221}, "diagonal hold");
        in.held.set(SDL_SCANCODE_LEFT).set(SDL_SCANCODE_DOWN);
        step(in);
        require(ball == Point{404, 221}, "opposite directions");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_input_keys", demo);
}
