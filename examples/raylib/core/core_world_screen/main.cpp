// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_world_screen.c (914034f1880b).
// Copyright (c) 2015-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "camera.hpp"

using namespace sample;

struct Demo final : Example {
    Camera camera;
    Vec target{};
    float distance = camera.eye.len();
    Demo() { controls.hideCursor = controls.relative = true; }
    void update(const Input &i) override {
        camera.look(i);
        auto d = direction(i);
        target = target + (camera.right() * d.x - camera.flat() * d.y) * (i.dt * 6);
        distance = std::clamp(distance - i.wheel, 2.f, 60.f);
        camera.eye = target - camera.forward() * distance;
    }
    Point label() const { return Lens(camera).project({0, 2.5f, 0}); }
    void draw(Canvas &c) const override {
        cube(c, camera);
        auto p = label();
        if ((Vec{0, 2.5f, 0} - camera.eye).dot(camera.forward()) > 0)
            c.text({p.x, p.y - 24}, "Enemy", 20, red, true);
        caption(c, std::format("World to screen    /    ({:.0f}, {:.0f})      WASD   Move     Mouse   "
                               "Orbit     Wheel   Zoom",
                               p.x, p.y));
    }
    void verify() override {
        auto p = label();
        require(p.y < center.y && std::abs(p.x - center.x) < .01f, "above cube");
        step(key(SDL_SCANCODE_D));
        require(label().x < p.x, "view shift");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_world_screen", demo);
}
