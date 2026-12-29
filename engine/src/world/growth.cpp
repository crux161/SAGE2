// SPDX-License-Identifier: Apache-2.0
#include "growth.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace sage2::world {
namespace {
constexpr int kSteps = 8;
constexpr float kYears = 40.0f, kStep = kYears / kSteps;
constexpr float kExtent = static_cast<float>(kGrowthTile + 2.0 * kGrowthApron);
constexpr float kCell = 2.0f;                       // metres between light samples
constexpr int kInside = 65;                         // light samples per tile side
constexpr int kMargin = 5;                          // more of them around the apron, for crowns that hang out of it
constexpr int kRim = static_cast<int>(kGrowthApron / kCell) + kMargin; // from the edge of the grid to the tile
constexpr int kGrid = kInside + 2 * kRim;
constexpr std::array<double, 4> kSpacing{4.2, 4.0, 2.4, 1.7}; // lattice per stratum, metres
constexpr float kCanopyClearance = 2.25f, kTrunkClearance = 1.25f;
constexpr float kFallen = 0.21f;                    // share of a closed forest where the canopy has come down,
constexpr float kOpen = 0.13f;                      // and where nothing taller than a shrub is back yet
constexpr float kLeanToLight = 0.18f, kLeanToWind = 0.3f;

// How a species grows: metres it can reach on the best ground, growth per year, the light at which it
// only just holds its own, and the light its crown takes.
struct Habit { float height, rate, shade, opacity; };
constexpr std::array<Habit, kFoliageSpeciesCount> kHabit{{
    {16.5f, 0.085f, 0.34f, 0.46f},  // pine
    {16.0f, 0.070f, 0.34f, 0.54f},  // broadleaf
    {15.0f, 0.080f, 0.34f, 0.46f},  // snow pine
    {},
    {23.5f, 0.058f, 0.24f, 0.58f},  // cedar
    {7.3f, 0.058f, 0.09f, 0.34f},   // maple
    {2.1f, 0.050f, 0.03f, 0.25f},   // shrub
    {}, {}, {}}}; // the plants of the water are not simulated

float unit(std::uint32_t h) noexcept { return static_cast<float>(h >> 8) * (1.0f / 16777216.0f); }
float lerp(float a, float b, float t) noexcept { return a + (b - a) * t; }
float smooth(float a, float b, float x) noexcept {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
// Value noise, 0..1, on a global lattice.
float patches(double x, double z, double size, std::uint32_t seed) noexcept {
    const double fa = std::floor(x / size), fb = std::floor(z / size);
    const auto i = static_cast<std::int32_t>(fa), j = static_cast<std::int32_t>(fb);
    const float u = smooth(0, 1, static_cast<float>(x / size - fa)), v = smooth(0, 1, static_cast<float>(z / size - fb));
    return lerp(lerp(unit(hash_cell(seed, i, 0, j)), unit(hash_cell(seed, i + 1, 0, j)), u),
                lerp(unit(hash_cell(seed, i, 0, j + 1)), unit(hash_cell(seed, i + 1, 0, j + 1)), u), v);
}
// Share of full growth at this light: 0 at the compensation point, 1 in the open.
float vigour(float light, float shade) noexcept {
    const float l = std::max(light - shade, 0.0f);
    return l * (1.35f - shade) / (l + 0.35f) / (1.0f - shade);
}

// The sites with all that varies slowly folded in, so that a plant needs a single lookup.
enum Field : std::size_t { kCover, kClump, kSlope, kSoil, kMoisture, kSnow, kWind, kPine, kBroadleaf, kCedar, kMaple, kShrub, kFieldCount };
using Ground = std::array<float, kFieldCount>;

Ground prepare(const GrowthSite& s, std::uint32_t seed, double x, double z) noexcept {
    // Two scales, stretched so that each level of cover takes about its own share of the ground.
    const float clump = smooth(0.17f, 0.83f, 0.68f * patches(x, z, 27.0, seed + 7011u) + 0.32f * patches(x, z, 11.0, seed + 7012u));
    // Deep moist ground is cedar's and thin dry ground is left to pine; patches decide where several would do.
    const float deep = smooth(0.35f, 1.3f, s.soil), moist = smooth(0.30f, 0.75f, s.moisture), mesic = deep * smooth(0.12f, 0.45f, s.moisture);
    const auto patch = [&](std::uint32_t k) { return std::exp2(4.0f * (patches(x, z, 36.0, seed + 7021u + k) - 0.5f)); };
    return {s.cover, clump, s.slope, s.soil, s.moisture, s.snow, s.wind, s.wood[0] * (1.0f - 0.8f * mesic) * patch(0),
            s.wood[1] * (0.08f + 0.62f * mesic) * patch(1), s.wood[2] * (0.03f + 0.97f * deep * moist) * patch(2), s.wood[3], s.wood[4]};
}
// x and z are metres from the corner of the apron.
Ground ground_at(const std::vector<Ground>& nodes, float x, float z) noexcept {
    const float a = x * static_cast<float>(1.0 / kGrowthLattice), b = z * static_cast<float>(1.0 / kGrowthLattice);
    const auto i = std::min(static_cast<std::uint32_t>(a), kGrowthSide - 2), j = std::min(static_cast<std::uint32_t>(b), kGrowthSide - 2);
    const float u = a - static_cast<float>(i), v = b - static_cast<float>(j);
    const float w[4]{(1 - u) * (1 - v), u * (1 - v), (1 - u) * v, u * v};
    const Ground *p = &nodes[j * kGrowthSide + i], *q = p + kGrowthSide;
    Ground g;
    for (std::size_t k = 0; k < kFieldCount; ++k) g[k] = p[0][k] * w[0] + p[1][k] * w[1] + q[0][k] * w[2] + q[1][k] * w[3];
    return g;
}
// Seedlings that take, of those sown: thin dry ground loses many.
float established(const Ground& g) noexcept { return lerp(0.45f, 1.0f, smooth(0.05f, 0.40f, g[kMoisture]) * smooth(0.0f, 0.7f, g[kSoil])); }
// Does a plant of this rank (0..1, evenly spread) find a place here? Low cover leaves groves, not a thin veil:
// the clump noise decides, the rank only frays the edge.
bool rooted(const Ground& g, float rank, float fray, float share) noexcept {
    return lerp(g[kClump], rank, fray) < g[kCover] * smooth(1.1f, 0.65f, g[kSlope]) * share;
}

enum class Claim : std::uint8_t { None, Seed, Seedling };
struct Spot { double x, z; std::uint32_t hash; Claim claim; }; // world position

// One stratum's jittered global lattice over the simulated square.
struct Lattice {
    double spacing;
    std::int32_t i0, j0, columns, rows;
    std::vector<Spot> spots;

    Lattice(std::uint32_t seed, std::uint32_t stratum, double x0, double z0) : spacing{kSpacing[stratum]} {
        const auto cell = [&](double v) { return static_cast<std::int32_t>(std::floor(v / spacing)); };
        i0 = cell(x0); j0 = cell(z0);
        columns = cell(x0 + kExtent) - i0 + 1; rows = cell(z0 + kExtent) - j0 + 1;
        spots.reserve(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows));
        for (std::int32_t j = j0; j < j0 + rows; ++j) for (std::int32_t i = i0; i < i0 + columns; ++i) {
            const std::uint32_t h = hash_cell(seed + 7001u + stratum, i, 0, j);
            spots.push_back({(i + (h & 0xffffu) * (1.0 / 65536.0)) * spacing, (j + (h >> 16) * (1.0 / 65536.0)) * spacing, h, Claim::None});
        }
    }
    // Does another spot with this claim and at least this rank stand within the radius?
    [[nodiscard]] bool crowded(const Spot& s, double radius, Claim claim, std::uint32_t rank) const noexcept {
        const auto ci = static_cast<std::int32_t>(std::floor(s.x / spacing)) - i0, cj = static_cast<std::int32_t>(std::floor(s.z / spacing)) - j0;
        for (std::int32_t j = std::max(cj - 1, 0); j <= std::min(cj + 1, rows - 1); ++j) for (std::int32_t i = std::max(ci - 1, 0); i <= std::min(ci + 1, columns - 1); ++i) {
            const Spot& o = spots[static_cast<std::size_t>(j * columns + i)];
            const double dx = o.x - s.x, dz = o.z - s.z;
            if (o.claim >= claim && o.hash >= rank && dx * dx + dz * dz < radius * radius && &o != &s) return true;
        }
        return false;
    }
};

struct Tree {
    double x, z;                        // world
    float cx, cz;                       // root in light samples
    float height, limit, water, born;   // limit: what this ground lets it reach; water: supply for one crown
    float gain;                         // share of full growth in the last step
    float stress, endurance, lean_x, lean_z, wind;
    FoliageSpecies species;
    std::uint32_t hash;
};

// Light, canopy height and root demand on one grid. Crowns must be added from the tallest down.
struct Canopy {
    static constexpr std::size_t kCount = static_cast<std::size_t>(kGrid) * kGrid;
    std::vector<float> light, top, demand, drawn; // drawn is last step's demand
    struct Reading { float light, pull_x, pull_z, demand; };

