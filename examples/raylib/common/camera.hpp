// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "raster.hpp"
namespace sample {
struct Vec {
    float x{}, y{}, z{};
    Vec operator+(Vec v) const { return {x + v.x, y + v.y, z + v.z}; }
    Vec operator-(Vec v) const { return {x - v.x, y - v.y, z - v.z}; }
    Vec operator*(float t) const { return {x * t, y * t, z * t}; }
    float dot(Vec v) const { return x * v.x + y * v.y + z * v.z; }
    float len() const { return std::sqrt(dot(*this)); }
    Vec unit() const { return *this * (1 / std::max(.000001f, len())); }
};
struct Ray {
    Vec start, dir;
};
struct Box {
    Vec center, half;
    Color color;
    // Intersect three slabs. Directions need not be normalized. Return the
    // same forward-depth parameter used by the camera and the visible face.
    float hit(Ray r, int &face) const {
        float near = .01f, far = 1e6f;
        auto slab = [&](float p, float d, float h, int side) {
            if (std::abs(d) < 1e-7f)
                return std::abs(p) <= h;
            float a = (-h - p) / d, b = (h - p) / d;
            if (a > b)
                std::swap(a, b);
            if (a > near) {
                near = a;
                face = side;
            }
            far = std::min(b, far);
            return far >= near;
        };
        Vec p = r.start - center;
        return slab(p.x, r.dir.x, half.x, 0) && slab(p.y, r.dir.y, half.y, 1) &&
                       slab(p.z, r.dir.z, half.z, 2)
                   ? near
                   : -1;
    }
};
struct Camera {
    Vec eye{10, 10, 10};
    float yaw{}, pitch{}, fov = 45, ortho{};
    Camera(Vec pos = {10, 10, 10}, Vec target = {}, float field = 45) : eye(pos), fov(field) {
        aim(target);
    }
    void aim(Vec target) {
        auto v = target - eye;
        yaw = std::atan2(v.x, -v.z);
        pitch = std::atan2(v.y, std::hypot(v.x, v.z));
    }
    Vec flat() const { return {std::sin(yaw), 0, -std::cos(yaw)}; }
    Vec right() const { return {std::cos(yaw), 0, std::sin(yaw)}; }
    Vec forward() const { return flat() * std::cos(pitch) + Vec{0, std::sin(pitch), 0}; }
    Vec up() const { return flat() * -std::sin(pitch) + Vec{0, std::cos(pitch), 0}; }
    void look(const Input &i) {
        yaw += i.delta.x * .003f + .03f * (i.held[SDL_SCANCODE_RIGHT] - i.held[SDL_SCANCODE_LEFT]);
        pitch = std::clamp(pitch - i.delta.y * .003f +
                               .03f * (i.held[SDL_SCANCODE_UP] - i.held[SDL_SCANCODE_DOWN]),
                           -1.55f, 1.55f);
    }
    void fly(const Input &i, bool walk = false) {
        look(i);
        auto d = direction(i);
        eye = eye + (right() * d.x - (walk ? flat() : forward()) * d.y) * (6 * i.dt);
        if (!walk)
            eye = eye +
                  Vec{0, float(i.held[SDL_SCANCODE_SPACE] - i.held[SDL_SCANCODE_LCTRL]) * 6 * i.dt, 0} +
                  forward() * i.wheel;
    }
};
// Pixel coordinates use a top-left origin. One basis handles picking,
// projecting labels, orthographic views and the stereo pair.
struct Lens {
    Vec eye, x, y, z;
    float focal;
    Point mid;
    bool parallel;
    Lens(const Camera &c, float width = 800, float height = 450)
        : eye(c.eye), x(c.right()), y(c.up()), z(c.forward()),
          focal(height / (c.ortho ? c.ortho : 2 * std::tan(c.fov * rad * .5f))),
          mid{width / 2, height / 2}, parallel(c.ortho > 0) {}
    Point project(Vec p) const {
        Vec d = p - eye;
        float k = parallel ? focal : focal / std::max(.001f, d.dot(z));
        return mid + Point{d.dot(x), -d.dot(y)} * k;
    }
    Ray ray(Point p) const {
        auto uv = (p - mid) * (1 / focal);
        auto offset = x * uv.x - y * uv.y;
        return parallel ? Ray{eye + offset, z} : Ray{eye, z + offset};
    }
};
inline Color shade(Color c, int side) {
    if (side == 1)
        return c;
    unsigned k = side == 0 ? 168 : 213;
    return (((c & 0xff00ff) * k >> 8) & 0xff00ff) | (((c & 0xff00) * k >> 8) & 0xff00);
}
// Cull each box against its projected bounds before testing depth. Boxes
// crossing the eye plane need the full viewport, including the near corners.
inline Raster scene(const Camera &camera, std::span<const Box> boxes, float grid = 5, int width = 320) {
    Raster image(width, 180);
    Lens lens(camera, width, 180);
    std::vector<float> depth(width * 180, 1e6f);
    for (int j = 0; j < 180; j++)
        for (int i = 0; i < width; i++) {
            auto ray = lens.ray({i + .5f, j + .5f});
            if (std::abs(ray.dir.y) < 1e-6f)
                continue;
            float t = -ray.start.y / ray.dir.y;
            auto p = ray.start + ray.dir * t;
            if (t <= .01f || std::abs(p.x) > grid || std::abs(p.z) > grid)
                continue;
            float edge = std::min(std::abs(p.x - std::round(p.x)), std::abs(p.z - std::round(p.z)));
            image.at(i, j) = edge < std::min(.08f, t * .0025f) ? 0xa5b6ca : pale;
        }
    for (auto &box : boxes) {
        int left = width, top = 180, right = 0, bottom = 0;
        bool front = false, back = false;
        for (int corner = 0; corner < 8; corner++) {
            Vec v = box.center + Vec{corner & 1 ? box.half.x : -box.half.x,
                                     corner & 2 ? box.half.y : -box.half.y,
                                     corner & 4 ? box.half.z : -box.half.z};
            if ((v - camera.eye).dot(lens.z) < .01f) {
                back = true;
                continue;
            }
            front = true;
            auto p = lens.project(v);
            left = std::min(left, int(p.x));
            top = std::min(top, int(p.y));
            right = std::max(right, int(p.x) + 1);
            bottom = std::max(bottom, int(p.y) + 1);
        }
        if (!front)
            continue;
        if (back) {
            left = top = 0;
            right = width;
            bottom = 180;
        }
        for (int j = std::max(top, 0); j < std::min(bottom, 180); ++j)
            for (int i = std::max(left, 0); i < std::min(width, right); ++i) {
                int side = 0;
                float t = box.hit(lens.ray({i + .5f, j + .5f}), side);
                auto &nearest = depth[j * width + i];
                if (t > 0 && t < nearest) {
                    nearest = t;
                    image.at(i, j) = shade(box.color, side);
                }
            }
    }
    return image;
}
inline void cube(Canvas &c, const Camera &camera) {
    Box b{{}, {1, 1, 1}, red};
    scene(camera, {&b, 1}).show(c);
}
inline void caption(Canvas &c, std::string_view title) {
    c.rect({0, 0, 800, 48}, ink);
    c.text({22, 12}, title, 18, paper);
}
} // namespace sample
