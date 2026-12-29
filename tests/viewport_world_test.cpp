// SPDX-License-Identifier: Apache-2.0
// 64-bit viewport picking and gizmos: the same scene picked and dragged beside the origin, on the
// streamed world 6 km out, and 123,000 km out must give the same answers relative to the camera.
#include <sage2/sage2_graphics_abi.h>
#include <sage2/sage2_scene_abi.h>
#include <sage2/sage2_viewport_abi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <dlfcn.h>
#include <initializer_list>
#include <string>

namespace {
int failures = 0;
void check(bool cond, const char* msg) { if (!cond) { std::fprintf(stderr, "FAILED: %s\n", msg); ++failures; } }
void ok(Sage2Result r, const char* msg) { if (r != SAGE2_OK) { std::fprintf(stderr, "FAILED: %s (status %d)\n", msg, static_cast<int>(r)); ++failures; } }
double apart(const Sage2WorldPosition& a, const Sage2WorldPosition& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }
Sage2WorldPosition minus(const Sage2WorldPosition& a, const Sage2WorldPosition& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
constexpr float kAspect = 1.5f;

struct Answers {
    Sage2WorldPosition hit{}, handle{}, moved{}, child{};
    Sage2Quat turned{};
    float distance{}, handle_distance{}, grown{};
};
} // namespace

int main(int argc, char** argv) {
    const std::string path = argc > 1 ? argv[1] : "viewport_world_test.sageworld";
    Sage2EngineApi core{}; Sage2GraphicsApi gfx{}; Sage2LookDevApi ld{}; Sage2ViewportApi vp{}; Sage2WorldApi world{}; Sage2SceneApi scene{};
    ok(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof core, &core), "engine API");
    ok(sage2_get_graphics_api(SAGE2_GRAPHICS_ABI_VERSION, sizeof gfx, &gfx), "graphics API");
    ok(sage2_get_lookdev_api(SAGE2_LOOKDEV_ABI_VERSION, sizeof ld, &ld), "lookdev API");
    ok(sage2_get_viewport_api(SAGE2_VIEWPORT_ABI_VERSION, sizeof vp, &vp), "viewport API");
    ok(sage2_get_world_api(SAGE2_WORLD_ABI_VERSION, sizeof world, &world), "world API");
    ok(sage2_get_scene_api(SAGE2_SCENE_ABI_VERSION, sizeof scene, &scene), "scene API");
    if (failures) return 1;

    Sage2Engine engine{};
    const Sage2EngineConfig cfg{SAGE2_ABI_VERSION, sizeof cfg, 64, 64, nullptr, nullptr};
    ok(core.create(&cfg, &engine), "create engine");
    void* vk = dlopen(SAGE2_VULKAN_LIBRARY, RTLD_NOW | RTLD_LOCAL);
    void* proc = vk ? dlsym(vk, "vkGetInstanceProcAddr") : nullptr;
    if (!proc) { std::fputs("FAILED: Vulkan loader\n", stderr); return 1; }
    const Sage2GraphicsConfig gcfg{SAGE2_GRAPHICS_ABI_VERSION, sizeof gcfg, reinterpret_cast<std::uint64_t>(proc), nullptr, 0, 1};
    ok(gfx.create(engine, &gcfg), "graphics create");
    const Sage2WorldCookDesc desc{42, 0, 0, {}};
    Sage2WorldCookResult cooked{};
    const Sage2StringView view{path.data(), static_cast<std::uint32_t>(path.size()), 0u};
    ok(world.cook(engine, view, &desc, &cooked), "cook");
    ok(world.open(engine, view), "open");

    Sage2AssetHandle sphere{}, material{};
    ok(ld.create_primitive_mesh(engine, 0x4D380001ULL, SAGE2_PRIMITIVE_SPHERE, &sphere), "sphere");
    const Sage2AssetData md{64, 0};
    ok(core.asset_create(engine, 0x4D380002ULL, SAGE2_ASSET_MATERIAL, &md, &material), "material");
    Sage2Entity ball{}, turntable{}, rider{};
    for (auto e : {&ball, &turntable, &rider}) ok(core.entity_create(engine, e), "entity");
    const Sage2Renderable rend{sphere, material};
    ok(core.renderable_set(engine, ball, &rend), "renderable");
    ok(scene.parent_set(engine, rider, turntable), "parent");

