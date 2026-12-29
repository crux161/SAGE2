// SPDX-License-Identifier: Apache-2.0
// M9 field bus in the streamed world, included by world_tour.cpp.
//   --m9-self-test   clouds over a coast, the sea, a river, water thrown up, one meadow through calm, a blast, mist, storm, rain and snow; tools/check_m9_player.py judges it
struct FieldTour {
    Tour& tour;
    const Session& s;
    std::filesystem::path dir;

    [[nodiscard]] Sage2WeatherState weather() const { Sage2WeatherState w{}; s.check(s.fields.weather_state_get(s.engine, &w), "weather"); return w; }
    [[nodiscard]] Sage2FieldStats stats() const { Sage2FieldStats f{}; s.check(s.fields.stats_get(s.engine, &f), "field stats"); return f; }
    [[nodiscard]] Sage2FieldSample sample(const Sage2WorldPosition& p) const { Sage2FieldSample f{}; s.check(s.fields.sample(s.engine, &p, &f), "field sample"); return f; }
    float heading{25.0f}; // where the wind blows to
    void target(float speed, float rain, float celsius, float mist = 0.0f, float clouds = 0.0f) const {
        const Sage2WeatherTarget t{speed, heading, 0.7f, 0.6f, rain, celsius, 0.0f, mist, clouds, 0u};
        s.check(s.fields.weather_target_set(s.engine, &t), "weather target");
    }
    void advance(float seconds) const { s.check(s.fields.weather_advance(s.engine, seconds), "advance"); }
    void impulse(const Sage2FieldImpulse& i) const { s.check(s.fields.impulses_add(s.engine, &i, 1), "impulse"); }
    void draw(int frames) const { for (int i = 0; i < frames; ++i) (void)tour.draw(); }
    void fields(bool on, bool plain_haze = false) const { const Sage2FieldSettings f{on ? 1u : 0u, plain_haze ? 1u : 0u, 0u, 0u}; s.check(s.fields.settings_set(s.engine, &f), "field settings"); }
    std::vector<std::uint8_t> shot(const char* name) const { return tour.shoot(dir / (std::string{"m9_"} + name + ".ppm")); }
    [[nodiscard]] Sage2WorldPosition ahead(double metres, double above) const {
        const double yaw = static_cast<double>(tour.yaw) * kPi / 180.0;
        Sage2WorldPosition p{tour.eye.x + std::sin(yaw) * metres, 0.0, tour.eye.z - std::cos(yaw) * metres};
        p.y = tour.sample(p.x, 5000.0, p.z).height + above;
        return p;
    }
    void cross(bool runs = true) const { // someone runs across the view at 6 m/s, 7 m ahead
        const double yaw = static_cast<double>(tour.yaw) * kPi / 180.0;
        for (int i = 0; i < 128; ++i) {
            const double side = -6.0 + i * 0.1;
            auto body = ahead(7.0, 0.0);
            body.x += std::cos(yaw) * side; body.z += std::sin(yaw) * side; body.y = tour.sample(body.x, 5000.0, body.z).height + 0.9;
            if (runs) impulse({body, {static_cast<float>(std::cos(yaw)) * 6.0f, 0, static_cast<float>(std::sin(yaw)) * 6.0f}, 0, 0, 0.9f, 0, 0, 0, 0u});
            (void)tour.draw();
        }
    }
};
double wind_gap(const Sage2Vec3& a, const Sage2Vec3& b) { return std::hypot(static_cast<double>(a.x - b.x), static_cast<double>(a.y - b.y), static_cast<double>(a.z - b.z)); }

// How cliffs catch the light, and what a lantern does to the dark around it: each with the feature, without, and with it again.
void surface_finish(const FieldTour& f, Json& j) {
    auto& tour = f.tour;
    const auto three = [&](const char* name, auto set, const char* pass, double seconds, Json& out) {
        std::vector<std::uint8_t> seen[3];
        const auto moment = f.weather();
        float took[3]{};
        for (int i = 0; i < 3; ++i) {
            tour.session.check(tour.session.fields.weather_state_set(tour.session.engine, &moment), "weather"); // the same waves and gusts
            set(i != 1);
            f.draw(48);
            tour.passes.clear();
            for (int k = 0; k < 40; ++k) { (void)tour.draw(); (void)tour.sample_passes(); }
            const auto& ms = tour.passes[pass]; took[i] = ms.empty() ? 0.0f : percentile(ms, 0.5);
            if (i < 2) { (void)f.shot((std::string{name} + (i ? "_off" : "")).c_str()); }
            seen[i] = tour.mean(seconds);
        }
        out.num("ms_with", std::min(took[0], took[2])); out.num("ms_without", took[1]); // the GPU may still be on its way up to its clock at first
        float changed{}, again{};
        (void)tour.psnr(seen[0], seen[1], &changed); (void)tour.psnr(seen[0], seen[2], &again);
        out.num("rmse", changed); out.num("again_rmse", again);
        return std::pair{std::move(seen[0]), std::move(seen[1])};
    };
    tour.place({"bay", 480.0, 6.0, 170.0, 80.0f, 26.0f, false}); // over the water, which stays below the picture
    (void)tour.settle(25.0, 40);
    Json rock;
    (void)three("cliff", [&](bool on) { tour.rock_relief(on); }, "M7GBufferMotion", 0.0, rock);
    j.raw("relief", rock.done());

    Sage2WorldSettings look{}; Sage2AtmosphereSettings sky{};
    const auto& s = tour.session;
    s.check(s.world.settings_get(s.engine, &look), "world settings"); s.check(s.atmosphere.settings_get(s.engine, &sky), "atmosphere");
    Sage2WorldSettings bare = look; // plants sway against the sky, which alone would pass for a difference
    bare.foliage_density = 0.0f;
    s.check(s.world.settings_set(s.engine, &bare), "world settings");
    tour.hour(-2.0f);
    tour.place({"lantern", 294.3, 22.7, 74.9, 122.0f, 2.0f, false});
    (void)tour.settle(25.0, 40);
    Json lamp;
    const float gain = tour.bloom(0.0f);
    const auto [with, without] = three("lantern", [&](bool on) { (void)tour.bloom(on ? gain : 0.0f); }, "WorldBloom", 6.0, lamp); // four flickers of the flame
    std::uint64_t white = 0, lighter = 0, darker = 0; // paper that shines; pixels around that the glow lifts, and that it dims
    for (std::size_t i = 0; i < with.size(); i += 3) {
        white += without[i] > 200; lighter += with[i] >= without[i] + 4; darker += with[i] + 4 <= without[i];
    }
    lamp.num("gain", gain); lamp.count("shining", white); lamp.count("lighter", lighter); lamp.count("darker", darker);
    j.raw("bloom", lamp.done());
    s.check(s.world.settings_set(s.engine, &look), "world settings"); s.check(s.atmosphere.settings_set(s.engine, &sky), "atmosphere");
}

