// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "core.hpp"
namespace sample {
struct Display {
    SDL_DisplayID id{};
    std::string name;
    Rect area{};
    float hz{}, scale = 1;
};
struct Displays {
    std::vector<Display> list{{0, "Display", {0, 0, 1920, 1080}, 60, 1}};
    size_t active{};
    Point pos{};
    void refresh(SDL_Window *window, bool next) {
        if (window) {
            int count{}, x{}, y{};
            auto ids = SDL_GetDisplays(&count);
            auto current = SDL_GetDisplayForWindow(window);
            active = 0;
            list.clear();
            for (int j = 0; ids && j < count; j++) {
                SDL_Rect r{};
                if (!SDL_GetDisplayBounds(ids[j], &r))
                    continue;
                if (ids[j] == current)
                    active = list.size();
                auto mode = SDL_GetCurrentDisplayMode(ids[j]);
                auto name = SDL_GetDisplayName(ids[j]);
                list.push_back({ids[j],
                                name ? name : "Display",
                                {float(r.x), float(r.y), float(r.w), float(r.h)},
                                mode ? mode->refresh_rate : 0,
                                SDL_GetDisplayContentScale(ids[j])});
            }
            SDL_free(ids);
            if (list.empty())
                list.emplace_back(Display{0, "Unavailable", {0, 0, 800, 450}});
            SDL_GetWindowPosition(window, &x, &y);
            pos = {float(x), float(y)};
        }
        if (next && list.size() > 1) {
            active = (active + 1) % list.size();
            if (window) {
                auto at = SDL_WINDOWPOS_CENTERED_DISPLAY(list[active].id);
                SDL_SetWindowPosition(window, at, at);
            }
        }
    }
};
inline void fullscreen(SDL_Window *w, bool desktop) {
    if (!w)
        return;
    if (SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN)
        SDL_SetWindowFullscreen(w, false);
    else {
        auto mode = desktop ? nullptr : SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(w));
        SDL_SetWindowFullscreenMode(w, mode);
        SDL_SetWindowFullscreen(w, true);
    }
}
struct Fit {
    Rect dest;
    Point source;
    Point inverse(Point p) const {
        return {(p.x - dest.x) * source.x / dest.w, (p.y - dest.y) * source.y / dest.h};
    }
};
inline Fit fit(Point size, Point game, int mode) {
    float sx = size.x / game.x, sy = size.y / game.y;
    int axis = mode % 3;
    float scale = axis == 1 ? sy : axis == 2 ? sx : std::min(sx, sy);
    if (mode < 3)
        scale = std::max(1.f, std::floor(scale));
    if (axis == 1)
        game.x = std::max(1.f, std::floor(size.x / scale));
    if (axis == 2)
        game.y = std::max(1.f, std::floor(size.y / scale));
    Point d = game * scale;
    return {{(size.x - d.x) / 2, (size.y - d.y) / 2, d.x, d.y}, game};
}
} // namespace sample
