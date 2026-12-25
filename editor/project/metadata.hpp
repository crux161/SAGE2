// SPDX-License-Identifier: MPL-2.0
// .sage2/project.meta.json: the assets, scenes, input actions and biomes that scripts may name.
// Sage2.SourceGen turns it into C# constants. It follows from the project's files alone, so SAGE·Lab,
// sage2_cli and a colleague's computer all write the same bytes.
#pragma once
#include "project.hpp"
#include <sage2/sage2_abi.h>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sage2::project {
inline constexpr std::string_view kMetadataPath = ".sage2/project.meta.json";
inline constexpr std::string_view kAssetFolder = "Assets";

struct MetaAsset {
    std::string id; // "Tree/Material/Bark": folder below Assets, kind, name
    Sage2AssetGuid guid{};
    Sage2AssetType type{};
    std::string path; // folder of the imported scene, relative to the project
};
struct MetaScene {
    std::string id, path; // "Main", "Scenes/Main.sage2scene"
};
struct Metadata {
    std::vector<MetaAsset> assets; // each list is sorted by id
    std::vector<MetaScene> scenes;
};

// Assets of an imported scene are numbered from here on. It depends only on the folder's place in the
// project, so a GUID compiled into a script still fits in the next session.
Sage2AssetGuid bundle_namespace(std::string_view folder) noexcept;
// Adds what the engine will create for the scene.gltf text, with the same numbers.
bool bundle_assets(std::string_view gltf, std::string_view folder, std::vector<MetaAsset>& out, std::string& error);

// An unreadable asset is left out and becomes a warning. Scripts that name it then fail to compile.
Metadata scan_metadata(const Project& project, Diagnostics& diagnostics);
std::string format_metadata(const Metadata& metadata);
bool metadata_current(const Project& project, Diagnostics& diagnostics);
// Replaces the file in one step, and only if its contents change. Returns whether they did.
std::expected<bool, std::string> write_metadata(const Project& project, Diagnostics& diagnostics);

// The path inside the project with forward slashes; empty if it lies outside.
std::string path_in_project(const Project& project, const std::filesystem::path& path);
// Moves a finished import to Assets/<name>, or <name>_2 and so on. Returns the new folder.
std::expected<std::filesystem::path, std::string> adopt_bundle(const Project& project, const std::filesystem::path& source, std::string_view name);
} // namespace sage2::project