// Clouds over the coast: none, some, a closed cover, and some that are not drawn. The view is half sky, half land.
// The same water in a breeze, in a gale and from below, and a beach that the surf runs up.
void sea_and_shore(const FieldTour& steady, Json& j) {
    auto f = steady;
    auto& tour = f.tour;
    const auto& s = tour.session;
    const auto before = f.weather();
    f.heading = 290.0f; // towards the land, so that the waves come in from the open bay
    const auto look = [&](double x, double y, double z, float yaw, float pitch) { tour.place({"sea", x, y, z, yaw, pitch, false}); (void)tour.settle(25.0, 40); };
    const auto blow = [&](float speed) { f.target(speed, 0.0f, 14.0f, 0.0f, 0.0f); f.advance(0.1f); f.draw(90); };
    const auto white = [&](const std::vector<std::uint8_t>& p) { // of the lower half: bright and without colour, under a blue sky
        std::uint64_t n = 0, all = 0;
        for (std::size_t i = p.size() / 6 * 3; i + 2 < p.size(); i += 3, ++all) { const int lo = std::min({p[i], p[i + 1], p[i + 2]}), hi = std::max({p[i], p[i + 1], p[i + 2]}); n += lo > 150 && lo * 100 > hi * 86; }
        return static_cast<double>(n) / static_cast<double>(all);
    };
    const auto runs = [&] { f.draw(4); tour.passes.clear(); for (int i = 0; i < 8; ++i) { (void)tour.draw(); (void)tour.sample_passes(); } return tour.passes.contains("WorldSea"); };
    Json c;
    look(900.0, 7.0, 500.0, 262.0f, -8.0f); // away from the glitter of the sun
    blow(4.0f);
    c.raw("solved_at_sea", runs() ? "true" : "false");
    const auto calm = f.shot("sea_calm");
    f.draw(45);
    float moved{}; (void)tour.psnr(calm, f.shot("sea_calm"), &moved);
    c.num("moved_rmse", moved);
    Sage2WaterSample water{};
    double calm_swing = 0.0, storm_swing = 0.0;
    const auto swing = [&] { // trough to crest over a stretch of water
        double lo = 1e9, hi = -1e9;
        for (int i = 0; i < 400; ++i) { const Sage2WorldPosition p{900.0 + i, 0.0, 600.0}; s.check(s.fields.water_sample(s.engine, &p, &water), "water"); lo = std::min(lo, water.height); hi = std::max(hi, water.height); }
        return hi - lo;
    };
    calm_swing = swing();
    blow(20.0f);
    storm_swing = swing();
    const auto storm = f.shot("sea_storm");
    c.num("white_calm", white(calm)); c.num("white_storm", white(storm)); c.num("swing_calm", calm_swing); c.num("swing_storm", storm_swing);
    blow(9.0f);
    look(480.0, 2.4, 118.0, 75.0f, -6.0f);
    (void)f.shot("sea_beach");
    look(480.0, -2.5, 185.0, 80.0f, -5.0f);
    const auto under = f.shot("sea_under");
    double red = 0.0, green = 0.0;
    for (std::size_t i = 0; i + 2 < under.size(); i += 3) { red += under[i]; green += under[i + 1]; }
    c.num("under_red_to_green", red / std::max(green, 1.0));
    tour.eye.y = 6000.0; // too high to see a wave
    c.raw("solved_from_afar", runs() ? "true" : "false");
    j.raw("sea", c.done());
    s.check(s.fields.weather_state_set(s.engine, &before), "state");
    f.draw(48);
}

