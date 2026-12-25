// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_basic_window.c (914034f1880b).
// Copyright (c) 2013-2026 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    void draw(Canvas &c) const override {
        c.text({400, 198}, "Congrats! You created your first window!", 26, gray, true);
    }
    void verify() override {
        step({});
        require(!controls.quit, "window must stay open");
        Input in;
        in.close = true;
        step(in);
        require(controls.quit, "close request ignored");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_basic_window", demo);
}
