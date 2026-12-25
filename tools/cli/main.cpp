// SPDX-License-Identifier: MPL-2.0
// sage2_cli: project commands without the editor. Never asks a question.
// Exit codes: 0 done, 1 the project or its build failed, 2 wrong use.
#include "metadata.hpp"
#include "project.hpp"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#if defined(_WIN32)
#include <process.h>
#else
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace {
using namespace sage2::project;

constexpr const char* kUsage =
    "usage: sage2_cli check PROJECT\n"
    "       sage2_cli new DIRECTORY --name NAME --sdk SDK\n"
    "       sage2_cli meta PROJECT\n"
    "       sage2_cli build PROJECT --dotnet DOTNET [--aot RID] [--nuget-config FILE]\n"
    "PROJECT is a project folder or its sage2.project.json. See docs/PROJECTS.md.\n";

int usage(const std::string& problem = {}) {
    if (!problem.empty()) std::fprintf(stderr, "sage2_cli: %s\n", problem.c_str());
    std::fputs(kUsage, stderr);
    return 2;
}

std::optional<Project> open(const std::string& path) {
    Diagnostics diagnostics;
    auto project = load_project(path, diagnostics);
    for (const auto& d : diagnostics) std::fprintf(stderr, "%s: %s\n", path.c_str(), format(d).c_str());
    return project;
}

// Scripts name assets and scenes through this file, so it is refreshed before every build.
bool refresh_metadata(const Project& project, const std::string& path, bool report) {
    Diagnostics diagnostics;
    const auto written = write_metadata(project, diagnostics);
    for (const auto& d : diagnostics) std::fprintf(stderr, "%s: %s\n", path.c_str(), format(d).c_str());
    if (!written) std::fprintf(stderr, "sage2_cli: %s\n", written.error().c_str());
    else if (report || *written) std::printf("%s %s\n", *written ? "Updated" : "Unchanged", std::string{kMetadataPath}.c_str());
    return written.has_value();
}

// Arguments go to the program as they are; no shell reads them.
int run(const std::vector<std::string>& command, const std::filesystem::path& directory) {
    std::error_code ec;
    std::filesystem::current_path(directory, ec);
    if (ec) { std::fprintf(stderr, "sage2_cli: cannot enter the project folder: %s\n", ec.message().c_str()); return 1; }
    std::vector<char*> arguments;
    for (const auto& part : command) arguments.push_back(const_cast<char*>(part.c_str()));
    arguments.push_back(nullptr);
#if defined(_WIN32)
    // The C runtime joins arguments with spaces, so quote the ones that hold any.
    std::vector<std::string> quoted;
    for (const auto& part : command) quoted.push_back(part.find(' ') == std::string::npos ? part : '"' + part + '"');
    for (std::size_t i = 0; i < quoted.size(); ++i) arguments[i] = quoted[i].data();
    const auto status = _spawnv(_P_WAIT, command.front().c_str(), arguments.data());
    if (status == -1) { std::fprintf(stderr, "sage2_cli: cannot start %s\n", command.front().c_str()); return 1; }
    return status == 0 ? 0 : 1;
#else
    pid_t child{};
    if (const int failure = posix_spawn(&child, command.front().c_str(), nullptr, nullptr, arguments.data(), environ)) {
        std::fprintf(stderr, "sage2_cli: cannot start %s: %s\n", command.front().c_str(), std::strerror(failure));
        return 1;
    }
    int status{};
    while (waitpid(child, &status, 0) < 0) if (errno != EINTR) return 1;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : 1;
#endif
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 3) return usage();
    const std::string command{argv[1]}, target{argv[2]};
    std::string name, sdk, dotnet, rid, nuget;
    for (int i = 3; i < argc; ++i) {
        const std::string option{argv[i]};
        std::string* value = command == "new" ? (option == "--name" ? &name : option == "--sdk" ? &sdk : nullptr)
                           : command == "build" ? (option == "--dotnet" ? &dotnet : option == "--aot" ? &rid : option == "--nuget-config" ? &nuget : nullptr)
                           : nullptr;
        if (!value) return usage("unknown option " + option);
        if (++i == argc || !*argv[i]) return usage(option + " needs a value");
        *value = argv[i];
    }
    if (command == "check") {
        const auto project = open(target);
        if (!project) return 1;
        Diagnostics diagnostics;
        if (!metadata_current(*project, diagnostics))
            diagnostics.push_back({Severity::Warning, std::string{kMetadataPath}, "is out of date; run sage2_cli meta"});
        for (const auto& d : diagnostics) std::fprintf(stderr, "%s: %s\n", target.c_str(), format(d).c_str());
        std::printf("OK %s (%s, schema %lld)\n", project->manifest.name.c_str(), project->manifest.category.c_str(),
                    static_cast<long long>(project->manifest.schema_version));
        return 0;
    }
    if (command == "new") {
        if (name.empty() || sdk.empty()) return usage("new needs --name and --sdk");
        const auto project = create_project({target, name, sdk});
        if (!project) { std::fprintf(stderr, "sage2_cli: %s\n", project.error().c_str()); return 1; }
        std::printf("Created %s\n", project->file.string().c_str());
        return 0;
    }
    if (command == "meta") {
        const auto project = open(target);
        return project && refresh_metadata(*project, target, true) ? 0 : 1;
    }
    if (command == "build") {
        if (dotnet.empty()) return usage("build needs --dotnet");
        if (!rid.empty() && !known_rid(rid)) return usage("unknown runtime " + rid);
        const auto project = open(target);
        if (!project) return 1;
        if (!refresh_metadata(*project, target, false)) return 1;
        const auto absolute = [](const std::string& path) { return path.empty() ? std::filesystem::path{} : std::filesystem::absolute(path); };
        std::fflush(stdout);
        if (const int status = run(build_command(*project, {absolute(dotnet), rid, absolute(nuget)}), project->root)) return status;
        const auto library = script_library(*project, rid);
        if (!std::filesystem::is_regular_file(library)) {
            std::fprintf(stderr, "sage2_cli: the build made no %s\n", library.string().c_str());
            return 1;
        }
        std::printf("Built %s\n", library.string().c_str());
        return 0;
    }
    return usage("unknown command " + command);
}
