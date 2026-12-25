// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_input_gestures.c (914034f1880b).
// Copyright (c) 2016-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "gestures.hpp"

using namespace sample;

struct Demo final : Example {
    Gesture g;
    std::deque<std::string> logbook;
    std::string prior;
    Rect area{220, 10, 570, 430};
    void fixture(Input &i, unsigned n) override { Gesture::simulate(i, n); }
    void update(const Input &i) override {
        g.track(i);
        if (area.contains(g.p) && !g.name.empty() && g.name != prior) {
            if (logbook.size() == 20)
                logbook.clear();
            logbook.push_back(g.name);
        }
        prior = g.name;
    }
    void draw(Canvas &c) const override {
        c.rect(area, pale, 8);
        c.text({240, 388}, "Tap, hold, drag, swipe or pinch", 18, gray);
        c.text({18, 12}, "Gestures", 20);
        int j = 0;
        for (auto &item : logbook)
            c.text({18, 36.f + 20 * j++}, item, 16, item == logbook.back() ? blue : ink);
        g.draw(c);
    }
    void verify() override {
        Input i;
        i.buttons.set(1);
        step(i);
        step({});
        step(i);
        step({});
        require(logbook.back() == "Double tap", "double tap");
        i.mouse = {280, 230};
        step(i);
        i.mouse.x += 90;
        step(i);
        step({});
        require(logbook.back() == "Swipe right", "fast release");
        i.mouse = {60, 60};
        step(i);
        step({});
        require(logbook.back() == "Swipe right", "outside test area");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_input_gestures", demo);
}
