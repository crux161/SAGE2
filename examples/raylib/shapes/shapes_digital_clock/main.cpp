// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_digital_clock.c (914034f1880b).
// Example contributed by Hamza RAHAL (@hmz-rhl) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Hamza RAHAL (@hmz-rhl) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    std::tm now = wallClock();
    bool digital = true;
    void update(const Input &i) override {
        now = wallClock();
        if (i.pressed[SDL_SCANCODE_SPACE])
            digital = !digital;
    }
    std::array<float, 3> angles() const {
        return {now.tm_hour % 12 * 30.f + now.tm_min * .5f - 90,
                now.tm_min * 6.f + now.tm_sec * .1f - 90, now.tm_sec * 6.f - 90};
    }
    static constexpr int masks[]{63, 6, 91, 79, 102, 109, 125, 7, 127, 111};
    void draw(Canvas &c) const override {
        banner(c, digital ? "Digital clock    /    SPACE for analog"
                          : "Analog clock    /    SPACE for digital");
        Point p{400, 245};
        if (!digital) {
            c.circle(p, 181, pale);
            for (int n = 0; n < 60; n++)
                c.line(p + polar(6 * n, n % 5 ? 152 : 144), p + polar(6 * n, 161), n % 5 ? 1 : 4, gray);
            auto a = angles();
            for (int n = 0; n < 3; n++)
                c.line(p, p + polar(a[n], 100 + 30 * n - 20 * (n == 2)), n == 2 ? 3 : 7,
                       n == 2 ? red : ink);
            c.circle(p, 7, ink);
            return;
        }
        int values[]{now.tm_hour, now.tm_min, now.tm_sec};
        Point ends[]{{0, 0}, {84, 0}, {84, 90}, {84, 180}, {0, 180}, {0, 90}, {0, 0}, {84, 90}};
        for (int n = 0; n < 6; n++) {
            Point base{45.f + 112 * n + 33 * (n / 2), 128};
            int mask = masks[(values[n / 2] / (n % 2 ? 1 : 10)) % 10];
            for (int b = 0; b < 7; b++) {
                auto a = base + ends[b == 6 ? 5 : b], z = base + ends[b + 1], u = unit(z - a),
                     v = Point{-u.y, u.x} * 9;
                fill(c,
                     Path{a + u * 2, a + u * 11 + v, z - u * 11 + v, z - u * 2, z - u * 11 - v,
                          a + u * 11 - v},
                     mask & (1 << b) ? red : pale);
            }
        }
        for (float x : {262.f, 519.f})
            for (float y : {173.f, 263.f})
                c.circle({x, y}, 9, now.tm_sec % 2 ? red : pale);
        c.text({400, 360}, std::format("{:02}:{:02}:{:02}", now.tm_hour, now.tm_min, now.tm_sec), 31,
               ink, true);
    }
    void verify() override {
        step(key(SDL_SCANCODE_SPACE));
        now.tm_hour = 15;
        now.tm_min = 30;
        now.tm_sec = 50;
        require(!digital && angles() == std::array<float, 3>{15, 95, 210}, "hand offsets");
        require(masks[8] == 127 && masks[1] == 6, "segments");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_digital_clock", demo);
}
