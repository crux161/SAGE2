// SPDX-License-Identifier: MPL-2.0
// Offline deterministic asset cooker CLI (editor-only; links SQLite via SAGE2::AssetDb).
#include "asset_db.hpp"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

Sage2AssetType parse_type(std::string_view t) {
    if (t == "mesh") return SAGE2_ASSET_MESH;
    if (t == "texture") return SAGE2_ASSET_TEXTURE;
    if (t == "material") return SAGE2_ASSET_MATERIAL;
    if (t == "shader") return SAGE2_ASSET_SHADER;
    return SAGE2_ASSET_MESH;
}

} // namespace

int main(int argc, char** argv) {
    std::filesystem::path db_path;
    std::filesystem::path cook_out;
    struct ImportSpec { std::string type, logical, source; };
    std::vector<ImportSpec> imports;
    std::vector<std::pair<std::string, std::string>> deps;
    std::string search_query;
    bool do_reimport = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--db" && i + 1 < argc) { db_path = argv[++i]; }
        else if (arg == "--cook" && i + 1 < argc) { cook_out = argv[++i]; }
        else if (arg == "--reimport") { do_reimport = true; }
        else if (arg == "--search" && i + 1 < argc) { search_query = argv[++i]; }
        else if (arg == "--import" && i + 3 < argc) {
            imports.push_back({argv[i + 1], argv[i + 2], argv[i + 3]});
            i += 3;
        } else if (arg == "--dep" && i + 2 < argc) {
            deps.emplace_back(argv[i + 1], argv[i + 2]);
            i += 2;
        } else {
            std::fprintf(stderr, "Usage: sage2_cooker --db <file.db> [--import <type> <logical> <src>]... "
                                 "[--dep <asset_logical> <dep_logical>]... [--reimport] [--search <q>] [--cook <out.manifest>]\n");
            return 2;
        }
    }

    if (db_path.empty()) {
        std::fprintf(stderr, "sage2_cooker: --db is required\n");
        return 2;
    }

    sage2::assetdb::AssetDatabase db;
    std::string err;
    if (!db.open(db_path, &err)) {
        std::fprintf(stderr, "sage2_cooker: open failed: %s\n", err.c_str());
        return 1;
    }

    for (const auto& imp : imports) {
        sage2::assetdb::AssetRecord rec{};
        if (!db.import_asset(imp.logical, imp.source, parse_type(imp.type), 0, &rec, &err)) {
            std::fprintf(stderr, "sage2_cooker: import failed (%s): %s\n", imp.source.c_str(), err.c_str());
            return 1;
        }
        std::printf("imported\t%s\tguid=0x%016llx\tsha256=%s\tbytes=%llu\n",
                    rec.logical_path.c_str(), static_cast<unsigned long long>(rec.guid),
                    rec.content_hash.c_str(), static_cast<unsigned long long>(rec.byte_size));
    }

    for (const auto& [a, b] : deps) {
        if (!db.add_dependency(sage2::assetdb::guid_from_logical_path(a),
                               sage2::assetdb::guid_from_logical_path(b), &err)) {
            std::fprintf(stderr, "sage2_cooker: dep failed: %s\n", err.c_str());
            return 1;
        }
    }

    if (do_reimport) {
        sage2::assetdb::ReimportReport rep{};
        if (!db.reimport_all(&rep, &err)) {
            std::fprintf(stderr, "sage2_cooker: reimport failed: %s\n", err.c_str());
            return 1;
        }
        std::printf("reimport\tscanned=%u\tchanged=%u\tinvalidated_dependents=%u\n",
                    rep.scanned, rep.changed, rep.invalidated_dependents);
    }

    if (!search_query.empty()) {
        for (const auto& r : db.search(search_query)) {
            std::printf("match\t%s\tguid=0x%016llx\tdirty=%d\n",
                        r.logical_path.c_str(), static_cast<unsigned long long>(r.guid), r.dirty ? 1 : 0);
        }
    }

    if (!cook_out.empty()) {
        sage2::assetdb::CookReport rep{};
        if (!db.cook_manifest(cook_out, &rep, &err)) {
            std::fprintf(stderr, "sage2_cooker: cook failed: %s\n", err.c_str());
            return 1;
        }
        std::printf("cooked\t%s\tentries=%u\tbytes=%llu\tchecksum=0x%016llx\n",
                    cook_out.string().c_str(), rep.entry_count,
                    static_cast<unsigned long long>(rep.manifest_bytes),
                    static_cast<unsigned long long>(rep.content_checksum));
    }

    return 0;
}
