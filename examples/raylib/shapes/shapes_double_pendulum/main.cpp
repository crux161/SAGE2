// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_double_pendulum.c (914034f1880b).
// Example contributed by JoeCheong (@Joecheong2006) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 JoeCheong (@Joecheong2006)
// Original license notice in ../../LICENSE.
#include "example.hpp"

#include <deque>
#include <numbers>

using namespace sample;

struct Demo final : Example {
    static constexpr Point pivot{400, 125};
    float a = 170 * std::numbers::pi_v<float> / 180, b{}, wa{}, wb{};
    Point arm(float angle) const { return {150 * std::sin(angle), 150 * std::cos(angle)}; }
    Point end() const { return pivot + arm(a) + arm(b); }
    std::deque<Point> trail{end()};
    void integrate(float h) {
        constexpr float m1 = .2f, m2 = .1f, m = m1 + m2, g = 9.81f, length = 1.5f;
        float d = a - b, s = std::sin(d), c = std::cos(d);
        float denominator = length * (2 * m1 + m2 - m2 * std::cos(2 * d));
        float aa = (-g * (2 * m1 + m2) * std::sin(a) - m2 * g * std::sin(a - 2 * b) -
                    2 * s * m2 * length * (wb * wb + wa * wa * c)) /
                   denominator;
        float ab = 2 * s * (wa * wa * length * m + g * m * std::cos(a) + wb * wb * length * m2 * c) /
                   denominator;
        a += wa * h + .5f * aa * h * h;
        b += wb * h + .5f * ab * h * h;
        wa += aa * h;
        wb += ab * h;
    }
    void update(const Input &in) override {
        float stepSize = std::min(in.dt, .1f) / 30;
        for (int i = 0; i < 30; ++i)
            integrate(stepSize);
        trail.push_back(end());
        if (trail.size() > 550)
            trail.pop_front();
    }
    void draw(Canvas &c) const override {
        c.rect({-1, -1, 802, 452}, ink);
        // Reconstruct the fading path without an off-screen texture.
        float alpha = std::pow(.99f, float(trail.size() - 1));
        for (size_t i = 1; i < trail.size(); ++i) {
            alpha /= .99f;
            c.line(trail[i - 1], trail[i], 4, red, alpha);
        }
        Point joint = pivot + arm(a);
        c.line(pivot, joint, 20, paper);
        c.line(joint, end(), 20, paper);
        c.circle(joint, 5, gray);
        c.circle(pivot, 5, gray);
    }
    void verify() override {
        step({});
        require(wa < 0 && wb < 0 && trail.size() == 2, "initial acceleration");
        for (int i = 0; i < 600; ++i)
            step({});
        require(trail.size() == 550 && std::abs((end() - pivot - arm(a)).length() - 150) < .01f,
                "bounded trail and rigid arms");
        a = b = wa = wb = 0;
        step({});
        require(end() == Point{400, 425} && !wa && !wb, "equilibrium");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_double_pendulum", demo);
}
