// SPDX-License-Identifier: Apache-2.0
// Biome files: the built-in one, mistakes with their line, arbitrary damage, and that compiled programs
// compute what the text says however their points are batched and their branches skipped.
#include "world/generator.hpp"
#include "world/noise.hpp"
#include "render/color_lut.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

using namespace sage2;
using namespace sage2::world;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); std::exit(1); } } while (0)

namespace {
const std::string& standard() { return BiomeGraph::standard()->text; }
std::string replaced(std::string text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    if (at == std::string::npos || text.find(from, at + 1) != std::string::npos) { std::fprintf(stderr, "FAIL '%s' is not in the biome file exactly once\n", from.c_str()); std::exit(1); }
    return text.replace(at, from.size(), to);
}
int line_of(const std::string& text, const std::string& what) { return 1 + static_cast<int>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(text.find(what)), '\n')); }

void mistakes() {
    std::string error;
    const auto refused = [&](const std::string& text, const char* why, int line) {
        const bool parsed = BiomeGraph::parse(text, error) != nullptr;
        const std::string at = "line " + std::to_string(line) + ": ";
        if (parsed || error.find(why) == std::string::npos || (line && error.rfind(at, 0) != 0)) { std::fprintf(stderr, "FAIL expected line %d '%s', got '%s'\n", line, why, error.c_str()); std::exit(1); }
    };
    const auto& s = standard();
    const auto with = [&](const char* from, const char* to, const char* why) { refused(replaced(s, from, to), why, line_of(s, from)); };
    with("shade = smooth(0.22, 0.62, cover + 0.12 * n);", "shade = smoth(0.22, 0.62, cover);", "unknown function 'smoth'");
    with("litter = shade * (1 - snow);", "litter = shade * (1 - snw);", "unknown name 'snw'");
    with("litter = shade * (1 - snow);", "litter = shade * (1 - snow;", "expected ')' before ';'");
    with("litter = shade * (1 - snow);", "litter = mix(shade, 1);", "mix() takes 3 values");
    with("damp = smooth(0.20, 0.34, moisture);", "damp = verge(1, 2);", "verge() takes 1 values");
    with("broad = noise(x / 260, z / 260, 72);", "broad = noise(x / 260, z / 260, x);", "needs a whole constant");
    with("broad = noise(x / 260, z / 260, 72);", "broad = fbm(x / 260, z / 260, 40, 72);", "from 1 to 10");
    with("fog = 1500, 22, 16;", "fog = 15, 22, 16;", "at least 100 m");
    with("fog = 1500, 22, 16;", "fog = 1500, 22;", "expected ','");
    with("until = 1800; blend = 280;", "until = 1800; blend = 0;", "at least 1 m");
    with("until = 1800; blend = 280;", "until = 1800; until = 280;", "set twice");
    with("rocks = tor, tor, boulder;", "rocks = tor, pebble;", "there is no rock 'pebble'");
    with("rocks = tor, tor, boulder;", "rocks = tor; rocks = tor;", "set twice");
    with("biome forest {", "biome jungle {", "no biome 'jungle'");
    with("biome forest {", "biome coast {", "described twice");
    with("middle = smooth(7.5, 10.0, road) * smooth(0, 5, river);", "tall = road;", "'tall' is set twice");
    refused(replaced(s, "width = 18; depth = 1.4; banks = 74;", "width = 18; depth = 1.4;"), "a river needs width, depth, banks", 0);
    with("width = 18; depth = 1.4; banks = 74;", "width = 18; width = 18;", "set twice");
    with("width = 18; depth = 1.4; banks = 74;", "width = 1800;", "width is 4 to 200 m");
    with("width = 18; depth = 1.4; banks = 74;", "speed = 3;", "a river has no 'speed'");
    with("width = 18; depth = 1.4; banks = 74;", "silt = 1.5;", "a river's silt is 0 to 1");
    with("width = 18; depth = 1.4; banks = 74;", "algae = 0.2; algae = 0.3;", "this is set twice");
    with("point = 7000, 335, 122;", "point = 7000, 335, 153;", "cannot run uphill");
    with("point = 7000, 335, 122;", "point = 6860, 400, 151;", "at least 32 m apart");
    with("point = 7000, 335, 122;", "point = 7000, x, 122;", "unknown name 'x'");
    with("river gorge {", "river mist {", "described twice");
    refused(replaced(s, "shrub = (1 - 0.85 * snow)", "bush = (1 - 0.85 * snow)"), "has to set 'shrub'", 0);
    refused(replaced(s, "until = 4200;", "until = 1200;"), "west to east", 0);
    refused(s.substr(0, s.find("graph scatter")), "a graph is missing", 0);
    refused(replaced(s, "level = city_level(x, z);", "level = city_level(x, height);"), "unknown name 'height'", 0);
    refused("", "biome 'coast' is missing", 1);
    refused(std::string(kBiomeTextMax + 1, ' '), "larger than 256 KiB", 0);
    std::string deep = "const a = ";
    for (int i = 0; i < 100000; ++i) deep += '(';
    refused(deep, "nested too deeply", 1);
    refused("fn a(x) = a(x);", "unknown function 'a'", 1); // no recursion
    std::string bomb = "fn f0(x) = x * x + 1;\n"; // doubling calls: the limit is on work, not on text
    for (int i = 1; i < 40; ++i) bomb += "fn f" + std::to_string(i) + "(x) = f" + std::to_string(i - 1) + "(x) + f" + std::to_string(i - 1) + "(x + " + std::to_string(i) + ");\n";
    refused(bomb, "too much in one graph", 11);
    std::puts("ok mistakes");
}

