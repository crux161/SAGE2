// SPDX-License-Identifier: Apache-2.0
#include "flora.hpp"
#include "world_types.hpp"
#include "../geom/spline.hpp"
#include <span>

namespace sage2::world {
using math::Vec3;
namespace {
constexpr float kTau = 6.2831853f, kGolden = 2.399963f; // golden angle: even turns that never line up

struct Vertex { Vec3 p, n; float u{}, v{}; };
struct Ring { Vec3 p; float r{}, flute{}; }; // flute pushes every other side outwards: buttresses

// One plant under construction. Draws from rnd() stand in separate initialisers: the order of evaluation inside
// one expression is up to the compiler.
struct Grower {
    std::vector<render::GpuTriangle> tris;
    std::uint32_t seed{}, counter{};
    Vec3 crown{}, extent{1, 1, 1}; // ellipsoid that normals bend away from and shade is measured in

    float rnd() noexcept { return static_cast<float>(hash_cell(seed, static_cast<std::int32_t>(counter++), 0, 0)) * (1.0f / 4294967296.0f); }
    float rnd(float a, float b) noexcept { return a + (b - a) * rnd(); }
    void add(const Vertex& a, const Vertex& b, const Vertex& c) {
        tris.push_back(geom::make_gpu_tri(a.p, b.p, c.p, a.n, b.n, c.n, a.u, a.v, b.u, b.v, c.u, c.v));
    }
    // Bark; u is 0.75 on the ridges and 0.35 in the furrows between them.
    void tube(std::span<const Ring> rings, int sides) {
        const Vec3 axis = math::normalize(rings.back().p - rings.front().p);
        const Vec3 x = math::normalize(math::cross(axis, std::abs(axis.y) > 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0})), z = math::cross(axis, x);
        const auto at = [&](const Ring& r, int i) {
            const float t = kTau * static_cast<float>(i % sides) / static_cast<float>(sides);
            const Vec3 d = x * std::cos(t) + z * std::sin(t);
            return Vertex{r.p + d * (r.r * (i % 2 ? 1.0f : 1.0f + r.flute)), d, i % 2 ? 0.35f : 0.75f, -1};
        };
        for (std::size_t k = 0; k + 1 < rings.size(); ++k) for (int i = 0; i < sides; ++i) {
            const Vertex a = at(rings[k], i), b = at(rings[k], i + 1), c = at(rings[k + 1], i + 1), d = at(rings[k + 1], i);
            add(a, b, c); add(a, c, d);
        }
    }
    // Leaf vertex: the normal follows clump and crown, the shade falls off towards the inside and underneath.
    Vertex leaf(Vec3 p, Vec3 clump, Vec3 face, float tone, float v) const noexcept {
        const Vec3 o{(p.x - crown.x) / extent.x, (p.y - crown.y) / extent.y, (p.z - crown.z) / extent.z};
        const float shade = 0.75f * std::min(math::length(o), 1.1f) + 0.22f * o.y - 0.12f + tone;
        return {p, math::normalize(math::normalize(p - clump) * 0.55f + math::normalize(o) * 0.45f + face * 0.35f + Vec3{0, 0.2f, 0}), std::clamp(shade, 0.0f, 1.0f), v};
    }
    // A spray cut out of one sheet: teeth to either side of a spine close its middle and tear its edge.
    // dir: where it grows; face: its upper side; width: length of the longest tooth; sag: drop of the tip per length.
    void frond(Vec3 base, Vec3 dir, Vec3 face, Vec3 clump, float length, float width, float sag, int steps, float tone) {
        const Vec3 side = math::normalize(math::cross(dir, face)), up = math::cross(side, dir);
        const auto spine = [&](float s) { return base + dir * (length * s) - Vec3{0, sag * length * s * s, 0}; };
        for (int i = 0; i < steps; ++i) {
            const float s0 = static_cast<float>(i) / static_cast<float>(steps), s1 = static_cast<float>(i + 1) / static_cast<float>(steps);
            const Vertex a = leaf(spine(s0), clump, up, tone - 0.22f + 0.2f * s0, 0.3f + 0.5f * s0), b = leaf(spine(s1), clump, up, tone - 0.22f + 0.2f * s1, 0.3f + 0.5f * s1);
            for (const float k : {-1.0f, 1.0f}) {
                const float reach = width * (1.0f - 0.65f * s0) * rnd(0.55f, 1.25f), hang = rnd(0.1f, 0.8f), sweep = rnd(0.2f, 0.8f);
                const Vertex t = leaf(spine(k < 0 ? s0 : s1) + (side * k + dir * sweep - up * hang) * reach, clump, up, tone + 0.10f, 0.4f + 0.6f * s1);
                if (k < 0) add(a, b, t); else add(b, a, t);
            }
        }
    }
    // One folded, pointed leaf.
    void blade(Vec3 base, Vec3 dir, Vec3 face, Vec3 clump, float length, float half, float tone) {
        const Vec3 side = math::normalize(math::cross(dir, face)), up = math::cross(side, dir), mid = base + dir * (length * 0.5f) + up * (half * 0.35f);
        const Vertex a = leaf(base, clump, up, tone - 0.16f, 0.4f), c = leaf(base + dir * length, clump, up, tone + 0.10f, 0.9f);
        const Vertex l = leaf(mid - side * half, clump, up - side * 0.5f, tone, 0.7f), r = leaf(mid + side * half, clump, up + side * 0.5f, tone, 0.7f);
        add(a, c, l); add(a, r, c);
    }
    // A leaf of three lobes, for plants that stand at eye level.
    void palm(Vec3 base, Vec3 dir, Vec3 face, Vec3 clump, float length, float tone) {
        const Vec3 side = math::normalize(math::cross(dir, face)), up = math::cross(side, dir);
        const auto at = [&](float along, float out, float rise, float shade) {
            return leaf(base + dir * (length * along) + side * (length * out) + up * (length * rise), clump, up + side * (out * 0.6f), tone + shade, 0.4f + 0.5f * along);
        };
        const Vertex a = at(0, 0, 0, -0.16f), l = at(0.42f, -0.17f, 0.05f, 0), r = at(0.42f, 0.17f, 0.05f, 0);
        add(a, r, l); add(l, r, at(1.0f, 0, -0.06f, 0.10f));
        add(a, l, at(0.62f, -0.55f, -0.05f, 0.08f)); add(a, at(0.62f, 0.55f, -0.05f, 0.08f), r);
    }
    // Leaves in turn to the left and right of a twig that is too thin to draw, the last one at its end.
    void twig(Vec3 base, Vec3 dir, Vec3 face, Vec3 clump, float length, int leaves, float size, float half, float tone) { // half = 0: lobed leaves
        const Vec3 side = math::normalize(math::cross(dir, face)), up = math::cross(side, dir);
        for (int i = 0; i < leaves; ++i) {
            const float s = (static_cast<float>(i) + 0.4f) / static_cast<float>(leaves), k = i + 1 == leaves ? 0.0f : i % 2 ? 1.0f : -1.0f;
            const float out = rnd(0.7f, 1.2f), hang = rnd(-0.1f, 0.75f), grow = size * rnd(0.8f, 1.2f), tilt = rnd(-0.5f, 0.5f);
            const Vec3 at = base + dir * (length * s) - Vec3{0, 0.25f * length * s * s, 0}, way = math::normalize(dir * 0.75f + side * (k * out) - Vec3{0, hang, 0});
            if (half > 0.0f) blade(at, way, up + side * tilt, clump, grow, half, tone); else palm(at, way, up + side * tilt, clump, grow, tone);
        }
    }
};

Vec3 heading(float a, float y = 0) noexcept { return {std::cos(a), y, std::sin(a)}; }

void grow_cedar(Grower& g) {
    constexpr float kTop = 20.0f, kBase = 7.4f;
    g.crown = {0.1f, 12.4f, 0}; g.extent = {3.3f, 8.0f, 3.3f};
    const Ring bole[] = {{{0, -0.4f, 0}, 0.60f, 0.55f}, {{0, 0.35f, 0}, 0.44f, 0.35f}, {{0.02f, 1.5f, 0}, 0.34f, 0.08f}, {{0.08f, 7.0f, 0.04f}, 0.26f, 0},
                         {{0.10f, 13.0f, 0.02f}, 0.16f, 0}, {{0.02f, kTop - 0.6f, 0}, 0.03f, 0}};
    g.tube(bole, 10);
    for (int i = 0; i < 7; ++i) { // dead stubs below the crown
        const float y = g.rnd(3.6f, 7.2f), a = g.rnd() * kTau, len = g.rnd(0.35f, 1.0f);
        const Ring stub[] = {{{0.05f, y, 0.02f}, 0.05f}, {Vec3{0.05f, y - 0.15f * len, 0.02f} + heading(a) * len, 0.015f}};
        g.tube(stub, 3);
    }
    constexpr int kBoughs = 84;
    for (int i = 0; i < kBoughs; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kBoughs - 1), a = kGolden * static_cast<float>(i) + g.rnd(-0.4f, 0.4f);
        const float y = kBase + (kTop - 1.3f - kBase) * std::pow(t, 0.92f) + g.rnd(-0.25f, 0.25f);
        // Widest a fifth of the way up, then a slightly convex cone.
        const float reach = 5.4f * std::min(1.0f, 0.72f + 1.6f * t) * std::pow(1.0f - 0.93f * t, 0.72f) * g.rnd(0.78f, 1.10f);
        const Vec3 out = heading(a), root{0.08f, y + 0.25f * reach, 0}, elbow = root + out * (reach * 0.62f) - Vec3{0, 0.22f * reach, 0};
        if (i % 2 == 0 && t < 0.7f) { const Ring limb[] = {{root, 0.055f}, {elbow, 0.02f}}; g.tube(limb, 3); }
        const float tone = g.rnd(-0.10f, 0.10f), size = 0.70f + 0.20f * reach;
        const Vec3 clump = root + out * (reach * 0.5f) - Vec3{0, 0.45f * reach, 0};
        for (int k = 0; k < 4; ++k) { // sprays hang like shingles, their faces turned outwards
            const float f = 0.95f - 0.19f * static_cast<float>(k), turn = (k % 2 ? 1.0f : -1.0f) * g.rnd(0.25f, 0.95f), fall = g.rnd(-0.85f, -0.25f);
            const Vec3 face = out * g.rnd(0.3f, 1.3f) + Vec3{0, 1, 0};
            const float length = size * g.rnd(0.85f, 1.25f);
            g.frond(root + (elbow - root) * f, math::normalize(heading(a + turn, fall)), face, clump, length, size * 0.38f, 0.20f, 6, tone);
        }
        // One broad spray against the bole keeps the crown closed; it bends away from above, so it stays dark.
        const float drop = g.rnd(-0.9f, 0.1f);
        g.frond(root, math::normalize(heading(a + 0.9f, drop)), out + Vec3{0, 0.5f, 0}, root + Vec3{0, 2, 0}, 1.2f * size, 0.62f * size, 0.2f, 6, tone - 0.25f);
    }
    for (int k = 0; k < 6; ++k) { // leader
        const Vec3 dir = math::normalize(heading(kTau * static_cast<float>(k) / 6.0f, k ? 2.6f : 9.0f));
        g.frond({0.02f, kTop - 1.5f, 0}, dir, heading(static_cast<float>(k)), {0, kTop - 2.0f, 0}, k ? 1.05f : 1.52f, 0.30f, 0, 5, 0.05f);
    }
}

