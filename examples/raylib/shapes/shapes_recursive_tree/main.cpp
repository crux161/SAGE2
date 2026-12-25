// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_recursive_tree.c (914034f1880b).
// Example contributed by Jopestpe (@jopestpe)
// Copyright (c) 2025 Jopestpe (@jopestpe)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Panel ui{{"Branch angle", 40, 0, 180}, {"Trunk", 120, 12, 240}, {"Decay", .66, .1, .78},
             {"Depth", 10, 1, 10, true},   {"Width", 1, 1, 8},      {"Bezier", 0}};
    struct Branch {
        Point start, end;
        float angle, length;
    };
    auto tree() const {
        std::vector<Branch> branches{{{260, 426}, {260, 426 - ui[1]}, -90, ui[1]}};
        // As in the source, check the budget before adding both children.
        size_t limit = 1u << int(ui[3]);
        for (size_t j = 0; j < branches.size() && branches.size() < limit; j++) {
            auto b = branches[j];
            float len = b.length * ui[2];
            if (len < 2)
                break;
            for (float a : {b.angle - ui[0], b.angle + ui[0]})
                branches.push_back({b.end, b.end + polar(a, len), a, len});
        }
        return branches;
    }
    void update(const Input &i) override { ui.update(i); }
    void draw(Canvas &c) const override {
        auto branches = tree();
        for (auto b : branches) {
            if (!ui[5])
                c.line(b.start, b.end, ui[4], red);
            else {
                Point prev = b.start;
                for (int n = 1; n <= 12; n++) {
                    float t = n / 12.f,
                          s = t < .5f ? 4 * t * t * t : 1 - 4 * (1 - t) * (1 - t) * (1 - t);
                    Point p{std::lerp(b.start.x, b.end.x, t), std::lerp(b.start.y, b.end.y, s)};
                    c.line(prev, p, ui[4], red);
                    prev = p;
                }
            }
        }
        ui.draw(c, "Recursive tree");
        c.text({546, 365}, std::format("{} branches", branches.size()), 18, gold);
    }
    void verify() override {
        auto b = tree();
        require(b.size() == 1023 && b[1].end.x < b[0].end.x && std::abs(b[1].end.y - b[2].end.y) < .001,
                "branch symmetry");
        step(click({544, 174}));
        require(tree().size() == 3, "depth limit");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_recursive_tree", demo);
}
