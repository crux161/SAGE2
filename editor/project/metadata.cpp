// SPDX-License-Identifier: MPL-2.0
#include "metadata.hpp"
#include "internal.hpp"
#include <sage2/sage2_gameplay_abi.h>
#include <sage2/sage2_world_abi.h>
#include <simdjson.h>
#include <algorithm>
#include <map>
#include <random>
#include <set>

namespace sage2::project {
namespace fs = std::filesystem;
using namespace detail;
namespace {
constexpr std::uintmax_t kMaxGltfBytes = 64 * 1024 * 1024; // as SAGE·Lab's importer
constexpr std::string_view kSceneFolder = "Scenes/", kSceneExtension = ".sage2scene";

// The engine's own lists. The input map of M10.1 will add a project's own actions.
constexpr std::array<std::pair<std::string_view, std::uint32_t>, 3> kInputs{{
    {"Action", SAGE2_INPUT_BTN_ACTION}, {"Jump", SAGE2_INPUT_BTN_JUMP}, {"Reset", SAGE2_INPUT_BTN_RESET}}};
constexpr std::array<std::pair<std::string_view, std::uint32_t>, SAGE2_BIOME_COUNT> kBiomes{{
    {"City", SAGE2_BIOME_CITY}, {"Coast", SAGE2_BIOME_COAST}, {"Forest", SAGE2_BIOME_FOREST},
    {"Islands", SAGE2_BIOME_ISLANDS}, {"Mountain", SAGE2_BIOME_MOUNTAIN}}};

void quoted(std::string& out, std::string_view text) {
    static constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (const char c : text) {
        const auto b = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (b < 0x20) { out += "\\u00"; out += hex[b >> 4]; out += hex[b & 15]; }
        else out += c;
    }
    out += '"';
}
std::string hexadecimal(std::uint64_t value) {
    static constexpr char hex[] = "0123456789abcdef";
    std::string out = "0x";
    for (int shift = 60; shift >= 0; shift -= 4) out += hex[(value >> shift) & 15];
    return out;
}
std::string id_part(std::string_view name) {
    std::string out;
    for (const char c : name) out += static_cast<unsigned char>(c) < 0x20 || c == 0x7f || c == '/' || c == '\\' ? '_' : c;
    return out;
}
// Calls visit for every file below folder. Hidden folders, such as .sage2 and .git, are not entered.
template <typename F> void files_below(const fs::path& folder, F&& visit) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it{folder, fs::directory_options::skip_permission_denied, ec}, end; !ec && it != end; it.increment(ec)) {
        std::error_code ignored;
        const bool hidden = utf8(it->path().filename()).starts_with('.');
        if (hidden && it->is_directory(ignored)) it.disable_recursion_pending();
        if (!hidden && it->is_regular_file(ignored)) visit(it->path());
    }
}
template <typename T> void sort_by_id(std::vector<T>& list) {
    std::sort(list.begin(), list.end(), [](const T& a, const T& b) { return std::tie(a.id, a.path) < std::tie(b.id, b.path); });
}
} // namespace

Sage2AssetGuid bundle_namespace(std::string_view folder) noexcept {
    std::uint64_t hash = 14695981039346656037ull;
    for (const char c : folder) { hash ^= static_cast<unsigned char>(c); hash *= 1099511628211ull; }
    // One scene uses up to 2^20 numbers. The importer keeps the highest bit clear.
    hash &= 0x7FFFFFFFFFF00000ull;
    return hash ? hash : 0x100000ull;
}

