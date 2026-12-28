// SPDX-License-Identifier: Apache-2.0
// M9 water, far field, CPU half: the waves have the energy the wind gives them, move at the speed of deep water, turn
// towards the beach and break there, leave sheltered bays calm, and come out bit for bit the same every time.
#include "world/ocean.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
using namespace sage2::world;
namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++failures; } } while (0)
constexpr std::uint32_t kWide = 400, kDeep = 300; // 3.2 x 2.4 km
// A straight beach along x at z = 400 m, 1 in 10, with a headland from the west that shelters what lies behind it.
ShoreMap beach(bool headland) {
    std::vector<float> h(std::size_t{kWide} * kDeep);
    for (std::uint32_t z = 0; z < kDeep; ++z) for (std::uint32_t x = 0; x < kWide; ++x) {
        const float mz = static_cast<float>(z) * 8.0f, mx = static_cast<float>(x) * 8.0f;
        float v = std::max((400.0f - mz) * 0.1f, -60.0f);
        if (headland && mx < 1200.0f && mz > 900.0f && mz < 1000.0f) v = 15.0f;
        h[std::size_t{z} * kWide + x] = v;
    }
    return ShoreMap::build(std::move(h), kWide, kDeep, 0.0, 0.0);
}
Sage2WeatherState weather(float x, float z, double time) { Sage2WeatherState s{}; s.sea_wind_x = x; s.sea_wind_z = z; s.time_s = time; return s; }
} // namespace