// Where the river of the player's own world (its seed is in world_tour.cpp) runs over a riffle, looking up it.
const Station kRiffle{"river", 2947.0, 3.2, -239.0, 325.0f, -16.0f};
// And one of its pools, where little moves by itself.
const Station kPool{"pool", 2896.0, 3.2, -425.0, 346.0f, -16.0f};
// Water around the player: a river that moves, carries a crate and shows its wake, water poured on a slope that runs off
// and leaves wet ground, and none of the work where no water is near.
void streams(const FieldTour& f, Json& j) {
    auto& tour = f.tour;
    const auto& s = tour.session;
    const auto before = f.weather();
    f.target(3.0f, 0.0f, 14.0f, 0.0f, 0.0f); f.advance(0.1f);
    const auto runs = [&] { f.draw(4); tour.passes.clear(); for (int i = 0; i < 60; ++i) { (void)tour.draw(); (void)tour.sample_passes(); } return tour.passes.contains("WorldNearWater"); };
    const auto look = [&](const Station& at) { tour.place(at); (void)tour.settle(25.0, 40); };
    const auto gap = [&](const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) { float e{}; (void)tour.psnr(a, b, &e); return e; };
    Json c;
    look(kRiffle);
    f.draw(480); // the water finds its way round the boulders before it is shown
    c.raw("solved_at_the_river", runs() ? "true" : "false");
    const auto at_river = tour.passes["WorldNearWater"], drawn = tour.passes["M7GBufferMotion"];
    c.num("near_ms", at_river.empty() ? 0.0f : percentile(at_river, 0.5)); c.num("gbuffer_ms", drawn.empty() ? 0.0f : percentile(drawn, 0.5));
    const auto first = f.shot("river");
    f.draw(30);
    c.num("moved_rmse", gap(first, f.shot("river")));
    { // A crate thrown in 12 m up the river comes down past the camera.
        Sage2WaterSample water{};
        const double up = static_cast<double>(kRiffle.yaw) * kPi / 180.0;
        const Sage2WorldPosition at{kRiffle.x + std::sin(up) * 12.0, 0.0, kRiffle.z - std::cos(up) * 12.0};
        s.check(s.fields.water_sample(s.engine, &at, &water), "river");
        Sage2Entity crate{};
        s.check(s.core.entity_create(s.engine, &crate), "crate");
        Sage2WorldTransform put{}; put.position = {at.x, water.height + 1.5, at.z}; put.rotation.w = 1.0f; put.scale = {1, 1, 1};
        s.check(s.world.entity_transform_set(s.engine, crate, &put), "place crate");
        Sage2PhysicsBodyDesc b{};
        b.shape_type = SAGE2_SHAPE_BOX; b.motion_type = SAGE2_MOTION_DYNAMIC; b.half_extents = {0.6f, 0.6f, 0.6f}; b.mass = 860.0f; b.friction = 0.5f;
        s.check(s.gameplay.physics_body_add(s.engine, crate, &b), "crate body");
        for (int i = 0; i < 90; ++i) { s.check(s.gameplay.physics_step(s.engine, 1.0f / 60.0f), "physics"); (void)tour.draw(); }
        const auto wake = f.shot("river_wake");
        c.num("wake_rmse", gap(first, wake));
        for (int i = 0; i < 150; ++i) { s.check(s.gameplay.physics_step(s.engine, 1.0f / 60.0f), "physics"); (void)tour.draw(); }
        Sage2WorldTransform now{};
        s.check(s.world.entity_transform_get(s.engine, crate, &now), "crate");
        s.check(s.fields.water_sample(s.engine, &now.position, &water), "river");
        c.num("crate_went_m", std::hypot(now.position.x - at.x, now.position.z - at.z)); c.num("crate_off_m", std::abs(now.position.y - water.height)); c.num("river_depth_m", water.depth_m);
        s.check(s.gameplay.physics_body_remove(s.engine, crate), "remove crate"); s.check(s.core.entity_destroy(s.engine, crate), "destroy crate");
    }
    f.draw(240);
    { // Someone wades through it at 3 m/s, from the right bank to the middle.
        const auto alone = f.shot("river_wade");
        const double yaw = static_cast<double>(tour.yaw) * kPi / 180.0;
        for (int i = 0; i < 110; ++i) {
            const double side = 5.0 - i * 0.05;
            auto body = f.ahead(8.0, 0.0);
            body.x += std::cos(yaw) * side; body.z += std::sin(yaw) * side; body.y = tour.sample(body.x, 5000.0, body.z).height + 0.8;
            f.impulse({body, {static_cast<float>(-std::cos(yaw)) * 3.0f, 0, static_cast<float>(-std::sin(yaw)) * 3.0f}, 0, 0, 0.7f, 0, 0, 0, 0.0f});
            (void)tour.draw();
        }
        c.num("wade_rmse", gap(alone, f.shot("river_wade")));
    }
    { // The same steps through a pool leave a brown cloud that clears again, and a downpour browns the whole river.
        // Red over blue in the middle of the lower half, where the water is.
        const auto brown = [&](const std::vector<std::uint8_t>& p) {
            const std::size_t w = tour.width, h = p.size() / 3 / w;
            double red = 0.0, blue = 0.0;
            for (std::size_t y = h * 6 / 10; y < h * 9 / 10; ++y) for (std::size_t x = w * 3 / 10; x < w * 7 / 10; ++x) { red += p[(y * w + x) * 3]; blue += p[(y * w + x) * 3 + 2]; }
            return red / std::max(blue, 1.0);
        };
        look(kPool); f.draw(120);
        c.num("brown_calm", brown(f.shot("pool_calm")));
        const double yaw = static_cast<double>(tour.yaw) * kPi / 180.0;
        for (int i = 0; i < 160; ++i) {
            const double side = 3.0 - (i % 80) * 0.075;
            auto body = f.ahead(5.5 + i / 80, 0.0);
            body.x += std::cos(yaw) * side; body.z += std::sin(yaw) * side; body.y = tour.sample(body.x, 5000.0, body.z).height + 0.8;
            f.impulse({body, {static_cast<float>(-std::cos(yaw)) * 4.5f, 0, static_cast<float>(-std::sin(yaw)) * 4.5f}, 0, 0, 0.9f, 0, 0, 0, 0.0f});
            (void)tour.draw();
        }
        c.num("brown_wade", brown(f.shot("pool_wade")));
        f.draw(1100);
        c.num("brown_after", brown(f.shot("pool_after")));
        const auto moment = f.weather();
        f.target(3.0f, 1.0f, 14.0f, 0.0f, 0.8f); f.advance(60.0f); f.draw(60);
        c.num("brown_flood", brown(f.shot("pool_flood")));
        s.check(s.fields.weather_state_set(s.engine, &moment), "state");
        f.target(3.0f, 0.0f, 14.0f, 0.0f, 0.0f); f.advance(0.1f);
    }
    Sage2WorldSettings grown{};
    s.check(s.world.settings_get(s.engine, &grown), "world settings");
    auto bare = grown; bare.foliage_density = 0.0f; // swaying plants would pass for water
    s.check(s.world.settings_set(s.engine, &bare), "bare world");
    look({"slope", 900.0, 3.2, -70.0, 30.0f, -16.0f});
    c.raw("solved_on_dry_land", runs() ? "true" : "false");
    const auto dry = f.shot("poured_before"); f.draw(30); const auto dry_again = f.shot("poured_before");
    for (int i = 0; i < 240; ++i) { f.impulse({f.ahead(9.0, 0.2), {0, 0, 0}, 0, 0, 1.6f, 0, 0, 0, 1.2f}); (void)tour.draw(); }
    const auto wet = f.shot("poured");
    f.draw(900);
    const auto left = f.shot("poured_after");
    c.num("dry_again_rmse", gap(dry, dry_again)); c.num("poured_rmse", gap(dry, wet)); c.num("ran_off_rmse", gap(wet, left)); c.num("still_wet_rmse", gap(dry, left));
    j.raw("streams", c.done());
    s.check(s.world.settings_set(s.engine, &grown), "grown world");
    s.check(s.fields.weather_state_set(s.engine, &before), "state");
    f.draw(48);
}

