// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_automation_events.c (914034f1880b).
// Example based on 2d_camera_platformer example by arvyy (@arvyy)
// Copyright (c) 2023-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "files.hpp"

using namespace sample;

struct Demo final : Example {
    static constexpr Rect ledges[]{
        {0, 400, 1000, 200}, {300, 200, 400, 10}, {250, 300, 100, 10}, {650, 300, 100, 10}};
    struct Player {
        Point pos{400, 280};
        float speed{}, zoom = 1;
        bool grounded{};
    } player;
    // The .rae text format stores raylib key IDs, independent of SDL scancodes.
    struct Event {
        int frame, type, x, y;
    };
    static constexpr int codes[]{263, 262, 32, 82};
    static constexpr SDL_Scancode keys[]{SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_SPACE,
                                         SDL_SCANCODE_R};
    std::vector<Event> events;
    Input previous;
    bool recording{}, playing{};
    int frame{};
    size_t cursor{};
    std::string message;
    void simulate(const Input &i) {
        if (i.pressed[SDL_SCANCODE_R])
            player = {};
        auto &p = player;
        p.zoom = std::clamp(p.zoom + i.wheel * .05f, .25f, 3.f);
        p.pos.x += direction(i, true).x * 200 / 60;
        if (p.grounded && i.held[SDL_SCANCODE_SPACE])
            p.speed = -350;
        p.grounded = false;
        float y = p.pos.y + p.speed / 60;
        for (auto r : ledges)
            if (p.pos.x >= r.x && p.pos.x <= r.x + r.w && p.pos.y <= r.y && y >= r.y) {
                p.grounded = true;
                y = r.y;
            }
        p.pos.y = y;
        p.speed = p.grounded ? 0 : p.speed + 400.f / 60;
    }
    void record(const Input &i) {
        for (int j = 0; j < 4; j++) {
            auto k = keys[j];
            if (i.held[k] != previous.held[k])
                events.push_back({frame, i.held[k] ? 2 : 1, codes[j], 0});
        }
        if (int(i.wheel))
            events.push_back({frame, 8, 0, int(i.wheel)});
        previous.held = i.held;
    }
    void save(std::ostream &out) const {
        out << "c " << events.size() << '\n';
        for (auto e : events)
            out << std::format("e {} {} {} {} 0 0\n", e.frame, e.type, e.x, e.y);
    }
    bool load(std::istream &in) {
        std::vector<Event> next;
        std::string line;
        int count = -1;
        while (std::getline(in, line)) {
            std::istringstream row(line);
            char kind{};
            if (!(row >> kind) || kind == '#' || kind == '/')
                continue;
            if (kind == 'c') {
                if (!(row >> count) || count < 0 || count > 65536)
                    return false;
                continue;
            }
            Event e{};
            int z, w;
            if (kind != 'e' || !(row >> e.frame >> e.type >> e.x >> e.y >> z >> w) || e.frame < 0 ||
                e.frame > 1000000 || next.size() >= 65536 ||
                (!next.empty() && e.frame < next.back().frame))
                return false;
            next.push_back(e);
        }
        if (next.empty() || int(next.size()) != count)
            return false;
        events = std::move(next);
        return true;
    }
    void play() {
        player = {};
        cursor = 0;
        frame = 0;
        previous = {};
        playing = true;
    }
    void replay() {
        previous.wheel = 0;
        previous.pressed.reset();
        while (cursor < events.size() && events[cursor].frame == frame) {
            auto e = events[cursor++];
            if (e.type == 8)
                previous.wheel = float(e.y);
            if (e.type == 1 || e.type == 2)
                for (int j = 0; j < 4; j++)
                    if (e.x == codes[j]) {
                        auto k = keys[j];
                        if (e.type == 2 && !previous.held[k])
                            previous.pressed.set(k);
                        previous.held[k] = e.type == 2;
                    }
        }
        simulate(previous);
        ++frame;
        playing = cursor < events.size();
    }
    void update(const Input &i) override {
        if (!recording && !i.files.empty()) {
            auto path = std::filesystem::path(i.files.front());
            std::error_code ec;
            if ((path.extension() == ".rae" || path.extension() == ".txt") &&
                std::filesystem::is_regular_file(path, ec) &&
                std::filesystem::file_size(path, ec) < 8 * 1024 * 1024) {
                std::ifstream in(path);
                if (load(in)) {
                    message = "Loaded";
                    play();
                    return;
                }
                message = "Invalid recording";
            }
        }
        if (playing) {
            replay();
            return;
        }
        if (i.pressed[SDL_SCANCODE_S]) {
            if (recording) {
                record({});
                recording = false;
                if (native && !capturing) {
                    std::ofstream file(dataPath("automation.rae"));
                    save(file);
                    message = file.flush() ? "Saved automation.rae" : "Save failed";
                }
            } else {
                player = {};
                events.clear();
                frame = 180;
                previous = {};
                recording = true;
                for (int j = 0; j < 180; j++)
                    simulate({});
            }
            return;
        }
        if (!recording && i.pressed[SDL_SCANCODE_A] && !events.empty()) {
            play();
            return;
        }
        if (recording) {
            if (events.size() > 65526 || frame >= 1000000) {
                recording = false;
                message = "Recording limit";
                return;
            }
            record(i);
            ++frame;
        }
        simulate(i);
    }
    void fixture(Input &i, unsigned n) override {
        if (n == 0)
            i = key(SDL_SCANCODE_S);
        else if (n < 28)
            i = key(SDL_SCANCODE_RIGHT);
        else if (n == 31)
            i = key(SDL_SCANCODE_SPACE);
    }
    void draw(Canvas &c) const override {
        auto z = player.zoom;
        auto bound = [](float p, float half, float size) {
            return 2 * half > size ? size / 2 : std::clamp(p, half, size - half);
        };
        Point focus{bound(player.pos.x, 400 / z, 1000), bound(player.pos.y, 225 / z, 600)};
        auto box = [&](Rect r, Color color) {
            auto p = center + (Point{r.x, r.y} - focus) * z;
            c.rect({p.x, p.y, r.w * z, r.h * z}, color);
        };
        for (auto r : ledges)
            box(r, gray);
        box({player.pos.x - 20, player.pos.y - 40, 40, 40}, red);
        c.rect({0, 0, 800, 72}, ink);
        c.text({18, 9},
               "S   Record / stop     A   Replay     Arrows   Run     Space   Jump     Wheel   Zoom     "
               "R   Reset",
               16, paper);
        c.text({18, 37},
               std::format("{}     Frame {}     {} events",
                           playing     ? "Replaying"
                           : recording ? "Recording"
                                       : message,
                           frame, events.size()),
               18, gold);
    }
    void verify() override {
        step(key(SDL_SCANCODE_S));
        for (int j = 0; j < 12; j++)
            step(key(SDL_SCANCODE_RIGHT));
        step({});
        step(key(SDL_SCANCODE_S));
        auto expected = player.pos;
        std::stringstream data;
        save(data);
        events.clear();
        require(load(data) && events.size() == 2, "event round trip");
        step(key(SDL_SCANCODE_A));
        for (int j = 0; j < 200 && playing; j++)
            step({});
        require(!playing && player.pos == expected, "timed replay");
        std::istringstream bad("c 1\ne -4 2 262 0 0 0");
        require(!load(bad) && events.size() == 2, "bad event list");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_automation_events", demo);
}
