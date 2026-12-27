// SPDX-License-Identifier: Apache-2.0
// DIG_LOOK names what stands on the test patch:
//   ground   the terrain as it is
//   crater   the terrain with its own vertices lowered, which is all a height map can do
//   cubes    voxels as cubes, merged into rectangles as in steps 3 and 4
//   split    the same cubes, two triangles for every face
//   smooth   the whole patch as one smooth surface, worked out from solid-or-air voxels alone
//   hybrid   the terrain keeps its own surface; only what was dug comes from smoothed voxels
//   density  what a store that keeps distances instead of solid-or-air could show, as a reference
// DIG_CM is the voxel size, 10 or 5. DIG_GRASS=1 keeps the plants that still have ground under them.
#include "look.hpp"
#include "../scene/chunk_mesh.hpp"
#include "geom/spline.hpp"
#include "render/bvh.hpp"
#include "render/cluster_dag.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace dig {
namespace {
using sage2::math::Vec3;
using namespace sage2;
constexpr int kQuads = static_cast<int>(world::kTerrainQuads);
constexpr float kStep = static_cast<float>(world::kCellSize) / kQuads; // 2.03 m between terrain vertices
constexpr double kNodeX = 384, kNodeZ = -128; // the tile with the patch
constexpr int kFirstX = 20, kFirstZ = 35, kPatch = 10; // in terrain quads
constexpr float kSize = kPatch * kStep; // 20.3 m

struct Dig { float x, z, depth, r; }; // metres from the patch's corner; depth below the ground there
std::vector<Dig> digs() {
    std::vector<Dig> d{{12.6f, 9.8f, 0.2f, 1.5f}, {13.9f, 9.2f, 0.7f, 1.7f}, {13.2f, 8.0f, 1.1f, 1.8f}, {15.4f, 9.4f, 1.6f, 1.0f},  // a pit with a hollow side
                       {13.4f, 6.4f, 1.9f, 1.0f}, {13.8f, 5.6f, 2.1f, 1.0f}, {14.4f, 4.8f, 2.2f, 1.0f}, {15.2f, 4.2f, 2.2f, 1.0f}, // a tunnel from it
                       {7.4f, 13.2f, 0.1f, 0.5f}, {9.3f, 14.2f, 0.2f, 0.8f}, {8.2f, 14.9f, 0.05f, 0.3f}};                        // single digs
    for (int i = 0; i <= 20; ++i) d.push_back({3.5f + 0.27f * static_cast<float>(i), 9.0f - 0.12f * static_cast<float>(i), 0.3f, 0.5f}); // a trench
    return d;
}

struct Terrain { // the tile's own triangles
    const std::vector<float>& h;
    [[nodiscard]] float at(int i, int j) const { return h[static_cast<std::size_t>(std::clamp(j, 0, kQuads) * (kQuads + 1) + std::clamp(i, 0, kQuads))]; }
    [[nodiscard]] float height(float x, float z) const {
        const float a = x / kStep, b = z / kStep;
        const int i = std::clamp(static_cast<int>(a), 0, kQuads - 1), j = std::clamp(static_cast<int>(b), 0, kQuads - 1);
        const float u = a - static_cast<float>(i), v = b - static_cast<float>(j);
        const float h10 = at(i + 1, j), h01 = at(i, j + 1);
        return u + v <= 1 ? at(i, j) * (1 - u - v) + h10 * u + h01 * v : at(i + 1, j + 1) * (u + v - 1) + h10 * (1 - v) + h01 * (1 - u);
    }
    [[nodiscard]] Vec3 corner_normal(int i, int j) const { return math::normalize({at(i - 1, j) - at(i + 1, j), 2 * kStep, at(i, j - 1) - at(i, j + 1)}); }
    [[nodiscard]] Vec3 normal(float x, float z) const { // interpolated like the terrain's own
        const float a = x / kStep, b = z / kStep;
        const int i = std::clamp(static_cast<int>(a), 0, kQuads - 1), j = std::clamp(static_cast<int>(b), 0, kQuads - 1);
        const float u = a - static_cast<float>(i), v = b - static_cast<float>(j);
        const Vec3 n10 = corner_normal(i + 1, j), n01 = corner_normal(i, j + 1);
        return math::normalize(u + v <= 1 ? corner_normal(i, j) * (1 - u - v) + n10 * u + n01 * v : corner_normal(i + 1, j + 1) * (u + v - 1) + n10 * (1 - v) + n01 * (1 - u));
    }
};

struct Grid { // voxel centres round the patch; x and z run from -kPad
    static constexpr int kPad = 14;
    int n{}, side{}, up{};
    float s{}, base{}; // voxel size, height of voxel 0's lower face
    [[nodiscard]] std::size_t at(int i, int j, int k) const { return (static_cast<std::size_t>(j) * static_cast<std::size_t>(side) + static_cast<std::size_t>(k + kPad)) * static_cast<std::size_t>(side) + static_cast<std::size_t>(i + kPad); }
    [[nodiscard]] std::size_t size() const { return static_cast<std::size_t>(side) * static_cast<std::size_t>(side) * static_cast<std::size_t>(up); }
    [[nodiscard]] Vec3 centre(int i, int j, int k) const { return {(static_cast<float>(i) + 0.5f) * s, base + (static_cast<float>(j) + 0.5f) * s, (static_cast<float>(k) + 0.5f) * s}; }
};

std::vector<float> blur(std::vector<float> v, const Grid& g, float sigma) {
    const int r = static_cast<int>(std::ceil(sigma * 2.5f));
    std::vector<float> w(static_cast<std::size_t>(r) + 1);
    float sum = 0;
    for (int i = 0; i <= r; ++i) { w[static_cast<std::size_t>(i)] = std::exp(-0.5f * static_cast<float>(i * i) / (sigma * sigma)); sum += w[static_cast<std::size_t>(i)] * (i ? 2.0f : 1.0f); }
    for (auto& x : w) x /= sum;
    std::vector<float> out(v.size());
    const auto side = static_cast<std::ptrdiff_t>(g.side);
    const std::ptrdiff_t strides[3] = {1, side, side * side}, counts[3] = {side, side, g.up};
    for (int axis = 0; axis < 3; ++axis) {
        const std::ptrdiff_t stride = strides[axis], count = counts[axis], total = static_cast<std::ptrdiff_t>(v.size());
        for (std::ptrdiff_t p = 0; p < total; ++p) {
            const std::ptrdiff_t c = p / stride % count;
            float x = v[static_cast<std::size_t>(p)] * w[0];
            for (int i = 1; i <= r; ++i)
                x += w[static_cast<std::size_t>(i)] * (v[static_cast<std::size_t>(p - std::min<std::ptrdiff_t>(i, c) * stride)] + v[static_cast<std::size_t>(p + std::min<std::ptrdiff_t>(i, count - 1 - c) * stride)]);
            out[static_cast<std::size_t>(p)] = x;
        }
        std::swap(v, out);
    }
    return v;
}

// uv tells the patched shader what a point is: u = 2 + how much of it was dug, v = how much of that is rock.
render::GpuTriangle triangle(const Vec3 (&p)[3], const Vec3 (&n)[3], const float (&dug)[3], const float (&rock)[3]) {
    return geom::make_gpu_tri(p[0], p[1], p[2], n[0], n[1], n[2], 2 + dug[0], rock[0], 2 + dug[1], rock[1], 2 + dug[2], rock[2]);
}
// The larger of two fields, with the edge between them rounded over about k metres; without it a rim is saw-toothed.
float join(float a, float b, float k) { const float h = std::max(k - std::abs(a - b), 0.0f); return std::max(a, b) + h * h / (4 * k); }
float ramp(float a, float b, float x) { const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return t * t * (3 - 2 * t); }
constexpr float kRock = 1.7f; // metres of soil

struct Sphere { Vec3 c; float r; };
struct Patch {
    std::string kind;
    Grid g;
    Terrain ground;
    std::vector<std::uint8_t> dug;   // from the voxel store
    std::vector<Sphere> spheres;
    bool cut[kPatch][kPatch]{};
    [[nodiscard]] float height(float x, float z) const { return ground.height(x + kFirstX * kStep, z + kFirstZ * kStep); }
    [[nodiscard]] Vec3 normal(float x, float z) const { return ground.normal(x + kFirstX * kStep, z + kFirstZ * kStep); }
    // Is this point on a terrain quad that voxels replace? They reach slightly under its neighbours.
    [[nodiscard]] bool covers(float x, float z, float margin) const {
        for (const float a : {x - margin, x + margin}) for (const float b : {z - margin, z + margin}) {
            const int i = static_cast<int>(std::floor(a / kStep)), k = static_cast<int>(std::floor(b / kStep));
            if (i >= 0 && k >= 0 && i < kPatch && k < kPatch && cut[k][i]) return true;
        }
        return false;
    }
};

std::vector<render::GpuTriangle> cubes(const Patch& p, bool merged) {
    const Grid& g = p.g;
    std::vector<render::GpuTriangle> out;
    // 0 air, 1 soil, 2 rock, 3 the top voxel of ground that nobody has dug.
    const auto what = [&](int i, int j, int k) -> VxMaterial {
        if (i < 0 || k < 0 || i >= g.n || k >= g.n || j < 0 || j >= g.up) return VX_AIR;
        const Vec3 c = g.centre(i, j, k);
        const float depth = p.height(c.x, c.z) - c.y;
        if (depth <= 0 || p.dug[g.at(i, j, k)]) return VX_AIR;
        return depth <= g.s ? VxMaterial{3} : depth < kRock ? VxMaterial{VX_SOIL} : VxMaterial{VX_ROCK};
    };
    const auto face = [&](const Vec3 (&q)[3], Vec3 n, VxMaterial m) {
        const float dug = m == 3 && n.y > 0.5f ? 0.0f : 1.0f, rock = m == VX_ROCK ? 1.0f : 0.0f;
        out.push_back(triangle(q, {n, n, n}, {dug, dug, dug}, {rock, rock, rock}));
    };
    if (merged) {
        Snapshot voxels{0};
        const int across = (g.n + 63) / 64, high = (g.up + 63) / 64;
        for (int c = 0; c < high; ++c) for (int b = 0; b < across; ++b) for (int a = 0; a < across; ++a) {
            auto chunk = std::make_unique<Voxels>();
            for (int z = 0; z < 64; ++z) for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x)
                (*chunk)[static_cast<std::size_t>((z * 64 + y) * 64 + x)] = what(a * 64 + x, c * 64 + z, b * 64 + 63 - y);
            voxels.put({a, -1 - b, c}, std::move(chunk));
        }
        const float edge = 64 * g.s;
        for (int c = 0; c < high; ++c) for (int b = 0; b < across; ++b) for (int a = 0; a < across; ++a) {
            const Vec3 o = Vec3{static_cast<float>(a) * edge, static_cast<float>(c) * edge + g.base, static_cast<float>(b + 1) * edge};
            for (const auto& t : build_mesh(voxels, {a, -1 - b, c}, g.s).triangles) {
                const Vec3 q[3] = {o + Vec3{t.v0[0], t.v0[1], t.v0[2]}, o + Vec3{t.v1[0], t.v1[1], t.v1[2]}, o + Vec3{t.v2[0], t.v2[1], t.v2[2]}};
                face(q, {t.n0[0], t.n0[1], t.n0[2]}, static_cast<VxMaterial>(t.v0[3]));
            }
        }
        return out;
    }
    for (int j = 0; j < g.up; ++j) for (int k = 0; k < g.n; ++k) for (int i = 0; i < g.n; ++i) {
        const VxMaterial m = what(i, j, k);
        if (m == VX_AIR) continue;
        for (int axis = 0; axis < 3; ++axis) for (int side = 0; side < 2; ++side) {
            const int d = side ? 1 : -1;
            if (what(i + (axis == 0 ? d : 0), j + (axis == 1 ? d : 0), k + (axis == 2 ? d : 0)) != VX_AIR) continue;
            const auto unit = [](int a) { return Vec3{a == 0 ? 1.0f : 0.0f, a == 1 ? 1.0f : 0.0f, a == 2 ? 1.0f : 0.0f}; };
            const Vec3 n = unit(axis) * static_cast<float>(d), u = unit((axis + 1) % 3) * g.s, v = unit((axis + 2) % 3) * g.s;
            const Vec3 a = g.centre(i, j, k) + n * (0.5f * g.s) - (u + v) * 0.5f;
            Vec3 q[4] = {a, a + u, a + u + v, a + v};
            if (!side) std::swap(q[1], q[3]);
            face({q[0], q[1], q[2]}, n, m);
            face({q[0], q[2], q[3]}, n, m);
        }
    }
    return out;
}

