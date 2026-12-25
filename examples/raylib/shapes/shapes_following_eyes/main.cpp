// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_following_eyes.c (914034f1880b).
// Copyright (c) 2013-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    static constexpr Point eyes[]{{300, 225}, {500, 225}};
    Point iris[2]{eyes[0], eyes[1]};
    void update(const Input &in) override {
        for (int i = 0; i < 2; ++i) {
            Point delta = in.mouse - eyes[i];
            // The iris must remain entirely within the 80 px sclera.
            float distance = delta.length();
            iris[i] = distance > 56 ? eyes[i] + delta * (56 / distance) : in.mouse;
        }
    }
    void draw(Canvas &c) const override {
        for (int i = 0; i < 2; ++i) {
            c.circle(eyes[i], 80, pale);
            c.circle(iris[i], 24, i ? green : 0x9a5437);
            c.circle(iris[i], 10, ink);
        }
    }
    void verify() override {
        Input in;
        in.mouse = eyes[0];
        step(in);
        require(iris[0] == eyes[0] && iris[1] == Point{444, 225}, "center case");
        in.mouse = {0, 0};
        step(in);
        for (int i = 0; i < 2; ++i)
            require(std::abs((iris[i] - eyes[i]).length() - 56) < .001f, "radial limit");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_following_eyes", demo);
}
