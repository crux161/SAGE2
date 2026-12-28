// SPDX-License-Identifier: Apache-2.0
#include "city.hpp"
#include "generator.hpp"
#include "noise.hpp"
#include <array>
#include <map>
#include <tuple>

namespace sage2::world {
namespace {
using namespace noise;
constexpr double kTau = 6.28318530717958647692;
constexpr double kWallLevel = 6.45; // terraces the city wall stands above
struct P2 { double x{}, z{}; };

// A line of equal terrace level with the higher ground to its left; `out` points down the hill.
struct Contour {
    std::vector<P2> points; // a closed one ends where it starts
    std::vector<double> at; // arc length
    bool closed{};
    [[nodiscard]] double length() const noexcept { return at.empty() ? 0.0 : at.back(); }
    [[nodiscard]] P2 point(double s) const noexcept {
        s = closed ? s - std::floor(s / length()) * length() : std::clamp(s, 0.0, length());
        const auto i = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(std::upper_bound(at.begin(), at.end(), s) - at.begin(), 1, static_cast<std::ptrdiff_t>(at.size()) - 1));
        const double u = (s - at[i - 1]) / std::max(at[i] - at[i - 1], 1e-9);
        return {lerp(points[i - 1].x, points[i].x, u), lerp(points[i - 1].z, points[i].z, u)};
    }
    [[nodiscard]] P2 out(double s, double reach) const noexcept {
        const P2 a = point(s - reach), b = point(s + reach);
        const double dx = b.x - a.x, dz = b.z - a.z, d = std::max(std::hypot(dx, dz), 1e-9);
        return {dz / d, -dx / d};
    }
};
// Marching squares over the terrace level.
struct LevelMap {
    static constexpr double kStep = 8.0;
    static constexpr int kW = 251, kH = 211;
    double x0{kCityX - kStep * (kW / 2)}, z0{kCityZ - kStep * (kH / 2)};
    std::vector<double> v;
    explicit LevelMap(const Generator& g) : v(std::size_t{kW} * kH) {
        BiomeProgram::Lane in[2], out;
        for (int j = 0; j < kH; ++j) for (int i = 0; i < kW; i += static_cast<int>(BiomeProgram::kLanes)) {
            const auto n = std::min<std::size_t>(BiomeProgram::kLanes, static_cast<std::size_t>(kW - i));
            for (std::size_t k = 0; k < n; ++k) { in[0][k] = x0 + (i + static_cast<double>(k)) * kStep; in[1][k] = z0 + j * kStep; }
            g.biomes().city.run(in, &out, n, g.noise_seed());
            for (std::size_t k = 0; k < n; ++k) v[index(i + static_cast<int>(k), j)] = std::isfinite(out[k]) ? out[k] : 0.0;
        }
    }
    [[nodiscard]] static std::size_t index(int i, int j) noexcept { return static_cast<std::size_t>(j) * kW + static_cast<std::size_t>(i); }
    [[nodiscard]] double level(double x, double z) const noexcept {
        const double a = std::clamp((x - x0) / kStep, 0.0, kW - 1.001), b = std::clamp((z - z0) / kStep, 0.0, kH - 1.001);
        const int i = static_cast<int>(a), j = static_cast<int>(b);
        return lerp(lerp(v[index(i, j)], v[index(i + 1, j)], a - i), lerp(v[index(i, j + 1)], v[index(i + 1, j + 1)], a - i), b - j);
    }
    [[nodiscard]] std::vector<Contour> trace(double level) const {
        // An edge between two samples is named by its first sample, twice, plus one if it runs along z.
        std::map<std::size_t, std::size_t> next;
        std::map<std::size_t, P2> where;
        const auto cross = [&](int i, int j, bool along_z) {
            const std::size_t id = index(i, j) * 2 + along_z;
            const double a = v[index(i, j)], b = along_z ? v[index(i, j + 1)] : v[index(i + 1, j)], u = (level - a) / (b - a);
            where[id] = {x0 + (i + (along_z ? 0.0 : u)) * kStep, z0 + (j + (along_z ? u : 0.0)) * kStep};
            return id;
        };
        for (int j = 0; j + 1 < kH; ++j) for (int i = 0; i + 1 < kW; ++i) {
            const double c[4]{v[index(i, j)], v[index(i + 1, j)], v[index(i + 1, j + 1)], v[index(i, j + 1)]};
            unsigned m = 0;
            for (unsigned k = 0; k < 4; ++k) m |= static_cast<unsigned>(c[k] >= level) << k;
            if (m == 0 || m == 15) continue;
            const auto edge = [&](unsigned k) { return k == 0 ? cross(i, j, false) : k == 1 ? cross(i + 1, j, true) : k == 2 ? cross(i, j + 1, false) : cross(i, j, true); };
            // Side k joins corners k and k + 1. A line enters where the ground drops along the round trip and leaves where it rises.
            unsigned in[2]{}, out[2]{}, n = 0, o = 0;
            for (unsigned k = 0; k < 4; ++k) {
                const bool a = m >> k & 1u, b = m >> ((k + 1) & 3u) & 1u;
                if (a && !b) in[n++] = k;
                if (!a && b) out[o++] = k;
            }
            const bool joined = n == 2 && (c[0] + c[1] + c[2] + c[3]) * 0.25 >= level; // a saddle: is its middle high?
            for (unsigned k = 0; k < n; ++k) next[edge(in[k])] = edge(n == 1 ? out[0] : joined ? (out[0] == ((in[k] + 1) & 3u) ? out[0] : out[1]) : (out[0] == ((in[k] + 3) & 3u) ? out[0] : out[1]));
        }
        std::vector<Contour> lines;
        const auto follow = [&](std::size_t from) {
            Contour c;
            for (std::size_t e = from;;) {
                const P2 p = where.at(e);
                if (c.points.empty() || std::hypot(p.x - c.points.back().x, p.z - c.points.back().z) > 0.05) c.points.push_back(p);
                const auto it = next.find(e);
                if (it == next.end()) break;
                e = it->second; next.erase(it);
                if (e == from) { c.closed = true; c.points.push_back(c.points.front()); break; }
            }
            c.at.push_back(0.0);
            for (std::size_t k = 1; k < c.points.size(); ++k) c.at.push_back(c.at.back() + std::hypot(c.points[k].x - c.points[k - 1].x, c.points[k].z - c.points[k - 1].z));
            if (c.points.size() > 2 && c.length() > 60.0) lines.push_back(std::move(c));
        };
        std::map<std::size_t, bool> entered;
        for (const auto& [a, b] : next) entered[b] = true;
        std::vector<std::size_t> open;
        for (const auto& [a, b] : next) if (!entered.contains(a)) open.push_back(a);
        for (const auto e : open) follow(e);
        while (!next.empty()) follow(next.begin()->first);
        return lines;
    }
};

struct House { PropMesh mesh; double width, depth, skirt; std::uint32_t palette; };
constexpr std::array<House, 12> kHouses{{{kPropKeep, 12, 12, 6.0, 2}, {kPropWaterTower, 8, 8, 5.0, 3}, {kPropMarket, 12, 8, 2.0, 3}, {kPropHoistDepot, 10, 8, 6.0, 3},
    {kPropShopfront, 4, 8, 1.2, 3}, {kPropGranary, 8, 6, 4.0, 2}, {kPropRowHouse, 4, 6, 1.2, 3}, {kPropTenement, 8, 6, 1.6, 3}, {kPropCourtyard, 10, 10, 1.6, 2},
    {kPropSlopeHouse, 6, 6, 6.0, 2}, {kPropDuplex, 8, 8, 6.0, 2}, {kPropStiltHouse, 6, 6, 6.0, 2}}};
// How often each stands where.                     keep tower market hoist shop granary row tenement court slope duplex stilt
constexpr std::array<double, 12> kCitadelMix{        3.0, 0.4,  0.0,   0.4,  0.0, 2.5,    0.0, 0.8,    4.0,  0.0,  1.2,   0.0};
constexpr std::array<double, 12> kTownMix{           0.5, 0.6,  0.5,   0.8,  2.0, 1.4,    4.0, 3.0,    1.2,  0.8,  1.0,   0.4};
constexpr std::array<double, 12> kStreetMix{         0.1, 0.0,  1.6,   0.0,  5.0, 0.8,    1.8, 1.4,    0.0,  0.0,  0.0,   0.0};
constexpr std::array<double, 12> kOutskirtsMix{      0.0, 0.3,  0.2,   0.3,  0.6, 1.8,    3.0, 0.4,    1.4,  1.0,  0.8,   0.5};
constexpr std::array<double, 12> kSlopeMix{          0.0, 0.0,  0.0,   0.0,  0.0, 0.0,    0.0, 0.0,    0.0,  2.0,  1.4,   2.0};
std::size_t pick(const std::array<double, 12>& mix, double u) noexcept {
    double sum = 0.0;
    for (const double w : mix) sum += w;
    u *= sum;
    for (std::size_t i = 0; i < mix.size(); ++i) if ((u -= mix[i]) < 0.0) return i;
    return 0;
}

class Planner {
public:
    explicit Planner(const Generator& g) : g_{g}, map_{g} {}
    std::vector<CityPiece> run() {
        for (int k = 1; k <= 24; ++k) lips_.push_back(map_.trace(k));
        gates_and_wall();
        summit();
        stairs();
        retaining_walls();
        pagodas();
        street();
        rows();
        slopes();
        lamps_and_trees();
        std::erase_if(out_, [](const CityPiece& p) { return std::hypot(p.x - kCityX, p.z - kCityZ) > CityPlan::kReach - CityPlan::kLargest; });
        std::sort(out_.begin(), out_.end(), [](const auto& a, const auto& b) { return std::tie(a.x, a.z, a.mesh) < std::tie(b.x, b.z, b.mesh); });
        return std::move(out_);
    }

private:
    static constexpr double kCell = 48.0;
    using CellKey = std::pair<int, int>;
    [[nodiscard]] double chance(std::uint32_t salt, double a, double b = 0.0) const noexcept {
        return unit(hash_cell(g_.noise_seed() + salt, static_cast<std::int32_t>(std::lround(a * 4.0)), 0, static_cast<std::int32_t>(std::lround(b * 4.0))));
    }
    [[nodiscard]] double ground(double x, double z) const { return g_.height(x, z, none_); }
    [[nodiscard]] bool in_city(double x, double z) const noexcept { return g_.biome_weights(x, z)[SAGE2_BIOME_CITY] > 0.7f; }
    [[nodiscard]] double river(double x, double z) const noexcept { return g_.rivers().at(x, z).edge; }

