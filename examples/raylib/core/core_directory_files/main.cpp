// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_directory_files.c (914034f1880b).
// Example contributed by Hugo ARNAL (@hugoarnal) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Hugo ARNAL (@hugoarnal)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "files.hpp"

using namespace sample;

namespace fs = std::filesystem;
struct Demo final : Example {
    fs::path cwd;
    std::vector<fs::path> entries;
    std::string status;
    int first{};
    Demo() { browse(fs::current_path()); }
    static bool allowed(const fs::path &path, bool dir) {
        return dir || path.extension() == ".c" || path.extension() == ".png";
    }
    void browse(fs::path path) {
        std::error_code ec;
        std::vector<fs::path> next;
        for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e;
            auto p = it->path();
            if (allowed(p, it->is_directory(e)))
                next.push_back(p);
        }
        if (ec) {
            status = ec.message();
            return;
        }
        cwd = path;
        entries = std::move(next);
        std::ranges::sort(entries);
        first = 0;
        status.clear();
    }
    void update(const Input &i) override {
        first = std::clamp(first - int(i.wheel), 0, std::max(0, int(entries.size()) - 10));
        if (clicked(i, {20, 16, 70, 34}) || i.pressed[SDL_SCANCODE_BACKSPACE])
            browse(cwd.parent_path());
        else if (clicked(i, {20, 80, 760, 320})) {
            size_t j = first + int((i.mouse.y - 80) / 32);
            std::error_code ec;
            if (j < entries.size()) {
                if (fs::is_directory(entries[j], ec))
                    browse(entries[j]);
                else
                    status = entries[j].filename().string();
            }
        }
    }
    void draw(Canvas &c) const override {
        button(c, {20, 16, 70, 34}, "Up", true);
        auto path = cwd.string();
        c.text({110, 22}, path.substr(path.size() > 65 ? path.size() - 65 : 0), 17);
        for (int j = first; j < std::min(int(entries.size()), first + 10); j++) {
            float y = 80 + 32 * (j - first);
            if (j % 2 == 0)
                c.rect({20, y, 760, 32}, pale);
            c.text({34, y + 4}, entries[j].filename().string().substr(0, 75), 17);
        }
        c.text({20, 414},
               status.empty() ? std::format("{} entries    /    folders, .png and .c", entries.size())
                              : status,
               17, gray);
    }
    void verify() override {
        require(allowed("dir", true) && allowed("a.c", false) && allowed("b.png", false) &&
                    !allowed("other.cpp", false),
                "file filter");
        auto old = cwd;
        step(key(SDL_SCANCODE_BACKSPACE));
        require(cwd == old.parent_path() && first == 0, "parent traversal");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_directory_files", demo);
}
