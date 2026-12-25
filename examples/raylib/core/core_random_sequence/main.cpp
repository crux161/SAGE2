// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_random_sequence.c (914034f1880b).
// Example contributed by Dalton Overmyer (@REDl3east) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2023-2025 Dalton Overmyer (@REDl3east)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include <random>

using namespace sample;

struct Demo final : Example {
    std::mt19937 rng{std::random_device{}()};
    struct Bar {
        int rank;
        Color color;
    };
    std::vector<Bar> bars;
    Demo() { reset(20); }
    void reset(int n) {
        bars.clear();
        for (int j = 0; j < n; j++)
            bars.push_back({j, Color(rng() & 0xffffff)});
        std::shuffle(bars.begin(), bars.end(), rng);
    }
    void update(const Input &i) override {
        if (i.pressed[SDL_SCANCODE_SPACE])
            std::shuffle(bars.begin(), bars.end(), rng);
        if (i.pressed[SDL_SCANCODE_UP] && bars.size() < 800)
            reset(int(bars.size()) + 1);
        if (i.pressed[SDL_SCANCODE_DOWN] && bars.size() >= 4)
            reset(int(bars.size()) - 1);
    }
    void draw(Canvas &c) const override {
        float w = 800.f / bars.size();
        int n = 0;
        for (auto b : bars) {
            float h = 337.f * b.rank / (bars.size() - 1);
            if (h)
                c.rect({n * w, 337 - h, w, h}, b.color);
            ++n;
        }
        c.text({24, 366}, std::format("{} unique values", bars.size()), 24);
        c.text({24, 403}, "Space   Shuffle colors and heights together      Up / Down   Change count",
               17, gray);
    }
    void verify() override {
        auto original = bars;
        step(key(SDL_SCANCODE_SPACE));
        std::bitset<20> seen;
        for (auto b : bars) {
            seen.set(b.rank);
            require(std::ranges::any_of(original,
                                        [&](Bar a) { return a.rank == b.rank && a.color == b.color; }),
                    "rank lost color");
        }
        require(seen.all(), "permutation");
        for (int i = 0; i < 22; i++)
            step(key(SDL_SCANCODE_DOWN));
        require(bars.size() == 3, "minimum");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_random_sequence", demo);
}
