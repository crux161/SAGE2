// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_penrose_tile.c (914034f1880b).
// Example contributed by David Buzatto (@davidbuzatto) and reviewed by Ramon Santamaria (@raysan5)
// Based on: https://processing.org/examples/penrosetile.html
// Copyright (c) 2025 David Buzatto (@davidbuzatto)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    int generation = 1;
    std::string production;
    size_t steps{};
    void rebuild() {
        constexpr std::string_view rules[]{"YF++ZF4-XF[-YF4-WF]++", "+YF--ZF[3-WF--XF]+",
                                           "-WF++XF[+++YF++ZF]-", "--YF++++WF[+ZF++++XF]--XF"};
        production = "[X]++[X]++[X]++[X]++[X]";
        steps = 0;
        for (int n = 0; n < generation; n++) {
            std::string next;
            for (char ch : production) {
                if (ch >= 'W' && ch <= 'Z')
                    next += rules[ch - 'W'];
                else if (ch != 'F')
                    next += ch;
            }
            production.swap(next);
        }
    }
    Demo() { rebuild(); }
    void update(const Input &i) override {
        int next =
            std::clamp(generation + i.pressed[SDL_SCANCODE_UP] - i.pressed[SDL_SCANCODE_DOWN], 0, 4);
        if (next != generation) {
            generation = next;
            rebuild();
        }
        steps = std::min(steps + 12, production.size());
    }
    void fixture(Input &i, unsigned n) override {
        if (n < 2)
            i = key(SDL_SCANCODE_UP);
    }
    void draw(Canvas &c) const override {
        struct Turtle {
            Point p = center;
            float angle = -90;
        };
        std::vector<Turtle> stack;
        Turtle t;
        int repeat = 1;
        float len = 115.f * generation / (1 << generation);
        for (char ch : std::string_view(production).substr(0, steps)) {
            if (ch == '[')
                stack.push_back(t);
            else if (ch == ']') {
                t = stack.back();
                stack.pop_back();
            } else if (ch >= '0' && ch <= '9')
                repeat = ch - '0';
            else if (ch == '+' || ch == '-') {
                t.angle += (ch == '+' ? 36 : -36) * repeat;
                repeat = 1;
            } else if (ch == 'F') {
                Point end = t.p + polar(t.angle, len * repeat);
                c.line(t.p, end, 2, ink, .28);
                t.p = end;
                repeat = 1;
            }
        }
        c.text({12, 12}, "Penrose L-system", 19, ink);
        c.text({12, 38}, std::format("Up / Down    Generation {}", generation), 16, gray);
    }
    void verify() override {
        require(std::count(production.begin(), production.end(), 'F') == 20, "first expansion");
        for (int j = 0; j < 6; j++)
            step(key(SDL_SCANCODE_UP));
        int level = 0;
        for (char ch : production) {
            level += (ch == '[') - (ch == ']');
            require(level >= 0, "balanced pops");
        }
        require(!level && generation == 4 && steps == 48, "full grammar");
        steps = production.size();
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_penrose_tile", demo);
}
