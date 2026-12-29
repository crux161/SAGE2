// SPDX-License-Identifier: Apache-2.0
// M9 calm water: which level of water gets a mirrored view, from what the lighting pass reports.
#include "render/water_mirror.hpp"
#include <cstdio>
#include <vector>

using namespace sage2::render;
namespace {
int failures = 0;
void expect(bool ok, const char* what) { if (!ok) { std::printf("FAILED: %s\n", what); ++failures; } }
constexpr double kEye = 52.3;
constexpr std::uint32_t kSamples = 14400; // of a picture of 1280 x 720
struct Water { double level; std::uint32_t samples; double wave, far = 50.0; }; // m
// As report_water() in lighting_eval.slang counts it.
std::array<std::uint32_t, kMirrorSeen> report(const std::vector<Water>& waters, double eye = kEye) {
    std::array<std::uint32_t, kMirrorSeen> seen{};
    for (const auto& w : waters)
        for (std::uint32_t i = 0; i < w.samples; ++i) {
            const double y = w.level + w.wave * std::sin(i * 2.399963), down = (eye - y) / kMirrorBin;
            if (down < 0.0 || down >= kMirrorBins) continue;
            const auto bin = static_cast<std::uint32_t>(down);
            ++seen[bin]; seen[kMirrorBins + bin] += static_cast<std::uint32_t>((down - bin) * 1024.0);
            seen[kMirrorBins * 2 + bin] = std::max(seen[kMirrorBins * 2 + bin], static_cast<std::uint32_t>(w.far * 16.0));
        }
    return seen;
}
void watch(CalmWater& c, const std::vector<Water>& waters, int frames, double eye = kEye) { const auto seen = report(waters, eye); for (int i = 0; i < frames; ++i) c.see(seen, eye, kSamples); }
} // namespace

int main() {
    { // nothing to mirror
        CalmWater c;
        watch(c, {}, 40);
        expect(!c.visible(), "no water, no view");
        watch(c, {{48.0, 60, 0.0}}, 40);
        expect(!c.visible(), "a few pixels of water are not worth a view");
    }
    { // one pond, at any height within a bin or across two
        double worst = 0.0;
        for (int i = 0; i < 97; ++i) {
            CalmWater c;
            const double level = 20.0 + i * 0.317;
            watch(c, {{level, 3000, 0.02}}, 40);
            expect(c.visible() && c.strength() == 1.0f, "calm water is mirrored");
            worst = std::max(worst, std::abs(c.level() - level));
        }
        std::printf("level found within %.4f m\n", worst);
        expect(worst < 0.003, "the level is that of the water");
    }
    { // it fades in and out rather than appearing at once
        CalmWater c;
        watch(c, {{48.0, 3000, 0.0}}, 1);
        expect(c.visible() && c.strength() < 0.1f, "it fades in");
        watch(c, {{48.0, 3000, 0.0}}, 20);
        watch(c, {}, 5);
        expect(c.visible() && c.strength() < 0.7f && std::abs(c.level() - 48.0) < 0.01, "it fades out where it was");
        watch(c, {}, 10);
        expect(!c.visible(), "and then its view is no longer drawn");
    }
    { // the larger of two levels; a rival has to be clearly larger to take over
        CalmWater c;
        watch(c, {{48.0, 4000, 0.02}, {44.0, 2500, 0.02}}, 40);
        expect(std::abs(c.level() - 48.0) < 0.01, "the larger water is mirrored");
        for (int i = 0; i < 60; ++i) watch(c, {{48.0, 3000 + (i % 2) * 400u, 0.02}, {44.0, 3400 - (i % 2) * 400u, 0.02}}, 1);
        expect(c.strength() == 1.0f && std::abs(c.level() - 48.0) < 0.01, "two that take turns do not flicker");
        const auto gone = report({{48.0, 500, 0.02}, {44.0, 6000, 0.02}});
        bool jumped = false;
        for (int i = 0; i < 60; ++i) { const double was = c.level(); const float shown = c.strength(); c.see(gone, kEye, kSamples); jumped = jumped || (std::abs(c.level() - was) > 0.2 && shown > 0.1f); }
        expect(std::abs(c.level() - 44.0) < 0.01 && c.strength() == 1.0f, "the new one takes over");
        expect(!jumped, "only once the old one has faded");
    }
    { // a river falls away from the viewer: the level follows where most of it is, without jumps
        CalmWater c;
        double most = 0.0;
        for (int i = 0; i < 400; ++i) {
            const double was = c.level(); const bool seen = c.visible();
            watch(c, {{48.0 - i * 0.004, 3000, 0.10}}, 1);
            if (seen) most = std::max(most, std::abs(c.level() - was));
        }
        expect(c.strength() == 1.0f && std::abs(c.level() - (48.0 - 399 * 0.004)) < 0.04 && most < 0.05, "it follows water that falls");
    }
    { // small waves are calm water; a storm at sea, or water at all heights, is not
        CalmWater calm, storm, fall;
        watch(calm, {{0.0, 9000, 0.35}}, 40, 6.0);
        watch(storm, {{0.0, 9000, 2.6}}, 40, 6.0);
        std::vector<Water> steps;
        for (int i = 0; i < 20; ++i) steps.push_back({30.0 + i, 300, 0.1});
        watch(fall, steps, 40);
        expect(calm.visible() && std::abs(calm.level()) < 0.08, "ripples of a third of a metre are mirrored at their middle");
        expect(!storm.visible(), "a storm is not");
        expect(!fall.visible(), "nor is a cascade");
    }
    { // water above the eye, or far below it, cannot be reported; the eye may move
        CalmWater c;
        watch(c, {{60.0, 5000, 0.0}, {-40.0, 5000, 0.0}}, 40);
        expect(!c.visible(), "water above the eye or too far below it");
        watch(c, {{48.0, 3000, 0.0}}, 30);
        for (int i = 0; i < 100; ++i) watch(c, {{48.0, 3000, 0.0}}, 1, kEye + i * 0.13);
        expect(c.strength() == 1.0f && std::abs(c.level() - 48.0) < 0.002, "the level stays while the eye rises");
        c.forget();
        expect(!c.visible(), "forgotten");
    }
    { // how far it goes: at once when more of it shows, little by little when less does, and of this water alone
        CalmWater c;
        expect(c.farthest() == 0.0, "no water goes nowhere");
        watch(c, {{48.0, 3000, 0.02, 40.0}, {40.0, 900, 0.02, 900.0}}, 40);
        expect(c.farthest() >= 40.0 && c.farthest() < 60.0, "as far as this water is seen, not another");
        watch(c, {{48.0, 3000, 0.02, 400.0}}, 1);
        expect(c.farthest() >= 400.0, "farther at once");
        watch(c, {{48.0, 3000, 0.02, 40.0}}, 1);
        expect(c.farthest() > 300.0, "nearer only slowly");
        watch(c, {{48.0, 3000, 0.02, 40.0}}, 200);
        expect(c.farthest() < 60.0, "but in the end");
    }
    expect(mirror_side(1280) == 640 && mirror_side(721) == 361 && mirror_side(1) == 1, "half the size of the picture");
    std::printf("calm water: %d failures\n", failures);
    return failures != 0;
}
