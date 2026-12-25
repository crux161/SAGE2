// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_top_down_lights.c (914034f1880b).
// Example contributed by Jeffery Myers (@JeffM2501) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2022-2025 Jeffery Myers (@JeffM2501)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    struct Light {
        Point p;
        float radius;
    };
    std::vector<Light> lights{{{600, 400}, 300}};
    std::vector<Rect> boxes{{150, 80, 40, 40},
                            {745, 403, 40, 40},
                            {200, 370, 40, 40},
                            {715, 50, 40, 40},
                            {500, 350, 40, 40}};
    bool debug{};
    Demo() {
        std::mt19937 rng(430);
        while (boxes.size() < 20) {
            Rect b{float(rng() % 770), float(rng() % 420), float(10 + rng() % 91),
                   float(10 + rng() % 91)};
            if (!b.contains(lights.front().p) && !b.contains(center))
                boxes.push_back(b);
        }
    }
    void update(const Input &i) override {
        if (i.buttons[1])
            lights[0].p = i.mouse;
        if (i.clicked[3] && lights.size() < 16)
            lights.push_back({i.mouse, 200});
        if (i.pressed[SDL_SCANCODE_F1])
            debug = !debug;
    }
    using Quad = std::array<Point, 4>;
    // Include the solid itself and extrude its silhouette edges away from the source.
    auto shadows(Light light) const {
        std::vector<Quad> result;
        for (auto r : boxes) {
            Point a{r.x, r.y}, b{r.x + r.w, r.y + r.h};

            if (a.x > light.p.x + light.radius || b.x < light.p.x - light.radius ||
                a.y > light.p.y + light.radius || b.y < light.p.y - light.radius)
                continue;
            Quad box{a, Point{b.x, a.y}, b, Point{a.x, b.y}};
            result.push_back(box);
            for (int j = 0; j < 4; j++) {
                auto from = box[j], to = box[(j + 1) % 4];
                if (cross(to - from, light.p - from) <= 0)
                    continue;
                auto project = [&](Point p) { return p + unit(p - light.p) * (2 * light.radius); };
                result.push_back({from, to, project(to), project(from)});
            }
        }
        return result;
    }
    static constexpr int w = 320, h = 180;
    using Mask = std::array<float, w * h>;
    void illuminate(Light light, Mask &brightness) const {
        for (auto r : boxes)
            if (r.contains(light.p))
                return;
        std::bitset<w * h> blocked;
        for (auto quad : shadows(light)) {
            for (int y = 0; y < h; y++) {
                float scan = (y + .5f) * 2.5f, left = 800, right = 0;
                Point a = quad.back();
                for (auto b : quad) {
                    if ((a.y > scan) != (b.y > scan)) {
                        float x = a.x + (b.x - a.x) * (scan - a.y) / (b.y - a.y);
                        left = std::min(left, x);
                        right = std::max(right, x);
                    }
                    a = b;
                }
                for (int x = std::max(0, int(std::ceil(left / 2.5f - .5f)));
                     x < w && (x + .5f) * 2.5f < right; x++)
                    blocked.set(y * w + x);
            }
        }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int j = y * w + x;
                if (blocked[j])
                    continue;
                Point delta = Point{(x + .5f) * 2.5f, (y + .5f) * 2.5f} - light.p;
                float f = 1 - std::sqrt(dot(delta, delta)) / light.radius;
                brightness[j] = std::max(brightness[j], f);
            }
    }
    void fixture(Input &i, unsigned n) override {
        if (!n)
            i = click({224, 142}, 3);
    }
    void draw(Canvas &c) const override {
        Mask brightness{};
        for (auto light : lights)
            illuminate(light, brightness);
        Raster img;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                Color tile = ((x * 5 / 64 + y * 5 / 64) % 2) ? 0xb08259 : 0x52627a;
                img.at(x, y) = blend(
                    0x0a1320, tile, debug ? .25f + .75f * brightness[y * w + x] : brightness[y * w + x]);
            }
        img.show(c);
        if (debug) {
            for (auto q : shadows(lights[0]))
                stroke(c, q, 0xe1c1ff, 1, true);
            for (auto r : boxes)
                c.outline(r, purple, 2);
        }
        for (size_t j = 0; j < lights.size(); j++)
            c.circle(lights[j].p, 9, j ? paper : gold);
        banner(c,
               std::format(
                   "Left drag to move     /     Right click to add     /     F1 shadows       {} / 16",
                   lights.size()));
    }
    void verify() override {
        boxes = {{200, 200, 40, 40}};
        Mask brightness{};
        illuminate({{150, 220}, 200}, brightness);
        require(brightness[88 * w + 70] > .8f && brightness[88 * w + 105] == 0, "shadow behind blocker");
        illuminate({{220, 220}, 200}, brightness);
        require(brightness[88 * w + 105] == 0, "invalid source");
        illuminate({{270, 220}, 100}, brightness);
        require(brightness[88 * w + 105] > .9f, "second light");
        for (int n = 0; n < 20; n++)
            step(click(center, 3));
        step(key(SDL_SCANCODE_F1));
        require(debug && lights.size() == 16, "debug and light cap");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_top_down_lights", demo);
}