// A ball of twigs, its lowest part open, round a few large sprays that keep the sky out. Those bend away from a
// point above, so they stay dark.
void clump(Grower& g, Vec3 c, Vec3 r, int twigs, float tone) {
    for (int i = 0; i < 6; ++i) {
        const float a = kGolden * static_cast<float>(i), y = g.rnd(-0.5f, 0.7f), b = g.rnd() * kTau;
        g.frond(c - heading(a, y) * (0.55f * r.x), math::normalize(heading(a, y)), heading(b, 0.6f), c + Vec3{0, 1.5f, 0}, 1.15f * r.x, 0.45f * r.x, 0, 6, tone - 0.35f);
    }
    for (int i = 0; i < twigs; ++i) {
        const float y = 1.0f - 1.7f * (static_cast<float>(i) + 0.5f) / static_cast<float>(twigs), a = kGolden * static_cast<float>(i) + g.rnd(-0.3f, 0.3f);
        const float k = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const Vec3 d{std::cos(a) * k, y, std::sin(a) * k};
        const float turn = g.rnd(-0.9f, 0.9f), rise = g.rnd(-0.3f, 0.2f), depth = g.rnd(0.45f, 0.85f), shade = tone + g.rnd(-0.08f, 0.08f);
        g.twig(c + d * r * depth, math::normalize(heading(a + turn) * 0.8f + d * 0.6f + Vec3{0, rise, 0}), d + Vec3{0, 0.4f, 0}, c, 0.60f, 6, 0.39f, 0.108f, shade);
    }
}

