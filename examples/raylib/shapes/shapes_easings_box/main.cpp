// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_easings_box.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "easing.hpp"

using namespace sample;

struct Demo final : Example {
    int stage{}, ticks{};
    float y = -100, w = 100, h = 100, angle{}, opacity = 1;
    void update(const Input &i) override {
        if (i.pressed[SDL_SCANCODE_SPACE]) {
            stage = ticks = 0;
            y = -100;
            w = h = 100;
            angle = 0;
            opacity = 1;
            return;
        }
        if (stage == 5)
            return;
        constexpr int duration[]{120, 120, 240, 120, 160};
        float t = float(++ticks) / duration[stage];
        switch (stage) {
        case 0:
            y = -100 + 325 * motion::ease(motion::elasticOut, t);
            break;
        case 1: {
            float v = motion::bounce(t);
            h = 100 - 90 * v;
            w = 100 + 800 * v;
            break;
        }
        case 2:
            angle = 270 * motion::ease(motion::quadOut, t);
            break;
        case 3:
            h = 10 + 800 * motion::ease(motion::circOut, t);
            break;
        case 4:
            opacity = 1 - motion::ease(motion::sineOut, t);
            break;
        }
        if (ticks == duration[stage]) {
            ++stage;
            ticks = 0;
        }
    }
    void draw(Canvas &c) const override {
        Path box;
        for (auto p : std::array<Point, 4>{{{-w, -h}, {w, -h}, {w, h}, {-w, h}}})
            box.push_back(Point{400, y} + rotate(p * .5f, angle * rad));
        fill(c, box, blend(paper, ink, opacity));
        c.text({20, 408}, "Space   Reset the box animation", 18, gray);
    }
    void verify() override {
        for (int n = 0; n < 480; n++)
            step({});
        require(stage == 3 && h == 10 && w == 900 && angle == 270, "spin endpoint");
        for (int n = 0; n < 280; n++)
            step({});
        require(stage == 5 && opacity < .001f, "fade");
        step(key(SDL_SCANCODE_SPACE));
        require(!stage && h == 100, "reset");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_easings_box", demo);
}
