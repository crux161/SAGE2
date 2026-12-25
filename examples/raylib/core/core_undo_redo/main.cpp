// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_undo_redo.c (914034f1880b).
// Example contributed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include <deque>
#include <random>

using namespace sample;

struct Demo final : Example {
    struct State {
        int x = 10, y = 10;
        Color color = red;
        bool operator==(const State &) const = default;
    };
    std::deque<State> history{State{}};
    size_t index{};
    std::mt19937 rng{137};
    void update(const Input &i) override {
        if (i.command()) {
            if (i.pressed[SDL_SCANCODE_Z] && index)
                --index;
            if (i.pressed[SDL_SCANCODE_Y] && index + 1 < history.size())
                ++index;
            return;
        }
        auto next = history[index];
        next.x =
            std::clamp(next.x + i.pressed[SDL_SCANCODE_RIGHT] - i.pressed[SDL_SCANCODE_LEFT], 0, 29);
        next.y = std::clamp(next.y + i.pressed[SDL_SCANCODE_DOWN] - i.pressed[SDL_SCANCODE_UP], 0, 12);
        if (i.pressed[SDL_SCANCODE_SPACE])
            next.color = rng() & 0xffffff;
        if (next == history[index])
            return;
        history.resize(index + 1);
        history.push_back(next);
        if (history.size() > 26)
            history.pop_front();
        index = history.size() - 1;
    }
    void fixture(Input &i, unsigned n) override {
        if (n % 5 == 0)
            i = key(n % 3 ? SDL_SCANCODE_RIGHT : SDL_SCANCODE_SPACE);
    }
    void draw(Canvas &c) const override {
        c.text({40, 17}, "Arrows   Move      Space   Color      Ctrl+Z   Undo      Ctrl+Y   Redo", 19);
        for (int x = 0; x <= 30; x++)
            c.line({40.f + 24 * x, 60}, {40.f + 24 * x, 372}, 1, pale);
        for (int y = 0; y <= 13; y++)
            c.line({40, 60.f + 24 * y}, {760, 60.f + 24 * y}, 1, pale);
        auto cur = history[index];
        c.rect({40.f + cur.x * 24, 60.f + cur.y * 24, 24, 24}, cur.color, 4);
        c.text({40, 399}, "History", 16);
        for (size_t j = 0; j < 26; j++)
            c.rect({110.f + 24 * j, 400, 20, 18}, j < history.size() ? history[j].color : pale, 3);
        c.outline({108.f + 24 * index, 398, 24, 22}, ink);
    }
    void verify() override {
        for (int n = 0; n < 40; n++)
            step(key(SDL_SCANCODE_SPACE));
        auto last = history.back();
        step(key(SDL_SCANCODE_Z, true));
        require(history.size() == 26 && index == 24, "bounded undo");
        step(key(SDL_SCANCODE_Y, true));
        require(history[index] == last, "redo");
        step(key(SDL_SCANCODE_Z, true));
        step(key(SDL_SCANCODE_LEFT));
        step(key(SDL_SCANCODE_Y, true));
        require(history[index].x == 9 && index == 25, "discard redo branch");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_undo_redo", demo);
}
