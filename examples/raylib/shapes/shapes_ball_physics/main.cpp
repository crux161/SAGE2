// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_ball_physics.c (914034f1880b).
// Example contributed by David Buzatto (@davidbuzatto) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 David Buzatto (@davidbuzatto)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    struct Ball {
        Point p, v;
        float r;
        Color color;
    };
    std::vector<Ball> balls{{center, {200, 200}, 40, red}};
    int held = -1;
    Point offset{}, lastWindow{};
    bool initialized{};
    float gravity = 100;
    std::mt19937 rng{71};
    void fixture(Input &i, unsigned n) override {
        if (n % 7 == 0)
            i = click({100.f + float(n * 9), 104.f}, 3);
    }
    void update(const Input &i) override {
        if (i.clicked[1])
            for (int j = int(balls.size()) - 1; j >= 0; j--) {
                auto diff = i.mouse - balls[j].p;
                if (diff.length() <= balls[j].r) {
                    held = j;
                    offset = diff;
                    break;
                }
            }
        if (!i.buttons[1])
            held = -1;
        auto random = [&](int range) {
            return float(std::uniform_int_distribution<>(-range, range)(rng));
        };
        if ((i.clicked[3] || (i.held[SDL_SCANCODE_LCTRL] && i.buttons[3])) && balls.size() < 5000)
            balls.push_back(
                {i.mouse, {random(300), random(300)}, 35 + random(15), hsv(random(180), .7f, .88f)});
        gravity += i.wheel * 5;
        Point shift{};
        if (native) {
            int x{}, y{};
            SDL_GetWindowPosition(native, &x, &y);
            Point pos{float(x), float(y)};
            if (initialized)
                shift = lastWindow - pos;
            initialized = true;
            lastWindow = pos;
        }
        for (size_t j = 0; j < balls.size(); j++) {
            auto &b = balls[j];
            if (int(j) == held) {
                auto dest = i.mouse - offset;
                b.v = (dest - b.p) * (1 / std::max(.001f, i.dt));
                b.p = dest;
                continue;
            }
            if (shift.length() > 5)
                b.v = b.v + shift * 10;
            if (i.clicked[2])
                b.v = {random(2000), random(2000)};
            b.p = b.p + b.v * i.dt;
            auto reflect = [&](float &p, float &v, float limit) {
                if (p <= b.r || p >= limit - b.r) {
                    p = std::clamp(p, b.r, limit - b.r);
                    v *= -.9f;
                }
            };
            reflect(b.p.x, b.v.x, 800);
            reflect(b.p.y, b.v.y, 450);
            b.v = b.v * .99f;
            b.v.y += gravity;
        }
    }
    void draw(Canvas &c) const override {
        for (auto &b : balls) {
            c.circle(b.p, b.r, ink);
            c.circle(b.p, b.r - 1.5f, b.color);
        }
        banner(c, std::format("Left   Throw     Right + Ctrl   Spawn     Middle   Shake     Wheel   "
                              "Gravity {:.0f}       {} balls",
                              gravity, balls.size()));
    }
    void verify() override {
        auto i = click(center);
        step(i);
        i.clicked.reset();
        i.mouse.x += 10;
        step(i);
        require(held == 0 && std::abs(balls[0].v.x - 600) < .1, "throw velocity");
        step(click({90, 90}, 3));
        require(held < 0 && balls.size() == 2, "release and spawn");
        balls[0].p = {760, 210};
        step({});
        require(balls[0].v.x < 0 && balls[0].p.x == 760, "wall reflection");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_ball_physics", demo);
}
