// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "raster.hpp"
#include <array>
#include <ctime>
#include <deque>
#include <random>
namespace sample {
using Path = std::vector<Point>;
inline std::tm wallClock() {
    auto t = std::time(nullptr);
    return *std::localtime(&t);
}
inline Point polar(float degrees, float r = 1) {
    return {r * std::cos(degrees * rad), r * std::sin(degrees * rad)};
}
inline float degrees(Point v) { return std::atan2(v.y, v.x) / rad; }
inline float wrap(float a) { return a - 360 * std::floor(a / 360); }
inline float cross(Point a, Point b) { return a.x * b.y - a.y * b.x; }
inline float dot(Point a, Point b) { return a.x * b.x + a.y * b.y; }
inline Point unit(Point v) { return v * (1 / std::max(.00001f, v.length())); }
inline Point mix(Point a, Point b, float t) { return a + (b - a) * t; }
inline Color rgb(float r, float g, float b) {
    auto channel = [](float v) { return Color(std::clamp(v, 0.f, 255.f) + .5f); };
    return channel(r) << 16 | channel(g) << 8 | channel(b);
}
inline Color blend(Color a, Color b, float t) {
    auto channel = [&](int shift) {
        return std::lerp(float((a >> shift) & 255), float((b >> shift) & 255), t);
    };
    return rgb(channel(16), channel(8), channel(0));
}
inline Color hsv(float hue, float saturation = 1, float value = 1) {
    auto channel = [&](float n) {
        float k = std::fmod(n + wrap(hue) / 60, 6.f);
        return 255 * value * (1 - saturation * std::clamp(std::min(k, 4 - k), 0.f, 1.f));
    };
    return rgb(channel(5), channel(3), channel(1));
}
inline void banner(Canvas &c, std::string_view title) {
    c.rect({0, 0, 800, 46}, ink);
    c.text({20, 12}, title, 17, paper);
}
inline Input click(Point p, int button = 1) {
    Input in;
    in.mouse = p;
    in.clicked.set(button);
    in.buttons.set(button);
    return in;
}
inline void stroke(Canvas &c, std::span<const Point> path, Color color, float thickness = 2,
                   bool close = false, float alpha = 1) {
    if (path.size() < 2 || thickness <= 0)
        return;
    for (size_t i = 1; i < path.size(); ++i)
        c.line(path[i - 1], path[i], thickness, color, alpha);
    if (close)
        c.line(path.back(), path.front(), thickness, color, alpha);
}
// Even-odd scan conversion. Horizontal runs handle concave contours and holes
// without a triangle API. Sample at pixel centers and clip before submission.
inline void fill(Canvas &c, std::span<const Point> path, Color color) {
    if (path.size() < 3)
        return;
    float lo = 450, hi = 0;
    for (auto p : path) {
        lo = std::min(lo, p.y);
        hi = std::max(hi, p.y);
    }
    std::vector<float> hits;
    hits.reserve(path.size());
    for (float y = std::max(0.f, std::floor(lo)) + .5f; y < std::min(hi, 450.f); y++) {
        hits.clear();
        Point a = path.back();
        for (auto b : path) {
            if ((a.y > y) != (b.y > y))
                hits.push_back(a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y));
            a = b;
        }
        std::sort(hits.begin(), hits.end());
        for (size_t j = 1; j < hits.size(); j += 2) {
            float x = std::max(0.f, hits[j - 1]), end = std::min(800.f, hits[j]);
            if (end > x)
                c.rect({x, y - 1, end - x, 2}, color);
        }
    }
}
inline Path arc(Point p, float r, float a, float b, int n) {
    Path result;
    for (int j = 0; j <= n; j++)
        result.push_back(p + polar(std::lerp(a, b, float(j) / n), r));
    return result;
}
inline Path polygon(Point p, float radius, int sides, float offset = 0) {
    auto path = arc(p, radius, offset, offset + 360, std::max(3, sides));
    path.pop_back();
    return path;
}
inline void ring(Canvas &c, Point p, float r, float width, Color color) {
    if (r > 0 && width > 0)
        stroke(c, arc(p, r, 0, 360, 96), color, width);
}
inline Path rounded(Rect rect, float factor, int n) {
    float r = std::min(rect.w, rect.h) * .5f * std::clamp(factor, 0.f, 1.f);
    Point centers[]{{rect.x + rect.w - r, rect.y + r},
                    {rect.x + rect.w - r, rect.y + rect.h - r},
                    {rect.x + r, rect.y + rect.h - r},
                    {rect.x + r, rect.y + r}};
    Path result;
    for (int j = 0; j < 4; j++) {
        auto corner = arc(centers[j], r, 90.f * (j - 1), 90.f * j, n < 4 ? 16 : n);
        result.insert(result.end(), corner.begin(), corner.end());
    }
    return result;
}
inline Path sector(Point p, float inner, float outer, float a, float b, int count) {
    if (inner > outer)
        std::swap(inner, outer);
    if (a > b)
        std::swap(a, b);
    if (a == b || outer <= 0)
        return {};
    // More than a turn has the same filled coverage as a full circle.
    if (b - a > 360)
        b = a + 360;
    if (count < std::ceil((b - a) / 90))
        count = std::max(2, int(std::ceil((b - a) / 4)));
    auto path = arc(p, outer, a, b, count);
    if (inner > 0) {
        auto inside = arc(p, inner, b, a, count);
        path.insert(path.end(), inside.begin(), inside.end());
    } else
        path.push_back(p);
    return path;
}
inline void dashed(Canvas &c, Point start, Point end, float dash, float gap, Color color,
                   float width = 2) {
    auto delta = end - start;
    float length = delta.length();
    auto dir = unit(delta);
    for (float x = 0; x < length; x += dash + gap)
        c.line(start + dir * x, start + dir * std::min(x + dash, length), width, color);
}
// A slider with equal bounds is a checkbox. Capture drags by row until release.
struct Panel {
    struct Item {
        std::string_view name;
        float value, min{}, max{};
        bool integral{};
    };
    std::vector<Item> items;
    int active = -1;
    Panel(std::initializer_list<Item> initial) : items(initial) {}
    float operator[](size_t j) const { return items[j].value; }
    void update(const Input &i) {
        if (i.clicked[1] || !i.buttons[1])
            active = -1;
        if (i.clicked[1] && i.mouse.x >= 534 && i.mouse.x <= 780 && i.mouse.y >= 51) {
            auto n = size_t((i.mouse.y - 51) / 38);
            if (n < items.size()) {
                auto &v = items[n];
                if (v.min == v.max)
                    v.value = !v.value;
                else
                    active = int(n);
            }
        }
        if (active >= 0) {
            auto &v = items[active];
            v.value = std::lerp(v.min, v.max, std::clamp((i.mouse.x - 544) / 226, 0.f, 1.f));
            if (v.integral)
                v.value = std::round(v.value);
        }
    }
    void draw(Canvas &c, std::string_view title) const {
        c.rect({521, 0, 279, 450}, ink);
        c.text({542, 12}, title, 21, paper);
        float y = 52;
        for (auto &v : items) {
            if (v.min == v.max) {
                c.rect({543, y + 6, 17, 17}, v.value ? gold : gray, 4);
                if (v.value)
                    c.circle({551, y + 14}, 3, ink);
                c.text({572, y + 4}, v.name, 16, paper);
            } else {
                c.text({543, y}, v.name, 15, paper);
                c.text({746, y},
                       v.integral ? std::format("{:.0f}", v.value) : std::format("{:.2f}", v.value), 14,
                       gold, true);
                float width = 226 * (v.value - v.min) / (v.max - v.min);
                c.rect({544, y + 25, 226, 3}, gray);
                c.rect({544, y + 25, width, 3}, gold);
                c.circle({544 + width, y + 26}, 5, paper);
            }
            y += 38;
        }
    }
};
} // namespace sample
