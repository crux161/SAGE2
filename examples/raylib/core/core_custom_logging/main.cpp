// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_custom_logging.c (914034f1880b).
// Example contributed by Pablo Marcos Oltra (@pamarcos) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2018-2025 Pablo Marcos Oltra (@pamarcos) and Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include <ctime>
#include <deque>
#include <cstdio>

using namespace sample;

struct Demo final : Example {
    std::deque<std::string> messages;
    bool customLog() const override { return true; }
    void log(unsigned level, std::string_view text) override {
        const char *levels[]{"INFO", "WARN", "ERROR", "DEBUG"};
        auto now = std::time(nullptr);
        char stamp[32]{};
        if (auto local = std::localtime(&now))
            std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", local);
        auto line = std::format("[{}] [{}] {}", stamp, levels[std::min(3u, level)], text);
        std::puts(line.c_str());
        messages.push_back(line);
        if (messages.size() > 9)
            messages.pop_front();
    }
    void update(const Input &i) override {
        if (i.pressed[SDL_SCANCODE_SPACE])
            log(0, "Example event");
    }
    void draw(Canvas &c) const override {
        heading(c, "Custom engine log", "Space   Write a message to the console and the event list");
        float y = 105;
        for (auto &line : messages) {
            c.text({24, y}, line.substr(0, 80), 16);
            y += 32;
        }
    }
    void verify() override {
        log(1, "warning");
        log(2, "error");
        require(messages.front().ends_with("[WARN] warning") &&
                    messages.back().ends_with("[ERROR] error"),
                "severity routing");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_custom_logging", demo);
}
