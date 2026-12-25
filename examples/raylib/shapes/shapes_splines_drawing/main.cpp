// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_splines_drawing.c (914034f1880b).
// Copyright (c) 2023-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    // Each node owns its two absolute cubic control points.
    struct Node {
        Point p, in, out;
    };
    std::vector<Node> nodes;
    void add(Point p) {
        if (nodes.size() < 32)
            nodes.push_back({p, p - Point{50, 0}, p + Point{50, 0}});
    }
    Demo() {
        for (Point p : Path{{50, 400}, {160, 220}, {340, 380}, {520, 60}, {710, 260}})
            add(p);
    }
    int mode{}, selected = -1, handle{};
    bool helpers = true, sliding{};
    float width = 8;
    static constexpr const char *names[]{"Linear", "B-spline", "Catmull-Rom", "Bezier"};
    void update(const Input &i) override {
        for (int n = 0; n < 4; n++)
            if (i.pressed[SDL_SCANCODE_1 + n]) {
                mode = n;
                selected = -1;
            }
        auto p = i.mouse;
        if (i.clicked[3])
            add(p);
        if (!i.buttons[1]) {
            sliding = false;
            selected = -1;
        }
        if (i.clicked[1]) {
            selected = -1;
            handle = 0;
            sliding = Rect{14, 65, 144, 21}.contains(p);
            if (Rect{12, 10, 460, 34}.contains(p))
                mode = int(p.x - 12) / 115;
            else if (Rect{14, 92, 150, 25}.contains(p))
                helpers = !helpers;
            else if (!sliding) {
                for (int j = 0; j < int(nodes.size()); j++)
                    if ((nodes[j].p - p).length() < 11)
                        selected = j;
                if (mode == 3 && selected < 0)
                    for (int j = 0; j < int(nodes.size()); j++) {
                        if (j && (nodes[j].in - p).length() < 9) {
                            selected = j;
                            handle = -1;
                        }
                        if (j + 1 < int(nodes.size()) && (nodes[j].out - p).length() < 9) {
                            selected = j;
                            handle = 1;
                        }
                    }
            }
        }
        if (sliding)
            width = 1 + 39 * std::clamp((p.x - 14) / 144, 0.f, 1.f);
        if (selected >= 0) {
            auto &node = nodes[selected];
            if (handle)
                (handle < 0 ? node.in : node.out) = p;
            else
                node.p = p;
        }
    }
    Point at(int j, float t) const {
        auto a = nodes[j].p, b = nodes[j + 1].p;
        float u = 1 - t, t2 = t * t, t3 = t * t * t;
        if (!mode)
            return mix(a, b, t);
        if (mode == 3)
            return a * (u * u * u) + nodes[j].out * (3 * t * u * u) + nodes[j + 1].in * (3 * t2 * u) +
                   b * t3;
        auto c = nodes[j + 2].p, d = nodes[j + 3].p;
        if (mode == 1)
            return (a * (u * u * u) + b * (3 * t3 - 6 * t2 + 4) + c * (-3 * t3 + 3 * t2 + 3 * t + 1) +
                    d * t3) *
                   (1.f / 6);
        return (a * (-t3 + 2 * t2 - t) + b * (3 * t3 - 5 * t2 + 2) + c * (-3 * t3 + 4 * t2 + t) +
                d * (t3 - t2)) *
               .5f;
    }
    void fixture(Input &i, unsigned n) override {
        if (!n)
            i = key(SDL_SCANCODE_4);
    }
    void draw(Canvas &c) const override {
        int count = int(nodes.size()) - ((mode == 1 || mode == 2) ? 3 : 1);
        for (int j = 0; j < count; j++) {
            Path path;
            int samples = mode ? 36 : 1;
            for (int k = 0; k <= samples; k++)
                path.push_back(at(j, float(k) / samples));
            stroke(c, path, blue, width);
            for (auto p : path)
                c.circle(p, width * .5f, blue);
        }
        for (size_t j = 0; j < nodes.size(); j++) {
            auto node = nodes[j];
            if (helpers && j && mode != 3)
                dashed(c, nodes[j - 1].p, node.p, 4, 5, gray);
            if (mode == 3)
                for (int dir : {-1, 1}) {
                    if ((!j && dir < 0) || (j + 1 == nodes.size() && dir > 0))
                        continue;
                    auto p = dir < 0 ? node.in : node.out;
                    c.line(p, node.p, 2, gray);
                    c.circle(p, 6, gold);
                }
            c.circle(node.p, 8, red);
            if (helpers)
                c.text(node.p + Point{0, 10}, std::to_string(j + 1), 14, ink, true);
        }
        for (int j = 0; j < 4; j++) {
            c.rect({12 + 115.f * j, 10, 113, 34}, mode == j ? ink : pale, 4);
            c.text({68 + 115.f * j, 17}, names[j], 15, mode == j ? paper : ink, true);
        }
        c.text({14, 46}, std::format("Width {:.0f}", width), 14);
        c.rect({14, 71, 144, 7}, pale);
        c.circle({14 + (width - 1) * 144 / 39, 74}, 6, blue);
        c.text({14, 94}, helpers ? "[x] Helpers" : "[ ] Helpers", 16);
        c.text({400, 416}, "1 - 4    Curve type      /      Drag points      /      Right click to add",
               16, gray, true);
    }
    void verify() override {
        step(key(SDL_SCANCODE_3));
        require(at(0, 0) == nodes[1].p && at(0, 1) == nodes[2].p, "Catmull-Rom interpolation");
        step(key(SDL_SCANCODE_2));
        require(at(0, 1) == at(1, 0), "basis continuity");
        step(key(SDL_SCANCODE_4));
        auto p = at(0, .5);
        step(click(nodes[0].out));
        Input i;
        i.buttons.set(1);
        i.mouse = {80, 280};
        step(i);
        require(p != at(0, .5) && at(0, 0) == nodes[0].p, "handle drag");
        for (int j = 0; j < 35; j++)
            step(click({700, 300}, 3));
        require(nodes.size() == 32, "point limit");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_splines_drawing", demo);
}
