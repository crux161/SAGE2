// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "example.hpp"
#include <SDL3/SDL.h>

namespace sample {
inline Input key(SDL_Scancode code, bool ctrl = false) {
    Input in;
    in.pressed.set(code);
    in.held.set(code);
    in.held.set(SDL_SCANCODE_LCTRL, ctrl);
    return in;
}
inline Point direction(const Input &in, bool arrows = false) {
    auto &h = in.held;
    return {float(h[arrows ? SDL_SCANCODE_RIGHT : SDL_SCANCODE_D] -
                  h[arrows ? SDL_SCANCODE_LEFT : SDL_SCANCODE_A]),
            float(h[arrows ? SDL_SCANCODE_DOWN : SDL_SCANCODE_S] -
                  h[arrows ? SDL_SCANCODE_UP : SDL_SCANCODE_W])};
}
inline void heading(Canvas &c, std::string_view title, std::string_view hint) {
    c.text({24, 18}, title, 26, ink);
    c.text({24, 55}, hint, 17, gray);
}
inline void button(Canvas &c, Rect r, std::string_view label, bool on = false) {
    c.rect(r, on ? blue : pale, 5);
    c.text({r.x + r.w / 2, r.y + r.h / 2 - 11}, label, 17, on ? paper : ink, true);
}
inline bool clicked(const Input &in, Rect r) { return in.clicked[1] && r.contains(in.mouse); }
inline void edit(std::string &buffer, const Input &in, size_t limit) {
    if (in.command())
        return;
    if (in.pressed[SDL_SCANCODE_BACKSPACE] && !buffer.empty()) {
        do {
            auto ch = static_cast<unsigned char>(buffer.back());
            buffer.pop_back();
            if ((ch & 192) != 128)
                break;
        } while (!buffer.empty());
    }
    if (buffer.size() + in.text.size() <= limit)
        buffer += in.text;
}
} // namespace sample