void grow_broadleaf(Grower& g) {
    g.crown = {0, 7.6f, 0}; g.extent = {5.2f, 4.6f, 5.2f};
    const Vec3 fork{0.12f, 3.0f, 0.05f};
    const Ring bole[] = {{{0, -0.4f, 0}, 0.48f, 0.6f}, {{0, 0.3f, 0}, 0.33f, 0.3f}, {{0.05f, 1.3f, 0.02f}, 0.25f, 0.08f}, {fork, 0.23f, 0}};
    g.tube(bole, 10);
    constexpr int kLimbs = 5;
    for (int i = 0; i < kLimbs; ++i) {
        const float a = kTau * static_cast<float>(i) / kLimbs + g.rnd(-0.25f, 0.25f), rise = g.rnd(0.9f, 1.1f);
        const Vec3 knee = fork + heading(a) * 1.3f + Vec3{0, 2.3f * rise, 0}, top = fork + heading(a + 0.2f) * 2.7f + Vec3{0, 5.4f * rise, 0};
        const Ring limb[] = {{fork - Vec3{0, 0.25f, 0}, 0.14f}, {knee, 0.09f}, {top, 0.025f}};
        g.tube(limb, 5);
        const struct { float reach, y, size, from; } tufts[] = {{3.5f, 6.3f, 1.2f, 0.0f}, {3.9f, 8.6f, 1.4f, 0.5f}, {2.0f, 10.0f, 1.45f, 0.9f}};
        for (int k = 0; k < 3; ++k) {
            const auto& q = tufts[k];
            const float b = a + (k == 1 ? 0.55f : -0.15f) + g.rnd(-0.2f, 0.2f), s = q.size * g.rnd(0.85f, 1.15f), reach = q.reach * g.rnd(0.85f, 1.1f);
            const Vec3 c = heading(b) * reach + Vec3{0, q.y + g.rnd(-0.5f, 0.5f), 0};
            const Ring branch[] = {{knee + (top - knee) * q.from, 0.055f}, {c, 0.02f}};
            g.tube(branch, 3);
            clump(g, c, {s, s * 0.8f, s}, 19, g.rnd(-0.06f, 0.06f));
        }
    }
    clump(g, {0.4f, 11.0f, 0.2f}, {1.4f, 1.0f, 1.4f}, 19, 0);
    clump(g, {-0.3f, 7.6f, 0.3f}, {1.5f, 1.1f, 1.5f}, 17, -0.1f);
}

