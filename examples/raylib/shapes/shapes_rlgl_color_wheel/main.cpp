// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_rlgl_color_wheel.c (914034f1880b).
// Example contributed by Robin (@RobinsAviary) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Robin (@RobinsAviary)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    int count = 64;
    float radius = 150, value = 1;
    Point knob{};
    bool lines{}, picking{}, sliding{};
    Rect slider{28, 169, 130, 20};
    Color color() const {
        float s = std::min(1.f, knob.length());
        return blend(hsv(0, 0, value), hsv(90 + degrees(knob), s), s);
    }
    std::string hex() const { return std::format("#{:06X}", color()); }
    void update(const Input &i) override {
        count = std::clamp(count + int(std::round(i.wheel)), 3, 256);
        radius = std::clamp(radius * (i.held[SDL_SCANCODE_UP]     ? 1.025f
                                      : i.held[SDL_SCANCODE_DOWN] ? .975f
                                                                  : 1),
                            32.f, 225.f);
        lines = i.held[SDL_SCANCODE_SPACE];
        if (i.clicked[1]) {
            sliding = slider.contains(i.mouse);
            picking = (i.mouse - center).length() <= radius + 10 && !sliding;
        }
        if (!i.buttons[1])
            sliding = picking = false;
        if (sliding)
            value = std::clamp((i.mouse.x - slider.x) / slider.w, 0.f, 1.f);
        if (picking) {
            auto p = i.mouse - center;
            knob = p * (1 / std::max(radius, p.length()));
        }
        if (i.command() && i.pressed[SDL_SCANCODE_C] && native && !capturing)
            SDL_SetClipboardText(hex().c_str());
    }
    // At a given bearing, intersect the ray with the current fan edge.
    // Interpolate along that edge, then between its color and the center.
    Color fan(Point p) const {
        float step = 360.f / count, angle = wrap(90 + degrees(p)),
              base = std::floor(angle / step) * step;
        float half = step * rad / 2, offset = (angle - base) * rad - half;
        float distance = p.length() * std::cos(offset) / std::cos(half);
        if (distance > 1)
            return paper;
        float t = .5f + .5f * std::tan(offset) / std::tan(half);
        return blend(hsv(0, 0, value), blend(hsv(base), hsv(base + step), t), distance);
    }
    void fixture(Input &i, unsigned n) override {
        if (!n)
            i = click({494, 149});
    }
    void draw(Canvas &c) const override {
        if (lines) {
            for (int j = 0; j < count; j++) {
                float a = j * 360.f / count;
                auto p = center + polar(a - 90, radius),
                     z = center + polar(a - 90 + 360.f / count, radius);
                c.line(center, p, 1.5, hsv(a));
                c.line(p, z, 2, hsv(a));
            }
        } else {
            Raster img(248, 248);
            img.fill([&](Point p) { return fan((p - Point{124, 124}) * (1.f / 124)); });
            img.show(c, {400 - radius, 225 - radius, 2 * radius, 2 * radius});
        }
        auto cursor = center + knob * radius;
        ring(c, cursor, 9, 4, ink);
        ring(c, cursor, 9, 2, paper);
        c.rect({28, 30, 130, 88}, color(), 6);
        c.outline({28, 30, 130, 88}, ink);
        c.text({28, 128}, hex(), 21, ink);
        c.rect(slider, pale, 4);
        c.rect({28, 169, value * 130, 20}, ink, 4);
        c.text({28, 203}, std::format("Value   {:.2f}", value), 16);
        c.text({28, 342}, std::format("{} triangles", count), 17);
        c.text({28, 372}, "Scroll to divide", 15);
        c.text({28, 395}, "Up / Down size", 15);
        c.text({634, 370}, "Hold SPACE", 16);
        c.text({634, 394}, "Ctrl+C copy", 16);
    }
    void verify() override {
        step(click({400, 75}));
        require(hex() == "#FF0000" && fan({0, -1}) == 0xff0000, "red rim");
        step(click({28, 180}));
        auto i = click(center);
        i.wheel = -100;
        step(i);
        require(hex() == "#000000" && count == 3 && fan({.8f, 0}) == paper, "triangle and dark center");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_rlgl_color_wheel", demo);
}