// Damage of every kind is refused or gives a world whose numbers are finite.
void damage() {
    std::mt19937 rng{7};
    const auto& s = standard();
    const std::string alphabet = "0123456789.,;(){}<>=*/+-#xz \nabcdefghijklmnopqrstuvwy_\0\xff";
    std::string error;
    int accepted = 0;
    static const OverrideSet none;
    for (int i = 0; i < 3000; ++i) {
        std::string t = s;
        const int edits = 1 + static_cast<int>(rng() % 3);
        for (int e = 0; e < edits; ++e) {
            const auto at = rng() % t.size();
            if (rng() % 4 == 0) t.erase(at, 1 + rng() % 20);
            else if (rng() % 3 == 0) t.insert(at, t.substr(rng() % t.size(), rng() % 30));
            else t[at] = alphabet[rng() % alphabet.size()];
        }
        const auto graph = BiomeGraph::parse(t, error);
        CHECK((graph != nullptr) == error.empty());
        if (!graph || accepted++ % 8) continue;
        const Generator g{1, {}, graph};
        for (double x : {-900.0, 1000.0, 3000.0, 5500.0, 7700.0, 9900.0}) {
            const auto p = g.sample(x, 60.0, none);
            CHECK(std::isfinite(p.height));
            for (float v : p.splat) CHECK(v >= 0.0f && v <= 1.0f);
            for (float v : p.biome) CHECK(v >= 0.0f && v <= 1.0f);
        }
    }
    CHECK(accepted > 100 && accepted < 2900); // both outcomes were really exercised
    std::puts("ok damage");
}

