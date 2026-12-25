// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_3d_camera_mode.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "camera.hpp"

using namespace sample;

struct Demo final : Example {
    Camera camera{{0, 10, 10}};
    void draw(Canvas &c) const override {
        cube(c, camera);
        caption(c, "Perspective camera    /    45 degrees    /    10 x 10 grid");
    }
    void verify() override {
        Lens lens(camera);
        require((lens.project({}) - center).length() < .01f, "look target");
        require(lens.project({1, 0, 0}).x > 400 && lens.project({0, 1, 0}).y < 225, "basis");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_3d_camera_mode", demo);
}
