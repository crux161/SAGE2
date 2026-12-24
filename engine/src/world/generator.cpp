// SPDX-License-Identifier: Apache-2.0
#include "generator.hpp"
#include "prop_blob.hpp"
#include <cstring>
#include <limits>

namespace sage2::world {
namespace {
using math::Vec3;
constexpr double kPiD = 3.14159265358979323846;

double unit(std::uint32_t h) noexcept { return static_cast<double>(h) * (1.0 / 4294967296.0); }
double smooth(double a, double b, double x) noexcept {
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}
double lerp(double a, double b, double t) noexcept { return a + (b - a) * t; }
// How freely plants grow beside paving: not at all between slabs, untouched beyond the gravel.
double verge(double paved) noexcept { return smooth(0.62, 0.15, paved); }
double fade(double t) noexcept { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }

// Gradient noise, roughly [-1, 1]. Lattice cells are integers, fractions double.
double noise2(double x, double z, std::uint32_t seed) noexcept {
    const double fx = std::floor(x), fz = std::floor(z);
    const auto ix = static_cast<std::int32_t>(fx), iz = static_cast<std::int32_t>(fz);
    const double tx = x - fx, tz = z - fz;
    auto g = [&](std::int32_t ox, std::int32_t oz) {
        const std::uint32_t h = hash_cell(seed, ix + ox, 0, iz + oz) & 7u;
        const double a = tx - ox, b = tz - oz;
        constexpr double d = 0.70710678;
        switch (h) {
        case 0: return a; case 1: return -a; case 2: return b; case 3: return -b;
        case 4: return (a + b) * d; case 5: return (a - b) * d; case 6: return (b - a) * d; default: return (-a - b) * d;
        }
    };
    const double u = fade(tx), v = fade(tz);
    return 1.5 * lerp(lerp(g(0, 0), g(1, 0), u), lerp(g(0, 1), g(1, 1), u), v);
}
double noise3(double x, double y, double z, std::uint32_t seed) noexcept {
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const auto ix = static_cast<std::int32_t>(fx), iy = static_cast<std::int32_t>(fy), iz = static_cast<std::int32_t>(fz);
    const double u = fade(x - fx), v = fade(y - fy), w = fade(z - fz);
    auto h = [&](int a, int b, int c) { return unit(hash_cell(seed, ix + a, iy + b, iz + c)) * 2.0 - 1.0; };
    return lerp(lerp(lerp(h(0,0,0), h(1,0,0), u), lerp(h(0,1,0), h(1,1,0), u), v),
                lerp(lerp(h(0,0,1), h(1,0,1), u), lerp(h(0,1,1), h(1,1,1), u), v), w);
}
double fbm(double x, double z, int octaves, std::uint32_t seed) noexcept {
    double sum = 0, amp = 0.5;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * noise2(x, z, seed + static_cast<std::uint32_t>(i) * 101u);
        const double nx = 1.6 * x + 1.2 * z; // rotate octaves, lacunarity 2
        z = -1.2 * x + 1.6 * z; x = nx; amp *= 0.5;
    }
    return sum;
}
double ridged(double x, double z, int octaves, std::uint32_t seed) noexcept {
    double sum = 0, amp = 0.55, prev = 1;
    for (int i = 0; i < octaves; ++i) {
        double r = 1.0 - std::abs(noise2(x, z, seed + static_cast<std::uint32_t>(i) * 131u));
        r *= r;
        sum += r * amp * prev; prev = std::min(1.0, r * 1.4);
        const double nx = 1.6 * x + 1.2 * z;
        z = -1.2 * x + 1.6 * z; x = nx; amp *= 0.5;
    }
    return sum;
}
double route_z(double x) noexcept { return 90.0 * std::sin(x * 0.00115) + 55.0 * std::sin(x * 0.0031 + 1.3); }
constexpr double kBiomeEdges[4] = {1800.0, 4200.0, 6800.0, 8800.0};
constexpr double kCityX = 7750.0, kCityZ = -170.0;
constexpr double kTowerReach = 24.0; // from the middle of a tower to the corner of its lowest visible stones
bool near_city(const NodeDesc& node) noexcept {
    const double size = level_size(node.key.level);
    return std::hypot(std::clamp(kCityX, node.origin.x, node.origin.x + size) - kCityX, std::clamp(kCityZ, node.origin.z, node.origin.z + size) - kCityZ) < 700.0;
}
float quantize(double v, double q) noexcept { return static_cast<float>(std::round(v * q) / q); }
} // namespace

Generator::Generator(std::uint64_t seed, std::shared_ptr<const TerrainMaps> maps) : seed_{seed}, s_{mix(static_cast<std::uint32_t>(seed ^ (seed >> 32)) + 0x5a6e2u)}, maps_{std::move(maps)} {
    // Road profile: heavily low-passed natural ground, so the terrain conforms to
    // the road on slopes and the road becomes a bridge across gaps.
    std::vector<Vec3> anchors;
    std::vector<double> profile;
    constexpr double step = 160.0;
    for (double x = -800.0; x <= 11200.0; x += step) {
        double sum = 0, weight = 0;
        for (int k = -6; k <= 6; ++k) {
            const double px = x + k * 45.0, w = 7.0 - std::abs(k);
            sum += w * std::max(ground(px, route_z(px)), 4.0);
            weight += w;
        }
        profile.push_back(std::max(sum / weight, 12.0));
    }
    for (std::size_t i = 0; i < profile.size(); ++i) {
        const double x = -800.0 + static_cast<double>(i) * step;
        anchors.push_back({static_cast<float>(x), static_cast<float>(profile[i]), static_cast<float>(route_z(x))});
    }
    route_ = geom::bake_spline_uniform(geom::BezierSpline::from_anchors_auto(anchors, false, 0.33f), 4.0f);
    route_bridge_.reserve(route_.points.size());
    for (const auto& p : route_.points) {
        const double h = ground(p.x, p.z);
        route_bridge_.push_back(static_cast<float>(smooth(5.0, 9.0, p.y - h)));
    }

    // Volumes: sea arches and overhangs on the coast, then the floating islands.
    auto add = [&](double x, double z, double y, double r, double t, std::uint32_t kind) {
        islands_.push_back({{x, y, z}, r, t, mix(s_ + static_cast<std::uint32_t>(islands_.size()) * 7919u), kind});
    };
    add(520, 250, 14, 52, 44, 1); add(980, 300, 12, 64, 50, 1); add(1420, 230, 16, 46, 40, 1);
    add(760, 95, 34, 40, 26, 2); add(9050, -210, 95, 60, 40, 2);
    for (std::uint32_t i = 0; i < 13; ++i) {
        const double x = 8960.0 + 1500.0 * (i + 0.5) / 13.0 + 60.0 * (unit(hash_cell(s_, static_cast<std::int32_t>(i), 1, 0)) - 0.5);
        const double side = (i % 3 == 0) ? 0.35 : (i % 3 == 1 ? -1.0 : 1.0);
        const double z = route_z(x) + side * (170.0 + 230.0 * unit(hash_cell(s_, static_cast<std::int32_t>(i), 2, 0)));
        const double y = 330.0 + 260.0 * unit(hash_cell(s_, static_cast<std::int32_t>(i), 3, 0));
        const double r = 62.0 + 95.0 * unit(hash_cell(s_, static_cast<std::int32_t>(i), 4, 0));
        add(x, z, y, r, r * 1.15, 0);
    }
    place_road_features();
}

// Offset from the route in the ground plane: the baked frame's normal points right, its binormal up.
WorldPos Generator::beside(std::size_t i, double offset) const noexcept {
    const Vec3 a = route_.points[i], r = route_.normals[i];
    const double k = offset / std::max(std::hypot(r.x, r.z), 1e-6f);
    return {a.x + r.x * k, a.y, a.z + r.z * k};
}

// Wayside structures. Overrides are left out on purpose: raising the ground moves a shrine up, not along the road.
void Generator::place_road_features() {
    static const OverrideSet none;
    const std::size_t n = route_.points.size();
    const auto on_grade = [&](std::size_t i, std::size_t reach) {
        for (std::size_t k = i - std::min(i, reach); k <= std::min(i + reach, n - 1); ++k) if (route_bridge_[k] > 0.02f) return false;
        return true;
    };
    const auto level_at = [&](std::size_t i, double offset, double tolerance) { // the ground there, level with the road
        const auto p = beside(i, offset);
        return std::abs(height(p.x, p.z, none) - p.y) < tolerance;
    };
    const auto biome = [&](std::size_t i) { return biome_weights(route_.points[i].x, route_.points[i].z); };
    const auto in_city = [&](std::size_t i) { return biome(i)[SAGE2_BIOME_CITY] > 0.75f && std::abs(route_.points[i].x - kCityX) < 760.0; };
    const auto free = [&](std::size_t i, double metres) {
        const auto& p = route_.points[i];
        return std::none_of(features_.begin(), features_.end(), [&](const auto& f) { return std::hypot(route_.points[f.point].x - p.x, route_.points[f.point].z - p.z) < metres; });
    };
    const auto add = [&](RoadFeature::Kind kind, std::size_t i, double side, double offset, double clear) {
        const auto p = beside(i, offset);
        features_.push_back({kind, static_cast<std::uint32_t>(i), side, p.x, p.z, clear});
    };
    // Checkpoints first, they matter most: both ways into the city, one end of the longest bridge, the high pass.
    const auto checkpoint = [&](std::size_t from, std::size_t to, double apart) { // the first fitting place in that direction
        const std::ptrdiff_t step = from < to ? 1 : -1;
        for (auto i = static_cast<std::ptrdiff_t>(from); i != static_cast<std::ptrdiff_t>(to); i += step) {
            const auto k = static_cast<std::size_t>(i);
            if (on_grade(k, 3) && level_at(k, 8.2, 0.7) && level_at(k, -8.2, 0.7) && std::abs(route_.tangents[k].y) < 0.10f) {
                if (free(k, apart)) add(RoadFeature::Checkpoint, k, 1.0, 0.0, 13.0);
                return;
            }
        }
    };
    std::size_t west = n, east = 0, high = 0, longest = 0, bridge_first = 0;
    float top = -1e9f;
    for (std::size_t i = 0; i < n; ++i) {
        if (in_city(i)) { west = std::min(west, i); east = i; }
        if (biome(i)[SAGE2_BIOME_MOUNTAIN] > 0.8f && route_.points[i].y > top) { top = route_.points[i].y; high = i; }
    }
    for (std::size_t i = 0; i < n;) {
        if (route_bridge_[i] <= 0.02f) { ++i; continue; }
        const std::size_t first = i;
        while (i < n && route_bridge_[i] > 0.02f) ++i;
        // Lamps light both ends of every bridge worth the name.
        if (i - first >= 8) {
            if (first > 1) add(RoadFeature::Bridgehead, first - 2, 1.0, 0.0, 0.0);
            if (i + 1 < n) add(RoadFeature::Bridgehead, i + 1, 1.0, 0.0, 0.0);
        }
        const auto wild = biome(first);
        if (i - first > longest && wild[SAGE2_BIOME_CITY] < 0.05f) { longest = i - first; bridge_first = first; }
    }
    const auto lamps = std::move(features_);
    features_.clear();
    if (west < n) { checkpoint(west, 0, 300.0); checkpoint(east, n - 1, 300.0); }
    if (longest) checkpoint(bridge_first - std::min<std::size_t>(bridge_first, 8), 0, 300.0);
    checkpoint(high, n - 1, 700.0);
    // A pair of mounds about every kilometre, a shrine about every half: each looks for a good place nearby.
    const auto spread = [&](std::size_t first, std::size_t spacing, auto&& fits) {
        for (std::size_t at = first; at < n; at += spacing)
            for (std::size_t k = at; k < std::min(at + spacing / 2, n); ++k)
                if (!in_city(k) && route_.points[k].y > 3.0f && on_grade(k, 4) && free(k, 60.0) && fits(k)) break;
    };
    spread(120, 250, [&](std::size_t k) {
        for (double s : {-1.0, 1.0}) for (double o : {8.6, 12.6, 16.6}) if (!level_at(k, o * s, 1.3)) return false;
        for (double s : {-1.0, 1.0}) add(RoadFeature::Milestone, k, s, 12.6 * s, 9.0);
        return true;
    });
    spread(44, 120, [&](std::size_t k) {
        const double s = hash_cell(s_ + 951u, static_cast<std::int32_t>(k), 0, 0) & 1u ? 1.0 : -1.0;
        for (double side : {s, -s}) {
            if (!level_at(k, 8.5 * side, 0.9) || !level_at(k, 12.0 * side, 1.4) || !level_at(k, 17.0 * side, 1.8)) continue;
            add(RoadFeature::Shrine, k, side, 13.0 * side, 8.0);
            return true;
        }
        return false;
    });
    features_.insert(features_.end(), lamps.begin(), lamps.end());
    std::sort(features_.begin(), features_.end(), [](const auto& a, const auto& b) { return a.x != b.x ? a.x < b.x : a.z < b.z; });
}

