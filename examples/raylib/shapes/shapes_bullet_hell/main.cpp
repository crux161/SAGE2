// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_bullet_hell.c (914034f1880b).
// Example contributed by Zero (@zerohorsepower) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Zero (@zerohorsepower)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    struct Shot {
        Point p, v;
        Color color;
    };
    std::vector<Shot> shots;
    float speed = 3, base{}, rotation{};
    int rows = 6, increment = 5, cooldown = 2, timer = 2;
    bool fast = true;
    void update(const Input &i) override {
        if (--timer < 0) {
            timer = cooldown;
            for (int n = 0; n < rows && shots.size() < 500000; n++)
                shots.push_back({center, polar(base + n * 360.f / rows, speed), n % 2 ? blue : red});
            base = wrap(base + increment);
        }
        for (auto &s : shots)
            s.p = s.p + s.v;
        std::erase_if(shots, [](const Shot &b) { return !Rect{-20, -20, 840, 490}.contains(b.p); });
        auto &k = i.pressed;
        rows = std::clamp(rows + (k[SDL_SCANCODE_RIGHT] || k[SDL_SCANCODE_D]) -
                              (k[SDL_SCANCODE_LEFT] || k[SDL_SCANCODE_A]),
                          1, 359);
        speed = std::max(.5f, speed + .25f * ((k[SDL_SCANCODE_UP] || k[SDL_SCANCODE_W]) -
                                              (k[SDL_SCANCODE_DOWN] || k[SDL_SCANCODE_S])));
        cooldown = std::max(1, cooldown + k[SDL_SCANCODE_X] - k[SDL_SCANCODE_Z]);
        if (i.held[SDL_SCANCODE_SPACE])
            increment = (increment + 1) % 360;
        if (k[SDL_SCANCODE_RETURN])
            fast = !fast;
        if (k[SDL_SCANCODE_C])
            shots.clear();
        rotation = wrap(rotation + 1);
    }
    void draw(Canvas &c) const override {
        for (int j = 0; j < 2; j++)
            stroke(c, polygon(center, 85, 4, rotation + j * 45), gray, 1, true);
        for (float r : {30, 50, 70})
            ring(c, center, r, 1, gray);
        // A dense wave can exceed the vector batch capacity. Composite it into a bounded target.
        if (shots.size() > 30000) {
            Raster target;
            for (auto &b : shots) {
                Point p = b.p * .4f;
                for (int y = std::max(0, int(p.y) - 4); y < std::min(180, int(p.y) + 5); y++)
                    for (int x = std::max(0, int(p.x) - 4); x < std::min(320, int(p.x) + 5); x++)
                        if ((Point{float(x), float(y)} - p).length() <= 4)
                            target.at(x, y) = b.color;
            }
            target.show(c);
        } else
            for (auto &b : shots) {
                if (!fast)
                    c.circle(b.p, 11, ink);
                c.circle(b.p, 10, b.color);
            }
        banner(c,
               std::format(
                   "Rows {}    Speed {:.2f}    Interval {}    Turn {} deg     {} active     Enter   {}",
                   rows, speed, cooldown, increment, shots.size(), fast ? "Fast" : "Outlined"));
        c.text(
            {16, 415},
            "Arrows / WASD   Rows and speed       Z / X   Interval       Space   Turn       C   Clear",
            16);
    }
    void verify() override {
        step({});
        step({});
        require(shots.empty(), "initial cooldown");
        step({});
        require(shots.size() == 6 && base == 5 && shots.front().p == Point{403, 225}, "radial wave");
        step(key(SDL_SCANCODE_UP));
        require(speed == 3.25f && shots.front().v.x == 3, "existing velocity");
        step(key(SDL_SCANCODE_C));
        require(shots.empty(), "clear");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_bullet_hell", demo);
}