void grow_maple(Grower& g) {
    g.crown = {0.3f, 3.6f, 0}; g.extent = {3.3f, 2.6f, 3.3f};
    constexpr int kPlates = 15;
    const Vec3 heads[2] = {{1.15f, 5.1f, 0.35f}, {-0.95f, 4.1f, -0.5f}};
    for (int s = 0; s < 2; ++s) {
        const Vec3 h = heads[s];
        const Ring stem[] = {{{0.08f * h.x, -0.4f, 0.1f * h.z}, 0.16f, 0.4f}, {{0.12f * h.x, 0.25f, 0.1f * h.z}, 0.115f, 0.1f},
                             {{0.42f * h.x, 1.7f, 0.5f * h.z}, 0.085f}, {{0.8f * h.x, 3.3f, 0.7f * h.z}, 0.055f}, {h, 0.02f}};
        g.tube(stem, 6);
    }
    for (int i = 0; i < kPlates; ++i) {
        const float t = static_cast<float>(i) / (kPlates - 1), a = kGolden * static_cast<float>(i) + 0.4f;
        const Vec3 h = heads[i % 2];
        const float y = 2.3f + 3.55f * t + g.rnd(-0.12f, 0.12f), reach = 2.35f * std::sqrt(std::max(0.0f, 1.0f - 0.85f * t * t)) * g.rnd(0.75f, 1.05f) * (i % 3 == 2 ? 0.45f : 1.0f);
        const Vec3 stem{h.x * std::min(1.0f, y / h.y), std::min(y - 0.35f, h.y), h.z * std::min(1.0f, y / h.y)}, c = Vec3{0.2f, y, 0} + heading(a) * reach;
        const Ring limb[] = {{stem, 0.035f}, {c - Vec3{0, 0.05f, 0}, 0.012f}};
        g.tube(limb, 3);
        const float size = g.rnd(0.85f, 1.15f), tone = g.rnd(-0.08f, 0.08f);
        for (int k = 0; k < 14; ++k) {
            const float b = kGolden * static_cast<float>(k), r = 0.8f * size * std::sqrt(static_cast<float>(k) / 14.0f);
            const float lift = g.rnd(-0.10f, 0.10f), turn = g.rnd(-0.5f, 0.5f);
            g.twig(c + heading(b) * r + Vec3{0, lift - 0.12f * r, 0}, math::normalize(heading(b + turn, -0.12f)), {0, 1, 0}, c - Vec3{0, 0.6f, 0}, 0.55f * size, 7, 0.21f, 0.0f, tone);
        }
    }
}

