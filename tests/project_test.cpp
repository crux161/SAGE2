// SPDX-License-Identifier: MPL-2.0
// Project manifests and project creation, without .NET: the SDK folder here is a small stand-in.
#include "check.h"
#include "metadata.hpp"
#include "project.hpp"
#include "scene_file.hpp"
#include <fstream>
#include <cstring>
#include <iterator>
#include <random>
#include <string>
using namespace sage2::project;
namespace fs = std::filesystem;
namespace {
const std::string kGood = R"({
  "schemaVersion": 1, "name": "My Game é", "category": "core-blank", "engineAbiVersion": 1,
  "renderMode": "HYBRID_RT_OFF", "entryScene": "Scenes/Main.sage2scene", "scriptSolution": "MyGame.sln",
  "scriptProject": "Scripts/MyGame.Scripts.csproj", "scriptAssembly": "MyGame.Scripts",
  "publishAotRidDefaults": ["osx-arm64", "win-x64"],
  "export": {"profiles": [{"name": "Release"}]}, "installer": {}
})";
std::string with(const std::string& from, const std::string& to) {
    auto text = kGood;
    const auto at = text.find(from);
    CHECK(at != std::string::npos);
    return text.replace(at, from.size(), to);
}
void rejected(const std::string& json, const std::string& where, const std::string& message) {
    Diagnostics d;
    const bool parsed = parse_manifest(json, d).has_value();
    bool found = false;
    for (const auto& item : d) found = found || (item.severity == Severity::Error && item.where == where && item.message.find(message) != std::string::npos);
    if (parsed || !found) {
        std::fprintf(stderr, "expected an error at '%s' with '%s'; got:\n", where.c_str(), message.c_str());
        for (const auto& item : d) std::fprintf(stderr, "  %s\n", format(item).c_str());
    }
    CHECK(!parsed && found && has_errors(d));
}
void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream{path, std::ios::binary} << text;
    CHECK(fs::file_size(path) == text.size());
}
std::string read(const fs::path& path) {
    std::ifstream in{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, {}};
}
std::size_t entries(const fs::path& path) {
    return static_cast<std::size_t>(std::distance(fs::directory_iterator{path}, fs::directory_iterator{}));
}

