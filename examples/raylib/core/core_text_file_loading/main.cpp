// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_text_file_loading.c (914034f1880b).
// Example contributed by Aanjishnu Bhattacharyya (@NimComPoo-04) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 0 Aanjishnu Bhattacharyya (@NimComPoo-04)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "files.hpp"

using namespace sample;

struct Demo final : Example {
    std::vector<std::string> lines;
    float scroll{};
    Demo() {
        std::ifstream file(SAMPLE_TEXT);
        read(file);
    }
    void read(std::istream &file) {
        lines.clear();
        scroll = 0;
        std::string line;
        while (lines.size() < 10000 && std::getline(file, line)) {
            std::istringstream words(line);
            std::string word, row;
            while (words >> word) {
                if (!row.empty() && row.size() + word.size() >= 76) {
                    lines.push_back(row);
                    row.clear();
                }
                if (!row.empty())
                    row += " ";
                row += word;
            }
            lines.push_back(row);
        }
    }
    float limit() const { return std::max(0.f, lines.size() * 28.f - 364); }
    void update(const Input &i) override {
        if (!i.files.empty()) {
            std::error_code ec;
            auto path = i.files.front();
            if (std::filesystem::is_regular_file(path, ec) &&
                std::filesystem::file_size(path, ec) < 1000000) {
                std::ifstream file(path);
                if (file)
                    read(file);
            }
        }
        scroll = std::clamp(scroll - i.wheel * 27, 0.f, limit());
    }
    void draw(Canvas &c) const override {
        c.text({22, 19},
               std::format("Text file    /    {} lines       Wheel to scroll or drop a text file",
                           lines.size()),
               20);
        float h = 364 * 364 / (364 + limit());
        c.rect({782, 64 + scroll * 364 / (364 + limit()), 6, h}, red, 3);
        for (size_t j = int(scroll / 28); j < lines.size() && 28 * j < scroll + 364; ++j)
            c.text({22, 64 + 28 * j - scroll}, lines[j].substr(0, 80), 16);
    }
    void verify() override {
        require(limit() > 0, "read example guide");
        Input i;
        i.wheel = -10000;
        step(i);
        require(scroll == limit(), "scroll end");
        std::istringstream text("one\n\nthree");
        read(text);
        require(lines.size() == 3 && lines[1].empty() && limit() == 0, "short file");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_text_file_loading", demo);
}
