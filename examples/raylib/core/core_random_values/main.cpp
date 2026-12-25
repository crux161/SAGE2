// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_random_values.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

#include <random>

using namespace sample;

struct Demo final : Example {
    std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<int> pick{-8, 5};
    int value = pick(rng), ticks{};
    void update(const Input &) override {
        if (++ticks == 120) {
            value = pick(rng);
            ticks = 0;
        }
    }
    void draw(Canvas &c) const override {
        c.text({400, 105}, "A new integer from -8 to 5 every two seconds", 22, gray, true);
        c.text({400, 154}, std::to_string(value), 96, red, true);
        c.rect({280, 306, 240, 4}, pale);
        if (ticks)
            c.rect({280, 306, 2.f * ticks, 4}, red);
    }
    void verify() override {
        rng.seed(4);
        auto copy = rng;
        const int initial = value;
        for (int i = 0; i < 119; ++i)
            step({});
        require(rng == copy && value == initial, "early draw");
        step({});
        require(ticks == 0 && rng != copy && value >= -8 && value <= 5, "draw boundary");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_random_values", demo);
}
