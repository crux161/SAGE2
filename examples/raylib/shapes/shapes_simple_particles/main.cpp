// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_simple_particles.c (914034f1880b).
// Example contributed by Jordi Santonja (@JordSant)
// Copyright (c) 2025 Jordi Santonja (@JordSant)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    enum Kind { water, smoke, fire };
    struct Particle {
        Point p, v;
        int type;
        float radius, life{};
    };
    std::deque<Particle> particles;
    int type = water, rate = -2;
    Point source = center;
    std::mt19937 rng{17};
    void emit() {
        if (particles.size() >= 3000)
            return;
        float speed = (rng() % 10) * .2f;
        if (type == fire)
            speed *= .1f;
        particles.push_back({source, polar(rng() % 360, speed), type,
                             type == water   ? 5.f
                             : type == smoke ? 7.f
                                             : 10.f});
    }
    void fixture(Input &i, unsigned n) override {
        if (n < 5)
            i = key(SDL_SCANCODE_UP);
        if (n == 25 || n == 47)
            i = key(SDL_SCANCODE_RIGHT);
    }
    void update(const Input &i) override {
        type = (type + 3 + i.pressed[SDL_SCANCODE_RIGHT] - i.pressed[SDL_SCANCODE_LEFT]) % 3;
        rate = std::clamp(rate + i.pressed[SDL_SCANCODE_UP] - i.pressed[SDL_SCANCODE_DOWN], -3000, 3000);
        if (i.buttons[1])
            source = i.mouse;
        if (rate < 0) {
            if (rng() % (-rate) == 0)
                emit();
        } else
            for (int n = 0; n < rate; n++)
                emit();
        for (auto &a : particles) {
            a.life += 1.f / 60;
            a.v.y += a.type == water ? .2f : -.05f;
            a.p = a.p + a.v;
            if (a.type == smoke)
                a.radius += .5f;
            if (a.type == fire) {
                a.p.x += std::cos(a.life * 215);
                a.radius -= .15f;
            }
        }
        std::erase_if(particles, [](const Particle &a) {
            float r = a.radius;
            return (a.type == smoke && a.life >= 1.05f) || r <= .02f ||
                   !Rect{-r, -r, 800 + 2 * r, 450 + 2 * r}.contains(a.p);
        });
    }
    void draw(Canvas &c) const override {
        for (auto &a : particles)
            c.circle(a.p, a.radius,
                     a.type == water   ? blue
                     : a.type == smoke ? blend(gray, paper, a.life / 1.05f)
                                       : blend(gold, red, a.life * .9f));
        constexpr const char *types[]{"Water", "Smoke", "Fire"};
        banner(c,
               std::format(
                   "Left / Right   {}      Up / Down   Rate {}      Drag   Position      {} particles",
                   types[type], rate, particles.size()));
    }
    void verify() override {
        rate = 1;
        step({});
        require(particles.size() == 1 && particles.front().type == water, "spawn");
        step(key(SDL_SCANCODE_LEFT));
        require(type == fire && particles.back().radius < 10, "fire decay");
        rate = 0;
        for (int n = 0; n < 100; n++)
            step({});
        require(particles.empty(), "retire particles");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_simple_particles", demo);
}