    // Separating axes of two upright boxes, the first grown by `side` and, in front only, by `front`.
    [[nodiscard]] static bool apart(CityPiece a, CityPiece b, double side, double front) noexcept {
        for (auto* p : {&a, &b}) if (p->footing == CityPiece::Retaining) { // stands outside its line, all but the walk on top
            const double back = 1.2, hz = 0.5 * (p->hz + back), ahead = p->hz - hz;
            p->x += std::sin(p->yaw) * ahead; p->z += std::cos(p->yaw) * ahead; p->hz = hz;
        }
        const double ca = std::cos(a.yaw), sa = std::sin(a.yaw), cb = std::cos(b.yaw), sb = std::sin(b.yaw);
        const double hx = a.hx + side, hz = a.hz + 0.5 * front;
        const double dx = b.x - a.x - sa * 0.5 * front, dz = b.z - a.z - ca * 0.5 * front;
        const double cd = std::abs(ca * cb + sa * sb), sd = std::abs(sa * cb - ca * sb);
        return std::abs(dx * ca - dz * sa) > hx + b.hx * cd + b.hz * sd || std::abs(dx * sa + dz * ca) > hz + b.hx * sd + b.hz * cd ||
               std::abs(dx * cb - dz * sb) > b.hx + hx * cd + hz * sd || std::abs(dx * sb + dz * cb) > b.hz + hx * sd + hz * cd;
    }
    [[nodiscard]] bool free(const CityPiece& p, double side, double front) const {
        const double r = std::hypot(p.hx + side, p.hz + front);
        for (int j = cell(p.z - r); j <= cell(p.z + r); ++j) for (int i = cell(p.x - r); i <= cell(p.x + r); ++i)
            if (const auto it = taken_.find({i, j}); it != taken_.end()) for (const auto k : it->second) if (!apart(p, out_[k], side, front)) return false;
        return true;
    }
    [[nodiscard]] static int cell(double v) noexcept { return static_cast<int>(std::floor(v / kCell)); }
    void add(CityPiece p) {
        p.seed = hash_cell(g_.noise_seed() + 977u, static_cast<std::int32_t>(p.x * 4.0), 1, static_cast<std::int32_t>(p.z * 4.0)) & 1023u;
        const double r = std::hypot(p.hx, p.hz);
        const auto k = static_cast<std::uint32_t>(out_.size());
        for (int j = cell(p.z - r); j <= cell(p.z + r); ++j) for (int i = cell(p.x - r); i <= cell(p.x + r); ++i) taken_[{i, j}].push_back(k);
        out_.push_back(p);
    }
    // Off the road and out of the gorge, clear of the shrines beside the road.
    [[nodiscard]] bool dry(const CityPiece& p, double from_road, double from_river) const {
        for (const double u : {-1.0, 0.0, 1.0}) for (const double v : {-1.0, 0.0, 1.0}) {
            const double c = std::cos(p.yaw), s = std::sin(p.yaw), a = u * p.hx, b = v * p.hz, x = p.x + c * a + s * b, z = p.z - s * a + c * b;
            if (g_.road_distance(x, z) < from_road || river(x, z) < from_river || g_.kept_clear(x, z)) return false;
        }
        return in_city(p.x, p.z);
    }
    bool build(const CityPiece& p, double side, double front, double from_road = 11.0) {
        if (!free(p, side, front) || !dry(p, from_road, 12.0)) return false;
        const auto at = CityPlan::settle(p, g_, none_);
        if (!at.built || at.p.y < 6.0) return false;
        add(p);
        return true;
    }
    [[nodiscard]] static CityPiece house(std::size_t kind, double x, double z, double yaw, double size) {
        const auto& h = kHouses[kind];
        CityPiece p{CityPiece::Floor, h.mesh, x, z, yaw, 0.5 * h.width * size, 0.5 * h.depth * size, size, size, size};
        p.palette = h.palette;
        return p;
    }