// Surface nets over a field that is negative in the ground, with one vertex per cell of eight voxel centres.
std::vector<render::GpuTriangle> nets(const Patch& p) {
    const Grid& g = p.g;
    const bool smooth = p.kind == "smooth", density = p.kind == "density";
    const float position_blur = 1.2f, normal_blur = 2.2f; // voxels
    std::vector<float> field(g.size()), hole(g.size()), slope; // hole: the dug surface alone
    const float rim = 1.5f * g.s;
    const auto each = [&](auto&& f) { for (int j = 0; j < g.up; ++j) for (int k = -Grid::kPad; k < g.n + Grid::kPad; ++k) for (int i = -Grid::kPad; i < g.n + Grid::kPad; ++i) f(i, j, k, g.at(i, j, k)); };
    const auto sphere = [&](Vec3 q) { float d = -1e9f; for (const auto& s : p.spheres) d = std::max(d, s.r - math::length(q - s.c)); return d; };
    if (density) each([&](int i, int j, int k, std::size_t a) { const Vec3 c = g.centre(i, j, k); hole[a] = sphere(c); field[a] = join(c.y - p.height(c.x, c.z), hole[a], rim); });
    else {
        each([&](int i, int j, int k, std::size_t a) {
            const Vec3 c = g.centre(i, j, k);
            field[a] = p.dug[a] || (smooth && c.y > p.height(c.x, c.z)) ? 1.0f : 0.0f; // air
        });
        slope = blur(field, g, normal_blur);
        field = blur(std::move(field), g, position_blur);
        const float metres = position_blur * 2.5066f * g.s; // turns the blurred step into about a distance
        each([&](int i, int j, int k, std::size_t a) {
            hole[a] = field[a] = (field[a] - 0.5f) * metres;
            if (!smooth) { const Vec3 c = g.centre(i, j, k); field[a] = join(hole[a], c.y - p.height(c.x, c.z), rim); }
        });
    }
    struct Point { Vec3 p, n; float dug, rock; };
    std::vector<std::int32_t> index(field.size(), -1);
    std::vector<Point> points;
    const int lo = -Grid::kPad + 2, hi = g.n + Grid::kPad - 3;
    for (int j = 1; j + 2 < g.up; ++j) for (int k = lo; k < hi; ++k) for (int i = lo; i < hi; ++i) {
        const Vec3 corner = g.centre(i, j, k);
        if (!p.covers(corner.x + 0.5f * g.s, corner.z + 0.5f * g.s, 2.5f * g.s)) continue;
        float v[8];
        int mask = 0;
        for (int c = 0; c < 8; ++c) { v[c] = field[g.at(i + (c & 1), j + ((c >> 1) & 1), k + (c >> 2))]; mask |= (v[c] < 0) << c; }
        if (mask == 0 || mask == 255) continue;
        Vec3 sum{};
        int hits = 0;
        for (int c = 0; c < 8; ++c) for (int axis = 0; axis < 3; ++axis) {
            const int d = c | (1 << axis);
            if (d == c || ((mask >> c) & 1) == ((mask >> d) & 1)) continue;
            const float t = v[c] / (v[c] - v[d]);
            sum = sum + Vec3{static_cast<float>(c & 1) + (axis == 0 ? t : 0), static_cast<float>((c >> 1) & 1) + (axis == 1 ? t : 0), static_cast<float>(c >> 2) + (axis == 2 ? t : 0)};
            ++hits;
        }
        const Vec3 f = sum * (1.0f / static_cast<float>(hits));
        Point out{corner + f * g.s, {}, 0, 0};
        const float depth = p.height(out.p.x, out.p.z) - out.p.y;
        out.dug = ramp(0.6f * g.s, 1.6f * g.s, depth);
        out.rock = ramp(kRock - 0.12f, kRock + 0.12f, depth);
        Vec3 n{};
        if (density) {
            const float e = 0.5f * g.s;
            n = {sphere(out.p + Vec3{e, 0, 0}) - sphere(out.p - Vec3{e, 0, 0}), sphere(out.p + Vec3{0, e, 0}) - sphere(out.p - Vec3{0, e, 0}), sphere(out.p + Vec3{0, 0, e}) - sphere(out.p - Vec3{0, 0, e})};
        } else for (int c = 0; c < 8; ++c) { // the blurred field's gradient at the vertex
            const int x = i + (c & 1), y = j + ((c >> 1) & 1), z = k + (c >> 2);
            const float w = (c & 1 ? f.x : 1 - f.x) * (c & 2 ? f.y : 1 - f.y) * (c & 4 ? f.z : 1 - f.z);
            n = n + Vec3{slope[g.at(x + 1, y, z)] - slope[g.at(x - 1, y, z)], slope[g.at(x, y + 1, z)] - slope[g.at(x, y - 1, z)], slope[g.at(x, y, z + 1)] - slope[g.at(x, y, z - 1)]} * w;
        }
        const Vec3 natural = p.normal(out.p.x, out.p.z);
        out.n = math::length(n) > 1e-6f ? math::normalize(n) : natural;
        if (!smooth) { // on the terrain's own surface, and turning over the rim
            float h = 0;
            for (int c = 0; c < 8; ++c) h += hole[g.at(i + (c & 1), j + ((c >> 1) & 1), k + (c >> 2))] * 0.125f;
            out.n = math::normalize(natural + (out.n - natural) * ramp(-rim, rim, h + depth));
        }
        index[g.at(i, j, k)] = static_cast<std::int32_t>(points.size());
        points.push_back(out);
    }
    std::vector<render::GpuTriangle> tris;
    const auto quad = [&](std::size_t a, std::size_t b, std::size_t c, std::size_t d, bool flip) {
        std::int32_t q[4] = {index[a], index[b], index[c], index[d]};
        for (const auto i : q) if (i < 0) return;
        if (flip) std::swap(q[1], q[3]);
        const auto P = [&](int i) -> const Point& { return points[static_cast<std::size_t>(q[i])]; };
        for (const auto& t : {std::array{0, 1, 2}, std::array{0, 2, 3}})
            tris.push_back(triangle({P(t[0]).p, P(t[1]).p, P(t[2]).p}, {P(t[0]).n, P(t[1]).n, P(t[2]).n}, {P(t[0]).dug, P(t[1]).dug, P(t[2]).dug}, {P(t[0]).rock, P(t[1]).rock, P(t[2]).rock}));
    };
    for (int j = 2; j + 2 < g.up; ++j) for (int k = lo + 1; k < hi; ++k) for (int i = lo + 1; i < hi; ++i) {
        const bool s = field[g.at(i, j, k)] < 0;
        if (s != (field[g.at(i + 1, j, k)] < 0)) quad(g.at(i, j - 1, k - 1), g.at(i, j, k - 1), g.at(i, j, k), g.at(i, j - 1, k), !s);
        if (s != (field[g.at(i, j + 1, k)] < 0)) quad(g.at(i - 1, j, k - 1), g.at(i - 1, j, k), g.at(i, j, k), g.at(i, j, k - 1), !s);
        if (s != (field[g.at(i, j, k + 1)] < 0)) quad(g.at(i - 1, j - 1, k), g.at(i, j - 1, k), g.at(i, j, k), g.at(i - 1, j, k), !s);
    }
    return tris;
}
// How far the new surface strays from the ground it stands for and from the dug spheres.
void compare(const Patch& p, const std::vector<render::GpuTriangle>& tris) {
    double off[2]{}, turn[2]{}, worst[2]{};
    std::size_t count[2]{};
    for (const auto& t : tris) for (const auto& [v, m] : {std::pair{t.v0, t.n0}, std::pair{t.v1, t.n1}, std::pair{t.v2, t.n2}}) {
        const Vec3 q{v[0], v[1], v[2]}, n{m[0], m[1], m[2]};
        if (q.x < 0 || q.z < 0 || q.x > kSize || q.z > kSize) continue;
        const float depth = p.height(q.x, q.z) - q.y;
        float hole = -1e9f;
        Vec3 out{};
        for (const auto& s : p.spheres) if (const float d = s.r - math::length(q - s.c); d > hole) { hole = d; out = math::normalize(s.c - q); }
        const bool natural = hole < -4 * p.g.s, dug = depth > 4 * p.g.s; // leave out the rim, which is neither
        if (natural == dug) continue;
        const double error = std::abs(static_cast<double>(natural ? depth * p.normal(q.x, q.z).y : hole));
        const double angle = std::acos(std::clamp(static_cast<double>(math::dot(n, natural ? p.normal(q.x, q.z) : out)), -1.0, 1.0)) * 57.2958;
        off[dug] += error; turn[dug] += angle; worst[dug] = std::max(worst[dug], error); ++count[dug];
    }
    for (const int i : {0, 1}) if (count[i])
        std::fprintf(stderr, "DIG   %s: off by %.1f mm on average, %.1f at worst; normals %.1f degrees\n", i ? "dug surface" : "undug ground",
                     off[i] / static_cast<double>(count[i]) * 1000, worst[i] * 1000, turn[i] / static_cast<double>(count[i]));
}

