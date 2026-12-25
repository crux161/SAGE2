// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_highdpi_demo.c (914034f1880b).
// Example contributed by Jonathan Marler (@marler8997) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Jonathan Marler (@marler8997)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "display.hpp"

using namespace sample;

struct Demo final : Example {
    Displays displays;
    Point size{800, 450}, px = size;
    Demo() { controls.resizable = true; }
    void update(const Input &i) override {
        size = i.extent;
        px = i.pixels;
        displays.refresh(native, i.pressed[SDL_SCANCODE_N]);
    }
    void draw(Canvas &c) const override {
        c.text({20, 14}, std::format("DPI scale     {:.2f}x      N   Next display", px.x / size.x), 22);
        for (int j = 0; j < 2; j++) {
            float y = size.y * (.23f + .39f * j);
            float total = j ? px.x : size.x;
            float step = std::max(1.f, 50 * size.x / std::max(1.f, total));
            for (int n = 0; n * step < size.x; n++) {
                c.rect({n * step, y, step, size.y * .16f}, n % 2 ? pale : j ? blue : green);
                if (n % 4 == 0)
                    c.text({n * step, y + size.y * .17f}, std::to_string(n * 50), 13);
            }
            c.text({20, y - 28}, std::format("{:.0f} {} units", total, j ? "physical pixel" : "window"),
                   18);
        }
    }
    void verify() override {
        Input i;
        i.pixels = {1600, 900};
        step(i);
        require(px.x / size.x == 2 && px.y / size.y == 2, "scale");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_highdpi_demo", demo);
}
