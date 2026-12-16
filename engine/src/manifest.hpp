// SPDX-License-Identifier: Apache-2.0
// Deterministic M2 flat binary manifest reader (zero SQLite, zero filesystem scan).
#pragma once

#include "assets.hpp"
#include <sage2/sage2_gameplay_abi.h>
#include <cstdint>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace sage2 {

inline std::uint64_t manifest_fnv1a(const void* data, std::size_t size,
                                    std::uint64_t seed = 14695981039346656037ULL) noexcept {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::uint64_t h = seed;
    for (std::size_t i = 0; i < size; ++i) {
        h ^= static_cast<std::uint64_t>(bytes[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

struct LoadedManifestItem {
    Sage2ManifestEntry entry{};
    std::string path;
    Sage2AssetHandle handle{SAGE2_INVALID_ASSET};
};

// Reads a cooked flat binary manifest file, validates magic/version/checksum,
// and populates Assets (AssetRegistry + typed AssetPool<T>) with zero SQLite.
inline Result<std::vector<LoadedManifestItem>> load_binary_manifest(
    Assets& assets, std::string_view manifest_path) {
    if (manifest_path.empty()) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    std::ifstream in{std::string{manifest_path}, std::ios::binary};
    if (!in) return std::unexpected(SAGE2_ERROR_NOT_FOUND);

    Sage2ManifestHeader hdr{};
    in.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    if (!in || in.gcount() != static_cast<std::streamsize>(sizeof(hdr))) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    if (std::string_view{hdr.magic, 7} != SAGE2_MANIFEST_MAGIC || hdr.magic[7] != '\0') {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }
    if (hdr.version != SAGE2_MANIFEST_VERSION) {
        return std::unexpected(SAGE2_ERROR_ABI_VERSION);
    }
    if (hdr.entry_count > 1000000u || hdr.string_table_bytes > (64u * 1024u * 1024u)) {
        return std::unexpected(SAGE2_ERROR_BUFFER_SIZE);
    }

    std::vector<Sage2ManifestEntry> entries(hdr.entry_count);
    if (hdr.entry_count > 0) {
        const auto bytes = static_cast<std::streamsize>(entries.size() * sizeof(Sage2ManifestEntry));
        in.read(reinterpret_cast<char*>(entries.data()), bytes);
        if (!in || in.gcount() != bytes) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }

    std::string strings(static_cast<std::size_t>(hdr.string_table_bytes), '\0');
    if (hdr.string_table_bytes > 0) {
        const auto bytes = static_cast<std::streamsize>(hdr.string_table_bytes);
        in.read(strings.data(), bytes);
        if (!in || in.gcount() != bytes) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }

    std::uint64_t check = 14695981039346656037ULL;
    if (!entries.empty()) {
        check = manifest_fnv1a(entries.data(), entries.size() * sizeof(Sage2ManifestEntry), check);
    }
    if (!strings.empty()) {
        check = manifest_fnv1a(strings.data(), strings.size(), check);
    }
    if (check != hdr.content_checksum) {
        return std::unexpected(SAGE2_ERROR_ARGUMENT);
    }

    std::vector<LoadedManifestItem> loaded;
    loaded.reserve(entries.size());
    for (const auto& e : entries) {
        if (static_cast<std::uint64_t>(e.path_offset) + e.path_len > hdr.string_table_bytes) {
            return std::unexpected(SAGE2_ERROR_ARGUMENT);
        }
        std::string asset_path = strings.substr(e.path_offset, e.path_len);
        Sage2AssetHandle handle = SAGE2_INVALID_ASSET;
        if (auto existing = assets.find(e.guid, e.type)) {
            handle = *existing;
        } else {
            const Sage2AssetData data{e.byte_size, e.user_tag};
            auto created = assets.create(e.guid, e.type, data);
            if (!created) return std::unexpected(created.error());
            handle = *created;
        }
        loaded.push_back(LoadedManifestItem{e, std::move(asset_path), handle});
    }
    return loaded;
}

} // namespace sage2
