// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_window_web.c (914034f1880b).
// Copyright (c) 2015-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

using namespace sample;

// The SAGE2 host owns the native event loop. Keep the update and draw callback
// independent of the loop, as in the original browser entry point.
struct Demo final : Example {
    unsigned ticks{};
    void update(const Input &) override { ++ticks; }
    void draw(Canvas &c) const override {
        c.text({400, 182}, "Welcome to the SAGE2 frame callback!", 27, blue, true);
        c.text({400, 236}, std::format("Native host     /     Frame {}", ticks), 18, gray, true);
    }
    void verify() override {
        step({});
        step({});
        require(ticks == 2 && !controls.quit, "one tick per callback");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_window_web", demo);
}
