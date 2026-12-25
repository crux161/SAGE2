// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "core.hpp"
namespace sample {
constexpr float rad = .01745329252f;
inline Point rotate(Point p, float a) {
    return {std::cos(a) * p.x - std::sin(a) * p.y, std::sin(a) * p.x + std::cos(a) * p.y};
}
// A small CPU render target for the examples. Emit horizontal runs through the
// vector ABI so even two independent views fit the engine's 65,536 shape budget.
struct Raster {
    int w, h;
    std::vector<Color> data;
    Raster(int width = 320, int height = 180, Color fill = paper)
        : w(width), h(height), data(w * h, fill) {}
    Color &at(int x, int y) { return data[y * w + x]; }
    Color sample(Point p, Color outside = paper) const {
        if (p.x < 0 || p.x >= w || p.y < 0 || p.y >= h)
            return outside;
        return data[int(p.y) * w + int(p.x)];
    }
    template <class F> void fill(F colorAt) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                at(x, y) = colorAt(Point{x + .5f, y + .5f});
    }
    void show(Canvas &c, Rect dest = {0, 0, 800, 450}) const {
        float dx = dest.w / w, dy = dest.h / h;
        c.rect(dest, paper);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w;) {
                int end = x + 1;
                Color col = data[y * w + x];
                while (end < w && data[y * w + end] == col)
                    ++end;
                if (col != paper)
                    c.rect(
                        {dest.x + dx * x - .45f, dest.y + dy * y - .45f, (end - x) * dx + .9f, dy + .9f},
                        col, 0, dest);
                x = end;
            }
        }
    }
};
} // namespace sample
