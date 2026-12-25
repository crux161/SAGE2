// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_rectangle_scaling.c (914034f1880b).
// Example contributed by Vlad Adrian (@demizdor) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2018-2025 Vlad Adrian (@demizdor) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    Rect box{100, 100, 200, 80};
    bool ready{}, drag{};
    Rect handle() const { return {box.x + box.w - 12, box.y + box.h - 12, 12, 12}; }
    void update(const Input &in) override {
        ready = handle().contains(in.mouse);
        if (ready && in.clicked[1])
            drag = true;
        if (drag) {
            box.w = std::clamp(in.mouse.x - box.x, 12.f, 800 - box.x);
            box.h = std::clamp(in.mouse.y - box.y, 12.f, 450 - box.y);
            drag = in.buttons[1];
        }
    }
    void draw(Canvas &c) const override {
        c.text({24, 22}, "Drag the bottom right corner to resize");
        c.rect(box, 0xbfe8d6);
        c.outline(box, ready || drag ? red : green);
        c.rect(handle(), ready || drag ? red : green);
    }
    void verify() override {
        Input in;
        in.clicked.set(1);
        in.buttons.set(1);
        in.mouse = {295, 176};
        step(in);
        require(drag, "acquire handle");
        in.clicked.reset();
        in.mouse = {-1, 80};
        step(in);
        require(box.w == 12 && box.h == 12, "minimum");
        in.mouse = {900, 600};
        in.buttons.reset();
        step(in);
        step({});
        require(!drag && box.w == 700 && box.h == 350, "release at maximum");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_rectangle_scaling", demo);
}
