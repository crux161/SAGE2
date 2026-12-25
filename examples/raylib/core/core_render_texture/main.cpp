// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_render_texture.c (914034f1880b).
// Copyright (c) 2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "raster.hpp"

using namespace sample;

struct Demo final : Example {
    Point p{150, 150}, speed{5, 4};
    float angle{};
    void update(const Input &) override {
        p = p + speed;
        if (p.x >= 280 || p.x <= 20)
            speed.x = -speed.x;
        if (p.y >= 280 || p.y <= 20)
            speed.y = -speed.y;
        angle = std::fmod(angle + .5f, 360.f);
    }
    Raster texture() const {
        Raster target(300, 300);
        target.fill([&](Point uv) {
            if (uv.x < 20 && uv.y < 20)
                return red;
            if ((p - uv).length() <= 20)
                return Color(0x8c163d);
            return pale;
        });
        return target;
    }
    Point source(Point dest) const { return rotate(dest - center, -angle * rad) + Point{150, 150}; }
    void draw(Canvas &c) const override {
        auto target = texture();
        Raster screen;
        screen.fill([&](Point uv) { return target.sample(source(uv * 2.5f)); });
        screen.show(c);
        c.text({18, 18}, std::format("300 x 300 offscreen target     /     {:.1f} deg", angle), 15);
    }
    void verify() override {
        for (int i = 0; i < 26; i++)
            step({});
        require(speed.x == -5 && p.x == 280, "target boundary");
        auto target = texture();
        require(target.at(1, 1) == red && target.sample(source(center)) == pale, "origin marker");
        angle = 90;
        require((source(center + Point{10, 0}) - Point{150, 140}).length() < .01f, "inverse rotation");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_render_texture", demo);
}