    // Tier 1: the palace on the summit, spires beside it.
    void summit() {
        const Contour* top = nullptr;
        for (const auto& lines : lips_) for (const auto& c : lines) if (c.closed && c.length() > 170.0) top = &c;
        if (!top) return;
        P2 mid{};
        for (std::size_t i = 1; i < top->points.size(); ++i) { mid.x += top->points[i].x; mid.z += top->points[i].z; }
        mid.x /= static_cast<double>(top->points.size() - 1); mid.z /= static_cast<double>(top->points.size() - 1);
        summit_ = mid;
        CityPiece p{CityPiece::Floor, kPropPalace, mid.x, mid.z, 0.0, 16.0, 16.0};
        p.palette = 2;
        for (const double size : {1.25, 1.1, 1.0, 0.85}) { p.sx = p.sy = p.sz = size; p.hx = p.hz = 16.0 * size; if (build(p, 2.0, 4.0)) break; }
        for (const double side : {-1.0, 1.0}) for (const double off : {38.0, 34.0, 44.0, 52.0}) {
            CityPiece t{CityPiece::Floor, kPropSpireTower, mid.x + side * off, mid.z + 6.0, 0.0, 8.0, 8.0};
            t.palette = 2;
            if (build(t, 1.0, 2.0)) break;
        }
    }
    // Gates where the road crosses the wall's level, and the wall between them, open where the gorge guards the city.
    void gates_and_wall() {
        const auto& route = g_.route();
        struct Anchor { P2 p; bool used{}; };
        std::vector<Anchor> anchors;
        const auto level = [&](std::size_t i) { return map_.level(route.points[i].x, route.points[i].z); };
        std::vector<std::pair<std::size_t, bool>> crossings;
        for (std::size_t i = 8; i + 9 < route.points.size(); ++i) {
            const bool in = level(i + 1) >= kWallLevel;
            if ((level(i) >= kWallLevel) == in || !in_city(route.points[i].x, route.points[i].z)) continue;
            crossings.emplace_back(i, in);
        }
        for (const auto& [at, entering] : crossings) {
            for (std::ptrdiff_t off = 0; off < 80; ++off) { // the nearest place where the road lies on the ground
                const auto i = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(at) + (off % 2 ? off / 2 + 1 : -off / 2), 0, static_cast<std::ptrdiff_t>(route.points.size()) - 9));
                bool level_road = i > 8;
                for (std::size_t k = i - std::min<std::size_t>(i, 5); k <= i + 5; ++k) level_road = level_road && !g_.on_bridge(k);
                const auto& a = route.points[i];
                if (!level_road || g_.kept_clear(a.x, a.z)) continue;
                const auto t = route.tangents[i];
                const double d = std::max(std::hypot(double{t.x}, double{t.z}), 1e-6), ox = (entering ? -t.x : t.x) / d, oz = (entering ? -t.z : t.z) / d;
                CityPiece p{CityPiece::Gate, kPropCityGate, a.x, a.z, std::atan2(ox, oz), 21.6, 9.0, 1.35, 1.0, 1.0};
                p.height = a.y; p.palette = 2;
                add(p); openings_.push_back(p);
                // Beside the gate, or a little up or down the road where the ground is too steep there.
                for (const double side : {-1.0, 1.0}) for (const double along : {0.0, 7.0, -7.0, 14.0, -14.0})
                    if (const P2 b{a.x + side * oz * 29.0 + along * ox, a.z - side * ox * 29.0 + along * oz}; bastion(b, {b.x + ox, b.z + oz})) { anchors.push_back({b}); break; }
                break;
            }
        }
        for (const auto& c : map_.trace(kWallLevel)) {
            constexpr double step = 4.0;
            const auto n = static_cast<std::size_t>(c.length() / step);
            std::vector<std::uint8_t> open(n);
            for (std::size_t i = 0; i < n; ++i) {
                const P2 p = c.point((static_cast<double>(i) + 0.5) * step);
                open[i] = !in_city(p.x, p.z) || river(p.x, p.z) < 66.0 || g_.road_distance(p.x, p.z) < 34.0;
            }
            for (const auto& [first, count] : runs(open, c.closed)) {
                if (static_cast<double>(count) * step < 60.0) continue;
                const double from = static_cast<double>(first) * step, length = static_cast<double>(count) * step;
                const auto parts = static_cast<std::size_t>(std::max(2.0, std::round(length / 31.0)));
                std::vector<P2> nodes;
                for (std::size_t k = 0; k <= parts; ++k) nodes.push_back(c.point(from + length * static_cast<double>(k) / static_cast<double>(parts)));
                // A run that ends at the road joins the tower beside the gate.
                const auto join = [&](P2 end, bool front) {
                    Anchor* best = nullptr;
                    for (auto& a : anchors) if (!a.used && std::hypot(a.p.x - end.x, a.p.z - end.z) < 58.0 && (!best || std::hypot(a.p.x - end.x, a.p.z - end.z) < std::hypot(best->p.x - end.x, best->p.z - end.z))) best = &a;
                    if (!best) return;
                    best->used = true;
                    const double d = std::hypot(best->p.x - end.x, best->p.z - end.z);
                    if (front) { if (d < 20.0) nodes.front() = best->p; else nodes.insert(nodes.begin(), best->p); }
                    else if (d < 20.0) nodes.back() = best->p; else nodes.push_back(best->p);
                };
                join(nodes.front(), true); join(nodes.back(), false);
                const std::size_t last = nodes.size() - 1;
                const auto turn = [&](std::size_t k) { // half the bend at a node
                    if (k == 0 || k == last) return 0.0;
                    const double a = std::atan2(nodes[k].x - nodes[k - 1].x, nodes[k].z - nodes[k - 1].z), b = std::atan2(nodes[k + 1].x - nodes[k].x, nodes[k + 1].z - nodes[k].z);
                    return 0.5 * std::abs(std::remainder(b - a, kTau));
                };
                for (std::size_t k = 0; k <= last; ++k) if (k == 0 || k == last || k % 5 == 0 || turn(k) > 0.22) {
                    const P2 &a = nodes[k ? k - 1 : 0], &b = nodes[k ? k : 1];
                    bastion(nodes[k], {nodes[k].x + (b.z - a.z), nodes[k].z - (b.x - a.x)});
                }
                for (std::size_t k = 0; k < last; ++k) {
                    const double dx = nodes[k + 1].x - nodes[k].x, dz = nodes[k + 1].z - nodes[k].z, d = std::hypot(dx, dz);
                    // Neighbours overlap by what the bend would open on the outside.
                    const double a = 6.3 * std::tan(std::min(turn(k), 0.5)), b = 6.3 * std::tan(std::min(turn(k + 1), 0.5)), shift = 0.5 * (b - a);
                    CityPiece p{CityPiece::Curtain, kPropCurtain, 0.5 * (nodes[k].x + nodes[k + 1].x) + dx / d * shift, 0.5 * (nodes[k].z + nodes[k + 1].z) + dz / d * shift, std::atan2(dz, -dx), 0.5 * (d + a + b), 6.2};
                    p.sx = (d + a + b) / 32.0; p.palette = 2; // up the hill lies to the left, so the front looks to the right
                    if (g_.road_distance(p.x, p.z) > 16.0 && CityPlan::settle(p, g_, none_).built) add(p);
                }
            }
        }
    }
    bool bastion(P2 p, P2 toward) {
        for (const auto& o : out_) if (o.mesh == kPropBastion && std::hypot(o.x - p.x, o.z - p.z) < 26.0) return true;
        CityPiece b{CityPiece::Curtain, kPropBastion, p.x, p.z, std::atan2(toward.x - p.x, toward.z - p.z), 12.0, 12.0};
        b.palette = 2;
        if (!CityPlan::settle(b, g_, none_).built) return false;
        add(b);
        return true;
    }
    // Runs of zeros, as (first, count). In a ring a run may pass its end.
    static std::vector<std::pair<std::size_t, std::size_t>> runs(const std::vector<std::uint8_t>& closed, bool ring) {
        std::vector<std::pair<std::size_t, std::size_t>> out;
        const std::size_t n = closed.size();
        const auto wall = std::find(closed.begin(), closed.end(), std::uint8_t{1});
        if (wall == closed.end()) { if (n) out.emplace_back(0, n); return out; }
        const std::size_t start = ring ? static_cast<std::size_t>(wall - closed.begin()) : 0;
        for (std::size_t i = 0; i < n;) {
            if (closed[(start + i) % n]) { ++i; continue; }
            const std::size_t first = i;
            while (i < n && !closed[(start + i) % n]) ++i;
            out.emplace_back((start + first) % n, i - first);
        }
        return out;
    }
    // Grand stairs on axes from the summit, where the terrace below is deep enough.
    void stairs() {
        for (std::size_t k = 0; k < lips_.size(); ++k) for (std::size_t axis = 0; axis < 6; ++axis) {
            if (k < 5 && axis % 2) continue;
            const double angle = kTau * (static_cast<double>(axis) + 0.5 * (chance(961u, static_cast<double>(axis)) - 0.5)) / 6.0, ax = std::sin(angle), az = std::cos(angle);
            const Contour* line = nullptr;
            double nearest = 0.15, at = 0.0;
            for (const auto& c : lips_[k]) for (double s = 0.0; s < c.length(); s += 4.0) {
                const P2 p = c.point(s);
                const double dx = p.x - summit_.x, dz = p.z - summit_.z, off = 1.0 - (dx * ax + dz * az) / std::max(std::hypot(dx, dz), 1.0);
                if (off < nearest) nearest = off, at = s, line = &c;
            }
            if (!line) continue;
            for (const double slide : {0.0, 12.0, -12.0, 24.0, -24.0, 36.0, -36.0}) {
                const P2 lip = line->point(at + slide), out = line->out(at + slide, 8.0);
                bool done = false;
                for (const double sz : {1.0, 0.9, 0.8, 0.7}) {
                    CityPiece p{CityPiece::Stair, kPropGrandStair, lip.x + out.x * 20.0 * sz, lip.z + out.z * 20.0 * sz, std::atan2(out.x, out.z), 9.4, 20.0 * sz, 1.0, 1.0, sz};
                    p.palette = 5;
                    if (!free(p, 1.0, 5.0) || !dry(p, 12.0, 40.0) || !CityPlan::settle(p, g_, none_).built) continue;
                    add(p); openings_.push_back(p); done = true;
                    break;
                }
                if (done) break;
            }
        }
    }
    void retaining_walls() {
        constexpr double step = 2.0;
        for (const auto& lines : lips_) for (const auto& c : lines) {
            const auto n = static_cast<std::size_t>(c.length() / step);
            std::vector<std::uint8_t> open(n);
            for (std::size_t i = 0; i < n; ++i) {
                const double s = (static_cast<double>(i) + 0.5) * step;
                const P2 p = c.point(s), o = c.out(s, 4.0);
                bool stop = !in_city(p.x, p.z) || river(p.x, p.z) < 58.0 || g_.road_distance(p.x, p.z) < 13.0;
                if (!stop) for (const auto& b : openings_) stop = stop || CityPlan::covers(b, p.x + 0.5 * o.x, p.z + 0.5 * o.z, b.footing == CityPiece::Stair ? -2.5 : 1.0);
                open[i] = stop || ground(p.x - 3.0 * o.x, p.z - 3.0 * o.z) - ground(p.x + 7.0 * o.x, p.z + 7.0 * o.z) < 5.0;
            }
            for (const auto& [first, count] : runs(open, c.closed)) {
                const double from = static_cast<double>(first) * step, length = static_cast<double>(count) * step;
                if (length < 7.0) continue;
                const auto parts = static_cast<std::size_t>(std::max(1.0, std::round(length / 8.0)));
                for (std::size_t k = 0; k < parts; ++k) {
                    const P2 a = c.point(from + length * static_cast<double>(k) / static_cast<double>(parts)), b = c.point(from + length * static_cast<double>(k + 1) / static_cast<double>(parts));
                    const double dx = b.x - a.x, dz = b.z - a.z, d = std::hypot(dx, dz);
                    if (d < 3.0) continue;
                    CityPiece p{CityPiece::Retaining, kPropTerraceWall, 0.5 * (a.x + b.x), 0.5 * (a.z + b.z), std::atan2(dz, -dx), 0.5 * d, 6.4};
                    p.sx = d / 8.0 * 1.01; p.palette = 5;
                    if (CityPlan::settle(p, g_, none_).built) add(p);
                }
            }
        }
    }
    // Pairs of tall pagodas with a bridge between them stand out of the roofs here and there.
    void pagodas() {
        for (std::size_t k = 6; k < std::min<std::size_t>(lips_.size(), 11); ++k) for (const auto& c : lips_[k]) {
            for (double s = 500.0 * chance(971u, static_cast<double>(k)); s + 40.0 < c.length(); s += 620.0 + 500.0 * chance(972u, s, static_cast<double>(k))) {
                const double width = 9.5 + 6.0 * chance(973u, s, static_cast<double>(k)), off = 6.0 + 0.5 * width;
                const P2 o = c.out(s + 14.0, 14.0);
                const auto storeys = static_cast<std::uint32_t>(3.0 + 5.0 * chance(974u, s, static_cast<double>(k)));
                for (const double at : {s, s + 28.0}) {
                    const P2 p = c.point(at);
                    CityPiece t{CityPiece::Tower, kPropFacade, p.x - o.x * off, p.z - o.z * off, std::atan2(o.x, o.z), 0.36 * width + 0.6, 0.36 * width + 0.6, width, 1.0, width};
                    t.storeys = storeys; t.palette = chance(975u, s) < 0.4 ? 3u : 1u;
                    build(t, 1.5, 2.0, 16.0);
                }
            }
        }
    }
    // Shops along the road, their fronts where its walls would stand.
    void street() {
        const auto& route = g_.route();
        for (const double side : {-1.0, 1.0}) {
            double next = 0.0, s = 0.0;
            for (std::size_t i = 1; i < route.points.size(); ++i) {
                const auto &a = route.points[i], &b = route.points[i - 1];
                s += std::hypot(double{a.x} - b.x, double{a.z} - b.z);
                if (s < next || std::abs(a.x - kCityX) > 700.0) continue;
                const std::size_t kind = pick(kStreetMix, chance(981u, s, side));
                const auto& h = kHouses[kind];
                const auto p = g_.beside(i, side * (9.4 + 0.5 * h.depth));
                next = s + 4.0;
                if (chance(982u, s, side) < 0.25) continue;
                if (build(house(kind, p.x, p.z, std::atan2(a.x - p.x, a.z - p.z), 1.0), 0.15, 0.0, 8.8)) next = s + h.width + (chance(983u, s) < 0.2 ? 4.0 : 0.4);
            }
        }
    }
    // Tier 2: two rows on every terrace, one behind the parapet and one against the wall above.
    void rows() {
        for (std::size_t k = 0; k < lips_.size(); ++k) for (int row = 0; row < 7; ++row) {
            const bool front = row != 1; // rows 2 and later fill deep terraces behind the first
            const auto line = front ? k : k + 1; // the back row follows the next lip from outside
            if (line >= lips_.size()) continue;
            const bool inside = k + 1 > static_cast<std::size_t>(kWallLevel), citadel = k >= 9;
            if (k + 1 == static_cast<std::size_t>(kWallLevel)) continue; // open ground before the wall
            for (const auto& c : lips_[line]) {
                for (double s = 0.0; s < c.length();) {
                    const double salt = static_cast<double>(7 * k) + row;
                    const P2 at = c.point(s);
                    const double crowd = noise2(at.x / 120.0, at.z / 120.0, g_.noise_seed() + 985u);
                    if (chance(986u, s, salt) > (inside ? (row > 1 ? 0.55 : 0.82) + 0.25 * crowd : (row > 1 ? 0.0 : 0.15) + 0.9 * crowd)) { s += inside ? 5.0 : 9.0; continue; }
                    const std::size_t kind = pick(!inside ? kOutskirtsMix : citadel ? kCitadelMix : kTownMix, chance(987u, s, salt));
                    const auto& h = kHouses[kind];
                    const double size = 1.0 + 0.15 * chance(988u, s, salt), middle = s + 0.5 * h.width * size;
                    const P2 p = c.point(middle), o = c.out(middle, 0.5 * h.width);
                    const double off = front ? -(4.0 + 0.5 * h.depth * size + 19.0 * std::max(row - 1, 0)) : 7.2 + 0.5 * h.depth * size;
                    const bool ok = (row < 2 || terrace(p.x + o.x * off, p.z + o.z * off) == k + 1) && build(house(kind, p.x + o.x * off, p.z + o.z * off, std::atan2(o.x, o.z), size), 0.15, front ? 0.0 : 3.0);
                    s += ok ? h.width * size + (chance(989u, s, salt) < 0.22 ? 3.5 : 0.35) : 3.0;
                }
            }
        }
    }
    [[nodiscard]] std::size_t terrace(double x, double z) const noexcept { return static_cast<std::size_t>(std::max(map_.level(x, z), 0.0)); }
    // Houses made for a hillside, below the lowest terrace.
    void slopes() {
        constexpr double pitch = 15.0;
        for (int j = -66; j <= 66; ++j) for (int i = -66; i <= 66; ++i) {
            const double x = kCityX + (i + 0.6 * chance(991u, i, j)) * pitch, z = kCityZ + (j + 0.6 * chance(992u, i, j)) * pitch;
            if (map_.level(x, z) > 0.8 || std::hypot(x - kCityX, z - kCityZ) > CityPlan::kReach - 30.0 || noise2(x / 150.0, z / 150.0, g_.noise_seed() + 993u) < 0.22 || chance(994u, i, j) < 0.3) continue;
            const double gx = (ground(x + 4.0, z) - ground(x - 4.0, z)) / 8.0, gz = (ground(x, z + 4.0) - ground(x, z - 4.0)) / 8.0, slope = std::hypot(gx, gz);
            if (slope < 0.12 || slope > 0.75) continue;
            build(house(pick(kSlopeMix, chance(995u, i, j)), x, z, std::atan2(-gx, -gz), 1.0), 1.0, 2.5, 14.0);
        }
    }
    // Tier 3: lamps behind the parapets, trees where nobody built.
    void lamps_and_trees() {
        for (std::size_t k = 5; k < lips_.size(); ++k) for (const auto& c : lips_[k]) for (double s = 6.0; s < c.length(); s += 4.0) {
            const P2 p = c.point(s), o = c.out(s, 4.0);
            const auto stand = [&](CityPiece t, double from_road) { if (free(t, 0.1, 0.0) && dry(t, from_road, 60.0)) add(t); };
            if (static_cast<int>(s) % 24 == 6) {
                CityPiece l{CityPiece::Lamp, kPropLantern, p.x - 2.6 * o.x, p.z - 2.6 * o.z, std::atan2(o.x, o.z), 0.9, 0.9, 1.4, 1.4, 1.4};
                l.palette = 2;
                stand(l, 9.0);
            }
            for (const double off : {-7.0, -14.0, -27.0, -41.0, -55.0, -69.0}) if (const double u = chance(997u, s, static_cast<double>(k) + off); u < 0.30 && terrace(p.x + o.x * off, p.z + o.z * off) == k + 1) {
                CityPiece t{CityPiece::Tree, u < 0.10 ? kFoliagePine : u < 0.20 ? kFoliageMaple : kFoliageBroadleaf, p.x + o.x * off, p.z + o.z * off, 0.0, 1.6, 1.6};
                t.height = 5.0 + 5.0 * chance(998u, s, off);
                stand(t, 11.0);
            }
        }
    }

    const Generator& g_;
    LevelMap map_;
    std::vector<Override> none_;
    std::vector<std::vector<Contour>> lips_; // by terrace: the edge that it ends at
    P2 summit_{kCityX, kCityZ};
    std::vector<CityPiece> out_, openings_; // openings: stairs and gates, where the retaining walls stop
    std::map<CellKey, std::vector<std::uint32_t>> taken_;
};
} // namespace

