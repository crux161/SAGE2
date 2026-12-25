// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_drop_files.c (914034f1880b).
// Copyright (c) 2015-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

using namespace sample;

struct Demo final : Example {
    std::vector<std::string> files;
    int first{};
    void update(const Input &i) override {
        for (auto &file : i.files) {
            if (files.size() == 4096)
                break;
            files.push_back(file);
        }
        if (!i.files.empty())
            first = int(files.size()) - 10;
        first = std::clamp(first - int(i.wheel), 0, std::max(0, int(files.size()) - 10));
    }
    void fixture(Input &i, unsigned n) override {
        if (n == 1)
            i.files = {"sample/scene.gltf", "sample/materials.json"};
    }
    void draw(Canvas &c) const override {
        heading(c, "Drop files here", std::format("{} paths     /     Scroll to browse", files.size()));
        for (int j = first; j < std::min(first + 10, int(files.size())); ++j) {
            float y = 100 + 32 * (j - first);
            if (j % 2 == 0)
                c.rect({20, y, 760, 32}, pale);
            auto path = files[j];
            if (path.size() > 76)
                path = "..." + path.substr(path.size() - 73);
            c.text({32, y + 5}, std::format("{}    {}", j + 1, path), 16);
        }
    }
    void verify() override {
        Input i;
        i.files = {"a", "b"};
        step(i);
        i.files.assign(4100, "c");
        step(i);
        require(files.size() == 4096 && files[1] == "b" && first == 4086, "bounded drop queue");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_drop_files", demo);
}
