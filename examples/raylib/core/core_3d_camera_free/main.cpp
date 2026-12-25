// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_3d_camera_free.c (914034f1880b).
// Copyright (c) 2015-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "camera.hpp"

using namespace sample;

struct Demo final : Example {
    Camera camera;
    Demo() { controls.hideCursor = controls.relative = true; }
    void update(const Input &i) override {
        camera.fly(i);
        if (i.pressed[SDL_SCANCODE_Z])
            camera.aim({});
    }
    void draw(Canvas &c) const override {
        cube(c, camera);
        caption(c, "WASD   Fly     Mouse   Look     Wheel   Dolly     Space / Ctrl   Rise / fall     Z  "
                   " Aim at origin");
    }
    void verify() override {
        auto old = camera.eye;
        Input i = key(SDL_SCANCODE_D);
        i.delta = {10, 30};
        step(i);
        require((old - camera.eye).len() > .09f, "strafe");
        step(key(SDL_SCANCODE_Z));
        require((Lens(camera).project({}) - center).length() < .01f, "recenter");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_3d_camera_free", demo);
}