CityPlan::CityPlan(const Generator& g) : pieces_{Planner{g}.run()} {}

std::span<const CityPiece> CityPlan::between(double from, double to) const noexcept {
    const auto by_x = [](const CityPiece& p, double x) { return p.x < x; };
    const auto a = std::lower_bound(pieces_.begin(), pieces_.end(), from, by_x), b = std::lower_bound(a, pieces_.end(), to, by_x);
    return {pieces_.data() + (a - pieces_.begin()), static_cast<std::size_t>(b - a)};
}
bool CityPlan::covers(const CityPiece& p, double x, double z, double margin) noexcept {
    const double c = std::cos(p.yaw), s = std::sin(p.yaw), dx = x - p.x, dz = z - p.z, u = c * dx - s * dz, v = s * dx + c * dz;
    return std::abs(u) < p.hx + margin && v < p.hz + margin && v > (p.footing == CityPiece::Retaining ? -1.2 : -p.hz) - margin;
}
bool CityPlan::covers(double x, double z, double margin) const noexcept {
    for (const auto& p : between(x - kLargest - margin, x + kLargest + margin)) if (covers(p, x, z, margin)) return true;
    return false;
}
double CityPlan::skirt(std::uint32_t mesh) noexcept {
    for (const auto& h : kHouses) if (h.mesh == mesh) return h.skirt;
    return mesh == kPropPalace ? 6.0 : 8.0; // the citadel's other pieces
}

