// SPDX-License-Identifier: Apache-2.0
// M8 large-world core: LZ4 codec, deadline I/O, deterministic generation, chunk-file
// validation, multi-focus streaming, non-destructive overrides and 64-bit precision.
#include "world/world.hpp"
#include "world/lz4_block.hpp"
#include "world/prop_blob.hpp"
#include "world/river_flow.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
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
    core::JobSystem jobs{{4, 2048, 8192, 1}};
    const Generator a = make_generator(1, &jobs), b = make_generator(1, nullptr), c = make_generator(2, &jobs);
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
        {kPropIshigaki, "ishigaki", {-0.01f, -0.4f, -2.35f}, {6.01f, 4.01f, 0.32f}, 2500}, {kPropIshigakiCorner, "ishigaki_corner", {-0.3f, -0.4f, -4.01f}, {4.01f, 4.01f, 0.32f}, 2500},
        {kPropNurseLog, "nurse_log", {-3.1f, -0.2f, -0.8f}, {3.2f, 2.0f, 1.0f}, 3000}, {kPropSplitLog, "split_log", {-1.7f, -0.2f, -0.6f}, {2.0f, 1.0f, 1.4f}, 3000},
        {kPropSnag, "snag", {-2.3f, -0.7f, -3.0f}, {2.0f, 5.0f, 2.7f}, 3000}, {kPropErratic, "erratic", {-1.8f, -1.1f, -1.3f}, {1.8f, 2.0f, 1.3f}, 500},
        {kPropShelf, "shelf", {-2.2f, -0.4f, -1.0f}, {2.2f, 0.8f, 1.4f}, 900}, {kPropScree, "scree", {-0.9f, -0.4f, -0.6f}, {1.0f, 0.5f, 0.6f}, 2600},
        {kPropKeep, "keep", {-7.0f, -6.0f, -7.0f}, {7.0f, 22.8f, 8.7f}, 4500}, {kPropWaterTower, "water_tower", {-4.7f, -5.0f, -5.3f}, {4.7f, 13.3f, 4.9f}, 2000},
        {kPropMarket, "market", {-6.8f, -2.0f, -5.0f}, {6.8f, 7.1f, 5.0f}, 1200}, {kPropHoistDepot, "hoist_depot", {-5.9f, -6.0f, -5.4f}, {5.9f, 13.4f, 7.4f}, 3500},
        {kPropShopfront, "shopfront", {-2.2f, -1.2f, -4.8f}, {2.2f, 6.9f, 4.8f}, 1200}, {kPropGranary, "granary", {-5.0f, -4.0f, -4.0f}, {5.0f, 10.1f, 4.0f}, 1500},
        {kPropRowHouse, "row_house", {-2.2f, -1.2f, -3.7f}, {2.2f, 6.9f, 3.7f}, 1200}, {kPropTenement, "tenement", {-4.2f, -1.6f, -3.8f}, {4.2f, 13.9f, 4.1f}, 3000},
        {kPropCourtyard, "courtyard", {-5.7f, -1.6f, -5.8f}, {5.7f, 7.5f, 5.6f}, 2500}, {kPropSlopeHouse, "slope_house", {-3.8f, -6.0f, -3.9f}, {3.8f, 10.0f, 4.8f}, 3600},
        {kPropDuplex, "duplex", {-4.6f, -6.0f, -4.8f}, {4.6f, 9.7f, 4.8f}, 2600}, {kPropStiltHouse, "stilt_house", {-3.8f, -6.0f, -4.0f}, {3.8f, 10.0f, 4.1f}, 2600},
        {kPropCurtain, "curtain", {-16.0f, -8.0f, -6.0f}, {16.0f, 25.4f, 6.3f}, 400}, {kPropBastion, "bastion", {-12.0f, -8.0f, -12.0f}, {12.0f, 37.4f, 12.0f}, 1500},
        {kPropSpireTower, "spire_tower", {-8.0f, -8.0f, -8.0f}, {8.0f, 41.1f, 8.0f}, 3000}, {kPropPalace, "palace", {-16.0f, -6.0f, -16.0f}, {16.0f, 49.7f, 16.0f}, 5000},
        {kPropGrandStair, "grand_stair", {-9.5f, -6.0f, -20.1f}, {9.5f, 20.5f, 20.1f}, 3000}, {kPropCityGate, "city_gate", {-16.0f, -16.0f, -9.4f}, {16.0f, 24.4f, 9.1f}, 500},
        {kPropTerraceWall, "terrace_wall", {-4.0f, -20.0f, -1.21f}, {4.0f, 1.14f, 6.76f}, 300},
        {kPropRockTidal, "rock_tidal", {-1.25f, -0.9f, -1.2f}, {1.25f, 1.1f, 1.2f}, 1800}, {kPropRockSlab, "rock_slab", {-1.2f, -0.9f, -1.2f}, {1.2f, 1.2f, 1.2f}, 1800},
        {kPropRockTor, "rock_tor", {-1.2f, -0.9f, -1.2f}, {1.2f, 1.1f, 1.2f}, 1900}, {kPropRockCut, "rock_cut", {-1.2f, -0.9f, -1.2f}, {1.2f, 1.1f, 1.2f}, 200},
        {kPropRockColumn, "rock_column", {-1.2f, -0.9f, -1.2f}, {1.2f, 1.5f, 1.2f}, 500},
        {kPropRiverBoulder, "river_boulder", {-1.2f, -0.8f, -1.0f}, {1.2f, 0.8f, 1.0f}, 1100}, {kPropRiverBlock, "river_block", {-1.0f, -0.8f, -0.8f}, {1.0f, 0.8f, 0.8f}, 900},
        {kPropRiverCobbles, "river_cobbles", {-2.4f, -0.3f, -1.9f}, {2.3f, 0.4f, 1.9f}, 3000}, {kPropRiverShingle, "river_shingle", {-2.4f, -0.3f, -1.9f}, {2.3f, 0.4f, 1.9f}, 3200},
        {kPropDriftwood, "driftwood", {-3.2f, -0.4f, -1.2f}, {3.0f, 1.3f, 1.2f}, 900}, {kPropDriftPile, "drift_pile", {-2.6f, -0.4f, -2.6f}, {2.6f, 1.4f, 2.6f}, 1400},
        {kPropRoots, nullptr, {-0.1f, -0.2f, -1.5f}, {2.5f, 0.2f, 1.5f}, 1100}};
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
    CHECK(total <= 92000); // the whole set
    // Props collide with their own triangles: nothing of the checkpoint may reach into its 4.6 x 3.4 m passage.
    for (const auto& t : make_prop_mesh(kPropSekisho)) {
        const float near = std::min({t.v0[2], t.v1[2], t.v2[2]}), far = std::max({t.v0[2], t.v1[2], t.v2[2]});
        const float low = std::min({t.v0[1], t.v1[1], t.v2[1]}), high = std::max({t.v0[1], t.v1[1], t.v2[1]});
        CHECK(near > 2.3f || far < -2.3f || low > 3.4f || high < 0.0f);
    }
    // Segments must still tile: joints lie on the nominal planes.
    for (const auto& [mesh, half] : {std::pair{kPropWall, 3.975f}, std::pair{kPropParapet, 4.0f}, std::pair{kPropBridge, 5.5f}, std::pair{kPropCurtain, 16.0f}, std::pair{kPropTerraceWall, 4.0f}}) {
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
    const std::size_t first = kPropBlobHeaderBytes; // record 0, whichever name sorts first
    const std::string victim{reinterpret_cast<const char*>(blob.data() + first)};
    CHECK(decode_prop(signed_with(first + 60, 0u), victim));
    for (const auto& [field, value] : {std::pair{40u, 0u}, {40u, ~3u}, {40u, 2u}, {44u, 65536u}, {44u, 0u}, {48u, ~3u}, {48u, 0u}, {52u, 4u}, {52u, ~0u - 3u}, {56u, 1u}, {16u, 0x7fc00000u}, {28u, 0xff800000u}})
        CHECK(decode_prop(signed_with(first + field, value), victim).error() == PropBlobError::Record);
    const std::size_t vertices = word(first + 40), indices = word(first + 48);
    CHECK(decode_prop(signed_with(vertices + 10, std::uint8_t{200}), victim).error() == PropBlobError::Vertex);
    CHECK(decode_prop(signed_with(vertices + 11, std::uint8_t{3}), victim).error() == PropBlobError::Vertex);
    CHECK(decode_prop(signed_with(indices, std::uint16_t{65535}), victim).error() == PropBlobError::Index);
    CHECK(decode_prop(signed_with(12, 0xffffffu), victim).error() == PropBlobError::Header);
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
    const Generator g{1}; // the light does not depend on erosion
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
std::vector<NodeData> cook_all(const Generator& g, const std::vector<NodeDesc>& nodes, const OverrideSet& overrides, core::JobSystem& jobs) {
    struct { const Generator& g; const std::vector<NodeDesc>& nodes; const OverrideSet& overrides; std::vector<NodeData> out; } work{g, nodes, overrides, std::vector<NodeData>(nodes.size())};
    CHECK(jobs.parallel_for(static_cast<std::uint32_t>(nodes.size()), 4, [](std::uint32_t begin, std::uint32_t end, std::uint32_t, void* user) noexcept {
        auto& w = *static_cast<decltype(work)*>(user);
        for (std::uint32_t i = begin; i < end; ++i) w.out[i] = w.g.cook(w.nodes[i], w.overrides);
    }, &work) == SAGE2_OK);
    return std::move(work.out);
}
void roadside() {
    const OverrideSet none;
    core::JobSystem jobs{{4, 2048, 8192, 1}};
    for (std::uint64_t seed : {1ull, 2ull, 0x5A6E2ull}) {
        const Generator g = make_generator(seed, &jobs);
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
        auto tree = g.build_tree();
        std::erase_if(tree, [](const NodeDesc& n) { return n.key.kind != NodeKind::Terrain || n.key.level > 3; });
        for (const auto& data : cook_all(g, tree, none, jobs)) {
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

// Staging memory as a renderer lends it: a small pool, poisoned whenever a block changes hands.
struct TestArena final : PageArena {
    static constexpr std::uint32_t kPages = 48, kPoison = 0xdeadbeefu;
    std::mutex mutex;
    std::vector<std::uint32_t> words = std::vector<std::uint32_t>(std::size_t{kPages} * render::kClusterPageWords, kPoison);
    std::vector<std::uint8_t> used = std::vector<std::uint8_t>(kPages);
    std::uint32_t handed_out{}, refused{}, held{};
    std::uint32_t* acquire(std::uint32_t pages) noexcept override {
        const std::lock_guard lock{mutex};
        std::uint32_t run = 0;
        for (std::uint32_t i = 0; i < kPages; ++i) {
            run = used[i] ? 0u : run + 1u;
            if (run < pages) continue;
            const std::uint32_t first = i + 1u - pages;
            std::fill_n(used.begin() + first, pages, std::uint8_t{1});
            for (std::uint32_t w = 0; w < pages * render::kClusterPageWords; w += 97) CHECK(words[std::size_t{first} * render::kClusterPageWords + w] == kPoison); // nobody wrote after letting go
            ++handed_out; held += pages;
            return words.data() + std::size_t{first} * render::kClusterPageWords;
        }
        ++refused;
        return nullptr;
    }
    void release(std::uint32_t* at, std::uint32_t pages) noexcept override {
        const std::lock_guard lock{mutex};
        const auto first = static_cast<std::size_t>(at - words.data()) / render::kClusterPageWords;
        for (std::uint32_t i = 0; i < pages; ++i) { CHECK(used[first + i]); used[first + i] = 0; }
        std::fill_n(at, std::size_t{pages} * render::kClusterPageWords, kPoison);
        held -= pages;
    }
};
struct Sink final : NodeSink {
    std::vector<std::uint8_t> live; std::uint32_t commits{}, releases{}, staged{};
    std::vector<std::vector<std::uint32_t>> pages; // as the GPU would hold them after its copy
    std::shared_ptr<TestArena> memory = std::make_shared<TestArena>();
    std::shared_ptr<PageArena> arena() override { return memory; }
    bool commit_node(std::uint32_t n, NodeData& d) override {
        if (live.size() <= n) { live.resize(n + 1); pages.resize(n + 1); }
        CHECK(!live[n]); live[n] = 1; ++commits;
        staged += static_cast<bool>(d.staged);
        pages[n].assign(d.page_words(), d.page_words() + std::size_t{d.page_count()} * render::kClusterPageWords);
        d.staged = {}; d.pages = {};
        return true;
    }
    void release_node(std::uint32_t n) override { CHECK(live[n]); live[n] = 0; pages[n] = {}; ++releases; }
    // The node as the generator makes it, put together from what the CPU and the GPU each keep.
    bool holds(World& w, std::uint32_t n, const NodeData& want) const { NodeData cpu; cpu.clusters = w.resident(n)->clusters; cpu.props = w.resident(n)->props; cpu.foliage = w.resident(n)->foliage; cpu.heights = w.resident(n)->heights; cpu.pages = pages[n]; return w.resident(n)->page_count() == 0 && same(cpu, want); }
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
    const auto cooked = cook(path, {1, 0, 0, {}}, &jobs);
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
        for (const auto& d : w.draw_list()) CHECK(sink.holds(w, d.node, w.generator().cook(w.desc(d.node), {})));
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
        for (const auto& d : w.draw_list()) changed = changed || !sink.holds(w, d.node, w.generator().cook(w.desc(d.node), {}));
        CHECK(changed);
        CHECK(w.remove_override(id) && !w.remove_override(id));
        CHECK(w.sample_surface(a).height == before);
        settle(w, a);
        for (const auto& d : w.draw_list()) CHECK(sink.holds(w, d.node, w.generator().cook(w.desc(d.node), {})));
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
    std::printf("staging: %u of %u nodes decoded in place, %u times the pool was full\n", sink.staged, sink.commits, sink.memory->refused);
    CHECK(sink.staged > sink.commits / 4 && sink.memory->refused > 0 && sink.memory->held == 0); // both ways in are used
    // The graphics side goes away and comes back while nodes are streaming: nothing may touch the
    // old memory afterwards, colliders and queries stay, and the new owner gets every node again.
    {
        auto first = std::make_unique<Sink>();
        auto opened = World::open(path, &jobs, nullptr, first.get());
        CHECK(opened);
        auto& w = **opened;
        const auto a = w.generator().route_point(500), b = w.generator().route_point(3000);
        for (int round = 0; round < 6; ++round) {
            for (int i = 0; i < 6 + round * 3; ++i) { w.update(round % 2 ? a : b, 1.0f / 60.0f); std::this_thread::sleep_for(std::chrono::milliseconds{1}); }
            const std::weak_ptr<TestArena> old = first->memory;
            w.set_sink(nullptr);
            CHECK(first->memory->held == 0);
            first = std::make_unique<Sink>();
            CHECK(old.expired()); // not even a finished load points at it
            for (int i = 0; i < round; ++i) w.update(a, 1.0f / 60.0f); // some frames without any owner
            w.set_sink(first.get());
        }
        const auto resident = w.stats().resident_nodes;
        settle(w, a);
        CHECK(resident > 0 && first->count() == w.stats().resident_nodes && !w.draw_list().empty());
        for (const auto& d : w.draw_list()) CHECK(first->holds(w, d.node, w.generator().cook(w.desc(d.node), {})));
        CHECK(w.stats().pages_decoded_in_place > 0);
        opened->reset();
        CHECK(first->count() == 0 && first->memory->held == 0);
    }
    // Destruction with reads and decodes in flight must be clean.
    { auto w = World::open(path, &jobs, nullptr, nullptr); CHECK(w); for (int i = 0; i < 3; ++i) (*w)->update({4000, 100, 0}, 0.016f); }

    std::puts("ok streaming");
}

void corruption() {
    core::JobSystem jobs{{4, 2048, 8192, 1}};
    const auto path = (root / "world.s2w").string();
    CHECK(cook(path, {1, 0, 0, {}}, &jobs));
    // Corruption: damaged index is refused; damaged payload is counted, never committed.
    std::vector<char> bytes(static_cast<std::size_t>(fs::file_size(path)));
    std::FILE* f = std::fopen(path.c_str(), "rb"); CHECK(f && std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size()); std::fclose(f);
    auto write = [&](const std::vector<char>& v, std::size_t n) { const auto p = (root / "bad.s2w").string(); std::FILE* o = std::fopen(p.c_str(), "wb"); CHECK(o); std::fwrite(v.data(), 1, n, o); std::fclose(o); return p; };
    CHECK(!World::open(write(bytes, bytes.size() - 1), &jobs, nullptr, nullptr));
    CHECK(!World::open(write(bytes, 40), &jobs, nullptr, nullptr));
    auto index_bad = bytes; index_bad[bytes.size() - 9] ^= 1;
    CHECK(!World::open(write(index_bad, bytes.size()), &jobs, nullptr, nullptr));
    // Nothing can be rebuilt without the biomes, so damage to their text is refused too.
    const std::string_view all{bytes.data(), bytes.size()}, biomes{BiomeGraph::standard()->text};
    const auto text = all.find(biomes);
    CHECK(text != std::string_view::npos);
    for (std::size_t i : {std::size_t{0}, biomes.size() / 2, biomes.size() - 1}) { auto bad = bytes; bad[text + i] ^= 4; CHECK(!World::open(write(bad, bytes.size()), &jobs, nullptr, nullptr)); }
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
    bool commit_node(std::uint32_t n, NodeData& d) override {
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
    CHECK(cook(path, {1, 0, 0, {}}, &jobs));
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

    Sink whole; // outlives the world below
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
        auto& d = open(f.save("damaged.s2w"), &whole);
        settle(d, a);
        const auto s = d.stats();
        CHECK(s.decode_failures >= 12 && s.decode_failures <= 60 && s.nodes_generated >= 12 && s.bytes_read < 120u << 20);
        for (const auto& n : d.draw_list()) CHECK(whole.holds(d, n.node, d.generator().cook(d.desc(n.node), {})));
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
        const Generator g = make_generator(1, &jobs);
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

// ---- Erosion and growth -----------------------------------------------------------
void flora_meshes() {
    constexpr std::size_t most[kFoliageSpeciesCount] = {5000, 5500, 5000, 90, 5500, 6200, 1000, 320, 420, 260};
    for (std::uint32_t i = 0; i < kFoliageSpeciesCount; ++i) {
        const auto species = static_cast<FoliageSpecies>(i);
        const auto tris = make_tree_mesh(species);
        const auto& form = kSpeciesForm[i];
        CHECK(tris.size() >= 20 && tris.size() <= most[i]);
        float low = 0.0f, high = 0.0f;
        std::vector<float> reach;
        for (const auto& t : tris) {
            math::Vec3 p[3];
            int k = 0;
            for (const auto& [v, n] : {std::pair{t.v0, t.n0}, std::pair{t.v1, t.n1}, std::pair{t.v2, t.n2}}) {
                p[k++] = {v[0], v[1], v[2]};
                low = std::min(low, v[1]); high = std::max(high, v[1]);
                CHECK(std::abs(math::length({n[0], n[1], n[2]}) - 1.0f) < 1e-3f);
                if (n[3] >= 0.0f) reach.push_back(std::hypot(v[0], v[2])); // v < 0 is bark
            }
            CHECK(math::length(math::cross(p[1] - p[0], p[2] - p[0])) > 1e-9f);
        }
        std::sort(reach.begin(), reach.end());
        const float crown = reach[reach.size() * 95 / 100];
        CHECK(std::abs(high - form.height) < 0.03f * form.height);
        CHECK(std::abs(crown - form.crown_radius) < 0.15f * form.crown_radius);
        CHECK(form.stratum <= Stratum::SubCanopy ? low < -0.3f && low > -1.0f : low < -0.01f && low > -0.3f);
        if (species == kFoliagePondweed) { // it streams along +x, the way the current goes
            double along = 0.0;
            for (const auto& t : tris) for (const float* v : {t.v0, t.v1, t.v2}) { along += v[0] / (3.0 * static_cast<double>(tris.size())); CHECK(v[0] > -0.1f); }
            CHECK(along > 0.4);
        }
        const auto again = make_tree_mesh(species);
        CHECK(tris.size() == again.size() && std::memcmp(tris.data(), again.data(), tris.size() * sizeof tris[0]) == 0);
    }
}
void erosion(const Generator& g, core::JobSystem* jobs) {
    const auto in = Generator{1}.erosion_input(jobs);
    const auto alone = erode(in, nullptr);
    const auto& m = *g.maps();
    CHECK(m.height_delta.size() == kMapCells && m.flow.size() == kMapCells && m.soil.size() == kMapCells && m.curvature.size() == kMapCells);
    CHECK(alone.height_delta == m.height_delta && alone.flow == m.flow && alone.soil == m.soil && alone.curvature == m.curvature); // workers change nothing
    std::size_t untouched = 0, cut = 0, laid = 0, rivers = 0;
    for (std::size_t i = 0; i < kMapCells; ++i) {
        if (in.strength[i] == 0.0f) { CHECK(m.height_delta[i] == 0); ++untouched; }
        cut += m.height_delta[i] < -2 * 64; laid += m.height_delta[i] > 2 * 64; rivers += m.flow[i] > 10 * 12;
    }
    CHECK(untouched > 1000 && cut > kMapCells / 50 && laid > kMapCells / 200 && rivers > 1000);
    // Nothing to do, and nothing sensible to do, both end.
    ErosionInput flat{std::vector<float>(kMapCells, 40.0f), std::vector<float>(kMapCells, 1.0f), std::vector<float>(kMapCells, 1.0f)};
    CHECK(erode(flat, jobs).height_delta.size() == kMapCells);
    // A mountain with a deep crater on top: the crater's water gathers at its bottom and never crosses the rim.
    ErosionInput crater = flat;
    std::ranges::fill(crater.strength, 0.0f);
    const auto from_top = [](std::size_t k) { return std::hypot(static_cast<double>(k % kMapWidth) - 896.0, static_cast<double>(k / kMapWidth) - 512.0); };
    for (std::size_t k = 0; k < kMapCells; ++k) { const double r = from_top(k); crater.height[k] = static_cast<float>(r < 40.0 ? 216.0 + 1.5 * r : 300.0 - 0.6 * r); }
    const auto drained = erode(crater, jobs);
    for (std::size_t k = 0; k < kMapCells; ++k) if (const double r = from_top(k); r > 38.0 && r < 60.0) CHECK(drained.flow[k] < 7 * 12);
    CHECK(*std::ranges::max_element(drained.flow) > 9 * 12);
    std::ranges::fill(flat.height, -40.0f);
    for (const auto d : erode(flat, jobs).height_delta) CHECK(d == 0);
}
std::vector<GrowthSite> plot(float cover, float soil, float moisture) {
    GrowthSite site{};
    site.soil = soil; site.moisture = moisture; site.cover = cover;
    for (auto& w : site.wood) w = 1.0f;
    return std::vector<GrowthSite>(std::size_t{kGrowthSide} * kGrowthSide, site);
}
void growth() {
    CHECK(grow_tile(1, 0, 0, {}).plants.empty() && grow_tile(1, 0, 0, {}).light_at(5, 5) == 1.0f);
    CHECK(grow_tile(1, 3, 4, plot(0.0f, 1.5f, 0.5f)).plants.empty());
    const auto census = [](float cover, float soil, float moisture) {
        struct { std::array<double, 4> stratum{}; std::array<double, kFoliageSpeciesCount> species{}; double height{}, light{}; } sum;
        for (std::int32_t t = 0; t < 12; ++t) {
            const auto tile = grow_tile(9, t * 3 - 5, t, plot(cover, soil, moisture));
            const double x0 = (t * 3 - 5) * kGrowthTile, z0 = t * kGrowthTile;
            for (const auto& p : tile.plants) {
                CHECK(p.x >= x0 && p.x < x0 + kGrowthTile && p.z >= z0 && p.z < z0 + kGrowthTile);
                CHECK(p.height > 0.0f && p.height < 4.01f * kSpeciesForm[p.species].height && p.traits.stress >= 0.0f && p.traits.stress <= 1.0f && p.traits.age > 0.0f && p.traits.age <= 1.0f);
                CHECK(std::abs(p.traits.lean_x) <= kMaxLean && std::abs(p.traits.lean_z) <= kMaxLean);
                ++sum.stratum[static_cast<std::size_t>(kSpeciesForm[p.species].stratum)]; ++sum.species[p.species];
                if (kSpeciesForm[p.species].stratum == Stratum::Canopy) sum.height += p.height;
            }
            for (int i = 0; i < 256; ++i) sum.light += tile.light_at(x0 + (i % 16) * 8.0 + 3.0, z0 + (i / 16) * 8.0 + 3.0) / (256.0 * 12.0);
        }
        sum.height /= std::max(sum.stratum[0], 1.0);
        return sum;
    };
    const auto closed = census(1.0f, 1.5f, 0.55f), sparse = census(0.3f, 1.5f, 0.55f), dry = census(1.0f, 1.5f, 0.10f), thin = census(1.0f, 0.3f, 0.30f), deep = census(1.0f, 2.0f, 0.30f);
    for (const double n : closed.stratum) CHECK(n > 100.0); // all four strata, over 20 hectares
    CHECK(sparse.stratum[0] < 0.6 * closed.stratum[0] && sparse.light > closed.light + 0.1);
    CHECK(closed.light > 0.05 && closed.light < 0.5);
    CHECK(closed.species[kFoliageCedar] > 2.0 * dry.species[kFoliageCedar] && closed.species[kFoliageFern] > 1.5 * dry.species[kFoliageFern]);
    CHECK(deep.height > thin.height * 1.1);
    const auto lean = [](float wind) { // trees on an exposed coast grow away from the wind
        auto sites = plot(1.0f, 1.5f, 0.4f);
        for (auto& s : sites) s.wind = wind;
        double sum = 0, n = 0;
        for (const auto& p : grow_tile(9, 0, 0, sites).plants) if (kSpeciesForm[p.species].stratum == Stratum::Canopy) { sum += p.traits.lean_z; ++n; }
        return sum / std::max(n, 1.0);
    };
    CHECK(lean(1.0f) < -0.08 && std::abs(lean(0.0f)) < 0.03);
    auto edge = plot(1.0f, 1.5f, 0.4f); // open ground in the west: the trees beside it reach for the light
    for (std::size_t k = 0; k < edge.size(); ++k) if (k % kGrowthSide < kGrowthSide / 2) edge[k].cover = 0.0f;
    double reach = 0, count = 0;
    for (std::int32_t t = 0; t < 8; ++t) for (const auto& p : grow_tile(9, t, 0, edge).plants)
        if (kSpeciesForm[p.species].stratum == Stratum::Canopy && p.x - t * kGrowthTile < 64.0) { reach += p.traits.lean_x; ++count; }
    CHECK(count > 20 && reach / count < -0.04);
    const auto a = grow_tile(9, 2, -7, plot(1.0f, 1.0f, 0.4f)), b = grow_tile(9, 2, -7, plot(1.0f, 1.0f, 0.4f));
    CHECK(a.plants.size() == b.plants.size() && a.light == b.light);
    for (std::size_t i = 0; i < a.plants.size(); ++i) CHECK(a.plants[i].x == b.plants[i].x && a.plants[i].height == b.plants[i].height && a.plants[i].hash == b.plants[i].hash);
}
// The maps shape the ground, and the water on them runs down that ground.
void water(const Generator& g) {
    const auto& m = *g.maps();
    const auto at = [](std::uint32_t i, std::uint32_t j) { return WorldPos{kMapMinX + i * kMapCell, 0, kMapMinZ + j * kMapCell}; };
    std::uint32_t shaped = 0, streams = 0, low = 0, fed = 0, onward = 0;
    for (std::uint32_t j = 40; j < kMapDepth - 40; j += 3) for (std::uint32_t i = 40; i < kMapWidth - 40; i += 3) {
        const auto p = at(i, j);
        const std::size_t k = std::size_t{j} * kMapWidth + i;
        const bool stream = m.flow[k] > 9 * 12;
        if (!stream && (i * 7u + j) % 16u) continue;
        const auto s = g.sample(p.x, p.z, {});
        if (s.road_distance < 200.0f || s.biome[SAGE2_BIOME_CITY] > 0.0f || s.height < 2.0) continue; // roads and terraces have their own shape
        CHECK(std::abs(s.height - g.landform(p.x, p.z) - m.height_at(p.x, p.z)) < 1e-6);
        ++shaped;
        if (!stream) continue;
        // A stream lies lower than the ground around it, comes from above and goes on below. On a rim, water would leave both ways.
        double around = 0.0;
        for (int a = 0; a < 8; ++a) around += g.height(p.x + 32.0 * std::cos(a * 0.7854), p.z + 32.0 * std::sin(a * 0.7854), {}) / 8.0;
        bool above = false, below = false;
        for (std::uint32_t b = j - 3; b <= j + 3; ++b) for (std::uint32_t a = i - 3; a <= i + 3; ++a) {
            const int f = m.flow[std::size_t{b} * kMapWidth + a], own = m.flow[k];
            if (f < own - 24) continue;
            const auto q = at(a, b);
            const double rise = g.height(q.x, q.z, {}) - s.height;
            above |= rise > 0.0; below |= rise < 0.0 && f >= own - 12;
        }
        ++streams; low += around > s.height; fed += above; onward += below;
    }
    std::printf("water: %u points shaped by the maps; of %u on streams %.1f%% lie below their surroundings, %.1f%% are fed from above, %.1f%% go on below\n",
                shaped, streams, 100.0 * low / streams, 100.0 * fed / streams, 100.0 * onward / streams);
    CHECK(shaped > 2000 && streams > 500 && low > streams * 0.80 && fed > streams * 0.97 && onward > streams * 0.95);
}
// Riverbeds run downhill from end to end but for their pools, lie below their banks, and pass under the road.
void rivers(const Generator& g) {
    const auto& net = g.rivers();
    CHECK(net.size() == 2);
    std::uint32_t points = 0, under = 0, sunk = 0, looked = 0;
    double rise = 0.0;
    for (std::size_t r = 0; r < net.size(); ++r) {
        const auto line = net.line(r);
        CHECK(line.size() > 100);
        double before = 1e9, cut = 0.0;
        for (std::size_t i = 0; i < line.size(); ++i) {
            const auto& p = line[i];
            const auto s = g.sample(p.x, p.z, {});
            CHECK(p.bed <= (i ? line[i - 1].bed : p.bed) && s.river_distance < 0.0f);
            const auto bed = net.at(p.x, p.z);
            CHECK(std::abs(bed.edge + bed.half) < 0.5 && std::abs(bed.height - p.bed) < 0.5);
            ++points;
            // The road only ever crosses on a bridge, with room beneath.
            for (int k = 0; k < 4 && i + 1 < line.size(); ++k) {
                const double u = 0.25 * k, x = p.x + (line[i + 1].x - p.x) * u, z = p.z + (line[i + 1].z - p.z) * u;
                if (const auto t = g.sample(x, z, {}); t.road_distance < 5.0f) { CHECK(g.standing_height(x, z, 1e9, {}) > t.height + 5.0); ++under; }
            }
            if (s.road_distance < 30.0f) { before = std::min(before, s.height); continue; } // abutments
            CHECK(s.height <= p.bed + 0.6);
            rise = std::max(rise, s.height - before); before = std::min(before, s.height);
            if (i == 0 || i + 1 == line.size() || p.bed < 2.0) continue;
            const double tx = line[i + 1].x - line[i - 1].x, tz = line[i + 1].z - line[i - 1].z, k = (bed.half + 0.9 * bed.banks) / std::hypot(tx, tz);
            for (const double side : {-1.0, 1.0}) { const double h = g.height(p.x - tz * k * side, p.z + tx * k * side, {}); ++looked; sunk += h > s.height; cut = std::max(cut, h - s.height); }
        }
        CHECK(cut > 15.0); // a valley, not a painted stripe
    }
    std::printf("rivers: %u points, highest rise %.2f m, %.1f%% of banks above the bed, %u points under the road\n", points, rise, 100.0 * sunk / looked, under);
    CHECK(rise < 1.9 && sunk > 0.90 * looked && under > 0);
}
// A river winds, and is never the same width for long: pools on the outside of its bends, riffles between them.
void bends(const Generator& g) {
    const auto& net = g.rivers();
    for (std::size_t r = 0; r < net.size(); ++r) {
        const auto line = net.line(r);
        std::vector<std::pair<double, double>> falls; // of the water per metre, by stretch
        double narrow = 1e9, wide = 0.0, length = 0.0, outer = 0.0, inner = 0.0, straight = 0.0, pool_wide = 0.0, riffle_wide = 0.0;
        std::uint32_t sharp = 0, pools = 0, riffles = 0, turns = 0;
        double last = 0.0;
        for (std::size_t i = 2; i + 2 < line.size(); ++i) {
            const auto bed = net.at(line[i].x, line[i].z);
            narrow = std::min(narrow, bed.half / net.half(r)); wide = std::max(wide, bed.half / net.half(r));
            const double dx = line[i + 1].x - line[i - 1].x, dz = line[i + 1].z - line[i - 1].z, step = std::hypot(dx, dz) / 2.0;
            CHECK(step > 6.0 && step < 20.0); // it neither folds nor tears
            length += step;
            // No step in the ground on the inside of a bend, where two stretches are about as near.
            for (const double side : {-1.0, 1.0}) for (const double off : {30.0, 45.0, 60.0}) {
                const double x = line[i].x - side * off * dz / (2.0 * step), z = line[i].z + side * off * dx / (2.0 * step);
                CHECK(std::abs(net.at(x, z).height - net.at(x + 0.05, z).height) < 0.06);
            }
            if (std::abs(bed.bend) > 0.6) { turns += bed.bend * last < 0.0; last = bed.bend; }
            const auto water = g.water().at(line[i].x, line[i].z);
            if (!water.water || line[i].bed < 1.5 || g.road_distance(line[i].x, line[i].z) < 30.0) continue;
            const auto deep = [&](double across) { const double k = across * bed.half; return double{g.sample(line[i].x - k * double{water.way_z}, line[i].z + k * double{water.way_x}, {}).water}; };
            falls.emplace_back(std::hypot(double{water.fall_x}, double{water.fall_z}), step);
            if (std::abs(bed.bend) > 0.8 && bed.pool > 0.5) { const double out = bed.bend > 0.0 ? 0.5 : -0.5; ++sharp; outer += deep(out); inner += deep(-out); }
            if (bed.pool > 0.7) { ++pools; pool_wide += bed.half; }
            if (bed.pool < -0.15) { ++riffles; riffle_wide += bed.half; straight += deep(0.0); }
        }
        const double direct = std::hypot(line.back().x - line.front().x, line.back().z - line.front().z);
        CHECK(sharp && pools && riffles);
        // The water stands nearly level in the pools and comes down in between: what the steepest quarter of its way does.
        std::sort(falls.begin(), falls.end(), std::greater{});
        double all = 0.0, steepest = 0.0, way = 0.0, gone = 0.0;
        for (const auto& [f, l] : falls) { all += f * l; way += l; }
        for (const auto& [f, l] : falls) if ((gone += l) < 0.25 * way) steepest += f * l;
        std::printf("bends: river %zu is %.2f times as long as the way between its ends, %u changes of side, %.2f to %.2f of its width; in %u places in bends %.2f m deep outside and %.2f inside; %u pools, %u riffles %.2f m deep and %.2f times as wide; a quarter of the way takes %.0f%% of the fall\n",
                    r, length / direct, turns, narrow, wide, sharp, outer / sharp, inner / sharp, pools, riffles, straight / riffles, riffle_wide / riffles * pools / pool_wide, 100.0 * steepest / all);
        CHECK(turns >= 8 && narrow >= 0.69 && narrow < 0.85 && wide <= 1.46 && wide > 1.2);
        CHECK(outer / sharp > 0.9 && inner / sharp < 0.35 && straight / riffles < 0.75 * outer / sharp && riffle_wide / riffles > 1.1 * pool_wide / pools && steepest > 0.45 * all);
    }
}
// Reeds stand at the edge of slow water, pondweed stays under it, nothing else grows in it, and roots hang out of banks below trees.
void water_plants(const Generator& g, const std::vector<NodeDesc>& nodes, const std::vector<NodeData>& cooked) {
    std::uint32_t reeds = 0, weeds = 0, wading = 0, roots = 0, rooted = 0, down = 0, soaked = 0;
    std::vector<WorldPos> trees;
    double fastest_reed = 0.0, fastest_weed = 0.0;
    for (std::size_t i = 0; i < nodes.size(); ++i) for (const auto& f : cooked[i].foliage) {
        const auto species = foliage_species(f);
        const double x = nodes[i].origin.x + foliage_x(f), z = nodes[i].origin.z + foliage_z(f), high = kSpeciesForm[species].height * foliage_scale(f);
        if (kSpeciesForm[species].stratum <= Stratum::SubCanopy) trees.push_back({x, 0, z});
        if (species != kFoliageReed && species != kFoliagePondweed && kSpeciesForm[species].stratum != Stratum::Ground) continue;
        const auto s = g.sample(x, z, {});
        if (species != kFoliageReed && species != kFoliagePondweed) { // it was placed up to 1/64 m from here, perhaps outside the river
            constexpr double kOff[]{-1.0 / 64.0, 1.0 / 64.0};
            soaked += s.water > 0.1f && std::all_of(std::begin(kOff), std::end(kOff), [&](double o) { return g.sample(x + o, z, {}).water > 0.1f && g.sample(x, z + o, {}).water > 0.1f; });
            continue;
        }
        const auto w = g.water().at(x, z);
        const double depth = double{s.water}, speed = depth > 0.0 ? double{w.pace} * std::pow(depth, 2.0 / 3.0) : 0.0;
        CHECK(w.water && s.road_distance > 5.9f && s.river_distance < 0.6f);
        if (species == kFoliageReed) {
            ++reeds; wading += depth > 0.0; fastest_reed = std::max(fastest_reed, speed);
            CHECK(depth > -0.45 && depth < 0.68 && speed < 0.95 && s.grain < 0.15f && high > depth + 0.6);
        } else {
            ++weeds; fastest_weed = std::max(fastest_weed, speed);
            CHECK(depth > 0.24 && depth < 2.2 && speed < 2.2 && s.grain < 0.36f && high < 0.78 * depth);
        }
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) for (const auto& p : cooked[i].props) if (p.mesh == kPropRoots) {
        const double x = nodes[i].origin.x + p.px, z = nodes[i].origin.z + p.pz, ax = std::cos(p.yaw), az = -std::sin(p.yaw);
        ++roots; down += p.pitch < -0.1f && g.rivers().at(x + ax, z + az).edge < g.rivers().at(x, z).edge; // out of the bank, towards the river
        rooted += std::any_of(trees.begin(), trees.end(), [&](const WorldPos& t) { return std::hypot(t.x - x, t.z - z) < 5.6; });
        CHECK(std::abs(nodes[i].origin.y + p.py - g.height(x, z, {})) < 0.1);
    }
    std::printf("water plants: %u reeds (%u in the water, up to %.2f m/s), %u pondweeds (up to %.2f m/s), %u land plants soaked, %u roots: %u down the bank, %u at a tree\n", reeds, wading, fastest_reed, weeds, fastest_weed, soaked, roots, down, rooted);
    CHECK(reeds > 800 && wading > reeds / 20 && wading < reeds && weeds > 300 && soaked == 0);
    CHECK(roots > 100 && down > 0.95 * roots && rooted == roots);
}
// What rivers leave in their beds: stones as large as their floods can move, bars on alternate sides, wood on what falls dry.
void beds(const Generator& g, core::JobSystem& jobs) {
    auto nodes = g.build_tree();
    std::erase_if(nodes, [&](const NodeDesc& n) {
        if (n.key.kind != NodeKind::Terrain || n.key.level > 2) return true;
        const double size = level_size(n.key.level), wide = 12.0;
        for (std::size_t r = 0; r < g.rivers().size(); ++r) for (const auto& p : g.rivers().line(r))
            if (p.x > n.origin.x - wide && p.x < n.origin.x + size + wide && p.z > n.origin.z - wide && p.z < n.origin.z + size + wide) return false;
        return true;
    });
    const auto cooked = cook_all(g, nodes, {}, jobs);
    CHECK(std::abs(river_grain(0.6f, 0.0135f) - 0.192f) < 0.01f && river_grain(0.6f, 0.07f) > 3.0f * river_grain(0.6f, 0.0135f) && river_grain(-0.7f, 0.05f) == 0.0f);
    // Bars change sides, stay clear of torrents, and their backs lie about the water's level with the other side deep.
    std::uint32_t bars = 0, turns = 0, dry = 0, looked = 0, deep = 0, finer = 0;
    for (std::size_t r = 0; r < g.rivers().size(); ++r) {
        const auto line = g.rivers().line(r);
        double last = 0.0;
        for (std::size_t i = 1; i + 1 < line.size(); ++i) {
            const auto bed = g.rivers().at(line[i].x, line[i].z);
            const double fall = (line[i - 1].bed - line[i + 1].bed) / std::hypot(line[i + 1].x - line[i - 1].x, line[i + 1].z - line[i - 1].z);
            CHECK(std::abs(bed.bar) <= 1.0 && (fall < 0.05 || bed.bar == 0.0));
            if (std::abs(bed.bar) < 0.6) continue;
            ++bars; turns += bed.bar * last < 0.0; last = bed.bar;
            const auto w = g.water().at(line[i].x, line[i].z);
            if (!w.water || g.road_distance(line[i].x, line[i].z) < 40.0) continue;
            const double k = 0.66 * bed.half * (bed.bar > 0.0 ? 1.0 : -1.0); // the bar's side is +, as RiverNet::Bed::side has it
            const auto on = g.sample(line[i].x - k * double{w.way_z}, line[i].z + k * double{w.way_x}, {}), off = g.sample(line[i].x + 0.3 * k * double{w.way_z}, line[i].z - 0.3 * k * double{w.way_x}, {});
            ++looked; dry += on.water < 0.10f; deep += off.water > 0.4f;
            finer += on.grain < off.grain || w.slope < 0.002f; // slack water sorts nothing
        }
    }
    // Every stone by the place it lies on.
    const auto class_of = [](float grain) { return grain < 0.1f ? 0u : grain < 0.2f ? 1u : grain < 0.4f ? 2u : 3u; }; // what can move there, m
    std::array<double, 4> area{};
    for (std::size_t r = 0; r < g.rivers().size(); ++r) for (const auto& p : g.rivers().line(r)) {
        const auto w = g.water().at(p.x, p.z);
        const double half = g.rivers().at(p.x, p.z).half;
        if (w.water) for (int k = -4; k <= 4; ++k) {
            const auto s = g.sample(p.x - k * 0.22 * half * double{w.way_z}, p.z + k * 0.22 * half * double{w.way_x}, {});
            if (s.grain > 0.0f) area[class_of(s.grain)] += 12.0 * 0.22 * half;
        }
    }
    std::array<std::vector<double>, 4> small{}; // sizes of what lies on the finest nodes
    std::array<std::uint32_t, 4> boulders{};    // 0.9 m and more; some roll in from the valley's sides wherever they please
    std::uint32_t stones = 0, wood = 0, flat = 0, stray = 0, wet = 0;
    double largest = 0.0;
    for (std::size_t i = 0; i < nodes.size(); ++i) for (const auto& p : cooked[i].props) {
        if (p.mesh < kPropRiverBoulder || p.mesh > kPropDriftPile) continue;
        const double x = nodes[i].origin.x + p.px, z = nodes[i].origin.z + p.pz;
        const auto s = g.sample(x, z, {});
        stray += s.river_distance > 0.5f || s.grain <= 0.0f;
        if (p.mesh >= kPropDriftwood) { ++wood; wet += s.water > 0.0f; continue; }
        if (lies_flat(p.mesh)) { ++flat; continue; }
        const double size = 2.1 * p.sx;
        ++stones; largest = std::max(largest, size);
        if (nodes[i].key.level == 0) small[class_of(s.grain)].push_back(size);
        boulders[class_of(s.grain)] += size >= 0.9;
    }
    const auto median = [&](std::size_t k) { auto& v = small[k]; if (v.empty()) return 0.0; std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end()); return v[v.size() / 2]; };
    const auto dense = [&](std::size_t k) { return boulders[k] / std::max(area[k], 1.0) * 1000.0; };
    std::printf("beds: %u points with bars, %u changes of side, backs dry at %.0f%%, deep beside them at %.0f%%, finer stones on them at %.0f%%; %u stones, the small ones %.2f, %.2f, %.2f and %.2f m, boulders per 1000 m2 %.1f, %.1f, %.1f and %.1f, largest %.1f; %u patches of cobbles, %u pieces of driftwood, %u astray\n",
                bars, turns, 100.0 * dry / std::max(looked, 1u), 100.0 * deep / std::max(looked, 1u), 100.0 * finer / std::max(looked, 1u), stones, median(0), median(1), median(2), median(3), dense(0), dense(1), dense(2), dense(3), largest, flat, wood, stray);
    CHECK(bars > 80 && turns > 15 && dry > 0.85 * looked && deep > 0.95 * looked && finer > 0.98 * looked);
    CHECK(stones > 2000 && flat > 500 && wood > 30 && stray == 0 && wet == 0 && largest > 2.0 && largest < 4.5);
    CHECK(median(0) < median(1) && median(1) < median(2) && median(2) < median(3) && dense(3) > 3.0 * dense(1) && dense(3) > dense(2));
    water_plants(g, nodes, cooked);
}
// Edits: clearing empties its circle exactly and leaves everything else alone, planting fills it.
void clearing(const Generator& g, core::JobSystem& jobs) {
    const auto count = [&](WorldPos middle, float strength, std::uint32_t kind, double radius, float then_add = 0.0f) {
        std::vector<NodeDesc> nodes;
        for (const auto& n : g.build_tree()) {
            const double size = level_size(n.key.level);
            if (n.key.kind == NodeKind::Terrain && n.key.level <= 2 && n.origin.x <= middle.x && n.origin.x + size > middle.x && n.origin.z <= middle.z && n.origin.z + size > middle.z) nodes.push_back(n);
        }
        CHECK(nodes.size() == 3);
        OverrideSet edits;
        if (strength > 0.0f) edits.push_back({1, {{middle.x, 0, middle.z}, static_cast<float>(radius), strength, kind, 0}});
        if (then_add > 0.0f) edits.push_back({2, {{middle.x, 0, middle.z}, static_cast<float>(radius), then_add, SAGE2_WORLD_OVERRIDE_ADD_FOLIAGE, 0}});
        struct { std::uint32_t inside{}, trees{}, grown{}, outside{}, wood{}; } n;
        for (const auto& data : cook_all(g, nodes, edits, jobs)) {
            for (const auto& f : data.foliage) {
                const bool in = std::hypot(data.origin.x + foliage_x(f) - middle.x, data.origin.z + foliage_z(f) - middle.z) < radius - 0.05;
                n.inside += in; n.outside += !in; n.grown += in && foliage_species(f) != kFoliageGrass; n.trees += in && kSpeciesForm[foliage_species(f)].stratum == Stratum::Canopy;
            }
            for (const auto& p : data.props) n.wood += (p.mesh == kPropNurseLog || p.mesh == kPropSplitLog || p.mesh == kPropSnag) && std::hypot(data.origin.x + p.px - middle.x, data.origin.z + p.pz - middle.z) < radius;
        }
        return n;
    };
    constexpr auto kClear = SAGE2_WORLD_OVERRIDE_CLEAR_FOLIAGE, kAdd = SAGE2_WORLD_OVERRIDE_ADD_FOLIAGE;
    const WorldPos woods{3136.0, 0.0, 192.0};
    const auto wild = count(woods, 0.0f, 0, 50.0), bare = count(woods, 1.0f, kClear, 50.0), half = count(woods, 0.5f, kClear, 50.0);
    WorldPos poor{}; // the place in the forest's climate where least grows by itself
    double least = 1.0;
    for (double x = 2000.0; x < 5500.0; x += 32.0) for (double z = -320.0; z <= 320.0; z += 32.0) {
        double cover = 0.0; bool good = true;
        for (int k = 0; k < 9; ++k) { const auto s = g.sample(x + (k % 3 - 1) * 20.0, z + (k / 3 - 1) * 20.0, {}); cover += s.cover / 9.0; good = good && s.biome[1] > 0.8f && s.road_distance > 60.0f; }
        if (good && cover < least) { least = cover; poor = {x, 0.0, z}; }
    }
    CHECK(least < 0.15);
    const auto thin = count(poor, 0.0f, 0, 30.0), planted = count(poor, 1.0f, kAdd, 30.0);
    std::printf("clearing: %u trees, %u at half strength, %u at full; planting: %u plants become %u\n", wild.trees, half.trees, bare.trees, thin.grown, planted.grown);
    CHECK(wild.trees > 20 && bare.inside == 0 && bare.wood == 0 && std::abs(static_cast<double>(bare.outside) - wild.outside) <= 0.002 * wild.outside);
    // Planting after a clearing gives what was planted, less only what grew there by itself before.
    const auto again = count(poor, 1.0f, kClear, 30.0, 0.5f), sown = count(poor, 0.5f, kAdd, 30.0);
    std::printf("planted at half strength: %u plants, %u after a clearing\n", sown.grown, again.grown);
    CHECK(again.grown > 0.75 * sown.grown && again.grown <= sown.grown);
    CHECK(half.trees > 0.3 * wild.trees && half.trees < 0.7 * wild.trees && planted.grown > 1.5 * thin.grown);
}
// The city's walls go down into the ground at every level of detail at which they are drawn: checked on the
// meshes that were cooked, on both sides of every house and wall, not on the height function.
void foundations(const Generator& g, const std::vector<NodeDesc>& nodes, const std::vector<NodeData>& cooked) {
    std::array<std::uint32_t, 4> checked{};
    std::array<double, 4> least{1e9, 1e9, 1e9, 1e9};
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& n = nodes[i];
        const double size = level_size(n.key.level);
        if (n.origin.x + size <= 7168.0 || n.origin.x >= 8192.0) continue;
        // The mesh's own vertices back on their grid; a skirt hangs below the edge it shares.
        std::map<std::pair<long, long>, float> at;
        double step = 1e9;
        for (const auto& c : cooked[i].clusters) {
            const auto* words = cooked[i].page_words() + std::size_t{c.page_id} * render::kClusterPageWords + c.vertex_word_off;
            for (std::uint32_t v = 0; v < (c.counts_and_lod & 255u); ++v) {
                render::ClusterVertex w;
                std::memcpy(&w, words + v * 8u, sizeof w);
                if (w.px > 0.01f) step = std::min(step, double{w.px});
                auto& h = at.try_emplace({std::lround(w.px * 1000.0f), std::lround(w.pz * 1000.0f)}, w.py).first->second;
                h = std::max(h, w.py);
            }
        }
        const auto quads = std::lround(size / step);
        CHECK(static_cast<long>(at.size()) == (quads + 1) * (quads + 1));
        std::vector<float> h;
        h.reserve(at.size());
        for (const auto& [k, y] : at) h.push_back(y); // x first, then z
        const auto ground = [&](double x, double z) { // the triangle under the point
            const double a = std::clamp((x - n.origin.x) / step, 0.0, quads - 1e-6), b = std::clamp((z - n.origin.z) / step, 0.0, quads - 1e-6);
            const long ia = static_cast<long>(a), ib = static_cast<long>(b);
            const double u = a - ia, v = b - ib;
            const auto y = [&](long p, long q) { return double{h[static_cast<std::size_t>((ia + p) * (quads + 1) + ib + q)]}; };
            return u + v < 1.0 ? y(0, 0) + u * (y(1, 0) - y(0, 0)) + v * (y(0, 1) - y(0, 0)) : y(1, 1) + (1.0 - u) * (y(0, 1) - y(1, 1)) + (1.0 - v) * (y(1, 0) - y(1, 1));
        };
        for (const auto& c : g.city().between(n.origin.x - 24.0, n.origin.x + size + 24.0)) {
            if (c.footing >= CityPiece::Lamp || c.footing == CityPiece::Tower) continue; // pagodas stand on podiums, checked at the roadside
            const auto s = CityPlan::settle(c, g, {});
            CHECK(s.built);
            const double depth = c.mesh == kPropTerraceWall ? 20.0 : CityPlan::skirt(c.mesh) * s.sy;
            const double toe = s.p.y - (c.footing == CityPiece::Stair ? 6.0 : c.footing == CityPiece::Gate ? 16.0 : depth);
            const double cy = std::cos(c.yaw), sy = std::sin(c.yaw);
            for (int e = 0; e < 16; ++e) {
                const double along = 0.5 * (e % 4) - 1.0, sign = e & 4 ? -1.0 : 1.0;
                const double u = (e & 8 ? sign : sign * along) * c.hx;
                double v = (e & 8 ? -sign * along : sign) * c.hz;
                if (c.footing == CityPiece::Retaining) v = std::max(v, -1.2);
                const double x = c.x + cy * u + sy * v, z = c.z - sy * u + cy * v;
                if (x < n.origin.x || x >= n.origin.x + size || z < n.origin.z || z >= n.origin.z + size) continue;
                const double under = ground(x, z) - toe;
                least[n.key.level] = std::min(least[n.key.level], under);
                ++checked[n.key.level];
                if (under <= 0.0) std::fprintf(stderr, "level %u: mesh %u at %.1f %.1f hangs %.2f m\n", n.key.level, c.mesh, x, z, -under);
                CHECK(under > 0.0);
            }
        }
    }
    std::printf("foundations: %u %u %u %u points at levels 0 to 3; the shallowest %.2f %.2f %.2f %.2f m deep\n", checked[0], checked[1], checked[2], checked[3], least[0], least[1], least[2], least[3]);
    for (const auto n : checked) CHECK(n > 20000);
}
// An artist digs and heaps up ground under the houses: they follow it, on podiums where it got steep, and none is left hanging.
void earthworks(const Generator& g) {
    const auto tree = g.build_tree();
    const auto node = std::find_if(tree.begin(), tree.end(), [](const NodeDesc& n) { return n.key.kind == NodeKind::Terrain && n.key.level == 3 && n.origin.x == 7168.0 && n.origin.z == -1024.0; });
    CHECK(node != tree.end());
    const OverrideSet edits{{1, {{7600, 0, -330}, 70.0f, 14.0f, SAGE2_WORLD_OVERRIDE_RAISE, 0}}, {2, {{7800, 0, -300}, 60.0f, -9.0f, SAGE2_WORLD_OVERRIDE_RAISE, 0}}};
    const auto before = g.cook(*node, {}), after = g.cook(*node, edits);
    std::map<std::tuple<std::uint32_t, float, float>, float> was;
    for (const auto& p : before.props) if (p.mesh >= kPropKeep && p.mesh < kPropCurtain) was[{p.mesh, p.px, p.pz}] = p.py;
    std::uint32_t houses = 0, moved = 0, raised = 0, podiums = 0, stones = 0;
    for (const auto& p : after.props) {
        stones += p.mesh == kPropIshigakiCorner;
        if (p.mesh < kPropKeep || p.mesh >= kPropCurtain) continue;
        const auto old = was.find({p.mesh, p.px, p.pz});
        CHECK(old != was.end()); // up or down, never along
        const auto pieces = g.city().between(node->origin.x + p.px - 0.01, node->origin.x + p.px + 0.01);
        const auto piece = std::find_if(pieces.begin(), pieces.end(), [&](const CityPiece& c) { return std::abs(c.z - node->origin.z - p.pz) < 0.01; });
        CHECK(piece != pieces.end());
        const auto s = CityPlan::settle(*piece, g, edits);
        CHECK(std::abs(s.p.y - p.py) < 0.01 && s.p.y >= s.high);
        ++houses; moved += std::abs(old->second - p.py) > 0.05f; raised += p.py > old->second + 1.0f; podiums += !s.built;
    }
    for (const auto& p : before.props) stones -= p.mesh == kPropIshigakiCorner;
    std::printf("earthworks: of %zu houses %u remain, %u moved, %u on new podiums\n", was.size(), houses, moved, podiums);
    CHECK(houses > 0.9 * was.size() && moved > 20 && raised > 10 && podiums > 0 && stones > 0);
}
// What is placed keeps out of each other's way: stems out of towers, shrines, boulders and logs; road furniture on the ground.
void placement(const Generator& g, core::JobSystem& jobs) {
    auto nodes = g.build_tree();
    std::erase_if(nodes, [](const NodeDesc& n) {
        const bool city = n.origin.x >= 7168.0 && n.origin.x < 8192.0 && n.origin.z >= -1024.0 && n.origin.z < 1024.0, woods = n.origin.x >= 2048.0 && n.origin.x < 4096.0;
        return n.key.kind != NodeKind::Terrain || n.key.level > 3 || !(city || (woods && (n.key.level == 1 || n.key.level == 2)));
    });
    struct Thing { WorldPos p; double yaw{}, size{}, height{}; std::uint32_t kind{}; };
    std::vector<Thing> towers, boulders, logs;
    std::map<std::pair<long, long>, std::vector<Thing>> stems; // by 16 m cell
    const auto cell = [](double v) { return std::lround(std::floor(v / 16.0)); };
    std::uint32_t furniture = 0, plants = 0;
    std::array<std::uint32_t, kPropTerraceWall - kPropKeep + 1> buildings{};
    const auto cooked = cook_all(g, nodes, {}, jobs);
    foundations(g, nodes, cooked);
    for (const auto& data : cooked) {
        for (const auto& p : data.props) {
            const Thing t{{data.origin.x + p.px, data.origin.y + p.py, data.origin.z + p.pz}, p.yaw, p.sx, p.sy, p.mesh};
            if (p.mesh == kPropFacade) towers.push_back(t);
            if (p.style == 9u) { // rocks come from the set of the biome they lie in
                const auto w = g.biome_weights(t.p.x, t.p.z);
                const auto b = static_cast<std::size_t>(std::max_element(w.begin(), w.end()) - w.begin());
                constexpr PropMesh meshes[]{kPropRockA, kPropRockB, kPropRockC, kPropRockTidal, kPropRockSlab, kPropRockTor, kPropRockCut, kPropRockColumn};
                if (w[b] > 0.9999f) CHECK(std::any_of(g.biomes().rocks[b].begin(), g.biomes().rocks[b].end(), [&](Rock r) { return meshes[static_cast<std::size_t>(r)] == p.mesh; }));
            }
            if (p.mesh >= kPropKeep && p.mesh <= kPropTerraceWall) ++buildings[p.mesh - kPropKeep];
            if (p.mesh == kPropErratic || p.mesh == kPropShelf || (p.style == 9u && p.sx >= 1.2f)) boulders.push_back(t);
            if (p.mesh == kPropNurseLog || p.mesh == kPropSplitLog) logs.push_back(t);
            if (p.mesh == kPropShrine || p.mesh == kPropGate || p.mesh == kPropLantern || p.mesh == kPropDohyo || p.mesh == kPropJoyato) { ++furniture; CHECK(std::abs(t.p.y - g.height(t.p.x, t.p.z, {})) < 0.3); }
        }
        for (const auto& f : data.foliage) {
            const auto species = foliage_species(f);
            if (species == kFoliageGrass || species == kFoliageReed || species == kFoliagePondweed) continue;
            const Thing t{{data.origin.x + foliage_x(f), data.origin.y + f.y, data.origin.z + foliage_z(f)}, 0, 0, 0, species};
            stems[{cell(t.p.x), cell(t.p.z)}].push_back(t); ++plants;
        }
    }
    const auto near = [&](const Thing& t, auto&& visit) {
        for (long j = -1; j <= 1; ++j) for (long i = -1; i <= 1; ++i)
            if (const auto s = stems.find({cell(t.p.x) + i, cell(t.p.z) + j}); s != stems.end()) for (const auto& p : s->second) visit(p);
    };
    // Every kind of building is used, and none makes the skyline: at most a quarter of the houses are alike.
    std::uint32_t houses = 0;
    for (std::uint32_t m = 0; m < kPropCurtain - kPropKeep; ++m) houses += buildings[m];
    for (std::uint32_t m = 0; m < buildings.size(); ++m) CHECK(buildings[m] > 0 && (m >= kPropCurtain - kPropKeep || buildings[m] < houses / 4));
    CHECK(houses > 1000 && buildings[kPropPalace - kPropKeep] == 1 && buildings[kPropCityGate - kPropKeep] == 2 && buildings[kPropCurtain - kPropKeep] > 30);
    CHECK(towers.size() > 20 && boulders.size() > 500 && logs.size() > 200 && furniture > 20 && plants > 50000);
    for (const auto& t : towers) near(t, [&](const Thing& p) { // inside a storey's walls
        const double c = std::cos(t.yaw), s = std::sin(t.yaw), dx = p.p.x - t.p.x, dz = p.p.z - t.p.z;
        CHECK(std::max(std::abs(c * dx - s * dz), std::abs(s * dx + c * dz)) > 0.5 * t.size || p.p.y > t.p.y + t.height || p.p.y < t.p.y - 0.5);
    });
    for (const auto& c : g.city().pieces()) if (c.footing != CityPiece::Tree) near({{c.x, 0, c.z}}, [&](const Thing& p) { CHECK(!CityPlan::covers(c, p.p.x, p.p.z, 0.0)); });
    for (const auto& t : boulders) near(t, [&](const Thing& p) { CHECK(std::hypot(p.p.x - t.p.x, p.p.z - t.p.z) > 0.7 * t.size); });
    for (const auto& t : logs) near(t, [&](const Thing& p) {
        if (kSpeciesForm[p.kind].stratum > Stratum::SubCanopy) return;
        const double ax = std::cos(t.yaw), az = -std::sin(t.yaw), dx = p.p.x - t.p.x, dz = p.p.z - t.p.z, along = std::clamp(dx * ax + dz * az, -3.0, 3.0);
        CHECK(std::hypot(dx - ax * along, dz - az * along) > 1.25);
    });
    for (const auto& f : g.road_features()) near({{f.x, 0, f.z}}, [&](const Thing& p) {
        if (f.kind == RoadFeature::Milestone && std::hypot(p.p.x - f.x, p.p.z - f.z) < 0.05) return; // the tree on the mound
        CHECK(std::hypot(p.p.x - f.x, p.p.z - f.z) > f.clear_m - 0.05);
    });
    std::printf("placement: %u houses, %zu storeys, %zu boulders, %zu logs and %u pieces of road furniture clear of %u plants\n", houses, towers.size(), boulders.size(), logs.size(), furniture, plants);
}
// The forest of the real world: every stratum is there, and what grows follows the water and the soil.
void forest(const Generator& g, core::JobSystem& jobs) {
    std::array<std::uint32_t, 4> strata{};
    double cedar_moisture = 0, cedars = 0, pine_moisture = 0, pines = 0, soil_under = 0, trees = 0, soil_all = 0, places = 0, needles_near = 0, needles_all = 0;
    std::uint32_t logs = 0;
    auto nodes = g.build_tree();
    std::erase_if(nodes, [](const NodeDesc& n) { return n.key.kind != NodeKind::Terrain || n.key.level > 2 || n.origin.x < 1900.0 || n.origin.x > 5600.0 || (n.key.level == 0 && (n.key.x + n.key.z) % 4 != 0); });
    const auto cooked = cook_all(g, nodes, {}, jobs);
    for (std::size_t c = 0; c < nodes.size(); ++c) {
        const auto& n = nodes[c];
        const auto& data = cooked[c];
        for (const auto& f : data.foliage) { // everything stands on the ground, and off the road
            const auto s = g.sample(data.origin.x + foliage_x(f), data.origin.z + foliage_z(f), {});
            const double over = data.origin.y + f.y - s.height;
            CHECK(over < 0.05 && over > -1.2 && s.road_distance > 4.9f);
        }
        for (const auto& p : data.props) logs += p.mesh == kPropNurseLog || p.mesh == kPropSplitLog || p.mesh == kPropSnag;
        for (const auto& f : data.foliage) {
            const auto species = foliage_species(f);
            const auto stratum = kSpeciesForm[species].stratum;
            ++strata[static_cast<std::size_t>(stratum)];
            CHECK(n.key.level == 2 ? stratum <= Stratum::SubCanopy : n.key.level == 1 ? stratum == Stratum::Shrub : stratum == Stratum::Ground);
            if (stratum != Stratum::Canopy) continue;
            const auto s = g.sample(data.origin.x + foliage_x(f), data.origin.z + foliage_z(f), {});
            CHECK(s.road_distance > 6.0f && s.height > 1.0);
            soil_under += s.soil; ++trees;
            if (species == kFoliageCedar) { cedar_moisture += s.moisture; ++cedars; needles_near += s.splat[kNeedles]; }
            if (species == kFoliagePine) { pine_moisture += s.moisture; ++pines; }
        }
        if (n.key.level == 2) for (double z = 16; z < 512; z += 32) for (double x = 16; x < 512; x += 32) {
            const auto s = g.sample(n.origin.x + x, n.origin.z + z, {});
            soil_all += s.soil; needles_all += s.splat[kNeedles]; ++places;
        }
    }
    CHECK(cedars > 500 && pines > 500 && logs > 50);
    for (const auto n : strata) CHECK(n > 1000);
    for (std::int32_t t = 16; t < 44; t += 3) { // the simulation is given the ground as it is
        const auto sites = g.growth_sites(t, t % 5 - 2, {});
        for (std::uint32_t k = 0; k < sites.size(); k += 37) {
            const auto s = g.sample(t * kGrowthTile - kGrowthApron + (k % kGrowthSide) * kGrowthLattice, (t % 5 - 2) * kGrowthTile - kGrowthApron + (k / kGrowthSide) * kGrowthLattice, {});
            CHECK(sites[k].soil == s.soil && sites[k].moisture == s.moisture && sites[k].height == static_cast<float>(s.height) && (sites[k].cover == s.cover || sites[k].cover == 0.0f));
        }
    }
    std::printf("forest: strata %u %u %u %u, %u logs and snags; moisture under cedar %.2f, pine %.2f; soil under trees %.2f m, everywhere %.2f m; needles under cedar %.2f, everywhere %.2f\n",
                strata[0], strata[1], strata[2], strata[3], logs, cedar_moisture / cedars, pine_moisture / pines, soil_under / trees, soil_all / places, needles_near / cedars, needles_all / places);
    CHECK(cedar_moisture / cedars > pine_moisture / pines + 0.05 && soil_under / trees > soil_all / places && needles_near / cedars > needles_all / places);
}
void ecology() {
    core::JobSystem jobs{{4, 2048, 8192, 1}};
    flora_meshes();
    const Generator g = make_generator(1, &jobs);
    erosion(g, &jobs);
    water(g);
    rivers(g);
    growth();
    forest(g, jobs);
    clearing(g, jobs);
    placement(g, jobs);
    earthworks(g);
    // One seed gives one file, whoever cooks it, and the maps in it are the ones that shaped the ground.
    const auto read = [](const std::string& path) {
        std::vector<char> v(static_cast<std::size_t>(fs::file_size(path)));
        std::FILE* f = std::fopen(path.c_str(), "rb"); CHECK(f && std::fread(v.data(), 1, v.size(), f) == v.size()); std::fclose(f);
        return v;
    };
    const auto one = (root / "one.s2w").string(), two = (root / "two.s2w").string();
    core::JobSystem more{{7, 2048, 8192, 1}};
    CHECK(cook(one, {1, 0, 0, {}}, &jobs) && cook(two, {1, 0, 0, {}}, &more));
    auto bytes = read(one);
    CHECK(bytes == read(two));
    const auto same_maps = [&](const char* path) {
        auto w = World::open(path, &jobs, nullptr, nullptr);
        CHECK(w);
        const auto& m = *(*w)->generator().maps();
        return m.height_delta == g.maps()->height_delta && m.flow == g.maps()->flow && m.soil == g.maps()->soil && m.curvature == g.maps()->curvature;
    };
    CHECK(same_maps(one.c_str()));
    // Damaged maps are noticed and rebuilt from the seed; a size that does not add up is refused.
    std::uint64_t index{}, maps{};
    std::memcpy(&index, bytes.data() + 32, 8); std::memcpy(&maps, bytes.data() + 56, 8);
    CHECK(maps > 100000 && maps < index);
    const auto save = [&] { std::FILE* f = std::fopen(two.c_str(), "wb"); CHECK(f && std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size()); std::fclose(f); };
    bytes[index - maps / 2] ^= 0x10; save();
    CHECK(same_maps(two.c_str()));
    for (const std::uint64_t wrong : {std::uint64_t{0}, maps - 1, maps + 1, index, ~std::uint64_t{0}}) {
        std::memcpy(bytes.data() + 56, &wrong, 8); save();
        CHECK(!World::open(two, &jobs, nullptr, nullptr));
    }
    std::puts("ok ecology");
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
    if (part.empty() || part == "ecology") ecology();
    if (part.empty() || part == "river-beds") {
        core::JobSystem jobs{{4, 2048, 8192, 1}};
        const Generator g = make_generator(1, &jobs);
        bends(g);
        beds(g, jobs);
    }
    if (part.empty() || part == "streaming") streaming();
    if (part.empty() || part == "corruption") corruption();
    if (part.empty() || part == "robust") robust();
    std::error_code ec;
    fs::remove_all(root, ec);
    std::puts("OK: M8 world core");
}
