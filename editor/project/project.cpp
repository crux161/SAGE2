// SPDX-License-Identifier: MPL-2.0
#include "project.hpp"
#include "internal.hpp"
#include "metadata.hpp"
#include <sage2/sage2_abi.h>
#include <simdjson.h>
#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <random>
#include <set>
#include <system_error>

namespace sage2::project {
namespace fs = std::filesystem;
namespace detail {
std::string utf8(const fs::path& path) {
    const auto text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}
fs::path from_utf8(std::string_view text) {
    return fs::path{std::u8string{reinterpret_cast<const char8_t*>(text.data()), text.size()}};
}
std::expected<std::string, std::string> read_file(const fs::path& path, std::uintmax_t limit) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return std::unexpected("not a file: " + utf8(path));
    const auto size = fs::file_size(path, ec);
    if (ec) return std::unexpected("cannot read " + utf8(path) + ": " + ec.message());
    if (size > limit) return std::unexpected("file is too large: " + utf8(path));
    std::ifstream in{path, std::ios::binary};
    std::string text{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    if (!in.good() && !in.eof()) return std::unexpected("cannot read " + utf8(path));
    return text;
}
bool write_file(const fs::path& path, std::string_view text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    return out.good();
}
bool inside(const fs::path& root, const fs::path& path) {
    std::error_code ec;
    const auto base = fs::weakly_canonical(root, ec);
    if (ec) return false;
    const auto full = fs::weakly_canonical(path, ec);
    if (ec) return false;
    const auto [a, b] = std::mismatch(base.begin(), base.end(), full.begin(), full.end());
    (void)b;
    return a == base.end();
}
TemporaryDirectory::~TemporaryDirectory() {
    if (path.empty()) return;
    std::error_code ec;
    fs::remove_all(path, ec);
}
} // namespace detail
using namespace detail;

namespace {
constexpr std::uintmax_t kMaxManifestBytes = 1024 * 1024;
constexpr std::string_view kTemplateName = "Sage2Starter";
constexpr std::string_view kTemplateSdkVersion = "0.0.0-sdk";
constexpr std::array<std::string_view, 4> kRenderModes{"RASTER_PREVIEW", "REFERENCE_PT", "HYBRID_RT_OFF", "HYBRID_RT_ON"};
constexpr std::array<std::string_view, 6> kRids{"osx-arm64", "osx-x64", "linux-x64", "linux-arm64", "win-x64", "win-arm64"};

template <std::size_t N>
std::string choices(const std::array<std::string_view, N>& values) {
    std::string out;
    for (auto v : values) { if (!out.empty()) out += ", "; out += v; }
    return out;
}
template <std::size_t N>
bool contains(const std::array<std::string_view, N>& values, std::string_view value) noexcept {
    return std::find(values.begin(), values.end(), value) != values.end();
}
bool alpha(char c) noexcept { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool digit(char c) noexcept { return c >= '0' && c <= '9'; }
char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }

// Empty when the text is a safe relative path, otherwise the reason. Rules hold on every platform,
// so a project made on one opens on the others.
std::string path_problem(std::string_view path) {
    if (path.empty()) return "must not be empty";
    if (path.size() > 512) return "is too long";
    for (const char c : path) {
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) return "contains a control character";
        if (c == '\\') return "must use forward slashes";
        if (c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
            return std::string{"contains '"} + c + "', which is not portable";
    }
    if (path.front() == '/') return "must be relative to the project folder";
    std::size_t begin = 0;
    while (begin <= path.size()) {
        const auto end = std::min(path.find('/', begin), path.size());
        const auto part = path.substr(begin, end - begin);
        if (part.empty()) return "has an empty part";
        if (part == "." || part == "..") return "must not contain '.' or '..'";
        if (part.back() == '.' || part.back() == ' ') return "has a part ending in a dot or space";
        begin = end + 1;
    }
    return {};
}
// Becomes a file name and an MSBuild property.
bool valid_assembly(std::string_view name) noexcept {
    if (name.empty() || name.size() > 128 || !alpha(name.front()) || name.back() == '.') return false;
    return std::all_of(name.begin(), name.end(), [](char c) { return alpha(c) || digit(c) || c == '_' || c == '.' || c == '-'; });
}

class Reader {
public:
    Reader(simdjson::dom::object object, Diagnostics& out) : object_{object}, out_{out} {}
    void error(std::string_view key, std::string message) { out_.push_back({Severity::Error, std::string{key}, std::move(message)}); }