// The same expressions in C++.
void meaning() {
    const auto text = replaced(standard(), "erosion = 0.40 * coast", R"(
        near = select(x < 5000, select(z > 0, noise(x / 91, z / 37, 5) * height, fbm(x / 50, z, 3, 9)), ridged(x / 77, z / 33, 4, 2) - 1);
        shared = noise(x / 13, z / 17, 8);
        far = select(height >= 100, shared * 2, select(coast <= 0.5, shared + near, sqrt(abs(near))));
        wave = min(sin(x / 100), cos(z / 100), 0.75) + pow(abs(z) / 1000, 1.5) - floor(x / 333) / -7 + hypot(x, z) * exp(-2) + round32(0.1);
        erosion = near + far + wave; plain = 0.40 * coast)");
    std::string error;
    const auto graph = BiomeGraph::parse(text, error);
    if (!graph) { std::fprintf(stderr, "FAIL %s\n", error.c_str()); std::exit(1); }
    using namespace noise;
    const std::uint32_t seed = 77;
    const auto expected = [&](double x, double z, double height, double coast) {
        const double near = x < 5000 ? z > 0 ? noise2(x / 91, z / 37, seed + 5) * height : fbm(x / 50, z, 3, seed + 9) : ridged(x / 77, z / 33, 4, seed + 2) - 1;
        const double shared = noise2(x / 13, z / 17, seed + 8);
        const double far = height >= 100 ? shared * 2 : coast <= 0.5 ? shared + near : std::sqrt(std::abs(near));
        const double wave = std::min({std::sin(x / 100), std::cos(z / 100), 0.75}) + std::pow(std::abs(z) / 1000, 1.5) - std::floor(x / 333) / -7 + std::hypot(x, z) * std::exp(-2.0) + double{0.1f};
        return near + far + wave;
    };
    std::mt19937 rng{3};
    std::uniform_real_distribution<double> ux{-1000, 11000}, uz{-900, 900}, uh{-50, 300}, u;
    for (int i = 0; i < 4000; ++i) {
        const std::size_t n = 1 + rng() % BiomeProgram::kLanes;
        BiomeProgram::Lane in[BiomeGraph::kLandIn]{}, out[2];
        const bool together = i & 1; // every point on the same side, so that branches are really skipped
        const double side = ux(rng), across = uz(rng);
        for (std::size_t k = 0; k < n; ++k) {
            in[BiomeGraph::LX][k] = together ? side + static_cast<double>(k) : ux(rng);
            in[BiomeGraph::LZ][k] = together ? across : uz(rng);
            in[BiomeGraph::LHeight][k] = uh(rng); in[BiomeGraph::LCoast][k] = u(rng);
        }
        graph->weathering.run(in, out, n, seed);
        for (std::size_t k = 0; k < n; ++k) CHECK(out[0][k] == expected(in[BiomeGraph::LX][k], in[BiomeGraph::LZ][k], in[BiomeGraph::LHeight][k], in[BiomeGraph::LCoast][k]));
    }
    // One point at a time or many: the same values.
    const Generator g{5};
    static const OverrideSet edits{{1, {{2000, 0, 50}, 300, 12, SAGE2_WORLD_OVERRIDE_RAISE, 0}}, {2, {{3000, 0, 0}, 500, 0.8f, SAGE2_WORLD_OVERRIDE_PAINT_BIOME, SAGE2_BIOME_CITY}}};
    std::vector<double> xs, zs;
    for (int i = 0; i < 997; ++i) { xs.push_back(ux(rng)); zs.push_back(uz(rng)); }
    std::vector<SurfacePoint> points(xs.size());
    std::vector<double> heights(xs.size());
    g.sample_batch(xs, zs, edits, points);
    g.height_batch(xs, zs, edits, heights);
    for (std::size_t i = 0; i < xs.size(); ++i) {
        const auto p = g.sample(xs[i], zs[i], edits);
        CHECK(std::memcmp(&p.height, &points[i].height, 8) == 0 && p.biome == points[i].biome && p.splat == points[i].splat && p.road_distance == points[i].road_distance);
        CHECK(p.soil == points[i].soil && p.moisture == points[i].moisture && p.cover == points[i].cover && heights[i] == p.height && g.height(xs[i], zs[i], edits) == p.height);
    }
    // An edited file makes a different world, and only where it says so.
    const Generator other{5, {}, BiomeGraph::parse(replaced(standard(), "height = 46 + 62", "height = 96 + 62"), error)};
    CHECK(other.landform(500, -300) == g.landform(500, -300) && other.landform(9500, 100) == g.landform(9500, 100));
    CHECK(std::abs(other.landform(3400, -400) - g.landform(3400, -400) - 50.0) < 1e-9);
    std::puts("ok meaning");
}
double half(std::uint64_t texel, int channel) {
    const auto h = static_cast<std::uint32_t>(texel >> (16 * channel)) & 0xffffu, e = h >> 10, m = h & 1023u;
    return e ? std::ldexp(1024.0 + m, static_cast<int>(e) - 25) : std::ldexp(m, -24);
}
void grades() {
    using namespace render;
    for (double v : {0.0, 1e-6, 5.9e-5, 0.001, 0.18, 0.4999, 0.5, 0.9998, 1.0}) CHECK(std::abs(half(lut_texel({static_cast<float>(v), 0, 0}), 0) - v) <= std::max(v / 2048, 3.1e-8));
    CHECK(lut_texel({-1, NAN, 9}) == (std::uint64_t{0x3c00} << 32 | std::uint64_t{0x3c00} << 48));
    // The built-in grades leave black and white alone, never run a ramp backwards and move colours a little.
    const auto& graph = *BiomeGraph::standard();
    constexpr std::size_t n = ColorLut::kSize;
    for (std::uint32_t b = 0; b < SAGE2_BIOME_COUNT; ++b) {
        std::vector<std::uint64_t> cube;
        append_grade(cube, graph, b);
        CHECK(cube.size() == n * n * n && graph.graded[b]);
        double most = 0;
        for (std::size_t i = 0; i < n; ++i) for (int c = 0; c < 3; ++c) {
            const auto grey = [&](std::size_t k) { return half(cube[((k * n + k) * n) + k], c); };
            const double v = static_cast<double>(i) / (n - 1);
            most = std::max(most, std::abs(grey(i) - v));
            if (i) CHECK(grey(i) > grey(i - 1));
            if (i == 0 || i == n - 1) CHECK(std::abs(grey(i) - v) < 1e-3);
        }
        CHECK(most > 0.004 && most < 0.03);
    }
    // A cube file: comments, a title, a domain, red running fastest.
    std::string text = "\xEF\xBB\xBF# made by hand\r\nTITLE \"swap red and blue\"\r\nLUT_3D_SIZE 3\r\nDOMAIN_MIN 0 0 0\r\nDOMAIN_MAX 1 1 1\r\n\r\n";
    for (int b = 0; b < 3; ++b) for (int g = 0; g < 3; ++g) for (int r = 0; r < 3; ++r) text += std::to_string(b * 0.5) + " " + std::to_string(g * 0.5) + "\t" + std::to_string(r * 0.5) + "\r\n";
    ColorLut cube;
    std::string error;
    CHECK(parse_cube(text, cube, error));
    const auto c = cube.sample({0.9f, 0.3f, 0.1f});
    CHECK(std::abs(c[0] - 0.1f) < 1e-6f && std::abs(c[1] - 0.3f) < 1e-6f && std::abs(c[2] - 0.9f) < 1e-6f);
    const auto refused = [&](const std::string& t, const char* why) { ColorLut unused; if (parse_cube(t, unused, error) || error.find(why) == std::string::npos) { std::fprintf(stderr, "FAIL expected '%s', got '%s'\n", why, error.c_str()); std::exit(1); } };
    refused("", "fewer colours"); refused("LUT_3D_SIZE 65", "2 to 64"); refused("LUT_3D_SIZE 2\nLUT_3D_SIZE 2", "once"); refused("LUT_1D_SIZE 16", "only 3D");
    refused("0 0 0", "line 1: LUT_3D_SIZE has to come first"); refused("LUT_3D_SIZE 2\n0 0", "line 2: expected three"); refused("LUT_3D_SIZE 2\n0 0 nan", "expected three");
    refused(text + "0 0 0\n", "more colours"); refused(text.substr(0, text.size() - 30), "colours"); refused(replaced(text, "DOMAIN_MAX 1 1 1", "DOMAIN_MAX 1 0 1"), "above DOMAIN_MIN");
    std::puts("ok grades");
}
} // namespace

int main() {
    std::string error;
    const auto again = BiomeGraph::parse(standard(), error);
    if (!again) { std::fprintf(stderr, "FAIL %s\n", error.c_str()); return 1; }
    std::printf("programs: land %zu, surface %zu, growth %zu, tussocks %zu operations\n", again->land.operations(), again->surface.operations(), again->growth.operations(), again->scatter[BiomeGraph::CTussocks].operations());
    mistakes(); damage(); meaning(); grades();
}
