// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_highdpi_testbed.c (914034f1880b).
// Example contributed by Ramon Santamaria (@raysan5) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "display.hpp"

using namespace sample;

struct Demo final : Example {
    Displays d;
    Point size{800, 450}, px = size, mouse{};
    Demo() { controls.resizable = true; }
    Point physical() const { return {mouse.x * px.x / size.x, mouse.y * px.y / size.y}; }
    void update(const Input &i) override {
        d.refresh(native, false);
        size = i.extent;
        px = i.pixels;
        mouse = i.mouse;
        if (i.pressed[SDL_SCANCODE_SPACE] || i.pressed[SDL_SCANCODE_F])
            fullscreen(native, i.pressed[SDL_SCANCODE_SPACE]);
    }
    void draw(Canvas &c) const override {
        c.line({mouse.x, 0}, {mouse.x, size.y}, 1, red);
        c.line({0, mouse.y}, {size.x, mouse.y}, 1, red);
        heading(c, "High DPI testbed", "Space   Desktop fullscreen      F   Exclusive fullscreen");
        auto p = physical();
        auto &screen = d.list[d.active];
        c.text({24, 107},
               std::format("Display {} / {}     {}     {:.0f} Hz\nPosition    {:.0f}, {:.0f}\nWindow    "
                           "{:.0f} x {:.0f}\nDrawable    {:.0f} x {:.0f}\nContent scale    "
                           "{:.2f}\nPointer    {:.0f}, {:.0f}     Pixels    {:.0f}, {:.0f}",
                           d.active + 1, d.list.size(), screen.name, screen.hz, d.pos.x, d.pos.y, size.x,
                           size.y, px.x, px.y, screen.scale, mouse.x, mouse.y, p.x, p.y),
               19);
        c.circle(mouse, 6, red);
    }
    void verify() override {
        Input i;
        i.pixels = {1600, 900};
        step(i);
        require(physical() == Point{800, 450}, "physical pointer");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_highdpi_testbed", demo);
}
