// SPDX-License-Identifier: Apache-2.0
// M9 water: the steady rivers that bodies feel. Every section carries the river's whole water at the depth that Manning's
// law gives, nothing runs uphill, the sea backs a river up, a broken bank does not end it, and every machine gets the same bits.
#include "world/river_flow.hpp"
#include "core/jobs.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
using namespace sage2;
using namespace sage2::world;
namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++failures; } } while (0)
struct Bed { double fall{0.02}, gully_from{1e9}, gully_to{1e9}, flat_from{1e9}; }; // along x
double ground(const void* user, double x, double z) {
    const auto& b = *static_cast<const Bed*>(user);
    const double bed = -std::min(x, b.flat_from) * b.fall, a = std::abs(z);
    if (z > 10.4 && x > b.gully_from && x < b.gully_to) return bed - 1.0;
    return a < 10.0 ? bed : bed + std::min((a - 10.0) * 1.0, 4.0); // 20 m wide with steep banks
}
RiverFlow river(const Bed& bed, double discharge, double sea = -1e9) {
    std::vector<RiverPoint> line;
    for (int i = 0; i <= 60; ++i) line.push_back({i * 12.0, 0.0, ground(&bed, i * 12.0, 0.0)});
    RiverFlow r; r.add(line, 11.0, discharge, ground, &bed, sea); r.index();
    return r;
}
// What runs through a section, summed at half-metre steps by the same rule as a body would feel it.
double through(const RiverFlow& r, const Bed& bed, double x) {
    double q = 0.0;
    for (double z = -28.75; z < 29.0; z += 0.5) {
        const auto p = r.at(x, z);
        const double h = p.water ? p.level - ground(&bed, x, z) : 0.0;
        if (h > 0.0) q += h * double{p.pace * two_thirds(static_cast<float>(h))} * 0.5;
    }
    return q;
}
} // namespace