    Sage2Camera lens{};
    ok(ld.camera_get(engine, &lens), "lens");
    lens.yaw_deg = 0.0f; lens.pitch_deg = 0.0f; lens.fov_y_deg = 45.0f; lens.focal_length_mm = 0.0f; lens.near_plane = 0.01f; lens.far_plane = 14000.0f;
    const auto overlay = [&](Sage2Entity e, std::uint32_t mode) {
        const Sage2ViewportOverlay ov{e, mode, 0u, 0u, 1u, 1.0f, 0u};
        ok(vp.overlay_set(engine, &ov), "overlay");
    };
    const auto place = [&](Sage2Entity e, const Sage2WorldPosition& p, const Sage2Quat& q) {
        const Sage2WorldTransform t{p, q, {1, 1, 1}, 0u};
        ok(world.entity_transform_set(engine, e, &t), "place entity");
    };
    // The camera at `eye`, a 1.1 m ball 3.5 m ahead of it, and everything reported relative to the eye.
    const auto measure = [&](const Sage2WorldPosition& eye) {
        Answers a{};
        ok(world.camera_set(engine, &eye, &lens), "camera");
        const Sage2WorldPosition at{eye.x, eye.y, eye.z - 3.5};
        place(ball, at, {0, 0, 0, 1});
        overlay(ball, SAGE2_GIZMO_MODE_NONE);
        Sage2WorldPickResult pick{};
        ok(vp.pick_ray_world(engine, 0.53f, 0.46f, kAspect, &pick), "pick");
        check(pick.hit == SAGE2_PICK_ENTITY && pick.entity == ball, "the ball is picked");
        a.hit = minus(pick.position, eye); a.distance = pick.distance;
        overlay(ball, SAGE2_GIZMO_MODE_TRANSLATE);
        ok(vp.pick_ray_world(engine, 0.55f, 0.50f, kAspect, &pick), "pick handle");
        check(pick.hit == SAGE2_PICK_GIZMO && pick.gizmo_axis == SAGE2_GIZMO_AXIS_X && pick.entity == ball, "the X handle is picked");
        a.handle = minus(pick.position, eye); a.handle_distance = pick.distance;
        Sage2WorldTransform t{};
        ok(vp.gizmo_drag_world(engine, ball, SAGE2_GIZMO_MODE_TRANSLATE, SAGE2_GIZMO_AXIS_X, 0.55f, 0.50f, 0.61f, 0.50f, kAspect, &t), "drag X");
        check(t.position.y == at.y && t.position.z == at.z, "the other axes keep every bit");
        a.moved = minus(t.position, at);
        // The handle grabbed is still the one under the cursor after the move.
        ok(world.entity_transform_set(engine, ball, &t), "apply drag");
        ok(vp.pick_ray_world(engine, 0.61f, 0.50f, kAspect, &pick), "pick after the drag");
        check(pick.hit == SAGE2_PICK_GIZMO && pick.gizmo_axis == SAGE2_GIZMO_AXIS_X, "the handle follows the cursor");
        place(ball, at, {0, 0, 0, 1});
        ok(vp.gizmo_drag_world(engine, ball, SAGE2_GIZMO_MODE_ROTATE, SAGE2_GIZMO_AXIS_Z, 0.58f, 0.50f, 0.58f, 0.40f, kAspect, &t), "turn Z");
        check(apart(t.position, at) == 0.0, "turning keeps every bit of the position");
        a.turned = t.rotation;
        ok(vp.gizmo_drag_world(engine, ball, SAGE2_GIZMO_MODE_SCALE, SAGE2_GIZMO_AXIS_Y, 0.50f, 0.45f, 0.50f, 0.35f, kAspect, &t), "scale Y");
        a.grown = t.scale.y;
        // A child 2 m out on a parent turned a quarter about Y: world X is its local Z.
        const float h = std::sqrt(0.5f);
        place(turntable, at, {0, h, 0, h});
        place(rider, {0.0, 0.0, 2.0}, {0, 0, 0, 1});
        overlay(rider, SAGE2_GIZMO_MODE_TRANSLATE);
        ok(vp.gizmo_drag_world(engine, rider, SAGE2_GIZMO_MODE_TRANSLATE, SAGE2_GIZMO_AXIS_X, 0.50f, 0.50f, 0.56f, 0.50f, kAspect, &t), "drag a child");
        a.child = t.position;
        return a;
    };
    const auto compare = [&](const char* where, const Answers& a, const Answers& b) {
        const double hit = apart(a.hit, b.hit), handle = apart(a.handle, b.handle), moved = apart(a.moved, b.moved), child = apart(a.child, b.child);
        std::printf("%-18s pick %.2e m  handle %.2e m  drag %.2e m  child %.2e m\n", where, hit, handle, moved, child);
        check(hit < 2e-5 && handle < 2e-5 && moved < 2e-5 && child < 2e-5, "answers do not depend on the distance from the origin");
        check(std::abs(a.distance - b.distance) < 2e-5f && std::abs(a.handle_distance - b.handle_distance) < 2e-5f, "distances agree");
        check(std::abs(a.turned.z - b.turned.z) < 1e-5f && std::abs(a.turned.w - b.turned.w) < 1e-5f && std::abs(a.grown - b.grown) < 1e-5f, "turning and scaling agree");
    };
    // High above any ground, so only the entities are in view.
    const auto home = measure({0.0, 3000.0, 0.0});
    check(home.moved.x > 0.2 && home.moved.x < 2.0 && std::abs(home.child.z - 2.0) > 0.1 && std::abs(home.child.x) < 1e-5, "reference drags move along the dragged axis");
    check(std::abs(home.turned.z) > 0.05f && home.grown > 1.15f, "reference turn and scale");
    compare("9.9 km", measure({9876.123456789, 3000.0123456789, 1987.0987654321}), home);
    compare("123,456 km", measure({123456789.015625, 3000.001953125, 98765432.0009765625}), home);
    {
        // What the 32-bit entry points can say out there, for the record: they round to 8 m.
        Sage2PickResult narrow{};
        overlay(ball, SAGE2_GIZMO_MODE_NONE);
        ok(vp.pick_ray(engine, 0.53f, 0.46f, kAspect, &narrow), "32-bit pick");
        check(narrow.entity == ball && std::abs(narrow.distance - home.distance) < 2e-5f, "the 32-bit pick still finds the right entity");
    }

