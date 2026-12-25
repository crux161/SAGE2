// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_colors_palette.c (914034f1880b).
// Copyright (c) 2014-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    static constexpr Color colors[]{0x505050, 0xbe2137, 0xffa100, 0x00752c, 0x0052ac, 0x701fab,
                                    0x4c3f2f, 0x828282, 0xe62937, 0xffcb00, 0x009e2f, 0x0079f1,
                                    0x873cbe, 0x7f6a4f, 0xc8c8c8, 0xff6dc2, 0xfdf900, 0x00e430,
                                    0x66bfff, 0xc87aff, 0xd3b083};
    static constexpr const char *names[]{
        "DARKGRAY",  "MAROON", "ORANGE", "DARKGREEN", "DARKBLUE", "DARKPURPLE", "DARKBROWN",
        "GRAY",      "RED",    "GOLD",   "LIME",      "BLUE",     "VIOLET",     "BROWN",
        "LIGHTGRAY", "PINK",   "YELLOW", "GREEN",     "SKYBLUE",  "PURPLE",     "BEIGE"};
    int hover = -1;
    bool all{};
    Rect swatch(int n) const { return {20.f + 110 * (n % 7), 80.f + 110 * (n / 7), 100, 100}; }
    void update(const Input &i) override {
        all = i.held[SDL_SCANCODE_SPACE];
        hover = -1;
        for (int n = 0; n < 21; n++)
            if (swatch(n).contains(i.mouse))
                hover = n;
    }
    void draw(Canvas &c) const override {
        banner(c, "raylib palette     /     Hover for names or hold Space to reveal all");
        for (int n = 0; n < 21; n++) {
            auto box = swatch(n);
            c.rect(box, n == hover ? blend(colors[n], paper, .4f) : colors[n], 4);
            if (all || n == hover) {
                c.rect({box.x, box.y + 74, 100, 22}, ink);
                c.text({box.x + 50, box.y + 77}, names[n], 13, paper, true);
            }
        }
    }
    void verify() override {
        Input i;
        i.mouse = {682, 302};
        step(i);
        require(hover == 20, "last cell");
        i.mouse = {125, 90};
        i.held.set(SDL_SCANCODE_SPACE);
        step(i);
        require(hover < 0 && all, "gutter hover");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_colors_palette", demo);
}