int main() {
    double off = 0.0;
    for (double x = 1e-6; x < 1e5; x *= 1.01) off = std::max(off, std::abs(double{two_thirds(static_cast<float>(x))} / std::pow(double{static_cast<float>(x)}, 2.0 / 3.0) - 1.0));
    std::printf("x^(2/3) off by %.1e of its value\n", off);
    CHECK(off < 5e-7 && two_thirds(0.0f) == 0.0f && two_thirds(-1.0f) == 0.0f && two_thirds(NAN) == 0.0f);
    CHECK(!RiverFlow{}.at(0.0, 0.0).water);

    { // Even fall: the depth by hand, h^(5/3) sqrt(S)/n * width = Q for a wide bed.
        const Bed bed; const auto r = river(bed, 24.0);
        const double h = r.at(360.0, 0.0).level - ground(&bed, 360.0, 0.0), by_hand = std::pow(24.0 * 0.045 / (20.0 * std::sqrt(0.02)), 0.6), q = through(r, bed, 360.0);
        std::printf("1 in 50, 20 m wide: %.3f m deep, by hand %.3f; carries %.2f of 24 m^3/s\n", h, by_hand, q);
        CHECK(std::abs(h / by_hand - 1.0) < 0.05 && std::abs(q / 24.0 - 1.0) < 0.04);
        const auto p = r.at(360.0, 3.0);
        CHECK(p.way_x > 0.999f && std::abs(double{p.fall_x} + 0.02) < 1e-3 && p.spring == 0.0f && r.at(0.0, 0.0).spring == 1.0f && r.at(720.0, 0.0).spring == 1.0f);
        CHECK(!r.at(360.0, 40.0).water && !r.at(-100.0, 0.0).water && !r.at(1e12, 0.0).water && !r.at(NAN, 0.0).water);
    }
    { // The last third is level: the river backs up behind it and its surface never rises on the way.
        const Bed bed{0.02, 1e9, 1e9, 480.0}; const auto r = river(bed, 24.0);
        bool down = true;
        for (std::size_t i = 1; i < r.nodes().size(); ++i) down = down && r.nodes()[i].level <= r.nodes()[i - 1].level;
        const double before = r.at(240.0, 0.0).level - ground(&bed, 240.0, 0.0), above = r.at(476.0, 0.0).level - ground(&bed, 476.0, 0.0);
        std::printf("behind a level reach: %.2f m deep, further up %.2f\n", above, before);
        CHECK(down && above > before * 1.2 && std::abs(through(r, bed, 600.0) / 24.0 - 1.0) < 0.05);
    }
    { // The sea stands 4 m up the valley's end: its level holds as far as it reaches, and the water there is slow.
        const Bed bed; const auto r = river(bed, 24.0, -10.4);
        const auto end = r.at(715.0, 0.0), up = r.at(300.0, 0.0);
        const float deep = static_cast<float>(end.level - ground(&bed, 715.0, 0.0)), shallow = static_cast<float>(up.level - ground(&bed, 300.0, 0.0));
        std::printf("in the sea's reach: %.2f m deep at %.2f m/s, above it %.2f m at %.2f\n", double{deep}, double{end.pace * two_thirds(deep)}, double{shallow}, double{up.pace * two_thirds(shallow)});
        CHECK(std::abs(end.level + 10.4) < 1e-6 && end.pace * two_thirds(deep) < 0.5f * up.pace * two_thirds(shallow) && r.at(720.0, 0.0).spring == 0.0f);
    }
    { // A gully through one bank, 20 m wide: the river goes on, and only its bed holds water there. 200 m without a bank end it.
        const Bed gully{0.02, 350.0, 370.0}, open{0.02, 250.0, 450.0};
        const auto r = river(gully, 24.0), cut = river(open, 24.0);
        std::printf("gully: %zu nodes, middle %d, beside it %d reach %.1f, further up %d; without banks %zu nodes\n", r.nodes().size(), r.at(360.0, 0.0).water, r.at(360.0, 16.0).water, double{r.nodes()[r.nodes().size() / 2].reach}, r.at(300.0, 16.0).water, cut.nodes().size());
        CHECK(r.nodes().size() == 61 && r.at(360.0, 0.0).water && !r.at(360.0, 16.0).water && r.at(300.0, 16.0).water);
        CHECK(cut.nodes().size() < 61 && !cut.at(200.0, 0.0).water && cut.at(600.0, 0.0).water);
    }

    // The standard world.
    core::JobSystem jobs;
    const Generator world = make_generator(1, &jobs);
    const OverrideSet none;
    const auto begin = std::chrono::steady_clock::now();
    const auto r = RiverFlow::build(world);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
    std::uint64_t hash = 14695981039346656037ull;
    const auto mix = [&](const auto& v) { unsigned char b[sizeof v]; std::memcpy(b, &v, sizeof v); for (const unsigned char c : b) hash = (hash ^ c) * 1099511628211ull; };
    std::size_t ends = 0; bool down = true; double deepest = 0.0, fastest = 0.0, most = 0.0;
    for (std::size_t i = 0; i < r.nodes().size(); ++i) {
        const auto& n = r.nodes()[i];
        const double h = n.level - world.height(n.x, n.z, none);
        mix(n.level); mix(n.pace); mix(n.reach); ends += n.spring == 1.0f;
        deepest = std::max(deepest, h); fastest = std::max(fastest, double{n.pace * two_thirds(static_cast<float>(h))});
        if (i > 0) { const auto& p = r.nodes()[i - 1]; const double gap = std::hypot(n.x - p.x, n.z - p.z); if (gap < 100.0) { down = down && n.level <= p.level; most = std::max(most, p.level - n.level); } }
    }
    for (int i = 0; i < 4000; ++i) { const auto p = r.at(2800.0 + (i % 50) * 9.0, -1480.0 + (i / 50) * 34.0); mix(p.level); mix(p.pace); mix(p.fall_x); }
    std::printf("standard world: %zu nodes, %zu ends, at most %.2f m deep and %.2f m/s, steepest step %.2f m; %.1f ms; bits %016llx\n", r.nodes().size(), ends, deepest, fastest, most, ms, static_cast<unsigned long long>(hash));
    CHECK(r.nodes().size() > 300 && down && deepest < 6.0 && fastest > 2.0 && fastest < 8.0);
    CHECK(hash == 0xeb245fcca3378674ull);
    std::size_t green = 0, clear = 0; // each river has the water that the biome file gives it
    for (const auto& n : r.nodes()) { green += n.algae == 0.45f && n.silt == 0.05f; clear += n.algae == 0.0f && n.silt == 0.0f; }
    CHECK(green > 100 && clear > 100 && green + clear == r.nodes().size());
    // Nowhere across the river does the water shoot, also not where a bank is broken: 9 m/s is a torrent in flood.
    for (const std::uint64_t seed : {1u, 42u, 0x5A6E2u}) {
        const Generator w = make_generator(seed, &jobs);
        double shoots = 0.0, x = 0.0, z = 0.0;
        for (const auto& n : w.water().nodes()) for (double s = -double{n.reach}; s <= double{n.reach}; s += 2.0) {
            const double px = n.x - s * double{n.way_z}, pz = n.z + s * double{n.way_x};
            const auto p = w.water().at(px, pz);
            if (!p.water || w.rivers().at(px, pz).edge > 0.0) continue;
            const double v = double{p.pace * two_thirds(static_cast<float>(p.level - w.height(px, pz, none)))};
            if (v > shoots) { shoots = v; x = px; z = pz; }
        }
        std::printf("seed %llx: at most %.2f m/s, at %.0f %.0f\n", static_cast<unsigned long long>(seed), shoots, x, z);
        CHECK(shoots > 3.0 && shoots < 9.0);
    }
    double keep = 0.0;
    const auto ask = std::chrono::steady_clock::now();
    for (int i = 0; i < 200000; ++i) keep += r.at(2800.0 + (i % 500) * 0.9, -1480.0 + (i / 500) * 6.8).level;
    std::printf("%.0f ns a question (%g)\n", std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - ask).count() / 200000.0, keep);
    std::printf(failures ? "rivers: %d checks failed\n" : "rivers: ok\n", failures);
    return failures != 0;
}
