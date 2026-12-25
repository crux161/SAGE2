// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_window_letterbox.c (914034f1880b).
// Example contributed by Anata (@anatagawa) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2019-2025 Anata (@anatagawa) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "display.hpp"
#include <random>

using namespace sample;

struct Demo final : Example {
    std::array<Color, 10> bands;
    Point size{800, 450}, mouse{}, virtualMouse{};
    Fit view = fit(size, {640, 480}, 3);
    std::mt19937 rng{1024};
    void colors() {
        for (auto &color : bands)
            color = rng() & 0xffffff;
    }
    Demo() {
        controls.resizable = true;
        colors();
    }
    void update(const Input &i) override {
        if (i.pressed[SDL_SCANCODE_SPACE])
            colors();
        size = i.extent;
        mouse = i.mouse;
        view = fit(size, {640, 480}, 3);
        auto p = view.inverse(mouse);
        virtualMouse = {std::clamp(p.x, 0.f, 640.f), std::clamp(p.y, 0.f, 480.f)};
    }
    void draw(Canvas &c) const override {
        c.rect({0, 0, size.x, size.y}, ink);
        auto r = view.dest;
        for (int j = 0; j < 10; j++)
            c.rect({r.x, r.y + j * r.h / 10, r.w, r.h / 10}, bands[j]);
        c.rect({r.x + 8, r.y + 8, r.w - 16, 70}, paper, 5);
        c.text({r.x + 16, r.y + 16},
               std::format("Window {:.0f}, {:.0f}   /   Virtual {:.0f}, {:.0f}\nResize or press Space "
                           "for new colors",
                           mouse.x, mouse.y, virtualMouse.x, virtualMouse.y),
               16);
        c.circle({r.x + virtualMouse.x * r.w / 640, r.y + virtualMouse.y * r.h / 480}, 8, paper);
    }
    void verify() override {
        step({});
        require(virtualMouse == Point{320, 240} && view.dest.x == 100, "horizontal bars");
        Input i;
        i.extent = {480, 800};
        i.mouse = {240, 25};
        step(i);
        require(virtualMouse == Point{320, 0} && view.dest.y == 220, "vertical bars");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_window_letterbox", demo);
}
