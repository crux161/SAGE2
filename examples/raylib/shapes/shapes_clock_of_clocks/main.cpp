// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_clock_of_clocks.c (914034f1880b).
// Example contributed by JP Mortiboys (@themushroompirates) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 JP Mortiboys (@themushroompirates)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    // The original 4 x 6 dial layouts encoded as indices into the hand pairs.
    static constexpr std::string_view digits[]{"044150155555555553253442", "041631566556655602313442",
                                               "044134150425504253413442", "044134150425341504253442",
                                               "010155555325341566556632", "044150425341341504253442",
                                               "044150425341501553253442", "044134156655665566556632",
                                               "044150155325501553253442", "044150155325341504253442"};
    static constexpr Point pairs[]{{0, 90},  {90, 180}, {180, 270}, {0, 270},
                                   {0, 180}, {90, 270}, {135, 135}};
    std::array<Point, 144> start{}, goal{}, hands{};
    bool twelve{};
    float phase{};
    std::string shown;
    void set(int h, int m, int s, float dt) {
        auto time = std::format("{:02}{:02}{:02}", twelve ? h % 12 : h, m, s);
        if (twelve && time[0] == '0')
            time[0] = ' ';
        if (time != shown) {
            shown = time;
            phase = 0;
            for (size_t j = 0; j < hands.size(); j++) {
                char digit = time[j / 24];
                goal[j] = pairs[digit == ' ' ? 6 : digits[digit - '0'][j % 24] - '0'];
                start[j] = hands[j];
                if (start[j].x > goal[j].x)
                    start[j].x -= 360;
                if (start[j].y > goal[j].y)
                    start[j].y -= 360;
            }
        }
        phase = std::min(1.f, phase + dt * 2);
        for (size_t j = 0; j < hands.size(); j++)
            hands[j] = mix(start[j], goal[j], phase);
    }
    void update(const Input &i) override {
        if (i.pressed[SDL_SCANCODE_SPACE])
            twelve = !twelve;
        auto t = wallClock();
        set(t.tm_hour, t.tm_min, t.tm_sec, i.dt);
    }
    void draw(Canvas &c) const override {
        c.rect({0, 0, 800, 450}, ink);
        c.text({400, 58}, twelve ? "12 HOUR    /    SPACE to switch" : "24 HOUR    /    SPACE to switch",
               17, paper, true);
        for (int j = 0; j < 144; j++) {
            Point p{32.f + 30 * (4 * (j / 24) + j % 4) + 23 * (j / 48), 158.f + 30 * (j % 24 / 4)};
            c.circle(p, 12, 0x27374a);
            c.line(p, p + polar(hands[j].x, 15), 3, gold);
            c.line(p, p + polar(hands[j].y, 14), 3, gold);
        }
    }
    void verify() override {
        set(13, 20, 59, .25);
        require(shown == "132059" && hands[0].y == 45, "half turn interpolation");
        set(13, 20, 59, .25);
        require(hands == goal, "settled digits");
        step(key(SDL_SCANCODE_SPACE));
        set(13, 21, 0, .5);
        require(shown == " 12100" && hands[0] == pairs[6], "leading blank");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_clock_of_clocks", demo);
}
