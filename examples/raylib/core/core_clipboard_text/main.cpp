// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_clipboard_text.c (914034f1880b).
// Example contributed by Ananth S (@Ananth1839) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Ananth S (@Ananth1839)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include <random>

using namespace sample;

struct Demo final : Example {
    std::string buffer = "The quick brown fox", local;
    std::mt19937 rng{std::random_device{}()};
    Demo() { controls.editing = true; }
    Rect area(int n) const { return {50.f + 140 * n, 180, 130, 40}; }
    void update(const Input &i) override {
        edit(buffer, i, 255);
        auto action = [&](int n, SDL_Scancode k) {
            return clicked(i, area(n)) || (i.command() && i.pressed[k]);
        };
        bool cut = action(0, SDL_SCANCODE_X);
        if (cut || action(1, SDL_SCANCODE_C)) {
            if (native && !capturing) {
                if (!SDL_SetClipboardText(buffer.c_str()))
                    return;
            } else
                local = buffer;
            if (cut)
                buffer.clear();
        } else if (action(2, SDL_SCANCODE_V)) {
            if (native && !capturing) {
                auto s = SDL_GetClipboardText();
                if (s) {
                    buffer = s;
                    SDL_free(s);
                }
            } else
                buffer = local;
            if (buffer.size() > 255) {
                size_t end = 255;
                while (end && (buffer[end] & 192) == 128)
                    --end;
                buffer.resize(end);
            }
        } else if (clicked(i, area(3)))
            buffer.clear();
        else if (clicked(i, area(4))) {
            const char *samples[]{"Quartz and ink", "North of the harbor", "SAGE2", "The next chapter"};
            buffer = samples[rng() % 4];
        }
    }
    void draw(Canvas &c) const override {
        heading(c, "Clipboard text", "Type in the field or use Ctrl / Command and X, C or V");
        c.rect({50, 110, 690, 44}, pale, 5);
        c.text({62, 120}, buffer.substr(0, 64), 17);
        constexpr const char *names[]{"Cut", "Copy", "Paste", "Clear", "Random"};
        for (int j = 0; j < 5; j++)
            button(c, area(j), names[j], j == 2);
    }
    void verify() override {
        auto old = buffer;
        step(key(SDL_SCANCODE_X, true));
        require(buffer.empty() && local == old, "cut");
        step(key(SDL_SCANCODE_V, true));
        require(buffer == old, "paste");
        buffer = "test";
        step(key(SDL_SCANCODE_C, true));
        require(buffer == local, "copy");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_clipboard_text", demo);
}