bool Generator::kept_clear(double x, double z) const noexcept {
    constexpr double reach = 13.0; // the largest clear_m
    for (auto f = std::lower_bound(features_.begin(), features_.end(), x - reach, [](const auto& a, double v) { return a.x < v; }); f != features_.end() && f->x < x + reach; ++f)
        if (std::hypot(f->x - x, f->z - z) < f->clear_m) return true;
    return false;
}

std::array<float, kBiomes> Generator::biome_weights(double x, double z) const noexcept {
    const double w = x + 170.0 * noise2(x / 610.0, z / 610.0, s_ + 11u) + 60.0 * noise2(x / 170.0, z / 170.0, s_ + 12u);
    std::array<float, kBiomes> out{};
    double left = 1.0;
    for (std::uint32_t b = 0; b < 4; ++b) {
        constexpr double half_width[4] = {280.0, 520.0, 320.0, 240.0};
        const double half = half_width[b];
        const double t = smooth(kBiomeEdges[b] - half, kBiomeEdges[b] + half, w);
        out[b] = static_cast<float>(left * (1.0 - t));
        left *= t;
    }
    out[4] = static_cast<float>(left);
    return out;
}

// The city hill: whole tiers below a point, and how far it is towards the next one.
Generator::Terrace Generator::terrace(double x, double z) const noexcept {
    const double r = std::hypot(x - kCityX, (z - kCityZ) * 1.25);
    const double level = 205.0 * smooth(860.0, 60.0, r + 60.0 * noise2(x / 190.0, z / 190.0, s_ + 51u)) / 17.0, base = std::floor(level);
    return {base, level - base};
}

// Nothing finer than about 30 m: the erosion works on an 8 m grid, and smaller bumps would bury its gullies.
double Generator::natural_height(double x, double z, const std::array<float, kBiomes>& w) const noexcept {
    double h = 0;
    if (w[0] > 0) {
        const double shore = 118.0 + 85.0 * noise2(x / 420.0, 3.1, s_ + 21u) + 34.0 * noise2(x / 95.0, z / 160.0, s_ + 22u);
        const double d = shore - z + 11.0 * noise2(x / 23.0, z / 23.0, s_ + 23u); // + is inland
        const double cliffs = smooth(-0.15, 0.2, noise2(x / 520.0, 9.7, s_ + 24u) + 0.12);
        const double cliff = 27.0 * smooth(-6.0, 9.0, d) * cliffs;
        const double beach = lerp(-7.0, 7.0, smooth(-90.0, 70.0, d));
        const double inland = 16.0 * smooth(20.0, 420.0, d) + 9.0 * fbm(x / 210.0, z / 210.0, 5, s_ + 25u) * smooth(5.0, 140.0, d);
        const double sea = -34.0 * smooth(20.0, 420.0, -d);
        const double stacks = 46.0 * std::max(0.0, ridged(x / 88.0, z / 88.0, 3, s_ + 26u) - 0.68) * 3.0 * smooth(160.0, 40.0, std::abs(-d - 85.0));
        h += w[0] * (beach + cliff + inland + sea + stacks);
    }
    if (w[1] > 0) {
        double f = 46.0 + 62.0 * fbm(x / 540.0, z / 540.0, 5, s_ + 31u) + 9.0 * fbm(x / 60.0, z / 60.0, 2, s_ + 32u);
        const double river = std::abs(x - 3050.0 - 210.0 * std::sin(z / 460.0) - 60.0 * noise2(z / 210.0, 1.7, s_ + 33u));
        f = lerp(f, 13.0, smooth(120.0, 24.0, river)); // carved riverbed crossed by a bridge
        h += w[1] * f;
    }
    if (w[2] > 0) {
        const double pass = smooth(40.0, 620.0, std::abs(z - route_z(x)));
        const double range = 190.0 + 820.0 * ridged(x / 1250.0, z / 1250.0, 6, s_ + 41u) * lerp(0.36, 1.0, pass);
        h += w[2] * (range + 26.0 * fbm(x / 95.0, z / 95.0, 2, s_ + 42u));
    }
    if (w[3] > 0) {
        const double r = std::hypot(x - kCityX, (z - kCityZ) * 1.25);
        const Terrace tier = terrace(x, z);
        const double terraced = 17.0 * (tier.base + smooth(0.80, 1.0, tier.step)); // retaining walls between flat tiers
        const double ravine = 74.0 * smooth(46.0, 16.0, std::abs(z - kCityZ - 205.0 - 40.0 * std::sin(x / 230.0))) * smooth(900.0, 600.0, r);
        h += w[3] * (118.0 + terraced - ravine + (64.0 * fbm(x / 700.0, z / 700.0, 5, s_ + 52u) + 90.0 * std::max(0.0, ridged(x / 900.0, z / 900.0, 5, s_ + 53u) - 0.42)) * smooth(500.0, 1300.0, r));
    }
    if (w[4] > 0) {
        const double rim = smooth(140.0, 900.0, std::abs(z - route_z(x)));
        h += w[4] * (24.0 + 210.0 * rim * ridged(x / 700.0, z / 700.0, 6, s_ + 61u) + 14.0 * fbm(x / 130.0, z / 130.0, 3, s_ + 62u));
    }
    // The bay closes gradually past the coast instead of stopping at the biome edge.
    if (x > 900.0 && x < 4200.0) {
        const double shore = 150.0 + 60.0 * noise2(x / 420.0, 3.1, s_ + 21u) + 0.00032 * std::pow(std::max(x - 1250.0, 0.0), 2.0) + 40.0 * noise2(x / 130.0, z / 130.0, s_ + 27u)
                           + 1700.0 * smooth(3300.0, 4200.0, x); // and leaves the map before the mountains
        const double out = smooth(0.0, 260.0, z - shore) * (1.0 - w[0]);
        if (out > 0) h = lerp(h, std::min(h, -30.0), out);
    }
    return h;
}

double Generator::landform(double x, double z) const noexcept { return natural_height(x, z, biome_weights(x, z)); }
double Generator::ground(double x, double z) const noexcept { return landform(x, z) + (maps_ ? maps_->height_at(x, z) : 0.0); }

// Where erosion may work and where plants could live, before anything has been carved.
ErosionInput Generator::erosion_input(core::JobSystem* jobs) const {
    ErosionInput in;
    in.height.resize(kMapCells); in.strength.resize(kMapCells); in.fertility.resize(kMapCells);
    struct Job { const Generator& g; ErosionInput& in; } job{*this, in};
    const auto rows = [](std::uint32_t begin, std::uint32_t end, std::uint32_t, void* user) noexcept {
        auto& [g, in] = *static_cast<Job*>(user);
        for (std::uint32_t j = begin; j < end; ++j) for (std::uint32_t i = 0; i < kMapWidth; ++i) {
            const double x = kMapMinX + i * kMapCell, z = kMapMinZ + j * kMapCell;
            const auto w = g.biome_weights(x, z);
            const double h = g.natural_height(x, z, w), city = std::hypot(x - kCityX, z - kCityZ);
            // The city's terraces and the rock that arches and overhangs grow from are built, not weathered.
            double strength = 0.40 * w[0] + 0.85 * w[1] + w[2] + 0.70 * w[3] * smooth(900.0, 1300.0, city) + 0.80 * w[4];
            for (const auto& is : g.islands_) if (is.kind != 0) strength *= smooth(is.radius * 1.3, is.radius * 2.2, std::hypot(x - is.center.x, z - is.center.z));
            const std::size_t k = std::size_t{j} * kMapWidth + i;
            in.height[k] = static_cast<float>(h);
            in.strength[k] = static_cast<float>(strength * smooth(-2.0, 6.0, h));
            in.fertility[k] = static_cast<float>(g.fertility(w, h));
        }
    };
    if (!jobs || jobs->parallel_for(kMapDepth, 8, rows, &job) != SAGE2_OK) rows(0, kMapDepth, 0, &job);
    return in;
}
Generator make_generator(std::uint64_t seed, core::JobSystem* jobs) {
    return Generator{seed, std::make_shared<const TerrainMaps>(erode(Generator{seed}.erosion_input(jobs), jobs))};
}
double Generator::fertility(const std::array<float, kBiomes>& w, double h) const noexcept {
    return (0.35 * w[0] + 1.0 * w[1] + 0.60 * w[2] * smooth(470.0, 290.0, h) + 0.30 * w[3] + 0.45 * w[4]) * smooth(1.5, 4.0, h);
}

