// SPDX-License-Identifier: Apache-2.0
#include "open_guard.hpp"
#include <algorithm>

namespace sage2::render::fx {
namespace {
thread_local OpenPolicy* active_policy = nullptr;
}

void set_open_policy(OpenPolicy* policy) noexcept { active_policy = policy; }

bool inside_roots(const std::filesystem::path& path, const std::vector<std::filesystem::path>& roots) {
    std::error_code ec;
    const auto real = std::filesystem::canonical(path, ec);
    if (ec) return false;
    return std::any_of(roots.begin(), roots.end(), [&](const std::filesystem::path& root) {
        const auto [end, unused] = std::mismatch(root.begin(), root.end(), real.begin(), real.end());
        return end == root.end();
    });
}

std::FILE* guarded_open(const std::filesystem::path& path) {
    auto* policy = active_policy;
    if (!policy) return nullptr;
    auto refuse = [&](const std::string& why) -> std::FILE* {
        policy->errors += "error: '" + path.string() + "': " + why + "\n";
        return nullptr;
    };
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return nullptr; // the preprocessor reports missing files itself
    if (!inside_roots(path, policy->roots)) return refuse("include is outside the configured effect directories");
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > policy->max_file_bytes) return refuse("file is larger than " + std::to_string(policy->max_file_bytes >> 10) + " KiB");
    if (policy->opened.size() >= policy->max_files) return refuse("more than " + std::to_string(policy->max_files) + " files included");
    if ((policy->total_bytes += size) > policy->max_total_bytes) return refuse("included files exceed the total size limit");
    policy->opened.push_back(path);
#ifdef _WIN32
    return ::_wfopen(path.c_str(), L"rb");
#else
    return std::fopen(path.c_str(), "rb");
#endif
}

} // namespace sage2::render::fx