void grow_pine(Grower& g) {
    constexpr float kTop = 9.0f;
    g.crown = {0, 4.6f, 0}; g.extent = {2.3f, 4.4f, 2.3f};
    const Ring bole[] = {{{0, -0.4f, 0}, 0.30f, 0.4f}, {{0, 0.3f, 0}, 0.21f, 0.15f}, {{0.10f, 3.0f, 0.04f}, 0.16f}, {{-0.04f, 6.2f, 0.06f}, 0.09f}, {{0, kTop - 0.4f, 0}, 0.02f}};
    g.tube(bole, 8);
    constexpr int kWhorls = 13;
    for (int w = 0; w < kWhorls; ++w) {
        const float t = static_cast<float>(w) / (kWhorls - 1), y = 1.5f + 6.55f * t + g.rnd(-0.22f, 0.22f), start = g.rnd() * kTau;
        const int arms = t > 0.8f ? 4 : 5;
        for (int i = 0; i < arms; ++i) {
            const float a = start + kTau * static_cast<float>(i) / static_cast<float>(arms) + g.rnd(-0.35f, 0.35f), lost = g.rnd();
            const float reach = (2.15f * std::pow(1.0f - t, 0.7f) + 0.25f) * g.rnd(0.55f, 1.12f);
            if (lost < 0.2f) continue;
            const Vec3 root{0, y + g.rnd(-0.18f, 0.18f), 0}, end = root + heading(a, -0.32f + 0.6f * t + g.rnd(-0.18f, 0.18f)) * reach;
            const Ring limb[] = {{root, 0.045f}, {end, 0.012f}};
            g.tube(limb, 3);
            const int tufts = 2 + static_cast<int>(reach * 1.4f);
            const float tone = g.rnd(-0.1f, 0.1f);
            for (int k = 0; k < tufts; ++k) {
                const float f = 0.45f + 0.55f * static_cast<float>(k) / static_cast<float>(tufts - 1);
                const Vec3 at = root + (end - root) * f;
                for (const float turn : {-0.95f, 0.05f, 0.95f}) {
                    const float rise = g.rnd(-0.1f, 0.7f), size = g.rnd(0.8f, 1.2f), b = a + turn + g.rnd(-0.2f, 0.2f);
                    const float outward = g.rnd(-0.2f, 1.2f);
                    const Vec3 face = heading(a) * outward + Vec3{g.rnd(-0.6f, 0.6f), 1, g.rnd(-0.6f, 0.6f)};
                    g.frond(at, math::normalize(heading(b, rise)), face, at - Vec3{0, 0.1f, 0}, 0.66f * size, 0.24f, 0.1f, 4, tone);
                }
            }
        }
    }
    for (int k = 0; k < 6; ++k) { // leader
        const Vec3 dir = math::normalize(heading(kTau * static_cast<float>(k) / 5.0f, k ? 1.5f : 12.0f));
        g.frond({0, kTop - 0.8f, 0}, dir, heading(static_cast<float>(k)), {0, kTop - 1.2f, 0}, k ? 0.55f : 0.81f, 0.16f, 0, 4, 0.05f);
    }
}

void grow_shrub(Grower& g) {
    g.crown = {0, 0.35f, 0}; g.extent = {0.95f, 0.95f, 0.95f};
    constexpr int kRosettes = 46;
    for (int i = 0; i < 8; ++i) { // dark inside, so the ground does not shine through
        const float a = kGolden * static_cast<float>(i), y = g.rnd(0.2f, 1.1f);
        g.frond(Vec3{0, 0.12f, 0} - heading(a) * 0.15f, math::normalize(heading(a, y)), heading(a + 2.0f, 0.5f), {0, 1.2f, 0}, 0.80f, 0.30f, 0, 4, -0.12f);
    }
    for (int i = 0; i < kRosettes; ++i) {
        const float y = 1.0f - 0.92f * (static_cast<float>(i) + 0.5f) / kRosettes, a = kGolden * static_cast<float>(i) + g.rnd(-0.3f, 0.3f), k = std::sqrt(1.0f - y * y);
        const Vec3 c = Vec3{std::cos(a) * k * 0.86f, 0.08f + y * 1.10f, std::sin(a) * k * 0.86f} * g.rnd(0.72f, 1.05f), d = math::normalize(c - Vec3{0, 0.1f, 0});
        if (i % 4 == 0) { const Ring stem[] = {{heading(a) * 0.07f - Vec3{0, 0.05f, 0}, 0.022f}, {c, 0.007f}}; g.tube(stem, 3); }
        const Vec3 x = math::normalize(math::cross(d, {0.1f, 1, 0.05f})), z = math::cross(x, d);
        const float tone = g.rnd(-0.12f, 0.12f), start = g.rnd() * kTau;
        for (int l = 0; l < 9; ++l) {
            const float b = start + kTau * static_cast<float>(l) / 9.0f, length = g.rnd(0.14f, 0.20f), lift = l % 2 ? g.rnd(0.0f, 0.4f) : g.rnd(0.5f, 1.2f);
            g.blade(c, math::normalize(x * std::cos(b) + z * std::sin(b) + d * lift), d, c - d * 0.3f, length, 0.034f, tone);
        }
    }
}

