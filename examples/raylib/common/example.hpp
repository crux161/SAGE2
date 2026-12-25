// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <SDL3/SDL_scancode.h>
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <span>
struct SDL_Window;

namespace sample {
struct Point {
    float x{}, y{};
    Point operator+(Point p) const { return {x + p.x, y + p.y}; }
    Point operator-(Point p) const { return {x - p.x, y - p.y}; }
    Point operator*(float k) const { return {x * k, y * k}; }
    float length() const { return std::hypot(x, y); }
    bool operator==(const Point &) const = default;
};
struct Rect {
    float x{}, y{}, w{}, h{};
    bool contains(Point p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
};
constexpr Point center{400, 225};
using Color = std::uint32_t;
constexpr Color paper = 0xf7f8f6, ink = 0x192637, gray = 0x506277, red = 0xcc3852, green = 0x148061,
                blue = 0x2661ce, purple = 0x8053c7, gold = 0xf6bd47, pale = 0xdce4ed;

struct Input {
    std::bitset<SDL_SCANCODE_COUNT> held, pressed, released;
    std::bitset<8> buttons, clicked;
    Point mouse = center, delta{};
    float wheel{}, dt = 1.f / 60;
    bool close{};
    std::string text;
    Point extent{800, 450}, pixels{800, 450};
    std::vector<Point> touches;
    std::vector<std::string> files;
    std::bitset<32> pad, padPressed, padReleased;
    std::array<float, 6> axes{};
    std::string padName;
    bool command() const {
        return held[SDL_SCANCODE_LCTRL] || held[SDL_SCANCODE_RCTRL] || held[SDL_SCANCODE_LGUI] ||
               held[SDL_SCANCODE_RGUI];
    }
};
struct Controls {
    int fps = 60;
    bool resizable{}, relative{}, gamepad{}, rumble{}, background = true;
    int padIndex{};
    bool quit{}, hideCursor{}, editing{};
};
class Canvas {
  public:
    struct Context;
    explicit Canvas(Context &context) : ctx(context) {}
    void rect(Rect r, Color color, float radius = 0, Rect clip = {});
    void circle(Point p, float radius, Color color, Rect clip = {});
    void line(Point a, Point b, float thickness, Color color, float opacity = 1);
    void outline(Rect r, Color color, float thickness = 2);
    void text(Point p, std::string_view str, float size = 20, Color color = ink, bool centered = false);
    float width(std::string_view str, float size);

  private:
    Context &ctx;
};

inline void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

struct Example {
    virtual ~Example() = default;
    Controls controls;
    SDL_Window *native{};
    const char *capturing{};
    virtual void fixture(Input &, unsigned) {}
    virtual bool needsPixels() const { return false; }
    virtual void pixels(unsigned, unsigned, std::span<const uint8_t>) {}
    virtual void log(unsigned, std::string_view) {}
    virtual bool customLog() const { return false; }
    virtual void update(const Input &) {}
    virtual void draw(Canvas &) const = 0;
    virtual void verify() = 0;
    virtual void closeRequested() { controls.quit = true; }
    void step(const Input &input) {
        if (input.close || input.pressed[SDL_SCANCODE_ESCAPE])
            closeRequested();
        update(input);
    }
};
int run(int argc, char **argv, const char *title, Example &app);
} // namespace sample