void manifests() {
    Diagnostics d;
    const auto m = parse_manifest(kGood, d);
    CHECK(m && d.empty());
    CHECK(m->schema_version == 1 && m->name == "My Game é" && m->category == "core-blank" && m->engine_abi_version == 1);
    CHECK(m->render_mode == "HYBRID_RT_OFF" && m->entry_scene == "Scenes/Main.sage2scene" && m->script_solution == "MyGame.sln");
    CHECK(m->script_project == "Scripts/MyGame.Scripts.csproj" && m->script_assembly == "MyGame.Scripts");
    CHECK(m->publish_rids.size() == 2 && m->publish_rids[1] == "win-x64");
    CHECK(m->export_settings == R"({"profiles":[{"name":"Release"}]})" && m->installer_settings == "{}");

    // A setting from a later release is reported but does not stop the project from opening.
    const auto later = parse_manifest(with("\"installer\": {}", "\"hotReloadOnSave\": true"), d);
    CHECK(later && d.size() == 1 && d[0].severity == Severity::Warning && d[0].where == "hotReloadOnSave" && !has_errors(d));

    rejected("", "", "not valid JSON");
    rejected("{", "", "not valid JSON");
    rejected("[]", "", "must be a JSON object");
    rejected(kGood + "{}", "", "not valid JSON");
    rejected("{\"name\": \"\xff\"}", "", "not valid JSON");
    rejected(std::string(100000, '['), "", "not valid JSON");
    rejected("{}", "schemaVersion", "is missing");
    rejected(with("\"schemaVersion\": 1", "\"schemaVersion\": \"1\""), "schemaVersion", "whole number");
    rejected(with("\"schemaVersion\": 1", "\"schemaVersion\": 2"), "schemaVersion", "Use a newer SAGE2");
    rejected(with("\"schemaVersion\": 1", "\"schemaVersion\": 0"), "schemaVersion", "reads version 1");
    rejected(with("\"engineAbiVersion\": 1", "\"engineAbiVersion\": 2"), "engineAbiVersion", "this engine provides 1");
    rejected(with("\"engineAbiVersion\": 1", "\"engineAbiVersion\": 1.5"), "engineAbiVersion", "whole number");
    rejected(with("\"name\": \"My Game é\"", "\"name\": \"\""), "name", "printable");
    rejected(with("\"name\": \"My Game é\"", "\"name\": \"a\\nb\""), "name", "printable");
    rejected(with("\"name\": \"My Game é\"", "\"name\": \"a\", \"name\": \"b\""), "name", "appears twice");
    rejected(with("core-blank", "Core Blank"), "category", "lower-case");
    rejected(with("HYBRID_RT_OFF", "FAST"), "renderMode", "must be one of");
    rejected(with("Scenes/Main.sage2scene", "Scenes/Main.txt"), "entryScene", ".sage2scene");
    rejected(with("\"scriptAssembly\": \"MyGame.Scripts\"", "\"scriptAssembly\": \"../MyGame\""), "scriptAssembly", "assembly name");
    rejected(with("win-x64", "beos-x86"), "publishAotRidDefaults", "may hold only");
    rejected(with("win-x64", "osx-arm64"), "publishAotRidDefaults", "twice");
    rejected(with("\"installer\": {}", "\"installer\": []"), "installer", "must be an object");
    // No path may leave the project, on any platform.
    const std::pair<const char*, const char*> paths[]{{"/etc/a.sage2scene", "relative"}, {"../a.sage2scene", "'..'"}, {"Scenes/../../a.sage2scene", "'..'"},
        {"C:/a.sage2scene", "':'"}, {"Scenes\\\\a.sage2scene", "forward slashes"}, {"Scenes//a.sage2scene", "empty part"}, {"./a.sage2scene", "'.'"},
        {"", "empty"}, {"Scenes /a.sage2scene", "dot or space"}, {"a\\u0000.sage2scene", "control character"}};
    for (const auto& [path, reason] : paths) rejected(with("Scenes/Main.sage2scene", path), "entryScene", reason);

    // All problems come back at once.
    d.clear();
    CHECK(!parse_manifest(R"({"schemaVersion": 1, "name": 4})", d) && d.size() == 6);

    // Damaged input must never crash. The sanitizer build runs this too.
    std::mt19937 random{1};
    for (int i = 0; i < 20000; ++i) {
        auto text = kGood;
        for (int n = 0; n < 4; ++n) text[random() % text.size()] = static_cast<char>(random());
        text.resize(random() % (text.size() + 1));
        d.clear();
        CHECK(parse_manifest(text, d).has_value() == !has_errors(d));
    }
}

void names() {
    for (const char* good : {"Game", "MyGame2", "A", "My_Game"}) CHECK(valid_project_name(good));
    for (const char* bad : {"", "game", "2D", "My Game", "My-Game", "../X", "Con", "Lpt1", "Sage2", "System", "Jeu\xc3\xa9"}) CHECK(!valid_project_name(bad));
    CHECK(valid_project_name(std::string(64, 'A')) && !valid_project_name(std::string(65, 'A')));
}