CitySite CityPlan::settle(const CityPiece& p, const Generator& g, const std::vector<Override>& overrides) {
    CitySite out;
    const double c = std::cos(p.yaw), s = std::sin(p.yaw);
    const auto at = [&](double u, double v) { return P2{p.x + c * u + s * v, p.z - s * u + c * v}; };
    const auto ground = [&](double u, double v) { const P2 q = at(u, v); return g.height(q.x, q.z, overrides); };
    out.p = {p.x, 0.0, p.z}; out.sy = p.sy;
    if (p.footing == CityPiece::Lamp || p.footing == CityPiece::Tree) {
        out.p.y = out.low = out.high = ground(0.0, 0.0); out.built = true;
        return out;
    }
    if (p.footing == CityPiece::Retaining) { // its middle is on the edge of the terrace
        const double a = ground(-p.hx, -3.0), b = ground(p.hx, -3.0);
        out.high = std::max(a, b); out.low = std::min(ground(-p.hx, 6.6), ground(p.hx, 6.6));
        out.p.y = 0.5 * (a + b); out.pitch = std::atan2(b - a, 2.0 * p.hx);
        out.built = std::min(a, b) - out.low > 3.0 && std::min(a - ground(-p.hx, 6.6), b - ground(p.hx, 6.6)) > 2.0 && out.high - out.low < 19.5 && std::abs(out.pitch) < 0.35;
        return out;
    }
    if (p.footing == CityPiece::Stair) {
        out.high = ground(0.0, -p.hz - 2.5); out.low = ground(0.0, p.hz + 1.5);
        out.sy = (out.high - out.low) / 16.0;
        out.p.y = out.low;
        out.built = out.sy > 0.7 && out.sy < 1.2;
        for (const double u : {-1.0, 0.0, 1.0}) {
            out.built = out.built && std::abs(ground(u * p.hx, p.hz + 1.0) - out.low) < 0.8 && std::abs(ground(u * p.hx, -p.hz - 2.5) - out.high) < 0.8;
            for (const double v : {0.0, 0.5}) out.built = out.built && std::abs(ground(u * p.hx, v * p.hz) - out.low) < 1.5;
        }
        return out;
    }
    // The lowest and highest ground under the footprint, every 3 m or closer.
    const auto nu = static_cast<std::size_t>(std::ceil(2.0 * p.hx / 3.0)) + 1, nv = static_cast<std::size_t>(std::ceil(2.0 * p.hz / 3.0)) + 1;
    std::vector<double> xs, zs, h(nu * nv);
    for (std::size_t j = 0; j < nv; ++j) for (std::size_t i = 0; i < nu; ++i) {
        const P2 q = at(p.hx * (2.0 * static_cast<double>(i) / static_cast<double>(nu - 1) - 1.0), p.hz * (2.0 * static_cast<double>(j) / static_cast<double>(nv - 1) - 1.0));
        xs.push_back(q.x); zs.push_back(q.z);
    }
    g.height_batch(xs, zs, overrides, h);
    const auto [low, high] = std::minmax_element(h.begin(), h.end());
    out.low = *low; out.high = *high;
    const double range = out.high - out.low;
    switch (p.footing) {
    case CityPiece::Gate: // the pavement of its passage lies just under the road
        out.p.y = p.height - 4.1;
        out.built = true;
        break;
    case CityPiece::Curtain:
        // On a step of the terraces it stands on the lower side: tall enough to look over the upper one.
        // It reaches 8 m down. On a cliff the coarse ground of a distance may lie some metres below the real one.
        out.p.y = std::min(std::max(out.low, out.high - 10.0), out.low + 6.5 - std::clamp(0.15 * (range - 10.0), 0.0, 3.0));
        out.built = range < (p.mesh == kPropBastion ? 32.0 : 23.0);
        break;
    case CityPiece::Tower:
        out.p.y = out.high + 0.3;
        out.built = range < 3.0;
        break;
    default:
        out.p.y = out.high + 0.05;
        out.built = range < skirt(p.mesh) * p.sy - 0.3;
    }
    return out;
}
} // namespace sage2::world
