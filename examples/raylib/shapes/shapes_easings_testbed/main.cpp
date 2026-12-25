// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_easings_testbed.c (914034f1880b).
// Example contributed by Juan Miguel López (@flashback-fx) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2019-2025 Juan Miguel López (@flashback-fx) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "easing.hpp"

using namespace sample;

struct Demo final : Example {
    int x = motion::stationary, y = x, t{}, duration = 300;
    bool paused = true, bounded = true;
    Point p{100, 100};
    void update(const Input &i) override {
        auto k = i.pressed;
        int dx = k[SDL_SCANCODE_RIGHT] - k[SDL_SCANCODE_LEFT],
            dy = k[SDL_SCANCODE_DOWN] - k[SDL_SCANCODE_UP];
        int change = 20 * (k[SDL_SCANCODE_W] - k[SDL_SCANCODE_Q]) +
                     2 * (i.held[SDL_SCANCODE_S] - i.held[SDL_SCANCODE_A]);
        constexpr int count = motion::stationary + 1;
        x = (x + dx + count) % count;
        y = (y + dy + count) % count;
        duration = std::clamp(duration + change, 1, 10000);
        if (k[SDL_SCANCODE_T])
            bounded = !bounded;
        if (dx || dy || change || k[SDL_SCANCODE_T] || k[SDL_SCANCODE_SPACE] ||
            (k[SDL_SCANCODE_RETURN] && bounded && t >= duration)) {
            paused = true;
            t = 0;
            p = {100, 100};
        }
        if (k[SDL_SCANCODE_RETURN])
            paused = !paused;
        if (!paused && (!bounded || t < duration)) {
            float u = float(t++) / duration;
            p = {100 + 530 * motion::ease(x, u), 100 + 230 * motion::ease(y, u)};
        }
    }
    void fixture(Input &i, unsigned n) override {
        if (!n) {
            x = motion::sineOut;
            y = motion::elasticOut;
            i = key(SDL_SCANCODE_RETURN);
        }
    }
    void draw(Canvas &c) const override {
        banner(c, std::format("X   {}       Y   {}       t   {} / {}       {}", motion::names[x],
                              motion::names[y], t, duration, bounded ? "Bounded" : "Unbounded"));
        c.outline({100, 100, 530, 230}, pale);
        c.circle(p, 16, red);
        c.text({24, 372}, "Arrows   X / Y curves      Q / W   Duration      A / S   Fine adjustment",
               18);
        c.text({24, 405}, "Enter   Play or pause      Space   Reset      T   Toggle time limit", 17,
               gray);
    }
    void verify() override {
        for (int n = 0; n < motion::stationary; n++)
            require(motion::ease(n, 0) == 0 && motion::ease(n, 1) == 1 &&
                        std::isfinite(motion::ease(n, .37f)),
                    "curve bounds");
        step(key(SDL_SCANCODE_RIGHT));
        step(key(SDL_SCANCODE_RETURN));
        step({});
        require(x == 0 && p.x > 100 && p.y == 100, "independent axes");
        step(key(SDL_SCANCODE_Q));
        require(duration == 280 && paused && !t, "duration restart");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_easings_testbed", demo);
}