void creation(const fs::path& root) {
    const auto sdk = root / "sdk";
    const fs::path source{SAGE2_TEMPLATE_DIR};
    fs::create_directories(sdk);
    fs::copy(source, sdk / "template", fs::copy_options::recursive);
    write(sdk / "packages/Sage2.Bindings.9.9.9-test.nupkg", "bindings");
    write(sdk / "sdk.json", R"({"schemaVersion": 1, "version": "9.9.9-test"})");

    const auto home = root / "with space é";
    const auto made = create_project({home / "Orbit", "Orbit", sdk});
    if (!made) std::fprintf(stderr, "%s\n", made.error().c_str());
    CHECK(made && made->manifest.name == "Orbit" && made->root == home / "Orbit" && entries(home) == 1);
    for (const char* file : {"sage2.project.json", "Orbit.sln", "global.json", "NuGet.Config", ".gitignore", "Scripts/Orbit.Scripts.csproj",
                             "Scripts/EntryPoint.cs", "Scripts/GameMode.cs", "Scenes/Main.sage2scene", "Packages/Sage2.Bindings.9.9.9-test.nupkg"})
        CHECK(fs::is_regular_file(made->root / file));
    for (const auto& entry : fs::recursive_directory_iterator{made->root}) {
        CHECK(entry.path().string().find("Sage2Starter") == std::string::npos);
        if (!entry.is_regular_file()) continue;
        const auto text = read(entry.path());
        CHECK(text.find("Sage2Starter") == std::string::npos && text.find("0.0.0-sdk") == std::string::npos);
        CHECK(text.find(source.parent_path().parent_path().string()) == std::string::npos && text.find(sdk.string()) == std::string::npos);
    }
    CHECK(read(made->root / "Directory.Build.props").find("<Sage2SdkVersion>9.9.9-test<") != std::string::npos);

    // An empty folder may be used; a folder with anything in it is never touched.
    fs::create_directories(home / "Empty");
    CHECK(create_project({home / "Empty", "Empty", sdk}));
    write(home / "Mine/notes.txt", "keep");
    CHECK(!create_project({home / "Mine", "Mine", sdk}) && read(home / "Mine/notes.txt") == "keep" && entries(home / "Mine") == 1);
    CHECK(!create_project({made->root, "Orbit", sdk}));

    // Every failure leaves nothing behind.
    const auto before = entries(home);
    CHECK(!create_project({home / "Bad", "bad name", sdk}));
    CHECK(!create_project({home / "NoSdk", "NoSdk", root / "nowhere"}));
    fs::remove(sdk / "packages/Sage2.Bindings.9.9.9-test.nupkg");
    CHECK(!create_project({home / "NoPackages", "NoPackages", sdk}));
    write(sdk / "packages/Sage2.Bindings.9.9.9-test.nupkg", "bindings");
    fs::remove(sdk / "template/Scenes/Main.sage2scene");
    CHECK(!create_project({home / "NoScene", "NoScene", sdk}));
    CHECK(entries(home) == before);

    Diagnostics d;
    CHECK(load_project(made->root, d) && load_project(made->file, d) && d.empty());
    CHECK(!load_project(root / "nowhere", d) && has_errors(d));
    fs::remove(made->root / "Orbit.sln");
    d.clear();
    CHECK(!load_project(made->root, d) && d.size() == 1 && d[0].where == "scriptSolution");
#if !defined(_WIN32)
    write(root / "outside.sln", "outside");
    fs::create_symlink(root / "outside.sln", made->root / "Orbit.sln");
    d.clear();
    CHECK(!load_project(made->root, d) && d.size() == 1 && d[0].message.find("out of the project") != std::string::npos);
#endif

    const auto jit = build_command(*made, {"/sdk/dotnet", "", ""});
    CHECK(jit[0] == "/sdk/dotnet" && jit[1] == "build" && jit[2].ends_with("Orbit/Scripts/Orbit.Scripts.csproj"));
    const auto aot = build_command(*made, {"/sdk/dotnet", "linux-x64", "/x/offline.config"});
    CHECK(aot[1] == "publish" && aot[aot.size() - 2] == "linux-x64" && aot.back() == "-p:RestoreConfigFile=/x/offline.config");
    CHECK(script_library(*made).filename() == "Orbit.Scripts.dll" && script_library(*made, "osx-arm64").filename() == "Orbit.Scripts.dylib");
    CHECK(script_library(*made, "linux-x64").filename() == "Orbit.Scripts.so" && script_library(*made, "win-x64").filename() == "Orbit.Scripts.dll");
}

