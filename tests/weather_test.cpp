// SPDX-License-Identifier: Apache-2.0
// M9 field bus on the CPU: weather that depends on nothing but its ticks, a wind without sources or sinks,
// and cosmetic impulses that cannot reach either.
#include "world/weather.hpp"
#include "check.h"
#include <cstdio>
#include <cstring>
#include <random>

using namespace sage2::world;
using sage2::math::Vec3;

namespace {
bool same(const Sage2WeatherState& a, const Sage2WeatherState& b) { return std::memcmp(&a, &b, sizeof a) == 0; }
Sage2WeatherTarget target(float speed, float rain, float celsius, float seconds) { return {speed, 30.0f, 0.5f, 0.5f, rain, celsius, seconds, 0.0f, 0.0f, 0u}; }
constexpr float kDt = 1.0f / 60.0f;

void weather() {
    FieldBus bus;
    CHECK(friction_scale(bus.weather()) == 1.0f && bus.weather().wetness == 0.0f && bus.weather().time_s == 0.0); // what M8 had
    bus.advance(600.0f);
    CHECK(friction_scale(bus.weather()) == 1.0f && std::abs(bus.weather().time_s - 600.0) < 1e-3 && bus.stats().ticks == 36000);
    CHECK(std::abs(std::hypot(bus.weather().drift_x, bus.weather().drift_z) - 2400.0) < 0.5); // 4 m/s for ten minutes

    // A change of weather runs in a straight line and arrives on time.
    bus.set_target(target(24.0f, 0.0f, 14.0f, 10.0f));
    bus.advance(5.0f);
    CHECK(std::abs(std::hypot(bus.weather().wind_x, bus.weather().wind_z) - 14.0f) < 0.05f);
    bus.advance(5.1f);
    CHECK(std::abs(std::hypot(bus.weather().wind_x, bus.weather().wind_z) - 24.0f) < 1e-4f && bus.weather().transition_left_s == 0.0f);

    // Rain wets, puddles follow, both dry up again; the ground gets slippery and recovers exactly.
    bus.set_target(target(6.0f, 0.9f, 14.0f, 0.0f));
    bus.advance(60.0f);
    CHECK(bus.weather().wetness > 0.95f && bus.weather().standing_water > 0.3f && friction_scale(bus.weather()) < 0.75f);
    bus.set_target(target(6.0f, 0.0f, 20.0f, 0.0f));
    bus.advance(60.0f);
    CHECK(bus.weather().wetness > 0.5f);
    bus.advance(3600.0f);
    CHECK(bus.weather().wetness == 0.0f && bus.weather().standing_water == 0.0f && friction_scale(bus.weather()) == 1.0f);

    // Clouds come with the weather, and rain never falls from a clear sky.
    {
        FieldBus sky;
        auto grey = target(4.0f, 0.0f, 14.0f, 10.0f); grey.clouds = 0.8f;
        const float before = cloud_cover(sky.weather());
        sky.set_target(grey); sky.advance(5.0f);
        CHECK(std::abs(cloud_cover(sky.weather()) - 0.5f * (before + 0.8f)) < 0.01f);
        sky.advance(6.0f); CHECK(cloud_cover(sky.weather()) == 0.8f);
        sky.set_target(target(4.0f, 1.0f, 14.0f, 0.0f)); sky.advance(1.0f); CHECK(sky.weather().clouds == 0.0f && cloud_cover(sky.weather()) > 0.95f);
        sky.set_target(target(4.0f, 0.0f, 14.0f, 0.0f)); sky.advance(1.0f); CHECK(cloud_cover(sky.weather()) == 0.0f);
    }

    // The sea answers the wind late: a set wind raises it at once, a rising one within minutes.
    {
        FieldBus sea;
        const auto felt = [&] { return std::hypot(sea.weather().sea_wind_x, sea.weather().sea_wind_z); };
        CHECK(std::abs(felt() - 4.0f) < 1e-3f);
        sea.set_target(target(12.0f, 0.0f, 14.0f, 0.0f)); sea.advance(kDt); CHECK(std::abs(felt() - 12.0f) < 1e-3f);
        sea.set_target(target(20.0f, 0.0f, 14.0f, 1.0f)); sea.advance(60.0f); CHECK(felt() > 14.0f && felt() < 17.0f);
        sea.advance(1200.0f); CHECK(std::abs(felt() - 20.0f) < 0.05f);
        auto odd = sea.weather(); odd.sea_wind_x = NAN; CHECK(!valid(odd));
    }

    // The same rain falls as snow in the cold and melts to water when it warms up.
    bus.set_target(target(10.0f, 1.0f, -6.0f, 0.0f));
    bus.advance(900.0f);
    CHECK(bus.weather().snow_depth_m > 0.15f && bus.weather().snow_depth_m < 0.2f && bus.weather().wetness < 0.01f && friction_scale(bus.weather()) < 0.5f);
    bus.set_target(target(3.0f, 0.0f, 12.0f, 0.0f));
    bus.advance(300.0f);
    CHECK(bus.weather().snow_depth_m > 0.0f && bus.weather().wetness > 0.2f);
    bus.advance(7200.0f);
    CHECK(bus.weather().snow_depth_m == 0.0f);
    bus.set_target(target(3.0f, 1.0f, 8.0f, 0.0f)); bus.advance(60.0f);
    bus.set_target(target(3.0f, 0.0f, -10.0f, 0.0f)); bus.advance(600.0f);
    CHECK(bus.weather().ice > 0.5f && friction_scale(bus.weather()) < 0.5f); // black ice

    // A state copied in the middle of a change goes on identically, bit for bit.
    std::mt19937 random{9};
    std::uniform_real_distribution<float> u{0.0f, 1.0f};
    FieldBus a, b;
    for (int round = 0; round < 60; ++round) {
        const Sage2WeatherTarget t{u(random) * 60.0f, u(random) * 1440.0f - 720.0f, u(random), u(random), u(random) < 0.5f ? 0.0f : u(random), u(random) * 60.0f - 25.0f, u(random) * 40.0f, u(random), u(random), 0u};
        CHECK(valid(t));
        a.set_target(t);
        for (int i = 0; i < 400; ++i) a.step(kDt);
        b.set_state(a.weather());
        for (int i = 0; i < 400; ++i) { a.step(kDt); b.step(kDt); }
        CHECK(same(a.weather(), b.weather()) && valid(a.weather()));
        const float f = friction_scale(a.weather());
        CHECK(f >= 0.1f && f <= 1.0f);
    }
    auto bad = target(4, 0, 14, 0); bad.rain = NAN; CHECK(!valid(bad));
    bad = target(4, 0, 14, 0); bad.mist = 1.1f; CHECK(!valid(bad));
    bad = target(4, 0, 14, 0); bad.clouds = -0.1f; CHECK(!valid(bad));
    bad = target(4, 0, 14, 0); bad.reserved = 1u; CHECK(!valid(bad));
    auto state = a.weather(); state.wetness = 1.5f; CHECK(!valid(state));
    state = a.weather(); state.drift_x = NAN; CHECK(!valid(state));
}

void wind() {
    // Divergence of the eddies against the size of their gradients, and their strength.
    std::mt19937 random{5};
    std::uniform_real_distribution<float> at{0.0f, 4096.0f};
    double square = 0.0, divergence = 0.0, gradient = 0.0;
    constexpr int count = 20000;
    constexpr float h = 0.0625f;
    for (int i = 0; i < count; ++i) {
        const Vec3 p{at(random), at(random) * 0.1f, at(random)}, v = wind_eddies(p);
        square += static_cast<double>(v.x * v.x + v.y * v.y + v.z * v.z);
        const auto d = [&](Vec3 e) { return (wind_eddies(p + e * h) - wind_eddies(p - e * h)) * (0.5f / h); };
        const Vec3 dx = d({1, 0, 0}), dy = d({0, 1, 0}), dz = d({0, 0, 1});
        divergence += std::abs(static_cast<double>(dx.x + dy.y + dz.z));
        gradient += static_cast<double>(std::abs(dx.x) + std::abs(dy.y) + std::abs(dz.z));
    }
    const double strength = std::sqrt(square / count);
    std::printf("eddies: rms %.3f, divergence / gradient %.5f\n", strength, divergence / gradient);
    CHECK(strength > 0.8 && strength < 1.25);
    CHECK(divergence / gradient < 0.01);

    // The mean of the wind is the wind that was asked for, and it repeats after kWindPeriod.
    const WindParams w{8.0f, 3.0f, 0.6f, 0.5f, 100.25f, 2000.5f, 17.0f};
    Vec3 sum{};
    float fastest = 0.0f;
    for (int i = 0; i < count; ++i) {
        const Vec3 p{at(random), 10.0f, at(random)}, v = wind_at(w, p, 10.0f), again = wind_at(w, p + Vec3{4096.0f, 0.0f, -4096.0f}, 10.0f);
        CHECK(sage2::math::length(v - again) < 0.02f);
        sum = sum + v * (1.0f / count);
        fastest = std::max(fastest, sage2::math::length(v));
    }
    std::printf("wind: mean %.2f %.2f %.2f for 8 0 3, fastest %.1f\n", sum.x, sum.y, sum.z, fastest);
    CHECK(std::abs(sum.x - 8.0f) < 0.4f && std::abs(sum.y) < 0.1f && std::abs(sum.z - 3.0f) < 0.4f && fastest < 8.54f * 2.8f);
    CHECK(sage2::math::length(wind_at(w, {5, 300, 5}, 300.0f)) > sage2::math::length(wind_at(w, {5, 300, 5}, 0.3f)));
    CHECK(wind_at(w, {5, 0, 5}, 0.0f).y == 0.0f);
    const Vec3 calm = wind_at({}, {1, 2, 3}, 5.0f);
    CHECK(calm.x == 0.0f && calm.y == 0.0f && calm.z == 0.0f);

    // Far from the origin the same air has the same wind, to the precision of a double.
    FieldBus bus;
    const auto near = bus.sample({100.5, 20.0, 40.25}, 10.0), far = bus.sample({100.5 + 4096.0 * 50000, 20.0, 40.25 - 4096.0 * 50000}, 10.0);
    CHECK(std::memcmp(&near, &far, sizeof near) == 0);
}

void cosmetic() {
    FieldBus bus, quiet;
    const Sage2FieldImpulse blast{{0, 1, 0}, {5, 0, 0}, 40.0f, 8.0f, 12.0f, 0.5f, 1.0f, 1.0f, 0.0f};
    CHECK(valid(blast));
    for (int i = 0; i < 300; ++i) {
        if (i % 3 == 0) bus.add({&blast, 1});
        bus.step(kDt); quiet.step(kDt);
        bus.frame(kDt); bus.expire(kDt);
    }
    CHECK(same(bus.weather(), quiet.weather()));
    const auto a = bus.sample({1, 2, 3}, 0.0), b = quiet.sample({1, 2, 3}, 0.0);
    CHECK(std::memcmp(&a, &b, sizeof a) == 0); // a blast at arm's length does not reach gameplay
    CHECK(bus.stats().impulses == 100 && bus.stats().impulses_alive >= 9 && bus.stats().impulses_alive <= 11 && bus.stats().impulses_dropped == 0);
    for (int i = 0; i < 40; ++i) bus.expire(kDt);
    CHECK(bus.stats().impulses_alive == 0);
    auto once = blast; once.duration_s = 0.0f;
    bus.add({&once, 1}); bus.frame(kDt);
    CHECK(bus.sources().size() == 1);
    bus.expire(kDt);
    CHECK(bus.sources().empty());
    for (int i = 0; i < 70; ++i) { auto n = blast; n.duration_s = 1.0f + static_cast<float>(i); bus.add({&n, 1}); }
    CHECK(bus.sources().size() == SAGE2_FIELDS_MAX_IMPULSES && bus.stats().impulses_dropped == 6);
    for (const auto& s : bus.sources()) CHECK(s.left > 6.5f); // the shortest went first
    auto bad = blast; bad.radius_m = 0.0f; CHECK(!valid(bad));
    bad = blast; bad.position.y = NAN; CHECK(!valid(bad));

    // The visual clock never runs backwards at any tick rate, keeps going without ticks, and follows a jump.
    for (const int every : {0, 1, 2, 3, 6}) {
        FieldBus v;
        double last = -1.0;
        for (int f = 0; f < 1200; ++f) {
            if (every && f % every == 0) v.step(kDt * static_cast<float>(every));
            v.frame(kDt); v.expire(kDt);
            CHECK(v.visual_time() > last && v.visual_time() - last < 1.0 + 2.0 * kDt);
            last = v.visual_time();
        }
        CHECK(std::abs(last - 20.0) < 0.2);
        v.advance(100.0f); v.frame(kDt);
        CHECK(v.visual_time() == v.weather().time_s);
    }
}
} // namespace

int main() {
    weather();
    wind();
    cosmetic();
    std::puts("weather ok");
}