void grow_fern(Grower& g) {
    g.crown = {0, 0.1f, 0}; g.extent = {0.7f, 0.5f, 0.7f};
    constexpr int kFronds = 11, kLeaflets = 28; // leaflets take turns, left and right
    for (int i = 0; i < kFronds; ++i) {
        const bool upright = i % 3 == 0;
        const float a = kTau * (static_cast<float>(i) + g.rnd(0.0f, 0.6f)) / kFronds;
        const float rise = upright ? g.rnd(0.52f, 0.64f) : g.rnd(0.20f, 0.42f), reach = upright ? g.rnd(0.32f, 0.45f) : g.rnd(0.62f, 0.78f);
        const float tone = g.rnd(-0.12f, 0.15f), curl = g.rnd(-0.12f, 0.12f);
        const Vec3 out = heading(a), side = heading(a + 0.25f * kTau);
        const auto spine = [&](float s) { return out * (0.02f + reach * s) + side * (curl * s * s) + Vec3{0, -0.05f + (rise + 0.05f) * s * (2.6f - 1.7f * s), 0}; };
        const Vec3 low{0, -0.2f, 0}, foot = spine(0), neck = spine(0.2f);
        g.add(g.leaf(foot - side * 0.008f, low, out, tone - 0.3f, 0), g.leaf(foot + side * 0.008f, low, out, tone - 0.3f, 0), g.leaf(neck, low, out, tone - 0.2f, 0.2f));
        for (int k = 0; k < kLeaflets; ++k) {
            const float s0 = 0.14f + 0.86f * static_cast<float>(k) / kLeaflets, s1 = s0 + 1.5f / kLeaflets, e = k % 2 ? 1.0f : -1.0f;
            const float w = 0.135f * std::min(1.0f, 0.45f + 1.8f * (s0 - 0.14f)) * std::pow(1.04f - s0, 0.55f);
            const Vec3 p0 = spine(s0), p1 = spine(s1), dir = math::normalize(p1 - p0), up = math::cross(side, dir);
            g.add(g.leaf(p0, low, up, tone - 0.12f, s0), g.leaf(p1, low, up, tone - 0.12f, std::min(s1, 1.0f)),
                  g.leaf(p1 + side * (e * w) + dir * (w * 0.25f) - up * (w * 0.3f), low, up, tone + 0.12f, std::min(s1, 1.0f)));
        }
    }
}