void scenes() {
    SceneFile scene;
    scene.camera = Sage2Camera{{1, 2, 3}, 42, 10, -5, 0.05f, 200, 0, 1.8f, 4, 0};
    SceneEntity e{"Émile's 100% \n box", {}, 0x534147454D310003u, 0xFFFFFFFFFFFFFFFFu};
    e.transform.position = {1e7 + 0.001, -0.1, 1.0 / 3.0};
    e.transform.rotation = {0.1f, 0.2f, 0.3f, 0.9f};
    e.transform.scale = {1, 2, 3e-7f};
    scene.entities = {e, SceneEntity{}};
    Sage2MaterialParams m{};
    m.base_color[0] = 0.1f; m.emission[3] = 6.5f; m.absorption[3] = 2.2f; m.metallic = 1; m.roughness = 0.3f; m.ior = 1.5f; m.flags = 2;
    scene.materials = {{0x10, m}};
    scene.properties = {{"Game Mode", "Radius", 0.7f}};
    scene.bundles = {"eyJhIjoxfQ=="};
    const auto text = write_scene(scene);
    const auto back = read_scene(text);
    if (!back) std::fprintf(stderr, "%s\n%s\n", back.error().c_str(), text.c_str());
    CHECK(back && write_scene(*back) == text);
    CHECK(back->entities.size() == 2 && back->entities[0].name == e.name && back->entities[1].name.empty());
    CHECK(std::memcmp(&back->entities[0].transform.position, &e.transform.position, sizeof(e.transform.position)) == 0);
    CHECK(back->entities[0].transform.scale.z == 3e-7f && back->entities[0].mesh == e.mesh && back->entities[0].material == e.material);
    CHECK(back->camera->aperture_fstop == 1.8f && back->camera->pitch_deg == -5);
    CHECK(back->materials[0].second.flags == 2 && back->materials[0].second.emission[3] == 6.5f);
    CHECK(back->properties[0].type == "Game Mode" && back->properties[0].value == 0.7f && back->bundles[0] == "eyJhIjoxfQ==");
    CHECK(read_scene("SAGE2SCENE 3\r\n\r\n")->entities.empty());

    const auto fails = [](const std::string& body, const std::string& why) {
        const auto r = read_scene(body);
        if (r || r.error().find(why) == std::string::npos) std::fprintf(stderr, "wanted '%s', got '%s'\n", why.c_str(), r ? "a scene" : r.error().c_str());
        CHECK(!r && r.error().find(why) != std::string::npos);
    };
    fails("", "not a SAGE2 scene");
    fails("hello", "line 1: not a SAGE2 scene");
    fails("SAGE2SCENE 2\n", "version 2");
    fails("SAGE2SCENE 3\nWHAT 1", "line 2: unknown entry 'WHAT'");
    fails("SAGE2SCENE 3\nENTITY a 0 0 0 0 0 0 1 1 1 1 0", "line 2: damaged ENTITY");
    fails("SAGE2SCENE 3\nENTITY a 0 0 0 0 0 0 1 1 1 1 0 0 9", "damaged ENTITY");
    fails("SAGE2SCENE 3\nENTITY a nan 0 0 0 0 0 1 1 1 1 0 0", "damaged ENTITY");
    fails("SAGE2SCENE 3\nENTITY a%4 0 0 0 0 0 0 1 1 1 1 0 0", "damaged ENTITY");
    fails("SAGE2SCENE 3\nMATERIAL 10 1 2 3", "damaged MATERIAL");
    fails("SAGE2SCENE 3\nBUNDLE", "damaged BUNDLE");
    std::mt19937 random{2};
    for (int i = 0; i < 20000; ++i) {
        auto damaged = text;
        for (int n = 0; n < 3; ++n) damaged[13 + random() % (damaged.size() - 13)] = static_cast<char>(random());
        if (const auto r = read_scene(damaged)) CHECK(read_scene(write_scene(*r)));
    }
    CHECK(read_scene(read(fs::path{SAGE2_TEMPLATE_DIR} / "Scenes/Main.sage2scene"))->entities.size() == 4);
}