// Water thrown up close to the camera: a crate falls into the river, a blast lifts it, and all of it comes down again.
// From 45 m above, the river still moves but no parcel is solved or drawn.
void splashes(const FieldTour& f, Json& j) {
    auto& tour = f.tour;
    const auto& s = tour.session;
    const auto before = f.weather();
    f.target(3.0f, 0.0f, 14.0f, 0.0f, 0.0f); f.advance(0.1f);
    std::vector<float> whole; // GPU ms of whole frames; on MoltenVK those of short passes say little
    const auto measure = [&](int frames) { tour.passes.clear(); whole.clear(); for (int i = 0; i < frames; ++i) { (void)tour.draw(); whole.push_back(tour.sample_passes()); } };
    const auto ms = [&](const char* pass) { const auto& t = tour.passes[pass]; return t.empty() ? 0.0f : percentile(t, 0.5); };
    const auto gap = [&](const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) { float e{}; (void)tour.psnr(a, b, &e); return e; };
    Json c;
    tour.place(kPool); (void)tour.settle(25.0, 40);
    f.draw(484);
    measure(30);
    c.num("calm_ms", ms("WorldNearSpray") + ms("WorldSprayLight") + ms("WorldSprayDraw")); c.num("calm_frame_ms", percentile(whole, 0.5));
    const auto calm = f.shot("splash_before"); f.draw(20);
    c.num("calm_rmse", gap(calm, f.shot("splash_before")));
    { // It hits the water at some 11 m/s, 6 m ahead.
        const double yaw = static_cast<double>(tour.yaw) * kPi / 180.0;
        const Sage2WorldPosition at{tour.eye.x + std::sin(yaw) * 6.0, 0.0, tour.eye.z - std::cos(yaw) * 6.0};
        Sage2WaterSample water{};
        s.check(s.fields.water_sample(s.engine, &at, &water), "river");
        c.num("river_depth_m", water.depth_m);
        Sage2Entity crate{};
        s.check(s.core.entity_create(s.engine, &crate), "crate");
        Sage2WorldTransform put{}; put.position = {at.x, water.height + 7.0, at.z}; put.rotation.w = 1.0f; put.scale = {1, 1, 1};
        s.check(s.world.entity_transform_set(s.engine, crate, &put), "place crate");
        Sage2PhysicsBodyDesc b{};
        b.shape_type = SAGE2_SHAPE_BOX; b.motion_type = SAGE2_MOTION_DYNAMIC; b.half_extents = {0.5f, 0.5f, 0.5f}; b.mass = 500.0f; b.friction = 0.5f;
        s.check(s.gameplay.physics_body_add(s.engine, crate, &b), "crate body");
        f.advance(0.0f); // the picture's clock ran on while nothing but frames were drawn
        const auto step = [&](int frames) { for (int i = 0; i < frames; ++i) { s.check(s.gameplay.physics_step(s.engine, 1.0f / 60.0f), "physics"); (void)tour.draw(); whole.push_back(tour.sample_passes()); } };
        int fell = 0;
        for (Sage2WorldTransform now = put; fell < 240 && now.position.y - 0.5 > water.height; ++fell) { step(1); s.check(s.world.entity_transform_get(s.engine, crate, &now), "crate"); }
        c.count("frames_to_the_water", static_cast<std::uint64_t>(fell));
        tour.passes.clear(); whole.clear();
        step(8); (void)f.shot("splash_early");
        step(14); const auto crown = f.shot("splash");
        c.num("splash_ms", ms("WorldNearSpray") + ms("WorldSprayLight") + ms("WorldSprayDraw"));
        step(26); (void)f.shot("splash_late");
        c.num("splash_frame_ms", percentile(whole, 0.5)); c.num("splash_frame_worst_ms", percentile(whole, 1.0));
        c.num("splash_rmse", gap(calm, crown));
        s.check(s.gameplay.physics_body_remove(s.engine, crate), "remove crate"); s.check(s.core.entity_destroy(s.engine, crate), "destroy crate");
        f.draw(420);
        c.num("after_rmse", gap(calm, f.shot("splash_after")));
        // A blast just below the surface.
        const Sage2WorldPosition mid{at.x, water.height - 0.2, at.z};
        f.impulse({mid, {0, 0, 0}, 10.0f, 0, 2.5f, 0.25f, 0, 0, 0});
        f.draw(24);
        c.num("blast_rmse", gap(calm, f.shot("splash_blast")));
    }
    tour.eye.y += 45.0; tour.pitch = -60.0f; f.draw(360);
    measure(20);
    c.raw("solved_from_above", tour.passes.contains("WorldNearSpray") || tour.passes.contains("WorldSprayDraw") ? "true" : "false");
    c.raw("river_moves_from_above", tour.passes.contains("WorldNearWater") ? "true" : "false");
    j.raw("splashes", c.done());
    s.check(s.fields.weather_state_set(s.engine, &before), "state");
    f.draw(48);
}

