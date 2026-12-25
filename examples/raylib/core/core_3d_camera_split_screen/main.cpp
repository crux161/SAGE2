// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_3d_camera_split_screen.c (914034f1880b).
// Example contributed by Jeffery Myers (@JeffM2501) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2021-2025 Jeffery Myers (@JeffM2501)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "camera.hpp"

using namespace sample;

struct Demo final : Example {
    Camera a{{0, 1, -3}, {0, 1, 0}}, b{{-3, 3, 0}, {0, 3, 0}};
    std::vector<Box> grove;
    Demo() {
        for (int x = -5; x <= 5; x++)
            for (int z = -5; z <= 5; z++) {
                grove.push_back({{4.f * x, 1.5f, 4.f * z}, {.5f, .5f, .5f}, green});
                grove.push_back({{4.f * x, .5f, 4.f * z}, {.125f, .5f, .125f}, 0x845133});
            }
    }
    void update(const Input &i) override {
        a.eye.z -= 10 * i.dt * direction(i).y;
        b.eye.x -= 10 * i.dt * direction(i, true).y;
    }
    void draw(Canvas &c) const override {
        auto items = grove;
        items.push_back({b.eye, {.5f, .5f, .5f}, blue});
        scene(a, items, 25, 160).show(c, {0, 0, 400, 450});
        items.back() = {a.eye, {.5f, .5f, .5f}, red};
        scene(b, items, 25, 160).show(c, {400, 0, 400, 450});
        c.line({400, 0}, {400, 450}, 4, ink);
        caption(c, "Player one    /    W and S");
        c.text({421, 12}, "Player two    /    Up and Down", 18, paper);
    }
    void verify() override {
        Input i = key(SDL_SCANCODE_W);
        i.dt = .1f;
        step(i);
        require(a.eye.z == -2 && b.eye.x == -3, "first view");
        i = key(SDL_SCANCODE_DOWN);
        i.dt = .2f;
        step(i);
        require(a.eye.z == -2 && b.eye.x == -5 && grove.size() == 242, "independent view");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_3d_camera_split_screen", demo);
}
