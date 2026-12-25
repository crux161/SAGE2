// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_outlines_thickness.c (914034f1880b).
// Example contributed by Matthew Roush (@MatthewRoush) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2026 Matthew Roush (@MatthewRoush)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    float width = 5;
    bool dragging{};
    void update(const Input &i) override {
        if (clicked(i, {280, 38, 240, 36}))
            dragging = true;
        if (dragging && i.buttons[1])
            width = std::clamp((i.mouse.x - 400) * 30 / 110, -30.f, 30.f);
        dragging = i.buttons[1] && dragging;
    }
    void draw(Canvas &c) const override {
        c.text({148, 42}, "Thickness", 19);
        c.line({290, 55}, {510, 55}, 4, pale);
        c.circle({400 + 110 * width / 30, 55}, 9, blue);
        c.text({547, 41}, std::format("{:.1f} px", width), 20);
        for (int n = 0; n < 3; n++) {
            float x = 35 + 255 * n;
            float rounding = n == 0 ? 0 : n == 1 ? .2f : 1.f;
            c.text({x, 135}, n == 0 ? "Rectangle" : n == 1 ? "Rounded rectangle" : "Circle", 18);
            c.rect({x, 175, 220, 220}, pale, 110 * rounding);
            auto path =
                rounded({x + width / 2, 175 + width / 2, 220 - width, 220 - width}, rounding, 32);
            stroke(c, path, blue, std::abs(width), true);
        }
    }
    void verify() override {
        step(click({295, 55}));
        require(width < 0, "outside stroke");
        Input i;
        i.buttons.set(1);
        i.mouse = {775, 20};
        step(i);
        require(width == 30, "drag clamp");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_outlines_thickness", demo);
}
