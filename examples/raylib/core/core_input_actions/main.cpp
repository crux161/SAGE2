// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_input_actions.c (914034f1880b).
// Example contributed by Jett (@JettMonstersGoBoom) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Jett (@JettMonstersGoBoom)
// Original license notice in ../../LICENSE.
#include "core.hpp"

using namespace sample;

struct Demo final : Example {
    Point player{400, 200};
    bool alternate{}, released{};
    Demo() { controls.gamepad = true; }
    void update(const Input &i) override {
        std::array normal{SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
                          SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
                          SDL_GAMEPAD_BUTTON_SOUTH};
        std::array other{SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_WEST,
                         SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_DPAD_DOWN};
        auto &map = alternate ? other : normal;
        auto keys =
            alternate
                ? std::array{SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT}
                : std::array{SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_A, SDL_SCANCODE_D};
        auto down = [&](int a) { return i.held[keys[a]] || i.pad[map[a]]; };
        player.x += 2 * (down(3) - down(2));
        player.y += 2 * (down(1) - down(0));
        if (i.pressed[SDL_SCANCODE_SPACE] || i.padPressed[map[4]]) {
            player = {380, 205};
            released = false;
        }
        if (i.released[SDL_SCANCODE_SPACE] || i.padReleased[map[4]])
            released = true;
        if (i.pressed[SDL_SCANCODE_TAB])
            alternate = !alternate;
    }
    void draw(Canvas &c) const override {
        heading(c, "Action bindings",
                alternate ? "Arrows / face buttons     Fire with Space or D-pad down"
                          : "WASD / D-pad     Fire with Space or south button");
        c.text({24, 400}, "Tab   Swap bindings     Fire   Recenter     Release   Change color", 18,
               gray);
        c.rect({player.x, player.y, 40, 40}, released ? blue : red);
    }
    void verify() override {
        step(key(SDL_SCANCODE_W));
        require(player.y == 198, "W");
        step(key(SDL_SCANCODE_TAB));
        Input i;
        i.pad.set(SDL_GAMEPAD_BUTTON_EAST);
        step(i);
        require(player.x == 402, "face button");
        step(key(SDL_SCANCODE_SPACE));
        i = {};
        i.released.set(SDL_SCANCODE_SPACE);
        step(i);
        require(released && player == Point{380, 205}, "fire edges");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_input_actions", demo);
}