Generator::RoadHit Generator::road(double x, double z) const noexcept {
    RoadHit hit{};
    if (route_.points.empty()) return hit;
    const double t = (x - route_.points.front().x) / (route_.points.back().x - route_.points.front().x);
    if (t < -0.01 || t > 1.01 || std::abs(z - route_z(x)) > 160.0) return hit;
    // The route is monotone in x, so a short descent from the linear guess is exact.
    auto i = static_cast<std::ptrdiff_t>(std::clamp(t, 0.0, 1.0) * static_cast<double>(route_.points.size() - 1));
    const auto n = static_cast<std::ptrdiff_t>(route_.points.size());
    auto d2 = [&](std::ptrdiff_t k) { const auto& p = route_.points[static_cast<std::size_t>(k)]; const double a = p.x - x, b = p.z - z; return a * a + b * b; };
    for (std::ptrdiff_t stride = 64; stride; stride /= 2)
        for (;;) {
            if (i + stride < n && d2(i + stride) < d2(i)) i += stride;
            else if (i - stride >= 0 && d2(i - stride) < d2(i)) i -= stride;
            else break;
        }
    hit.distance = 1e18;
    for (std::ptrdiff_t k = std::max<std::ptrdiff_t>(i - 1, 0); k < std::min(i + 1, n - 1); ++k) {
        const auto& a = route_.points[static_cast<std::size_t>(k)];
        const auto& b = route_.points[static_cast<std::size_t>(k + 1)];
        const double ex = double{b.x} - a.x, ez = double{b.z} - a.z;
        const double u = std::clamp(((x - a.x) * ex + (z - a.z) * ez) / std::max(ex * ex + ez * ez, 1e-9), 0.0, 1.0);
        const double d = std::hypot(a.x + ex * u - x, a.z + ez * u - z);
        if (d < hit.distance) {
            hit.distance = d;
            hit.height = lerp(a.y, b.y, u);
            hit.bridge = lerp(route_bridge_[static_cast<std::size_t>(k)], route_bridge_[static_cast<std::size_t>(k + 1)], u);
        }
    }
    return hit;
}

WorldPos Generator::route_point(double x) const noexcept {
    const double z = route_z(x);
    const auto hit = road(x, z);
    return {x, hit.distance < 1e6 ? hit.height : ground(x, z), z};
}

SurfacePoint Generator::sample(double x, double z, const OverrideSet& overrides) const {
    SurfacePoint out;
    out.biome = biome_weights(x, z);
    for (const auto& o : overrides) {
        if (o.desc.kind != SAGE2_WORLD_OVERRIDE_PAINT_BIOME) continue;
        const double d = std::hypot(x - o.desc.center.x, z - o.desc.center.z);
        const auto t = static_cast<float>(o.desc.strength * smooth(o.desc.radius_m, o.desc.radius_m * 0.6, d));
        for (std::uint32_t b = 0; b < kBiomes; ++b) out.biome[b] = out.biome[b] * (1 - t) + (b == o.desc.biome ? t : 0.0f);
    }
    // Painting changes dressing (splat, foliage, sky), never the landform underneath.
    double h = ground(x, z);
    const RoadHit r = road(x, z);
    out.road_distance = static_cast<float>(std::min(r.distance, 1e6));
    if (r.distance < 60.0) {
        const double conform = smooth(26.0, 6.5, r.distance) * (1.0 - r.bridge);
        h = lerp(h, r.height, conform);
    }
    for (const auto& o : overrides) {
        if (o.desc.kind > SAGE2_WORLD_OVERRIDE_FLATTEN) continue;
        const double d = std::hypot(x - o.desc.center.x, z - o.desc.center.z);
        if (d >= o.desc.radius_m) continue;
        const double t = smooth(o.desc.radius_m, o.desc.kind == SAGE2_WORLD_OVERRIDE_FLATTEN ? o.desc.radius_m * 0.65 : 0.0, d);
        h = o.desc.kind == SAGE2_WORLD_OVERRIDE_RAISE ? h + o.desc.strength * t : lerp(h, o.desc.strength, t);
    }
    out.height = h;

    const auto& b = out.biome;
    const double n = fbm(x / 47.0, z / 47.0, 3, s_ + 71u), broad = noise2(x / 260.0, z / 260.0, s_ + 72u);
    // The maps say where water runs, where soil lies and what slid down there.
    const double flow = maps_ ? maps_->flow_at(x, z) : 0.0, soil = maps_ ? maps_->soil_at(x, z) : 1.0; const double curvature = maps_ ? maps_->curvature_at(x, z) : 0.0;
    // Scree: stones that came down and stayed at the foot of a wall, in hollows too dry to wash them on. Little can root in it.
    const double scree = maps_ ? smooth(0.12, 0.50, soil + 0.10 * n) * smooth(0.004, 0.022, curvature + 0.004 * n) * smooth(8.5, 6.0, flow) * (0.5 * b[0] + 0.25 * b[1] + b[2] + 0.3 * b[4]) : 0.0;
    const double moisture = ground_moisture(flow, curvature), cover = stand_cover(fertility(b, h), soil, moisture) * (1.0 - 0.75 * scree);
    out.soil = static_cast<float>(soil); out.moisture = static_cast<float>(moisture); out.cover = static_cast<float>(cover);
    auto& s = out.splat;
    const double sand = b[0] * smooth(7.5, 2.0, h + 3.0 * n);
    const double snow_line = 330.0 + 70.0 * n + 45.0 * broad;
    const double snow = b[2] * smooth(snow_line - 60.0, snow_line + 70.0, h) * (1.0 - 0.7 * scree * smooth(snow_line + 220.0, snow_line, h)); // melts first between dark stones
    const double bare = smooth(0.42, 0.08, soil + 0.12 * n) * (1.0 - sand);
    const double shade = smooth(0.22, 0.62, cover + 0.12 * n);
    s[kSand] = static_cast<float>(sand);
    s[kSnow] = static_cast<float>(snow);
    s[kForestFloor] = static_cast<float>(shade * (1.0 - snow));
    s[kRock] = static_cast<float>(std::clamp((1.0 - snow) * bare * (0.7 * b[0] + 0.8 * b[1] + b[2] + 0.3 * b[3] + 0.8 * b[4]), 0.0, 1.0));
    s[kDirt] = static_cast<float>(std::clamp(0.35 * smooth(0.05, 0.35, noise2(x / 21.0, z / 21.0, s_ + 73u)) + b[3] * 0.25, 0.0, 1.0));
    const double city_core = b[3] * smooth(620.0, 420.0, std::hypot(x - kCityX, z - kCityZ));
    // An even ramp from the centre line outwards: the shader places slabs, gravel and wheel wear on it.
    const double road_ramp = std::max(1.0 - r.distance / 9.6, 0.0) * (1.0 - r.bridge);
    // Retaining walls between the terraces are masonry even where the ground around them is not paved.
    const double riser = b[3] > 0.5f ? smooth(0.70, 0.78, terrace(x, z).step) * smooth(0.5, 0.8, b[3]) : 0.0;
    s[kPaved] = static_cast<float>(std::max({city_core * 0.72, riser * 0.72, road_ramp}));
    const double open = smooth(8.0, 14.0, r.distance) * (1.0 - city_core) * (1.0 - snow) * (1.0 - sand) * smooth(0.5, 3.0, h);
    const double stream = smooth(9.5, 13.0, flow + 0.8 * n);
    s[kWet] = static_cast<float>(std::max({b[0] * smooth(5.0, 0.5, h), smooth(17.0, 13.0, h) * b[1], 0.45 * stream * open}));
    s[kNeedles] = static_cast<float>(shade * needle_stand(x, z, moisture, h) * (1.0 - snow));
    s[kMoss] = static_cast<float>(open * smooth(0.18, 0.55, moisture + 0.18 * n) * smooth(0.15, 0.55, cover));
    s[kMud] = static_cast<float>(open * smooth(8.0, 11.5, flow + 0.8 * n) * smooth(0.1, 0.4, soil) * (1.0 - 0.5 * cover));
    s[kScree] = static_cast<float>(open * scree);
    s[kGrass] = static_cast<float>(std::clamp(1.0 - sand - snow - s[kRock] * 0.8 - s[kScree] * 0.7, 0.0, 1.0) * verge(s[kPaved]));
    return out;
}
// Share of conifers in a stand, 0..1: cedar in wet ground, pine where it is dry or high, mixed in patches.
double Generator::needle_stand(double x, double z, double moisture, double h) const noexcept {
    const double patch = 0.5 * fbm(x / 75.0, z / 75.0, 2, s_ + 603u);
    return std::clamp(std::max({smooth(0.26, 0.42, moisture + patch), smooth(0.17, 0.10, moisture + 0.5 * patch), smooth(190.0, 290.0, h)}), 0.0, 1.0);
}
// The ground as the growth simulation sees it: one tile and its apron, every kGrowthLattice metres.
std::vector<GrowthSite> Generator::growth_sites(std::int32_t tx, std::int32_t tz, const OverrideSet& overrides) const {
    std::vector<GrowthSite> sites(std::size_t{kGrowthSide} * kGrowthSide);
    const double x0 = tx * kGrowthTile - kGrowthApron, z0 = tz * kGrowthTile - kGrowthApron;
    for (std::uint32_t j = 0; j < kGrowthSide; ++j) for (std::uint32_t i = 0; i < kGrowthSide; ++i) {
        const double x = x0 + i * kGrowthLattice, z = z0 + j * kGrowthLattice;
        const auto p = sample(x, z, overrides);
        auto& g = sites[std::size_t{j} * kGrowthSide + i];
        g.height = static_cast<float>(p.height); g.soil = p.soil; g.moisture = p.moisture; g.snow = p.splat[kSnow];
        double cover = p.cover;
        // Planting changes how the stand grows. Clearing takes plants away afterwards, one by one, in scatter().
        for (const auto& o : overrides)
            if (o.desc.kind == SAGE2_WORLD_OVERRIDE_ADD_FOLIAGE && std::hypot(x - o.desc.center.x, z - o.desc.center.z) < o.desc.radius_m) cover = std::min(1.0, cover + o.desc.strength);
        if (p.height < 2.0 || p.road_distance < 6.0f || p.splat[kPaved] > 0.4f || kept_clear(x, z)) cover = 0.0;
        g.cover = static_cast<float>(cover);
        const auto& b = p.biome;
        g.wind = static_cast<float>(0.8 * b[0] + 0.35 * b[2] * smooth(200.0, 380.0, p.height) + 0.15 * b[4]);
        const double needles = needle_stand(x, z, p.moisture, p.height), warm = smooth(330.0, 200.0, p.height), wet = smooth(0.20, 0.34, p.moisture);
        // Tall trees keep off the road, lower strata close in on it.
        const double tall = smooth(9.5, 13.0, p.road_distance), middle = smooth(7.5, 10.0, p.road_distance);
        g.wood[0] = static_cast<float>(tall * (0.8 * b[0] + b[2] + 0.5 * b[4] + b[1] * needles * (1.0 - wet)));
        g.wood[1] = static_cast<float>(tall * warm * (0.4 * b[0] + b[1] * (1.0 - 0.9 * needles) + 0.2 * b[2] + b[3] + b[4]));
        g.wood[2] = static_cast<float>(tall * warm * wet * (b[1] * needles + 0.5 * b[2] + 0.2 * b[3]));
        g.wood[3] = static_cast<float>(middle * warm * (0.3 * b[0] + b[1] + 0.3 * b[2] + b[3] + 0.8 * b[4]));
        g.wood[4] = static_cast<float>((1.0 - 0.85 * p.splat[kSnow]) * (0.8 * b[0] + b[1] + 0.6 * b[2] + 0.8 * b[3] + b[4]));
    }
    for (std::uint32_t j = 0; j < kGrowthSide; ++j) for (std::uint32_t i = 0; i < kGrowthSide; ++i) {
        const auto at = [&](std::uint32_t a, std::uint32_t b) { return sites[std::size_t{b} * kGrowthSide + a].height; };
        const std::uint32_t e = std::min(i + 1, kGrowthSide - 1), w = i ? i - 1 : 0, s = std::min(j + 1, kGrowthSide - 1), n = j ? j - 1 : 0;
        sites[std::size_t{j} * kGrowthSide + i].slope = std::hypot((at(e, j) - at(w, j)) / static_cast<float>(e - w), (at(i, s) - at(i, n)) / static_cast<float>(s - n)) / static_cast<float>(kGrowthLattice);
    }
    return sites;
}
// Normals and the growth apron, and in the city the towers of the next node with the ground around their podiums.
double Generator::outlook(const NodeDesc& node) noexcept {
    return std::max(level_size(node.key.level) / kTerrainQuads + 2.0, near_city(node) ? kTowerReach + 24.0 : kGrowthApron + kGrowthLattice);
}
double Generator::height(double x, double z, const OverrideSet& o) const { return sample(x, z, o).height; }