// The curtain below the lintel of a checkpoint: it hangs still and sleeps in calm air, flies in the wind, gives way to something
// that passes through, answers a blast, and comes to rest again. Then the city, where most of the cloth is.
void banners(const FieldTour& f, Json& j) {
    auto& tour = f.tour;
    const auto& s = tour.session;
    const auto before = f.weather();
    const auto gap = [&](const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) { float e{}; (void)tour.psnr(a, b, &e); return e; };
    const auto measure = [&](Json& out, const std::string& name) { // GPU ms, median of 40 frames
        std::vector<float> whole;
        tour.passes.clear();
        for (int i = 0; i < 40; ++i) { (void)tour.draw(); whole.push_back(tour.sample_passes()); }
        const auto began = Clock::now();
        f.draw(120);
        out.num((name + "_clock_ms").c_str(), std::chrono::duration<double, std::milli>(Clock::now() - began).count() / 120.0); // of a whole frame
        const auto& t = tour.passes["WorldCloth"];
        out.num((name + "_ms").c_str(), t.empty() ? 0.0f : percentile(t, 0.5)); out.num((name + "_frame_ms").c_str(), percentile(whole, 0.5));
        return !t.empty();
    };
    Json c;
    f.target(0.0f, 0.0f, 14.0f, 0.0f, 0.0f); f.advance(0.1f);
    tour.place({"sekisho", 298.1, 22.52, 76.8, 69.4f, 10.0f, false}); (void)tour.settle(25.0, 40);
    f.draw(420); // more than five seconds of calm
    c.raw("asleep", measure(c, "calm") ? "false" : "true");
    const auto calm = f.shot("banner_calm"); f.draw(20);
    c.num("calm_rmse", gap(calm, f.shot("banner_calm")));
    { // A body of 0.45 m that nobody sees goes through below the lintel, out of the gate.
        Sage2Entity ball{};
        s.check(s.core.entity_create(s.engine, &ball), "ball");
        Sage2WorldTransform at{}; at.rotation.w = 1.0f; at.scale = {1, 1, 1};
        const auto put = [&](double along) { at.position = {306.1 + along, 23.7, 73.8}; s.check(s.world.entity_transform_set(s.engine, ball, &at), "move ball"); };
        put(9.0);
        Sage2PhysicsBodyDesc b{};
        b.shape_type = SAGE2_SHAPE_SPHERE; b.motion_type = SAGE2_MOTION_KINEMATIC; b.half_extents = {0.45f, 0.45f, 0.45f}; b.mass = 1.0f;
        s.check(s.gameplay.physics_body_add(s.engine, ball, &b), "ball body");
        float most = 0.0f;
        for (int i = 0; i < 200; ++i) { // 5 m/s towards the camera
            put(9.0 - i * 5.0 / 60.0);
            s.check(s.gameplay.physics_step(s.engine, 1.0f / 60.0f), "physics"); (void)tour.draw();
            if (i % 8 == 7 && i > 90 && i < 150) most = std::max(most, gap(calm, f.shot("banner_body_last")));
            if (i == 114) (void)f.shot("banner_body");
        }
        c.num("body_rmse", most);
        s.check(s.gameplay.physics_body_remove(s.engine, ball), "remove ball"); s.check(s.core.entity_destroy(s.engine, ball), "destroy ball");
    }
    f.advance(0.0f); f.draw(480);
    c.num("after_body_rmse", gap(calm, f.shot("banner_after")));
    f.impulse({{308.5, 23.0, 73.8}, {0, 0, 0}, 14.0f, 0, 6.0f, 0.3f, 0, 0, 0});
    f.draw(12);
    c.num("blast_rmse", gap(calm, f.shot("banner_blast")));
    f.draw(600);
    c.raw("asleep_again", measure(c, "rested") ? "false" : "true");
    c.num("rested_rmse", gap(calm, f.shot("banner_rested")));
    f.target(7.0f, 0.0f, 14.0f, 0.0f, 0.0f); f.advance(0.1f); f.draw(180);
    const auto wind = f.shot("banner_wind"); c.raw("awake", measure(c, "wind") ? "true" : "false");
    c.num("wind_rmse", gap(calm, wind)); f.draw(20); c.num("flies_rmse", gap(wind, f.shot("banner_wind")));
    tour.place({"palace", 7752.1, 342.55, -141.2, -19.4f, 9.4f, false}); (void)tour.settle(25.0, 40);
    f.draw(120); (void)measure(c, "city_wind"); (void)f.shot("banner_city");
    f.target(0.0f, 0.0f, 14.0f, 0.0f, 0.0f); f.advance(0.1f); f.draw(400); (void)measure(c, "city_calm");
    j.raw("banners", c.done());
    s.check(s.fields.weather_state_set(s.engine, &before), "state");
    f.draw(48);
}

void sky_with_clouds(const FieldTour& f, Json& j) {
    auto& tour = f.tour;
    const auto& s = tour.session;
    const auto before = f.weather(); // the later steps judge mist, which drifts with the clock
    tour.place({"coast", 900.0, 40.0, -70.0, 90.0f, 0.0f});
    const auto cover = [&](float share) { f.target(4.0f, 0.0f, 14.0f, 0.0f, share); f.advance(0.1f); f.draw(48); };
    const auto timed = [&](Json& out, const char* name) {
        tour.passes.clear();
        for (int i = 0; i < 60; ++i) { (void)tour.draw(); (void)tour.sample_passes(); }
        out.raw(name, pass_json(tour.passes));
    };
    const auto light = [&](const std::vector<std::uint8_t>& p, bool land) { // average of the lowest or the highest third
        const std::size_t third = p.size() / 9 * 3, from = land ? p.size() - third : 0;
        double sum = 0.0;
        for (std::size_t i = from; i < from + third; ++i) sum += p[i];
        return sum / static_cast<double>(third);
    };
    Json c;
    cover(0.0f);
    (void)tour.settle(25.0, 60);
    timed(c, "passes_clear");
    const auto clear = tour.mean(1.0), again = tour.mean(1.0);
    cover(0.45f);
    timed(c, "passes_clouds");
    (void)f.shot("clouds");
    const auto some = tour.mean(1.0);
    std::uint64_t shaded = 0, sunny = 0; // of the land, against the same picture without clouds
    for (std::size_t i = some.size() - some.size() / 9 * 3; i + 2 < some.size(); i += 3) {
        const int bare = clear[i] + clear[i + 1] + clear[i + 2], now = some[i] + some[i + 1] + some[i + 2];
        shaded += now * 100 < bare * 85; sunny += now * 100 > bare * 93;
    }
    f.advance(60.0f); f.draw(48); // the wind carries them on
    const auto later = tour.mean(1.0);
    const Sage2FieldSettings hidden{1u, 0u, 1u, 0u};
    s.check(s.fields.settings_set(s.engine, &hidden), "field settings"); f.draw(48);
    const auto off = tour.mean(1.0);
    f.fields(true);
    cover(1.0f);
    timed(c, "passes_closed");
    (void)f.shot("overcast");
    const auto closed = tour.mean(1.0);
    const auto gap = [&](const char* name, const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) { float rmse{}; (void)tour.psnr(a, b, &rmse); c.num(name, rmse); };
    gap("again_rmse", clear, again); gap("clouds_rmse", clear, some); gap("drift_rmse", some, later); gap("hidden_rmse", clear, off); gap("closed_rmse", clear, closed);
    c.num("land_clear", light(clear, true)); c.num("land_closed", light(closed, true)); c.num("sky_clear", light(clear, false)); c.num("sky_closed", light(closed, false));
    const auto land = static_cast<double>(some.size() / 9);
    c.num("land_shaded", static_cast<double>(shaded) / land); c.num("land_sunny", static_cast<double>(sunny) / land);
    j.raw("clouds", c.done());
    s.check(s.fields.weather_state_set(s.engine, &before), "state");
    f.draw(48);
}