void grow_grass(Grower& g) {
    g.crown = {0, 0, 0}; g.extent = {0.7f, 0.7f, 0.7f};
    for (int i = 0; i < 26; ++i) {
        const bool bent = i % 4 == 3;
        const float a = g.rnd() * kTau, r = 0.48f * std::sqrt(g.rnd()), dir = a + g.rnd(-0.8f, 0.8f);
        const float h = bent ? g.rnd(0.3f, 0.42f) : g.rnd(0.32f, 0.72f), lean = bent ? g.rnd(0.45f, 0.62f) : g.rnd(0.14f, 0.55f);
        const float w = g.rnd(0.011f, 0.017f), tone = g.rnd(-0.2f, 0.2f);
        const Vec3 out = heading(dir), side = heading(dir + 0.25f * kTau);
        // Bent blades carry on over the top and hang.
        const int segments = bent ? 3 : 2;
        const auto at = [&](float s) { return heading(a) * r + out * (lean * s * std::sqrt(s)) + Vec3{0, -0.05f + (h + 0.05f) * (bent ? 2.3f * s - 1.5f * s * s : s * (1.12f - 0.12f * s)), 0}; };
        const Vec3 n = math::normalize(Vec3{0, 1, 0} + out * 0.6f + side * g.rnd(-0.4f, 0.4f));
        const auto vertex = [&](float s, float e) { return Vertex{at(s) + side * (e * w * (1.0f - 0.45f * s)), n, std::clamp(0.35f + 0.4f * s + tone, 0.0f, 1.0f), 0.05f + 0.95f * s}; };
        for (int k = 0; k < segments; ++k) {
            const float s0 = static_cast<float>(k) / static_cast<float>(segments), s1 = static_cast<float>(k + 1) / static_cast<float>(segments);
            if (k + 1 == segments) { g.add(vertex(s0, -1), vertex(s0, 1), vertex(1, 0)); break; }
            g.add(vertex(s0, -1), vertex(s0, 1), vertex(s1, 1)); g.add(vertex(s0, -1), vertex(s1, 1), vertex(s1, -1));
        }
    }
}
// Upright stalks with long leaves that arch away, every third with a brown head.
void grow_reed(Grower& g) {
    g.crown = {0, 0.2f, 0}; g.extent = {0.7f, 1.7f, 0.7f};
    for (int i = 0; i < 17; ++i) {
        const float a = kGolden * static_cast<float>(i) + g.rnd(-0.4f, 0.4f), r = 0.36f * std::sqrt((static_cast<float>(i) + 0.5f) / 17.0f), dir = a + g.rnd(-0.7f, 0.7f);
        const float h = i == 0 ? 1.9f : g.rnd(1.05f, 1.75f), lean = g.rnd(0.04f, 0.22f), tone = g.rnd(-0.14f, 0.14f);
        const Vec3 out = heading(dir), side = heading(dir + 0.25f * kTau), foot = heading(a) * r;
        const auto at = [&](float s) { return foot + out * (lean * h * s * s) + Vec3{0, -0.12f + (h + 0.12f) * s, 0}; };
        const Vec3 n = math::normalize(out + Vec3{0, 0.5f, 0} + side * g.rnd(-0.5f, 0.5f));
        const auto edge = [&](Vec3 p, Vec3 across, float shade, float v) { return Vertex{p + across, n, std::clamp(shade + tone, 0.0f, 1.0f), v}; };
        for (int k = 0; k < 2; ++k) { // the stalk, a strip that narrows upwards
            const float s0 = 0.5f * static_cast<float>(k), s1 = s0 + 0.5f, w0 = 0.010f - 0.004f * s0, w1 = 0.010f - 0.006f * s1;
            g.add(edge(at(s0), side * -w0, 0.3f + 0.4f * s0, s0), edge(at(s0), side * w0, 0.3f + 0.4f * s0, s0), edge(at(s1), side * w1, 0.3f + 0.4f * s1, s1));
            g.add(edge(at(s0), side * -w0, 0.3f + 0.4f * s0, s0), edge(at(s1), side * w1, 0.3f + 0.4f * s1, s1), edge(at(s1), side * -w1, 0.3f + 0.4f * s1, s1));
        }
        const int leaves = 4 + static_cast<int>(g.rnd() * 2.0f);
        for (int l = 0; l < leaves; ++l) {
            const float s = 0.12f + 0.66f * (static_cast<float>(l) + g.rnd(0.0f, 0.8f)) / static_cast<float>(leaves), b = dir + (l % 2 ? 1.0f : -1.0f) * g.rnd(0.6f, 2.2f);
            const float length = g.rnd(0.38f, 0.62f) * (1.15f - 0.4f * s), w = g.rnd(0.010f, 0.015f), top = std::min(s + length / h, 0.98f);
            const Vec3 way = heading(b), across = heading(b + 0.25f * kTau) * w, root = at(s);
            const Vec3 knee = root + way * (0.30f * length) + Vec3{0, 0.62f * length, 0}, tip = root + way * (0.85f * length) + Vec3{0, g.rnd(0.30f, 0.85f) * length, 0};
            const Vec3 up = math::normalize(Vec3{0, 1, 0} - way * 0.7f);
            const auto leaf = [&](Vec3 p, float shade, float v) { return Vertex{p, up, std::clamp(shade + tone, 0.0f, 1.0f), v}; };
            const Vertex kl = leaf(knee - across, 0.62f, 0.5f * (s + top)), kr = leaf(knee + across, 0.62f, 0.5f * (s + top));
            g.add(leaf(root, 0.35f, s), kr, kl); g.add(kl, kr, leaf(tip, 0.85f, top));
        }
        if (i % 3 == 0) { const Ring head[] = {{at(0.86f), 0.004f}, {at(0.89f), 0.015f}, {at(0.97f), 0.013f}, {at(1.0f), 0.002f}}; g.tube(head, 4); }
    }
}
// Ribbons that rise from one root and lie down along +x, each with its own long bends; half of them carry small leaves.
void grow_pondweed(Grower& g) {
    g.crown = {0.7f, 0, 0}; g.extent = {1.5f, 0.6f, 0.6f};
    for (int i = 0; i < 16; ++i) {
        const float length = i == 0 ? 1.45f : g.rnd(0.75f, 1.45f), rise = i == 0 ? 0.5f : g.rnd(0.16f, 0.46f), spread = g.rnd(-0.30f, 0.30f), start = g.rnd() * kTau, swing = g.rnd(0.02f, 0.06f);
        const float w = g.rnd(0.010f, 0.017f), tone = g.rnd(-0.16f, 0.16f), z0 = g.rnd(-0.10f, 0.10f), x0 = g.rnd(-0.08f, 0.08f);
        constexpr int kSteps = 6;
        const auto at = [&](float s) { return Vec3{x0 + length * s * (0.45f + 0.55f * s), -0.05f + (rise + 0.05f) * s * (2.0f - s), z0 + spread * s + swing * (std::sin(start + 7.0f * s) - std::sin(start))}; };
        const auto node = [&](float s, float e) {
            const Vec3 n = math::normalize(Vec3{-0.4f * (1.0f - s), 1.0f, 0.35f * e});
            return Vertex{at(s) + Vec3{0, 0.3f * w * e, e * w * (1.0f - 0.5f * s)}, n, std::clamp(0.30f + 0.5f * s + tone, 0.0f, 1.0f), 0.1f + 0.9f * s};
        };
        for (int k = 0; k < kSteps; ++k) {
            const float s0 = static_cast<float>(k) / kSteps, s1 = static_cast<float>(k + 1) / kSteps;
            if (k + 1 == kSteps) { g.add(node(s0, -1), node(s0, 1), node(1, 0)); break; }
            g.add(node(s0, -1), node(s0, 1), node(s1, 1)); g.add(node(s0, -1), node(s1, 1), node(s1, -1));
        }
        if (i % 2) for (int l = 0; l < 9; ++l) {
            const float s = 0.18f + 0.78f * static_cast<float>(l) / 9.0f, e = l % 2 ? 1.0f : -1.0f, size = g.rnd(0.07f, 0.12f), droop = g.rnd(-0.03f, 0.04f);
            const Vec3 p = at(s), n = math::normalize(Vec3{0, 1, 0.3f * e}), tip = p + Vec3{size * 0.9f, droop, e * size * 0.55f};
            const auto leaf = [&](Vec3 q, float shade) { return Vertex{q, n, std::clamp(shade + tone, 0.0f, 1.0f), 0.1f + 0.9f * s}; };
            g.add(leaf(p, 0.4f), leaf(p + Vec3{size * 0.55f, 0.01f, e * size * 0.10f}, 0.7f), leaf(tip, 0.85f));
        }
    }
}
} // namespace