double Generator::volume_sdf(const Island& is, WorldPos p) const noexcept {
    const WorldPos q = p - is.center;
    const double n = 0.6 * noise3(p.x / 31.0, p.y / 31.0, p.z / 31.0, is.seed) + 0.28 * noise3(p.x / 13.0, p.y / 13.0, p.z / 13.0, is.seed + 1u)
                   + 0.12 * noise3(p.x / 5.5, p.y / 5.5, p.z / 5.5, is.seed + 2u);
    const double r = std::hypot(q.x, q.z);
    if (is.kind == 0) {
        // Gently domed meadow over an inverted, eroded rock root.
        const double edge = is.radius * (1.0 + 0.20 * noise2(std::atan2(q.z, q.x) * 1.9, 0.5, is.seed + 3u));
        const double top = q.y - 9.0 * (1.0 - r / edge) - 2.2 * noise2(p.x / 27.0, p.z / 27.0, is.seed + 4u);
        const double depth = std::clamp(-q.y / is.thickness, 0.0, 1.4);
        const double cone = (r - edge * std::pow(std::max(1.0 - depth, 0.0), 0.62)) * 0.72 + n * (4.0 + 13.0 * std::min(depth * 3.0, 1.0));
        return std::max({top, cone, -q.y - is.thickness});
    }
    if (is.kind == 1) {
        // Sea arch: a ridge of rock with an eroded opening through it.
        const double body = (std::sqrt(q.x * q.x / (is.radius * is.radius) + q.y * q.y / (is.thickness * is.thickness)
                                       + q.z * q.z / (is.radius * is.radius * 0.10)) - 1.0) * is.radius * 0.30;
        const double gate = (std::hypot(q.x - is.radius * 0.12, (q.y + is.thickness * 0.35) * 0.78) - is.radius * 0.42) * 0.9;
        return std::max(body, -gate) + n * 5.5;
    }
    // Overhang: a cantilevered slab whose root is buried in the cliff behind it.
    const double dx = std::abs(q.x) - is.radius, dy = std::abs(q.y + 0.10 * q.z) - is.thickness * 0.34, dz = std::abs(q.z) - is.radius * 0.9;
    const double outside = std::sqrt(std::pow(std::max(dx, 0.0), 2) + std::pow(std::max(dy, 0.0), 2) + std::pow(std::max(dz, 0.0), 2));
    return outside + std::min(std::max({dx, dy, dz}), 0.0) - 3.0 + n * 4.5;
}

double Generator::standing_height(double x, double z, double below, const OverrideSet& overrides) const {
    double best = height(x, z, overrides);
    if (const auto r = road(x, z); r.bridge > 0.02 && r.distance < 5.2 && r.height + 0.05 <= below) best = std::max(best, r.height + 0.05); // bridge deck
    for (const auto& is : islands_) {
        if (std::hypot(x - is.center.x, z - is.center.z) > is.radius * 1.35) continue;
        double prev = 1.0;
        const double top = std::min(below, is.center.y + is.thickness + 14.0);
        for (double y = top; y > is.center.y - is.thickness - 8.0 && y > best; y -= 0.5) {
            const double d = volume_sdf(is, {x, y, z});
            if (d <= 0.0) { if (prev > 0.0 && y < top) best = std::max(best, y + 0.5 * prev / (prev - d + 1e-9)); break; }
            prev = d;
        }
    }
    return best;
}

std::vector<NodeDesc> Generator::build_tree() const {
    std::vector<NodeDesc> nodes;
    static const OverrideSet none;
    // Bounds use a height range probed on a coarse grid with a safety margin;
    // node cooking never reads them back, they only steer streaming and drawing.
    auto terrain_bounds = [&](std::uint32_t level, double x, double z) {
        const double size = level_size(level);
        double lo = 1e18, hi = -1e18;
        for (int j = 0; j <= 8; ++j) for (int i = 0; i <= 8; ++i) {
            const double h = height(x + size * i / 8.0, z + size * j / 8.0, none);
            lo = std::min(lo, h); hi = std::max(hi, h);
        }
        const double margin = 8.0 + size * 0.05;
        return WorldAabb{{x, lo - margin, z}, {x + size, hi + margin, z + size}};
    };
    const double root = level_size(kTerrainLevels - 1);
    for (double z = kWorldMinZ; z < kWorldMaxZ; z += root)
        for (double x = kWorldMinX; x < kWorldMaxX; x += root) {
            NodeDesc n{};
            n.key = {NodeKind::Terrain, kTerrainLevels - 1, static_cast<std::int32_t>(x / root), 0, static_cast<std::int32_t>(z / root)};
            n.bounds = terrain_bounds(n.key.level, x, z);
            n.origin = {x, 0, z};
            nodes.push_back(n);
        }
    // Finer levels exist only in a corridor around the playable route.
    constexpr double corridor[kTerrainLevels] = {420.0, 900.0, 1900.0, 4096.0, 4096.0};
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const NodeDesc parent = nodes[i];
        if (parent.key.level == 0) continue;
        const std::uint32_t level = parent.key.level - 1;
        const double mid = parent.bounds.center().z, reach = level_size(parent.key.level) * 0.5;
        if (std::abs(mid) - reach >= corridor[level] || parent.bounds.max.x <= -600.0 || parent.bounds.min.x >= 11000.0) continue;
        nodes[i].first_child = static_cast<std::uint32_t>(nodes.size());
        nodes[i].child_count = 4;
        for (int c = 0; c < 4; ++c) {
            NodeDesc n{};
            const double size = level_size(level), x = parent.origin.x + (c & 1) * size, z = parent.origin.z + (c >> 1) * size;
            n.key = {NodeKind::Terrain, level, static_cast<std::int32_t>(std::floor(x / size)), 0, static_cast<std::int32_t>(std::floor(z / size))};
            n.bounds = terrain_bounds(level, x, z);
            n.origin = {x, 0, z};
            n.parent = static_cast<std::uint32_t>(i);
            nodes.push_back(n);
        }
    }
    // Every volume feature is one coarse root refined, all or nothing, into 3D cells.
    for (std::uint32_t k = 0; k < islands_.size(); ++k) {
        const auto& is = islands_[k];
        const double reach = is.radius * 1.3 + 8.0, up = is.kind == 0 ? 18.0 : is.thickness + 10.0;
        NodeDesc r{};
        r.island = k;
        r.bounds = {{is.center.x - reach, is.center.y - is.thickness - 10.0, is.center.z - reach}, {is.center.x + reach, is.center.y + up, is.center.z + reach}};
        r.key = {NodeKind::Volume, 1, static_cast<std::int32_t>(k), 0, 0};
        r.origin = r.bounds.min;
        const auto root_index = static_cast<std::uint32_t>(nodes.size());
        nodes.push_back(r);
        const auto first = static_cast<std::uint32_t>(nodes.size());
        const auto cell = [](double v) { return static_cast<std::int32_t>(std::floor(v / kCellSize)); };
        for (std::int32_t cy = cell(r.bounds.min.y); cy <= cell(r.bounds.max.y); ++cy)
            for (std::int32_t cz = cell(r.bounds.min.z); cz <= cell(r.bounds.max.z); ++cz)
                for (std::int32_t cx = cell(r.bounds.min.x); cx <= cell(r.bounds.max.x); ++cx) {
                    NodeDesc n{};
                    n.island = k;
                    n.parent = root_index;
                    n.key = {NodeKind::Volume, 0, cx, cy, cz};
                    n.origin = {cx * kCellSize, cy * kCellSize, cz * kCellSize};
                    n.bounds = {n.origin, n.origin + WorldPos{kCellSize, kCellSize, kCellSize}};
                    // The mesher samples finer than this probe, so a thin sliver can hide between two
                    // probe points: the distance bound is the half diagonal times the field's slope.
                    bool in = false, out = false;
                    double nearest = 1e9;
                    for (int j = 0; j <= 10 && !(in && out); ++j) for (int b = 0; b <= 10; ++b) for (int a = 0; a <= 10; ++a) {
                        const double d = volume_sdf(is, n.origin + WorldPos{a * 12.8, j * 12.8, b * 12.8});
                        (d < 0 ? in : out) = true;
                        nearest = std::min(nearest, std::abs(d));
                    }
                    if ((in && out) || nearest < 26.0) nodes.push_back(n);
                }
        nodes[root_index].first_child = first;
        nodes[root_index].child_count = static_cast<std::uint32_t>(nodes.size()) - first;
    }
    return nodes;
}

NodeData Generator::cook(const NodeDesc& node, const OverrideSet& overrides) const {
    NodeData out;
    out.origin = node.origin;
    if (node.key.kind == NodeKind::Terrain) cook_terrain(node, overrides, out);
    else cook_volume(node, out);
    scatter(node, overrides, out);
    return out;
}

