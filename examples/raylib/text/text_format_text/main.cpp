// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/text/text_format_text.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    int score = 100020, best = 200450, lives = 5;
    float seconds{};
    void update(const Input &in) override { seconds = in.dt; }
    std::array<std::string, 4> lines() const {
        return {std::format("Score   {:08}", score), std::format("HiScore   {:08}", best),
                std::format("Lives   {:02}", lives),
                std::format("Frame time   {:.2f} ms", seconds * 1000)};
    }
    void draw(Canvas &c) const override {
        auto labels = lines();
        c.text({220, 98}, labels[0], 24, red);
        c.text({220, 140}, labels[1], 24, green);
        c.text({220, 195}, labels[2], 44, blue);
        c.text({220, 274}, labels[3], 22, ink);
    }
    void verify() override {
        step({});
        auto labels = lines();
        require(labels[0] == "Score   00100020" && labels[1] == "HiScore   00200450" &&
                    labels[2] == "Lives   05",
                "zero padding");
        require(labels[3] == "Frame time   16.67 ms", "milliseconds");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / text_format_text", demo);
}
