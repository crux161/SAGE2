// SPDX-License-Identifier: Apache-2.0
// M8 large-world core: LZ4 codec, deadline I/O, deterministic generation, chunk-file
// validation, multi-focus streaming, non-destructive overrides and 64-bit precision.
#include "world/world.hpp"
#include "world/lz4_block.hpp"
#include "world/prop_blob.hpp"
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <map>
#include <thread>

using namespace sage2;
using namespace sage2::world;
namespace fs = std::filesystem;

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); std::exit(1); } } while (0)

namespace {
fs::path root;
// cook_world for tests: says why it failed, which a bare CHECK would not.
auto cook(const std::string& path, const Sage2WorldCookDesc& desc, core::JobSystem* jobs) {
    errno = 0;
    auto result = cook_world(path, desc, jobs);
    if (!result) {
        const int code = errno;
        std::error_code ec;
        std::fprintf(stderr, "cook of %s failed: result %d, errno %d, folder %s, %.0f MiB free\n", path.c_str(), static_cast<int>(result.error()), code,
                     fs::exists(root, ec) ? "present" : "missing", static_cast<double>(fs::space(root.parent_path(), ec).available) / 1048576.0);
    }
    return result;
}

void lz4() {
    std::mt19937 rng{7};
    std::vector<std::byte> in(65536), packed(lz4_bound(65536)), out(65536);
    for (std::size_t size : {std::size_t{1}, std::size_t{5}, std::size_t{12}, std::size_t{13}, std::size_t{64}, std::size_t{4095}, std::size_t{65535}, std::size_t{65536}})
        for (int mode = 0; mode < 4; ++mode) {
            for (std::size_t i = 0; i < size; ++i)
                in[i] = static_cast<std::byte>(mode == 0 ? 0u : mode == 1 ? rng() : mode == 2 ? (i % 7u) : (rng() % 10u ? i / 97u : rng()));
            const auto n = lz4_compress({in.data(), size}, packed);
            CHECK(n != 0 && n <= lz4_bound(size));
            CHECK(lz4_decompress({packed.data(), n}, {out.data(), size}));
            CHECK(std::memcmp(in.data(), out.data(), size) == 0);
            // Exact-fill contract and truncation.
            if (size > 1) CHECK(!lz4_decompress({packed.data(), n}, {out.data(), size - 1}));
            if (size < out.size()) CHECK(!lz4_decompress({packed.data(), n}, {out.data(), size + 1}));
            CHECK(!lz4_decompress({packed.data(), n - 1}, {out.data(), size}));
        }
    // Hostile streams: only memory safety matters (ASan guards exact-size heap blocks).
    for (int i = 0; i < 20000; ++i) {
        std::vector<std::byte> bad(rng() % 96u), target(rng() % 300u);
        for (auto& b : bad) b = static_cast<std::byte>(rng());
        (void)lz4_decompress(bad, target);
    }
    std::vector<std::byte> mixed(1000), a(1000), b(1000);
    for (auto& v : mixed) v = static_cast<std::byte>(rng());
    shuffle32(mixed, a); unshuffle32(a, b);
    CHECK(mixed == b);
    std::puts("ok lz4");
}

// Writes a standard LZ4 frame so the reference `lz4` tool can check our block encoder.
void lz4_frame(const char* path) {
    std::vector<std::byte> in(65536), packed(lz4_bound(65536));
    for (std::size_t i = 0; i < in.size(); ++i) in[i] = static_cast<std::byte>((i * i / 311u) ^ (i >> 6));
    const auto n = static_cast<std::uint32_t>(lz4_compress(in, packed));
    // magic, FLG (v1, independent, no checksums), BD (64 KiB), HC = xxh32(FLG,BD)>>8.
    const unsigned char head[7] = {0x04, 0x22, 0x4d, 0x18, 0x60, 0x40, 0x82};
    const std::uint32_t end = 0;
    std::FILE* f = std::fopen(path, "wb"); CHECK(f);
    std::fwrite(head, 1, 7, f); std::fwrite(&n, 4, 1, f); std::fwrite(packed.data(), 1, n, f); std::fwrite(&end, 4, 1, f); std::fclose(f);
    f = std::fopen((std::string{path} + ".raw").c_str(), "wb"); CHECK(f);
    std::fwrite(in.data(), 1, in.size(), f); std::fclose(f);
}

struct Order { std::mutex m; std::vector<std::uint64_t> tags; std::vector<Sage2Result> results; std::atomic<int> gate{0}; std::atomic<int> count{0}; };
void io() {
    const auto path = (root / "io.bin").string();
    std::vector<std::byte> data(1 << 20);
    for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<std::byte>(i * 31u >> 3);
    std::FILE* f = std::fopen(path.c_str(), "wb"); CHECK(f); std::fwrite(data.data(), 1, data.size(), f); std::fclose(f);
    AsyncFile file;
    CHECK(!file.open((root / "missing").string()));
    CHECK(file.open(path, 1));
    CHECK(file.size() == data.size());
    Order order;
    std::vector<std::vector<std::byte>> buffers(8, std::vector<std::byte>(4096));
    const auto done = [](void* u, std::uint64_t tag, Sage2Result r) noexcept {
        auto& o = *static_cast<Order*>(u);
        if (tag == 0) while (o.gate.load() == 0) std::this_thread::yield(); // hold the only worker
        const std::lock_guard lock{o.m};
        o.tags.push_back(tag); o.results.push_back(r); ++o.count;
    };
    const auto now = steady_ns();
    file.submit({0, buffers[0], now, 0, done, &order});
    while (file.stats().queued != 0) std::this_thread::yield();
    const std::uint64_t later[] = {0, 500, 100, 300, 200, 400};
    for (std::uint64_t t = 1; t <= 5; ++t) file.submit({t * 8192, buffers[t], now + later[t] * 1'000'000'000ULL, t, done, &order});
    CHECK(file.set_deadline(1, now + 1)); // promoted from last to first
    CHECK(file.cancel(3));
    CHECK(!file.cancel(99));
    order.gate = 1;
    while (order.count.load() < 6) std::this_thread::yield();
    CHECK((order.tags == std::vector<std::uint64_t>{3, 0, 1, 2, 4, 5}));
    CHECK(order.results[0] == SAGE2_ERROR_ENGINE);
    for (std::size_t t : {0u, 1u, 2u, 4u, 5u}) CHECK(std::memcmp(buffers[t].data(), data.data() + t * 8192, 4096) == 0);
    std::vector<std::byte> past(4096);
    CHECK(!file.read_now(data.size() - 100, past));
    file.close();
    std::printf("ok io (%s)\n", AsyncFile::backend_name());
}

bool same(const NodeData& a, const NodeData& b) {
    auto eq = [](const auto& x, const auto& y) { return x.size() == y.size() && (x.empty() || std::memcmp(x.data(), y.data(), x.size() * sizeof(x[0])) == 0); };
    return eq(a.pages, b.pages) && eq(a.clusters, b.clusters) && eq(a.props, b.props) && eq(a.foliage, b.foliage) && eq(a.heights, b.heights);
}
void generation() {
    const Generator a{1}, b{1}, c{2};
    const OverrideSet none;
    const auto tree = a.build_tree();
    CHECK(tree.size() > 500 && tree.size() == b.build_tree().size());
    std::uint32_t volumes = 0;
    for (std::uint32_t i = 0; i < tree.size(); ++i) {
        volumes += tree[i].key.kind == NodeKind::Volume;
        for (std::uint32_t k = 0; k < tree[i].child_count; ++k) CHECK(tree[tree[i].first_child + k].parent == i);
    }
    CHECK(volumes > 50);
    std::uint32_t differs = 0;
    for (std::size_t i = 0; i < tree.size(); i += 137) {
        const auto x = a.cook(tree[i], none);
        CHECK(same(x, b.cook(tree[i], none)));
        differs += !same(x, c.cook(tree[i], none));
        if (tree[i].key.kind == NodeKind::Terrain) CHECK(x.page_count() >= 1 && !x.clusters.empty());
    }
    CHECK(differs > 0);
    // Neighbouring collision cells share their border samples exactly.
    const NodeDesc* west = nullptr; const NodeDesc* east = nullptr;
    for (const auto& n : tree) if (n.key.kind == NodeKind::Terrain && n.key.level == 0) for (const auto& m : tree)
        if (!west && m.key.kind == NodeKind::Terrain && m.key.level == 0 && m.key.z == n.key.z && m.key.x == n.key.x + 1) { west = &n; east = &m; }
    CHECK(west);
    const auto w = a.cook(*west, none), e = a.cook(*east, none);
    for (int z = 0; z < 64; ++z) CHECK(std::abs(w.heights[z * 64 + 63] - e.heights[z * 64]) < 2e-3f);
    // All five biomes dominate somewhere along the 10 km route.
    std::array<bool, kBiomes> seen{};
    for (double x = 0; x <= 10000; x += 50) {
        const auto v = a.biome_weights(x, a.route_point(x).z);
        float sum = 0;
        for (float q : v) sum += q;
        CHECK(std::abs(sum - 1.0f) < 1e-3f);
        seen[static_cast<std::size_t>(std::max_element(v.begin(), v.end()) - v.begin())] = true;
    }
    for (bool s : seen) CHECK(s);
    std::puts("ok generation");
}

void props() {
    using V = math::Vec3;
    struct Expect { PropMesh mesh; const char* name; V lo, hi; std::size_t most; }; // outer limits the placement code relies on
    constexpr Expect expect[] = {
        {kPropRoof, nullptr, {-4.4f, -2.1f, -4.4f}, {4.4f, 2.4f, 4.4f}, 8000}, {kPropPier, "pier", {-1.75f, -1.0f, -5.65f}, {1.75f, 0.0f, 5.65f}, 100},
        {kPropPlatform, nullptr, {-0.53f, -1.0f, -0.53f}, {0.53f, 0.0f, 0.53f}, 24},
        {kPropPillar, "pillar", {-0.62f, -0.05f, -0.62f}, {0.62f, 4.37f, 0.62f}, 1600}, {kPropWall, "wall", {-3.975f, -0.04f, -0.67f}, {3.975f, 3.91f, 0.67f}, 1600},
        {kPropBridge, "bridge", {-5.5f, -0.71f, -1.71f}, {5.5f, 2.41f, 1.71f}, 3000}, {kPropLantern, "lantern", {-0.64f, -0.02f, -0.64f}, {0.64f, 2.41f, 0.64f}, 3000},
        {kPropRockA, "rock_strata", {-1.2f, -0.9f, -1.2f}, {1.2f, 1.1f, 1.2f}, 1500}, {kPropRockB, "rock_boulder", {-1.2f, -0.9f, -1.2f}, {1.2f, 0.9f, 1.2f}, 1500},
        {kPropRockC, "rock_shard", {-1.2f, -0.9f, -1.2f}, {1.2f, 1.7f, 1.2f}, 1500}, {kPropFacade, "facade", {-0.526f, -0.001f, -0.526f}, {0.526f, 1.001f, 0.526f}, 3000},
        {kPropParapet, "parapet", {-4.0f, -0.26f, -0.2f}, {4.0f, 1.42f, 0.2f}, 1600}, {kPropGate, "gate", {-1.1f, -1.61f, -10.51f}, {1.1f, 12.4f, 10.51f}, 3000},
        {kPropShrine, "shrine", {-1.0f, -0.61f, -0.9f}, {1.0f, 2.8f, 1.2f}, 3000}, {kPropFinial, "finial", {-0.6f, -0.26f, -0.6f}, {0.6f, 4.03f, 0.6f}, 3000},
        {kPropSekisho, "sekisho", {-1.4f, -0.73f, -8.36f}, {3.3f, 6.1f, 8.36f}, 3000}, {kPropIchirizuka, "ichirizuka", {-4.9f, -0.91f, -4.9f}, {4.9f, 1.64f, 4.9f}, 3000},
        {kPropDohyo, "dohyo", {-0.52f, -0.22f, -0.48f}, {0.52f, 1.91f, 0.48f}, 3000}, {kPropJoyato, "joyato", {-0.63f, -0.29f, -0.63f}, {0.63f, 2.47f, 0.63f}, 3000},
        {kPropIshigaki, "ishigaki", {-0.01f, -0.4f, -2.35f}, {6.01f, 4.01f, 0.32f}, 2500}, {kPropIshigakiCorner, "ishigaki_corner", {-0.3f, -0.4f, -4.01f}, {4.01f, 4.01f, 0.32f}, 2500}};
    static_assert(std::size(expect) == kPropMeshCount);
    const auto blob = embedded_props();
    std::size_t total = 0;
    for (const auto& e : expect) {
        const auto tris = make_prop_mesh(e.mesh);
        CHECK(tris.size() >= 12 && tris.size() <= e.most);
        V lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        for (const auto& t : tris) {
            V p[3], face{};
            int k = 0;
            for (const auto& [v, n] : {std::pair{t.v0, t.n0}, std::pair{t.v1, t.n1}, std::pair{t.v2, t.n2}}) {
                p[k++] = {v[0], v[1], v[2]};
                lo = math::min3(lo, p[k - 1]); hi = math::max3(hi, p[k - 1]);
                CHECK(std::abs(math::length({n[0], n[1], n[2]}) - 1.0f) < 1e-3f);
                if (e.name) CHECK(v[3] >= 0.0f && v[3] < static_cast<float>(kPropMaterials) && n[3] >= 0.0f && n[3] <= 2.0f && v[3] == t.v0[3] && n[3] == t.n0[3]);
                face = face + V{n[0], n[1], n[2]};
            }
            const V g = math::cross(p[1] - p[0], p[2] - p[0]);
            if (e.name) CHECK(math::length(g) > 1e-9f && math::dot(g, face) > 0.0f); // not degenerate, wound outwards
        }
        for (int i = 0; i < 3; ++i) CHECK(lo[i] >= e.lo[i] - 1e-4f && hi[i] <= e.hi[i] + 1e-4f);
        if (e.name) { const auto d = decode_prop(blob, e.name); CHECK(d && d->size() == tris.size()); total += tris.size(); }
    }
    CHECK(total <= 60000); // the whole set
    // Props collide with their own triangles: nothing of the checkpoint may reach into its 4.6 x 3.4 m passage.
    for (const auto& t : make_prop_mesh(kPropSekisho)) {
        const float near = std::min({t.v0[2], t.v1[2], t.v2[2]}), far = std::max({t.v0[2], t.v1[2], t.v2[2]});
        const float low = std::min({t.v0[1], t.v1[1], t.v2[1]}), high = std::max({t.v0[1], t.v1[1], t.v2[1]});
        CHECK(near > 2.3f || far < -2.3f || low > 3.4f || high < 0.0f);
    }
    // Segments must still tile: joints lie on the nominal planes.
    for (const auto& [mesh, half] : {std::pair{kPropWall, 3.975f}, std::pair{kPropParapet, 4.0f}, std::pair{kPropBridge, 5.5f}}) {
        float lo = 0, hi = 0;
        for (const auto& t : make_prop_mesh(mesh)) for (const float* v : {t.v0, t.v1, t.v2}) { lo = std::min(lo, v[0]); hi = std::max(hi, v[0]); }
        CHECK(std::abs(lo + half) < 1e-4f && std::abs(hi - half) < 1e-4f);
    }

    CHECK(decode_prop(blob, "nothing").error() == PropBlobError::NotFound);
    CHECK(!decode_prop({}, "gate") && !decode_prop(blob.first(16), "gate") && !decode_prop(blob.first(blob.size() - 4), "gate"));
    std::mt19937 rng{11};
    for (int i = 0; i < 40; ++i) { // any flipped bit is noticed
        std::vector<std::byte> bad(blob.begin(), blob.end());
        bad[rng() % bad.size()] ^= static_cast<std::byte>(1u << (rng() % 8u));
        CHECK(!decode_prop(bad, "gate"));
    }
    // A matching checksum must not be enough: damage fields, re-sign, expect a clean refusal.
    const auto signed_with = [&](std::size_t at, auto value) {
        std::vector<std::byte> bad(blob.begin(), blob.end());
        std::memcpy(bad.data() + at, &value, sizeof value);
        const auto h = prop_blob_hash(std::span{bad}.subspan(kPropBlobHeaderBytes));
        std::memcpy(bad.data() + kPropBlobHashOffset, &h, sizeof h);
        return bad;
    };
    const auto word = [&](std::size_t at) { std::uint32_t w{}; std::memcpy(&w, blob.data() + at, 4); return w; };
    const std::size_t first = kPropBlobHeaderBytes; // record 0 is "bridge", in alphabetical order
    CHECK(decode_prop(signed_with(first + 60, 0u), "bridge"));
    for (const auto& [field, value] : {std::pair{40u, 0u}, {40u, ~3u}, {40u, 2u}, {44u, 65536u}, {44u, 0u}, {48u, ~3u}, {48u, 0u}, {52u, 4u}, {52u, ~0u - 3u}, {56u, 1u}, {16u, 0x7fc00000u}, {28u, 0xff800000u}})
        CHECK(decode_prop(signed_with(first + field, value), "bridge").error() == PropBlobError::Record);
    const std::size_t vertices = word(first + 40), indices = word(first + 48);
    CHECK(decode_prop(signed_with(vertices + 10, std::uint8_t{200}), "bridge").error() == PropBlobError::Vertex);
    CHECK(decode_prop(signed_with(vertices + 11, std::uint8_t{3}), "bridge").error() == PropBlobError::Vertex);
    CHECK(decode_prop(signed_with(indices, std::uint16_t{65535}), "bridge").error() == PropBlobError::Index);
    CHECK(decode_prop(signed_with(12, 0xffffffu), "bridge").error() == PropBlobError::Header);
    for (int i = 0; i < 300; ++i) (void)decode_prop(signed_with(kPropBlobHeaderBytes + rng() % (blob.size() - kPropBlobHeaderBytes - 4), rng()), "finial");
    std::printf("ok props: %zu sculpted triangles, %zu bytes\n", total, blob.size());
}

// Light: every blend of biomes keeps a low sun, and no short walk makes it jump.
void look() {
    std::mt19937 rng{5};
    std::uniform_real_distribution<float> u;
    for (int i = 0; i < 4000; ++i) {
        std::array<float, kBiomes> w{};
        float sum = 0;
        for (auto& v : w) sum += v = i < 5 ? 0.0f : u(rng) * u(rng);
        if (i < 5) w[static_cast<std::size_t>(i)] = sum = 1.0f;
        for (auto& v : w) v /= sum;
        const auto l = blend_look(w);
        CHECK(l.sun_elevation >= 15.0f && l.sun_elevation <= 25.0f);
        CHECK(l.fog_density > 0.0f && l.fog_density < 1.0f / 1000.0f && l.fog_falloff > 10.0f && l.sun_intensity > 0.0f);
    }
    const Generator g{1};
    auto before = blend_look(g.biome_weights(0, g.route_point(0).z));
    for (double x = 10; x <= 10000; x += 10) {
        const auto now = blend_look(g.biome_weights(x, g.route_point(x).z));
        CHECK(std::abs(now.sun_elevation - before.sun_elevation) < 0.5f && std::abs(now.sun_azimuth - before.sun_azimuth) < 1.0f);
        CHECK(std::abs(now.exposure_ev - before.exposure_ev) < 0.05f);
        before = now;
    }
    std::puts("ok look");
}

// What stands beside the road, for several worlds: on level ground, off the carriageway, and no torii without a shrine.
void roadside() {
    const OverrideSet none;
    for (std::uint64_t seed : {1ull, 2ull, 0x5A6E2ull}) {
        const Generator g{seed};
        std::array<int, 4> kinds{};
        for (const auto& f : g.road_features()) {
            ++kinds[f.kind];
            const auto& p = g.route().points[f.point];
            const double off = std::hypot(f.x - p.x, f.z - p.z);
            CHECK(f.kind == RoadFeature::Milestone || f.kind == RoadFeature::Shrine ? off > 9.0 && off < 16.0 : off < 0.01);
            CHECK(std::abs(g.height(f.x, f.z, none) - p.y) < 2.0 || f.kind == RoadFeature::Bridgehead);
        }
        CHECK(kinds[RoadFeature::Milestone] % 2 == 0);
        CHECK(kinds[RoadFeature::Milestone] >= 4 && kinds[RoadFeature::Shrine] >= 4 && kinds[RoadFeature::Checkpoint] >= 2 && kinds[RoadFeature::Bridgehead] >= 4);
        std::array<std::vector<std::pair<WorldPos, PropInstance>>, kPropMeshCount> all;
        for (const auto& node : g.build_tree()) {
            if (node.key.kind != NodeKind::Terrain || node.key.level > 3) continue;
            const auto data = g.cook(node, none);
            for (const auto& p : data.props) all[p.mesh].push_back({{data.origin.x + p.px, data.origin.y + p.py, data.origin.z + p.pz}, p});
        }
        CHECK(static_cast<int>(all[kPropGate].size()) == kinds[RoadFeature::Shrine] && all[kPropGate].size() == all[kPropShrine].size());
        CHECK(static_cast<int>(all[kPropIchirizuka].size()) == kinds[RoadFeature::Milestone] && static_cast<int>(all[kPropSekisho].size()) == kinds[RoadFeature::Checkpoint]);
        for (const auto& [at, gate] : all[kPropGate]) {
            const auto s = std::min_element(all[kPropShrine].begin(), all[kPropShrine].end(), [&, a = at](const auto& l, const auto& r) { return std::hypot(l.first.x - a.x, l.first.z - a.z) < std::hypot(r.first.x - a.x, r.first.z - a.z); });
            const double dx = s->first.x - at.x, dz = s->first.z - at.z, d = std::hypot(dx, dz);
            CHECK(d > 3.0 && d < 8.0);
            CHECK(std::abs(std::cos(gate.yaw) * dx - std::sin(gate.yaw) * dz) > 0.98 * d); // its passage (local X) leads to the shrine
            CHECK(std::sin(s->second.yaw) * dx + std::cos(s->second.yaw) * dz < -0.98 * d); // which looks back at it (local +Z)
        }
        // Podiums reach the ground: under every wall's toe there is either terrain or another tier.
        std::map<std::pair<long, long>, std::vector<WorldPos>> stones;
        for (const auto& [at, p] : all[kPropIshigakiCorner]) stones[{std::lround(at.x / 8.0), std::lround(at.z / 8.0)}].push_back(at);
        for (const auto& [at, p] : all[kPropIshigakiCorner]) {
            bool held = g.height(at.x, at.z, none) > at.y;
            for (int i = -1; i <= 1; ++i) for (int j = -1; j <= 1; ++j)
                if (const auto near = stones.find({std::lround(at.x / 8.0) + i, std::lround(at.z / 8.0) + j}); near != stones.end())
                    for (const auto& b : near->second) held = held || (std::abs(b.y + 4.0 - at.y) < 0.01 && std::hypot(b.x - at.x, b.z - at.z) < 2.0);
            CHECK(held);
        }
        for (const auto mesh : {kPropGate, kPropShrine, kPropLantern, kPropDohyo, kPropJoyato}) for (const auto& [at, p] : all[mesh]) CHECK(g.sample(at.x, at.z, none).road_distance > 5.0f);
        std::printf("ok roadside %llx: %d mounds, %d shrines, %d checkpoints, %d bridgeheads, %zu towers, %zu podium walls\n", static_cast<unsigned long long>(seed), kinds[0], kinds[1], kinds[2], kinds[3], all[kPropPlatform].size(), all[kPropIshigaki].size());
    }
}

struct Sink final : NodeSink {
    std::vector<std::uint8_t> live; std::uint32_t commits{}, releases{};
    bool commit_node(std::uint32_t n, const NodeData&) override { if (live.size() <= n) live.resize(n + 1); CHECK(!live[n]); live[n] = 1; ++commits; return true; }
    void release_node(std::uint32_t n) override { CHECK(live[n]); live[n] = 0; ++releases; }
    std::uint32_t count() const { std::uint32_t c = 0; for (auto v : live) c += v; return c; }
};
void settle(World& w, WorldPos p, int frames = 4000) {
    for (int i = 0; i < frames; ++i) {
        w.update(p, 1.0f / 60.0f);
        const auto s = w.stats();
        bool complete = s.inflight_nodes == 0 && s.resident_pages <= s.page_budget && i > 40;
        if (complete) { std::vector<Sage2WorldNodeInfo> n; w.nodes_snapshot(n); for (const auto& v : n) complete = complete && (v.foci_mask == 0 || v.state >= 2); }
        if (complete) return;
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    const auto s = w.stats();
    std::vector<Sage2WorldNodeInfo> n; w.nodes_snapshot(n);
    std::uint32_t missing = 0, wanted_pages = 0;
    for (const auto& v : n) { missing += v.foci_mask != 0 && v.state < 2; wanted_pages += v.foci_mask != 0 ? v.pages : 0; }
    std::fprintf(stderr, "unsettled: inflight %u missing %u pages %u (wanted %u) budget %u stalls %llu failures %llu\n", s.inflight_nodes, missing, s.resident_pages, wanted_pages,
                 s.page_budget, static_cast<unsigned long long>(s.budget_stalls), static_cast<unsigned long long>(s.decode_failures));
    CHECK(!"streaming did not settle");
}
void streaming() {
    core::JobSystem jobs{{4, 2048, 8192, 1}};
    const auto path = (root / "world.s2w").string();
    CHECK(!World::open(path, &jobs, nullptr, nullptr));
    const auto cooked = cook(path, {1, 0, 0}, &jobs);
    CHECK(cooked);
    std::printf("cook: %u nodes, %u chunks, %.1f -> %.1f MiB, %llu tris, %.2f s\n", cooked->nodes, cooked->chunks, static_cast<double>(cooked->raw_bytes) / 1048576.0,
                static_cast<double>(cooked->file_bytes) / 1048576.0, static_cast<unsigned long long>(cooked->triangles), cooked->seconds);
    Sink sink;
    {
        auto opened = World::open(path, &jobs, nullptr, &sink);
        CHECK(opened);
        auto& w = **opened;
        const auto a = w.generator().route_point(500), b = w.generator().route_point(9000);
        settle(w, a);
        auto s = w.stats();
        CHECK(s.decode_failures == 0 && s.nodes_generated == 0 && s.bytes_read > 0 && s.resident_nodes == sink.count());
        CHECK(s.resident_pages <= s.page_budget);
        // Streamed bytes reproduce the generator exactly.
        for (const auto& d : w.draw_list()) CHECK(same(*w.resident(d.node), w.generator().cook(w.desc(d.node), {})));
        // Second focus 8.5 km away keeps fine cells there while the camera stays put.
        auto fine_near = [&](WorldPos p) {
            std::uint32_t n = 0;
            for (std::uint32_t i = 0; i < w.node_count(); ++i) n += w.resident(i) && w.desc(i).key.level == 0 && w.desc(i).bounds.distance(p) < 60.0;
            return n;
        };
        CHECK(fine_near(a) > 0 && fine_near(b) == 0);
        const Sage2WorldPosition focus[] = {{b.x, b.y, b.z}};
        w.set_foci(focus);
        settle(w, a);
        CHECK(fine_near(a) > 0 && fine_near(b) > 0 && w.stats().foci == 2);
        std::vector<Sage2WorldNodeInfo> nodes;
        w.nodes_snapshot(nodes);
        std::uint32_t only_camera = 0, only_focus = 0, both = 0;
        for (const auto& n : nodes) { only_camera += n.foci_mask == 1; only_focus += n.foci_mask == 2; both += n.foci_mask == 3; }
        CHECK(only_camera && only_focus && both);
        w.set_foci({});
        settle(w, a);
        for (int i = 0; i < 400; ++i) w.update(a, 1.0f / 60.0f);
        CHECK(fine_near(b) == 0 && fine_near(a) > 0);
        // Overrides: regenerate in memory, then removal restores the cooked bytes.
        const double before = w.sample_surface(a).height;
        const auto id = w.add_override({{a.x, a.y, a.z}, 40.0f, 12.0f, SAGE2_WORLD_OVERRIDE_RAISE, 0});
        CHECK(w.sample_surface(a).height > before + 5.0);
        settle(w, a);
        CHECK(w.stats().nodes_generated > 0);
        bool changed = false;
        for (const auto& d : w.draw_list()) changed = changed || !same(*w.resident(d.node), w.generator().cook(w.desc(d.node), {}));
        CHECK(changed);
        CHECK(w.remove_override(id) && !w.remove_override(id));
        CHECK(w.sample_surface(a).height == before);
        settle(w, a);
        for (const auto& d : w.draw_list()) CHECK(same(*w.resident(d.node), w.generator().cook(w.desc(d.node), {})));
        // Far too small a budget degrades detail but still settles with full cover.
        auto tight = w.settings();
        tight.vram_page_budget = 600;
        w.set_settings(tight);
        settle(w, a, 9000);
        CHECK(w.stats().resident_pages <= 600 && !w.draw_list().empty());
        w.set_settings(default_world_settings());
        // 10 km at 100 m/s: no holes in cover, bounded pages, budgeted main thread.
        for (int i = 0; i <= 6000; ++i) {
            auto p = w.generator().route_point(i * (10000.0 / 6000.0));
            p.y += 6.0;
            w.update(p, 1.0f / 60.0f);
            if (i % 8 == 0) std::this_thread::sleep_for(std::chrono::milliseconds{1});
            CHECK(!w.draw_list().empty());
        }
        s = w.stats();
        CHECK(s.peak_resident_pages <= s.page_budget && s.decode_failures == 0);
        std::printf("traverse: %llu in, %llu out, peak %u/%u pages, main p50 %.3f p95 %.3f p99 %.3f max %.3f ms, fallback frames %llu, stalls %llu\n",
                    static_cast<unsigned long long>(s.nodes_streamed_in), static_cast<unsigned long long>(s.nodes_evicted), s.peak_resident_pages, s.page_budget,
                    static_cast<double>(s.main_ms_p50), static_cast<double>(s.main_ms_p95), static_cast<double>(s.main_ms_p99), static_cast<double>(s.main_ms_max),
                    static_cast<unsigned long long>(s.coarse_fallback_frames), static_cast<unsigned long long>(s.budget_stalls));
    }
    CHECK(sink.count() == 0 && sink.commits == sink.releases);
    // Destruction with reads and decodes in flight must be clean.
    { auto w = World::open(path, &jobs, nullptr, nullptr); CHECK(w); for (int i = 0; i < 3; ++i) (*w)->update({4000, 100, 0}, 0.016f); }

    std::puts("ok streaming");
}

void corruption() {
    core::JobSystem jobs{{4, 2048, 8192, 1}};
    const auto path = (root / "world.s2w").string();
    CHECK(cook(path, {1, 0, 0}, &jobs));
    // Corruption: damaged index is refused; damaged payload is counted, never committed.
    std::vector<char> bytes(static_cast<std::size_t>(fs::file_size(path)));
    std::FILE* f = std::fopen(path.c_str(), "rb"); CHECK(f && std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size()); std::fclose(f);
    auto write = [&](const std::vector<char>& v, std::size_t n) { const auto p = (root / "bad.s2w").string(); std::FILE* o = std::fopen(p.c_str(), "wb"); CHECK(o); std::fwrite(v.data(), 1, n, o); std::fclose(o); return p; };
    CHECK(!World::open(write(bytes, bytes.size() - 1), &jobs, nullptr, nullptr));
    CHECK(!World::open(write(bytes, 40), &jobs, nullptr, nullptr));
    auto index_bad = bytes; index_bad[bytes.size() - 9] ^= 1;
    CHECK(!World::open(write(index_bad, bytes.size()), &jobs, nullptr, nullptr));
    auto payload_bad = bytes; for (std::size_t i = 64 + 20; i < bytes.size() / 2; i += 4096) payload_bad[i] ^= 0x55;
    auto damaged = World::open(write(payload_bad, bytes.size()), &jobs, nullptr, nullptr);
    CHECK(damaged);
    for (int i = 0; i < 200; ++i) { (*damaged)->update({500, 50, 0}, 0.016f); std::this_thread::sleep_for(std::chrono::milliseconds{1}); }
    CHECK((*damaged)->stats().decode_failures > 0);
    std::puts("ok corruption");
}

// ---- Findings of the M8 adversarial review, kept as regressions -----------------
struct RawNode { double min[3], max[3], origin[3]; std::uint32_t kind, level; std::int32_t x, y, z; std::uint32_t parent, first_child, child_count, island; std::uint32_t rest[11]; std::uint64_t offset; };
struct WorldFile { // edits the index of a cooked file and re-signs it, as an attacker would
    std::vector<std::byte> bytes;
    std::vector<RawNode> table; // the index is not aligned inside the file
    explicit WorldFile(const std::string& path) : bytes(static_cast<std::size_t>(fs::file_size(path))) { std::FILE* f = std::fopen(path.c_str(), "rb"); CHECK(f && std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size()); std::fclose(f); table.resize(nodes()); std::memcpy(table.data(), bytes.data() + index(), table.size() * sizeof(RawNode)); }
    template<class T> T& at(std::size_t o) { return *reinterpret_cast<T*>(bytes.data() + o); }
    std::uint32_t nodes() { return at<std::uint32_t>(24); }
    std::size_t index() { return static_cast<std::size_t>(at<std::uint64_t>(32)); }
    static_assert(sizeof(RawNode) == 160);
    RawNode& node(std::uint32_t i) { return table[i]; }
    std::string save(const char* name) {
        std::memcpy(bytes.data() + index(), table.data(), table.size() * sizeof(RawNode));
        std::uint64_t h = 14695981039346656037ULL;
        for (std::size_t i = index(); i < bytes.size(); ++i) { h ^= static_cast<std::uint64_t>(bytes[i]); h *= 1099511628211ULL; }
        at<std::uint64_t>(48) = h;
        const auto p = (root / name).string(); std::FILE* o = std::fopen(p.c_str(), "wb"); CHECK(o); CHECK(std::fwrite(bytes.data(), 1, bytes.size(), o) == bytes.size()); std::fclose(o); return p;
    }
};
struct SmallSink final : NodeSink { // a GPU whose foliage pool is far too small
    std::vector<std::uint32_t> held; std::uint32_t used{}, capacity{}; std::uint64_t refused{};
    bool commit_node(std::uint32_t n, const NodeData& d) override {
        if (held.size() <= n) held.resize(n + 1);
        const auto need = static_cast<std::uint32_t>(d.foliage.size());
        if (used + need > capacity) { ++refused; return false; }
        held[n] = need; used += need; return true;
    }
    void release_node(std::uint32_t n) override { used -= held[n]; held[n] = 0; }
    float usage() const override { return static_cast<float>(used) / static_cast<float>(capacity); }
};
void robust() {
    core::JobSystem jobs{{4, 2048, 8192, 1}};
    const auto path = (root / "world.s2w").string();
    CHECK(cook(path, {1, 0, 0}, &jobs));
    { WorldFile f{path}; CHECK(World::open(f.save("same.s2w"), &jobs, nullptr, nullptr)); }
    const auto refused = [&](const char* what, auto&& edit) { WorldFile f{path}; edit(f); if (World::open(f.save("bad.s2w"), &jobs, nullptr, nullptr)) { std::fprintf(stderr, "accepted: %s\n", what); CHECK(false); } };
    std::uint32_t inner = 0;
    { WorldFile f{path}; while (f.node(inner).child_count == 0 || f.node(inner).parent == UINT32_MAX) ++inner; }
    refused("shared children", [&](WorldFile& f) { f.node(0).first_child = f.node(1).first_child; f.node(0).child_count = f.node(1).child_count; });
    refused("wrong parent", [&](WorldFile& f) { f.node(f.node(inner).first_child).parent = 0; });
    refused("level does not fall", [&](WorldFile& f) { f.node(f.node(inner).first_child).level = f.node(inner).level; });
    refused("orphan", [&](WorldFile& f) { f.node(inner).child_count -= 1; });
    refused("origin off its key", [&](WorldFile& f) { f.node(inner).origin[0] = 1e18; });
    refused("bounds off its key", [&](WorldFile& f) { f.node(inner).max[2] += 1.0; });
    refused("no payload", [&](WorldFile& f) { f.node(inner).rest[0] = 0; });
    refused("huge raw size", [&](WorldFile& f) { f.node(inner).rest[4] = 65000; f.node(inner).rest[1] += 65000u * 65536u; });

    std::unique_ptr<World> opened;
    const auto open = [&](const std::string& p, NodeSink* sink) -> World& { auto w = World::open(p, &jobs, nullptr, sink); CHECK(w); opened = std::move(*w); return *opened; };
    // Damaged payload near the camera: healthy nodes still load, the damaged ones come back from the generator.
    {
        auto& w = open(path, nullptr);
        const auto a = w.generator().route_point(2500);
        std::vector<std::pair<double, std::uint32_t>> near;
        for (std::uint32_t i = 0; i < w.node_count(); ++i) if (w.desc(i).key.level == 1) near.push_back({w.desc(i).bounds.distance(a), i});
        std::sort(near.begin(), near.end());
        WorldFile f{path};
        for (int k = 0; k < 12; ++k) {
            const auto at = static_cast<std::size_t>(f.node(near[static_cast<std::size_t>(k)].second).offset);
            CHECK(at >= 64 && at < f.index());
            for (int b = 0; b < 40; ++b) f.bytes[at + 100 + static_cast<std::size_t>(b)] ^= std::byte{0x5a};
        }
        auto& d = open(f.save("damaged.s2w"), nullptr);
        settle(d, a);
        const auto s = d.stats();
        CHECK(s.decode_failures >= 12 && s.decode_failures <= 60 && s.nodes_generated >= 12 && s.bytes_read < 120u << 20);
        for (const auto& n : d.draw_list()) CHECK(same(*d.resident(n.node), d.generator().cook(d.desc(n.node), {})));
    }
    // A full GPU pool costs detail, never progress, and detail does not bounce.
    {
        SmallSink sink; sink.capacity = 260000;
        auto& w = open(path, &sink);
        const auto a = w.generator().route_point(3000), b = w.generator().route_point(6200);
        const Sage2WorldPosition foci[] = {{a.x + 700, a.y, a.z}, {b.x, b.y, b.z}, {a.x - 900, a.y, a.z}};
        w.set_foci(foci);
        settle(w, a, 9000);
        CHECK(sink.refused > 0 && !w.draw_list().empty());
        const auto still = sink.refused;
        for (int i = 0; i < 600; ++i) w.update(a, 1.0f / 60.0f);
        CHECK(sink.refused == still);
        w.set_foci({});
        settle(w, w.generator().route_point(9500), 9000);
        opened.reset();
        CHECK(sink.used == 0);
    }
    // The smallest budget with every focus in use still settles on a complete cover.
    {
        auto& w = open(path, nullptr);
        auto tight = w.settings(); tight.vram_page_budget = 256; tight.detail = 2.0f; w.set_settings(tight);
        std::vector<Sage2WorldPosition> foci;
        for (int i = 0; i < 8; ++i) { const auto p = w.generator().route_point(1200.0 * i + 300.0); foci.push_back({p.x, p.y, p.z}); }
        w.set_foci(foci);
        settle(w, w.generator().route_point(5000), 9000);
        CHECK(w.stats().resident_pages <= 256 && w.draw_list().size() >= 28);
    }
    // No commit budget at all (a frame slower than the budget) still makes progress.
    {
        auto& w = open(path, nullptr);
        auto starved = w.settings(); starved.commit_budget_ms = 0.0f; w.set_settings(starved);
        for (int i = 0; i < 1200; ++i) { w.update(w.generator().route_point(3000), 1.0f / 60.0f); std::this_thread::sleep_for(std::chrono::milliseconds{1}); }
        CHECK(w.stats().nodes_streamed_in > 200);
    }
    // Tall edits move the bounds that streaming measures; removal restores them exactly.
    {
        auto& w = open(path, nullptr);
        auto a = w.generator().route_point(2500);
        const auto fine = [&](WorldPos p) { for (std::uint32_t i = 0; i < w.node_count(); ++i) if (w.resident(i) && w.desc(i).key.level == 0 && w.desc(i).key.kind == NodeKind::Terrain && w.desc(i).bounds.distance(p) == 0.0) return true; return false; };
        const auto id = w.add_override({{a.x, 0, a.z}, 400.0f, 900.0f, SAGE2_WORLD_OVERRIDE_RAISE, 0});
        CHECK(id);
        const WorldPos top{a.x, w.sample_surface({a.x, 1e4, a.z}).height, a.z};
        settle(w, top + WorldPos{0, 2, 0});
        CHECK(fine(top));
        std::vector<Sage2WorldNodeInfo> before, after;
        CHECK(w.remove_override(id));
        w.nodes_snapshot(after);
        auto fresh = World::open(path, &jobs, nullptr, nullptr); CHECK(fresh); (*fresh)->nodes_snapshot(before);
        for (std::size_t i = 0; i < before.size(); ++i) CHECK(before[i].bounds_max.y == after[i].bounds_max.y && before[i].bounds_min.y == after[i].bounds_min.y);
        for (std::uint32_t i = 0; i < SAGE2_WORLD_MAX_OVERRIDES; ++i) CHECK(w.add_override({{1e6, 0, 0}, 1.0f, 1.0f, SAGE2_WORLD_OVERRIDE_RAISE, 0}));
        CHECK(w.add_override({{1e6, 0, 0}, 1.0f, 1.0f, SAGE2_WORLD_OVERRIDE_RAISE, 0}) == 0);
    }
    // Surface tiles: bounded when unread, and only tiles the camera still wants are delivered.
    {
        Sink sink;
        auto& w = open(path, &sink);
        for (int i = 0; i <= 1500; ++i) { w.update(w.generator().route_point(i * 6.0), 1.0f / 60.0f); if (i % 4 == 0) std::this_thread::sleep_for(std::chrono::milliseconds{1}); }
        const auto end = w.generator().route_point(9000);
        for (int i = 0; i < 400; ++i) { w.update(end, 1.0f / 60.0f); std::this_thread::sleep_for(std::chrono::milliseconds{1}); }
        std::size_t total = 0;
        for (;;) {
            const auto tiles = w.take_surface_tiles(8);
            if (tiles.empty()) break;
            total += tiles.size();
            for (const auto& t : tiles) { const double size = kSurfaceTexel[t.level] * kSurfaceTileTexels; CHECK(std::abs(t.x * size - end.x) <= size * 5.0 && std::abs(t.z * size - end.z) <= size * 5.0); }
        }
        CHECK(total > 0 && total <= kSurfaceLevels * kSurfaceTiles * kSurfaceTiles);
        opened.reset();
        auto& headless = open(path, nullptr);
        for (int i = 0; i < 200; ++i) { headless.update(end, 1.0f / 60.0f); std::this_thread::sleep_for(std::chrono::milliseconds{1}); }
        CHECK(headless.take_surface_tiles(8).empty());
        opened.reset();
    }
    // Neighbouring tiles up to two levels apart leave no see-through gap below the finer edge.
    {
        const Generator g{1};
        const auto tree = g.build_tree();
        std::map<std::array<std::int32_t, 3>, const NodeDesc*> tiles;
        for (const auto& n : tree) if (n.key.kind == NodeKind::Terrain) tiles[{static_cast<std::int32_t>(n.key.level), n.key.x, n.key.z}] = &n;
        double worst = 0;
        for (const auto& [key, n] : tiles) for (std::int32_t up = 1; up <= 2 && key[0] + up < 5; ++up) {
            const double size = level_size(n->key.level), step = size / kTerrainQuads, big = level_size(static_cast<std::uint32_t>(key[0] + up)), bs = big / kTerrainQuads;
            const double edge = n->origin.x + size;
            if (std::fmod(edge, big) != 0.0) continue; // only where the coarser lattice also has an edge
            for (std::uint32_t k = 0; k <= kTerrainQuads; k += 7) {
                const double z = n->origin.z + k * step, u = z / bs, lo = std::floor(u);
                const double coarse = g.height(edge, lo * bs, {}) * (lo + 1 - u) + g.height(edge, (lo + 1) * bs, {}) * (u - lo);
                worst = std::max(worst, (g.height(edge, z, {}) - coarse) - (3.0 + step * 8.0));
            }
        }
        std::printf("worst uncovered edge gap %.2f m\n", worst);
        CHECK(worst <= 0.0);
    }
    std::puts("ok robust");
}

void precision() {
    WorldPos origin{};
    // The rendered separation of two points 1 mm apart is unchanged 10 000 km out,
    // where a float32 world position has a 1 m step.
    for (double far : {0.0, 1e4, 1e6, 1e7}) {
        const WorldPos camera{far + 0.123, 50, -far};
        (void)rebase_origin(origin, camera);
        const auto a = to_render({far + 3.0, 50, -far}, origin), b = to_render({far + 3.001, 50, -far}, origin);
        CHECK(std::abs((b.x - a.x) - 0.001f) < 5e-5f);
        CHECK(std::abs(a.x) < 600.0f);
    }
    CHECK(static_cast<float>(1e7 + 3.001) == static_cast<float>(1e7 + 3.0)); // what float32 would have done
    // Rebases are exact lattice steps: relative geometry is bit-identical in doubles.
    WorldPos o{}; int rebases = 0;
    for (double x = 0; x < 10000; x += 1.7) { const WorldPos old = o; if (rebase_origin(o, {x, 0, 0})) { ++rebases; CHECK(std::fmod(o.x - old.x, kOriginSnap) == 0.0); } CHECK(std::abs(x - o.x) <= kOriginHysteresis); }
    CHECK(rebases > 15 && rebases < 45);
    std::puts("ok precision");
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--lz4-frame") == 0) { lz4_frame(argv[2]); return 0; }
    // Tests run side by side and can start in the same clock tick: claim a folder nobody else has.
    std::random_device random;
    do root = fs::temp_directory_path() / ("sage2_world_test_" + std::to_string(steady_ns()) + "_" + std::to_string(random()));
    while (!fs::create_directory(root));
    const std::string part = argc == 2 ? argv[1] : "";
    if (part.empty() || part == "core") { lz4(); io(); precision(); props(); look(); generation(); }
    if (part.empty() || part == "roadside") roadside();
    if (part.empty() || part == "streaming") streaming();
    if (part.empty() || part == "corruption") corruption();
    if (part.empty() || part == "robust") robust();
    std::error_code ec;
    fs::remove_all(root, ec);
    std::puts("OK: M8 world core");
}
