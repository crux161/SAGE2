// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/text/text_writing_anim.c (914034f1880b).
// Copyright (c) 2016-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    static constexpr std::string_view message =
        "This sample illustrates a text writing\nanimation effect! Check it out! ;)";
    size_t ticks{};
    std::string_view visible() const { return message.substr(0, ticks / 10); }
    void update(const Input &in) override {
        ticks = std::min(ticks + (in.held[SDL_SCANCODE_SPACE] ? 8 : 1), message.size() * 10);
        if (in.pressed[SDL_SCANCODE_RETURN])
            ticks = 0;
    }
    void draw(Canvas &c) const override {
        c.text({173, 146}, visible(), 25, red);
        c.text({173, 264}, "Enter   Restart          Hold Space   Speed up", 20, gray);
    }
    void verify() override {
        for (int i = 0; i < 9; ++i)
            step({});
        require(visible().empty(), "early character");
        step({});
        require(visible() == "T", "first character");
        Input in;
        in.held.set(SDL_SCANCODE_SPACE);
        for (int i = 0; i < 5; ++i)
            step(in);
        require(visible() == "This ", "fast reveal");
        for (int i = 0; i < 100; ++i)
            step(in);
        require(visible() == message, "stop at end");
        in.pressed.set(SDL_SCANCODE_RETURN);
        step(in);
        require(visible().empty(), "restart");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / text_writing_anim", demo);
}
