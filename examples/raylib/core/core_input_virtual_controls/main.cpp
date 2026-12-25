// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_input_virtual_controls.c (914034f1880b).
// Example contributed by GreenSnakeLinux (@GreenSnakeLinux),
// reviewed by Ramon Santamaria (@raysan5), oblerion (@oblerion) and danilwhale (@danilwhale)
// Copyright (c) 2024-2025 GreenSnakeLinux (@GreenSnakeLinux) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

using namespace sample;

struct Demo final : Example {
    Point player = center;
    int pressed = -1;
    static constexpr Point axes[]{{0, -1}, {-1, 0}, {1, 0}, {0, 1}};
    Point buttonAt(int j) const { return Point{100, 350} + axes[j] * 45; }
    void update(const Input &i) override {
        pressed = -1;
        if (i.touches.empty() && !i.buttons[1])
            return;
        auto p = i.touches.empty() ? i.mouse : i.touches.front();
        for (int j = 0; j < 4; ++j) {
            auto d = p - buttonAt(j);
            if (std::abs(d.x) + std::abs(d.y) < 30) {
                pressed = j;
                player = player + axes[j] * (75 * i.dt);
                break;
            }
        }
    }
    void draw(Canvas &c) const override {
        heading(c, "Virtual controls", "Hold a direction with the mouse or a finger");
        c.circle(player, 24, red);
        for (int j = 0; j < 4; j++) {
            auto p = buttonAt(j), d = axes[j], normal = Point{-d.y, d.x};
            c.circle(p, 30, j == pressed ? blue : ink);
            for (float sign : {-1.f, 1.f})
                c.line(p + d * 8, p - d * 5 + normal * (sign * 10), 4, paper);
        }
    }
    void verify() override {
        Input i;
        i.touches = {buttonAt(0)};
        i.dt = .2f;
        step(i);
        require(player.y == 210, "touch speed");
        i.touches.clear();
        i.buttons.set(1);
        i.mouse = buttonAt(1) + Point{16, 16};
        step(i);
        require(pressed < 0, "diamond bounds");
        i.mouse = buttonAt(2);
        step(i);
        require(player.x == 415, "mouse movement");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_input_virtual_controls", demo);
}
