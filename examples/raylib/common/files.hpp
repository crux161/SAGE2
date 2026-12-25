// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "core.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
namespace sample {
inline std::filesystem::path dataPath(const char *name) {
    char *folder = SDL_GetPrefPath("SAGE2", "CoreExamples");
    if (!folder)
        throw std::runtime_error(SDL_GetError());
    auto path = std::filesystem::path(folder) / name;
    SDL_free(folder);
    return path;
}
} // namespace sample
