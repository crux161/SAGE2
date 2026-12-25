// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_outlines_testbed.c (914034f1880b).
// Example contributed by Matthew Roush (@MatthewRoush) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2026 Matthew Roush (@MatthewRoush)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Panel ui{{"Line opacity", 130, 0, 255, true},
             {"Thickness", 4, -20, 40},
             {"Roundness", .4, -1, 2},
             {"Corner segments", 9, -1, 100, true},
             {"Ellipse Y", .5, 0, 1.25},
             {"Start angle", 20, -360, 360},
             {"End angle", 270, -360, 360},
             {"Arc segments", 36, -1, 100, true},
             {"Ring inner scale", .3, -1, 2},
             {"Polygon sides", 6, -1, 100, true}};
    float zoom = 1;
    Point target{};
    bool dragging{};
    Point world(Point p) const { return target + (p - Point{260, 225}) * (1 / zoom); }
    void update(const Input &i) override {
        ui.update(i);
        if (i.clicked[1])
            dragging = i.mouse.x < 521;
        if (!i.buttons[1])
            dragging = false;
        if (dragging)
            target = target - i.delta * (1 / zoom);
        target = target + Point{float(i.held[SDL_SCANCODE_D] - i.held[SDL_SCANCODE_A]),
                                float(i.held[SDL_SCANCODE_S] - i.held[SDL_SCANCODE_W])} *
                              (10 / zoom);
        if (i.mouse.x < 521 && i.wheel) {
            Point before = world(i.mouse);
            zoom = std::clamp(zoom * std::exp2(.3f * i.wheel), .1f, 1000.f);
            target = target + (before - world(i.mouse));
        }
        zoom = std::clamp(zoom * std::exp2(.1f * (i.held[SDL_SCANCODE_UP] - i.held[SDL_SCANCODE_DOWN])),
                          .1f, 1000.f);
        if (i.pressed[SDL_SCANCODE_Z])
            zoom = 1;
        if (i.pressed[SDL_SCANCODE_C])
            target = {};
    }
    Path shape(int j, Point p) const {
        float r = 23 * zoom;
        switch (j) {
        case 0:
        case 1:
            return rounded({p.x - r, p.y - r, 2 * r, 2 * r}, j ? ui[2] : 0, int(ui[3]));
        case 2:
            return polygon(p, r, 96);
        case 3: {
            auto path = polygon(p, r, 96);
            for (auto &v : path)
                v.y = p.y + (v.y - p.y) * ui[4];
            return path;
        }
        case 4:
        case 5:
            return sector(p, j == 4 ? 0 : r * ui[8], r, ui[5], ui[6], int(ui[7]));
        case 6:
            return {p + Point{-r, r * .6f}, p + Point{r * .2f, r}, p + Point{r, -r}};
        default:
            return polygon(p, r, int(ui[9]));
        }
    }
    // Move each edge half a stroke inward (negative widths expand instead).
    // Limit the join extension near acute corners.
    static Path offset(Path points, float width) {
        Path path;
        for (auto v : points)
            if (path.empty() || v != path.back())
                path.push_back(v);
        if (path.size() < 3)
            return {};
        float area = 0;
        size_t n = path.size();
        for (size_t j = 0; j < n; j++)
            area += cross(path[j] - path[0], path[(j + 1) % n] - path[0]);
        Path result;
        for (size_t j = 0; j < n; j++) {
            Point a = unit(path[j] - path[(j + n - 1) % n]), b = unit(path[(j + 1) % n] - path[j]);
            Point bisector{-a.y - b.y, a.x + b.x};
            result.push_back(path[j] + bisector * ((area < 0 ? -1 : 1) * width * .5f /
                                                   std::max(.25f, 1 + dot(a, b))));
        }
        return result;
    }
    void draw(Canvas &c) const override {
        for (int row = 0; row < 3; row++)
            for (int col = 0; col < 8; col++) {
                auto p = Point{260, 225} + (Point{60.f * col - 210, 80.f * row - 80} - target) * zoom;
                auto path = shape(col, p);
                fill(c, path, blue);
                float width = row == 0 ? 1 : row == 1 ? ui[1] * zoom : ui[1];
                if (row)
                    path = offset(path, width);
                stroke(c, path, gold, std::abs(width), true, ui[0] / 255);
            }
        c.text({16, 15}, "1 px    /    World thickness    /    Screen thickness", 17, ink);
        c.text({16, 390}, "Drag or WASD to pan     /     C to center", 16);
        c.text({16, 415}, std::format("Wheel or Up / Down to zoom    /    Z to reset     {:.2f}x", zoom),
               16);
        ui.draw(c, "Outline comparison");
    }
    void verify() override {
        Input i;
        i.wheel = 3;
        auto before = world(i.mouse);
        step(i);
        require(zoom > 1 && (before - world(i.mouse)).length() < .001, "zoom anchor");
        step(key(SDL_SCANCODE_C));
        step(key(SDL_SCANCODE_Z));
        require(target == Point{} && zoom == 1, "camera reset");
        Path rect{{0, 0}, {10, 0}, {10, 10}, {0, 10}};
        require(offset(rect, 4)[0] == Point{2, 2} && offset(rect, -4)[0] == Point{-2, -2},
                "signed outline");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_outlines_testbed", demo);
}
