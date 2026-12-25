// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/text/text_input_box.c (914034f1880b).
// Copyright (c) 2017-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    static constexpr Rect box{300, 180, 225, 50};
    static constexpr size_t limit = 9;
    std::string name;
    unsigned ticks{};
    void update(const Input &in) override {
        controls.editing = box.contains(in.mouse);
        if (!controls.editing) {
            ticks = 0;
            return;
        }
        ++ticks;
        for (unsigned char ch : in.text)
            if (ch >= 32 && ch <= 125 && name.size() < limit)
                name += char(ch);
        if (in.pressed[SDL_SCANCODE_BACKSPACE] && !name.empty())
            name.pop_back();
    }
    void draw(Canvas &c) const override {
        c.text({412, 128}, "Hover over the box to type", 21, gray, true);
        c.rect(box, pale);
        c.outline(box, controls.editing ? red : ink);
        float size = 36;
        float width = c.width(name, size);
        if (width > 202) {
            size *= 202 / width;
            width = c.width(name, size);
        }
        c.text({307, 205 - size * .6f}, name, size, red);
        c.text({412, 249}, std::format("Input characters   {} / {}", name.size(), limit), 19, ink, true);
        if (!controls.editing)
            return;
        if (name.size() == limit)
            c.text({412, 298}, "Press Backspace to delete", 18, gray, true);
        else if ((ticks / 20) % 2 == 0)
            c.rect({308 + width, 217, 10, 3}, red);
    }
    void verify() override {
        Input in;
        in.mouse = {0, 0};
        in.text = "x";
        step(in);
        require(name.empty(), "focus");
        in.mouse = {320, 200};
        in.text = "A~\nB123456789";
        step(in);
        require(name == "AB1234567" && controls.editing, "ASCII and length limit");
        in.text.clear();
        in.pressed.set(SDL_SCANCODE_BACKSPACE);
        step(in);
        require(name == "AB123456", "delete");
        for (int i = 0; i < 10; ++i)
            step(in);
        require(name.empty(), "empty backspace");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / text_input_box", demo);
}
