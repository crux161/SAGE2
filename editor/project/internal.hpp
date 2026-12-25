// SPDX-License-Identifier: MPL-2.0
// File helpers shared by the sources of sage2_project only.
#pragma once
#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace sage2::project::detail {
std::string utf8(const std::filesystem::path& path);
std::filesystem::path from_utf8(std::string_view text);
std::expected<std::string, std::string> read_file(const std::filesystem::path& path, std::uintmax_t limit);
bool write_file(const std::filesystem::path& path, std::string_view text);
bool inside(const std::filesystem::path& root, const std::filesystem::path& path);
struct TemporaryDirectory {
    std::filesystem::path path;
    ~TemporaryDirectory();
};
} // namespace sage2::project::detail