    std::optional<simdjson::dom::element> find(std::string_view key, bool required) {
        simdjson::dom::element value;
        if (object_.at_key(key).get(value) == simdjson::SUCCESS) return value;
        if (required) error(key, "is missing");
        return {};
    }
    bool string(std::string_view key, std::string& out, bool required = true) {
        const auto value = find(key, required);
        if (!value) return false;
        std::string_view text;
        if (value->get(text) != simdjson::SUCCESS) { error(key, "must be a string"); return false; }
        out = text;
        return true;
    }
    bool integer(std::string_view key, std::int64_t& out) {
        const auto value = find(key, true);
        if (!value) return false;
        if (value->get(out) != simdjson::SUCCESS) { error(key, "must be a whole number"); return false; }
        return true;
    }
    void path(std::string_view key, std::string& out, std::string_view extension) {
        if (!string(key, out)) return;
        if (const auto problem = path_problem(out); !problem.empty()) error(key, problem);
        else if (!out.ends_with(extension)) error(key, "must name a " + std::string{extension} + " file");
    }
    void object(std::string_view key, std::string& out) {
        const auto value = find(key, false);
        if (!value) return;
        if (!value->is_object()) { error(key, "must be an object"); return; }
        out = simdjson::minify(*value);
    }
private:
    simdjson::dom::object object_;
    Diagnostics& out_;
};

void replace_all(std::string& text, std::string_view from, std::string_view to) {
    for (std::size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) text.replace(at, from.size(), to);
}
} // namespace

bool has_errors(const Diagnostics& diagnostics) noexcept {
    return std::any_of(diagnostics.begin(), diagnostics.end(), [](const Diagnostic& d) { return d.severity == Severity::Error; });
}
std::string format(const Diagnostic& d) {
    std::string out = d.severity == Severity::Error ? "error: " : "warning: ";
    if (!d.where.empty()) out += d.where + " ";
    return out + d.message;
}
fs::path Project::path(std::string_view relative) const { return root / from_utf8(relative); }

std::optional<Manifest> parse_manifest(std::string_view json, Diagnostics& out) {
    simdjson::dom::parser parser;
    simdjson::dom::element document;
    const simdjson::padded_string padded{json};
    if (const auto failure = parser.parse(padded).get(document); failure != simdjson::SUCCESS) {
        out.push_back({Severity::Error, {}, std::string{"is not valid JSON: "} + simdjson::error_message(failure)});
        return {};
    }
    simdjson::dom::object object;
    if (document.get(object) != simdjson::SUCCESS) {
        out.push_back({Severity::Error, {}, "must be a JSON object"});
        return {};
    }
    const auto before = out.size();
    Reader read{object, out};
    Manifest m;
    // The version decides what the rest means, so nothing else is reported when it is unknown.
    if (!read.integer("schemaVersion", m.schema_version)) return {};
    if (m.schema_version != kSchemaVersion) {
        read.error("schemaVersion", "is " + std::to_string(m.schema_version) + ", but this build reads version " +
                   std::to_string(kSchemaVersion) + (m.schema_version > kSchemaVersion ? ". Use a newer SAGE2" : ""));
        return {};
    }

    static constexpr std::array<std::string_view, 12> known{"schemaVersion", "name", "category", "engineAbiVersion", "renderMode",
        "entryScene", "scriptSolution", "scriptProject", "scriptAssembly", "publishAotRidDefaults", "export", "installer"};
    std::set<std::string_view> seen;
    for (const auto field : object) {
        if (!seen.insert(field.key).second) read.error(field.key, "appears twice");
        else if (!contains(known, field.key)) out.push_back({Severity::Warning, std::string{field.key}, "is not a known setting and is ignored"});
    }

    if (read.string("name", m.name)) {
        const bool control = std::any_of(m.name.begin(), m.name.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7f; });
        if (m.name.empty() || m.name.size() > 128 || control) read.error("name", "must be 1 to 128 bytes of printable text");
    }
    if (read.string("category", m.category, false) &&
        (m.category.empty() || m.category.size() > 64 ||
         !std::all_of(m.category.begin(), m.category.end(), [](char c) { return (c >= 'a' && c <= 'z') || digit(c) || c == '-'; })))
        read.error("category", "must be lower-case letters, digits and dashes");
    if (std::int64_t abi{}; read.integer("engineAbiVersion", abi)) {
        if (abi != SAGE2_ABI_VERSION)
            read.error("engineAbiVersion", "is " + std::to_string(abi) + ", but this engine provides " + std::to_string(SAGE2_ABI_VERSION));
        else m.engine_abi_version = static_cast<std::uint32_t>(abi);
    }
    if (read.string("renderMode", m.render_mode, false) && !contains(kRenderModes, m.render_mode))
        read.error("renderMode", "must be one of " + choices(kRenderModes));
    read.path("entryScene", m.entry_scene, ".sage2scene");
    read.path("scriptSolution", m.script_solution, ".sln");
    read.path("scriptProject", m.script_project, ".csproj");
    if (read.string("scriptAssembly", m.script_assembly) && !valid_assembly(m.script_assembly))
        read.error("scriptAssembly", "must be an assembly name without a folder or extension");
    if (const auto value = read.find("publishAotRidDefaults", false)) {
        simdjson::dom::array array;
        if (value->get(array) != simdjson::SUCCESS) read.error("publishAotRidDefaults", "must be a list");
        else for (const auto item : array) {
            std::string_view rid;
            if (item.get(rid) != simdjson::SUCCESS || !contains(kRids, rid)) read.error("publishAotRidDefaults", "may hold only " + choices(kRids));
            else if (std::find(m.publish_rids.begin(), m.publish_rids.end(), rid) != m.publish_rids.end())
                read.error("publishAotRidDefaults", "lists " + std::string{rid} + " twice");
            else m.publish_rids.emplace_back(rid);
        }
    }
    read.object("export", m.export_settings);
    read.object("installer", m.installer_settings);
    if (std::any_of(out.begin() + static_cast<std::ptrdiff_t>(before), out.end(), [](const Diagnostic& d) { return d.severity == Severity::Error; }))
        return {};
    return m;
}

