// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_rlgl_triangle.c (914034f1880b).
// Example contributed by Robin (@RobinsAviary) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Robin (@RobinsAviary)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    static constexpr std::array<Point, 3> home{{{400, 150}, {300, 300}, {500, 300}}};
    std::array<Point, 3> v = home;
    int drag = -1;
    bool lines{}, cull = true;
    Point offset{};
    float area() const { return cross(v[1] - v[0], v[2] - v[0]); }
    Color sampleAt(Point p) const {
        float a = area();
        if (!a || (cull && a > 0))
            return paper;
        float g = cross(p - v[0], v[2] - v[0]) / a, b = cross(v[1] - v[0], p - v[0]) / a, r = 1 - g - b;
        return std::min({r, g, b}) < 0 ? paper : rgb(r * 255, g * 255, b * 255);
    }
    void update(const Input &i) override {
        if (i.pressed[SDL_SCANCODE_SPACE])
            lines = !lines;
        if (i.pressed[SDL_SCANCODE_LEFT])
            cull = true;
        if (i.pressed[SDL_SCANCODE_RIGHT])
            cull = false;
        if (i.clicked[1])
            for (int j = 0; j < 3; j++)
                if ((i.mouse - v[j]).length() <= 10) {
                    drag = j;
                    offset = v[j] - i.mouse;
                }
        if (!i.buttons[1])
            drag = -1;
        if (drag >= 0)
            v[drag] = i.mouse + offset;
        if (i.pressed[SDL_SCANCODE_R]) {
            v = home;
            drag = -1;
        }
    }
    void draw(Canvas &c) const override {
        Color colors[]{0xff0000, 0x00ff00, 0x0000ff};
        if (lines) {
            for (int j = 0; j < 3; j++)
                for (int n = 0; n < 100; n++) {
                    auto a = v[j], b = v[(j + 1) % 3];
                    c.line(mix(a, b, n * .01f), mix(a, b, (n + 1) * .01f), 3,
                           blend(colors[j], colors[(j + 1) % 3], n * .01f));
                }
        } else {
            Raster img;
            img.fill([&](Point p) { return sampleAt(p * 2.5f); });
            img.show(c);
        }
        for (int j = 0; j < 3; j++) {
            c.circle(v[j], 10, ink);
            c.circle(v[j], 7, colors[j]);
        }
        banner(c, "Drag vertices    /    SPACE wireframe    /    Left or Right culling    /    R reset");
        c.text({400, 406},
               std::format("Culling {}    -    {}", cull ? "on" : "off",
                           area() < 0   ? "front"
                           : area() > 0 ? "back"
                                        : "degenerate"),
               17, gray, true);
    }
    void verify() override {
        require(sampleAt({400, 250}) == 0x555555, "barycentric center");
        step(click(v[0]));
        Input i;
        i.buttons.set(1);
        i.mouse = {400, 400};
        step(i);
        require(area() > 0 && sampleAt({400, 350}) == paper, "cull backface");
        step(key(SDL_SCANCODE_RIGHT));
        require(sampleAt({400, 350}) != paper, "two sided");
        step(key(SDL_SCANCODE_R));
        require(v == home, "reset");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_rlgl_triangle", demo);
}
