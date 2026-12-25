// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_input_gestures_testbed.c (914034f1880b).
// Example contributed by ubkp (@ubkp) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2023-2025 ubkp (@ubkp)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "gestures.hpp"

using namespace sample;

struct Demo final : Example {
    Gesture g;
    int filters = 1;
    std::deque<std::string> history;
    Rect repeats{20, 20, 125, 32}, holds{152, 20, 115, 32};
    void fixture(Input &i, unsigned n) override {
        Gesture::simulate(i, n);
        if (n > 56)
            i.touches = {{380, 220}, {500.f + 3 * (n - 56), 298}};
    }
    void update(const Input &i) override {
        if (clicked(i, repeats))
            filters ^= 1;
        if (clicked(i, holds))
            filters ^= 2;
        g.track(i);
        if (g.name.empty() || ((filters & 1) && !history.empty() && history.front() == g.name) ||
            ((filters & 2) && g.name == "Hold"))
            return;
        history.push_front(g.name);
        if (history.size() > 14)
            history.pop_back();
    }
    static float angle(Point v) { return std::atan2(-v.y, v.x) * 57.29578f; }
    void draw(Canvas &c) const override {
        button(c, repeats, "No repeats", filters & 1);
        button(c, holds, "No holds", filters & 2);
        int j = 0;
        for (auto &name : history)
            c.text({25, 78.f + 24 * j++}, name, 17);
        c.text({305, 27},
               std::format("Drag {:.1f} deg     Pinch {:.1f} deg", angle(g.vector), angle(g.axis)), 18);
        c.rect({280, 78, 490, 328}, pale, 9);
        g.draw(c);
        c.text({300, 354}, std::format("{}    x {:.0f}    y {:.0f}", g.name, g.p.x, g.p.y), 20);
    }
    void verify() override {
        Input i;
        i.touches = {{240, 100}, {240, 180}};
        step(i);
        i.touches[1].y += 20;
        step(i);
        require(history.front() == "Pinch out" && std::abs(angle(g.axis) + 90) < .1, "pinch geometry");
        i.touches[1].y -= 40;
        step(i);
        require(history.front() == "Pinch in", "pinch direction");
        filters = 2;
        i.touches.resize(1);
        i.dt = .5f;
        step(i);
        require(g.name == "Hold" && history.size() == 2, "hold filter");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_input_gestures_testbed", demo);
}
