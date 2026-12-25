// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_kaleidoscope.c (914034f1880b).
// Example contributed by Hugo ARNAL (@hugoarnal) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Hugo ARNAL (@hugoarnal) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    struct Line {
        Point a, b;
    };
    std::vector<Line> lines;
    size_t count{};
    Point prev{};
    bool drawing{};
    static constexpr Rect reset{725, 8, 66, 30}, back{725, 412, 30, 30}, next{761, 412, 30, 30};
    void update(const Input &i) override {
        auto p = i.mouse;
        bool control = reset.contains(p) || back.contains(p) || next.contains(p);
        if (i.clicked[1] && control) {
            if (reset.contains(p)) {
                lines.clear();
                count = 0;
            }
            if (back.contains(p) && count)
                count--;
            if (next.contains(p) && count < lines.size())
                count++;
        }
        if (drawing && i.buttons[1] && !control && prev != p) {
            for (int n = 0; n < 6 && lines.size() < 8192; n++) {
                Point a = rotate(prev - center, n * 60 * rad), b = rotate(p - center, n * 60 * rad);
                lines.push_back({a, b});
                lines.push_back({{a.x, -a.y}, {b.x, -b.y}});
            }
            count = lines.size();
        }
        prev = p;
        drawing = i.buttons[1] && !control;
    }
    void fixture(Input &i, unsigned n) override {
        i.buttons.set(1);
        i.mouse = center + polar(4 * n, 118 + 54 * std::cos(n * .27f));
    }
    void draw(Canvas &c) const override {
        for (size_t j = 0; j < count; j++)
            c.line(center + lines[j].a, center + lines[j].b, 3, ink);
        for (auto r : {reset, back, next})
            c.rect(r, ink, 5);
        c.text({758, 13}, "Reset", 16, paper, true);
        c.text({740, 416}, "<", 18, paper, true);
        c.text({776, 416}, ">", 18, paper, true);
        c.text({15, 414}, std::format("{} / 8192 lines", count), 16, gray);
        if (lines.empty())
            c.text({400, 200}, "Drag to draw six mirrored pairs", 22, ink, true);
    }
    void verify() override {
        step(click(center));
        step(click({432, 251}));
        require(count == 12 && lines[1].b.y == -26, "reflection");
        step(click({740, 420}));
        require(count == 11, "undo");
        step(click({775, 420}));
        require(count == 12, "redo");
        step(click({750, 21}));
        require(lines.empty() && !count, "reset");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_kaleidoscope", demo);
}