std::vector<render::GpuTriangle> make_root_mesh() {
    Grower g;
    g.seed = 9007u;
    constexpr int kRoots = 8;
    for (int i = 0; i < kRoots; ++i) {
        const float fan = (static_cast<float>(i) + 0.5f) / kRoots * 2.0f - 1.0f, length = g.rnd(1.35f, 2.0f), thick = g.rnd(0.032f, 0.075f) * (1.15f - 0.5f * std::abs(fan));
        const float start = g.rnd() * kTau, bow = g.rnd(-0.16f, 0.16f);
        const auto at = [&](float s) { // in and out of the earth, and free of it at the end
            const float dive = 0.055f * std::sin(start + 6.5f * s) + 0.02f, free = s * s * s;
            return Vec3{length * s, dive * (1.0f - free) + 0.05f * free - 0.03f * (1.0f - s), fan * (0.16f + 0.75f * s) + bow * std::sin(3.0f * s) + 0.05f * std::sin(start * 2.0f + 9.0f * s)};
        };
        Ring rings[8];
        for (int k = 0; k < 8; ++k) { const float s = static_cast<float>(k) / 7.0f; rings[k] = {at(s), std::max(thick * (1.0f - 0.85f * s), 0.006f)}; }
        g.tube(rings, 6);
        for (int f = 0; f < 3; ++f) { // rootlets
            const float s = g.rnd(0.35f, 0.85f), turn = g.rnd(-1.0f, 1.0f), reach = g.rnd(0.25f, 0.55f), drop = g.rnd(0.02f, 0.16f);
            const Vec3 a = at(s), way = heading(turn);
            const Ring thin[] = {{a, 0.4f * thick}, {a + way * (0.5f * reach) + Vec3{0, 0.02f, 0}, 0.25f * thick}, {a + way * reach - Vec3{0, drop, 0}, 0.004f}};
            g.tube(thin, 4);
        }
    }
    for (auto& t : g.tris) { t.n0[3] = t.n1[3] = t.n2[3] = 0.0f; t.v0[3] = t.v1[3] = t.v2[3] = 15.0f; } // bark in tools/bake_world_props.py
    return std::move(g.tris);
}

std::vector<render::GpuTriangle> make_tree_mesh(FoliageSpecies species) {
    Grower g;
    g.seed = 4001u + species * 977u;
    switch (species) {
    case kFoliageBroadleaf: grow_broadleaf(g); break;
    case kFoliageGrass: grow_grass(g); break;
    case kFoliageCedar: grow_cedar(g); break;
    case kFoliageMaple: grow_maple(g); break;
    case kFoliageShrub: grow_shrub(g); break;
    case kFoliageFern: grow_fern(g); break;
    case kFoliageReed: grow_reed(g); break;
    case kFoliagePondweed: grow_pondweed(g); break;
    default: grow_pine(g);
    }
    return std::move(g.tris);
}
} // namespace sage2::world
