// SPDX-License-Identifier: MPL-2.0
// Editor-only SQLite Asset Database & deterministic flat binary manifest cooker.
// Never linked by sage2_engine or sage2_player.
#pragma once

#include <sage2/sage2_gameplay_abi.h>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

struct sqlite3;

namespace sage2::assetdb {

struct AssetRecord {
    Sage2AssetGuid guid{};
    std::string logical_path;
    std::string source_path;
    Sage2AssetType type{SAGE2_ASSET_MESH};
    std::string content_hash;
    std::uint64_t byte_size{};
    std::uint64_t user_tag{};
    bool dirty{true};
};

struct ReimportReport {
    std::uint32_t scanned{};
    std::uint32_t changed{};
    std::uint32_t invalidated_dependents{};
};

struct CookReport {
    std::uint32_t entry_count{};
    std::uint64_t content_checksum{};
    std::uint64_t manifest_bytes{};
};

// Deterministic durable 64-bit GUID derived from normalized logical asset path.
[[nodiscard]] Sage2AssetGuid guid_from_logical_path(std::string_view logical_path) noexcept;

// Pure-C++ SHA-256 hex digest over arbitrary bytes (zero external OpenSSL dependency).
[[nodiscard]] std::string sha256_hex(const void* data, std::size_t size);
[[nodiscard]] std::string sha256_file_hex(const std::filesystem::path& path, std::uint64_t* out_size = nullptr);

class AssetDatabase {
public:
    AssetDatabase() = default;
    ~AssetDatabase();
    AssetDatabase(const AssetDatabase&) = delete;
    AssetDatabase& operator=(const AssetDatabase&) = delete;

    bool open(const std::filesystem::path& db_path, std::string* out_error = nullptr);
    void close() noexcept;
    bool is_open() const noexcept { return db_ != nullptr; }

    bool import_asset(std::string_view logical_path,
                      const std::filesystem::path& source_path,
                      Sage2AssetType type,
                      std::uint64_t user_tag = 0,
                      AssetRecord* out_record = nullptr,
                      std::string* out_error = nullptr);

    bool add_dependency(Sage2AssetGuid asset_guid, Sage2AssetGuid dep_guid,
                        std::string* out_error = nullptr);

    bool reimport_all(ReimportReport* out_report = nullptr, std::string* out_error = nullptr);

    std::vector<AssetRecord> search(std::string_view query = {},
                                    Sage2AssetType type_filter = 0) const;

    bool cook_manifest(const std::filesystem::path& out_manifest_path,
                       CookReport* out_report = nullptr,
                       std::string* out_error = nullptr);

private:
    bool exec(const char* sql, std::string* out_error) const;
    std::uint32_t invalidate_dependents(Sage2AssetGuid changed_guid) const;

    sqlite3* db_{};
};

} // namespace sage2::assetdb
