// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_window_flags.c (914034f1880b).
// Copyright (c) 2020-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "display.hpp"

using namespace sample;

struct Demo final : Example {
    Point ball = center, v{5, 4}, size{800, 450};
    int restore{}, focusRestore{};
    bool top{}, border = true, maximized{}, paced = true;
    void update(const Input &i) override {
        auto k = i.pressed;
        size = i.extent;
        if (k[SDL_SCANCODE_R]) {
            controls.resizable = !controls.resizable;
            if (native)
                SDL_SetWindowResizable(native, controls.resizable);
        }
        if (k[SDL_SCANCODE_D]) {
            border = !border;
            if (native)
                SDL_SetWindowBordered(native, border);
        }
        if (k[SDL_SCANCODE_T]) {
            top = !top;
            if (native)
                SDL_SetWindowAlwaysOnTop(native, top);
        }
        if (k[SDL_SCANCODE_A])
            controls.background = !controls.background;
        if (k[SDL_SCANCODE_V]) {
            paced = !paced;
            controls.fps = paced ? 60 : 0;
        }
        if (k[SDL_SCANCODE_F] || k[SDL_SCANCODE_B])
            fullscreen(native, k[SDL_SCANCODE_B]);
        if (k[SDL_SCANCODE_M] && native) {
            if (SDL_GetWindowFlags(native) & SDL_WINDOW_MAXIMIZED)
                SDL_RestoreWindow(native);
            else
                SDL_MaximizeWindow(native);
        }
        if (k[SDL_SCANCODE_U]) {
            focusRestore = 240;
            if (native)
                SDL_SetWindowFocusable(native, false);
        }
        if (focusRestore && !--focusRestore && native)
            SDL_SetWindowFocusable(native, true);
        if (k[SDL_SCANCODE_H] || k[SDL_SCANCODE_N]) {
            restore = 240;
            if (native) {
                if (k[SDL_SCANCODE_H])
                    SDL_HideWindow(native);
                else
                    SDL_MinimizeWindow(native);
            }
        }
        if (restore && !--restore && native) {
            SDL_ShowWindow(native);
            SDL_RestoreWindow(native);
        }
        if (native)
            maximized = SDL_GetWindowFlags(native) & SDL_WINDOW_MAXIMIZED;
        if (!controls.background && restore)
            return;
        ball = ball + v;
        auto bounce = [](float &x, float &speed, float max) {
            if (x >= max - 20 || x <= 20) {
                speed = -speed;
                x = std::clamp(x, 20.f, std::max(20.f, max - 20));
            }
        };
        bounce(ball.x, v.x, size.x);
        bounce(ball.y, v.y, size.y);
    }
    void draw(Canvas &c) const override {
        heading(c, "Window flags",
                "F   Fullscreen     B   Borderless desktop     H / N / U   Hide, minimize or unfocus "
                "for 240 ticks");
        c.circle(ball, 20, red);
        c.text({24, 115},
               std::format("R    Resizable     {}\nD    Decorated     {}\nT    Topmost     {}\nM    "
                           "Maximized     {}\nA    Background updates     {}\nV    Frame pacing     {}",
                           controls.resizable, border, top, maximized, controls.background, paced),
               20);
    }
    void verify() override {
        step(key(SDL_SCANCODE_R));
        step(key(SDL_SCANCODE_V));
        step(key(SDL_SCANCODE_H));
        require(controls.resizable && !controls.fps && restore == 239, "window actions");
        for (int n = 0; n < 239; n++)
            step({});
        require(!restore && ball.x >= 20 && ball.x <= 780, "auto restore and bounce");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_window_flags", demo);
}
