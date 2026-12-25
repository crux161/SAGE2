// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_input_multitouch.c (914034f1880b).
// Example contributed by Berni (@Berni8k) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2019-2025 Berni (@Berni8k) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

using namespace sample;

struct Demo final : Example {
    std::vector<Point> points;
    void update(const Input &i) override {
        points = i.touches;
        if (points.empty() && i.buttons[1])
            points.push_back(i.mouse);
        if (points.size() > 10)
            points.resize(10);
    }
    void fixture(Input &i, unsigned) override { i.touches = {{213, 240}, {360, 174}, {554, 291}}; }
    void draw(Canvas &c) const override {
        heading(
            c, "Multitouch",
            std::format("{} of 10 contacts     /     Hold left mouse to simulate one", points.size()));
        int j = 0;
        for (auto p : points) {
            c.circle(p, 34, blue);
            c.text({p.x, p.y - 14}, std::to_string(j++), 22, paper, true);
        }
    }
    void verify() override {
        Input i;
        i.touches.assign(12, center);
        step(i);
        require(points.size() == 10, "contact cap");
        step({});
        require(points.empty(), "released contacts");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_input_multitouch", demo);
}
