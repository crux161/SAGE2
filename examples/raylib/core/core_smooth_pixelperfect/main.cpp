// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_smooth_pixelperfect.c (914034f1880b).
// Example contributed by Giancamillo Alessandroni (@NotManyIdeasDev) and
// reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2021-2025 Giancamillo Alessandroni (@NotManyIdeasDev) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "raster.hpp"

using namespace sample;

struct Demo final : Example {
    bool smooth = true, overscan = false;
    float t{};
    Point coarse{}, fine{};
    void update(const Input &i) override {
        t += i.dt;
        if (i.pressed[SDL_SCANCODE_S])
            smooth = !smooth;
        if (i.pressed[SDL_SCANCODE_O])
            overscan = !overscan;
        Point p{50 * std::sin(t) - 10, 30 * std::cos(t)};
        coarse = {std::trunc(p.x), std::trunc(p.y)};
        fine = p - coarse;
    }
    Rect dest() const {
        Rect d = overscan ? Rect{-5, -5, 810, 460} : Rect{80, 45, 640, 360};
        if (smooth) {
            d.x -= fine.x * d.w / 160;
            d.y -= fine.y * d.h / 90;
        }
        return d;
    }
    void draw(Canvas &c) const override {
        Raster target(160, 90);
        target.fill([&](Point pixel) {
            Point world = pixel + coarse;
            auto inside = [&](Rect r, float angle) {
                return Rect{0, 0, r.w, r.h}.contains(rotate(world - Point{r.x, r.y}, -angle * rad));
            };
            if (inside({80, 65, 15, 25}, 60 * t + 45))
                return blue;
            if (inside({90, 55, 30, 10}, -60 * t))
                return red;
            if (inside({70, 35, 20, 20}, 60 * t))
                return ink;
            return pale;
        });
        target.show(c, dest());
        c.rect({0, 0, 800, 42}, paper);
        c.text({20, 10},
               std::format(
                   "160 x 90     S   Smoothing {}      O   Overscan {}       Remainder {:.2f}, {:.2f}",
                   smooth ? "on" : "off", overscan ? "on" : "off", fine.x, fine.y),
               17);
    }
    void verify() override {
        step({});
        require(std::abs(fine.x) < 1 && std::abs(coarse.x + fine.x - (50 * std::sin(t) - 10)) < .001f,
                "camera split");
        step(key(SDL_SCANCODE_S));
        require(dest().x == 80, "integer camera");
        step(key(SDL_SCANCODE_O));
        require(dest().w == 810, "overscan");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_smooth_pixelperfect", demo);
}
