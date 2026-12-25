// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_2d_camera.c (914034f1880b).
// Copyright (c) 2016-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "raster.hpp"
#include <random>

using namespace sample;

struct Demo final : Example {
    struct Building {
        float end, top;
        Color color;
    };
    std::vector<Building> city;
    Point player{420, 300};
    float angle{}, zoom = 1;
    Demo() {
        std::mt19937 gen{71};
        float x = -6000;
        for (int j = 0; j < 100; j++) {
            x += 50 + gen() % 151;
            Color tint =
                Color(((200 + gen() % 41) << 16) | ((200 + gen() % 41) << 8) | (200 + gen() % 51));
            city.push_back({x, 320.f - (100 + gen() % 701), tint});
        }
    }
    void update(const Input &i) override {
        player.x += 2 * direction(i, true).x;
        angle = std::clamp(angle + i.held[SDL_SCANCODE_S] - i.held[SDL_SCANCODE_A], -40.f, 40.f);
        zoom = std::clamp(zoom * std::exp(i.wheel * .1f), .1f, 3.f);
        if (i.pressed[SDL_SCANCODE_R]) {
            angle = 0;
            zoom = 1;
        }
    }
    Point world(Point pixel) const { return player + rotate(pixel - center, -angle * rad) * (1 / zoom); }
    void fixture(Input &i, unsigned n) override {
        if (n < 12)
            i = key(SDL_SCANCODE_A);
        if (n == 0)
            i.wheel = -7;
    }
    void draw(Canvas &c) const override {
        Raster image;
        image.fill([&](Point pixel) {
            auto p = world(pixel * 2.5f);
            if (std::abs(p.x - player.x) < 20 && std::abs(p.y - player.y) < 20)
                return red;
            if (p.y >= 320)
                return gray;
            auto it = std::lower_bound(city.begin(), city.end(), p.x,
                                       [](auto &b, float x) { return b.end < x; });
            return p.x >= -6000 && it != city.end() && p.y >= it->top ? it->color : paper;
        });
        image.show(c);
        for (Point axis : {Point{1, 0}, Point{0, 1}}) {
            auto d = rotate(axis, angle * rad) * 600;
            c.line(center - d, center + d, 1, green);
        }
        c.rect({0, 0, 800, 48}, ink);
        c.text({22, 12},
               std::format("Left / Right   Walk      A / S   Rotate      Wheel   Zoom      R   Reset    "
                           "  {:.0f} deg    {:.2f}x",
                           angle, zoom),
               17, paper);
        c.outline({2, 2, 796, 446}, red, 4);
    }
    void verify() override {
        Input i = key(SDL_SCANCODE_S);
        i.wheel = 2;
        i.held.set(SDL_SCANCODE_RIGHT);
        for (int j = 0; j < 50; j++)
            step(i);
        require(world(center) == Point{520, 300} && angle == 40 && zoom == 3, "camera limits");
        step(key(SDL_SCANCODE_R));
        require(!angle && zoom == 1 && player.x == 520, "reset lens only");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_2d_camera", demo);
}
