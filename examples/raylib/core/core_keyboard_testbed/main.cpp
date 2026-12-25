// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_keyboard_testbed.c (914034f1880b).
// Copyright (c) 2026 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

using namespace sample;

struct Demo final : Example {
    std::bitset<SDL_SCANCODE_COUNT> held;
    std::string last = "None", text;
    Demo() { controls.editing = true; }
    void fixture(Input &i, unsigned) override {
        i = key(SDL_SCANCODE_A);
        i.text = "a";
    }
    void update(const Input &i) override {
        held = i.held;
        for (int j = 1; j < SDL_SCANCODE_COUNT; j++)
            if (i.pressed[j])
                last = std::format("{}     Scancode {}", SDL_GetScancodeName(SDL_Scancode(j)), j);
        if (!i.text.empty())
            text = i.text;
    }
    void draw(Canvas &c) const override {
        heading(c, "Keyboard testbed", std::format("Last key     {}          Text     {}", last, text));
        int j = 0;
        for (int k = 1; k < SDL_SCANCODE_COUNT; k++) {
            auto name = std::string_view(SDL_GetScancodeName(SDL_Scancode(k)));
            if (name.empty() ||
                (k > SDL_SCANCODE_KP_PERIOD && (k < SDL_SCANCODE_LCTRL || k > SDL_SCANCODE_RGUI)))
                continue;
            float x = 20 + (j % 13) * 58, y = 98 + (j / 13) * 39;
            ++j;
            c.rect({x, y, 54, 34}, held[k] ? red : pale, 4);
            c.text({x + 27, y + 8}, name.substr(0, 7), name.size() > 4 ? 11 : 15, held[k] ? paper : ink,
                   true);
        }
    }
    void verify() override {
        Input i;
        fixture(i, 0);
        step(i);
        require(held[SDL_SCANCODE_A] && text == "a" && last.starts_with("A"), "key and character");
        step({});
        require(!held.any() && text == "a", "key up");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_keyboard_testbed", demo);
}