bool bundle_assets(std::string_view gltf, std::string_view folder, std::vector<MetaAsset>& out, std::string& error) {
    simdjson::dom::parser parser;
    simdjson::dom::element document;
    const simdjson::padded_string padded{gltf};
    if (const auto failure = parser.parse(padded).get(document); failure != simdjson::SUCCESS) {
        error = std::string{"is not valid JSON: "} + simdjson::error_message(failure);
        return false;
    }
    const auto list = [&](const char* key) {
        std::vector<simdjson::dom::element> items;
        simdjson::dom::array array;
        if (document[key].get(array) == simdjson::SUCCESS) for (const auto item : array) items.push_back(item);
        return items;
    };
    const auto named = [](simdjson::dom::element item, std::string_view kind, std::size_t index) {
        std::string_view name;
        if (item["name"].get(name) == simdjson::SUCCESS && !name.empty()) return id_part(name);
        return std::string{kind} + " " + std::to_string(index + 1);
    };
    const auto materials = list("materials"), meshes = list("meshes"), nodes = list("nodes"), scenes = list("scenes");

    // The engine makes a mesh only if the opened scene shows it.
    std::vector<std::uint64_t> pending;
    std::vector<bool> visited(nodes.size()), used(meshes.size());
    if (scenes.empty()) for (std::size_t i = 0; i < nodes.size(); ++i) pending.push_back(i);
    else {
        std::uint64_t scene = 0;
        (void)document["scene"].get(scene);
        simdjson::dom::array roots;
        if (scene >= scenes.size() || scenes[scene]["nodes"].get(roots) != simdjson::SUCCESS) { error = "has no usable scene"; return false; }
        for (const auto root : roots) if (std::uint64_t index{}; root.get(index) == simdjson::SUCCESS) pending.push_back(index);
    }
    while (!pending.empty()) {
        const auto index = pending.back();
        pending.pop_back();
        if (index >= nodes.size()) { error = "names a node that does not exist"; return false; }
        if (visited[index]) continue;
        visited[index] = true;
        if (std::uint64_t mesh{}; nodes[index]["mesh"].get(mesh) == simdjson::SUCCESS) {
            if (mesh >= meshes.size()) { error = "names a mesh that does not exist"; return false; }
            used[mesh] = true;
        }
        simdjson::dom::array children;
        if (nodes[index]["children"].get(children) == simdjson::SUCCESS)
            for (const auto child : children) if (std::uint64_t value{}; child.get(value) == simdjson::SUCCESS) pending.push_back(value);
    }

    auto prefix = std::string{folder};
    if (prefix.starts_with(std::string{kAssetFolder} + "/")) prefix.erase(0, kAssetFolder.size() + 1);
    const auto base = bundle_namespace(folder);
    std::vector<MetaAsset> found;
    std::map<std::string, int> uses;
    std::vector<std::size_t> position; // tells equal names apart
    const auto add = [&](std::string id, std::uint64_t serial, Sage2AssetType type, std::size_t index) {
        ++uses[id];
        found.push_back({std::move(id), base + serial, type, std::string{folder}});
        position.push_back(index);
    };
    // Same order as Renderer::import_gltf_scene: materials, the default material, primitives of used meshes.
    std::uint64_t serial = 0;
    for (std::size_t i = 0; i < materials.size(); ++i)
        add(prefix + "/Material/" + named(materials[i], "Material", i), ++serial, SAGE2_ASSET_MATERIAL, i);
    ++serial;
    for (std::size_t i = 0; i < meshes.size(); ++i) {
        simdjson::dom::array primitives;
        if (!used[i] || meshes[i]["primitives"].get(primitives) != simdjson::SUCCESS) continue;
        const auto name = prefix + "/Mesh/" + named(meshes[i], "Mesh", i);
        for (std::size_t p = 0; p < primitives.size(); ++p)
            add(primitives.size() == 1 ? name : name + "/" + std::to_string(p + 1), ++serial, SAGE2_ASSET_MESH, i);
    }
    if (serial > 1000000) { error = "holds too many assets"; return false; }
    for (std::size_t i = 0; i < found.size(); ++i)
        if (uses[found[i].id] > 1) found[i].id += "#" + std::to_string(position[i] + 1);
    out.insert(out.end(), std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
    return true;
}

Metadata scan_metadata(const Project& project, Diagnostics& diagnostics) {
    Metadata out;
    std::vector<std::string> bundles;
    std::set<std::string> scenes;
    std::error_code missing;
    if (fs::is_regular_file(project.path(project.manifest.entry_scene), missing)) scenes.insert(project.manifest.entry_scene);
    files_below(project.root / kAssetFolder, [&](const fs::path& file) {
        std::error_code ec;
        if (file.filename() == "scene.gltf" && fs::is_regular_file(file.parent_path() / "scene.sage_meta.json", ec))
            bundles.push_back(path_in_project(project, file.parent_path()));
    });
    files_below(project.root / "Scenes", [&](const fs::path& file) {
        if (file.extension() == kSceneExtension) scenes.insert(path_in_project(project, file));
    });
    std::sort(bundles.begin(), bundles.end());
    std::map<Sage2AssetGuid, std::string> bases;
    for (const auto& folder : bundles) {
        // A scene directly in Assets has no name of its own.
        if (folder.empty() || folder == kAssetFolder) {
            diagnostics.push_back({Severity::Warning, std::string{kAssetFolder}, "holds an imported scene that needs a folder of its own"});
            continue;
        }
        std::string error;
        const auto text = read_file(project.path(folder) / "scene.gltf", kMaxGltfBytes);
        if (!text) error = text.error();
        else if (const auto [it, fresh] = bases.emplace(bundle_namespace(folder), folder); !fresh) error = "clashes with " + it->second + "; rename one of the two";
        else if (bundle_assets(*text, folder, out.assets, error)) continue;
        diagnostics.push_back({Severity::Warning, folder + "/scene.gltf", error});
    }
    for (const auto& path : scenes) {
        std::string id = path.starts_with(kSceneFolder) ? path.substr(kSceneFolder.size()) : path;
        if (id.ends_with(kSceneExtension)) id.resize(id.size() - kSceneExtension.size());
        if (!id.empty()) out.scenes.push_back({std::move(id), path});
    }
    sort_by_id(out.assets);
    sort_by_id(out.scenes);
    return out;
}

std::string format_metadata(const Metadata& metadata) {
    std::string out = "{\n  \"schemaVersion\": 1,\n";
    const auto list = [&](const char* key, const auto& items, auto&& write, bool last = false) {
        out += "  \"" + std::string{key} + "\": [";
        for (std::size_t i = 0; i < items.size(); ++i) {
            out += i ? ",\n    { \"id\": " : "\n    { \"id\": ";
            write(items[i]);
            out += " }";
        }
        out += std::string{items.empty() ? "]" : "\n  ]"} + (last ? "\n" : ",\n");
    };
    list("assets", metadata.assets, [&](const MetaAsset& a) {
        quoted(out, a.id);
        out += ", \"guid\": \"" + hexadecimal(a.guid) + "\", \"type\": \"" + (a.type == SAGE2_ASSET_MESH ? "Mesh" : "Material") + "\", \"path\": ";
        quoted(out, a.path);
    });
    list("scenes", metadata.scenes, [&](const MetaScene& s) { quoted(out, s.id); out += ", \"path\": "; quoted(out, s.path); });
    list("inputActions", kInputs, [&](const auto& i) { quoted(out, i.first); out += ", \"button\": " + std::to_string(i.second); });
    list("biomes", kBiomes, [&](const auto& b) { quoted(out, b.first); out += ", \"index\": " + std::to_string(b.second); }, true);
    return out + "}\n";
}

bool metadata_current(const Project& project, Diagnostics& diagnostics) {
    const auto old = read_file(project.root / kMetadataPath, kMaxGltfBytes);
    return old && *old == format_metadata(scan_metadata(project, diagnostics));
}
std::expected<bool, std::string> write_metadata(const Project& project, Diagnostics& diagnostics) {
    const auto text = format_metadata(scan_metadata(project, diagnostics));
    const auto file = project.root / kMetadataPath;
    if (const auto old = read_file(file, kMaxGltfBytes); old && *old == text) return false;
    // A compiler may read the file at any moment, so it never sees half of it.
    std::error_code ec;
    auto temporary = file;
    temporary += ".new-" + std::to_string(std::random_device{}());
    if (write_file(temporary, text)) {
        fs::rename(temporary, file, ec);
        if (!ec) return true;
    }
    std::error_code ignored;
    fs::remove(temporary, ignored);
    return std::unexpected("cannot write " + utf8(file) + (ec ? ": " + ec.message() : std::string{}));
}

std::string path_in_project(const Project& project, const fs::path& path) {
    if (!inside(project.root, path)) return {};
    std::error_code ec;
    const auto relative = fs::weakly_canonical(path, ec).lexically_relative(fs::weakly_canonical(project.root, ec));
    return ec || relative == "." ? std::string{} : utf8(relative);
}

std::expected<fs::path, std::string> adopt_bundle(const Project& project, const fs::path& source, std::string_view name) {
    std::string folder;
    for (const char c : name) {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (folder.size() < 64 && (plain || (!folder.empty() && folder.back() != '_'))) folder += plain ? c : '_';
    }
    while (folder.ends_with('_')) folder.pop_back();
    if (folder.empty()) folder = "Imported";

    std::error_code ec;
    fs::create_directories(project.root / kAssetFolder, ec);
    TemporaryDirectory staging{project.root / ".sage2" / ("import-" + std::to_string(std::random_device{}()))};
    fs::create_directories(staging.path.parent_path(), ec);
    fs::copy(source, staging.path, fs::copy_options::recursive, ec);
    if (ec) return std::unexpected("cannot copy the import into the project: " + ec.message());
    for (int n = 1; n < 10000; ++n) {
        const auto target = project.root / kAssetFolder / (n == 1 ? folder : folder + "_" + std::to_string(n));
        if (fs::exists(target, ec)) continue;
        fs::rename(staging.path, target, ec);
        if (ec) return std::unexpected("cannot create " + utf8(target) + ": " + ec.message());
        return target;
    }
    return std::unexpected("too many imports are called " + folder);
}
} // namespace sage2::project