void Generator::cook_terrain(const NodeDesc& node, const OverrideSet& overrides, NodeData& out) const {
    constexpr std::uint32_t side = kTerrainQuads + 1u, pad = side + 2u;
    const double size = level_size(node.key.level), step = size / kTerrainQuads;
    std::vector<double> h(pad * pad);
    for (std::uint32_t j = 0; j < pad; ++j) for (std::uint32_t i = 0; i < pad; ++i)
        h[j * pad + i] = height(node.origin.x + (static_cast<double>(i) - 1.0) * step, node.origin.z + (static_cast<double>(j) - 1.0) * step, overrides);
    std::vector<render::ClusterVertex> grid(side * side);
    for (std::uint32_t j = 0; j < side; ++j) for (std::uint32_t i = 0; i < side; ++i) {
        const auto at = [&](std::uint32_t a, std::uint32_t b) { return h[b * pad + a]; };
        const Vec3 n = math::normalize({static_cast<float>(at(i, j + 1) - at(i + 2, j + 1)), static_cast<float>(2.0 * step), static_cast<float>(at(i + 1, j) - at(i + 1, j + 2))});
        auto& v = grid[j * side + i];
        v.px = static_cast<float>(i * step); v.pz = static_cast<float>(j * step);
        v.py = quantize(at(i + 1, j + 1), 256.0);
        v.nx = quantize(n.x, 1024.0); v.ny = quantize(n.y, 1024.0); v.nz = quantize(n.z, 1024.0);
        v.u = quantize(i / 63.0, 4096.0); v.v = quantize(j / 63.0, 4096.0);
    }
    if (node.key.level == 0) { out.heights.reserve(side * side); for (const auto& v : grid) out.heights.push_back(v.py); }

    std::uint32_t word = render::kClusterPageWords;
    auto push = [&](std::span<const render::ClusterVertex> verts, std::span<const std::uint32_t> tris) {
        const auto need = static_cast<std::uint32_t>(verts.size() * 8u + tris.size());
        if (word + need > render::kClusterPageWords) {
            out.pages.resize(out.pages.size() + render::kClusterPageWords, 0u);
            word = 8u;
            render::ClusterPageHeader header{};
            header.page_id = out.page_count() - 1u; header.flags = render::kClusterFlagRoot;
            std::memcpy(out.pages.data() + out.pages.size() - render::kClusterPageWords, &header, sizeof header);
        }
        std::uint32_t* page = out.pages.data() + out.pages.size() - render::kClusterPageWords;
        render::GpuClusterDesc c{};
        Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (const auto& v : verts) { lo = math::min3(lo, {v.px, v.py, v.pz}); hi = math::max3(hi, {v.px, v.py, v.pz}); }
        const Vec3 mid = (lo + hi) * 0.5f;
        for (const auto& v : verts) c.radius = std::max(c.radius, math::length(Vec3{v.px, v.py, v.pz} - mid));
        c.center[0] = mid.x; c.center[1] = mid.y; c.center[2] = mid.z;
        c.page_id = out.page_count() - 1u;
        c.vertex_word_off = word; c.tri_word_off = word + static_cast<std::uint32_t>(verts.size()) * 8u;
        c.counts_and_lod = static_cast<std::uint32_t>(verts.size()) | (static_cast<std::uint32_t>(tris.size()) << 8) | (render::kClusterFlagRoot << 24);
        std::memcpy(page + word, verts.data(), verts.size_bytes());
        std::memcpy(page + c.tri_word_off, tris.data(), tris.size_bytes());
        word += need;
        out.triangles += static_cast<std::uint32_t>(tris.size());
        out.clusters.push_back(c);
    };
    const auto tri = [](std::uint32_t a, std::uint32_t b, std::uint32_t c) { return a | (b << 8) | (c << 16); };
    std::vector<render::ClusterVertex> verts;
    std::vector<std::uint32_t> tris;
    for (std::uint32_t mj = 0; mj < 9; ++mj) for (std::uint32_t mi = 0; mi < 9; ++mi) {
        verts.clear(); tris.clear();
        for (std::uint32_t j = 0; j < 8; ++j) for (std::uint32_t i = 0; i < 8; ++i) verts.push_back(grid[(mj * 7 + j) * side + mi * 7 + i]);
        for (std::uint32_t j = 0; j < 7; ++j) for (std::uint32_t i = 0; i < 7; ++i) {
            const std::uint32_t a = j * 8 + i, b = a + 1, c = a + 8, d = a + 9;
            tris.push_back(tri(a, c, b)); tris.push_back(tri(b, c, d));
        }
        push(verts, tris);
    }
    // Skirts hide T-junctions against neighbours that are one or more levels coarser.
    const auto drop = static_cast<float>(3.0 + step * 8.0);
    for (int edge = 0; edge < 4; ++edge) for (std::uint32_t part = 0; part < 3; ++part) {
        verts.clear(); tris.clear();
        for (std::uint32_t k = 0; k <= 21; ++k) {
            const std::uint32_t t = part * 21 + k;
            const std::uint32_t index = edge == 0 ? t : edge == 1 ? (side - 1) * side + t : edge == 2 ? t * side : t * side + side - 1;
            auto v = grid[index];
            verts.push_back(v);
            v.py -= drop;
            verts.push_back(v);
            if (k < 21) { const std::uint32_t a = k * 2; tris.push_back(tri(a, a + 1, a + 2)); tris.push_back(tri(a + 2, a + 1, a + 3)); }
        }
        push(verts, tris);
    }
}

void Generator::cook_volume(const NodeDesc& node, NodeData& out) const {
    const auto& is = islands_[node.island];
    const bool coarse = node.key.level != 0;
    const std::int32_t cells = coarse ? 44 : 56;
    const WorldPos extent = coarse ? node.bounds.max - node.bounds.min : WorldPos{kCellSize, kCellSize, kCellSize};
    const WorldPos step{extent.x / cells, extent.y / cells, extent.z / cells};
    // Naive surface nets on a lattice shared by neighbouring cells: each cell adds
    // a one-voxel apron, so border vertices are bit-identical on both sides.
    const std::int32_t n = cells + 2;
    std::vector<float> sdf(static_cast<std::size_t>(n) * n * n);
    const auto at = [n](std::int32_t x, std::int32_t y, std::int32_t z) { return static_cast<std::size_t>((y * n + z) * n + x); };
    const auto lattice = [&](std::int32_t x, std::int32_t y, std::int32_t z) {
        return WorldPos{node.origin.x + (x - 1) * step.x, node.origin.y + (y - 1) * step.y, node.origin.z + (z - 1) * step.z};
    };
    for (std::int32_t y = 0; y < n; ++y) for (std::int32_t z = 0; z < n; ++z) for (std::int32_t x = 0; x < n; ++x)
        sdf[at(x, y, z)] = static_cast<float>(volume_sdf(is, lattice(x, y, z)));
    std::vector<std::int32_t> index(sdf.size(), -1);
    std::vector<Vec3> pos, nrm;
    for (std::int32_t y = 0; y + 1 < n; ++y) for (std::int32_t z = 0; z + 1 < n; ++z) for (std::int32_t x = 0; x + 1 < n; ++x) {
        float v[8];
        int mask = 0;
        for (int c = 0; c < 8; ++c) { v[c] = sdf[at(x + (c & 1), y + ((c >> 1) & 1), z + (c >> 2))]; mask |= (v[c] < 0) << c; }
        if (mask == 0 || mask == 255) continue;
        double px = 0, py = 0, pz = 0; int hits = 0;
        for (int c = 0; c < 8; ++c) for (int axis = 0; axis < 3; ++axis) {
            const int d = c | (1 << axis);
            if (d == c || ((mask >> c) & 1) == ((mask >> d) & 1)) continue;
            const double t = v[c] / (double{v[c]} - v[d]);
            px += (c & 1) + (axis == 0 ? t : 0); py += ((c >> 1) & 1) + (axis == 1 ? t : 0); pz += (c >> 2) + (axis == 2 ? t : 0);
            ++hits;
        }
        index[at(x, y, z)] = static_cast<std::int32_t>(pos.size());
        const WorldPos w = lattice(x, y, z) + WorldPos{px / hits * step.x, py / hits * step.y, pz / hits * step.z};
        pos.push_back({quantize(w.x - node.origin.x, 128.0), quantize(w.y - node.origin.y, 128.0), quantize(w.z - node.origin.z, 128.0)});
        const double e = step.x * 0.5;
        nrm.push_back(math::normalize({static_cast<float>(volume_sdf(is, w + WorldPos{e, 0, 0}) - volume_sdf(is, w - WorldPos{e, 0, 0})),
                                       static_cast<float>(volume_sdf(is, w + WorldPos{0, e, 0}) - volume_sdf(is, w - WorldPos{0, e, 0})),
                                       static_cast<float>(volume_sdf(is, w + WorldPos{0, 0, e}) - volume_sdf(is, w - WorldPos{0, 0, e}))}));
    }
    std::vector<render::GpuTriangle> tris;
    auto quad = [&](std::int32_t a, std::int32_t b, std::int32_t c, std::int32_t d, bool flip) {
        if (a < 0 || b < 0 || c < 0 || d < 0) return;
        if (flip) std::swap(b, d);
        auto P = [&](std::int32_t i) { return pos[static_cast<std::size_t>(i)]; };
        auto N = [&](std::int32_t i) { return nrm[static_cast<std::size_t>(i)]; };
        tris.push_back(geom::make_gpu_tri(P(a), P(b), P(c), N(a), N(b), N(c), 0, 0, 0, 0, 0, 0));
        tris.push_back(geom::make_gpu_tri(P(a), P(c), P(d), N(a), N(c), N(d), 0, 0, 0, 0, 0, 0));
    };
    // Each lattice edge is owned by exactly one cell (indices 1..cells).
    for (std::int32_t y = 1; y <= cells; ++y) for (std::int32_t z = 1; z <= cells; ++z) for (std::int32_t x = 1; x <= cells; ++x) {
        const bool s = sdf[at(x, y, z)] < 0;
        if (s != (sdf[at(x + 1, y, z)] < 0)) quad(index[at(x, y - 1, z - 1)], index[at(x, y, z - 1)], index[at(x, y, z)], index[at(x, y - 1, z)], !s);
        if (s != (sdf[at(x, y + 1, z)] < 0)) quad(index[at(x - 1, y, z - 1)], index[at(x - 1, y, z)], index[at(x, y, z)], index[at(x, y, z - 1)], !s);
        if (s != (sdf[at(x, y, z + 1)] < 0)) quad(index[at(x - 1, y - 1, z)], index[at(x, y - 1, z)], index[at(x, y, z)], index[at(x - 1, y, z)], !s);
    }
    if (tris.empty()) return;
    auto cooked = render::cook_cluster_dag(tris, {1u, false, 0u, 1e-4f});
    out.clusters = std::move(cooked.clusters);
    for (auto& c : out.clusters) c.cone_cutoff = 1.0f; // visible from inside caves and arches
    for (const auto& p : cooked.pages) out.pages.insert(out.pages.end(), p.words.begin(), p.words.end());
    out.triangles = cooked.lod0_triangle_count;
}

