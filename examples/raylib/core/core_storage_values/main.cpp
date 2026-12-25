// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_storage_values.c (914034f1880b).
// Copyright (c) 2015-2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "files.hpp"
#include <random>

using namespace sample;

struct Demo final : Example {
    std::mt19937 rng{std::random_device{}()};
    std::array<int32_t, 2> values{};
    std::string status = "Generate scores with R";
    bool load(std::istream &file) {
        decltype(values) next{};
        if (!file.read(reinterpret_cast<char *>(next.data()), sizeof(next)))
            return false;
        values = next;
        return true;
    }
    bool save(std::ostream &file) const {
        return bool(file.write(reinterpret_cast<const char *>(values.data()), sizeof(values)).flush());
    }
    void fixture(Input &i, unsigned n) override {
        if (n == 0)
            i = key(SDL_SCANCODE_R);
    }
    void update(const Input &i) override {
        if (i.pressed[SDL_SCANCODE_R]) {
            values = {std::uniform_int_distribution<>(1000, 2000)(rng),
                      std::uniform_int_distribution<>(2000, 4000)(rng)};
            status = "New values";
        }
        if (i.pressed[SDL_SCANCODE_RETURN]) {
            std::ofstream file(dataPath("storage.data"), std::ios::binary);
            status = save(file) ? "Saved" : "Write failed";
        }
        if (i.pressed[SDL_SCANCODE_SPACE]) {
            std::ifstream file(dataPath("storage.data"), std::ios::binary);
            status = load(file) ? "Loaded" : "Missing or truncated save";
        }
    }
    void draw(Canvas &c) const override {
        heading(c, "Persistent values", "R   Generate      Enter   Save both slots      Space   Load");
        c.text({180, 160}, std::format("Score          {}", values[0]), 32, blue);
        c.text({180, 224}, std::format("High score   {}", values[1]), 32, green);
        c.text({180, 322}, status, 18, gray);
    }
    void verify() override {
        step(key(SDL_SCANCODE_R));
        auto old = values;
        std::stringstream data;
        require(save(data), "write");
        values = {};
        require(load(data) && values == old && old[1] >= 2000, "two slots");
        std::istringstream bad("abc");
        require(!load(bad) && values == old, "atomic load");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_storage_values", demo);
}