std::optional<Project> load_project(const fs::path& path, Diagnostics& out) {
    std::error_code ec;
    auto file = fs::absolute(path, ec);
    if (fs::is_directory(file, ec)) file /= kManifestName;
    const auto text = read_file(file, kMaxManifestBytes);
    if (!text) { out.push_back({Severity::Error, {}, text.error()}); return {}; }
    auto manifest = parse_manifest(*text, out);
    if (!manifest) return {};
    Project project{file.lexically_normal().parent_path(), file.lexically_normal(), std::move(*manifest)};
    const std::array<std::pair<std::string_view, std::string_view>, 3> files{{{"entryScene", project.manifest.entry_scene},
        {"scriptSolution", project.manifest.script_solution}, {"scriptProject", project.manifest.script_project}}};
    bool complete = true;
    for (const auto& [key, relative] : files) {
        const auto full = project.path(relative);
        if (!fs::is_regular_file(full, ec)) out.push_back({Severity::Error, std::string{key}, "names a missing file: " + std::string{relative}});
        else if (!inside(project.root, full)) out.push_back({Severity::Error, std::string{key}, "leads out of the project folder: " + std::string{relative}});
        else continue;
        complete = false;
    }
    if (!complete) return {};
    return project;
}

bool valid_project_name(std::string_view name) noexcept {
    // Upper case first: no C# keyword can then match. Windows device names are refused everywhere.
    if (name.empty() || name.size() > 64 || name.front() < 'A' || name.front() > 'Z') return false;
    if (!std::all_of(name.begin(), name.end(), [](char c) { return alpha(c) || digit(c) || c == '_'; })) return false;
    std::string low;
    for (const char c : name) low += lower(c);
    if (low == "con" || low == "nul" || low == "aux" || low == "prn" || low == "system" || low == "sage2") return false;
    return !(low.size() == 4 && (low.starts_with("com") || low.starts_with("lpt")) && digit(low[3]));
}

