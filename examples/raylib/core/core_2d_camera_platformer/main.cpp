// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_2d_camera_platformer.c (914034f1880b).
// Example contributed by arvyy (@arvyy) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2019-2025 arvyy (@arvyy)
// Original license notice in ../../LICENSE.
#include "example.hpp"

using namespace sample;

struct Demo final : Example {
    static constexpr Rect ledges[]{
        {0, 400, 1000, 200}, {300, 200, 400, 10}, {250, 300, 100, 10}, {650, 300, 100, 10}};
    enum Mode { centered, clamped, smooth, landing, bounds };
    int mode{};
    Point player{400, 280}, focus = player;
    float speed{}, zoom = 1, landingY{};
    bool grounded{}, settling{};

    void move(const Input &in) {
        player.x += 200 * in.dt * (in.held[SDL_SCANCODE_RIGHT] - in.held[SDL_SCANCODE_LEFT]);
        if (grounded && in.held[SDL_SCANCODE_SPACE])
            speed = -350;
        grounded = false;
        float nextY = player.y + speed * in.dt;
        // Only downward crossings land. Pick the highest crossed platform on a long frame.
        for (auto r : ledges) {
            if (player.x >= r.x && player.x <= r.x + r.w && player.y <= r.y && r.y <= nextY) {
                nextY = r.y;
                grounded = true;
            }
        }
        player.y = nextY;
        speed = grounded ? 0 : speed + 400 * in.dt;
    }
    void follow(float dt) {
        Point diff = player - focus;
        switch (mode) {
        case centered:
            focus = player;
            break;
        case clamped: {
            auto limit = [](float p, float half, float extent) {
                return 2 * half > extent ? extent / 2 : std::clamp(p, half, extent - half);
            };
            focus = {limit(player.x, 400 / zoom, 1000), limit(player.y, 225 / zoom, 600)};
            break;
        }
        case smooth: {
            float distance = diff.length();
            if (distance > 10)
                focus = focus + diff * std::min(1.f, std::max(.8f, 30 / distance) * dt);
            break;
        }
        case landing:
            focus.x = player.x;
            if (settling) {
                focus.y += std::clamp(landingY - focus.y, -700 * dt, 700 * dt);
                settling = std::abs(landingY - focus.y) > .001f;
            } else if (grounded && focus.y != player.y) {
                settling = true;
                landingY = player.y;
            }
            break;
        case bounds:
            focus.x = player.x - std::clamp(diff.x, -80 / zoom, 80 / zoom);
            focus.y = player.y - std::clamp(diff.y, -45 / zoom, 45 / zoom);
            break;
        }
    }
    void update(const Input &in) override {
        move(in);
        zoom = std::clamp(zoom + in.wheel * .05f, .25f, 3.f);
        if (in.pressed[SDL_SCANCODE_R]) {
            player = focus = {400, 280};
            speed = 0;
            zoom = 1;
            grounded = settling = false;
        }
        if (in.pressed[SDL_SCANCODE_C]) {
            mode = (mode + 1) % 5;
            settling = false;
        }
        follow(in.dt);
    }
    void draw(Canvas &c) const override {
        constexpr const char *names[]{"Centered", "Map limits", "Smooth follow", "Level on landing",
                                      "Push bounds"};
        auto box = [&](Rect r, Color color) {
            Point p = center + (Point{r.x, r.y} - focus) * zoom;
            c.rect({p.x, p.y, r.w * zoom, r.h * zoom}, color);
        };
        box({0, 0, 1000, 600}, pale);
        for (auto r : ledges)
            box(r, gray);
        box({player.x - 20, player.y - 40, 40, 40}, red);
        c.circle(center, 4, gold);
        c.rect({0, 0, 800, 52}, ink);
        c.text({18, 14}, std::format("C   {} / 5    {}", mode + 1, names[mode]), 18, paper);
        c.text({780 - 405, 14}, "Arrows   Move     Space   Jump     Wheel   Zoom     R   Reset", 16,
               paper);
    }
    void verify() override {
        for (int i = 0; i < 60; ++i)
            step({});
        require(grounded && player.y == 400 && focus == player, "ground contact");
        Input in;
        in.held.set(SDL_SCANCODE_SPACE);
        step(in);
        require(!grounded && speed < 0, "jump");
        for (int i = 0; i < 120; ++i)
            step({});
        require(grounded && player.y == 400, "landing");
        player = {305, 290};
        speed = 200;
        in = {};
        in.dt = .1f;
        step(in);
        require(player.y == 300, "one-way shelf");
        in.pressed.set(SDL_SCANCODE_C);
        step(in);
        require(focus == Point{400, 300}, "map limit");
        step(in);
        require(focus.x < 400 && focus.x > 305, "smoothing");
        focus.y = 200;
        step(in);
        step({});
        require(focus.y > 200 && focus.y < 300, "landing correction");
        focus = {0, 0};
        step(in);
        require(focus == Point{225, 255}, "push bounds");
        step(in);
        require(mode == centered && focus == player, "cycle");
        in.pressed.reset().set(SDL_SCANCODE_R);
        step(in);
        require(player == Point{400, 280} && !speed && zoom == 1, "reset");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_2d_camera_platformer", demo);
}
