// SPDX-License-Identifier: Apache-2.0
// The vendored ReShade preprocessor opens includes itself and offers no callback. This header is
// force-included into that one source file, so every open goes through the policy below.
#pragma once
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace sage2::render::fx {

struct OpenPolicy {
    std::vector<std::filesystem::path> roots; // canonical directories
    std::uint64_t max_file_bytes{2u << 20}, max_total_bytes{16u << 20};
    std::uint32_t max_files{128}; // recursion is rejected upstream, so this also bounds include depth
    std::uint64_t total_bytes{};
    std::vector<std::filesystem::path> opened;
    std::string errors;
};

// True when the canonical form of `path` (links resolved) lies below one of the canonical roots.
[[nodiscard]] bool inside_roots(const std::filesystem::path& path, const std::vector<std::filesystem::path>& roots);
// Applies to the calling thread until cleared with nullptr. Without a policy every open fails.
void set_open_policy(OpenPolicy* policy) noexcept;
[[nodiscard]] std::FILE* guarded_open(const std::filesystem::path& path);

} // namespace sage2::render::fx

#ifdef SAGE2_FX_GUARD_OPENS
#undef fopen
#define fopen(path, mode) ::sage2::render::fx::guarded_open(path)
#undef _wfsopen
#define _wfsopen(path, mode, share) ::sage2::render::fx::guarded_open(path)
#endif
