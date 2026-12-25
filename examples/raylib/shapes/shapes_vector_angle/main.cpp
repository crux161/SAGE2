// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_vector_angle.c (914034f1880b).
// Copyright (c) 2023-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Point ref = center + Point{100, 80}, target{285, 126};
    bool line{};
    void update(const Input &i) override {
        target = i.mouse;
        if (i.pressed[SDL_SCANCODE_SPACE])
            line = !line;
        if (!line && i.buttons[3])
            ref = i.mouse;
    }
    float angle() const {
        auto a = ref - center, b = target - center;
        return line ? -degrees(b) : degrees({dot(a, b), cross(a, b)});
    }
    void draw(Canvas &c) const override {
        banner(c, line ? "Line angle    /    SPACE for two vectors"
                       : "Signed angle    /    Right drag reference    /    SPACE for line");
        float start = line ? 0 : degrees(ref - center);
        fill(c, sector(center, 0, 68, start, start + (line ? -angle() : angle()), 50), pale);
        auto a = line ? Point{795, 225} : ref;
        c.line(center, a, 3, blue);
        c.line(center, target, 3, red);
        c.circle(a, 6, blue);
        c.circle(target, 6, red);
        c.circle(center, 5, ink);
        c.text({400, 399}, std::format("{:.2f} degrees", angle()), 22, ink, true);
    }
    void verify() override {
        step(click({600, 225}, 3));
        step(click({400, 300}));
        require(angle() == 90, "positive cross");
        auto i = key(SDL_SCANCODE_SPACE);
        i.mouse = {400, 300};
        step(i);
        require(angle() == -90, "line sign");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_vector_angle", demo);
}
