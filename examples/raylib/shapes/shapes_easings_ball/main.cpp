// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_easings_ball.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "easing.hpp"

using namespace sample;

struct Demo final : Example {
    int stage{}, ticks{};
    float x = -100, r = 20, fade{};
    void update(const Input &i) override {
        if (stage == 3) {
            if (i.pressed[SDL_SCANCODE_RETURN]) {
                stage = ticks = 0;
                x = -100;
                r = 20;
                fade = 0;
            }
            return;
        }
        int duration = stage ? 200 : 120;
        float t = float(++ticks) / duration;
        if (stage == 0)
            x = -100 + 500 * motion::ease(motion::elasticOut, t);
        if (stage == 1)
            r = 20 + 500 * motion::ease(motion::elasticIn, t);
        if (stage == 2)
            fade = motion::ease(motion::cubicOut, t);
        if (ticks >= duration) {
            ++stage;
            ticks = 0;
        }
        if (i.pressed[SDL_SCANCODE_R])
            ticks = 0;
    }
    void draw(Canvas &c) const override {
        if (stage >= 2)
            c.rect({0, 0, 800, 450}, green);
        c.circle({x, 200}, std::max(0.f, r), blend(red, green, fade));
        if (stage == 3)
            c.text(center, "Enter   Play again", 22, paper, true);
        else
            c.text({20, 403}, "Elastic slide, expansion and fade     /     R   Restart current timer",
                   17, gray);
    }
    void verify() override {
        for (int n = 0; n < 120; n++)
            step({});
        require(x == 400 && stage == 1, "arrival");
        for (int n = 0; n < 400; n++)
            step({});
        require(r == 520 && fade == 1 && stage == 3, "fade end");
        step(key(SDL_SCANCODE_RETURN));
        require(!stage && r == 20, "replay");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_easings_ball", demo);
}