void Generator::scatter(const NodeDesc& node, const OverrideSet& overrides, NodeData& out) const {
    const std::uint32_t level = node.key.level;
    auto prop = [&](PropMesh mesh, WorldPos p, double yaw, Vec3 scale, std::uint32_t palette, std::uint32_t style, double pitch = 0.0) {
        PropInstance i{};
        i.px = static_cast<float>(p.x - node.origin.x); i.py = static_cast<float>(p.y - node.origin.y); i.pz = static_cast<float>(p.z - node.origin.z);
        i.yaw = static_cast<float>(yaw); i.pitch = static_cast<float>(pitch);
        i.sx = scale.x; i.sy = scale.y; i.sz = scale.z;
        i.mesh = mesh; i.palette = palette; i.style = style;
        i.seed = hash_cell(s_, static_cast<std::int32_t>(std::floor(p.x * 4)), static_cast<std::int32_t>(std::floor(p.y * 4)), static_cast<std::int32_t>(std::floor(p.z * 4))) & 1023u;
        out.props.push_back(i);
    };
    auto plant = [&](FoliageSpecies species, WorldPos p, std::uint32_t h, double height_m, const PlantTraits& traits = {}) {
        out.foliage.push_back(pack_plant(species, p.x - node.origin.x, p.y - node.origin.y, p.z - node.origin.z, height_m, h, traits));
    };
    // Tower: stacked storeys of facade, pillars and flared roofs.
    const auto storey_height = [](double w) { return 0.46 * w + 1.4; };
    const auto tier_rise = [&](double w) { return storey_height(w) + 2.35 * 0.42 * w / 8.6; };
    // A dry-stone podium: 4 m tiers of the Kaidō kit's walls and corners. Each tier steps back 1.4 m on every
    // side, so the one below is 2.8 m wider and meets its toe.
    const auto podium_side = [](double width) { return std::max(width * 0.72 + 0.5, 8.6); };
    // Tiers needed until the toe is in the ground all the way round; 0 where the slope outruns the batter.
    const auto podium_tiers = [&](WorldPos p, double width, double yaw, auto&& ground_at) {
        const double c = std::cos(yaw), k = std::sin(yaw);
        for (int tier = 0; tier < 6; ++tier) {
            const double half = 0.5 * podium_side(width) + 1.4 * (tier + 1), toe = p.y + 0.1 - 4.0 * (tier + 1);
            bool buried = true;
            for (int e = 0; e < 16 && buried; ++e) {
                const double along = half * (0.5 * (e % 4) - 1.0), sign = e & 4 ? -1.0 : 1.0; // round the square, corner first
                const double x = e & 8 ? sign * half : sign * along, z = e & 8 ? -sign * along : sign * half;
                buried = ground_at(p.x + c * x + k * z, p.z - k * x + c * z) > toe + 0.25;
            }
            if (buried) return tier + 1;
        }
        return 0;
    };
    const auto podium = [&](WorldPos p, double top_side, double yaw, int tiers, auto&& ground_at) {
        const double c = std::cos(yaw), k = std::sin(yaw);
        const auto place = [&](PropMesh mesh, double x, double z, double y, int quarter, float along) {
            bool seen = false; // most tiers are inside the hill: leave those stones out
            for (int e = 0; e < 6 && !seen; ++e) { // both ends and the middle, at the toe and at the crown
                double u = x + (mesh == kPropIshigaki ? 6.0 * along : 4.0) * 0.5 * (e % 3), v = z - (e < 3 ? 0.0 : 1.4);
                if (mesh == kPropIshigakiCorner && e >= 3) u = x + 1.4, v = z - 1.4 - 1.3 * (e - 3); // its other arm
                for (int q = 0; q < quarter % 4; ++q) u = std::exchange(v, -u);
                seen = ground_at(p.x + c * u + k * v, p.z - k * u + c * v) < y + 4.2;
            }
            if (!seen) return;
            for (int q = 0; q < quarter % 4; ++q) x = std::exchange(z, -x); // turn with the wall, as yaw does
            prop(mesh, {p.x + c * x + k * z, y, p.z - k * x + c * z}, yaw + quarter * kPiD * 0.5, {along, 1.0f, 1.0f}, 2, 10);
        };
        double side = top_side + 2.8, y = p.y - 4.0;
        for (int tier = 0; tier < tiers; ++tier, side += 2.8, y -= 4.0) {
            const double run = side - 8.0; // between the corner modules' arms
            const int walls = std::max(1, static_cast<int>(run / 6.0 + 0.5));
            const double length = run / walls;
            for (int q = 0; q < 4; ++q) {
                place(kPropIshigakiCorner, -0.5 * side, 0.5 * side, y, q, 1.0f);
                for (int w = 0; w < walls; ++w) place(kPropIshigaki, -0.5 * run + w * length, 0.5 * side, y, q, static_cast<float>(length / 6.0));
            }
        }
    };
    auto tower = [&](WorldPos p, int tiers, double width, double yaw, std::uint32_t palette, int podium_height, auto&& ground_at) {
        const double base = podium_side(width);
        podium({p.x, p.y + 0.1, p.z}, base, yaw, podium_height, ground_at);
        prop(kPropPlatform, {p.x, p.y + 0.4, p.z}, yaw, {static_cast<float>(base * 0.96), 0.7f, static_cast<float>(base * 0.96)}, 2, 5);
        double y = p.y + 0.4;
        for (int t = 0; t < tiers; ++t) {
            const double w = width * std::pow(0.90, t), storey = storey_height(w);
            prop(kPropFacade, {p.x, y, p.z}, yaw, {static_cast<float>(w * 0.62), static_cast<float>(storey), static_cast<float>(w * 0.62)}, palette, 12);
            if (t == 0 || width < 13.0)
                for (int c = 0; c < 4; ++c) {
                    const double a = yaw + kPiD * (0.25 + 0.5 * c), r = w * 0.50;
                    prop(kPropPillar, {p.x + std::cos(a) * r, y, p.z - std::sin(a) * r}, yaw, {1.1f, static_cast<float>(storey / 4.2), 1.1f}, 1, 10);
                }
            const double eaves = y + storey;
            const auto roof = static_cast<float>(w / 8.6);
            prop(kPropRoof, {p.x, eaves + 0.42 * 2.35 * roof * 0.5, p.z}, yaw, {roof, roof * 0.8f, roof}, 0, 1);
            y += tier_rise(w);
        }
        const auto spire = static_cast<float>(width * 0.06);
        prop(kPropFinial, {p.x, y, p.z}, yaw, {spire, spire, spire}, 4, 10);
    };

    if (node.key.kind == NodeKind::Volume) {
        const auto& is = islands_[node.island];
        if (level != 1 || is.kind != 0) return; // dressing hangs on the coarse root: visible as far as the island
        const auto top_at = [&](double x, double z) {
            double prev = 1.0;
            for (double y = is.center.y + 16.0; y > is.center.y - 14.0; y -= 0.5) {
                const double d = volume_sdf(is, {x, y, z});
                if (d <= 0) return y + 0.5 * prev / (prev - d + 1e-9);
                prev = d;
            }
            return -1e9;
        };
        const double y = top_at(is.center.x, is.center.z);
        const WorldPos summit{is.center.x, y - 0.3, is.center.z};
        const double keep = 9.0 + is.radius * 0.07, turn = unit(is.seed) * kPiD;
        if (y > -1e8) if (const int tiers = podium_tiers(summit, keep, turn, top_at)) tower(summit, 3 + static_cast<int>(is.seed % 4u), keep, turn, is.seed % 2u ? 1u : 3u, tiers, top_at);
        const auto reach = static_cast<std::int32_t>(is.radius / 5.0);
        for (std::int32_t j = -reach; j <= reach; ++j) for (std::int32_t i = -reach; i <= reach; ++i) {
            const std::uint32_t h = hash_cell(is.seed, i, 7, j);
            if (unit(h) > 0.55) continue;
            const double x = is.center.x + i * 5.0 + 4.0 * unit(mix(h + 1u)), z = is.center.z + j * 5.0 + 4.0 * unit(mix(h + 2u));
            const double r = std::hypot(x - is.center.x, z - is.center.z);
            if (r > is.radius * 0.86 || r < is.radius * 0.24) continue;
            const double ty = top_at(x, z);
            if (ty < is.center.y - 4.0) continue;
            // Wind keeps island trees low; shrubs fill the gaps and the rim.
            const double pick = unit(mix(h + 3u)), size = unit(mix(h + 4u));
            const auto age = static_cast<float>(0.3 + 0.6 * size);
            const PlantTraits traits{age, 0.15f, static_cast<float>(0.12 * (unit(mix(h + 5u)) - 0.5)), -0.08f};
            if (pick < 0.22) plant(kFoliageBroadleaf, {x, ty - 0.2, z}, h, 6.0 + 6.0 * size, traits);
            else if (pick < 0.36) plant(kFoliagePine, {x, ty - 0.2, z}, h, 6.0 + 6.0 * size, traits);
            else if (pick < 0.56) plant(kFoliageMaple, {x, ty - 0.15, z}, h, 3.0 + 3.0 * size, traits);
            else plant(kFoliageShrub, {x, ty - 0.05, z}, h, 0.8 + 1.0 * size, traits);
        }
        return;
    }

    const double size = level_size(level);
    // Visits a jittered global lattice, so a point belongs to exactly one node and
    // never depends on neighbours or streaming order.
    auto lattice = [&](double spacing, std::uint32_t salt, auto&& visit) {
        const auto x0 = static_cast<std::int32_t>(std::floor(node.origin.x / spacing)) - 1, x1 = static_cast<std::int32_t>(std::floor((node.origin.x + size) / spacing));
        const auto z0 = static_cast<std::int32_t>(std::floor(node.origin.z / spacing)) - 1, z1 = static_cast<std::int32_t>(std::floor((node.origin.z + size) / spacing));
        for (std::int32_t j = z0; j <= z1; ++j) for (std::int32_t i = x0; i <= x1; ++i) {
            const std::uint32_t h = hash_cell(s_ + salt, i, 0, j);
            const double x = (i + 0.95 * unit(mix(h + 11u))) * spacing, z = (j + 0.95 * unit(mix(h + 12u))) * spacing;
            if (x < node.origin.x || x >= node.origin.x + size || z < node.origin.z || z >= node.origin.z + size) continue;
            visit(x, z, h);
        }
    };
    auto mask = [&](double x, double z, double density) {
        for (const auto& o : overrides) {
            if (o.desc.kind != SAGE2_WORLD_OVERRIDE_CLEAR_FOLIAGE && o.desc.kind != SAGE2_WORLD_OVERRIDE_ADD_FOLIAGE) continue;
            if (std::hypot(x - o.desc.center.x, z - o.desc.center.z) >= o.desc.radius_m) continue;
            density = o.desc.kind == SAGE2_WORLD_OVERRIDE_CLEAR_FOLIAGE ? density * (1.0 - o.desc.strength) : std::min(1.0, density + o.desc.strength);
        }
        return density;
    };

    // A plot of the city is a pure function of its cell, so a bridge or a tree can look up the tower beside it
    // without asking another node.
    struct Plot { WorldPos p; double width{}, yaw{}, centre{}; int tiers{}; std::uint32_t h{}; int podium{}; };
    constexpr double pitch_m = 54.0;
    const auto ground = [&](double x, double z) { return height(x, z, overrides); };
    const auto plot = [&](std::int32_t i, std::int32_t j) {
        const std::uint32_t h = hash_cell(s_ + 501u, i, 0, j);
        const double x = (i + 0.95 * unit(mix(h + 11u))) * pitch_m, z = (j + 0.95 * unit(mix(h + 12u))) * pitch_m; // as in lattice()
        const double r = std::hypot(x - kCityX, (z - kCityZ) * 1.15);
        if (r > 640.0) return Plot{};
        const auto s = sample(x, z, overrides);
        if (s.biome[SAGE2_BIOME_CITY] < 0.7f || s.road_distance < 24.0f || unit(mix(h + 5u)) > 0.90) return Plot{};
        const double centre = smooth(620.0, 40.0, r);
        Plot t{{x, s.height + 0.3, z}, 11.0 + 9.0 * unit(mix(h + 6u)) + 12.0 * centre * unit(mix(h + 7u)), std::floor(unit(mix(h + 9u)) * 4.0) * kPiD * 0.5 + 0.12,
                    centre, 2 + static_cast<int>(3.0 * unit(mix(h + 8u)) + 5.0 * centre), h};
        t.podium = podium_tiers(t.p, t.width, t.yaw, ground);
        return t.podium ? t : Plot{};
    };
    if (level == 3) {
        // City: towers on a rotated plot grid, taller near the summit, with sky bridges between neighbours.
        // Doorway of the storey nearest to a height, on the wall facing `toward`.
        const auto doorway = [&](const Plot& t, double level_y, WorldPos toward) {
            double y = t.p.y + 0.4, w = t.width;
            for (int k = 0; k + 1 < t.tiers; ++k) {
                const double next = y + tier_rise(w);
                if (k > 0 && std::abs(next - level_y) > std::abs(y - level_y)) break;
                y = next; w *= 0.90;
            }
            const double dx = toward.x - t.p.x, dz = toward.z - t.p.z, d = std::max(std::hypot(dx, dz), 1e-6);
            const double c = std::cos(t.yaw), k = std::sin(t.yaw), lx = std::abs(dx * c - dz * k) / d, lz = std::abs(dx * k + dz * c) / d;
            const double reach = 0.31 * w / std::max(lx, lz) - 0.4;
            return WorldPos{t.p.x + dx / d * reach, y + 0.1, t.p.z + dz / d * reach};
        };
        lattice(pitch_m, 501u, [&](double x, double z, std::uint32_t) {
            const auto i = static_cast<std::int32_t>(std::floor(x / pitch_m)), j = static_cast<std::int32_t>(std::floor(z / pitch_m));
            const Plot t = plot(i, j);
            if (!t.tiers) return;
            tower(t.p, t.tiers, t.width, t.yaw, t.h % 3u == 0 ? 3u : 1u, t.podium, ground);
            if (t.centre < 0.25 || t.h % 3u == 1u) return;
            const Plot other = t.h & 8u ? plot(i + 1, j) : plot(i, j + 1);
            if (!other.tiers) return;
            const double level_y = std::max(t.p.y, other.p.y) + 14.0;
            const WorldPos a = doorway(t, level_y, other.p), b = doorway(other, level_y, t.p), d = b - a;
            const double len = length(d), rise = std::abs(d.y) / std::max(len, 1e-6);
            if (len < 14.0 || len > 64.0 || rise > 0.17) return;
            prop(kPropBridge, (a + b) * 0.5, std::atan2(-d.z, d.x), {static_cast<float>(len / 11.0), 1.4f, 1.3f}, 1, 10, std::asin(d.y / len));
        });
        // Spline-driven masonry. Wall segments span between shared offset points, so
        // neighbours meet exactly on bends and grades.
        const auto segment = [&](PropMesh mesh, float native, WorldPos p, WorldPos q, float sy, float sz) {
            const WorldPos d = q - p;
            const double len = std::max(length(d), 1e-6);
            prop(mesh, (p + q) * 0.5, std::atan2(-d.z, d.x), {static_cast<float>(len) / native * 1.006f, sy, sz}, 2, 10, std::asin(d.y / len));
        };
        for (std::size_t i = 0; i + 2 < route_.points.size(); i += 2) {
            const auto& a = route_.points[i];
            if (a.x < node.origin.x || a.x >= node.origin.x + size || a.z < node.origin.z || a.z >= node.origin.z + size) continue;
            const Vec3 t = route_.tangents[i];
            const double yaw = std::atan2(-t.z, t.x), pitch = std::asin(std::clamp(t.y, -1.0f, 1.0f));
            const std::size_t k = i / 2;
            const bool city = biome_weights(a.x, a.z)[SAGE2_BIOME_CITY] > 0.75f && std::abs(a.x - kCityX) < 760.0;
            if (route_bridge_[i] > 0.02f) {
                prop(kPropPlatform, {a.x, a.y + 0.05, a.z}, yaw, {8.6f, 1.3f, 10.5f}, 2, 5, pitch);
                for (double s : {-5.1, 5.1}) {
                    WorldPos p = beside(i, s), q = beside(i + 2, s);
                    p.y += 0.05; q.y += 0.05;
                    segment(kPropParapet, 8.0f, p, q, 1.0f, 1.0f);
                }
                if (k % 4 == 0) {
                    const double ground = height(a.x, a.z, overrides);
                    prop(kPropPlatform, {a.x, a.y - 0.9, a.z}, yaw, {3.7f, 1.1f, 9.9f}, 2, 5);
                    prop(kPropPier, {a.x, a.y - 1.6, a.z}, yaw, {1, static_cast<float>(std::max(a.y - ground + 1.4, 2.0)), 1}, 2, 5);
                }
                continue;
            }
            if (city) for (double s : {-1.0, 1.0}) {
                if (k % 12 != 7) { // side streets
                    WorldPos p = beside(i, 9.0 * s), q = beside(i + 2, 9.0 * s);
                    p.y = height(p.x, p.z, overrides) - 0.4; q.y = height(q.x, q.z, overrides) - 0.4;
                    segment(kPropWall, 7.95f, p, q, 0.75f, 1.0f);
                }
                if (k % 3 == 0) { const auto p = beside(i, 7.2 * s); prop(kPropLantern, {p.x, height(p.x, p.z, overrides) - 0.12, p.z}, yaw, {1.5f, 1.5f, 1.5f}, 2, 10); }
            }
        }
        for (const auto& f : features_) {
            if (f.x < node.origin.x || f.x >= node.origin.x + size || f.z < node.origin.z || f.z >= node.origin.z + size) continue;
            const std::size_t i = f.point;
            const auto& a = route_.points[i];
            const Vec3 t = route_.tangents[i];
            const double yaw = std::atan2(-t.z, t.x), out = std::atan2(a.x - f.x, a.z - f.z); // along the road; from the feature to the road
            const auto stand = [&](PropMesh mesh, double offset, double along, double turn, double sink, float scale) {
                auto p = beside(i, offset);
                p.x += t.x * along; p.z += t.z * along;
                prop(mesh, {p.x, height(p.x, p.z, overrides) - sink, p.z}, turn, {scale, scale, scale}, mesh == kPropGate || mesh == kPropShrine ? 1u : 2u, 10);
            };
            switch (f.kind) {
            case RoadFeature::Milestone: { // mound and hackberry
                const double ground = height(f.x, f.z, overrides);
                const std::uint32_t h = hash_cell(s_ + 953u, static_cast<std::int32_t>(i), f.side > 0 ? 1 : 0, 0);
                prop(kPropIchirizuka, {f.x, ground, f.z}, unit(h) * 6.28, {1, 1, 1}, 2, 10);
                plant(kFoliageBroadleaf, {f.x, ground + 1.35, f.z}, h, 9.0 + 2.0 * unit(mix(h + 1u)), {0.9f, 0.1f, 0.0f, 0.0f});
                break;
            }
            case RoadFeature::Shrine: // a small torii at the verge, the shrine behind it, lanterns between, a stone at the turning
                stand(kPropShrine, 15.0 * f.side, 0.0, out, 0.1, 1.35f);
                stand(kPropGate, 9.6 * f.side, 0.0, yaw + kPiD * 0.5, 0.02, 0.27f);
                for (double e : {-1.9, 1.9}) stand(kPropLantern, 12.4 * f.side, e, out, 0.06, 0.85f);
                stand(kPropDohyo, 7.6 * f.side, -3.4, out, 0.05, 0.9f);
                break;
            case RoadFeature::Checkpoint: {
                const bool leaving = a.x > kCityX && biome_weights(a.x, a.z)[SAGE2_BIOME_CITY] > 0.3f; // the outer face looks away from the city
                prop(kPropSekisho, {a.x, a.y, a.z}, leaving ? yaw + kPiD : yaw, {1, 1, 1}, 2, 10);
                for (double s : {-1.0, 1.0}) stand(kPropJoyato, 6.4 * s, leaving ? 4.5 : -4.5, yaw, 0.05, 1.0f);
                stand(kPropDohyo, 7.4, leaving ? 7.5 : -7.5, out, 0.05, 1.0f);
                break;
            }
            case RoadFeature::Bridgehead:
                for (double s : {-1.0, 1.0}) stand(kPropJoyato, 6.5 * s, 0.0, yaw, 0.08, 1.0f);
                break;
            }
        }
    }
    if (level > 2) return;
    std::vector<Plot> towers; // that may reach into this node
    if (near_city(node)) {
        const auto cell = [](double v) { return static_cast<std::int32_t>(std::floor(v / pitch_m)); };
        for (std::int32_t j = cell(node.origin.z - kTowerReach); j <= cell(node.origin.z + size + kTowerReach); ++j)
            for (std::int32_t i = cell(node.origin.x - kTowerReach); i <= cell(node.origin.x + size + kTowerReach); ++i)
                if (const Plot t = plot(i, j); t.tiers) towers.push_back(t);
    }
    const auto built_on = [&](double x, double y, double z) { // inside a tower or behind the stones of its podium
        for (const auto& t : towers) {
            const double c = std::cos(t.yaw), k = std::sin(t.yaw), dx = x - t.p.x, dz = z - t.p.z;
            const double out_by = std::max(std::abs(c * dx - k * dz), std::abs(k * dx + c * dz)) - 0.5 * podium_side(t.width) - 0.5;
            for (int tier = 0; tier <= t.podium; ++tier) if (out_by < 1.4 * tier && y < t.p.y + 4.5 - 4.0 * tier) return true;
        }
        return false;
    };
    // The simulation has grown what is planted here, but not cleared anything: the share of its plants that the edits leave.
    const auto kept = [&](double x, double z, double cover) {
        double grew = cover;
        for (const auto& o : overrides)
            if (o.desc.kind == SAGE2_WORLD_OVERRIDE_ADD_FOLIAGE && std::hypot(x - o.desc.center.x, z - o.desc.center.z) < o.desc.radius_m) grew += o.desc.strength;
        return grew > 1e-4 ? mask(x, z, cover) / std::min(grew, 1.0) : mask(x, z, 1.0);
    };
    // Every level grows the same forest and keeps the strata that are seen from its distance.
    const std::int32_t tiles = 1 << level;
    std::vector<GrownTile> grown;
    std::vector<GrowthSite> sites;
    for (std::int32_t j = 0; j < tiles; ++j) for (std::int32_t i = 0; i < tiles; ++i) {
        const std::int32_t tx = node.key.x * tiles + i, tz = node.key.z * tiles + j;
        sites = growth_sites(tx, tz, overrides);
        grown.push_back(grow_tile(s_, tx, tz, sites));
        const auto& tile = grown.back();
        const Stratum lowest = level == 2 ? Stratum::SubCanopy : level == 1 ? Stratum::Shrub : Stratum::Ground;
        for (const auto& p : tile.plants) {
            const Stratum stratum = kSpeciesForm[p.species].stratum;
            if (level == 2 ? stratum > lowest : stratum != lowest) continue;
            const auto si = static_cast<std::size_t>((p.x - tx * kGrowthTile + kGrowthApron) / kGrowthLattice + 0.5), sj = static_cast<std::size_t>((p.z - tz * kGrowthTile + kGrowthApron) / kGrowthLattice + 0.5);
            const double sink = sites[sj * kGrowthSide + si].slope * 0.05 * std::min<double>(p.height, 8.0);
            const auto s = sample(p.x, p.z, overrides);
            // The simulation saw all this only every 4 m. The last word is at the plant's own foot.
            if (s.road_distance < 6.0f || s.height < 1.5 || kept_clear(p.x, p.z) || built_on(p.x, s.height, p.z) || unit(mix(p.hash + 81u)) >= kept(p.x, p.z, s.cover)) continue;
            plant(p.species, {p.x, s.height - sink, p.z}, p.hash, p.height, p.traits);
        }
    }
    // Is a thing `half` long to either side along (ax, az) at least `gap` from every stem? The next node's stems are
    // not known here, so whatever crosses the border is not clear either.
    const auto clear_of_stems = [&](double x, double z, double ax, double az, double half, double gap, Stratum last) {
        const double rx = std::abs(ax) * half + gap, rz = std::abs(az) * half + gap;
        if (x - rx < node.origin.x || x + rx >= node.origin.x + size || z - rz < node.origin.z || z + rz >= node.origin.z + size) return false;
        const auto tile_of = [](double v) { return static_cast<std::size_t>(v / kGrowthTile); };
        for (std::size_t j = tile_of(z - rz - node.origin.z); j <= tile_of(z + rz - node.origin.z); ++j)
            for (std::size_t i = tile_of(x - rx - node.origin.x); i <= tile_of(x + rx - node.origin.x); ++i)
                for (const auto& p : grown[j * static_cast<std::size_t>(tiles) + i].plants) {
                    if (kSpeciesForm[p.species].stratum > last) break; // sorted by stratum
                    const double along = std::clamp((p.x - x) * ax + (p.z - z) * az, -half, half);
                    if (std::hypot(p.x - x - ax * along, p.z - z - az * along) < gap) return false;
                }
        return true;
    };
    if (level == 2) {
        // Boulders: fresh ones on scree and bare rock, mossy ones where water and shade reach them.
        lattice(23.0, 701u, [&](double x, double z, std::uint32_t h) {
            const auto s = sample(x, z, overrides);
            const double density = 0.30 * s.biome[0] + 0.10 * s.biome[1] + 0.30 * s.biome[2] + 0.18 * s.biome[4] + 0.45 * s.splat[kScree] + 0.15 * s.splat[kRock];
            if (s.road_distance < 9.0f || unit(mix(h + 31u)) > density || kept_clear(x, z)) return;
            const double big = std::pow(unit(mix(h + 32u)), 3.0);
            const bool mossy = s.splat[kMoss] > 0.35f;
            if (built_on(x, s.height, z) || !clear_of_stems(x, z, 1.0, 0.0, 0.0, 0.3 + (mossy ? 1.3 * (0.7 + 0.9 * big) : 0.75 * (1.2 + 3.8 * big)), Stratum::Shrub)) return;
            if (mossy) {
                const auto k = static_cast<float>(0.7 + 0.9 * big);
                prop(h & 64u ? kPropErratic : kPropShelf, {x, s.height - 0.12 * k, z}, unit(h) * 6.28, {k, k, k}, 5, 10);
                return;
            }
            const auto k = static_cast<float>(1.2 + 3.8 * big);
            prop(static_cast<PropMesh>(kPropRockA + h % 3u), {x, s.height - 0.25 * k, z}, unit(h) * 6.28, {k, k * 0.85f, k * 1.1f}, 5, 9);
        });
    }
    if (level == 1) {
        // Fallen and standing dead wood in old stands. Logs lie along the contour, clear of living stems.
        lattice(19.0, 751u, [&](double x, double z, std::uint32_t h) {
            const auto s = sample(x, z, overrides);
            if (s.road_distance < 11.0f || s.splat[kSnow] > 0.3f || kept_clear(x, z) || unit(mix(h + 61u)) >= mask(x, z, 1.0) * 0.55 * smooth(0.35, 0.8, s.cover) * (s.biome[1] + 0.3 * s.biome[2])) return;
            const double gx = (height(x + 2.0, z, overrides) - height(x - 2.0, z, overrides)) * 0.25, gz = (height(x, z + 2.0, overrides) - height(x, z - 2.0, overrides)) * 0.25;
            const double slope = std::hypot(gx, gz), pick = unit(mix(h + 62u));
            if (slope > 0.6) return;
            const bool standing = pick < 0.22;
            const double yaw = slope > 0.08 ? std::atan2(gx, gz) : unit(h) * 6.28; // local X runs along (cos yaw, -sin yaw)
            const double ax = std::cos(yaw), az = -std::sin(yaw), half = standing ? 0.0 : 3.0;
            if (!clear_of_stems(x, z, ax, az, half, standing ? 2.0 : 1.3, Stratum::SubCanopy)) return;
            const auto k = static_cast<float>(0.8 + 0.45 * unit(mix(h + 63u)));
            const double end = 0.5 * (height(x + 2.2 * ax, z + 2.2 * az, overrides) + height(x - 2.2 * ax, z - 2.2 * az, overrides));
            prop(standing ? kPropSnag : pick < 0.62 ? kPropNurseLog : kPropSplitLog, {x, std::min(s.height, end) - 0.10 * k, z}, yaw, {k, k, k}, 2, 10);
        });
    }
    if (level == 0) {
        const auto& tile = grown.front();
        lattice(6.5, 801u, [&](double x, double z, std::uint32_t h) {
            const auto s = sample(x, z, overrides);
            const double density = 0.16 * s.biome[0] + 0.06 * s.biome[1] + 0.12 * s.biome[2] + 0.10 * s.biome[4] + 0.02 + 0.40 * s.splat[kScree] + 0.20 * s.splat[kMud];
            if (s.road_distance < 5.5f || s.splat[kPaved] > 0.4f || unit(mix(h + 41u)) > density) return;
            if (s.splat[kScree] + s.splat[kMoss] > 0.5f && h & 128u) {
                const auto k = static_cast<float>(0.7 + 0.6 * unit(mix(h + 42u)));
                prop(kPropScree, {x, s.height - 0.06 * k, z}, unit(h) * 6.28, {k, k, k}, 5, 10);
                return;
            }
            const auto k = static_cast<float>(0.25 + 0.75 * std::pow(unit(mix(h + 42u)), 2.0));
            prop(static_cast<PropMesh>(kPropRockA + h % 3u), {x, s.height - 0.2 * k, z}, unit(h) * 6.28, {k, k * 0.8f, k * 1.15f}, 5, 9);
        });
        lattice(0.9, 901u, [&](double x, double z, std::uint32_t h) {
            const double roll = unit(mix(h + 51u)), light = tile.light_at(x, z);
            const auto s = sample(x, z, overrides);
            if (s.height < 1.5 || s.road_distance < 5.0f) return;
            double density = s.splat[kGrass] * (0.85 - 0.35 * s.splat[kDirt]) * (1.0 - s.splat[kMud]) * (1.0 - s.splat[kScree]) * smooth(0.10, 0.60, light);
            const double slope = sites[static_cast<std::size_t>((z - node.origin.z + kGrowthApron) / kGrowthLattice + 0.5) * kGrowthSide + static_cast<std::size_t>((x - node.origin.x + kGrowthApron) / kGrowthLattice + 0.5)].slope;
            density = mask(x, z, density * verge(s.splat[kPaved]) * (1.0 - s.splat[kSnow]) * smooth(1.25, 0.80, slope));
            if (roll >= density) return;
            plant(kFoliageGrass, {x, s.height - 0.04, z}, h, 0.55 + 0.60 * unit(mix(h + 52u)), {0.5f, static_cast<float>(smooth(0.145, 0.120, s.moisture)), 0.0f, 0.0f});
        });
    }
}

