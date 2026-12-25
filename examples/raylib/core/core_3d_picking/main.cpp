// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_3d_picking.c (914034f1880b).
// Copyright (c) 2015-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "camera.hpp"

using namespace sample;

struct Demo final : Example {
    Camera camera;
    Box box{{0, 1, 0}, {1, 1, 1}, gray};
    bool selected{};
    Ray ray{};
    float distance{};
    void update(const Input &i) override {
        if (i.clicked[3])
            controls.hideCursor = controls.relative = !controls.relative;
        if (controls.relative)
            camera.fly(i);
        if (i.clicked[1]) {
            if (selected) {
                selected = false;
                return;
            }
            ray = Lens(camera).ray(controls.relative ? center : i.mouse);
            int face{};
            distance = box.hit(ray, face);
            selected = distance > 0;
        }
    }
    void fixture(Input &i, unsigned n) override {
        if (n == 2) {
            i.clicked.set(1);
            i.mouse = Lens(camera).project(box.center);
        }
    }
    void draw(Canvas &c) const override {
        Box b = box;
        b.color = selected ? red : gray;
        scene(camera, {&b, 1}).show(c);
        if (selected) {
            Lens lens(camera);
            auto p = ray.start + ray.dir * distance;
            if ((p - camera.eye).dot(lens.z) > 0)
                c.circle(lens.project(p), 5, gold);
            if ((ray.start - camera.eye).dot(lens.z) > .1f && (p - camera.eye).dot(lens.z) > .1f)
                c.line(lens.project(ray.start), lens.project(p), 2, red);
        }
        if (controls.relative)
            c.circle(center, 3, ink);
        caption(c, selected ? "Box selected    /    Click to clear"
                            : "Left click   Pick box       Right click   Toggle free camera");
    }
    void verify() override {
        Input i;
        fixture(i, 2);
        step(i);
        require(selected && distance > 0, "center hit");
        step(i);
        require(!selected, "clear");
        i.mouse = {10, 20};
        step(i);
        require(!selected, "miss");
        int face{};
        require(box.hit({{0, 1, 8}, {0, 0, -1}}, face) == 7 && face == 2, "parallel slabs");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_3d_picking", demo);
}
