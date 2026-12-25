// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_collision_area.c (914034f1880b).
// Copyright (c) 2013-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    Rect a{10, 175, 200, 100}, b{370, 195, 60, 60}, overlap{};
    int speed = 4;
    bool paused{};
    void update(const Input &in) override {
        if (!paused) {
            a.x += speed;
            if (a.x <= 0 || a.x + a.w >= 800)
                speed = -speed;
        }
        b.x = std::clamp(in.mouse.x - 30, 0.f, 740.f);
        b.y = std::clamp(in.mouse.y - 30, 40.f, 390.f);
        float x = std::max(a.x, b.x), y = std::max(a.y, b.y);
        overlap = {x, y, std::max(0.f, std::min(a.x + a.w, b.x + b.w) - x),
                   std::max(0.f, std::min(a.y + a.h, b.y + b.h) - y)};
        if (in.pressed[SDL_SCANCODE_SPACE])
            paused = !paused;
    }
    void draw(Canvas &c) const override {
        bool hit = overlap.w > 0 && overlap.h > 0;
        c.rect(a, gold);
        c.rect(b, blue);
        if (hit)
            c.rect(overlap, green);
        c.rect({0, 0, 800, 40}, hit ? red : ink);
        c.text({400, 8},
               hit ? std::format("Collision area    {} square pixels", int(overlap.w) * int(overlap.h))
                   : "Move the blue square over the gold rectangle",
               19, paper, true);
        c.text({24, 400}, paused ? "Space   Resume" : "Space   Pause", 18, gray);
    }
    void verify() override {
        Input in;
        in.mouse = {220, 225};
        in.pressed.set(SDL_SCANCODE_SPACE);
        step(in);
        require(overlap.w == 24 && overlap.h == 60, "partial overlap");
        in.pressed.reset();
        in.mouse = {244, 225};
        step(in);
        require(!overlap.w && a.x == 14, "edge touch and pause");
        in.mouse = {900, -100};
        step(in);
        require(b.x == 740 && b.y == 40, "play area");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_collision_area", demo);
}