std::expected<Project, std::string> create_project(const CreateOptions& options) {
    if (!valid_project_name(options.name))
        return std::unexpected("'" + options.name + "' cannot be a project name: start with an upper-case letter and use only letters, digits and '_'");
    std::error_code ec;
    const auto target = fs::absolute(options.directory, ec).lexically_normal();
    if (ec || !target.has_filename()) return std::unexpected("not a usable folder: " + utf8(options.directory));
    const bool exists = fs::exists(target, ec);
    if (exists && (!fs::is_directory(target, ec) || !fs::is_empty(target, ec)))
        return std::unexpected("the folder already exists and is not empty: " + utf8(target));

    const auto description = read_file(options.sdk / "sdk.json", kMaxManifestBytes);
    if (!description) return std::unexpected("no SAGE2 SDK here (" + description.error() + ")");
    std::string version;
    {
        simdjson::dom::parser parser;
        simdjson::dom::element document;
        const simdjson::padded_string padded{*description};
        std::string_view text;
        if (parser.parse(padded).get(document) != simdjson::SUCCESS || document["version"].get(text) != simdjson::SUCCESS || text.empty())
            return std::unexpected("the SAGE2 SDK description is damaged: " + utf8(options.sdk / "sdk.json"));
        version = text;
    }

    fs::create_directories(target.parent_path(), ec);
    TemporaryDirectory staging;
    std::random_device random;
    for (int attempt = 0; attempt < 16 && staging.path.empty(); ++attempt) {
        const auto candidate = target.parent_path() / ("." + options.name + ".new-" + std::to_string(random()));
        if (fs::create_directory(candidate, ec)) staging.path = candidate;
    }
    if (staging.path.empty()) return std::unexpected("cannot write to " + utf8(target.parent_path()));

    const auto source = options.sdk / "template";
    std::size_t count = 0;
    for (fs::recursive_directory_iterator it{source, ec}, end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file()) continue;
        auto text = read_file(it->path(), kMaxManifestBytes);
        if (!text) return std::unexpected(text.error());
        replace_all(*text, kTemplateName, options.name);
        replace_all(*text, kTemplateSdkVersion, version);
        auto relative = utf8(it->path().lexically_relative(source));
        replace_all(relative, kTemplateName, options.name);
        if (!write_file(staging.path / from_utf8(relative), *text)) return std::unexpected("cannot write " + relative);
        ++count;
    }
    if (ec || count == 0) return std::unexpected("the SAGE2 SDK has no project template: " + utf8(source));
    // The packages travel with the project, so it needs no path into this repository.
    fs::create_directories(staging.path / "Packages", ec);
    count = 0;
    for (fs::directory_iterator it{options.sdk / "packages", ec}, end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".nupkg") continue;
        fs::copy_file(it->path(), staging.path / "Packages" / it->path().filename(), ec);
        if (ec) break;
        ++count;
    }
    if (ec || count == 0) return std::unexpected("cannot copy the SAGE2 packages: " + (ec ? ec.message() : std::string{"none found"}));

    Diagnostics problems;
    const auto fresh = load_project(staging.path, problems);
    if (!fresh) return std::unexpected("the new project is not valid: " + (problems.empty() ? std::string{} : format(problems.front())));
    if (const auto written = write_metadata(*fresh, problems); !written) return std::unexpected(written.error());
    if (exists) fs::remove(target, ec); // only succeeds while it is still empty
    fs::rename(staging.path, target, ec);
    if (ec) return std::unexpected("cannot create " + utf8(target) + ": " + ec.message());
    staging.path.clear();
    problems.clear();
    auto project = load_project(target, problems);
    if (!project) return std::unexpected("cannot reopen the new project");
    return std::move(*project);
}

bool known_rid(std::string_view rid) noexcept { return contains(kRids, rid); }
fs::path script_output_directory(const Project& project, std::string_view rid) {
    return project.root / ".sage2" / "bin" / (rid.empty() ? std::string{"jit"} : "aot-" + std::string{rid});
}
fs::path script_library(const Project& project, std::string_view rid) {
    const char* extension = rid.empty() || rid.starts_with("win-") ? ".dll" : rid.starts_with("osx-") ? ".dylib" : ".so";
    return script_output_directory(project, rid) / from_utf8(project.manifest.script_assembly + extension);
}
std::vector<std::string> build_command(const Project& project, const BuildOptions& options) {
    std::vector<std::string> command{utf8(options.dotnet), options.rid.empty() ? "build" : "publish",
        utf8(project.path(project.manifest.script_project)), "-c", "Release", "--nologo",
        "--output", utf8(script_output_directory(project, options.rid))};
    if (!options.rid.empty()) command.insert(command.end(), {"-r", options.rid});
    if (!options.nuget_config.empty()) command.push_back("-p:RestoreConfigFile=" + utf8(options.nuget_config));
    return command;
}
} // namespace sage2::project
