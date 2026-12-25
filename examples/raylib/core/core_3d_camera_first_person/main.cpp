// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_3d_camera_first_person.c (914034f1880b).
// Copyright (c) 2015-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "camera.hpp"
#include <random>

using namespace sample;

struct Demo final : Example {
    Camera camera{{0, 2, 4}, {0, 2, 0}, 60};
    Vec anchor{};
    int mode = 1;
    float distance = 5;
    std::vector<Box> room;
    Demo() {
        controls.relative = controls.hideCursor = true;
        room = {{{-16, 2.5f, 0}, {.5f, 2.5f, 16}, blue},
                {{16, 2.5f, 0}, {.5f, 2.5f, 16}, green},
                {{0, 2.5f, 16}, {16, 2.5f, .5f}, gold}};
        std::mt19937 random{42};
        for (int n = 0; n < 20; n++) {
            float h = (1 + random() % 12) * .5f;
            float x = float(random() % 31) - 15, z = float(random() % 31) - 15;
            // Leave the approach to the central court open.
            if (std::abs(x) < 4 && z > -6 && z < 6)
                x += x < 0 ? -5 : 5;
            Color tint = Color(((200 + random() % 41) << 16) | ((70 + random() % 100) << 8) | 85);
            room.push_back({{x, h, z}, {1, h, 1}, tint});
        }
    }
    void update(const Input &i) override {
        for (int j = 0; j < 4; j++)
            if (i.pressed[SDL_SCANCODE_1 + j]) {
                mode = j;
                anchor = camera.eye + camera.forward() * distance;
            }
        if (i.pressed[SDL_SCANCODE_P]) {
            camera.ortho = camera.ortho ? 0 : 20;
            if (camera.ortho) {
                anchor = {};
                camera.eye = {10, 10, 10};
                camera.aim({});
                distance = camera.eye.len();
            }
        }
        if (mode < 2)
            camera.fly(i, mode == 1);
        else {
            if (mode == 3)
                camera.yaw += .5f * i.dt;
            else {
                camera.look(i);
                auto d = direction(i);
                anchor = anchor + (camera.right() * d.x - camera.flat() * d.y) * (6 * i.dt);
            }
            distance = std::clamp(distance - i.wheel, 1.f, 30.f);
            camera.eye = anchor - camera.forward() * distance;
        }
    }
    void draw(Canvas &c) const override {
        auto boxes = room;
        if (mode == 2)
            boxes.push_back({anchor, {.25f, .25f, .25f}, red});
        scene(camera, boxes, 16).show(c);
        constexpr const char *modes[]{"Free", "First person", "Third person", "Orbit"};
        caption(c, std::format("{}   /   {}     1-4   View     P   Projection     WASD   Move",
                               modes[mode], camera.ortho ? "Orthographic" : "Perspective"));
    }
    void verify() override {
        step(key(SDL_SCANCODE_4));
        auto eye = camera.eye;
        step({});
        require((camera.eye - eye).len() > 0 && std::abs((camera.eye - anchor).len() - distance) < .001f,
                "orbital radius");
        step(key(SDL_SCANCODE_P));
        Lens l(camera);
        require((l.ray({}).dir - l.ray(center).dir).len() == 0, "parallel rays");
        step(key(SDL_SCANCODE_2));
        auto y = camera.eye.y;
        step(key(SDL_SCANCODE_W));
        require(camera.eye.y == y, "walk plane");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_3d_camera_first_person", demo);
}
