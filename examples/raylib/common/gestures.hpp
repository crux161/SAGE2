// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "core.hpp"
#include <deque>

namespace sample {
struct Gesture {
    Point start{}, p{}, vector{}, axis{};
    float held{}, sinceTap = 10, distance{};
    bool active{}, pair{};
    std::string name;
    void track(const Input &i) {
        name.clear();
        sinceTap += i.dt;
        if (i.touches.size() >= 2) {
            p = i.touches[0];
            axis = i.touches[1] - p;
            float gap = axis.length();
            if (pair && std::abs(distance - gap) > 1)
                name = gap > distance ? "Pinch out" : "Pinch in";
            distance = gap;
            pair = true;
            active = false;
            return;
        }
        pair = false;
        if (!i.touches.empty() || i.buttons[1] || i.clicked[1]) {
            p = i.touches.empty() ? i.mouse : i.touches[0];
            if (!active) {
                start = p;
                active = true;
                held = 0;
            }
            vector = p - start;
            held += i.dt;
            if (vector.length() > 8)
                name = "Drag";
            else if (held > .45f)
                name = "Hold";
        } else if (active) {
            active = false;
            if (held < .45f && vector.length() > 48) {
                if (std::abs(vector.x) > std::abs(vector.y))
                    name = vector.x > 0 ? "Swipe right" : "Swipe left";
                else
                    name = vector.y > 0 ? "Swipe down" : "Swipe up";
            } else if (held < .45f && vector.length() <= 8) {
                name = sinceTap < .32f ? "Double tap" : "Tap";
                sinceTap = 0;
            }
        }
    }
    void draw(Canvas &c) const {
        if (pair) {
            c.line(p, p + axis, 4, blue);
            c.circle(p + axis, 22, green);
        }
        if (active)
            c.line(start, p, 4, red);
        if (active || pair)
            c.circle(p, 22, blue);
    }
    static void simulate(Input &in, unsigned n) {
        if (n % 30 < 20)
            in.touches = {{310.f + 12 * (n % 30), 230}};
    }
};
} // namespace sample
