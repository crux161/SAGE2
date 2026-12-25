// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_hilbert_curve.c (914034f1880b).
// Example contributed by Hamza RAHAL (@hmz-rhl) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Hamza RAHAL (@hmz-rhl)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Panel ui{{"Animate", 1}, {"Order", 2, 2, 8, true}, {"Thickness", 2, 1, 10}, {"Size", 450, 10, 675}};
    int visible{};
    int side() const { return 1 << int(ui[1]); }
    // Rotate and reflect the previous square into each successively larger quadrant.
    static Point cell(int index, int size) {
        int x = 0, y = 0;
        for (int n = 1; n < size; n *= 2, index >>= 2) {
            int rx = (index >> 1) & 1, ry = (index ^ rx) & 1;
            if (!ry) {
                if (rx) {
                    x = n - 1 - x;
                    y = n - 1 - y;
                }
                std::swap(x, y);
            }
            x += n * rx;
            y += n * ry;
        }
        return {float(x), float(y)};
    }
    void update(const Input &i) override {
        float order = ui[1], size = ui[3];
        ui.update(i);
        if (order != ui[1] || size != ui[3])
            visible = 0;
        int total = side() * side() - 1;
        visible = ui[0] ? std::min(total, visible + 1) : total;
    }
    void fixture(Input &i, unsigned n) override {
        if (!n)
            i = click({655, 112});
        if (n == 2)
            i = click({555, 70});
    }
    void draw(Canvas &c) const override {
        int size = side();
        auto at = [&](int j) {
            return Point{260, 225} +
                   (cell(j, size) - Point{(size - 1) * .5f, (size - 1) * .5f}) * (ui[3] / size);
        };
        // Coalesce straight runs so order eight leaves space for controls.
        int start = 0;
        for (int j = 1; j <= visible; j++) {
            if (j < visible &&
                cross(cell(j, size) - cell(j - 1, size), cell(j + 1, size) - cell(j, size)) == 0)
                continue;
            c.line(at(start), at(j), ui[2], hsv(320.f * j / (size * size), .82, .75));
            start = j;
        }
        ui.draw(c, "Hilbert curve");
        c.text({545, 256}, std::format("{} / {} strokes", visible, size * size - 1), 18, paper);
    }
    void verify() override {
        step(click({770, 106}));
        require(side() == 256 && visible == 1, "order reset");
        step(click({550, 74}));
        std::bitset<65536> seen;
        Point prev = cell(0, 256);
        for (int j = 0; j <= visible; j++) {
            auto p = cell(j, 256);
            require(!j || (p - prev).length() == 1, "adjacent steps");
            seen.set(int(p.y) * 256 + int(p.x));
            prev = p;
        }
        require(seen.all(), "complete traversal");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_hilbert_curve", demo);
}
