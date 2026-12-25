// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_2d_camera_mouse_zoom.c (914034f1880b).
// Example contributed by Jeffery Myers (@JeffM2501) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2022-2025 Jeffery Myers (@JeffM2501)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    Point offset{}, target{}, mouse = center;
    float zoom = 1;
    bool dragZoom{};
    Point world(Point p) const { return (p - offset) * (1 / zoom) + target; }
    Point screen(Point p) const { return (p - target) * zoom + offset; }
    void update(const Input &in) override {
        mouse = in.mouse;
        if (in.pressed[SDL_SCANCODE_1])
            dragZoom = false;
        if (in.pressed[SDL_SCANCODE_2])
            dragZoom = true;
        if (in.buttons[1])
            target = target - in.delta * (1 / zoom);
        if (dragZoom ? in.clicked[3] : in.wheel != 0) {
            target = world(mouse);
            offset = mouse;
        }
        float amount = dragZoom ? (in.buttons[3] ? .005f * in.delta.x : 0) : .2f * in.wheel;
        if (amount)
            zoom = std::clamp(std::exp(std::log(zoom) + amount), .125f, 64.f);
    }
    void draw(Canvas &c) const override {
        for (int i = -50; i <= 50; ++i) {
            float x = i * 50.f, y = x + 1250;
            c.line(screen({x, -1250}), screen({x, 3750}), 1, pale);
            c.line(screen({-2500, y}), screen({2500, y}), 1, pale);
        }
        c.circle(screen(center), 50 * zoom, red);
        c.circle(mouse, 4, ink);
        c.text({std::clamp(mouse.x - 35, 4.f, 700.f), std::max(4.f, mouse.y - 28)},
               std::format("[{}, {}]", int(mouse.x), int(mouse.y)), 17);
        c.rect({12, 12, 467, 63}, paper, 6);
        c.text({24, 18}, "Left drag to pan       1   Wheel zoom       2   Drag zoom", 18);
        c.text({24, 43},
               std::format("{}      {:.2f}x",
                           dragZoom ? "Drag right button horizontally" : "Scroll over a point", zoom),
               18, gray);
    }
    void verify() override {
        Input in;
        in.mouse = {210, 127};
        in.wheel = 2;
        step(in);
        require(zoom > 1 && (world(in.mouse) - in.mouse).length() < .01f, "wheel anchor");
        in.wheel = 0;
        in.buttons.set(1);
        in.delta = {14, 0};
        step(in);
        require((screen(in.mouse) - Point{224, 127}).length() < .01f, "zoom-adjusted pan");
        in.buttons.reset().set(3);
        in.clicked.set(3);
        in.pressed.set(SDL_SCANCODE_2);
        in.delta.x = 2000;
        Point anchor = world(in.mouse);
        step(in);
        require(zoom == 64 && world(in.mouse) == anchor, "drag anchor and maximum");
        in.clicked.reset();
        in.delta.x = -4000;
        step(in);
        require(zoom == .125f, "minimum");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_2d_camera_mouse_zoom", demo);
}
