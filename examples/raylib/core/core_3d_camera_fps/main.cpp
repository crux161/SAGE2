// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_3d_camera_fps.c (914034f1880b).
// Example contributed by Agnis Aldiņš (@nezvers) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Agnis Aldiņš (@nezvers)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "camera.hpp"

using namespace sample;

struct Demo final : Example {
    Camera camera{{0, 1.5, 5}, {0, 1.5, 0}, 60};
    Vec pos{0, 0, 5}, velocity{}, wish{};
    float head = 1, timer{}, walk{}, lean{};
    bool grounded = true;
    Demo() { controls.hideCursor = controls.relative = true; }
    void update(const Input &i) override {
        float dt = std::min(i.dt, .05f);
        camera.look(i);
        auto axes = direction(i);
        bool crouch = i.held[SDL_SCANCODE_LCTRL];
        if (!grounded)
            velocity.y -= 32 * dt;
        if (grounded && i.pressed[SDL_SCANCODE_SPACE]) {
            velocity.y = 12;
            grounded = false;
        }
        auto desired = (camera.right() * axes.x - camera.flat() * axes.y).unit();
        wish = wish + (desired - wish) * (15 * dt);
        auto horizontal = Vec{velocity.x, 0, velocity.z} * (grounded ? .86f : .98f);
        if (horizontal.len() < .2f)
            horizontal = {};
        float accel = std::clamp((crouch ? 5.f : 20.f) - horizontal.dot(wish), 0.f, 150 * dt);
        velocity = horizontal + wish * accel + Vec{0, velocity.y, 0};
        pos = pos + velocity * dt;
        if (pos.y <= 0) {
            grounded = true;
            pos.y = velocity.y = 0;
        }
        bool walking = grounded && axes.length() > 0;
        head = std::lerp(head, crouch ? 0.f : 1.f, 20 * dt);
        if (walking)
            timer += dt * 3;
        walk = std::lerp(walk, walking ? 1.f : 0.f, 10 * dt);
        camera.fov = std::lerp(camera.fov, walking ? 55.f : 60.f, 5 * dt);
        lean = std::lerp(lean, axes.x * .02f, 10 * dt);
        camera.eye = pos + Vec{0, .5f + head + .15f * walk * std::cos(6.283185f * timer), 0} +
                     camera.right() * (lean + .1f * walk * std::sin(3.14159f * timer));
    }
    void draw(Canvas &c) const override {
        std::vector<Box> level;
        for (float x : {-5.f, 5.f})
            for (int n = -3; n <= 3; n++)
                level.push_back({{x, 1.5f, n * 5.f}, {1, 1.5f, 1}, x < 0 ? blue : green});
        scene(camera, level, 25).show(c);
        caption(c, std::format("WASD   Run     Ctrl   Crouch     Space   Jump      Speed {:.2f}      {}",
                               velocity.len(), grounded ? "Ground" : "Air"));
        c.circle(center, 3, ink);
    }
    void verify() override {
        step(key(SDL_SCANCODE_SPACE));
        require(!grounded && velocity.y == 12, "launch");
        step(key(SDL_SCANCODE_SPACE));
        require(velocity.y < 12, "air jump blocked");
        for (int j = 0; j < 72; ++j)
            step({});
        require(grounded && pos.y == 0, "landing");
        Input i = key(SDL_SCANCODE_W);
        i.held.set(SDL_SCANCODE_LCTRL);
        for (int j = 0; j < 80; j++)
            step(i);
        require(head < .01f && velocity.len() <= 5.01f && pos.z < 5, "crouch speed");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_3d_camera_fps", demo);
}