    Canopy() : light(kCount), top(kCount), demand(kCount), drawn(kCount) {}
    void open() {
        demand.swap(drawn);
        std::fill(light.begin(), light.end(), 1.0f); std::fill(top.begin(), top.end(), 0.0f); std::fill(demand.begin(), demand.end(), 0.0f);
    }
    // Reads what the taller neighbours leave to this crown, then casts its own shade.
    Reading add(const Tree& t) noexcept {
        const SpeciesForm& form = kSpeciesForm[t.species];
        const float metres = form.crown_radius * t.height / form.height, r = std::max(metres / kCell, 0.6f);
        return r <= 1.5f ? add<4>(t, r, metres) : add<8>(t, r, metres);
    }

private:
    template<int kWide> Reading add(const Tree& t, float r, float metres) noexcept { // a crown touches 2 r + 1 samples per axis
        const float opacity = kHabit[t.species].opacity * std::min(1.0f, metres / kCell / r);
        const float cx = t.cx + t.lean_x * t.height * (0.7f / kCell), cz = t.cz + t.lean_z * t.height * (0.7f / kCell); // the crown hangs over
        const int i0 = std::clamp(static_cast<int>(std::ceil(cx - r - 0.5f)), 0, kGrid - kWide);
        const int j0 = std::clamp(static_cast<int>(std::ceil(cz - r - 0.5f)), 0, kGrid - 1), j1 = std::min(static_cast<int>(cz + r + 0.5f), kGrid - 1);
        const float edge = 0.5f / r;
        float area[kWide]{}, lit[kWide]{}, east[kWide]{}, south[kWide]{}, lean[kWide]{}, thirst[kWide]{};
        for (int j = j0; j <= j1; ++j) {
            const std::size_t row = static_cast<std::size_t>(j * kGrid + i0);
            float *l = &light[row], *h = &top[row], *d = &demand[row];
            const float *q = &drawn[row];
            const float dz = static_cast<float>(j) - cz, rest = r * r - dz * dz;
            for (int k = 0; k < kWide; ++k) {
                const float dx = static_cast<float>(i0 + k) - cx;
                const float w = std::min(std::max((rest - dx * dx) * edge + 0.5f, 0.0f), 1.0f);
                // A neighbour that is hardly taller shades from the side only.
                const float over = std::min(std::max((h[k] - t.height) * 0.4f, 0.6f), 1.0f);
                const float open = w * (1.0f - (1.0f - l[k]) * over);
                area[k] += w; lit[k] += open; east[k] += open * dx; south[k] += open * dz; lean[k] += w * dz; thirst[k] += w * q[k];
                l[k] *= 1.0f - w * opacity;
                h[k] = std::max(h[k], w * t.height);
                d[k] += w;
            }
        }
        float a = 0, li = 0, e = 0, s = 0, ox = 0, oz = 0, th = 0;
        for (int k = 0; k < kWide; ++k) {
            a += area[k]; li += lit[k]; e += east[k]; s += south[k]; oz += lean[k]; th += thirst[k];
            ox += area[k] * (static_cast<float>(i0 + k) - cx);
        }
        const float inv = 1.0f / std::max(a, 1e-3f), mean = li * inv;
        return {mean, (e - mean * ox) * inv / r, (s - mean * oz) * inv / r, th * inv};
    }
};

// Tallest first, by counting on 1/6 m classes; equal classes keep lattice order.
void order_by_height(const std::vector<Tree>& trees, std::vector<std::uint32_t>& order) {
    std::array<std::uint32_t, 193> start{};
    const auto rank = [](const Tree& t) { return static_cast<std::size_t>(191.0f - std::min(t.height * 6.0f, 191.0f)); };
    for (const Tree& t : trees) ++start[rank(t) + 1];
    for (std::size_t k = 1; k < start.size(); ++k) start[k] += start[k - 1];
    order.resize(trees.size());
    for (std::uint32_t n = 0; n < trees.size(); ++n) order[start[rank(trees[n])]++] = n;
}
} // namespace

