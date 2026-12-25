// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_mouse_trail.c (914034f1880b).
// Example contributed by Balamurugan R (@Bala050814) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Balamurugan R (@Bala050814)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    std::deque<Point> tail;
    void fixture(Input &i, unsigned n) override {
        i.mouse = {400.f + (float(n) - 60) * 17, 225 + 100 * std::sin(n * .24f)};
    }
    void update(const Input &i) override {
        tail.push_front(i.mouse);
        if (tail.size() > 30)
            tail.pop_back();
    }
    void draw(Canvas &c) const override {
        c.rect({0, 0, 800, 450}, ink);
        for (size_t n = tail.size(); n > 0; n--) {
            float fraction = (31 - n) / 30.f;
            c.circle(tail[n - 1], 15 * fraction, blend(ink, 0x66bfff, .5f + .5f * fraction));
        }
        if (!tail.empty())
            c.circle(tail.front(), 15, paper);
        c.text({20, 407}, "Move the pointer to leave a trail", 18, paper);
    }
    void verify() override {
        for (int j = 0; j < 40; j++) {
            Input i;
            i.mouse = {float(j), 0};
            step(i);
        }
        require(tail.size() == 30 && tail.front().x == 39 && tail.back().x == 10,
                "newest thirty samples");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_mouse_trail", demo);
}
