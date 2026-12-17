// SPDX-License-Identifier: MPL-2.0
#include "asset_db.hpp"
#include <sqlite3.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <queue>
#include <unordered_set>

namespace sage2::assetdb {
namespace {

constexpr std::array<std::uint32_t, 64> kSha256K{
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

inline std::uint32_t rotr(std::uint32_t x, unsigned n) noexcept { return (x >> n) | (x << (32u - n)); }

std::uint64_t fnv1a_bytes(const void* data, std::size_t size,
                          std::uint64_t seed = 14695981039346656037ULL) noexcept {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::uint64_t h = seed;
    for (std::size_t i = 0; i < size; ++i) {
        h ^= static_cast<std::uint64_t>(bytes[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

std::uint64_t hex_prefix_u64(std::string_view hex) noexcept {
    std::uint64_t v = 0;
    const std::size_t n = std::min<std::size_t>(hex.size(), 16u);
    for (std::size_t i = 0; i < n; ++i) {
        const char c = hex[i];
        std::uint64_t d = 0;
        if (c >= '0' && c <= '9') d = static_cast<std::uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<std::uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = static_cast<std::uint64_t>(c - 'A' + 10);
        v = (v << 4u) | d;
    }
    return v;
}

std::string col_text(sqlite3_stmt* stmt, int col) {
    const auto* txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, col));
    return txt ? std::string{txt} : std::string{};
}

} // namespace

Sage2AssetGuid guid_from_logical_path(std::string_view logical_path) noexcept {
    std::string norm;
    norm.reserve(logical_path.size());
    for (char c : logical_path) norm.push_back(c == '\\' ? '/' : c);
    const std::uint64_t h = fnv1a_bytes(norm.data(), norm.size());
    return h == 0 ? 1ULL : h;
}

std::string sha256_hex(const void* data, std::size_t size) {
    const auto* src = static_cast<const std::uint8_t*>(data);
    std::array<std::uint32_t, 8> h{
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    const std::uint64_t bit_len = static_cast<std::uint64_t>(size) * 8ULL;
    const std::size_t padded_len = ((size + 9u + 63u) / 64u) * 64u;
    std::vector<std::uint8_t> buf(padded_len, 0);
    if (size > 0 && src) std::memcpy(buf.data(), src, size);
    buf[size] = 0x80u;
    for (int i = 0; i < 8; ++i) {
        buf[padded_len - 1u - static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>((bit_len >> (i * 8)) & 0xFFu);
    }

    std::array<std::uint32_t, 64> w{};
    for (std::size_t off = 0; off < padded_len; off += 64u) {
        for (std::size_t i = 0; i < 16u; ++i) {
            w[i] = (static_cast<std::uint32_t>(buf[off + i * 4u + 0u]) << 24u) |
                   (static_cast<std::uint32_t>(buf[off + i * 4u + 1u]) << 16u) |
                   (static_cast<std::uint32_t>(buf[off + i * 4u + 2u]) << 8u) |
                   (static_cast<std::uint32_t>(buf[off + i * 4u + 3u]));
        }
        for (std::size_t i = 16u; i < 64u; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15u], 7) ^ rotr(w[i - 15u], 18) ^ (w[i - 15u] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2u], 17) ^ rotr(w[i - 2u], 19) ^ (w[i - 2u] >> 10);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        std::uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (std::size_t i = 0; i < 64u; ++i) {
            const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = hh + S1 + ch + kSha256K[i] + w[i];
            const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = S0 + maj;
            hh = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    char out[65]{};
    for (std::size_t i = 0; i < 8u; ++i) {
        std::snprintf(out + i * 8u, 9, "%08x", h[i]);
    }
    return std::string{out, 64};
}

std::string sha256_file_hex(const std::filesystem::path& path, std::uint64_t* out_size) {
    std::ifstream in{path, std::ios::binary};
    if (!in) return {};
    in.seekg(0, std::ios::end);
    const auto sz = in.tellg();
    if (sz < 0) return {};
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
    if (sz > 0) in.read(reinterpret_cast<char*>(bytes.data()), sz);
    if (out_size) *out_size = static_cast<std::uint64_t>(sz);
    return sha256_hex(bytes.data(), bytes.size());
}

AssetDatabase::~AssetDatabase() { close(); }

bool AssetDatabase::exec(const char* sql, std::string* out_error) const {
    char* err = nullptr;
    const int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        if (out_error) *out_error = err ? err : sqlite3_errmsg(db_);
        sqlite3_free(err);
        return false;
    }
    return true;
}

bool AssetDatabase::open(const std::filesystem::path& db_path, std::string* out_error) {
    close();
    if (db_path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(db_path.parent_path(), ec);
    }
    if (sqlite3_open(db_path.string().c_str(), &db_) != SQLITE_OK) {
        if (out_error) *out_error = db_ ? sqlite3_errmsg(db_) : "sqlite3_open failed";
        close();
        return false;
    }
    static constexpr const char* kSchema = R"SQL(
        PRAGMA foreign_keys = ON;
        CREATE TABLE IF NOT EXISTS assets (
            guid         INTEGER PRIMARY KEY,
            logical_path TEXT UNIQUE NOT NULL,
            source_path  TEXT NOT NULL,
            type         INTEGER NOT NULL,
            content_hash TEXT NOT NULL,
            byte_size    INTEGER NOT NULL,
            user_tag     INTEGER NOT NULL,
            dirty        INTEGER NOT NULL DEFAULT 1
        );
        CREATE TABLE IF NOT EXISTS dependencies (
            asset_guid INTEGER NOT NULL,
            dep_guid   INTEGER NOT NULL,
            PRIMARY KEY (asset_guid, dep_guid)
        );
        CREATE TABLE IF NOT EXISTS cook_state (
            asset_guid       INTEGER PRIMARY KEY,
            cooked_hash      TEXT NOT NULL,
            manifest_version INTEGER NOT NULL
        );
    )SQL";
    if (!exec(kSchema, out_error)) {
        close();
        return false;
    }
    return true;
}

void AssetDatabase::close() noexcept {
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

std::uint32_t AssetDatabase::invalidate_dependents(Sage2AssetGuid changed_guid) const {
    std::queue<Sage2AssetGuid> q;
    std::unordered_set<Sage2AssetGuid> visited;
    q.push(changed_guid);
    visited.insert(changed_guid);
    std::uint32_t count = 0;

    sqlite3_stmt* find_stmt = nullptr;
    sqlite3_stmt* mark_stmt = nullptr;
    sqlite3_prepare_v2(db_, "SELECT asset_guid FROM dependencies WHERE dep_guid = ?1;", -1, &find_stmt, nullptr);
    sqlite3_prepare_v2(db_, "UPDATE assets SET dirty = 1 WHERE guid = ?1;", -1, &mark_stmt, nullptr);

    while (!q.empty()) {
        const Sage2AssetGuid cur = q.front();
        q.pop();
        sqlite3_reset(find_stmt);
        sqlite3_bind_int64(find_stmt, 1, static_cast<sqlite3_int64>(cur));
        while (sqlite3_step(find_stmt) == SQLITE_ROW) {
            const auto parent = static_cast<Sage2AssetGuid>(sqlite3_column_int64(find_stmt, 0));
            if (visited.insert(parent).second) {
                sqlite3_reset(mark_stmt);
                sqlite3_bind_int64(mark_stmt, 1, static_cast<sqlite3_int64>(parent));
                sqlite3_step(mark_stmt);
                ++count;
                q.push(parent);
            }
        }
    }

    sqlite3_finalize(find_stmt);
    sqlite3_finalize(mark_stmt);
    return count;
}

bool AssetDatabase::import_asset(std::string_view logical_path,
                                 const std::filesystem::path& source_path,
                                 Sage2AssetType type,
                                 std::uint64_t user_tag,
                                 AssetRecord* out_record,
                                 std::string* out_error) {
    if (!db_ || logical_path.empty()) {
        if (out_error) *out_error = "Invalid database or logical path";
        return false;
    }
    std::uint64_t size = 0;
    const std::string hash = sha256_file_hex(source_path, &size);
    if (hash.empty()) {
        if (out_error) *out_error = "Failed to hash source asset: " + source_path.string();
        return false;
    }
    const Sage2AssetGuid guid = guid_from_logical_path(logical_path);

    // Check if existing hash differs so we invalidate dependents on change.
    std::string old_hash;
    bool existed = false;
    {
        sqlite3_stmt* q = nullptr;
        sqlite3_prepare_v2(db_, "SELECT content_hash FROM assets WHERE guid = ?1;", -1, &q, nullptr);
        sqlite3_bind_int64(q, 1, static_cast<sqlite3_int64>(guid));
        if (sqlite3_step(q) == SQLITE_ROW) {
            existed = true;
            old_hash = col_text(q, 0);
        }
        sqlite3_finalize(q);
    }

    const bool changed = !existed || old_hash != hash;
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO assets (guid, logical_path, source_path, type, content_hash, byte_size, user_tag, dirty) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, 1) "
        "ON CONFLICT(guid) DO UPDATE SET "
        "logical_path=excluded.logical_path, source_path=excluded.source_path, type=excluded.type, "
        "content_hash=excluded.content_hash, byte_size=excluded.byte_size, user_tag=excluded.user_tag, "
        "dirty=CASE WHEN assets.content_hash != excluded.content_hash THEN 1 ELSE assets.dirty END;";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        if (out_error) *out_error = sqlite3_errmsg(db_);
        return false;
    }
    const std::string lp{logical_path};
    const std::string sp = source_path.string();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(guid));
    sqlite3_bind_text(stmt, 2, lp.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, sp.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 4, static_cast<int>(type));
    sqlite3_bind_text(stmt, 5, hash.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(size));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(user_tag));
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        if (out_error) *out_error = sqlite3_errmsg(db_);
        return false;
    }
    if (changed) (void)invalidate_dependents(guid);

