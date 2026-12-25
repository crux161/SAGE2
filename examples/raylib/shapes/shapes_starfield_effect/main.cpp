// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_starfield_effect.c (914034f1880b).
// Example contributed by JP Mortiboys (@themushroompirates) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 JP Mortiboys (@themushroompirates)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    struct Star {
        Point p;
        float z = 1;
    };
    std::array<Star, 420> stars;
    std::mt19937 rng{42};
    float speed = 10.f / 9;
    bool lines = true;
    Star fresh() { return {{float(rng() % 801) - 400, float(rng() % 451) - 225}, 1}; }
    Demo() {
        for (auto &s : stars)
            s = fresh();
    }
    Point project(const Star &s, float back = 0) const {
        return center + s.p * (1 / std::clamp(s.z + back, .0001f, 1.f));
    }
    void update(const Input &i) override {
        speed = std::clamp(speed + 2 * i.wheel / 9, .1f, 2.f);
        if (i.pressed[SDL_SCANCODE_SPACE])
            lines = !lines;
        for (auto &s : stars) {
            s.z -= i.dt * speed;
            if (s.z <= 0 || !Rect{0, 0, 800, 450}.contains(project(s)))
                s = fresh();
        }
    }
    void draw(Canvas &c) const override {
        c.rect({0, 0, 800, 450}, ink);
        for (auto &s : stars) {
            if (lines)
                c.line(project(s, 1.f / 32), project(s), 1.5f, paper);
            else
                c.circle(project(s), 5 - 4 * s.z, paper);
        }
        c.rect({12, 12, 360, 42}, ink, 6);
        c.text(
            {22, 20},
            std::format("Wheel   Speed {:.1f}     Space   {}", speed * 4.5f, lines ? "Lines" : "Points"),
            18, paper);
    }
    void verify() override {
        Input i = key(SDL_SCANCODE_SPACE);
        i.dt = 2;
        i.wheel = 30;
        step(i);
        require(!lines && speed == 2 && stars[7].z == 1, "recycle");
        require(project({{10, 15}, .5f}) == Point{420, 255}, "perspective");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_starfield_effect", demo);
}
