// SPDX-License-Identifier: Apache-2.0
// M3 Viewport Picking & 3D Transform Gizmo C11 ABI unit test.
#include <sage2/sage2_graphics_abi.h>
#include <sage2/sage2_lookdev_abi.h>
#include <sage2/sage2_viewport_abi.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <dlfcn.h>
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
} // namespace

int main() {
    Sage2EngineApi core{};
    Sage2GraphicsApi gfx{};
    Sage2LookDevApi ld{};
    Sage2ViewportApi vp{};
    ok(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(core), &core), "engine API");
    ok(sage2_get_graphics_api(SAGE2_GRAPHICS_ABI_VERSION, sizeof(gfx), &gfx), "graphics API");
    ok(sage2_get_lookdev_api(SAGE2_LOOKDEV_ABI_VERSION, sizeof(ld), &ld), "lookdev API");
    ok(sage2_get_viewport_api(SAGE2_VIEWPORT_ABI_VERSION, sizeof(vp), &vp), "viewport API");

    // Version & size guards
    Sage2ViewportApi bad{};
    require(sage2_get_viewport_api(99, sizeof(bad), &bad) == SAGE2_ERROR_ABI_VERSION, "vp version guard");
    require(sage2_get_viewport_api(SAGE2_VIEWPORT_ABI_VERSION, 8, &bad) == SAGE2_ERROR_BUFFER_SIZE, "vp size guard");

    Sage2Engine engine{};
    const Sage2EngineConfig cfg{SAGE2_ABI_VERSION, sizeof(cfg), 64, 64, nullptr, nullptr};
    ok(core.create(&cfg, &engine), "create engine");

    // Create Vulkan instance via graphics.create so Renderer exists for CPU BVH & camera ray-picking.
    void* vk = dlopen(SAGE2_VULKAN_LIBRARY, RTLD_NOW | RTLD_LOCAL);
    require(vk != nullptr, "dlopen vulkan");
    void* proc = dlsym(vk, "vkGetInstanceProcAddr");
    require(proc != nullptr, "vkGetInstanceProcAddr");
    const Sage2GraphicsConfig gcfg{SAGE2_GRAPHICS_ABI_VERSION, sizeof(gcfg),
        reinterpret_cast<std::uint64_t>(proc), nullptr, 0, 1};
    ok(gfx.create(engine, &gcfg), "graphics create");

    // Spawn a sphere at origin (0, 0.55, 0) and place camera looking directly at it from (0, 0.55, 3.5).
    Sage2AssetHandle sphere_m{}, mat_h{};
    ok(ld.create_primitive_mesh(engine, 0x4D330001ULL, SAGE2_PRIMITIVE_SPHERE, &sphere_m), "primitive sphere");
    const Sage2AssetData md{64, 0};
    ok(core.asset_create(engine, 0x4D330002ULL, SAGE2_ASSET_MATERIAL, &md, &mat_h), "material");

    Sage2Entity sphere_e{};
    ok(core.entity_create(engine, &sphere_e), "create sphere entity");
    Sage2Transform xf{}; xf.rotation.w = 1.0f; xf.scale = {1, 1, 1}; xf.position = {0.0f, 0.55f, 0.0f};
    ok(core.transform_set(engine, sphere_e, &xf), "set sphere transform");
    const Sage2Renderable rend{sphere_m, mat_h};
    ok(core.renderable_set(engine, sphere_e, &rend), "set renderable");

    Sage2Camera cam{};
    ok(ld.camera_get(engine, &cam), "camera_get");
    cam.position = {0.0f, 0.55f, 3.5f};
    cam.yaw_deg = 0.0f;
    cam.pitch_deg = 0.0f;
    cam.fov_y_deg = 45.0f;
    cam.focal_length_mm = 0.0f;
    ok(ld.camera_set(engine, &cam), "camera_set");

    // 1. Center ray hits sphere; far corner ray misses into sky.
    Sage2PickResult hit{};
    ok(vp.pick_ray(engine, 0.5f, 0.5f, 1.5f, &hit), "pick center");
    require(hit.entity == sphere_e && hit.gizmo_axis == SAGE2_GIZMO_AXIS_NONE, "center ray must hit sphere");
    require(hit.distance > 2.8f && hit.distance < 3.1f, "sphere hit distance ~ 3.5 - 0.55");
    require(hit.world_normal.z > 0.9f, "front-facing sphere normal must point +Z toward camera");

    Sage2PickResult miss{};
    ok(vp.pick_ray(engine, 0.05f, 0.05f, 1.5f, &miss), "pick sky corner");
    require(miss.entity == SAGE2_INVALID_ENTITY && miss.gizmo_axis == SAGE2_GIZMO_AXIS_NONE, "corner ray must miss");

    // 2. Enable Translate gizmo on sphere -> ray along +X axis must prioritize gizmo X handle!
    Sage2ViewportOverlay ov{sphere_e, SAGE2_GIZMO_MODE_TRANSLATE, SAGE2_GIZMO_AXIS_NONE, SAGE2_GIZMO_AXIS_NONE, 1u, 1.0f, 0u};
    ok(vp.overlay_set(engine, &ov), "overlay_set translate");
    Sage2ViewportOverlay ov_read{};
    ok(vp.overlay_get(engine, &ov_read), "overlay_get");
    require(ov_read.selected_entity == sphere_e && ov_read.gizmo_mode == SAGE2_GIZMO_MODE_TRANSLATE, "overlay roundtrip");

    Sage2PickResult x_pick{};
    ok(vp.pick_ray(engine, 0.55f, 0.50f, 1.5f, &x_pick), "pick gizmo +X");
    require(x_pick.gizmo_axis == SAGE2_GIZMO_AXIS_X && x_pick.entity == sphere_e, "must pick gizmo X axis handle");

    // 3. Test Translate, Rotate, and Scale gizmo_drag math!
    Sage2Transform moved{}, rotated{}, scaled{};
    ok(vp.gizmo_drag(engine, sphere_e, SAGE2_GIZMO_MODE_TRANSLATE, SAGE2_GIZMO_AXIS_X,
                     0.50f, 0.50f, 0.65f, 0.50f, 1.5f, &moved), "drag translate X");
    require(moved.position.x > 0.4f && std::abs(moved.position.y - 0.55f) < 1e-4f && std::abs(moved.position.z) < 1e-4f,
            "translate X must move only along +X");

    ok(vp.gizmo_drag(engine, sphere_e, SAGE2_GIZMO_MODE_ROTATE, SAGE2_GIZMO_AXIS_Z,
                     0.58f, 0.50f, 0.58f, 0.40f, 1.5f, &rotated), "drag rotate Z");
    require(std::abs(rotated.rotation.z) > 0.05f, "rotate Z must produce non-identity Z quaternion");

    ok(vp.gizmo_drag(engine, sphere_e, SAGE2_GIZMO_MODE_SCALE, SAGE2_GIZMO_AXIS_Y,
                     0.50f, 0.45f, 0.50f, 0.35f, 1.5f, &scaled), "drag scale Y");
    require(scaled.scale.y > 1.15f && std::abs(scaled.scale.x - 1.0f) < 1e-4f,
            "scale Y must grow only Y scale");

    Sage2GraphicsInfo seen{};
    ok(gfx.info(engine, &seen), "graphics info");
    if (!seen.sync_validation || seen.validation_errors || seen.validation_warnings) throw std::runtime_error(std::string{"Vulkan validation: "} + seen.diagnostic);
    ok(gfx.destroy(engine), "graphics destroy");
    ok(core.destroy(engine), "engine destroy");
    std::puts("PASS m3.picking-gizmo: BVH ray-picking, gizmo X/Y/Z handle priority, and Translate/Rotate/Scale 3D drag math");
    return 0;
}