// Rays from above to points all over the patch must meet the front of a triangle; anything else is a gap to see through.
void look_for_gaps(const Patch& p, const world::NodeData& data) {
    std::vector<render::GpuTriangle> all;
    for (const auto& c : data.clusters) {
        const std::uint32_t* page = data.pages.data() + std::size_t{c.page_id} * render::kClusterPageWords;
        for (std::uint32_t t = 0; t < ((c.counts_and_lod >> 8) & 255u); ++t) {
            Vec3 q[3];
            for (std::uint32_t k = 0; k < 3; ++k) std::memcpy(&q[k], page + c.vertex_word_off + ((page[c.tri_word_off + t] >> (8 * k)) & 255u) * 8u, sizeof(Vec3));
            const Vec3 n = math::normalize(math::cross(q[1] - q[0], q[2] - q[0]));
            all.push_back(geom::make_gpu_tri(q[0], q[1], q[2], n, n, n, 0, 0, 0, 0, 0, 0));
        }
    }
    const auto tree = render::build_bvh(std::move(all));
    std::mt19937 random{3};
    std::uniform_real_distribution<float> unit{0, 1};
    int missed = 0, behind = 0, inside = 0; // inside: not along the edge of the patch
    constexpr int kRays = 400000;
    for (int i = 0; i < kRays; ++i) {
        const float x = (kFirstX - 0.5f + unit(random) * (kPatch + 1)) * kStep, z = (kFirstZ - 0.5f + unit(random) * (kPatch + 1)) * kStep, a = unit(random) * 6.2832f, away = unit(random) * 6;
        const Vec3 to{x, p.ground.height(x, z), z};
        Vec3 from{x + std::cos(a) * away, 0, z + std::sin(a) * away};
        from.y = p.ground.height(from.x, from.z) + 0.5f + unit(random) * 3;
        const Vec3 dir = math::normalize(to - from);
        const auto hit = render::trace_bvh_cpu(tree, from, dir, 100);
        if (!hit.hit) ++missed;
        else if (const auto& t = tree.triangles[hit.triangle_index]; math::dot(Vec3{t.n0[0], t.n0[1], t.n0[2]}, dir) > 0) ++behind;
        else continue;
        const float u = x - kFirstX * kStep, v = z - kFirstZ * kStep;
        if (std::min({u, v, kSize - u, kSize - v}) < 1) continue;
        // A real gap has a width; a ray that slipped exactly between two triangles has none.
        int again = 0;
        for (int k = 0; k < 200; ++k) {
            const Vec3 aside = Vec3{unit(random) - 0.5f, unit(random) - 0.5f, unit(random) - 0.5f} * 0.0004f;
            const auto h = render::trace_bvh_cpu(tree, from + aside, dir, 100);
            again += !h.hit || math::dot(Vec3{tree.triangles[h.triangle_index].n0[0], tree.triangles[h.triangle_index].n0[1], tree.triangles[h.triangle_index].n0[2]}, dir) > 0;
        }
        if (++inside <= 4) std::fprintf(stderr, "DIG   lost ray at %.2f %.2f; %d of 200 rays within 0.2 mm of it are lost too\n", static_cast<double>(u), static_cast<double>(v), again);
    }
    std::fprintf(stderr, "DIG   gaps: of %d rays %d found nothing and %d came out behind a surface; %d of them away from the edge of the patch\n", kRays, missed, behind, inside);
}
} // namespace

