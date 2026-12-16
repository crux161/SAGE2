// SPDX-License-Identifier: Apache-2.0
// M2 Editor-only SQLite Asset DB, transitive reimport invalidation, deterministic
// flat binary manifest cooker, and zero-SQLite runtime manifest_load verification.
#include "asset_db.hpp"
#include <sage2/sage2_gameplay_abi.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {
void require(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}
void ok(Sage2Result r, const char* msg) {
    if (r != SAGE2_OK) {
        std::fprintf(stderr, "%s failed with status %d\n", msg, r);
        throw std::runtime_error(msg);
    }
}
std::string read_bytes(const std::filesystem::path& p) {
    std::ifstream in{p, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{in}, {}};
}
} // namespace

int main() {
    const auto tmp = std::filesystem::temp_directory_path() / "sage2_m2_assetdb_test";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::filesystem::create_directories(tmp);

    const auto tex_file = tmp / "albedo.png";
    const auto mesh_file = tmp / "dragon.obj";
    const auto scene_file = tmp / "showcase.scene";
    { std::ofstream(tex_file) << "TEXTURE_V1_BYTES"; }
    { std::ofstream(mesh_file) << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"; }
    { std::ofstream(scene_file) << "SCENE_V1"; }

    sage2::assetdb::AssetDatabase db;
    std::string err;
    require(db.open(tmp / "assets.db", &err), "open SQLite asset db");

    sage2::assetdb::AssetRecord r_tex{}, r_mesh{}, r_scene{};
    require(db.import_asset("textures/albedo.png", tex_file, SAGE2_ASSET_TEXTURE, 10, &r_tex, &err), "import tex");
    require(db.import_asset("meshes/dragon.obj", mesh_file, SAGE2_ASSET_MESH, 20, &r_mesh, &err), "import mesh");
    require(db.import_asset("materials/dragon.mat", scene_file, SAGE2_ASSET_MATERIAL, 30, &r_scene, &err), "import mat");

    // Dependency chain: mat -> mesh -> tex
    require(db.add_dependency(r_mesh.guid, r_tex.guid, &err), "dep mesh->tex");
    require(db.add_dependency(r_scene.guid, r_mesh.guid, &err), "dep mat->mesh");

    // SQLite Asset Browser search & type filtering
    const auto found_dragon = db.search("dragon");
    require(found_dragon.size() == 2, "search('dragon') must return mesh + mat");
    const auto only_meshes = db.search("dragon", SAGE2_ASSET_MESH);
    require(only_meshes.size() == 1 && only_meshes[0].guid == r_mesh.guid, "type filter must narrow to mesh");

    // Deterministic binary manifest cook (two independent cooks -> byte-for-byte identical!)
    const auto manifest_a = tmp / "out_a.sage2manifest";
    const auto manifest_b = tmp / "out_b.sage2manifest";
    sage2::assetdb::CookReport rep_a{}, rep_b{};
    require(db.cook_manifest(manifest_a, &rep_a, &err), "cook manifest A");
    require(db.cook_manifest(manifest_b, &rep_b, &err), "cook manifest B");
    require(rep_a.entry_count == 3 && rep_a.content_checksum == rep_b.content_checksum, "cook reports must match");
    require(read_bytes(manifest_a) == read_bytes(manifest_b), "cooked manifests must be byte-for-byte identical");

    // After cook, dirty flags must be cleared.
    for (const auto& rec : db.search()) require(!rec.dirty, "cooked asset must not be dirty");

    // Modify leaf texture on disk -> reimport_all() must detect change AND transitively dirty mesh + mat!
    { std::ofstream(tex_file) << "TEXTURE_V2_MODIFIED_CONTENT"; }
    sage2::assetdb::ReimportReport rrep{};
    require(db.reimport_all(&rrep, &err), "reimport_all");
    require(rrep.scanned == 3 && rrep.changed == 1 && rrep.invalidated_dependents == 2,
            "reimport must invalidate transitive dependents (mesh + mat)");
    for (const auto& rec : db.search()) require(rec.dirty, "all transitive dependents must be marked dirty");

    // Re-cook after change -> checksum must differ!
    sage2::assetdb::CookReport rep_c{};
    require(db.cook_manifest(manifest_a, &rep_c, &err), "cook after reimport");
    require(rep_c.content_checksum != rep_a.content_checksum, "checksum must change after asset edit");
    db.close();

    // Runtime manifest_load (ZERO SQLite; delete DB first to prove runtime independence!)
    std::filesystem::remove(tmp / "assets.db", ec);
    Sage2EngineApi core{};
    Sage2GameplayApi gp{};
    ok(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(core), &core), "engine API");
    ok(sage2_get_gameplay_api(SAGE2_GAMEPLAY_ABI_VERSION, sizeof(gp), &gp), "gameplay API");
    Sage2Engine engine{};
    const Sage2EngineConfig cfg{SAGE2_ABI_VERSION, sizeof(cfg), 64, 64, nullptr, nullptr};
    ok(core.create(&cfg, &engine), "create engine");

    const std::string mp = manifest_a.string();
    std::uint32_t loaded = 0;
    ok(gp.manifest_load(engine, {mp.data(), static_cast<std::uint32_t>(mp.size()), 0}, &loaded), "runtime manifest_load");
    require(loaded == 3, "runtime manifest_load must populate all 3 entries");

    Sage2AssetHandle h_mesh{};
    ok(core.asset_find(engine, r_mesh.guid, SAGE2_ASSET_MESH, &h_mesh), "find cooked mesh GUID");
    // Wrong-type rejection & stale handle rejection after destroy
    Sage2AssetHandle wrong{};
    require(core.asset_find(engine, r_mesh.guid, SAGE2_ASSET_TEXTURE, &wrong) == SAGE2_ERROR_ASSET_TYPE,
            "wrong-type lookup must fail");
    ok(core.asset_destroy(engine, h_mesh), "destroy cooked mesh");
    Sage2AssetInfo info{};
    require(core.asset_get_info(engine, h_mesh, &info) == SAGE2_ERROR_HANDLE, "stale handle must fail");

    ok(core.destroy(engine), "destroy engine");
    std::filesystem::remove_all(tmp, ec);
    std::puts("PASS m2.assetdb-cooker: SQLite SHA-256 import, transitive reimport invalidation, deterministic cook, zero-SQLite runtime manifest_load");
    return 0;
}
