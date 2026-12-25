// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_vr_simulator.c (914034f1880b).
// Copyright (c) 2017-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "camera.hpp"

using namespace sample;

struct Demo final : Example {
    Camera camera{{5, 2, 5}, {0, 2, 0}, 60};
    Demo() { controls.relative = controls.hideCursor = true; }
    void update(const Input &i) override { camera.fly(i, true); }
    Camera eye(float sign) const {
        auto e = camera;
        e.eye = e.eye + camera.right() * (sign * .032f);
        return e;
    }
    static Point warp(Point uv, float correction = 1) {
        float r = uv.x * uv.x + uv.y * uv.y;
        return uv * ((1 + .22f * r + .24f * r * r) * correction);
    }
    void draw(Canvas &c) const override {
        for (int k = 0; k < 2; k++) {
            Box b{{}, {1, 1, 1}, red};
            auto view = scene(eye(k ? 1 : -1), {&b, 1}, 20, 160);
            Raster lens(160, 180);
            lens.fill([&](Point p) {
                Point origin{80, 90}, uv = (p - origin) * (1.f / 80);
                auto fetch = [&](float correction) {
                    return view.sample(origin + warp(uv, correction) * 80, ink);
                };
                return (fetch(.996f - .004f * uv.length() * uv.length()) & 0xff0000) |
                       (fetch(1) & 0xff00) | (fetch(1.014f) & 255);
            });
            lens.show(c, {400.f * k, 0, 400, 450});
        }
        caption(c, "Stereo simulator     /     64 mm eye separation     /     WASD and mouse");
    }
    void verify() override {
        require(std::abs((eye(1).eye - eye(-1).eye).len() - .064f) < 1e-5f, "stereo baseline");
        require(warp({}) == Point{} && std::abs(warp({1, 0}).x - 1.46f) < .001f, "radial distortion");
        require(Lens(eye(-1)).project({}).x > Lens(eye(1)).project({}).x, "parallax");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_vr_simulator", demo);
}