float GrownTile::light_at(double x, double z) const noexcept {
    if (light.size() != static_cast<std::size_t>(kInside) * kInside) return 1.0f;
    const double a = std::clamp((x - x0) / kCell, 0.0, kInside - 1.0), b = std::clamp((z - z0) / kCell, 0.0, kInside - 1.0);
    const auto i = std::min(static_cast<std::size_t>(a), std::size_t{kInside - 2}), j = std::min(static_cast<std::size_t>(b), std::size_t{kInside - 2});
    const float u = static_cast<float>(a - static_cast<double>(i)), v = static_cast<float>(b - static_cast<double>(j));
    const float *p = &light[j * kInside + i], *q = p + kInside;
    return lerp(lerp(p[0], p[1], u), lerp(q[0], q[1], u), v);
}

GrownTile grow_tile(std::uint32_t seed, std::int32_t tx, std::int32_t tz, std::span<const GrowthSite> sites) {
    GrownTile out;
    out.x0 = tx * kGrowthTile; out.z0 = tz * kGrowthTile;
    if (sites.size() != std::size_t{kGrowthSide} * kGrowthSide) return out;
    out.light.assign(static_cast<std::size_t>(kInside) * kInside, 1.0f);
    if (std::none_of(sites.begin(), sites.end(), [](const GrowthSite& s) { return s.cover > 0.0f; })) return out;

    const double ax = out.x0 - kGrowthApron, az = out.z0 - kGrowthApron;
    const auto local = [&](const Spot& s) { return std::pair{static_cast<float>(s.x - ax), static_cast<float>(s.z - az)}; };
    const auto simulated = [](float x, float z) { return x >= 0.0f && x < kExtent && z >= 0.0f && z < kExtent; };
    const auto inside = [&](double x, double z) { return x >= out.x0 && x < out.x0 + kGrowthTile && z >= out.z0 && z < out.z0 + kGrowthTile; };
    std::vector<Ground> ground;
    ground.reserve(sites.size());
    for (std::uint32_t n = 0; n < sites.size(); ++n) ground.push_back(prepare(sites[n], seed, ax + (n % kGrowthSide) * kGrowthLattice, az + (n / kGrowthSide) * kGrowthLattice));

    // Seedlings of the two tree strata, in output order. Those too close to one of higher rank never come up.
    std::vector<Tree> trees;
    trees.reserve(1400);
    const auto seedling = [&](const Spot& s, const Ground& g, FoliageSpecies species) {
        const std::uint32_t a = mix(s.hash + 1u), b = mix(s.hash + 2u);
        const bool sub = species == kFoliageMaple, cedar = species == kFoliageCedar, pine = species == kFoliagePine || species == kFoliageSnowPine;
        const bool veteran = !sub && (a & 31u) == 0;
        // Pioneers come first; cedar follows once there is shelter.
        const float born = veteran ? 0.0f : 1.0f + unit(a) * (pine ? 13.0f : cedar ? 19.0f : 24.0f);
        const float soil = lerp(0.42f, 1.0f, smooth(0.0f, 1.6f, g[kSoil])), damp = smooth(0.05f, cedar ? 0.75f : 0.45f, g[kMoisture]);
        const float limit = kHabit[species].height * soil * lerp(pine ? 0.85f : 0.6f, 1.0f, damp) * (veteran ? 1.12f : 0.78f + 0.27f * unit(b)) * (1.0f - 0.5f * g[kWind]);
        const auto [x, z] = local(s);
        trees.push_back({s.x, s.z, x / kCell + kMargin, z / kCell + kMargin, 0.8f, limit, 0.2f + 2.4f * g[kMoisture] + 0.25f * g[kSoil], born, 1.0f,
                         0.0f, 0.75f + 0.5f * unit(mix(b)), 0.0f, 0.0f, g[kWind], species, mix(s.hash + 3u)});
    };
    Lattice upper{seed, 0, ax, az}, lower{seed, 1, ax, az};
    std::vector<Ground> at(upper.spots.size());
    for (std::size_t n = 0; n < at.size(); ++n) {
        Spot& s = upper.spots[n];
        const auto [x, z] = local(s);
        if (!simulated(x, z)) continue;
        const Ground& g = at[n] = ground_at(ground, x, z);
        if (std::max({g[kPine], g[kBroadleaf], g[kCedar]}) > 0.01f && rooted(g, unit(mix(s.hash + 4u)), 0.15f, 1.0f - kFallen) && unit(mix(s.hash + 8u)) < established(g)) s.claim = Claim::Seed;
    }
    for (std::size_t n = 0; n < at.size(); ++n) {
        Spot& s = upper.spots[n];
        if (s.claim == Claim::None || upper.crowded(s, kCanopyClearance, Claim::Seed, s.hash)) continue;
        const Ground& g = at[n];
        // Chance frays the borders between the patches and sets single strangers into them.
        const auto chance = [&](std::uint32_t k) { const float u = unit(mix(s.hash + k)); return 0.55f + 0.9f * u + 6.0f * smooth(0.93f, 1.0f, u); };
        const float pine = g[kPine] * chance(5), broadleaf = g[kBroadleaf] * chance(6), cedar = g[kCedar] * chance(7), best = std::max({pine, broadleaf, cedar});
        s.claim = Claim::Seedling;
        seedling(s, g, best == cedar ? kFoliageCedar : best == broadleaf ? kFoliageBroadleaf : g[kSnow] > 0.35f ? kFoliageSnowPine : kFoliagePine);
    }
    for (Spot& s : lower.spots) {
        const auto [x, z] = local(s);
        if (!simulated(x, z)) continue;
        const Ground g = ground_at(ground, x, z);
        if (rooted(g, unit(mix(s.hash + 4u)), 0.2f, 1.0f - kOpen) && unit(mix(s.hash + 5u)) < 0.88f * std::min(2.0f * g[kMaple], 1.0f) * established(g)) s.claim = Claim::Seed;
    }
    for (const Spot& s : lower.spots) {
        if (s.claim == Claim::None || lower.crowded(s, kTrunkClearance, Claim::Seed, s.hash) || upper.crowded(s, kTrunkClearance, Claim::Seedling, 0)) continue;
        const auto [x, z] = local(s);
        seedling(s, ground_at(ground, x, z), kFoliageMaple);
    }

    Canopy field;
    std::vector<float> received(Canopy::kCount); // mean light under the trees over the years
    std::vector<std::uint32_t> order;
    for (int step = 0; step < kSteps; ++step) {
        const float now = static_cast<float>(step + 1) * kStep;
        field.open();
        order_by_height(trees, order);
        for (const std::uint32_t n : order) {
            Tree& t = trees[n];
            const float years = std::min(now - t.born, kStep);
            if (years <= 0.0f || t.stress >= t.endurance) continue;
            const Habit& habit = kHabit[t.species];
            const auto seen = field.add(t);
            const float water = std::min(1.0f, t.water / std::max(seen.demand, 1.0f));
            t.gain = vigour(seen.light, habit.shade) * water;
            t.height += years * habit.rate * t.gain * std::max(t.limit - t.height, 0.0f);
            t.stress = std::max(t.stress + years * 0.32f * (0.50f - t.gain), 0.0f);
            const float turn = years * 0.08f;
            t.lean_x += turn * seen.pull_x; t.lean_z += turn * seen.pull_z;
            const float bent = std::max(std::hypot(t.lean_x, t.lean_z) / kLeanToLight, 1.0f);
            t.lean_x /= bent; t.lean_z /= bent;
        }
        for (std::size_t n = 0; n < Canopy::kCount; ++n) received[n] += field.light[n] * (1.0f / kSteps);
    }

    // The stand as it is in the last year: its trees, and the light that they leave.
    field.open();
    order_by_height(trees, order);
    for (const std::uint32_t n : order) if (trees[n].stress < trees[n].endurance) field.add(trees[n]);
    out.plants.reserve(trees.size() * 4);
    for (const Tree& t : trees) {
        if (t.stress >= t.endurance || !inside(t.x, t.z)) continue;
        const float wind = kLeanToWind * t.wind * (0.6f + 0.4f * unit(mix(t.hash)));
        const float lx = t.lean_x, lz = t.lean_z - wind, k = std::min(1.0f, kMaxLean / std::max(std::hypot(lx, lz), kMaxLean));
        out.plants.push_back({t.x, t.z, t.species, t.height, {1.0f - t.born / kYears, std::clamp(t.stress + 0.6f * (1.0f - t.gain) + 0.35f * t.wind, 0.0f, 1.0f), lx * k, lz * k}, t.hash});
    }

    // Diffuse light reaches in below the crowns.
    std::vector<float> soft = field.light;
    for (int j = 1; j < kGrid - 1; ++j) for (int i = 1; i < kGrid - 1; ++i) {
        const float* l = &field.light[static_cast<std::size_t>(j * kGrid + i)];
        soft[static_cast<std::size_t>(j * kGrid + i)] = 0.25f * l[0] + 0.125f * (l[-1] + l[1] + l[-kGrid] + l[kGrid]) + 0.0625f * (l[-kGrid - 1] + l[-kGrid + 1] + l[kGrid - 1] + l[kGrid + 1]);
    }
    struct Corner { std::size_t n; float u, v; };
    const auto corner = [](float x, float z) {
        const float a = x / kCell + kMargin, b = z / kCell + kMargin;
        const int i = static_cast<int>(a), j = static_cast<int>(b);
        return Corner{static_cast<std::size_t>(j * kGrid + i), a - static_cast<float>(i), b - static_cast<float>(j)};
    };
    const auto read = [](const std::vector<float>& grid, const Corner& c) {
        const float *p = &grid[c.n], *q = p + kGrid;
        return lerp(lerp(p[0], p[1], c.u), lerp(q[0], q[1], c.u), c.v);
    };
    std::vector<float> floor_light = soft;
    const Lattice shrubs{seed, 2, ax, az}, ferns{seed, 3, ax, az};
    for (const Spot& s : shrubs.spots) {
        const auto [x, z] = local(s);
        if (!simulated(x, z)) continue;
        const Ground g = ground_at(ground, x, z);
        if (!rooted(g, unit(mix(s.hash + 4u)), 0.45f, 1.0f) || unit(mix(s.hash + 5u)) >= 0.68f * std::min(2.0f * g[kShrub], 1.0f) * established(g)) continue;
        const Habit& habit = kHabit[kFoliageShrub];
        const Corner c = corner(x, z);
        const std::uint32_t a = mix(s.hash + 1u), b = mix(s.hash + 2u);
        const float born = 1.0f + 24.0f * unit(a), water = std::min(1.0f, 0.4f + 1.5f * g[kMoisture]);
        const float now = vigour(read(soft, c), habit.shade) * water, past = vigour(read(received, c), habit.shade) * water;
        if (now < 0.08f + 0.40f * unit(b)) continue;
        const float limit = habit.height * (0.45f + 0.55f * unit(mix(b))) * (1.0f - 0.4f * g[kWind]) * lerp(0.6f, 1.0f, smooth(0.0f, 0.8f, g[kSoil]));
        const float height = 0.35f + (limit - 0.35f) * (1.0f - std::exp(-habit.rate * (kYears - born) * (now + past)));
        const float r = kSpeciesForm[kFoliageShrub].crown_radius * height / kSpeciesForm[kFoliageShrub].height;
        const float shade = habit.opacity * 3.14f * r * r / (kCell * kCell);
        float *p = &floor_light[c.n], *q = p + kGrid;
        p[0] *= 1 - shade * (1 - c.u) * (1 - c.v); p[1] *= 1 - shade * c.u * (1 - c.v); q[0] *= 1 - shade * (1 - c.u) * c.v; q[1] *= 1 - shade * c.u * c.v;
        if (inside(s.x, s.z)) out.plants.push_back({s.x, s.z, kFoliageShrub, height, {1.0f - born / kYears, std::clamp(1.0f - 1.6f * now, 0.0f, 1.0f), 0.0f, -0.5f * kLeanToWind * g[kWind]}, mix(s.hash + 3u)});
    }
    for (const Spot& s : ferns.spots) {
        if (!inside(s.x, s.z)) continue;
        const auto [x, z] = local(s);
        const Ground g = ground_at(ground, x, z);
        const std::uint32_t a = mix(s.hash + 1u);
        if (!rooted(g, unit(mix(s.hash + 4u)), 0.5f, 1.0f)) continue;
        // Sword fern wants damp ground and shade, and spreads in colonies.
        const float light = read(floor_light, corner(x, z));
        const float likes = 0.64f * smooth(0.08f, 0.75f, g[kMoisture]) * smooth(0.95f, 0.30f, light) * smooth(0.0f, 0.10f, light) * smooth(0.05f, 0.4f, g[kSoil]);
        if (lerp(patches(s.x, s.z, 7.0, seed + 7031u), unit(a), 0.45f) >= likes) continue;
        const float height = lerp(0.40f, 1.10f, likes) * (0.75f + 0.4f * unit(mix(a)));
        out.plants.push_back({s.x, s.z, kFoliageFern, height, {0.2f + 0.8f * unit(mix(a + 1u)), 1.0f - likes, 0.0f, 0.0f}, mix(s.hash + 3u)});
    }
    for (std::size_t j = 0; j < static_cast<std::size_t>(kInside); ++j)
        std::copy_n(&floor_light[(j + kRim) * kGrid + kRim], kInside, &out.light[j * kInside]);
    return out;
}
} // namespace sage2::world
