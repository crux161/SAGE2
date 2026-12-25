// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_monitor_detector.c (914034f1880b).
// Example contributed by Maicon Santana (@maiconpintoabreu) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Maicon Santana (@maiconpintoabreu)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "display.hpp"

using namespace sample;

struct Demo final : Example {
    Displays d;
    void update(const Input &i) override { d.refresh(native, i.pressed[SDL_SCANCODE_RETURN]); }
    Rect bounds() const {
        float x = 1e8f, y = x, r = -x, b = -x;
        for (auto &s : d.list) {
            auto a = s.area;
            x = std::min(x, a.x);
            y = std::min(y, a.y);
            r = std::max(r, a.x + a.w);
            b = std::max(b, a.y + a.h);
        }
        return {x, y, r - x, b - y};
    }
    void draw(Canvas &c) const override {
        heading(c, "Desktop layout", "Enter   Move to next monitor");
        auto b = bounds();
        float scale = std::min(740 / b.w, 274 / b.h);
        auto map = [&](float x, float y, float w, float h) {
            return Rect{400 + (x - b.x - b.w / 2) * scale, 238 + (y - b.y - b.h / 2) * scale, w * scale,
                        h * scale};
        };
        for (auto &s : d.list) {
            auto a = s.area;
            auto r = map(a.x, a.y, a.w, a.h);
            c.rect(r, pale);
            c.outline(r, s.id == d.list[d.active].id ? blue : gray);
        }
        auto &cur = d.list[d.active];
        c.rect(map(d.pos.x, d.pos.y, 800, 450), blue, 4);
        c.text({400, 397},
               std::format("{} / {}    {}    {:.0f} x {:.0f}    {:.0f} Hz", d.active + 1, d.list.size(),
                           cur.name, cur.area.w, cur.area.h, cur.hz),
               18, ink, true);
    }
    void verify() override {
        d.list.push_back({1, "Left", {-1280, -100, 1280, 800}});
        step(key(SDL_SCANCODE_RETURN));
        require(d.active == 1 && bounds().w == 3200 && bounds().y == -100, "negative coordinates");
        step(key(SDL_SCANCODE_RETURN));
        require(!d.active, "monitor wrap");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_monitor_detector", demo);
}
