// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_ellipse_collision.c (914034f1880b).
// Example contributed by Ziya (@Monjaris)
// Copyright (c) 2025 Ziya (@Monjaris)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Point p[2]{{200, 225}, {600, 225}}, mouse{};
    static constexpr Point radii[2]{{120, 70}, {90, 140}};
    int controlled{};
    float normalized(int n, Point d) const { return std::hypot(d.x / radii[n].x, d.y / radii[n].y); }
    bool hit() const {
        auto delta = p[1] - p[0];
        if (!delta.length())
            return true;
        Point axis = unit(delta);
        return delta.length() <= 1 / normalized(0, axis) + 1 / normalized(1, axis);
    }
    void update(const Input &i) override {
        if (i.pressed[SDL_SCANCODE_A])
            controlled = 0;
        if (i.pressed[SDL_SCANCODE_B])
            controlled = 1;
        p[controlled] = mouse = i.mouse;
    }
    void draw(Canvas &c) const override {
        for (int j = 0; j < 2; j++) {
            auto path = polygon({}, 1, 128);
            for (auto &q : path)
                q = p[j] + Point{q.x * radii[j].x, q.y * radii[j].y};
            fill(c, path, hit() ? red : j ? green : blue);
            stroke(c, path, paper, 2, true);
            c.circle(p[j], 4, paper);
        }
        banner(c, std::format("A / B   Select ellipse      {}      Pointer in A {}     B {}",
                              hit() ? "Collision" : "Clear", normalized(0, mouse - p[0]) <= 1,
                              normalized(1, mouse - p[1]) <= 1));
    }
    void verify() override {
        require(!hit(), "separated");
        Input i = key(SDL_SCANCODE_B);
        i.mouse = {409, 225};
        step(i);
        require(hit(), "horizontal contact");
        i.mouse = p[0];
        step(i);
        require(hit(), "coincident centers");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_ellipse_collision", demo);
}