std::vector<render::GpuTriangle> make_prop_mesh(PropMesh mesh) {
    using namespace render;
    if (mesh == kPropRoof) return make_pagoda_roof_tier(8.6f, 2.35f, 24, 12);
    // Sculpted sources live in assets/world; null entries are procedural.
    static constexpr const char* kSculpted[kPropMeshCount] = {
        nullptr, "pillar", "wall", "bridge", "lantern", "pier", "rock_strata", "rock_boulder", "rock_shard", nullptr, "facade",
        "parapet", "gate", "shrine", "finial", "sekisho", "ichirizuka", "dohyo", "joyato", "ishigaki", "ishigaki_corner",
        "nurse_log", "split_log", "snag", "erratic", "shelf", "scree"};
    if (mesh < kPropMeshCount && kSculpted[mesh]) return decode_prop(embedded_props(), kSculpted[mesh]).value_or(std::vector<GpuTriangle>{});
    std::vector<GpuTriangle> tris;
    auto quad = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
        const Vec3 n = math::normalize(math::cross(b - a, c - a));
        tris.push_back(geom::make_gpu_tri(a, b, c, n, n, n, 0, 0, 1, 0, 1, 1));
        tris.push_back(geom::make_gpu_tri(a, c, d, n, n, n, 0, 0, 1, 1, 0, 1));
    };
    auto box = [&](Vec3 lo, Vec3 hi) {
        quad({lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z});
        quad({hi.x, lo.y, lo.z}, {lo.x, lo.y, lo.z}, {lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z});
        quad({hi.x, lo.y, hi.z}, {hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z});
        quad({lo.x, lo.y, lo.z}, {lo.x, lo.y, hi.z}, {lo.x, hi.y, hi.z}, {lo.x, hi.y, lo.z});
        quad({lo.x, hi.y, hi.z}, {hi.x, hi.y, hi.z}, {hi.x, hi.y, lo.z}, {lo.x, hi.y, lo.z});
        quad({lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {lo.x, lo.y, hi.z});
    };
    if (mesh == kPropPlatform) { // unit footprint, top at y = 0, stepped edge
        box({-0.5f, -1.0f, -0.5f}, {0.5f, -0.22f, 0.5f});
        box({-0.53f, -0.22f, -0.53f}, {0.53f, 0.0f, 0.53f});
        return tris;
    }
    return {}; // corrupt or unknown: the renderer refuses to start without its props
}
} // namespace sage2::world