void metadata(const fs::path& root) {
    // Materials, the default material, then the primitives of meshes that the scene shows.
    const std::string gltf = R"({"scene":1,"scenes":[{"nodes":[0]},{"nodes":[1]}],
        "nodes":[{"mesh":0},{"children":[2,3]},{"mesh":2},{"mesh":1}],
        "materials":[{"name":"Bark"},{},{"name":"Bark"}],
        "meshes":[{"name":"Hidden","primitives":[{}]},{"name":"a/b","primitives":[{},{}]},{"primitives":[{}]}]})";
    std::vector<MetaAsset> assets;
    std::string error;
    CHECK(bundle_assets(gltf, "Assets/Tree", assets, error) && error.empty());
    const auto base = bundle_namespace("Assets/Tree");
    const std::vector<std::pair<std::string, std::uint64_t>> expected{{"Tree/Material/Bark#1", 1}, {"Tree/Material/Material 2", 2},
        {"Tree/Material/Bark#3", 3}, {"Tree/Mesh/a_b/1", 5}, {"Tree/Mesh/a_b/2", 6}, {"Tree/Mesh/Mesh 3", 7}};
    CHECK(assets.size() == expected.size());
    for (std::size_t i = 0; i < assets.size(); ++i) CHECK(assets[i].id == expected[i].first && assets[i].guid == base + expected[i].second);
    CHECK(base && !(base >> 63) && !(base & 0xFFFFF) && base != bundle_namespace("Assets/Tree2") && base == bundle_namespace("Assets/Tree"));
    // Fixed for all time: scripts and saved scenes hold these numbers.
    CHECK(bundle_namespace("") == (14695981039346656037ull & 0x7FFFFFFFFFF00000ull));
    for (const char* bad : {"", "{", "[]", R"({"scenes":[]  ,"nodes":[{"mesh":4}]})", R"({"scenes":[{}]})", R"({"scenes":[{"nodes":[9]}]})"}) {
        std::vector<MetaAsset> none;
        error.clear();
        const bool good = bundle_assets(bad, "Assets/X", none, error);
        CHECK(good ? none.empty() : !error.empty());
        CHECK(good == (std::string{bad} == "[]"));
    }
    // A node that is its own ancestor must not hang the scan.
    assets.clear();
    CHECK(bundle_assets(R"({"scenes":[{"nodes":[0]}],"nodes":[{"children":[0]}]})", "Assets/X", assets, error) && assets.empty());
    std::mt19937 random{4};
    for (int i = 0; i < 20000; ++i) {
        auto damaged = gltf;
        for (int n = 0; n < 3; ++n) damaged[random() % damaged.size()] = static_cast<char>(random());
        assets.clear();
        (void)bundle_assets(damaged, "Assets/X", assets, error);
    }

    const auto home = root / "meta";
    write(home / "sage2.project.json", read(fs::path{SAGE2_TEMPLATE_DIR} / "sage2.project.json"));
    write(home / "Sage2Starter.sln", "");
    write(home / "Scripts/Sage2Starter.Scripts.csproj", "");
    write(home / "Scenes/Main.sage2scene", "SAGE2SCENE 3\n");
    write(home / "Scenes/Caves/Deep \"one\".sage2scene", "SAGE2SCENE 3\n");
    write(home / "Assets/Tree/scene.gltf", gltf);
    write(home / "Assets/Tree/scene.sage_meta.json", "{}");
    write(home / "Assets/Bad/scene.gltf", "{");
    write(home / "Assets/Bad/scene.sage_meta.json", "{}");
    write(home / "Assets/.hidden/scene.gltf", gltf);
    write(home / "Assets/.hidden/scene.sage_meta.json", "{}");
    write(home / "Assets/NotImported/scene.gltf", gltf);
    Diagnostics d;
    const auto project = load_project(home, d);
    CHECK(project && !metadata_current(*project, d));
    d.clear();
    const auto wrote = write_metadata(*project, d);
    CHECK(wrote && *wrote && d.size() == 1 && d[0].where == "Assets/Bad/scene.gltf" && d[0].severity == Severity::Warning);
    const auto text = read(home / kMetadataPath);
    const auto again = write_metadata(*project, d);
    CHECK(again && !*again && metadata_current(*project, d) && read(home / kMetadataPath) == text);
    CHECK(text.find("{ \"id\": \"Caves/Deep \\\"one\\\"\", \"path\": \"Scenes/Caves/Deep \\\"one\\\".sage2scene\" }") != std::string::npos);
    CHECK(text.find("Tree/Mesh/a_b/2") != std::string::npos && text.find("hidden") == std::string::npos && text.find("NotImported") == std::string::npos);
    CHECK(text.find("\"Jump\", \"button\": 1") != std::string::npos && text.find("\"Mountain\", \"index\": 2") != std::string::npos);
    // No temporary file stays behind.
    CHECK(std::distance(fs::directory_iterator{home / ".sage2"}, fs::directory_iterator{}) == 1);

    // An import moves in under a clean, free name.
    write(root / "staging/scene.gltf", gltf);
    write(root / "staging/scene.sage_meta.json", "{}");
    write(root / "staging/textures/a.png", "png");
    const auto one = adopt_bundle(*project, root / "staging", " My tree (v2).blend"), two = adopt_bundle(*project, root / "staging", " My tree (v2).blend");
    CHECK(one && two && path_in_project(*project, *one) == "Assets/My_tree_v2_blend" && path_in_project(*project, *two) == "Assets/My_tree_v2_blend_2");
    CHECK(read(*two / "textures/a.png") == "png" && fs::exists(root / "staging/scene.gltf"));
    CHECK(!adopt_bundle(*project, root / "missing", "x") && !fs::exists(home / "Assets/x"));
    const auto odd = adopt_bundle(*project, root / "staging", "松/../..");
    CHECK(odd && path_in_project(*project, *odd) == "Assets/Imported");
    CHECK(std::distance(fs::directory_iterator{home / ".sage2"}, fs::directory_iterator{}) == 1);
    CHECK(path_in_project(*project, root / "staging").empty() && path_in_project(*project, home).empty());
#if !defined(_WIN32)
    fs::remove_all(home / ".sage2");
    write(home / ".sage2", "a file in the way");
    CHECK(!write_metadata(*project, d));
#endif
}
} // namespace

int main() {
    const auto root = fs::temp_directory_path() / ("sage2-project-" + std::to_string(std::random_device{}()));
    manifests();
    names();
    scenes();
    creation(root);
    metadata(root);
    fs::remove_all(root);
    std::puts("PASS project manifests, names, scenes, creation, build commands and script metadata");
}
