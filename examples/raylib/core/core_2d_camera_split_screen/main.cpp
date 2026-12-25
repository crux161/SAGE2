// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_2d_camera_split_screen.c (914034f1880b).
// Example contributed by Gabriel dos Santos Sanches (@gabrielssanches) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2023-2025 Gabriel dos Santos Sanches (@gabrielssanches)
// Original license notice in ../../LICENSE.
#include "core.hpp"

using namespace sample;

struct Demo final : Example {
    Point players[2]{{200, 200}, {250, 200}};
    void update(const Input &i) override {
        for (int j = 0; j < 2; j++)
            players[j] = players[j] + direction(i, j) * 3;
    }
    Point offset(int j) const { return Point{200.f + j * 400, 200} - players[j]; }
    void draw(Canvas &c) const override {
        for (int j = 0; j < 2; j++) {
            Point d = offset(j);
            Rect view{400.f * j, 0, 400, 450};
            for (int n = 0; n <= 20; n++)
                c.rect({d.x + 40 * n, d.y, 1, 450}, pale, 0, view);
            for (int n = 0; n <= 11; n++)
                c.rect({d.x, d.y + 40 * n, 800, 1}, pale, 0, view);
            for (int x = 0; x < 20; x++)
                for (int y = 0; y < 11; y++) {
                    auto p = d + Point{x * 40.f + 6, y * 40.f + 12};
                    if (view.contains(p) && view.contains(p + Point{30, 12}) && p.y > 48)
                        c.text(p, std::format("{},{}", x, y), 10, gray);
                }
            for (int n = 0; n < 2; n++) {
                auto p = players[n] + d;
                c.rect({p.x, p.y, 40, 40}, n ? blue : red, 0, view);
            }
        }
        c.rect({0, 0, 800, 48}, ink);
        c.line({400, 0}, {400, 450}, 3, gray);
        c.text({20, 12}, "Player one    /    WASD", 18, paper);
        c.text({420, 12}, "Player two    /    Arrow keys", 18, paper);
    }
    void verify() override {
        Input i = key(SDL_SCANCODE_D);
        i.held.set(SDL_SCANCODE_UP);
        step(i);
        require(players[0] == Point{203, 200} && players[1] == Point{250, 197}, "both controllers");
        require(players[0] + offset(0) == Point{200, 200} && players[1] + offset(1) == Point{600, 200},
                "independent tracking");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_2d_camera_split_screen", demo);
}