int main() {
    double sine_off = 0.0, exp_off = 0.0;
    for (int i = -1000; i <= 1000; ++i) {
        const double turn = i / 2000.0; const float x = static_cast<float>(-std::abs(i) * 0.05);
        sine_off = std::max(sine_off, std::abs(double{sine_turn(static_cast<std::uint32_t>(static_cast<std::int64_t>(turn * 4294967296.0)))} - std::sin(turn * 2.0 * std::numbers::pi)));
        exp_off = std::max(exp_off, std::abs(double{falling_exp(x)} / std::exp(double{x}) - 1.0));
    }
    std::printf("sine off by %.1e, exponential by %.1e of its value\n", sine_off, exp_off);
    CHECK(sine_off < 6e-7 && exp_off < 4e-7);
    const ShoreMap open = beach(false), lee = beach(true);
    CHECK(!open.empty() && open.width() == kWide);
    CHECK(open.swell_heading()[1] < -0.99f);
    CHECK(ShoreMap::build(std::vector<float>(100, 5.0f), 10, 10, 0, 0).empty());

    // Energy, in deep water with the wind towards the beach.
    Sea sea;
    double was = 0.0;
    for (const float wind : {4.0f, 8.0f, 14.0f, 22.0f}) {
        double sum = 0.0, squares = 0.0, top = 0.0; int n = 0;
        for (int t = 0; t < 6; ++t) for (int i = 0; i < 60; ++i) for (int j = 0; j < 20; ++j) {
            const double h = sea.height(open, weather(0.0f, -wind, 100.0 + t * 37.7), 1000.0 + i * 17.3, 1500.0 + j * 29.1);
            sum += h; squares += h * h; top = std::max(top, std::abs(h)); ++n;
        }
        const auto model = sea.model(open, weather(0.0f, -wind, 100.0));
        // 10 km of water make 0.926 of what the open sea would have; waves below 2 m are left out.
        const double have = squares / n, want = (double{model.energy[0]} + double{model.energy[1]}) * 0.857;
        std::printf("wind %4.1f: height %.2f m (4 sigma), model %.2f m, mean %+.3f, furthest %.2f of %.2f, white below %.2f\n", static_cast<double>(wind), 4.0 * std::sqrt(have), 4.0 * std::sqrt(want), sum / n, top, static_cast<double>(model.reach), static_cast<double>(model.foam[1]));
        CHECK(std::abs(std::sqrt(have / want) - 1.0) < 0.20 && std::abs(sum / n) < 0.15 * std::sqrt(want) + 0.02 && top < static_cast<double>(model.reach) && have > was);
        was = have;
    }
    // What `velocity` says is how the surface moves: vertical speed = dh/dt + u dh/dx + w dh/dz.
    double off = 0.0, all = 0.0;
    for (int i = 0; i < 300; ++i) {
        const double x = 900.0 + i * 5.1, z = 1500.0 + i * 1.7, t = 50.0 + i * 0.9, e = 1.0 / 64.0;
        const auto now = sea.sample(open, weather(3.0f, -9.0f, t), x, z);
        const double later = sea.height(open, weather(3.0f, -9.0f, t + e), x, z), before = sea.height(open, weather(3.0f, -9.0f, t - e), x, z);
        const double rate = (later - before) / (2.0 * e) - (double{now.velocity.x} * double{now.normal.x} + double{now.velocity.z} * double{now.normal.z}) / double{now.normal.y};
        off += (rate - double{now.velocity.y}) * (rate - double{now.velocity.y}); all += rate * rate;
    }
    std::printf("vertical speed against the surface's own: %.3f of %.3f m/s rms\n", std::sqrt(off / 300), std::sqrt(all / 300));
    CHECK(off < all * 0.03);

    // The beach: slower and slower towards it, dry a little way up, and never any water far up.
    const auto& c = open.cells();
    const auto cell = [&](std::uint32_t x, std::uint32_t z) { return c[std::size_t{z} * kWide + x]; };
    double seconds = 0.0;
    for (std::uint32_t z = 51; z < 120; ++z) { // depth 0.8 m per node from z = 400 m
        const float a = -cell(200, z).ground, b = -cell(200, z - 1).ground;
        seconds += 8.0 / std::max(std::sqrt(9.81 * 0.5 * (std::max(double{a}, 0.0) + std::max(double{b}, 0.0))), 1.6);
    }
    std::printf("a wave needs %.1f s from 700 m out; by hand %.1f s\n", static_cast<double>(cell(200, 119).travel), seconds);
    CHECK(std::abs(double{cell(200, 119).travel} / seconds - 1.0) < 0.12 && cell(200, 45).travel < 0.0f && std::abs(cell(200, 80).travel_x) < 1e-3f && cell(200, 80).travel_z > 0.0f);
    double reach = 0.0, highest = -10.0, lowest = 10.0;
    for (int t = 0; t < 400; ++t) {
        const auto w = weather(0.0f, -10.0f, 20.0 + t * 0.25);
        for (double z = 400.0; z > 340.0; z -= 0.5) if (sea.sample(open, w, 1600.0, z).depth > 0.0f) reach = std::max(reach, 400.0 - z);
        const double h = sea.height(open, w, 1600.0, 410.0); // 1 m deep
        highest = std::max(highest, h); lowest = std::min(lowest, h);
    }
    std::printf("10 m/s on a 1:10 beach: runs %.1f m up it; 1 m deep water goes from %.2f to %.2f m\n", reach, lowest, highest);
    CHECK(reach > 2.0 && reach < 25.0 && highest - lowest > 0.4 && highest < 1.6 && lowest > -1.0);

    // Behind the headland, with wind along the coast from the west, and far from it.
    const auto rough = [&](const ShoreMap& map, double x, double z) {
        double squares = 0.0;
        for (int i = 0; i < 400; ++i) { const double h = sea.height(map, weather(-0.5f, -11.0f, 30.0 + (i % 20) * 3.1), x + (i / 20) * 9.7, z + (i % 7) * 5.0); squares += h * h; }
        return 4.0 * std::sqrt(squares / 400);
    };
    const double calm = rough(lee, 500.0, 760.0), exposed = rough(open, 500.0, 760.0);
    std::printf("waves behind a headland %.2f m, without it %.2f m\n", calm, exposed);
    CHECK(calm < exposed * 0.45);

    // The same bits: twice here, and against a value from another build of the same source.
    std::uint64_t hash = 14695981039346656037ull;
    for (int round = 0; round < 2; ++round) {
        Sea again; std::uint64_t h = 14695981039346656037ull;
        for (int i = 0; i < 200; ++i) {
            const auto p = again.sample(lee, weather(5.0f + static_cast<float>(i / 50), -7.0f, 12.25 + (i / 10) * 1.0 / 60.0), 40.0 * (i % 80), 380.0 + 9.0 * i);
            unsigned char bytes[sizeof p.height + sizeof p.velocity];
            std::memcpy(bytes, &p.height, sizeof p.height); std::memcpy(bytes + sizeof p.height, &p.velocity, sizeof p.velocity);
            for (const unsigned char b : bytes) h = (h ^ b) * 1099511628211ull;
        }
        CHECK(round == 0 || h == hash);
        hash = h;
    }
    std::printf("bits %016llx\n", static_cast<unsigned long long>(hash));
    CHECK(hash == 0x12dcc569283a2a77ull);
    // A clock that has run for a month still gives whole waves.
    const double young = sea.height(open, weather(0.0f, -9.0f, 11.0), 1300.0, 1700.0), old = sea.height(open, weather(0.0f, -9.0f, 11.0 + 1024.0 * 2500.0), 1300.0, 1700.0);
    CHECK(young == old);

    const auto begin = std::chrono::steady_clock::now();
    double keep = 0.0;
    for (int i = 0; i < 100; ++i) keep += sea.height(open, weather(0.0f, -9.0f, 400.0 + i / 60.0), 1300.0, 1700.0);
    const auto solved = std::chrono::steady_clock::now();
    for (int i = 0; i < 10000; ++i) keep += sea.sample(open, weather(0.0f, -9.0f, 400.0), 1300.0 + i * 0.1, 1700.0).height;
    const auto done = std::chrono::steady_clock::now();
    std::printf("%.2f ms a tick, %.2f us a sample (%g)\n", std::chrono::duration<double, std::milli>(solved - begin).count() / 100, std::chrono::duration<double, std::micro>(done - solved).count() / 10000, keep);
    std::printf(failures ? "sea: %d checks failed\n" : "sea: ok\n", failures);
    return failures != 0;
}