    if (out_record) {
        *out_record = AssetRecord{guid, lp, sp, type, hash, size, user_tag, changed};
    }
    return true;
}

bool AssetDatabase::add_dependency(Sage2AssetGuid asset_guid, Sage2AssetGuid dep_guid,
                                   std::string* out_error) {
    if (!db_ || asset_guid == dep_guid) {
        if (out_error) *out_error = "Invalid dependency edge";
        return false;
    }
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "INSERT OR IGNORE INTO dependencies(asset_guid, dep_guid) VALUES(?1, ?2);",
                           -1, &stmt, nullptr) != SQLITE_OK) {
        if (out_error) *out_error = sqlite3_errmsg(db_);
        return false;
    }
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(asset_guid));
    sqlite3_bind_int64(stmt, 2, static_cast<sqlite3_int64>(dep_guid));
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        if (out_error) *out_error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

bool AssetDatabase::reimport_all(ReimportReport* out_report, std::string* out_error) {
    if (!db_) {
        if (out_error) *out_error = "Database not open";
        return false;
    }
    ReimportReport rep{};
    const auto all = search();
    for (const auto& rec : all) {
        ++rep.scanned;
        std::uint64_t new_size = 0;
        const std::string new_hash = sha256_file_hex(rec.source_path, &new_size);
        if (new_hash.empty()) continue;
        if (new_hash != rec.content_hash || new_size != rec.byte_size) {
            sqlite3_stmt* up = nullptr;
            sqlite3_prepare_v2(db_, "UPDATE assets SET content_hash=?1, byte_size=?2, dirty=1 WHERE guid=?3;",
                               -1, &up, nullptr);
            sqlite3_bind_text(up, 1, new_hash.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(up, 2, static_cast<sqlite3_int64>(new_size));
            sqlite3_bind_int64(up, 3, static_cast<sqlite3_int64>(rec.guid));
            sqlite3_step(up);
            sqlite3_finalize(up);
            ++rep.changed;
            rep.invalidated_dependents += invalidate_dependents(rec.guid);
        }
    }
    if (out_report) *out_report = rep;
    return true;
}

std::vector<AssetRecord> AssetDatabase::search(std::string_view query, Sage2AssetType type_filter) const {
    std::vector<AssetRecord> out;
    if (!db_) return out;

    const char* sql =
        "SELECT guid, logical_path, source_path, type, content_hash, byte_size, user_tag, dirty "
        "FROM assets "
        "WHERE (?1 = '' OR logical_path LIKE ?2 OR source_path LIKE ?2) "
        "AND (?3 = 0 OR type = ?3) "
        "ORDER BY logical_path ASC;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    const std::string q{query};
    const std::string pattern = "%" + q + "%";
    sqlite3_bind_text(stmt, 1, q.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, pattern.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, static_cast<int>(type_filter));

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        AssetRecord r{};
        r.guid = static_cast<Sage2AssetGuid>(sqlite3_column_int64(stmt, 0));
        r.logical_path = col_text(stmt, 1);
        r.source_path = col_text(stmt, 2);
        r.type = static_cast<Sage2AssetType>(sqlite3_column_int(stmt, 3));
        r.content_hash = col_text(stmt, 4);
        r.byte_size = static_cast<std::uint64_t>(sqlite3_column_int64(stmt, 5));
        r.user_tag = static_cast<std::uint64_t>(sqlite3_column_int64(stmt, 6));
        r.dirty = sqlite3_column_int(stmt, 7) != 0;
        out.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool AssetDatabase::cook_manifest(const std::filesystem::path& out_manifest_path,
                                  CookReport* out_report,
                                  std::string* out_error) {
    if (!db_) {
        if (out_error) *out_error = "Database not open";
        return false;
    }

    // Strict deterministic ordering by unsigned GUID ascending.
    auto records = search();
    std::sort(records.begin(), records.end(), [](const AssetRecord& a, const AssetRecord& b) {
        return a.guid < b.guid;
    });

    std::vector<Sage2ManifestEntry> entries;
    entries.reserve(records.size());
    std::string string_table;

    for (const auto& r : records) {
        Sage2ManifestEntry e{};
        e.guid = r.guid;
        e.type = r.type;
        e.path_offset = static_cast<std::uint32_t>(string_table.size());
        e.path_len = static_cast<std::uint32_t>(r.logical_path.size());
        e.flags = 0;
        e.byte_size = r.byte_size;
        e.user_tag = r.user_tag;
        e.content_hash_lo = hex_prefix_u64(r.content_hash);
        entries.push_back(e);
        string_table.append(r.logical_path);
        string_table.push_back('\0');
    }

    std::uint64_t checksum = 14695981039346656037ULL;
    if (!entries.empty()) checksum = fnv1a_bytes(entries.data(), entries.size() * sizeof(Sage2ManifestEntry), checksum);
    if (!string_table.empty()) checksum = fnv1a_bytes(string_table.data(), string_table.size(), checksum);

    Sage2ManifestHeader hdr{};
    std::memcpy(hdr.magic, SAGE2_MANIFEST_MAGIC, 7);
    hdr.magic[7] = '\0';
    hdr.version = SAGE2_MANIFEST_VERSION;
    hdr.entry_count = static_cast<std::uint32_t>(entries.size());
    hdr.string_table_bytes = static_cast<std::uint64_t>(string_table.size());
    hdr.content_checksum = checksum;

    if (out_manifest_path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(out_manifest_path.parent_path(), ec);
    }
    std::ofstream out{out_manifest_path, std::ios::binary | std::ios::trunc};
    if (!out) {
        if (out_error) *out_error = "Failed to open manifest for writing: " + out_manifest_path.string();
        return false;
    }
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    if (!entries.empty()) {
        out.write(reinterpret_cast<const char*>(entries.data()),
                  static_cast<std::streamsize>(entries.size() * sizeof(Sage2ManifestEntry)));
    }
    if (!string_table.empty()) {
        out.write(string_table.data(), static_cast<std::streamsize>(string_table.size()));
    }
    out.flush();
    if (!out) {
        if (out_error) *out_error = "Failed to write manifest bytes";
        return false;
    }

    // Mark cooked state inside SQLite.
    (void)exec("BEGIN TRANSACTION;", nullptr);
    sqlite3_stmt* up_cook = nullptr;
    sqlite3_stmt* clear_dirty = nullptr;
    sqlite3_prepare_v2(db_, "INSERT OR REPLACE INTO cook_state(asset_guid, cooked_hash, manifest_version) VALUES(?1, ?2, ?3);",
                       -1, &up_cook, nullptr);
    sqlite3_prepare_v2(db_, "UPDATE assets SET dirty = 0 WHERE guid = ?1;", -1, &clear_dirty, nullptr);
    for (const auto& r : records) {
        sqlite3_reset(up_cook);
        sqlite3_bind_int64(up_cook, 1, static_cast<sqlite3_int64>(r.guid));
        sqlite3_bind_text(up_cook, 2, r.content_hash.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(up_cook, 3, static_cast<int>(SAGE2_MANIFEST_VERSION));
        sqlite3_step(up_cook);

        sqlite3_reset(clear_dirty);
        sqlite3_bind_int64(clear_dirty, 1, static_cast<sqlite3_int64>(r.guid));
        sqlite3_step(clear_dirty);
    }
    sqlite3_finalize(up_cook);
    sqlite3_finalize(clear_dirty);
    (void)exec("COMMIT;", nullptr);

    if (out_report) {
        out_report->entry_count = hdr.entry_count;
        out_report->content_checksum = hdr.content_checksum;
        out_report->manifest_bytes = sizeof(hdr) + entries.size() * sizeof(Sage2ManifestEntry) + string_table.size();
    }
    return true;
}

} // namespace sage2::assetdb
