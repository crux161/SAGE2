// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_viewport_scaling.c (914034f1880b).
// Example contributed by Agnis Aldiņš (@nezvers) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Agnis Aldiņš (@nezvers)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "display.hpp"

using namespace sample;

struct Demo final : Example {
    static constexpr Point presets[]{{64, 64}, {256, 240}, {320, 180}, {3840, 2160}};
    int mode{}, res{};
    Point size{800, 450}, mouse = center;
    Fit view = fit(size, presets[0], 0);
    Demo() { controls.resizable = true; }
    Rect arrow(int n) const { return {18.f + 44 * (n % 2), 12.f + 37 * (n / 2), 38, 30}; }
    void update(const Input &i) override {
        res = (res + 4 + clicked(i, arrow(1)) - clicked(i, arrow(0))) % 4;
        mode = (mode + 6 + clicked(i, arrow(3)) - clicked(i, arrow(2))) % 6;
        size = i.extent;
        mouse = i.mouse;
        view = fit(size, presets[res], mode);
    }
    void draw(Canvas &c) const override {
        auto d = view.dest;
        auto pos = view.inverse(mouse);
        c.rect({0, 0, size.x, size.y}, ink);
        c.rect(d, paper);
        float scale = d.w / view.source.x;
        c.circle({d.x + (std::floor(pos.x) + .5f) * scale, d.y + (std::floor(pos.y) + .5f) * scale},
                 10 * scale, red, d);
        c.rect({0, 0, 395, 90}, paper, 6);
        for (int n = 0; n < 4; n++)
            button(c, arrow(n), n % 2 ? ">" : "<", true);
        constexpr const char *modes[]{"Integer aspect", "Integer height", "Integer width",
                                      "Aspect",         "Height",         "Width"};
        c.text({120, 16},
               std::format("{:.0f} x {:.0f}     {:.2f}x", presets[res].x, presets[res].y, scale), 17);
        c.text({120, 54}, std::format("{}    ({:.0f}, {:.0f})", modes[mode], pos.x, pos.y), 17);
    }
    void verify() override {
        require(view.dest.w == 448 && view.inverse(center) == Point{32, 32}, "integer fit");
        for (int j = 0; j < 6; j++)
            for (auto p : presets) {
                auto v = fit(size, p, j);
                require(v.dest.w > 0 && (v.inverse(center) - v.source * .5f).length() < .01f,
                        "viewport inverse");
            }
        Input i;
        i.clicked.set(1);
        i.mouse = {23, 55};
        step(i);
        require(mode == 5, "mode wrap");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_viewport_scaling", demo);
}
