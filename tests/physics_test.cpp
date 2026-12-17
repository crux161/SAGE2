// SPDX-License-Identifier: Apache-2.0
// M2 Jolt Physics + Gameplay ABI unit test (drop, contacts, trigger, pose/velocity reset, quiesce, teardown).
#include <sage2/sage2_gameplay_abi.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <vector>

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
    Sage2GameplayApi gp{};
    ok(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(core), &core), "engine API");
    ok(sage2_get_gameplay_api(SAGE2_GAMEPLAY_ABI_VERSION, sizeof(gp), &gp), "gameplay API");

    // Version & size guards.
    Sage2GameplayApi bad{};
    require(sage2_get_gameplay_api(99, sizeof(bad), &bad) == SAGE2_ERROR_ABI_VERSION, "gp version guard");
    require(sage2_get_gameplay_api(SAGE2_GAMEPLAY_ABI_VERSION, 8, &bad) == SAGE2_ERROR_BUFFER_SIZE, "gp size guard");

    Sage2Engine engine{};
    const Sage2EngineConfig cfg{SAGE2_ABI_VERSION, sizeof(cfg), 128, 128, nullptr, nullptr};
    ok(core.create(&cfg, &engine), "create engine");

    // Static floor at y = -0.5 (top surface at y = 0.0)
    Sage2Entity floor_e{}, ball_e{}, sensor_e{};
    ok(core.entity_create(engine, &floor_e), "floor entity");
    ok(core.entity_create(engine, &ball_e), "ball entity");
    ok(core.entity_create(engine, &sensor_e), "sensor entity");

    Sage2Transform xf{}; xf.rotation.w = 1.0f; xf.scale = {1, 1, 1};
    xf.position = {0.0f, -0.5f, 0.0f};
    ok(core.transform_set(engine, floor_e, &xf), "floor transform");
    Sage2PhysicsBodyDesc floor_desc{};
    floor_desc.shape_type = SAGE2_SHAPE_BOX;
    floor_desc.motion_type = SAGE2_MOTION_STATIC;
    floor_desc.half_extents = {10.0f, 0.5f, 10.0f};
    floor_desc.friction = 0.6f;
    floor_desc.restitution = 0.2f;
    ok(gp.physics_body_add(engine, floor_e, &floor_desc), "add floor body");

    // Dynamic sphere dropped from y = 2.0
    xf.position = {0.0f, 2.0f, 0.0f};
    ok(core.transform_set(engine, ball_e, &xf), "ball transform");
    Sage2PhysicsBodyDesc ball_desc{};
    ball_desc.shape_type = SAGE2_SHAPE_SPHERE;
    ball_desc.motion_type = SAGE2_MOTION_DYNAMIC;
    ball_desc.half_extents = {0.5f, 0.5f, 0.5f};
    ball_desc.mass = 1.0f;
    ball_desc.friction = 0.5f;
    ball_desc.restitution = 0.3f;
    ok(gp.physics_body_add(engine, ball_e, &ball_desc), "add ball body");

    // Goal trigger sensor at x = 2.0, y = 0.5
    xf.position = {2.0f, 0.5f, 0.0f};
    ok(core.transform_set(engine, sensor_e, &xf), "sensor transform");
    Sage2PhysicsBodyDesc sensor_desc{};
    sensor_desc.shape_type = SAGE2_SHAPE_BOX;
    sensor_desc.motion_type = SAGE2_MOTION_STATIC;
    sensor_desc.is_sensor = 1;
    sensor_desc.half_extents = {0.75f, 0.75f, 0.75f};
    ok(gp.physics_body_add(engine, sensor_e, &sensor_desc), "add sensor body");

    // Step 90 frames (1.5s) -> ball falls and hits floor, generating floor contact.
    bool saw_floor_contact = false;
    bool saw_trigger_contact = false;
    std::vector<Sage2ContactEvent> events(64);
    for (int i = 0; i < 90; ++i) {
        ok(gp.physics_step(engine, 1.0f / 60.0f), "step drop");
        std::uint32_t count = 0;
        ok(gp.physics_drain_contacts(engine, events.data(), static_cast<std::uint32_t>(events.size()), &count), "drain");
        for (std::uint32_t k = 0; k < count; ++k) {
            if ((events[k].entity_a == ball_e && events[k].entity_b == floor_e) ||
                (events[k].entity_b == ball_e && events[k].entity_a == floor_e)) {
                saw_floor_contact = true;
            }
        }
    }
    require(saw_floor_contact, "ball must collide with static floor and queue contact");
    Sage2Transform after_drop{};
    ok(core.transform_get(engine, ball_e, &after_drop), "ball transform after drop");
    require(after_drop.position.y > 0.35f && after_drop.position.y < 0.75f,
            "ball must settle on top of floor (y ~ 0.5)");

    // Apply +X impulse so ball rolls into sensor trigger.
    const Sage2Vec3 imp{6.0f, 0.0f, 0.0f};
    ok(gp.physics_add_impulse(engine, ball_e, &imp), "add impulse");
    for (int i = 0; i < 60; ++i) {
        ok(gp.physics_step(engine, 1.0f / 60.0f), "step roll");
        std::uint32_t count = 0;
        ok(gp.physics_drain_contacts(engine, events.data(), static_cast<std::uint32_t>(events.size()), &count), "drain roll");
        for (std::uint32_t k = 0; k < count; ++k) {
            if (events[k].is_trigger &&
                ((events[k].entity_a == ball_e && events[k].entity_b == sensor_e) ||
                 (events[k].entity_b == ball_e && events[k].entity_a == sensor_e))) {
                saw_trigger_contact = true;
            }
        }
    }
    require(saw_trigger_contact, "ball must trigger sensor contact");

    // Verify velocity is nonzero before reset, then reset BOTH pose AND linear/angular velocities!
    Sage2Vec3 lv{}, av{};
    ok(gp.physics_get_velocities(engine, ball_e, &lv, &av), "velocities before reset");
    require(std::abs(lv.x) > 0.5f, "ball must have +X velocity before reset");

    Sage2Transform reset_xf{}; reset_xf.rotation.w = 1.0f; reset_xf.scale = {1, 1, 1};
    reset_xf.position = {0.0f, 3.0f, 0.0f};
    const Sage2Vec3 zero{0.0f, 0.0f, 0.0f};
    ok(gp.physics_reset_pose(engine, ball_e, &reset_xf, &zero, &zero), "reset pose+vel");
    ok(gp.physics_get_velocities(engine, ball_e, &lv, &av), "velocities after reset");
    require(std::abs(lv.x) < 1e-4f && std::abs(lv.y) < 1e-4f && std::abs(lv.z) < 1e-4f, "linear vel must reset to zero");
    require(std::abs(av.x) < 1e-4f && std::abs(av.y) < 1e-4f && std::abs(av.z) < 1e-4f, "angular vel must reset to zero");

    // Verify quiesce clears queued contacts, and entity_destroy automatically tears down Jolt body!
    ok(gp.physics_quiesce(engine), "quiesce");
    std::uint32_t remaining = 99;
    ok(gp.physics_drain_contacts(engine, events.data(), static_cast<std::uint32_t>(events.size()), &remaining), "drain after quiesce");
    require(remaining == 0, "quiesce must clear pending contacts");

    ok(core.entity_destroy(engine, ball_e), "destroy ball entity");
    std::uint32_t exists = 1;
    ok(gp.physics_body_exists(engine, ball_e, &exists), "body exists after destroy");
    require(exists == 0, "entity_destroy must remove Jolt body cleanly");
    require(gp.physics_body_add(engine, ball_e, &ball_desc) == SAGE2_ERROR_HANDLE,
            "stale entity handle must be rejected by physics_body_add");

    ok(core.destroy(engine), "destroy engine");
    std::puts("PASS m2.physics-jolt: Jolt rigidbody drop, floor/trigger contacts, pose+velocity reset, quiesce, stale-handle teardown");
    return 0;
}