// Calm water before a forest: what it reflects has to be the picture above it, turned over; and the view for that is only
// drawn where such water is seen and rays are not traced.
void mirrors(const FieldTour& f, Json& j) {
    auto& tour = f.tour;
    const auto& s = tour.session;
    const auto before = f.weather();
    Sage2LightingSettings usual{}, bare{};
    s.check(s.lighting.settings_get(s.engine, &usual), "lighting");
    bare = usual; bare.debug_mode = 4u; // only what surfaces reflect
    const auto light = [&](const Sage2LightingSettings& l) { s.check(s.lighting.settings_set(s.engine, &l), "lighting"); };
    Json m;
    const auto drawn = [&](const char* name) { // GPU ms of its passes, median of 40 frames
        f.draw(60);
        tour.passes.clear();
        for (int i = 0; i < 40; ++i) { (void)tour.draw(); (void)tour.sample_passes(); }
        double sum = 0.0;
        std::size_t frames = 0;
        for (const char* pass : {"WorldMirrorCull", "WorldMirrorRaster", "WorldMirrorLight"}) if (const auto& t = tour.passes[pass]; !t.empty()) { sum += percentile(t, 0.5); frames = std::max(frames, t.size()); }
        m.num((std::string{name} + "_ms").c_str(), sum);
        return frames > 0;
    };
    f.target(0.0f, 0.0f, 14.0f, 0.0f, 0.0f); f.advance(0.1f);
    const Station bank{"mirror_bank", 3176.0, 11.6, 250.0, 60.0f, 0.0f, false};
    tour.place(bank); (void)tour.settle(25.0, 40);
    m.raw("at_water", drawn("at_water") ? "true" : "false");
    (void)f.shot("mirror");
    const auto scene = tour.mean();
    std::vector<std::uint8_t> water[2];
    light(bare); f.draw(30); water[0] = tour.mean(); (void)f.shot("mirror_only");
    light(usual); tour.water_mirror(false); m.raw("switched_off", drawn("switched_off") ? "true" : "false"); (void)f.shot("mirror_off");
    light(bare); f.draw(30); water[1] = tour.mean();
    light(usual); tour.water_mirror(true);
    // The far bank stands some metres higher over the mirrored eye than over the real one: look for the shift, then compare blocks of 16 x 8 pixels.
    const auto likeness = [&](const std::vector<std::uint8_t>& below, int& shift) {
        const int w = static_cast<int>(tour.width), h = static_cast<int>(tour.height), across = w / 16, down = 15;
        const auto block = [&](const std::vector<std::uint8_t>& image, int x, int y) {
            double sum = 0.0;
            for (int b = 0; b < 8; ++b) for (int a = 0; a < 16; ++a) { const auto i = static_cast<std::size_t>((y + b) * w + x + a) * 3; sum += 0.3 * image[i] + 0.6 * image[i + 1] + 0.1 * image[i + 2]; }
            return sum;
        };
        double best = -1.0;
        for (int d = 0; d <= 160; d += 4) {
            double x = 0, y = 0, xx = 0, yy = 0, xy = 0, n = 0;
            for (int row = 0; row < down; ++row) for (int col = 0; col < across; ++col) {
                const int up = h / 2 - 80 - row * 8, low = h / 2 + 72 + row * 8 + d;
                if (up < 0 || low + 8 > h) continue;
                const double a = block(scene, col * 16, up), b = block(below, col * 16, low);
                x += a; y += b; xx += a * a; yy += b * b; xy += a * b; ++n;
            }
            if (n < across * 8) continue;
            const double like = (n * xy - x * y) / std::sqrt(std::max((n * xx - x * x) * (n * yy - y * y), 1e-9));
            if (like > best) { best = like; shift = d; }
        }
        return best;
    };
    int shift[2]{};
    m.num("likeness", likeness(water[0], shift[0])); m.num("likeness_off", likeness(water[1], shift[1])); m.count("shift_px", static_cast<std::uint64_t>(shift[0]));
    tour.rt(true); m.raw("with_rays", drawn("with_rays") ? "true" : "false"); tour.rt(false);
    tour.pitch = 70.0f; m.raw("looking_up", drawn("looking_up") ? "true" : "false");
    tour.pitch = 0.0f; m.raw("back", drawn("back") ? "true" : "false");
    s.check(s.fields.weather_state_set(s.engine, &before), "weather");
    j.raw("mirrors", m.done());
}
void field_self_test(Tour& tour, const std::filesystem::path& dir, bool only_streams = false, bool only_splashes = false, bool only_banners = false, bool only_mirrors = false) {
    FieldTour f{tour, tour.session, dir};
    const auto& s = tour.session;
    std::filesystem::create_directories(dir);
    const auto start = Clock::now();
    Json j;
    f.target(4.0f, 0.0f, 14.0f); f.advance(0.1f); // a clear sky until the clouds have their turn
    if (only_mirrors) { mirrors(f, j); std::printf("%s\n", j.done().c_str()); return; }
    if (only_banners) { banners(f, j); std::printf("%s\n", j.done().c_str()); return; }
    if (only_splashes) { splashes(f, j); std::printf("%s\n", j.done().c_str()); return; }
    if (only_streams) { streams(f, j); std::printf("%s\n", j.done().c_str()); return; }
    surface_finish(f, j);
    sky_with_clouds(f, j);
    sea_and_shore(f, j);
    streams(f, j);
    splashes(f, j);
    banners(f, j);
    mirrors(f, j);
    const Station meadow{"meadow", 900.0, 2.6, -70.0, 30.0f, -9.0f};
    tour.place(meadow);
    (void)tour.settle(25.0, 40);

    // 1. The clipmap at the camera against the authoritative wind, while the camera moves and the weather blows.
    f.target(14.0f, 0.0f, 14.0f);
    f.advance(30.0f);
    double worst = 0.0, sum = 0.0, speed = 0.0;
    int points = 0;
    for (int i = 0; i < 160; ++i) {
        tour.eye.x = meadow.x + i * 1.7;
        tour.eye.y = tour.sample(tour.eye.x, 5000.0, meadow.z).height + 3.0 + (i % 40) * 0.5;
        f.advance(0.0f); // sets the visual clock to the authoritative one, so that both sides mean the same instant
        const auto state = f.weather();
        const auto expected = f.sample(tour.eye);
        (void)tour.draw();
        s.check(s.fields.weather_state_set(s.engine, &state), "state");
        (void)tour.draw(); // reports the frame before
        const auto probe = f.stats();
        if (!probe.probe_valid || std::abs(probe.probe_position.x - tour.eye.x) > 1e-3) throw std::runtime_error("the field probe did not report: valid " + std::to_string(probe.probe_valid) + " at " + std::to_string(probe.probe_position.x) + ", camera " + std::to_string(tour.eye.x) + ", updates " + std::to_string(probe.gpu_updates));
        const double gap = wind_gap(probe.probe_wind, expected.wind);
        worst = std::max(worst, gap); sum += gap; speed += std::hypot(static_cast<double>(expected.wind.x), static_cast<double>(expected.wind.z)); ++points;
    }
    { Json p; p.count("points", static_cast<std::uint64_t>(points)); p.num("mean_gap_mps", sum / points); p.num("worst_gap_mps", worst); p.num("mean_speed_mps", speed / points); j.raw("probe_against_sample", p.done()); }

    // 2. Calm, and what the fields cost.
    tour.place(meadow);
    f.target(4.0f, 0.0f, 14.0f); f.advance(1.0f);
    (void)tour.settle(20.0, 60, 1.0);
    const auto measure = [&] { std::vector<float> total; tour.passes.clear(); for (int i = 0; i < 60; ++i) { (void)tour.draw(); total.push_back(tour.sample_passes()); } return percentile(total, 0.5); };
    const float on_ms = measure();
    const auto passes = pass_json(tour.passes);
    const auto calm = f.shot("calm");
    const auto calm_mean = tour.mean(), calm_again = tour.mean();
    f.fields(false); f.draw(30);
    const float off_ms = measure();
    (void)f.shot("fields_off");
    const bool off_probe = f.stats().probe_valid != 0;
    f.fields(true); f.draw(60);
    { Json g; g.num("gpu_ms_on", on_ms); g.num("gpu_ms_off", off_ms); g.raw("probe_when_off", off_probe ? "true" : "false"); g.raw("passes", passes); j.raw("cost", g.done()); }

    // 3. Storm: the same plants, bent further.
    f.target(26.0f, 0.0f, 14.0f); f.advance(5.0f); f.draw(60);
    (void)f.shot("storm");
    const auto storm_mean = tour.mean();
    { Json w; w.num("calm_again_psnr_db", tour.psnr(calm_mean, calm_again)); w.num("storm_psnr_db", tour.psnr(calm_mean, storm_mean)); j.raw("storm", w.done()); }
    f.target(4.0f, 0.0f, 14.0f); f.advance(1.0f); f.draw(60);

    // 4. A blast in front of the camera: seen in the air and on the ground, unknown to gameplay.
    const auto state_before = f.weather();
    const auto here = f.ahead(9.0, 0.6);
    const auto feel_before = f.sample(here);
    const auto quiet = f.stats().probe_wind;
    f.impulse({here, {0, 0, 0}, 45.0f, 14.0f, 16.0f, 0.5f, 1.0f, 0.6f, 0u});
    float push = 0.0f, heat = 0.0f;
    for (int i = 0; i < 24; ++i) { (void)tour.draw(); const auto p = f.stats(); push = std::max(push, static_cast<float>(wind_gap(p.probe_wind, quiet))); heat = std::max(heat, p.probe_heat); if (i == 14) (void)f.shot("blast"); }
    f.draw(600);
    const auto held = f.weather();
    f.advance(0.0f); // both clocks at the same instant again
    const auto expected = f.sample(tour.eye);
    (void)tour.draw(); (void)tour.draw();
    const auto rest = f.stats();
    const auto scorched = f.shot("scorched");
    const auto feel_after = f.sample(here);
    { Json b; b.num("probe_push_mps", push); b.num("probe_heat", heat); b.num("probe_heat_after_10s", rest.probe_heat); b.num("push_after_10s_mps", wind_gap(rest.probe_wind, expected.wind));
      float rmse{}; (void)tour.psnr(calm, scorched, &rmse); b.num("scorch_rmse", rmse);
      b.raw("weather_unchanged", std::memcmp(&state_before, &held, sizeof state_before) == 0 && std::memcmp(&feel_before, &feel_after, sizeof feel_before) == 0 ? "true" : "false");
      j.raw("blast", b.done()); }

    // 5. Mist, and a blast in it. Every picture starts from the same weather, so that only the blast differs.
    Sage2WorldSettings grown{}, bare{};
    s.check(s.world.settings_get(s.engine, &grown), "world settings");
    bare = grown; bare.foliage_density = 0.0f; // plants sway from one picture to the next, which hides what the haze does
    s.check(s.world.settings_set(s.engine, &bare), "bare world");
    f.fields(true, true);
    (void)tour.settle(20.0, 64, 1.0);
    const auto plain = tour.mean(), plain_again = tour.mean();
    f.fields(true); f.draw(64);
    const auto volume = tour.mean();
    s.check(s.world.settings_set(s.engine, &grown), "grown world");
    (void)tour.settle(20.0, 32, 1.0);
    f.target(3.0f, 0.0f, 14.0f, 0.5f); f.advance(1.0f); f.draw(60);
    const auto misty = f.weather();
    const auto still = [&](const char* name, bool blast) {
        s.check(s.fields.weather_state_set(s.engine, &misty), "state");
        if (blast) f.impulse({f.ahead(9.0, 0.6), {0, 0, 0}, 45.0f, 14.0f, 16.0f, 0.5f, 1.0f, 0.0f, 0u});
        f.draw(32); // whole rounds of the picture's jitter
        return f.shot(name);
    };
    const auto whole = still("mist", false), parted = still("mist_parted", true);
    f.draw(600);
    const auto closed = still("mist_closed", false);
    // The wake of someone running, again without plants: they sway in it too, which alone would pass for a wake.
    s.check(s.world.settings_set(s.engine, &bare), "bare world");
    (void)tour.settle(20.0, 64, 1.0);
    const auto crossing = [&](const char* name, bool runs) {
        s.check(s.fields.weather_state_set(s.engine, &misty), "state");
        f.cross(runs);
        return f.shot(name);
    };
    f.draw(300);
    const auto alone = crossing("mist_alone", false), again = crossing("mist_again", false), wake = crossing("mist_wake", true);
    s.check(s.world.settings_set(s.engine, &grown), "grown world");
    (void)tour.settle(20.0, 32, 1.0);
    tour.passes.clear();
    for (int i = 0; i < 60; ++i) { (void)tour.draw(); (void)tour.sample_passes(); }
    { Json m; float e{}; (void)tour.psnr(alone, wake, &e); m.num("wake_rmse", e); (void)tour.psnr(alone, again, &e); m.num("no_wake_rmse", e); float a{}, b{}, c{}, d{}; (void)tour.psnr(whole, parted, &a); (void)tour.psnr(whole, closed, &b); (void)tour.psnr(volume, plain, &c); (void)tour.psnr(plain_again, plain, &d);
      float veil{}; (void)tour.psnr(calm, whole, &veil);
      m.num("mist", f.weather().mist); m.num("veil_rmse", veil); m.num("parted_rmse", a); m.num("closed_rmse", b); m.num("volume_against_plain_haze_rmse", c); m.num("plain_haze_again_rmse", d); m.raw("passes", pass_json(tour.passes)); j.raw("mist", m.done()); }
    f.target(4.0f, 0.0f, 14.0f); f.advance(1.0f);

    // 6. Rain, long enough for puddles.
    f.target(9.0f, 1.0f, 12.0f); f.advance(180.0f); f.draw(1200); // the marks follow in some seconds
    (void)f.shot("rain");
    { const auto w = f.weather(); const auto p = f.stats(); Json r; r.num("wetness", w.wetness); r.num("standing_water", w.standing_water); r.num("probe_wetness", p.probe_wetness); r.num("friction", f.sample(tour.eye).friction_scale); j.raw("rain", r.done()); }

    // 7. Snow, and a trail trodden through it. The camera leaves and returns: cells that were out of the window start from the weather.
    f.target(6.0f, 1.0f, -8.0f); f.advance(1500.0f);
    tour.eye.x += 3000.0; (void)tour.draw(); tour.place(meadow);
    (void)tour.settle(20.0, 60, 1.0);
    (void)f.shot("snow");
    const auto snow_mean = tour.mean();
    for (int i = 0; i < 240; ++i) {
        const double d = 2.5 + i * 0.10, side = 1.6 * std::sin(d * 0.35);
        auto step = f.ahead(d, 0.1);
        const double yaw = static_cast<double>(tour.yaw) * kPi / 180.0;
        step.x += std::cos(yaw) * side; step.z += std::sin(yaw) * side; step.y = tour.sample(step.x, 5000.0, step.z).height + 0.1;
        f.impulse({step, {static_cast<float>(std::sin(yaw)) * 1.5f, 0, static_cast<float>(-std::cos(yaw)) * 1.5f}, 0, 0, 0.8f, 0, 0, 1.0f, 0u});
        (void)tour.draw();
    }
    f.draw(30);
    (void)f.shot("trail");
    { const auto w = f.weather(); const auto p = f.stats(); Json n; n.num("snow_depth_m", w.snow_depth_m); n.num("probe_snow_m", p.probe_snow); n.num("friction", f.sample(tour.eye).friction_scale);
      float rmse{}; (void)tour.psnr(snow_mean, tour.mean(), &rmse); n.num("trail_rmse", rmse); n.count("dropped", p.impulses_dropped); j.raw("snow", n.done()); }

    const auto info = s.info();
    Json out;
    out.str("device", info.device_name);
#ifdef NDEBUG
    out.str("build_type", "optimised (NDEBUG)");
#else
    out.str("build_type", "Debug");
#endif
    out.raw("validation_enabled", info.validation_enabled ? "true" : "false");
    out.count("validation_errors", info.validation_errors); out.count("validation_warnings", info.validation_warnings);
    out.count("width", tour.width); out.count("height", tour.height); out.count("settle_timeouts", tour.unsettled);
    out.count("gpu_updates", f.stats().gpu_updates); out.num("test_seconds", since(start));
    out.raw("steps", j.done());
    std::ofstream(dir / "m9_player_result.json") << out.done() << '\n';
    std::printf("DONE m9 self-test in %.1f s\n", since(start));
}
