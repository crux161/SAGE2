// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_logo_raylib.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    static constexpr Rect border{272, 97, 256, 256};
    void draw(Canvas &c) const override {
        c.rect(border, 0);
        c.rect({288, 113, 224, 224}, paper);
        c.text({356, 273}, "raylib", 50, 0);
        c.text({400, 373}, "Drawn with shapes and text", 15, gray, true);
    }
    void verify() override {
        require(border.x + border.w / 2 == center.x && border.y + border.h / 2 == center.y &&
                    border.w - 32 == 224,
                "centered mark");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_logo_raylib", demo);
}