    // Streamed ground hides what is behind it, and does not hide what stands on it.
    {
        Sage2WorldPosition spot{};
        ok(world.route_point(engine, 6200.0, &spot), "route");
        Sage2WorldSurfaceSample s{};
        const Sage2WorldPosition above{spot.x, 5000.0, spot.z};
        ok(world.sample_surface(engine, &above, &s), "ground");
        lens.pitch_deg = -89.0f;
        const Sage2WorldPosition eye{spot.x, s.height + 40.0, spot.z};
        ok(world.camera_set(engine, &eye, &lens), "look down");
        overlay(SAGE2_INVALID_ENTITY, SAGE2_GIZMO_MODE_NONE);
        place(ball, {spot.x, s.height + 0.55, spot.z - 0.7}, {0, 0, 0, 1});
        Sage2WorldPickResult pick{};
        ok(vp.pick_ray_world(engine, 0.5f, 0.5f, kAspect, &pick), "pick on the ground");
        check(pick.hit == SAGE2_PICK_ENTITY && pick.entity == ball, "an entity standing on the ground is picked");
        place(ball, {spot.x, s.height - 6.0, spot.z - 0.7}, {0, 0, 0, 1});
        ok(vp.pick_ray_world(engine, 0.5f, 0.5f, kAspect, &pick), "pick through the ground");
        Sage2WorldSurfaceSample under{};
        const Sage2WorldPosition over{pick.position.x, 5000.0, pick.position.z};
        ok(world.sample_surface(engine, &over, &under), "ground under the pick");
        check(pick.hit == SAGE2_PICK_WORLD && pick.entity == SAGE2_INVALID_ENTITY, "a buried entity is not");
        check(std::abs(pick.position.y - under.height) < 0.05 && std::abs(pick.distance - 40.0f) < 1.5f && pick.normal.y > 0.5f, "the pick lies on the ground");
        overlay(ball, SAGE2_GIZMO_MODE_TRANSLATE);
        bool handle = false;
        for (float x = 0.5f; x < 0.62f && !handle; x += 0.005f) { ok(vp.pick_ray_world(engine, x, 0.5f, kAspect, &pick), "handle scan"); handle = pick.hit == SAGE2_PICK_GIZMO; }
        check(handle, "handles stay reachable through the ground, as they are drawn");
        lens.pitch_deg = 60.0f;
        overlay(SAGE2_INVALID_ENTITY, SAGE2_GIZMO_MODE_NONE);
        ok(world.camera_set(engine, &eye, &lens), "look up");
        ok(vp.pick_ray_world(engine, 0.5f, 0.5f, kAspect, &pick), "pick the sky");
        check(pick.hit == SAGE2_PICK_NOTHING && pick.entity == SAGE2_INVALID_ENTITY && pick.distance == 0.0f, "the sky is nothing");
    }
    Sage2WorldPickResult pick{};
    Sage2WorldTransform t{};
    check(vp.pick_ray_world(engine, NAN, 0.5f, kAspect, &pick) == SAGE2_ERROR_ARGUMENT, "NaN is refused");
    check(vp.pick_ray_world(engine, 0.5f, 0.5f, kAspect, nullptr) == SAGE2_ERROR_ARGUMENT, "a null result is refused");
    check(vp.gizmo_drag_world(engine, ball, SAGE2_GIZMO_MODE_TRANSLATE, 4u, 0, 0, 0, 0, kAspect, &t) == SAGE2_ERROR_ARGUMENT, "an unknown axis is refused");
    ok(core.entity_destroy(engine, ball), "destroy");
    check(vp.gizmo_drag_world(engine, ball, SAGE2_GIZMO_MODE_TRANSLATE, 1u, 0.5f, 0.5f, 0.6f, 0.5f, kAspect, &t) == SAGE2_ERROR_HANDLE, "a dead entity is refused");

    Sage2GraphicsInfo seen{};
    ok(gfx.info(engine, &seen), "graphics info");
    check(seen.sync_validation && !seen.validation_errors && !seen.validation_warnings, "no Vulkan validation messages");
    ok(gfx.destroy(engine), "graphics destroy");
    ok(core.destroy(engine), "engine destroy");
    std::remove(path.c_str());
    if (!failures) std::puts("PASS m8.picking-gizmo-64");
    return failures ? 1 : 0;
}
