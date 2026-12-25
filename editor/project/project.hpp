// SPDX-License-Identifier: MPL-2.0
// Standalone SAGE2 projects: the sage2.project.json manifest, its validator, project creation and
// the .NET build commands. SAGE·Lab and sage2_cli share this file, so both accept the same projects.
// No Qt, no SQLite, and never linked into the engine or the player.
#pragma once
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sage2::project {

inline constexpr std::string_view kManifestName = "sage2.project.json";
inline constexpr std::int64_t kSchemaVersion = 1;

enum class Severity { Warning, Error };
struct Diagnostic {
    Severity severity{Severity::Error};
    std::string where; // JSON path or file
    std::string message;
};
using Diagnostics = std::vector<Diagnostic>;
bool has_errors(const Diagnostics& diagnostics) noexcept;
std::string format(const Diagnostic& diagnostic);

// Paths are relative to the project folder, use forward slashes and never leave it.
struct Manifest {
    std::int64_t schema_version{};
    std::string name;
    std::string category{"core-blank"};
    std::uint32_t engine_abi_version{};
    std::string render_mode{"REFERENCE_PT"};
    std::string entry_scene;
    std::string script_solution;
    std::string script_project;
    std::string script_assembly;
    std::vector<std::string> publish_rids;
    // Settings owned by M11.6 and M11.7: kept as JSON objects, not interpreted yet. Empty when absent.
    std::string export_settings;
    std::string installer_settings;
};

struct Project {
    std::filesystem::path root;
    std::filesystem::path file;
    Manifest manifest;
    std::filesystem::path path(std::string_view relative) const;
};

// Reports every problem it can find; returns a manifest only when there is no error.
std::optional<Manifest> parse_manifest(std::string_view json, Diagnostics& diagnostics);
// Accepts the manifest or its folder, and also checks the files that the manifest names.
std::optional<Project> load_project(const std::filesystem::path& path, Diagnostics& diagnostics);

// Folder made by tools/build_sdk.py: packages/, template/ and sdk.json.
struct CreateOptions {
    std::filesystem::path directory; // must not exist, or be empty
    std::string name;                // also the C# namespace, solution and assembly prefix
    std::filesystem::path sdk;
};
bool valid_project_name(std::string_view name) noexcept;
// Writes beside the target and renames at the end, so a failure leaves nothing behind.
std::expected<Project, std::string> create_project(const CreateOptions& options);

// Runtimes that SAGE2 projects can be published for.
bool known_rid(std::string_view rid) noexcept;
struct BuildOptions {
    std::filesystem::path dotnet;
    std::string rid;                    // empty: CoreCLR build; otherwise Native AOT for this runtime
    std::filesystem::path nuget_config; // empty: the project's own NuGet.Config
};
// Program and arguments. Run it with the project folder as working directory, so that the
// project's global.json and NuGet.Config apply.
std::vector<std::string> build_command(const Project& project, const BuildOptions& options);
std::filesystem::path script_output_directory(const Project& project, std::string_view rid = {});
std::filesystem::path script_library(const Project& project, std::string_view rid = {});

} // namespace sage2::project