void look(const world::NodeDesc& node, world::NodeData& data) {
    const char* kind = std::getenv("DIG_LOOK");
    if (!kind || node.key.kind != world::NodeKind::Terrain || node.key.level != 0 || node.origin.x != kNodeX || node.origin.z != kNodeZ || data.heights.empty()) return;
    const auto start = std::chrono::steady_clock::now();
    const char* cm = std::getenv("DIG_CM");
    Patch p{kind, {}, {data.heights}, {}, {}, {}};
    Grid& g = p.g;
    g.n = cm && std::atoi(cm) == 5 ? 406 : 203;
    g.s = kSize / static_cast<float>(g.n);
    g.side = g.n + 2 * Grid::kPad;
    float low = 1e9f, high = -1e9f;
    for (int k = -2; k <= kPatch + 2; ++k) for (int i = -2; i <= kPatch + 2; ++i) { const float h = p.ground.at(kFirstX + i, kFirstZ + k); low = std::min(low, h); high = std::max(high, h); }
    g.base = std::floor(low - 5);
    g.up = static_cast<int>((high + 1.5f - g.base) / g.s);

    // Dig in the voxel store, which is solid to the top: the terrain says where the ground ends, the store what is gone.
    VxWorldDesc desc{sizeof(VxWorldDesc), 0, {-1, -g.n / 64 - 2, 0}, {g.n / 64 + 2, 1, g.up / 64 + 1}, 0, 0, 0, 0};
    desc.ground_z = desc.rock_z = desc.chunk_max[2] * 64;
    VxWorld store = 0;
    if (vx_world_create(&desc, &store) != VX_OK) { std::fprintf(stderr, "DIG no voxel world\n"); return; }
    for (const auto& d : digs()) {
        const Vec3 c{d.x, p.height(d.x, d.z) - d.depth, d.z};
        const auto fixed = [&](float v) { return static_cast<std::int64_t>(std::lround(v / g.s * VX_FIXED_ONE)); };
        const std::int64_t at[3] = {fixed(c.x), fixed(-c.z), fixed(c.y - g.base)};
        if (const auto r = vx_world_dig_sphere(store, at, fixed(d.r), nullptr); r != VX_OK) std::fprintf(stderr, "DIG refused: %u\n", r);
        p.spheres.push_back({c, d.r});
    }
    p.dug.assign(g.size(), 0);
    const auto buffer = std::make_unique<Voxels>(); // too large for a worker's stack
    Voxels& voxels = *buffer;
    for (int c = 0; c < desc.chunk_max[2]; ++c) for (int b = desc.chunk_min[1]; b < desc.chunk_max[1]; ++b) for (int a = desc.chunk_min[0]; a < desc.chunk_max[0]; ++a) {
        const std::int32_t at[3] = {a, b, c};
        if (vx_world_read_chunk(store, at, voxels.data(), voxels.size()) != VX_OK) continue;
        for (int z = 0; z < 64; ++z) for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
            const int i = a * 64 + x, k = -1 - (b * 64 + y), j = c * 64 + z;
            if (voxels[static_cast<std::size_t>((z * 64 + y) * 64 + x)] == VX_AIR && i >= -Grid::kPad && k >= -Grid::kPad && i < g.n + Grid::kPad && k < g.n + Grid::kPad && j < g.up) p.dug[g.at(i, j, k)] = 1;
        }
    }
    (void)vx_world_destroy(store);

    // How deep each column was dug, and which terrain quads that touches.
    std::vector<float> depth(static_cast<std::size_t>(g.n) * static_cast<std::size_t>(g.n));
    for (int k = 0; k < g.n; ++k) for (int i = 0; i < g.n; ++i) {
        const Vec3 c = g.centre(i, 0, k);
        const float h = p.height(c.x, c.z);
        float& d = depth[static_cast<std::size_t>(k * g.n + i)];
        for (int j = static_cast<int>((h - g.base) / g.s + 0.5f); j > 0 && p.dug[g.at(i, j - 1, k)]; --j) d = h - (g.centre(i, j - 1, k).y - 0.5f * g.s);
        bool hollow = d > 0; // tunnels count too: the ground above one is drawn with it
        for (int j = 0; !hollow && static_cast<float>(j) * g.s < h - g.base; ++j) hollow = p.dug[g.at(i, j, k)] != 0;
        if (hollow) for (const int a : {-3, 3}) for (const int b : {-3, 3})
            p.cut[std::clamp(static_cast<int>((c.z + static_cast<float>(b) * g.s) / kStep), 0, kPatch - 1)][std::clamp(static_cast<int>((c.x + static_cast<float>(a) * g.s) / kStep), 0, kPatch - 1)] = true;
    }
    const auto depth_at = [&](float x, float z) {
        const int i = static_cast<int>(std::floor(x / g.s)), k = static_cast<int>(std::floor(z / g.s));
        return i < 0 || k < 0 || i >= g.n || k >= g.n ? 0.0f : depth[static_cast<std::size_t>(k * g.n + i)];
    };
    const bool own_surface = p.kind == "ground" || p.kind == "crater";
    if (p.kind != "hybrid" && p.kind != "density") for (auto& row : p.cut) for (bool& c : row) c = !own_surface;

    // Plants and rocks would hide the ground.
    const char* grass = std::getenv("DIG_GRASS");
    const float ox = kFirstX * kStep, oz = kFirstZ * kStep;
    const auto cleared = [&](float x, float z) {
        x -= ox; z -= oz;
        if (!grass) return x > -4 && z > -4 && x < kSize + 4 && z < kSize + 8;
        if (p.kind == "ground") return false;
        for (const float a : {-0.15f, 0.15f}) for (const float b : {-0.15f, 0.15f}) if (depth_at(x + a, z + b) > 0) return true;
        return false;
    };
    std::erase_if(data.foliage, [&](const world::FoliagePoint& f) { return cleared(static_cast<float>(f.x) / 64, static_cast<float>(f.z) / 64); });
    std::erase_if(data.props, [&](const world::PropInstance& i) { return i.px > ox - 6 && i.pz > oz - 6 && i.px < ox + kSize + 6 && i.pz < oz + kSize + 10; });

    data.unstage();
    for (auto& c : data.clusters) {
        std::uint32_t* page = data.pages.data() + std::size_t{c.page_id} * render::kClusterPageWords;
        const std::uint32_t verts = c.counts_and_lod & 255u, count = (c.counts_and_lod >> 8) & 255u;
        const auto vertex = [&](std::uint32_t v) { render::ClusterVertex out; std::memcpy(&out, page + c.vertex_word_off + v * 8u, sizeof out); return out; };
        std::uint32_t kept = 0;
        for (std::uint32_t t = 0; t < count; ++t) {
            const std::uint32_t w = page[c.tri_word_off + t];
            const auto a = vertex(w & 255u), b = vertex((w >> 8) & 255u), d = vertex((w >> 16) & 255u);
            const int i = static_cast<int>(std::floor((a.px + b.px + d.px) / 3 / kStep)) - kFirstX, k = static_cast<int>(std::floor((a.pz + b.pz + d.pz) / 3 / kStep)) - kFirstZ;
            if (i >= 0 && k >= 0 && i < kPatch && k < kPatch && p.cut[k][i]) continue;
            page[c.tri_word_off + kept++] = w;
        }
        c.counts_and_lod = (c.counts_and_lod & ~(255u << 8)) | (kept << 8);
        if (p.kind == "crater") for (std::uint32_t v = 0; v < verts; ++v) {
            auto q = vertex(v);
            const auto lowered = [&](float x, float z) { return p.ground.height(x, z) - depth_at(x - ox, z - oz); };
            if (q.px < ox - kStep || q.pz < oz - kStep || q.px > ox + kSize + kStep || q.pz > oz + kSize + kStep) continue;
            q.py -= depth_at(q.px - ox, q.pz - oz);
            const Vec3 n = math::normalize({lowered(q.px - kStep, q.pz) - lowered(q.px + kStep, q.pz), 2 * kStep, lowered(q.px, q.pz - kStep) - lowered(q.px, q.pz + kStep)});
            q.nx = n.x; q.ny = n.y; q.nz = n.z;
            std::memcpy(page + c.vertex_word_off + v * 8u, &q, sizeof q);
        }
    }
    std::vector<render::GpuTriangle> tris;
    if (p.kind == "cubes" || p.kind == "split") tris = cubes(p, p.kind == "cubes");
    else if (!own_surface) tris = nets(p);
    std::uint32_t pages = 0;
    if (!tris.empty()) {
        for (auto& t : tris) for (float* v : {t.v0, t.v1, t.v2}) { v[0] += ox; v[2] += oz; }
        render::ClusterCookOptions options{};
        options.max_lod_levels = 1; options.weld_epsilon = 1e-4f; options.keep_uv = true;
        auto cooked = render::cook_cluster_dag(tris, options);
        const std::uint32_t first = data.page_count();
        for (auto c : cooked.clusters) { c.page_id += first; c.cone_cutoff = 1.0f; data.clusters.push_back(c); }
        for (const auto& page : cooked.pages) data.pages.insert(data.pages.end(), page.words.begin(), page.words.end());
        data.triangles += static_cast<std::uint32_t>(tris.size());
        pages = static_cast<std::uint32_t>(cooked.pages.size());
    }
    const auto done = std::chrono::steady_clock::now();
    std::fprintf(stderr, "DIG %s at %.1f cm: %zu triangles, %u pages of 64 KiB, ground from %.2f to %.2f m, %.0f ms\n", kind, static_cast<double>(g.s * 100), tris.size(), pages,
                 static_cast<double>(low), static_cast<double>(high), std::chrono::duration<double, std::milli>(done - start).count());
    if (!std::getenv("DIG_CHECK")) return;
    for (auto& t : tris) for (float* v : {t.v0, t.v1, t.v2}) { v[0] -= ox; v[2] -= oz; }
    compare(p, tris);
    look_for_gaps(p, data);
}
} // namespace dig
