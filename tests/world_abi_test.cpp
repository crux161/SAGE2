// SPDX-License-Identifier: Apache-2.0
// M8 headless world ABI: guards, cook/open, 64-bit entities, colliders far from the origin, foci, overrides.
#include <sage2/sage2_world_abi.h>
#include <sage2/sage2_fields_abi.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {
int failures = 0;
void check(bool cond, const char* msg) { if (!cond) { std::fprintf(stderr, "FAILED: %s\n", msg); ++failures; } }
void ok(Sage2Result r, const char* msg) { if (r != SAGE2_OK) { std::fprintf(stderr, "FAILED: %s (status %d)\n", msg, static_cast<int>(r)); ++failures; } }
} // namespace

int main(int argc, char** argv) {
    const std::string path = argc > 1 ? argv[1] : "world_abi_test.sageworld";
    const auto text = [](const std::string& t) { return Sage2StringView{t.data(), static_cast<std::uint32_t>(t.size()), 0u}; };
    const Sage2StringView view = text(path);
    Sage2EngineApi core{}; Sage2GameplayApi gp{}; Sage2WorldApi world{};
    ok(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof core, &core), "engine API");
    ok(sage2_get_gameplay_api(SAGE2_GAMEPLAY_ABI_VERSION, sizeof gp, &gp), "gameplay API");
    check(sage2_get_world_api(99, sizeof world, &world) == SAGE2_ERROR_ABI_VERSION, "version guard");
    check(sage2_get_world_api(SAGE2_WORLD_ABI_VERSION, 8, &world) == SAGE2_ERROR_BUFFER_SIZE, "size guard");
    ok(sage2_get_world_api(SAGE2_WORLD_ABI_VERSION, sizeof world, &world), "world API");
    if (failures) return 1;

    Sage2Engine engine{};
    const Sage2EngineConfig cfg{SAGE2_ABI_VERSION, sizeof cfg, 128, 128, nullptr, nullptr};
    ok(core.create(&cfg, &engine), "create engine");
    Sage2WorldStats stats{};
    check(world.stats_get(engine, &stats) != SAGE2_OK, "stats need an open world");
    const std::string missing = path + ".missing";
    check(world.open(engine, text(missing)) != SAGE2_OK, "missing file is refused");

    // The world is cooked from a biome file of our own: the built-in one with thicker forest mist.
    std::uint32_t length{};
    ok(world.biomes_text(engine, nullptr, 0, &length), "biome text length");
    std::string biomes(length, '\0');
    check(world.biomes_text(engine, biomes.data(), length - 1, &length) == SAGE2_ERROR_CAPACITY, "biome text needs room");
    ok(world.biomes_text(engine, biomes.data(), length, &length), "biome text");
    const std::string from = "fog = 1500, 22, 16;";
    check(biomes.find(from) != std::string::npos, "built-in forest fog");
    std::string broken = biomes;
    biomes.replace(biomes.find(from), from.size(), "fog = 900, 22, 16;");
    broken.replace(broken.find(from), from.size(), "fog = thick;");
    char why[128]{};
    ok(world.biomes_check(text(biomes), why, sizeof why), "biome check");
    check(why[0] == '\0', "no message for a good biome file");
    check(world.biomes_check(text(broken), why, sizeof why) == SAGE2_ERROR_ARGUMENT && std::strstr(why, "unknown name 'thick'") && std::strncmp(why, "line ", 5) == 0, "a bad biome file is explained");
    check(world.biomes_check(text(broken), why, 5) == SAGE2_ERROR_ARGUMENT && std::strcmp(why, "line") == 0, "the message is cut to fit");
    Sage2WorldCookDesc desc{42, 0, 0, text(broken)};
    Sage2WorldCookResult cooked{};
    check(world.cook(engine, view, &desc, &cooked) == SAGE2_ERROR_ARGUMENT, "a bad biome file is not cooked");
    desc.utf8_biomes = text(biomes);
    ok(world.cook(engine, view, &desc, &cooked), "cook");
    check(cooked.nodes > 1000 && cooked.volume_nodes > 0 && cooked.file_bytes < cooked.raw_bytes, "cook result");
    ok(world.open(engine, view), "open");
    std::string kept(biomes.size(), '\0');
    ok(world.biomes_text(engine, kept.data(), static_cast<std::uint32_t>(kept.size()), &length), "biome text of the world");
    check(kept == biomes && length == biomes.size(), "the world file keeps its biomes");
    const std::string cube = "LUT_3D_SIZE 2\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n";
    ok(world.grade_cube_set(engine, SAGE2_BIOME_CITY, text(cube), why, sizeof why), "grade cube");
    check(world.grade_cube_set(engine, SAGE2_BIOME_CITY, text(cube.substr(0, 38)), why, sizeof why) == SAGE2_ERROR_ARGUMENT && std::strstr(why, "fewer colours"), "a short cube is explained");
    check(world.grade_cube_set(engine, SAGE2_BIOME_COUNT, text(cube), why, sizeof why) == SAGE2_ERROR_ARGUMENT, "grade biome range");
    ok(world.grade_cube_set(engine, SAGE2_BIOME_CITY, Sage2StringView{}, nullptr, 0), "the file's own grade again");

    // 64-bit entity round trip far beyond float precision.
    Sage2Entity ball{};
    ok(core.entity_create(engine, &ball), "entity");
    Sage2WorldTransform xf{};
    xf.position = {123456789.015625, -4321.001953125, 98765432.0009765625};
    xf.rotation.w = 1.0f; xf.scale = {1, 1, 1};
    ok(world.entity_transform_set(engine, ball, &xf), "entity set");
    Sage2WorldTransform back{};
    ok(world.entity_transform_get(engine, ball, &back), "entity get");
    check(back.position.x == xf.position.x && back.position.y == xf.position.y && back.position.z == xf.position.z, "positions are exact doubles");
    xf.position.x = NAN;
    check(world.entity_transform_set(engine, ball, &xf) == SAGE2_ERROR_ARGUMENT, "NaN position is refused");

    Sage2Camera lens{};
    ok([&] { Sage2WorldPosition p{}, o{}; return world.camera_get(engine, &p, &o); }(), "camera get");
    lens.fov_y_deg = 60.0f; lens.near_plane = 0.1f; lens.far_plane = 20000.0f;

    // A body dropped 9.9 km from the origin must land on the streamed terrain collider.
    Sage2WorldPosition ground{};
    ok(world.route_point(engine, 6200.0, &ground), "route point");
    Sage2WorldSurfaceSample sample{};
    ok(world.sample_surface(engine, &ground, &sample), "sample");
    Sage2WorldPosition eye{ground.x, sample.height + 4.0, ground.z};
    ok(world.camera_set(engine, &eye, &lens), "camera set");
    const auto settle = [&] {
        // By the clock, not by a frame count: sanitizer builds load a node many times slower.
        const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(90);
        for (int i = 0; std::chrono::steady_clock::now() < give_up; ++i) {
            ok(world.update(engine, 1.0f / 60.0f), "update");
            ok(world.stats_get(engine, &stats), "stats");
            if (i > 20 && stats.inflight_nodes == 0 && stats.colliders > 0) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        check(false, "streaming settles");
    };
    settle();
    check(stats.resident_nodes > 0 && stats.colliders > 0, "nodes and colliders streamed in");
    check(stats.resident_pages <= stats.page_budget, "page budget holds");

    xf.position = {ground.x, sample.height + 3.0, ground.z};
    ok(world.entity_transform_set(engine, ball, &xf), "place ball");
    Sage2PhysicsBodyDesc body{};
    body.shape_type = SAGE2_SHAPE_SPHERE; body.motion_type = SAGE2_MOTION_DYNAMIC;
    body.half_extents = {0.25f, 0.25f, 0.25f}; body.mass = 10.0f; body.friction = 0.9f;
    ok(gp.physics_body_add(engine, ball, &body), "ball body");
    for (int i = 0; i < 90; ++i) ok(gp.physics_step(engine, 1.0f / 60.0f), "physics step");
    ok(world.entity_transform_get(engine, ball, &back), "ball position");
    const Sage2WorldPosition rest{back.position.x, back.position.y + 1.0, back.position.z};
    ok(world.sample_surface(engine, &rest, &sample), "sample at rest");
    std::printf("ball at %.4f %.4f %.4f, ground %.4f, colliders %u\n", back.position.x, back.position.y, back.position.z, sample.height, stats.colliders);
    check(std::abs(back.position.y - sample.height - 0.25) < 0.35, "ball rests on the streamed terrain");

    // Touching the streamed world is reported, with no entity on its side.
    {
        std::vector<Sage2ContactEvent> events(256); std::uint32_t n = 0;
        ok(gp.physics_drain_contacts(engine, events.data(), 256, &n), "contacts");
        bool world_side = false;
        for (std::uint32_t i = 0; i < n; ++i) world_side = world_side || ((events[i].entity_a == ball) != (events[i].entity_b == ball) && (events[i].entity_a == SAGE2_INVALID_ENTITY || events[i].entity_b == SAGE2_INVALID_ENTITY));
        check(world_side, "landing on streamed ground is a contact event");
    }
    // 64-bit rays find the ground and the ball.
    Sage2WorldRayHit hit{};
    Sage2WorldRay ray{{ground.x + 3.0, sample.height + 40.0, ground.z}, {0, -2, 0}, 200.0f};
    ok(world.raycast(engine, &ray, &hit), "ray");
    Sage2WorldSurfaceSample under{};
    ok(world.sample_surface(engine, &ray.origin, &under), "sample under ray");
    check(hit.hit == 1 && hit.entity == SAGE2_INVALID_ENTITY && std::abs(hit.position.y - under.height) < 0.4 && hit.normal.y > 0.3f, "ray hits streamed ground");
    ray.origin = {back.position.x, back.position.y + 10.0, back.position.z};
    ok(world.raycast(engine, &ray, &hit), "ray at ball");
    check(hit.hit == 1 && hit.entity == ball && std::abs(hit.distance_m - 9.75f) < 0.02f, "ray hits the ball first");
    ray.direction = {0, 0, 0};
    check(world.raycast(engine, &ray, &hit) == SAGE2_ERROR_ARGUMENT, "zero direction is refused");

    // Reset keeps the 64-bit position the float pose only mirrors.
    {
        Sage2Transform pose{}; Sage2Vec3 still{};
        ok(core.transform_get(engine, ball, &pose), "float pose");
        ok(world.entity_transform_get(engine, ball, &back), "exact pose");
        ok(gp.physics_reset_pose(engine, ball, &pose, &still, &still), "reset pose");
        Sage2WorldTransform after{};
        ok(world.entity_transform_get(engine, ball, &after), "pose after reset");
        check(after.position.x == back.position.x && after.position.z == back.position.z, "reset does not round");
    }
    // M9: a crate pushed along the road slides further when it has iced over, and as far as before once that is gone.
    {
        Sage2FieldsApi fields{};
        ok(sage2_get_fields_api(SAGE2_FIELDS_ABI_VERSION, sizeof fields, &fields), "fields API");
        Sage2Entity crate{};
        ok(core.entity_create(engine, &crate), "crate");
        Sage2PhysicsBodyDesc box{};
        box.shape_type = SAGE2_SHAPE_BOX; box.motion_type = SAGE2_MOTION_DYNAMIC;
        box.half_extents = {0.4f, 0.2f, 0.4f}; box.mass = 20.0f; box.friction = 0.8f;
        Sage2WeatherState dry{}, icy{};
        ok(fields.weather_state_get(engine, &dry), "weather");
        icy = dry; icy.ice = 1.0f; icy.temperature_c = icy.target.temperature_c = -10.0f;
        double slid[3]{};
        for (int run = 0; run < 3; ++run) {
            ok(fields.weather_state_set(engine, run == 1 ? &icy : &dry), "set weather");
            Sage2WorldTransform at{};
            at.position = {ground.x, ground.y + 0.25, ground.z}; at.rotation.w = 1.0f; at.scale = {1, 1, 1};
            ok(world.entity_transform_set(engine, crate, &at), "place crate");
            if (!run) ok(gp.physics_body_add(engine, crate, &box), "crate body");
            ok(world.entity_transform_get(engine, crate, &at), "crate placed");
            Sage2Transform pose{};
            ok(core.transform_get(engine, crate, &pose), "crate pose");
            const Sage2Vec3 push{5.0f, 0.0f, 0.0f}, none{};
            ok(gp.physics_reset_pose(engine, crate, &pose, &push, &none), "push crate");
            for (int i = 0; i < 60; ++i) ok(gp.physics_step(engine, 1.0f / 60.0f), "slide");
            Sage2WorldTransform end{};
            ok(world.entity_transform_get(engine, crate, &end), "crate slid");
            slid[run] = std::hypot(end.position.x - at.position.x, end.position.z - at.position.z);
        }
        std::printf("crate slides %.2f m dry, %.2f m on ice, %.2f m dry again\n", slid[0], slid[1], slid[2]);
        check(slid[1] > slid[0] * 1.5, "ice is slippery");
        check(std::abs(slid[2] - slid[0]) < 0.05, "dry ground is as it was");
        ok(gp.physics_body_remove(engine, crate), "remove crate body");
        ok(core.entity_destroy(engine, crate), "destroy crate");
    }
    // The ball waits for its ground while the camera is 5 km away, and is still there afterwards.
    {
        ok(world.entity_transform_get(engine, ball, &back), "ball before leaving");
        Sage2WorldPosition away{};
        ok(world.route_point(engine, 900.0, &away), "away");
        ok(world.camera_set(engine, &away, &lens), "leave");
        settle();
        for (int i = 0; i < 240; ++i) { ok(world.update(engine, 1.0f / 60.0f), "update away"); ok(gp.physics_step(engine, 1.0f / 60.0f), "step away"); }
        Sage2WorldTransform later{};
        ok(world.entity_transform_get(engine, ball, &later), "ball while away");
        check(std::abs(later.position.y - back.position.y) < 0.5, "a body without ground is held");
        ok(world.camera_set(engine, &eye, &lens), "return");
        settle();
        for (int i = 0; i < 120; ++i) ok(gp.physics_step(engine, 1.0f / 60.0f), "step back");
        ok(world.entity_transform_get(engine, ball, &later), "ball after return");
        std::printf("ball %.3f %.3f %.3f before, %.3f %.3f %.3f after\n", back.position.x, back.position.y, back.position.z, later.position.x, later.position.y, later.position.z);
        const Sage2WorldPosition head{later.position.x, later.position.y + 1.0, later.position.z};
        ok(world.sample_surface(engine, &head, &under), "ground after return");
        check(std::abs(later.position.y - under.height - 0.25) < 0.35, "and rests on the ground again after the return");
    }
    // M9: on the sea a crate and a raft float with the waves, and a stone sinks.
    {
        Sage2FieldsApi fields{};
        ok(sage2_get_fields_api(SAGE2_FIELDS_ABI_VERSION, sizeof fields, &fields), "fields API");
        Sage2WeatherState calm{};
        ok(fields.weather_state_get(engine, &calm), "weather");
        auto rough = calm; rough.sea_wind_x = 0.0f; rough.sea_wind_z = -9.0f;
        ok(fields.weather_state_set(engine, &rough), "a rough sea");
        Sage2WaterSample water{}, again{};
        ok(fields.water_sample(engine, &ground, &water), "water on the road");
        check(water.water == 0 && water.depth_m <= 0.0f, "the road is dry");
        const Sage2WorldPosition nowhere{NAN, 0, 0};
        check(fields.water_sample(engine, &nowhere, &water) == SAGE2_ERROR_ARGUMENT && fields.water_sample(engine, &ground, nullptr) == SAGE2_ERROR_ARGUMENT, "bad questions are refused");
        for (const bool far : {false, true}) { // near the road the bed is solid; further out only the water carries anything
            Sage2WorldPosition deep{}; float best = 0;
            for (double x = far ? -2000 : 0; x < (far ? -1000 : 3000); x += 50) for (double z = far ? 2000 : 200; z < (far ? 3000 : 1000); z += 50) {
                const Sage2WorldPosition p{x, 0, z};
                ok(fields.water_sample(engine, &p, &water), "water");
                if (water.depth_m > 12.0f && water.openness > best) { best = water.openness; deep = {x, water.height, z}; }
            }
            check(best > 0.5f, "there is open water");
            const Sage2WorldPosition over{deep.x, deep.y + 6.0, deep.z};
            ok(world.camera_set(engine, &over, &lens), "to the sea");
            settle();
            struct Thing { Sage2Entity id; Sage2Vec3 half; float mass; double off, most; } things[3] = {{{}, {0.4f, 0.4f, 0.4f}, 256.0f, 0, 0}, {{}, {2.0f, 0.3f, 2.0f}, 2880.0f, 0, 0}, {{}, {0.3f, 0.3f, 0.3f}, 560.0f, 0, 0}};
            for (int i = 0; i < 3; ++i) {
                ok(core.entity_create(engine, &things[i].id), "thing");
                Sage2WorldTransform put{}; put.position = {deep.x + i * 8.0, deep.y + 1.5, deep.z}; put.rotation.w = 1.0f; put.scale = {1, 1, 1};
                ok(world.entity_transform_set(engine, things[i].id, &put), "place thing");
                Sage2PhysicsBodyDesc b{};
                b.shape_type = SAGE2_SHAPE_BOX; b.motion_type = SAGE2_MOTION_DYNAMIC; b.half_extents = things[i].half; b.mass = things[i].mass; b.friction = 0.5f;
                ok(gp.physics_body_add(engine, things[i].id, &b), "thing body");
            }
            double low = 1e9, high = -1e9;
            double bed = 0; // y
            for (int i = 0; i < 1800; ++i) {
                ok(gp.physics_step(engine, 1.0f / 60.0f), "float");
                if (i < 300) continue;
                for (auto& t : things) {
                    Sage2WorldTransform now{};
                    ok(world.entity_transform_get(engine, t.id, &now), "thing position");
                    ok(fields.water_sample(engine, &now.position, &water), "water at the thing");
                    const double off = now.position.y - water.height;
                    if (&t == &things[2]) { t.off = now.position.y; const Sage2WorldPosition above{now.position.x, now.position.y + 1.0, now.position.z}; if (i == 1799) { ok(world.sample_surface(engine, &above, &sample), "bed"); bed = sample.height; } continue; }
                    t.off += off / 1500.0; t.most = std::max(t.most, std::abs(off));
                    if (&t == things) { low = std::min(low, now.position.y); high = std::max(high, now.position.y); }
                }
            }
            std::printf("sea at %.0f, %.0f, open %.2f; crate %+.3f m from the surface (at most %.2f), riding %.2f m up and down; raft %+.3f (%.2f); stone %.2f m above the bed at %.1f m\n",
                        deep.x, deep.z, static_cast<double>(best), things[0].off, things[0].most, high - low, things[1].off, things[1].most, things[2].off - bed, bed);
            check(std::abs(things[0].off - 0.01) < 0.10 && things[0].most < 0.6, "the crate floats with half of it under water");
            check(std::abs(things[1].off - 0.124) < 0.12 && things[1].most < 0.8, "the raft floats higher");
            check(high - low > 0.3, "the waves lift the crate");
            check(things[2].off - bed > 0.1 && things[2].off - bed < (far ? 4.0 : 0.7), "the stone sinks to the bed and stays there");
            ok(fields.water_sample(engine, &deep, &water), "water once"); ok(fields.water_sample(engine, &deep, &again), "water twice");
            check(std::memcmp(&water, &again, sizeof water) == 0, "the same answer twice");
            for (auto& t : things) { ok(gp.physics_body_remove(engine, t.id), "remove thing"); ok(core.entity_destroy(engine, t.id), "destroy thing"); }
        }
        ok(fields.weather_state_set(engine, &calm), "calm again");
        // Rivers: the water stands above the bed and runs downhill, and carries a crate along; next to the river it is dry.
        {
            // It winds in every world in its own way: this is its deepest place on a line across the valley.
            const auto deepest = [&](double middle, double z) {
                Sage2WorldPosition at{middle, 0.0, z};
                float most = -1.0f;
                for (double x = middle - 45.0; x <= middle + 45.0; x += 1.0) {
                    const Sage2WorldPosition here{x, 0.0, z};
                    Sage2WaterSample w{}; ok(fields.water_sample(engine, &here, &w), "look for the river");
                    if (w.water == 1 && w.height > 0.5 && w.depth_m > most) { most = w.depth_m; at.x = x; }
                }
                return at;
            };
            const Sage2WorldPosition river = deepest(2939.0, -236.0);
            ok(fields.water_sample(engine, &river, &water), "water in the river");
            Sage2WaterSample below{}, bank{};
            const Sage2WorldPosition lower = deepest(3050.0, 0.0), beside{river.x + 60.0, 0.0, -236.0};
            ok(fields.water_sample(engine, &lower, &below), "water further down"); ok(fields.water_sample(engine, &beside, &bank), "beside the river");
            const double pace = std::hypot(static_cast<double>(water.velocity.x), static_cast<double>(water.velocity.z));
            std::printf("river: %.2f m deep at %.2f m above the sea, %.2f m/s; 260 m further down %.2f m lower\n", static_cast<double>(water.depth_m), water.height, pace, water.height - below.height);
            check(water.water == 1 && water.depth_m > 0.4f && water.depth_m < 3.0f && pace > 1.0 && pace < 5.0 && below.water == 1 && below.height < water.height - 1.0, "a river runs downhill");
            check(bank.water == 0, "the bank is dry");
            const Sage2WorldPosition over{river.x, water.height + 5.0, river.z};
            ok(world.camera_set(engine, &over, &lens), "to the river");
            settle();
            Sage2Entity crate{};
            ok(core.entity_create(engine, &crate), "crate");
            Sage2WorldTransform put{}; put.position = {river.x, water.height + 0.5, river.z}; put.rotation.w = 1.0f; put.scale = {1, 1, 1};
            ok(world.entity_transform_set(engine, crate, &put), "place crate");
            Sage2PhysicsBodyDesc b{};
            b.shape_type = SAGE2_SHAPE_BOX; b.motion_type = SAGE2_MOTION_DYNAMIC; b.half_extents = {0.25f, 0.25f, 0.25f}; b.mass = 50.0f; b.friction = 0.5f;
            ok(gp.physics_body_add(engine, crate, &b), "crate body");
            Sage2WorldTransform now{};
            for (int i = 0; i < 360; ++i) ok(gp.physics_step(engine, 1.0f / 60.0f), "drift");
            ok(world.entity_transform_get(engine, crate, &now), "crate position");
            ok(fields.water_sample(engine, &now.position, &water), "water at the crate");
            const double went = std::hypot(now.position.x - river.x, now.position.z - river.z);
            std::printf("a crate went %.1f m down the river in 6 s and floats %+.2f m from its surface\n", went, now.position.y - water.height);
            check(went > 5.0 && water.water == 1 && std::abs(now.position.y - water.height) < 0.4, "the river carries a crate");
            ok(gp.physics_body_remove(engine, crate), "remove crate"); ok(core.entity_destroy(engine, crate), "destroy crate");
        }
        ok(world.camera_set(engine, &eye, &lens), "back to the road");
        settle();
    }
    // The road can be crossed: a ball dropped over a bridge deck stays on it.
    {
        double best = 0; Sage2WorldPosition deck{};
        for (double x = 200; x < 9800; x += 4) {
            Sage2WorldPosition p{}; ok(world.route_point(engine, x, &p), "route");
            const Sage2WorldPosition above{p.x, p.y + 1.0, p.z};
            Sage2WorldSurfaceSample s{}; ok(world.sample_surface(engine, &above, &s), "deck sample");
            if (p.y - s.height > best) { best = p.y - s.height; deck = p; check(std::abs(s.standing_height - p.y) < 0.2, "standing height knows the deck"); }
        }
        check(best > 8.0, "the route has a bridge");
        Sage2WorldPosition over{deck.x, deck.y + 3.0, deck.z};
        ok(world.camera_set(engine, &over, &lens), "bridge camera");
        settle();
        xf.position = {deck.x, deck.y + 1.5, deck.z};
        ok(world.entity_transform_set(engine, ball, &xf), "drop over bridge");
        { // from rest: it has rolled on its hillside while the crates drifted
            Sage2Transform pose{}; const Sage2Vec3 still{};
            ok(core.transform_get(engine, ball, &pose), "pose over the bridge"); ok(gp.physics_reset_pose(engine, ball, &pose, &still, &still), "at rest");
        }
        for (int i = 0; i < 150; ++i) ok(gp.physics_step(engine, 1.0f / 60.0f), "bridge step");
        ok(world.entity_transform_get(engine, ball, &back), "ball on bridge");
        for (double dx : {-3.0, -1.0, 0.0, 1.0, 3.0}) { Sage2WorldRay r{{deck.x + dx, deck.y + 5.0, deck.z}, {0, -1, 0}, 50.0f}; ok(world.raycast(engine, &r, &hit), "deck ray"); Sage2WorldPosition q{}; ok(world.route_point(engine, deck.x + dx, &q), "route"); std::printf("deck ray %+.0f: %.3f road %.3f n %.2f\n", dx, hit.position.y, q.y, static_cast<double>(hit.normal.y)); }
        std::printf("ball at %.2f %.2f\n", back.position.x - deck.x, back.position.z - deck.z);
        std::printf("deck %.3f, ground %.1f m below, ball %.3f\n", deck.y, best, back.position.y);
        // Decks can slope, so the ball may roll: what counts is that it touches the deck wherever it is now.
        Sage2WorldPosition below{};
        ok(world.route_point(engine, back.position.x, &below), "deck under the ball");
        check(std::abs(back.position.y - 0.25 - below.y) < 0.15 && std::abs(back.position.z - below.z) < 4.8, "ball stays on the bridge deck");
        ok(world.camera_set(engine, &eye, &lens), "back to the start");
        settle();
    }
    // A bad open leaves the running world alone; a bad lens is refused without a renderer too.
    check(world.open(engine, text(missing)) != SAGE2_OK, "missing file is refused again");
    ok(world.stats_get(engine, &stats), "the open world survives a failed open");
    { auto bad = lens; bad.fov_y_deg = NAN; check(world.camera_set(engine, &eye, &bad) == SAGE2_ERROR_ARGUMENT, "NaN lens is refused headless"); }

    // A second focus kilometres away must stream its own surroundings.
    const std::uint32_t before = stats.resident_nodes;
    Sage2WorldPosition far_focus{};
    ok(world.route_point(engine, 400.0, &far_focus), "far point");
    ok(world.set_foci(engine, &far_focus, 1), "set foci");
    settle();
    check(stats.foci == 2 && stats.resident_nodes > before, "second focus streams in");
    std::uint32_t count = 0;
    ok(world.nodes_snapshot(engine, nullptr, 0, &count), "node count");
    std::vector<Sage2WorldNodeInfo> nodes(count);
    ok(world.nodes_snapshot(engine, nodes.data(), count, &count), "node snapshot");
    std::uint32_t camera_only = 0, extra_only = 0;
    for (const auto& n : nodes) { camera_only += n.state >= 2 && n.foci_mask == 1; extra_only += n.state >= 2 && n.foci_mask == 2; }
    check(camera_only > 0 && extra_only > 0, "each focus keeps nodes of its own");

    // Overrides rebuild nodes without touching the cooked file, and come off cleanly.
    Sage2WorldOverride raise{{ground.x, 0, ground.z}, 30.0f, 6.0f, SAGE2_WORLD_OVERRIDE_RAISE, 0};
    ok(world.sample_surface(engine, &eye, &sample), "sample before");
    const double h0 = sample.height;
    std::uint64_t id = 0;
    ok(world.override_add(engine, &raise, &id), "override add");
    ok(world.sample_surface(engine, &eye, &sample), "sample raised");
    check(sample.height > h0 + 3.0, "override raises terrain");
    settle();
    check(stats.nodes_generated > 0, "override regenerated nodes");
    {
        std::uint32_t n = 0; std::uint64_t ids[2]{}; Sage2WorldOverride list[2]{};
        ok(world.overrides_snapshot(engine, nullptr, nullptr, 0, &n), "override count");
        check(n == 1, "one override");
        ok(world.overrides_snapshot(engine, list, ids, 2, &n), "override list");
        check(ids[0] == id && std::memcmp(&list[0], &raise, sizeof raise) == 0, "override list matches");
    }
    ok(world.override_remove(engine, id), "override remove");
    check(world.override_remove(engine, id) == SAGE2_ERROR_HANDLE, "stale override id");
    ok(world.sample_surface(engine, &eye, &sample), "sample restored");
    check(sample.height == h0, "override is non-destructive");

    ok(world.close(engine), "close");
    check(world.stats_get(engine, &stats) != SAGE2_OK, "closed");
    ok(world.open(engine, view), "reopen");
    ok(core.destroy(engine), "destroy with an open world");
    std::remove(path.c_str());
    if (!failures) std::puts("world ABI ok");
    return failures ? 1 : 0;
}
