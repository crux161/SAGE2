// SPDX-License-Identifier: Apache-2.0
#include "world.hpp"
#include "lz4_block.hpp"
#include <cstdio>
#include <cstring>
#include <thread>

namespace sage2::world {
namespace {
constexpr std::size_t kChunkBytes = 65536;
constexpr char kMagic[8] = {'S', 'A', 'G', 'E', '2', 'W', 'L', 'D'};
constexpr std::uint32_t kFileVersion = 2;
constexpr std::uint32_t kStoredRaw = 0x80000000u;

struct FileHeader {
    char magic[8]{};
    std::uint32_t version{}, generator_version{};
    std::uint64_t seed{};
    std::uint32_t nodes{}, chunks{};
    std::uint64_t index_offset{}, index_bytes{}, index_hash{}, maps_bytes{}; // the terrain maps lie just before the index
    std::uint64_t biomes_bytes{}, biomes_hash{};                             // and the biome file, as text, before them
};
static_assert(sizeof(FileHeader) == 80);
struct FileNode {
    double min[3]{}, max[3]{}, origin[3]{};
    std::uint32_t kind{}, level{};
    std::int32_t x{}, y{}, z{};
    std::uint32_t parent{}, first_child{}, child_count{}, island{};
    std::uint32_t stored{}, raw{}, first_chunk{}, chunk_count{};
    std::uint32_t pages{}, clusters{}, props{}, foliage{}, heights{}, triangles{}, reserved{};
    std::uint64_t offset{};
};
static_assert(sizeof(FileNode) == 160);
struct FileChunk { std::uint32_t stored{}, checksum{}; };

std::uint64_t fnv64(const std::byte* p, std::size_t n) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    for (std::size_t i = 0; i < n; ++i) { h ^= std::to_integer<std::uint64_t>(p[i]); h *= 1099511628211ULL; }
    return h;
}
// Word-at-a-time checksum: cheap enough to verify every chunk while streaming.
std::uint32_t checksum(std::span<const std::byte> data) noexcept {
    std::uint64_t h = 0x9e3779b97f4a7c15ULL ^ data.size();
    std::size_t i = 0;
    for (; i + 8 <= data.size(); i += 8) { std::uint64_t v; std::memcpy(&v, data.data() + i, 8); h = (h ^ v) * 0xff51afd7ed558ccdULL; h ^= h >> 32; }
    for (; i < data.size(); ++i) h = (h ^ std::to_integer<std::uint64_t>(data[i])) * 0xff51afd7ed558ccdULL;
    return static_cast<std::uint32_t>(h ^ (h >> 32));
}
template<class T> void append(std::vector<std::byte>& out, const std::vector<T>& v) {
    const auto bytes = std::as_bytes(std::span{v});
    out.insert(out.end(), bytes.begin(), bytes.end());
}
struct Cooked { FileNode node; std::vector<std::byte> stored; std::vector<FileChunk> chunks; };

void compress(std::span<const std::byte> raw, std::vector<std::byte>& stored, std::vector<FileChunk>& chunks) {
    std::vector<std::byte> shuffled(kChunkBytes), packed(lz4_bound(kChunkBytes));
    for (std::size_t at = 0; at < raw.size(); at += kChunkBytes) {
        const auto in = raw.subspan(at, std::min(kChunkBytes, raw.size() - at));
        const std::span<std::byte> tmp{shuffled.data(), in.size()};
        shuffle32(in, tmp);
        const std::size_t size = lz4_compress(tmp, packed);
        const bool use = size && size < in.size();
        const std::byte* source = use ? packed.data() : in.data();
        const std::size_t bytes = use ? size : in.size();
        stored.insert(stored.end(), source, source + bytes);
        chunks.push_back({static_cast<std::uint32_t>(bytes) | (use ? 0u : kStoredRaw), checksum(in)});
    }
}
// `stored` holds exactly the bytes the chunks name; read_index() has checked every size. It moves past them.
template<class C> bool decompress(std::span<const C> chunks, const std::byte*& stored, std::span<std::byte> raw) {
    std::vector<std::byte> tmp(kChunkBytes);
    std::size_t out = 0;
    for (const auto& chunk : chunks) {
        const std::size_t bytes = chunk.stored & ~kStoredRaw, size = std::min(kChunkBytes, raw.size() - out);
        const auto target = raw.subspan(out, size);
        if (chunk.stored & kStoredRaw) {
            if (bytes != size) return false;
            std::memcpy(target.data(), stored, size);
        } else {
            if (!lz4_decompress({stored, bytes}, {tmp.data(), size})) return false;
            unshuffle32({tmp.data(), size}, target);
        }
        if (checksum(target) != chunk.checksum) return false;
        stored += bytes; out += size;
    }
    return true;
}
constexpr std::size_t kMapsRaw = kMapCells * (sizeof(std::int16_t) + 3), kMapsChunks = (kMapsRaw + kChunkBytes - 1) / kChunkBytes;

Cooked encode(const NodeDesc& d, const NodeData& data) {
    Cooked out;
    auto& n = out.node;
    n.min[0] = d.bounds.min.x; n.min[1] = d.bounds.min.y; n.min[2] = d.bounds.min.z;
    n.max[0] = d.bounds.max.x; n.max[1] = d.bounds.max.y; n.max[2] = d.bounds.max.z;
    n.origin[0] = d.origin.x; n.origin[1] = d.origin.y; n.origin[2] = d.origin.z;
    n.kind = static_cast<std::uint32_t>(d.key.kind); n.level = d.key.level; n.x = d.key.x; n.y = d.key.y; n.z = d.key.z;
    n.parent = d.parent; n.first_child = d.first_child; n.child_count = d.child_count; n.island = d.island;
    n.pages = data.page_count(); n.clusters = static_cast<std::uint32_t>(data.clusters.size());
    n.props = static_cast<std::uint32_t>(data.props.size()); n.foliage = static_cast<std::uint32_t>(data.foliage.size());
    n.heights = static_cast<std::uint32_t>(data.heights.size()); n.triangles = data.triangles;
    std::vector<std::byte> raw;
    append(raw, data.pages); append(raw, data.clusters); append(raw, data.props); append(raw, data.foliage); append(raw, data.heights);
    n.raw = static_cast<std::uint32_t>(raw.size());
    compress(raw, out.stored, out.chunks);
    n.stored = static_cast<std::uint32_t>(out.stored.size());
    n.chunk_count = static_cast<std::uint32_t>(out.chunks.size());
    return out;
}
std::uint32_t pack4(const std::array<float, kSurfaceChannels>& s, std::uint32_t first) noexcept {
    std::uint32_t v = 0;
    for (std::uint32_t i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(std::clamp(s[first + i], 0.0f, 1.0f) * 255.0f + 0.5f) << (8 * i);
    return v;
}
} // namespace

Sage2WorldSettings default_world_settings() noexcept {
    Sage2WorldSettings s{};
    s.detail = 1.0f; s.commit_budget_ms = 0.6f; s.foliage_density = 1.0f;
    s.foliage_mesh_distance_m = 46.0f; s.foliage_far_distance_m = 1500.0f; s.grass_distance_m = 55.0f;
    s.max_inflight_nodes = 24; s.eviction_grace_frames = 30; s.vram_page_budget = 2600;
    s.biome_atmosphere = 1; s.terrain_sun_shadows = 1;
    return s;
}
bool valid_world_settings(const Sage2WorldSettings& s) noexcept {
    auto in = [](float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; };
    return in(s.detail, 0.5f, 2.0f) && in(s.commit_budget_ms, 0.1f, 4.0f) && in(s.foliage_density, 0.0f, 1.0f) &&
           in(s.foliage_mesh_distance_m, 0.0f, 400.0f) && in(s.foliage_far_distance_m, 10.0f, 4000.0f) && in(s.grass_distance_m, 0.0f, 200.0f) &&
           s.max_inflight_nodes >= 1 && s.max_inflight_nodes <= 64 && s.vram_page_budget >= 256 && s.vram_page_budget <= 3500 &&
           s.biome_atmosphere <= 1 && s.terrain_sun_shadows <= 1 && s.terrain_direct <= 3;
}
bool valid_override(const Sage2WorldOverride& o) noexcept {
    if (!finite({o.center.x, o.center.y, o.center.z}) || !std::isfinite(o.radius_m) || !std::isfinite(o.strength) ||
        o.radius_m <= 0.5f || o.radius_m > 2000.0f || o.kind > SAGE2_WORLD_OVERRIDE_PAINT_BIOME || o.biome >= SAGE2_BIOME_COUNT) return false;
    if (o.kind <= SAGE2_WORLD_OVERRIDE_FLATTEN) return std::abs(o.strength) <= 2000.0f;
    return o.strength >= 0.0f && o.strength <= 1.0f;
}

// ---- Cooking -----------------------------------------------------------------
Result<Sage2WorldCookResult> cook_world(const std::string& path, const Sage2WorldCookDesc& desc, core::JobSystem* jobs) {
    if (desc.flags || desc.reserved || desc.utf8_biomes.reserved || path.empty()) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    const std::uint64_t start = steady_ns();
    std::shared_ptr<const BiomeGraph> biomes = BiomeGraph::standard();
    if (std::string error; desc.utf8_biomes.len && !(biomes = BiomeGraph::parse({desc.utf8_biomes.data, desc.utf8_biomes.len}, error))) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    const Generator generator = make_generator(desc.seed, jobs, biomes);
    const auto nodes = generator.build_tree();
    std::vector<std::uint32_t> order(nodes.size());
    for (std::uint32_t i = 0; i < order.size(); ++i) order[i] = i;
    // Morton order on a 256 m lattice: neighbours, and all their levels, sit together on disk.
    auto key = [&](std::uint32_t i) {
        const auto c = nodes[i].bounds.center();
        return morton3(static_cast<std::int32_t>(std::floor(c.x / 256.0)), static_cast<std::int32_t>(std::floor(c.y / 256.0)), static_cast<std::int32_t>(std::floor(c.z / 256.0)));
    };
    std::sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) { const auto ka = key(a), kb = key(b); return ka != kb ? ka < kb : a < b; });

    const std::string temporary = path + ".partial";
#ifdef _WIN32
    std::FILE* file = _wfopen(native_path(temporary).c_str(), L"wb");
#else
    std::FILE* file = std::fopen(temporary.c_str(), "wb");
#endif
    if (!file) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    FileHeader header{};
    std::memcpy(header.magic, kMagic, sizeof kMagic);
    header.version = kFileVersion; header.generator_version = kGeneratorVersion; header.seed = desc.seed;
    header.nodes = static_cast<std::uint32_t>(nodes.size());
    bool ok = std::fwrite(&header, sizeof header, 1, file) == 1;
    std::uint64_t offset = sizeof header;
    std::vector<FileNode> table(nodes.size());
    std::vector<FileChunk> chunks;
    Sage2WorldCookResult result{};
    struct Batch { const Generator& g; const std::vector<NodeDesc>& nodes; const std::vector<std::uint32_t>& order; std::size_t first; std::vector<Cooked> out; };
    constexpr std::size_t batch_size = 96;
    static const OverrideSet none;
    for (std::size_t first = 0; ok && first < order.size(); first += batch_size) {
        Batch batch{generator, nodes, order, first, std::vector<Cooked>(std::min(batch_size, order.size() - first))};
        auto run = [](std::uint32_t begin, std::uint32_t end, std::uint32_t, void* user) noexcept {
            auto& b = *static_cast<Batch*>(user);
            for (std::uint32_t i = begin; i < end; ++i) {
                const auto& d = b.nodes[b.order[b.first + i]];
                b.out[i] = encode(d, b.g.cook(d, none));
            }
        };
        const auto count = static_cast<std::uint32_t>(batch.out.size());
        if (!jobs || jobs->parallel_for(count, 1, run, &batch) != SAGE2_OK) run(0, count, 0, &batch);
        for (std::size_t i = 0; ok && i < batch.out.size(); ++i) {
            auto& c = batch.out[i];
            c.node.offset = offset;
            c.node.first_chunk = static_cast<std::uint32_t>(chunks.size());
            chunks.insert(chunks.end(), c.chunks.begin(), c.chunks.end());
            ok = c.stored.empty() || std::fwrite(c.stored.data(), 1, c.stored.size(), file) == c.stored.size();
            offset += c.stored.size();
            result.raw_bytes += c.node.raw; result.triangles += c.node.triangles;
            result.volume_nodes += c.node.kind == static_cast<std::uint32_t>(NodeKind::Volume);
            table[order[first + i]] = c.node;
        }
    }
    // Drop candidate volume cells that turned out to hold no surface; they own no payload.
    std::vector<std::uint32_t> moved(table.size(), UINT32_MAX);
    std::vector<FileNode> kept;
    for (std::uint32_t i = 0; i < table.size(); ++i) if (table[i].pages) { moved[i] = static_cast<std::uint32_t>(kept.size()); kept.push_back(table[i]); }
    for (auto& n : kept) {
        if (n.parent != UINT32_MAX) n.parent = moved[n.parent];
        std::uint32_t first = 0, count = 0;
        for (std::uint32_t c = n.first_child; c < n.first_child + n.child_count; ++c) if (moved[c] != UINT32_MAX && !count++) first = moved[c];
        n.first_child = first; n.child_count = count;
    }
    result.volume_nodes -= static_cast<std::uint32_t>(table.size() - kept.size());
    table = std::move(kept);
    header.nodes = static_cast<std::uint32_t>(table.size());
    header.biomes_bytes = biomes->text.size(); header.biomes_hash = fnv64(reinterpret_cast<const std::byte*>(biomes->text.data()), biomes->text.size());
    ok = ok && std::fwrite(biomes->text.data(), 1, biomes->text.size(), file) == biomes->text.size();
    offset += biomes->text.size(); result.raw_bytes += biomes->text.size();
    std::vector<std::byte> maps, stored_maps;
    append(maps, generator.maps()->height_delta); append(maps, generator.maps()->flow); append(maps, generator.maps()->soil); append(maps, generator.maps()->curvature);
    compress(maps, stored_maps, chunks);
    header.maps_bytes = stored_maps.size();
    ok = ok && std::fwrite(stored_maps.data(), 1, stored_maps.size(), file) == stored_maps.size();
    offset += stored_maps.size(); result.raw_bytes += maps.size();
    std::vector<std::byte> index;
    append(index, table); append(index, chunks);
    header.chunks = static_cast<std::uint32_t>(chunks.size());
    header.index_offset = offset; header.index_bytes = index.size(); header.index_hash = fnv64(index.data(), index.size());
    ok = ok && std::fwrite(index.data(), 1, index.size(), file) == index.size() && std::fseek(file, 0, SEEK_SET) == 0 && std::fwrite(&header, sizeof header, 1, file) == 1;
    ok = std::fclose(file) == 0 && ok;
    std::error_code error;
    if (ok) std::filesystem::rename(native_path(temporary), native_path(path), error); // replaces the old file in one step
    if (!ok || error) { std::filesystem::remove(native_path(temporary), error); return std::unexpected(SAGE2_ERROR_ENGINE); }
    result.file_bytes = offset + index.size();
    result.nodes = header.nodes; result.chunks = header.chunks;
    result.seconds = static_cast<double>(steady_ns() - start) * 1e-9;
    return result;
}

namespace {
constexpr std::uint32_t kMaxNodePages = 128; // the largest cooked node uses about a quarter of this
constexpr std::uint32_t kGroundCellsX = static_cast<std::uint32_t>((kWorldMaxX - kWorldMinX) / kCellSize);
constexpr std::uint32_t kGroundCellsZ = static_cast<std::uint32_t>((kWorldMaxZ - kWorldMinZ) / kCellSize);
std::size_t ground_cell(double x, double z) noexcept {
    const auto i = static_cast<std::size_t>((x - kWorldMinX) / kCellSize), j = static_cast<std::size_t>((z - kWorldMinZ) / kCellSize);
    return j * kGroundCellsX + i;
}
bool inside_world(double x, double z) noexcept { return x >= kWorldMinX && x < kWorldMaxX && z >= kWorldMinZ && z < kWorldMaxZ; }
// A node's place follows from its key; anything else in the file is damage or an attack.
bool valid_node(const NodeDesc& n) noexcept {
    if (!finite(n.bounds.min) || !finite(n.bounds.max) || !finite(n.origin)) return false;
    const WorldPos size = n.bounds.max - n.bounds.min;
    if (size.x <= 0 || size.y <= 0 || size.z <= 0 || std::abs(n.bounds.min.y) > 2e4 || std::abs(n.bounds.max.y) > 2e4) return false;
    if (n.key.kind == NodeKind::Terrain) {
        const double s = level_size(n.key.level);
        return n.island == UINT32_MAX && n.origin.x == n.key.x * s && n.origin.y == 0 && n.origin.z == n.key.z * s && inside_world(n.origin.x, n.origin.z) &&
               n.bounds.min.x == n.origin.x && n.bounds.min.z == n.origin.z && size.x == s && size.z == s;
    }
    if (n.key.level > 1 || std::max({size.x, size.y, size.z}) > 4096.0 || !inside_world(n.origin.x, n.origin.z) || std::abs(n.origin.y) > 2e4) return false;
    return n.key.level == 1 ? n.parent == UINT32_MAX : n.origin.x == n.key.x * kCellSize && n.origin.y == n.key.y * kCellSize && n.origin.z == n.key.z * kCellSize;
}
bool all_finite(std::initializer_list<float> v) noexcept { for (float f : v) if (!std::isfinite(f) || std::abs(f) > 1e6f) return false; return true; }
} // namespace

// ---- Opening -----------------------------------------------------------------
bool World::read_index(const std::string& path) {
    if (!file_.open(path)) return false;
    FileHeader h{};
    if (!file_.read_now(0, std::as_writable_bytes(std::span{&h, 1})) || std::memcmp(h.magic, kMagic, sizeof kMagic) != 0 ||
        h.version != kFileVersion || h.generator_version != kGeneratorVersion || h.nodes == 0 || h.nodes > 1u << 20 || h.chunks > 1u << 24 ||
        h.index_bytes != std::uint64_t{h.nodes} * sizeof(FileNode) + std::uint64_t{h.chunks} * sizeof(FileChunk) ||
        h.index_offset > file_.size() || h.index_bytes != file_.size() - h.index_offset || h.chunks < kMapsChunks ||
        h.index_offset < sizeof(FileHeader) || h.maps_bytes > h.index_offset - sizeof(FileHeader) || h.maps_bytes > kMapsRaw ||
        h.biomes_bytes == 0 || h.biomes_bytes > kBiomeTextMax || h.biomes_bytes > h.index_offset - sizeof(FileHeader) - h.maps_bytes) return false;
    // Without its biomes nothing in the file can be judged or rebuilt, so any damage there is final.
    std::string text(h.biomes_bytes, '\0'), error;
    if (!file_.read_now(h.index_offset - h.maps_bytes - h.biomes_bytes, std::as_writable_bytes(std::span{text})) ||
        fnv64(reinterpret_cast<const std::byte*>(text.data()), text.size()) != h.biomes_hash) return false;
    const auto biomes = text == BiomeGraph::standard()->text ? BiomeGraph::standard() : BiomeGraph::parse(text, error);
    if (!biomes) return false;
    std::vector<std::byte> index(h.index_bytes);
    if (!file_.read_now(h.index_offset, index) || fnv64(index.data(), index.size()) != h.index_hash) return false;
    std::vector<FileNode> table(h.nodes);
    std::memcpy(table.data(), index.data(), h.nodes * sizeof(FileNode));
    chunks_.resize(h.chunks);
    static_assert(sizeof(Chunk) == sizeof(FileChunk));
    if (h.chunks) std::memcpy(chunks_.data(), index.data() + h.nodes * sizeof(FileNode), h.chunks * sizeof(FileChunk));
    std::vector<std::byte> stored_maps(h.maps_bytes);
    std::uint64_t maps_total = 0;
    const std::span<const Chunk> map_chunks{chunks_.data() + (h.chunks - kMapsChunks), kMapsChunks};
    for (const auto& c : map_chunks) maps_total += c.stored & ~kStoredRaw;
    if (maps_total != h.maps_bytes) return false;
    auto maps = std::make_shared<TerrainMaps>();
    const std::byte* packed_maps = stored_maps.data();
    if (std::vector<std::byte> raw(kMapsRaw); file_.read_now(h.index_offset - h.maps_bytes, stored_maps) && decompress(map_chunks, packed_maps, raw)) {
        const std::byte* p = raw.data();
        const auto take = [&](auto& v) { v.resize(kMapCells); std::memcpy(v.data(), p, kMapCells * sizeof(v[0])); p += kMapCells * sizeof(v[0]); };
        take(maps->height_delta); take(maps->flow); take(maps->soil); take(maps->curvature);
        generator_ = Generator{h.seed, std::move(maps), biomes};
    } else generator_ = make_generator(h.seed, jobs_, biomes); // damaged like a node can be, and rebuilt like one
    std::uint64_t payload = 0, chunk_total = 0;
    for (std::uint32_t i = 0; i < h.nodes; ++i) {
        const auto& f = table[i];
        const std::uint64_t expected = std::uint64_t{f.pages} * kChunkBytes + std::uint64_t{f.clusters} * sizeof(render::GpuClusterDesc) +
            std::uint64_t{f.props} * sizeof(PropInstance) + std::uint64_t{f.foliage} * sizeof(FoliagePoint) + std::uint64_t{f.heights} * 4u;
        if (f.kind > 1 || f.level >= kTerrainLevels || f.pages == 0 || f.pages > kMaxNodePages || f.clusters > kMaxNodePages * 248u || f.props > 1u << 16 ||
            f.foliage > 1u << 18 || f.stored == 0 || expected != f.raw || f.offset > h.index_offset || f.stored > h.index_offset - f.offset ||
            f.chunk_count != (f.raw + kChunkBytes - 1) / kChunkBytes || f.first_chunk > h.chunks || f.chunk_count > h.chunks - f.first_chunk ||
            (f.child_count && (f.first_child <= i || f.first_child > h.nodes || f.child_count > h.nodes - f.first_child)) ||
            (f.parent != UINT32_MAX && f.parent >= i) || (f.kind == 1 && f.island >= generator_.islands().size()) ||
            (f.heights != 0 && f.heights != 64u * 64u)) return false;
        std::uint64_t sum = 0;
        for (std::uint32_t c = 0; c < f.chunk_count; ++c) {
            const std::uint32_t stored = chunks_[f.first_chunk + c].stored & ~kStoredRaw;
            if (stored == 0 || stored > kChunkBytes) return false; // incompressible chunks are kept raw
            sum += stored;
        }
        if (sum != f.stored) return false;
        payload += f.stored; chunk_total += f.chunk_count;
        NodeDesc d{};
        d.key = {static_cast<NodeKind>(f.kind), f.level, f.x, f.y, f.z};
        d.bounds = {{f.min[0], f.min[1], f.min[2]}, {f.max[0], f.max[1], f.max[2]}};
        d.origin = {f.origin[0], f.origin[1], f.origin[2]};
        d.parent = f.parent; d.first_child = f.first_child; d.child_count = f.child_count; d.island = f.island;
        if (!valid_node(d)) return false;
        nodes_.push_back(d);
        records_.push_back({f.offset, f.stored, f.raw, f.first_chunk, f.chunk_count, f.pages, f.clusters, f.props, f.foliage, f.heights, f.triangles});
        if (f.parent == UINT32_MAX) roots_.push_back(i);
    }
    // Every payload byte and chunk belongs to exactly one node, so a small file cannot claim
    // unbounded memory. The nodes form a strict tree: each child names its parent, sits one
    // level below it and is listed once, which bounds every walk by the level count.
    if (payload != h.index_offset - sizeof(FileHeader) - h.maps_bytes - h.biomes_bytes || chunk_total + kMapsChunks != h.chunks) return false;
    std::uint32_t listed = 0;
    for (std::uint32_t i = 0; i < h.nodes; ++i) for (std::uint32_t c = 0; c < nodes_[i].child_count; ++c) {
        const auto& child = nodes_[nodes_[i].first_child + c];
        if (child.parent != i || child.key.kind != nodes_[i].key.kind || child.key.level + 1u != nodes_[i].key.level || child.island != nodes_[i].island) return false;
        ++listed;
    }
    if (listed + roots_.size() != h.nodes) return false;
    state_.resize(h.nodes);
    ground_cells_.assign(std::size_t{kGroundCellsX} * kGroundCellsZ, UINT32_MAX);
    for (std::uint32_t i = 0; i < h.nodes; ++i) {
        const auto& n = nodes_[i];
        base_height_.push_back({n.bounds.min.y, n.bounds.max.y});
        if (n.key.kind == NodeKind::Terrain && n.key.level == 0) ground_cells_[ground_cell(n.origin.x + 1.0, n.origin.z + 1.0)] = i;
        if (n.key.kind == NodeKind::Volume && n.parent == UINT32_MAX) volume_roots_.push_back(i);
    }
    return true;
}
Result<std::unique_ptr<World>> World::open(const std::string& path, core::JobSystem* jobs, ColliderSink* physics, NodeSink* sink) {
    std::unique_ptr<World> world{new World{Generator{0}, jobs, physics, sink}};
    if (!world->read_index(path)) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    world->shore_ = ShoreMap::build(world->generator_, jobs);
    world->rivers_ = RiverFlow::build(world->generator_);
    return world;
}
World::~World() {
    file_.close(); // completes every queued read with an error; no new decode jobs start after this
    for (std::uint32_t i = 0; i < state_.size(); ++i) if (state_[i].phase == Phase::Resident) evict(i);
    while (jobs_in_flight_.load(std::memory_order_acquire) != 0) std::this_thread::yield();
}

// ---- Worker side ---------------------------------------------------------------
bool World::decode(Load& load) const {
    const auto& r = records_[load.node];
    if (load.generate) {
        load.data = std::make_unique<NodeData>(generator_.cook(nodes_[load.node], *load.overrides));
        load.data->stage(load.arena);
    } else {
        // Pages come first and are a chunk each, so they land where the GPU copy reads them.
        static_assert(kChunkBytes == render::kClusterPageBytes);
        auto data = std::make_unique<NodeData>();
        data->staged = StagedPages{load.arena, r.pages};
        const std::size_t page_words = std::size_t{r.pages} * render::kClusterPageWords;
        if (!data->staged) data->pages.resize(page_words);
        std::uint32_t* const words = data->staged ? data->staged.words() : data->pages.data();
        const std::span<const Chunk> chunks{chunks_.data() + r.first_chunk, r.chunks};
        const std::byte* stored = load.stored.get();
        if (!decompress(chunks.first(r.pages), stored, std::as_writable_bytes(std::span{words, page_words}))) return false;
        std::vector<std::byte> raw(r.raw - page_words * 4u);
        if (!decompress(chunks.subspan(r.pages), stored, raw)) return false;
        data->origin = nodes_[load.node].origin;
        data->triangles = r.triangles;
        const std::byte* p = raw.data();
        auto take = [&](auto& v, std::size_t count) { v.resize(count); if (count) std::memcpy(v.data(), p, count * sizeof(v[0])); p += count * sizeof(v[0]); };
        take(data->clusters, r.clusters); take(data->props, r.props); take(data->foliage, r.foliage); take(data->heights, r.heights);
        for (const auto& c : data->clusters) {
            const std::uint32_t verts = c.counts_and_lod & 255u, tris = (c.counts_and_lod >> 8) & 255u;
            if (c.page_id >= r.pages || c.vertex_word_off > render::kClusterPageWords || verts * 8u > render::kClusterPageWords - c.vertex_word_off ||
                c.tri_word_off > render::kClusterPageWords || tris > render::kClusterPageWords - c.tri_word_off) return false;
            // A node streams as a whole, so clusters never name children the GPU would have to look up.
            if (tris > render::kMeshletMaxTris || c.child_page_count != 0 || !all_finite({c.center[0], c.center[1], c.center[2], c.radius})) return false;
            const std::uint32_t* page = words + std::size_t{c.page_id} * render::kClusterPageWords;
            for (std::uint32_t t = 0; t < tris; ++t) {
                const std::uint32_t w = page[c.tri_word_off + t];
                if ((w & 255u) >= verts || ((w >> 8) & 255u) >= verts || ((w >> 16) & 255u) >= verts) return false;
            }
            for (std::uint32_t v = 0; v < verts; ++v) {
                float q[3];
                std::memcpy(q, page + c.vertex_word_off + v * 8u, sizeof q);
                if (!all_finite({q[0], q[1], q[2]})) return false;
            }
        }
        for (const auto& i : data->props)
            if (i.mesh >= kPropMeshCount || !all_finite({i.px, i.py, i.pz, i.yaw, i.pitch}) || !all_finite({i.sx, i.sy, i.sz}) || std::min({i.sx, i.sy, i.sz}) <= 0.0f || std::max({i.sx, i.sy, i.sz}) > 1e3f) return false;
        for (const auto& f : data->foliage) if (foliage_species(f) >= kFoliageSpeciesCount || !all_finite({f.y})) return false;
        for (float h : data->heights) if (!all_finite({h})) return false;
        load.data = std::move(data);
    }
    if (load.wants_collider) {
        const auto& d = *load.data;
        if (!d.heights.empty()) load.shape = physics_->build_heights(d.heights, kTerrainQuads + 1u, static_cast<float>(kCellSize));
        else {
            std::vector<math::Vec3> soup;
            for (const auto& c : d.clusters) {
                const std::uint32_t* page = d.page_words() + std::size_t{c.page_id} * render::kClusterPageWords;
                for (std::uint32_t t = 0; t < ((c.counts_and_lod >> 8) & 255u); ++t) for (int k = 0; k < 3; ++k) {
                    math::Vec3 v;
                    const std::uint32_t at = c.vertex_word_off + ((page[c.tri_word_off + t] >> (8 * k)) & 255u) * 8u;
                    std::memcpy(&v, page + at, sizeof v);
                    soup.push_back(v);
                }
            }
            load.shape = physics_->build_mesh(soup);
        }
    }
    if (physics_ && !load.data->props.empty()) load.prop_shape = physics_->build_props(load.data->props);
    return true;
}
void World::run_load(std::unique_ptr<Load> load) noexcept {
    load->ok = decode(*load);
    load->stored = {}; load->arena = {};
    const std::lock_guard lock{done_mutex_};
    done_.push_back(std::move(load));
}

// ---- Partition -----------------------------------------------------------------
double World::refine_distance(const NodeDesc& n) const noexcept {
    if (!n.child_count) return -1.0;
    const double base = n.key.kind == NodeKind::Volume ? 430.0 : level_size(n.key.level) * 1.55;
    return base * settings_.detail * fit_;
}
void World::want(std::uint32_t node, WorldPos focus, WorldPos velocity, std::uint32_t bit) {
    auto& s = state_[node];
    const auto& n = nodes_[node];
    if (s.last_wanted != frame_) { s.last_wanted = frame_; s.foci = 0; s.deadline_ns = UINT64_MAX; wanted_.push_back(node); }
    s.foci |= bit;
    // Deadline: when the focus could cross the distance at which this node must be on screen.
    const double here = n.bounds.distance(focus);
    const double needed = n.parent == UINT32_MAX ? 1e9 : refine_distance(nodes_[n.parent]);
    const double speed = std::max(length(velocity), 8.0);
    const double seconds = std::clamp((here - needed) / speed, 0.0, 20.0) + (n.parent == UINT32_MAX ? 0.0 : 0.05 * (kTerrainLevels - n.key.level)) + 0.05;
    s.deadline_ns = std::min(s.deadline_ns, steady_ns() + static_cast<std::uint64_t>(seconds * 1e9));
    const double reach = refine_distance(n);
    if (reach < 0) return;
    const double margin = reach * 1.12 + 24.0 * fit_; // load slightly before the draw cut needs it
    if (here < margin || n.bounds.distance(focus + velocity * 1.0) < margin)
        for (std::uint32_t c = 0; c < n.child_count; ++c) want(n.first_child + c, focus, velocity, bit);
}
void World::draw(std::uint32_t node, WorldPos camera, std::uint64_t& hash) {
    auto& s = state_[node];
    if (s.phase != Phase::Resident || (sink_ && !s.on_gpu)) return;
    const auto& n = nodes_[node];
    bool refine = false;
    if (n.bounds.distance(camera) < refine_distance(n)) {
        refine = true;
        for (std::uint32_t c = 0; c < n.child_count; ++c) { const auto& k = state_[n.first_child + c]; refine = refine && k.phase == Phase::Resident && (!sink_ || k.on_gpu); }
        if (!refine) drew_fallback_ = true;
    }
    s.drawn = true;
    draw_.push_back({node, !refine});
    hash = (hash ^ (std::uint64_t{node} * 2u + !refine + 1u) ^ (std::uint64_t{s.ticket} << 32)) * 1099511628211ULL;
    if (refine) for (std::uint32_t c = 0; c < n.child_count; ++c) draw(n.first_child + c, camera, hash);
}
void World::request(std::uint32_t node) {
    auto& s = state_[node];
    const auto& r = records_[node];
    auto load = std::make_unique<Load>();
    load->world = this; load->node = node; load->ticket = s.ticket;
    // Only the edits that reach this node: sampling cost must not grow with all artist work.
    auto local = std::make_shared<OverrideSet>();
    for (const auto& o : *overrides_) if (touches(nodes_[node], o.desc)) local->push_back(o);
    // A node whose stored bytes keep failing is rebuilt from the generator that cooked it.
    load->generate = !local->empty() || s.failures >= 3u;
    load->overrides = std::move(local);
    load->arena = arena_;
    load->wants_collider = physics_ && nodes_[node].key.level == 0;
    if (s.phase == Phase::Unloaded) s.phase = Phase::Loading;
    s.stale = false;
    ++loads_in_flight_;
    const auto start_job = [](Load* raw) noexcept {
        World* w = raw->world;
        core::TaskDesc task{};
        task.priority = core::TaskPriority::Low; task.flags = core::kTaskDetached; task.name = "world.decode"; task.user_data = raw;
        task.function = [](const core::TaskContext&, void* user) noexcept -> Sage2Result {
            std::unique_ptr<Load> l{static_cast<Load*>(user)};
            World* world = l->world;
            world->run_load(std::move(l));
            world->jobs_in_flight_.fetch_sub(1, std::memory_order_release);
            return SAGE2_OK;
        };
        if (!w->jobs_ || w->jobs_->worker_count() == 0 || !w->jobs_->submit(task)) (void)task.function({}, raw);
    };
    jobs_in_flight_.fetch_add(1, std::memory_order_relaxed);
    if (load->generate) { start_job(load.release()); return; }
    load->stored = std::make_unique_for_overwrite<std::byte[]>(r.stored);
    IoRequest io{};
    io.offset = r.offset; io.destination = {load->stored.get(), r.stored}; io.deadline_ns = s.deadline_ns; io.tag = node; io.user = load.release();
    static constexpr auto start = start_job;
    io.complete = [](void* user, std::uint64_t, Sage2Result result) noexcept {
        auto* raw = static_cast<Load*>(user);
        if (result == SAGE2_OK) { start(raw); return; }
        World* world = raw->world;
        { const std::lock_guard lock{world->done_mutex_}; world->done_.emplace_back(raw); }
        world->jobs_in_flight_.fetch_sub(1, std::memory_order_release);
    };
    file_.submit(io);
}
bool World::commit(Load& load) {
    auto& s = state_[load.node];
    if (!load.ok) { // retry with growing pauses so damaged nodes cannot crowd out healthy ones
        ++failures_;
        s.failures = static_cast<std::uint8_t>(std::min(s.failures + 1, 200));
        s.retry_frame = frame_ + (8ull << std::min<std::uint32_t>(s.failures, 7u));
        if (s.phase == Phase::Loading) s.phase = Phase::Unloaded; else s.stale = true;
        return true;
    }
    if (load.ticket != s.ticket || (s.phase == Phase::Loading && s.last_wanted + settings_.eviction_grace_frames < frame_)) {
        if (s.phase == Phase::Loading) s.phase = Phase::Unloaded; // obsolete result: drop it
        retire(std::move(load.data));
        return true;
    }
    const std::uint32_t old_pages = s.phase == Phase::Resident ? s.pages : 0u, pages = load.data->page_count();
    if (pages_ - old_pages + pages > settings_.vram_page_budget) { ++stalls_; stalled_ = true; return false; }
    if (s.phase == Phase::Resident) { evict(load.node); s.phase = Phase::Loading; }
    const bool staged = static_cast<bool>(load.data->staged);
    if (sink_ && !sink_->commit_node(load.node, *load.data)) { ++stalls_; refused_ = stalled_ = true; return false; }
    s.on_gpu = sink_ != nullptr;
    if (sink_) (staged ? pages_direct_ : pages_copied_) += pages;
    if (load.data->page_count()) { // nobody took them, and nothing on the CPU reads them again
        auto husk = std::make_unique<NodeData>();
        husk->pages.swap(load.data->pages); husk->staged = std::move(load.data->staged);
        retire(std::move(husk));
    }
    if (load.shape && physics_) { s.collider = physics_->add(load.shape, nodes_[load.node].origin); if (s.collider) ++colliders_; }
    if (load.prop_shape && physics_) { s.prop_collider = physics_->add(load.prop_shape, nodes_[load.node].origin); if (s.prop_collider) ++colliders_; }
    s.failures = 0;
    s.data = std::move(load.data);
    s.pages = pages;
    s.phase = Phase::Resident;
    s.overridden = load.generate;
    pages_ += pages; peak_pages_ = std::max(peak_pages_, pages_);
    prop_count_ += static_cast<std::uint32_t>(s.data->props.size()); foliage_count_ += static_cast<std::uint32_t>(s.data->foliage.size());
    ++resident_; ++streamed_; generated_ += load.generate;
    return true;
}
// A node holds up to megabytes; unmapping them on the main thread costs more than the commit did.
void World::retire(std::unique_ptr<NodeData> data) {
    if (!data || !jobs_ || jobs_->worker_count() == 0) return;
    struct Retired { World* world; std::unique_ptr<NodeData> data; };
    auto* retired = new Retired{this, std::move(data)};
    core::TaskDesc task{};
    task.priority = core::TaskPriority::Low; task.flags = core::kTaskDetached; task.name = "world.retire"; task.user_data = retired;
    task.function = [](const core::TaskContext&, void* user) noexcept -> Sage2Result {
        World* world = static_cast<Retired*>(user)->world;
        delete static_cast<Retired*>(user);
        world->jobs_in_flight_.fetch_sub(1, std::memory_order_release);
        return SAGE2_OK;
    };
    jobs_in_flight_.fetch_add(1, std::memory_order_relaxed);
    if (!jobs_->submit(task)) (void)task.function({}, retired);
}
void World::evict(std::uint32_t node) {
    auto& s = state_[node];
    if (s.phase != Phase::Resident) return;
    if (sink_ && s.on_gpu) sink_->release_node(node);
    s.on_gpu = false;
    if (s.collider && physics_) { physics_->remove(s.collider); --colliders_; }
    if (s.prop_collider && physics_) { physics_->remove(s.prop_collider); --colliders_; }
    s.collider = s.prop_collider = 0;
    pages_ -= s.pages;
    prop_count_ -= static_cast<std::uint32_t>(s.data->props.size()); foliage_count_ -= static_cast<std::uint32_t>(s.data->foliage.size());
    retire(std::move(s.data));
    s.phase = Phase::Unloaded;
    s.drawn = false;
    --resident_; ++evicted_;
    ++draw_revision_;
}

void World::set_sink(NodeSink* sink) {
    if (sink == sink_) return;
    sink_ = sink; // the old owner is already gone or going; it frees its own memory
    if (arena_) { // finished loads keep their pages, but not in memory that is about to go
        while (jobs_in_flight_.load(std::memory_order_acquire) != 0) std::this_thread::yield();
        { const std::lock_guard lock{done_mutex_}; for (auto& l : done_) if (l->data) l->data->unstage(); }
        for (auto& l : ready_) if (l->data) l->data->unstage();
    }
    arena_ = sink ? sink->arena() : nullptr;
    for (auto& s : state_) { s.on_gpu = false; if (sink && s.phase == Phase::Resident) { s.stale = true; s.retry_frame = 0; } }
    for (auto& t : surface_want_) t.x = t.z = INT32_MIN; // tiles were delivered to the old owner
    { const std::lock_guard lock{done_mutex_}; surface_done_.clear(); }
    ++draw_revision_;
}

void World::set_foci(std::span<const Sage2WorldPosition> foci) {
    const std::uint64_t now = steady_ns();
    const double seconds = static_cast<double>(now - foci_set_ns_) * 1e-9;
    std::vector<WorldPos> next, velocity;
    for (std::size_t i = 0; i < foci.size(); ++i) {
        const WorldPos p{foci[i].x, foci[i].y, foci[i].z};
        next.push_back(p);
        // A focus that kept its slot has a velocity; teleports and new slots do not.
        const bool moved = i < foci_.size() && seconds > 1e-3 && seconds < 1.0 && length(p - foci_[i]) < 400.0 * seconds;
        velocity.push_back(moved ? (p - foci_[i]) * (1.0 / seconds) : WorldPos{});
    }
    foci_set_ns_ = now;
    foci_ = std::move(next); focus_velocity_ = std::move(velocity);
}

void World::update(WorldPos camera, float dt) {
    // Close the previous frame's account first: it includes renderer-side copies.
    if (frame_ > 0) {
        main_last_ = static_cast<float>(frame_ns_) * 1e-6f;
        main_max_ = std::max(main_max_, main_last_);
        if (main_ms_.size() < 8192u) main_ms_.push_back(main_last_);
        else { main_ms_[main_head_] = main_last_; main_head_ = (main_head_ + 1u) % main_ms_.size(); }
    }
    const std::uint64_t begin = steady_ns();
    ++frame_;
    const double inv = dt > 1e-4f ? 1.0 / dt : 0.0;
    const WorldPos step = camera - camera_;
    camera_velocity_ = has_camera_ && length(step) < 400.0 ? camera_velocity_ * 0.8 + step * (0.2 * inv) : WorldPos{};
    camera_ = camera;
    if (!has_camera_) { origin_ = {1e12, 0, 0}; }
    if (rebase_origin(origin_, camera)) { ++rebases_; ++draw_revision_; }
    const auto biome = generator_.biome_weights(camera.x, camera.z);
    const float blend = has_camera_ ? 1.0f - std::exp(-dt * 0.8f) : 1.0f;
    for (std::uint32_t b = 0; b < kBiomes; ++b) camera_biome_[b] += (biome[b] - camera_biome_[b]) * blend;
    has_camera_ = true;

    // 1. Desired set: union over the camera and every extra focus.
    wanted_.clear();
    for (auto root : roots_) want(root, camera, camera_velocity_, 1u);
    for (std::size_t f = 0; f < foci_.size(); ++f)
        for (auto root : roots_) want(root, foci_[f], focus_velocity_[f], 2u << f);

    // 2. Commit finished loads inside the time budget, most urgent first.
    {
        const std::lock_guard lock{done_mutex_};
        for (auto& l : done_) ready_.push_back(std::move(l));
        done_.clear();
    }
    if (!ready_.empty()) {
        std::sort(ready_.begin(), ready_.end(), [&](const auto& a, const auto& b) { return state_[a->node].deadline_ns < state_[b->node].deadline_ns; });
        const auto budget = static_cast<std::uint64_t>(settings_.commit_budget_ms * 1e6f);
        std::uint32_t pages = 0;
        std::size_t scanned = 0;
        bool committed = false; // a slow machine still gets one per frame, or it would never stream at all
        while (scanned < ready_.size()) {
            if ((committed && steady_ns() - begin > budget) || pages >= 24u) break;
            auto& load = ready_[scanned];
            const std::uint32_t count = load->data ? load->data->page_count() : 0u;
            if (!commit(*load)) { if (++scanned >= 4u) break; continue; } // no room: keep it, evict below, let smaller ones pass
            committed = true;
            pages += count;
            --loads_in_flight_;
            ready_.erase(ready_.begin() + static_cast<std::ptrdiff_t>(scanned));
        }
    }

    // Over budget: ask for less detail everywhere rather than leaving a hole.
    stalled_ = stalled_ || pages_ > settings_.vram_page_budget; // the budget itself may have been lowered
    // A fit that overflowed is not tried again until the foci move on or the settings change.
    WorldPos mean = camera;
    for (const auto& f : foci_) mean = mean + f;
    if (length(mean - fit_from_) > 96.0) { fit_from_ = mean; fit_ceiling_ = 1.0; }
    if (stalled_ && frame_ % 8u == 0) {
        fit_ = fit_ * 0.95 < 0.04 ? 0.0 : fit_ * 0.95; // 0 keeps only the root cover, which every budget can hold
        fit_ceiling_ = fit_;
        stalled_ = false;
    } else if (!stalled_ && fit_ < fit_ceiling_ && frame_ % 64u == 0 && pages_ < settings_.vram_page_budget * 4u / 5u && (!sink_ || sink_->usage() < 0.85f))
        fit_ = std::min(std::max(fit_ * 1.03, 0.04), fit_ceiling_);

    // 3. Evict what no focus wants; under pressure skip the grace period.
    // A sink that refused a commit is full of something other than pages (foliage, props).
    const bool pressure = refused_ || pages_ + 32u > settings_.vram_page_budget;
    refused_ = false;
    std::uint32_t evictions = 0;
    for (std::uint32_t i = 0; i < state_.size() && evictions < 6u; ++i) {
        auto& s = state_[i];
        if (s.phase != Phase::Resident || s.last_wanted == frame_) continue;
        if (pressure || s.last_wanted + settings_.eviction_grace_frames < frame_) { evict(i); ++evictions; }
    }

    // Queued reads follow the focus: a turn of the camera re-orders them.
    if ((frame_ & 7u) == 0) for (auto n : wanted_) if (state_[n].phase == Phase::Loading) (void)file_.set_deadline(n, state_[n].deadline_ns);

    // 4. Issue new reads, earliest deadline first.
    if (loads_in_flight_ < settings_.max_inflight_nodes) {
        std::erase_if(wanted_, [&](std::uint32_t n) { const auto& s = state_[n]; return s.retry_frame > frame_ || !(s.phase == Phase::Unloaded || (s.phase == Phase::Resident && s.stale)); });
        const std::size_t count = std::min<std::size_t>(wanted_.size(), std::min(settings_.max_inflight_nodes - loads_in_flight_, 8u));
        std::partial_sort(wanted_.begin(), wanted_.begin() + static_cast<std::ptrdiff_t>(count), wanted_.end(),
                          [&](std::uint32_t a, std::uint32_t b) { return state_[a].deadline_ns < state_[b].deadline_ns; });
        for (std::size_t i = 0; i < count; ++i) request(wanted_[i]);
    }

    // 5. Camera draw cut: finest complete cover, parents standing in for missing children.
    for (const auto& d : draw_) state_[d.node].drawn = false;
    draw_.clear();
    drew_fallback_ = false;
    std::uint64_t hash = 14695981039346656037ULL;
    for (auto root : roots_) draw(root, camera, hash);
    if (hash != draw_hash_) { draw_hash_ = hash; ++draw_revision_; }
    fallback_frames_ += drew_fallback_;

    update_surface(camera);
    frame_ns_ = steady_ns() - begin;
}

// ---- Surface clipmap -------------------------------------------------------------
static std::int32_t surface_middle(double at, double tile) noexcept { return static_cast<std::int32_t>(std::floor(at / tile + 0.5)); }
void World::update_surface(WorldPos camera) {
    if (!sink_) return; // only a renderer consumes tiles; set_sink() restarts the clipmap
    surface_centre_ = camera;
    std::uint32_t issued = 0;
    for (std::uint32_t level = 0; level < kSurfaceLevels && issued < 4u; ++level) {
        const double tile = kSurfaceTexel[level] * kSurfaceTileTexels;
        const auto cx = surface_middle(camera.x, tile), cz = surface_middle(camera.z, tile);
        constexpr std::int32_t half = kSurfaceTiles / 2;
        for (std::int32_t dz = -half; dz < half && issued < 4u; ++dz) for (std::int32_t dx = -half; dx < half && issued < 4u; ++dx) {
            const std::int32_t x = cx + dx, z = cz + dz;
            auto& slot = surface_want_[level * kSurfaceTiles * kSurfaceTiles + static_cast<std::uint32_t>(z & 7) * kSurfaceTiles + static_cast<std::uint32_t>(x & 7)];
            if (slot.x == x && slot.z == z) continue;
            {
                const std::lock_guard lock{done_mutex_};
                if (surface_in_flight_ >= 12u) return;
                ++surface_in_flight_;
            }
            slot.x = x; slot.z = z; slot.level = level; slot.serial = surface_serial_ + 1u;
            auto local = std::make_shared<OverrideSet>();
            for (const auto& o : *overrides_) {
                const double dx = std::max({x * tile - o.desc.center.x, 0.0, o.desc.center.x - (x + 1) * tile}), dz = std::max({z * tile - o.desc.center.z, 0.0, o.desc.center.z - (z + 1) * tile});
                if (dx * dx + dz * dz < double{o.desc.radius_m} * o.desc.radius_m) local->push_back(o);
            }
            auto* job = new SurfaceJob{this, {level, x, z, ++surface_serial_, {}}, surface_revision_, std::move(local)};
            jobs_in_flight_.fetch_add(1, std::memory_order_relaxed);
            core::TaskDesc task{};
            task.priority = core::TaskPriority::Low; task.flags = core::kTaskDetached; task.name = "world.surface"; task.user_data = job;
            task.function = [](const core::TaskContext&, void* user) noexcept -> Sage2Result {
                std::unique_ptr<SurfaceJob> j{static_cast<SurfaceJob*>(user)};
                const double texel = kSurfaceTexel[j->tile.level];
                j->tile.texels.resize(kSurfaceTileTexels * kSurfaceTileTexels);
                std::array<double, kSurfaceTileTexels> xs, zs;
                std::array<SurfacePoint, kSurfaceTileTexels> row;
                for (std::uint32_t a = 0; a < kSurfaceTileTexels; ++a) xs[a] = (j->tile.x * 64.0 + a) * texel;
                for (std::uint32_t b = 0; b < kSurfaceTileTexels; ++b) {
                    zs.fill((j->tile.z * 64.0 + b) * texel);
                    j->world->generator_.sample_batch(xs, zs, *j->overrides, row);
                    for (std::uint32_t a = 0; a < kSurfaceTileTexels; ++a)
                        j->tile.texels[b * kSurfaceTileTexels + a] = {static_cast<float>(row[a].height), {pack4(row[a].splat, 0), pack4(row[a].splat, 4), pack4(row[a].splat, 8)}};
                }
                World* w = j->world;
                {
                    const std::lock_guard lock{w->done_mutex_};
                    --w->surface_in_flight_;
                    if (j->revision == w->surface_revision_) {
                        // One waiting tile per clipmap slot, the newest: an unread queue stays bounded.
                        const auto same = [&](const SurfaceTile& t) { return t.level == j->tile.level && ((t.x ^ j->tile.x) & 7) == 0 && ((t.z ^ j->tile.z) & 7) == 0; };
                        const auto old = std::find_if(w->surface_done_.begin(), w->surface_done_.end(), same);
                        if (old == w->surface_done_.end()) w->surface_done_.push_back(std::move(j->tile));
                        else if (old->serial < j->tile.serial) *old = std::move(j->tile);
                    }
                }
                w->jobs_in_flight_.fetch_sub(1, std::memory_order_release);
                return SAGE2_OK;
            };
            ++issued;
            if (!jobs_ || jobs_->worker_count() == 0 || !jobs_->submit(task)) (void)task.function({}, job);
        }
    }
}
std::vector<SurfaceTile> World::take_surface_tiles(std::uint32_t max) {
    std::vector<SurfaceTile> out;
    const std::lock_guard lock{done_mutex_};
    std::size_t read = 0;
    for (; read < surface_done_.size() && out.size() < max; ++read) {
        auto& t = surface_done_[read];
        // The camera may have moved on (teleport) while this tile was being sampled.
        const auto& want = surface_want_[t.level * kSurfaceTiles * kSurfaceTiles + static_cast<std::uint32_t>(t.z & 7) * kSurfaceTiles + static_cast<std::uint32_t>(t.x & 7)];
        if (want.serial != t.serial) continue;
        // Or its place is not even asked for anew yet, because the workers are busy.
        const double tile = kSurfaceTexel[t.level] * kSurfaceTileTexels;
        const auto inside = [](std::int32_t at, std::int32_t middle) { return at >= middle - static_cast<std::int32_t>(kSurfaceTiles / 2) && at < middle + static_cast<std::int32_t>(kSurfaceTiles / 2); };
        if (inside(t.x, surface_middle(surface_centre_.x, tile)) && inside(t.z, surface_middle(surface_centre_.z, tile))) out.push_back(std::move(t));
    }
    surface_done_.erase(surface_done_.begin(), surface_done_.begin() + static_cast<std::ptrdiff_t>(read));
    surface_uploaded_ += static_cast<std::uint32_t>(out.size());
    return out;
}

// ---- Overrides --------------------------------------------------------------------
bool World::touches(const NodeDesc& n, const Sage2WorldOverride& o) noexcept {
    if (n.key.kind != NodeKind::Terrain) return false; // islands are sculpted volumes, not heightfield
    const double pad = Generator::outlook(n);
    const double dx = std::max({n.origin.x - pad - o.center.x, 0.0, o.center.x - n.origin.x - level_size(n.key.level) - pad});
    const double dz = std::max({n.origin.z - pad - o.center.z, 0.0, o.center.z - n.origin.z - level_size(n.key.level) - pad});
    return dx * dx + dz * dz < double{o.radius_m} * o.radius_m;
}
void World::invalidate(const Sage2WorldOverride& region) {
    for (std::uint32_t i = 0; i < nodes_.size(); ++i) {
        if (!touches(nodes_[i], region)) continue;
        auto& s = state_[i];
        ++s.ticket; // results already in flight were made from the old override set
        if (s.phase == Phase::Resident) s.stale = true;
        s.retry_frame = 0;
        // Streaming, drawing and culling measure distance to the edited ground, not the cooked one.
        auto [lo, hi] = base_height_[i];
        for (const auto& o : *overrides_) {
            if (o.desc.kind > SAGE2_WORLD_OVERRIDE_FLATTEN || !touches(nodes_[i], o.desc)) continue;
            const double v = o.desc.strength;
            if (o.desc.kind == SAGE2_WORLD_OVERRIDE_RAISE) (v > 0 ? hi : lo) += v;
            else { lo = std::min(lo, v - 8.0); hi = std::max(hi, v + 8.0); }
        }
        nodes_[i].bounds.min.y = lo; nodes_[i].bounds.max.y = hi;
    }
    ++draw_revision_;
    const std::lock_guard lock{done_mutex_};
    ++surface_revision_;
    surface_done_.clear();
    for (auto& t : surface_want_) t.x = t.z = INT32_MIN;
}
std::uint64_t World::add_override(const Sage2WorldOverride& o) {
    if (overrides_->size() >= SAGE2_WORLD_MAX_OVERRIDES) return 0;
    auto next = std::make_shared<OverrideSet>(*overrides_);
    next->push_back({next_override_, o});
    overrides_ = std::move(next);
    invalidate(o);
    return next_override_++;
}
bool World::remove_override(std::uint64_t id) {
    auto next = std::make_shared<OverrideSet>(*overrides_);
    const auto it = std::find_if(next->begin(), next->end(), [&](const Override& o) { return o.id == id; });
    if (it == next->end()) return false;
    const auto region = it->desc;
    next->erase(it);
    overrides_ = std::move(next);
    invalidate(region);
    return true;
}

// True when streamed ground would hold a body at p: the collision cell below it, and the
// cells of any island around it, are resident. Outside the world there is nothing to wait for.
bool World::ground_ready(WorldPos p) const noexcept {
    if (!physics_ || !finite(p) || !inside_world(p.x, p.z)) return true;
    for (const auto root : volume_roots_) {
        const auto& r = nodes_[root];
        if (r.bounds.distance(p) > 12.0) continue;
        for (std::uint32_t c = 0; c < r.child_count; ++c)
            if (nodes_[r.first_child + c].bounds.distance(p) < 12.0 && !state_[r.first_child + c].collider) return false;
    }
    const auto cell = ground_cells_[ground_cell(p.x, p.z)];
    if (cell != UINT32_MAX) return state_[cell].collider != 0;
    // Far from the route no ground is ever fine enough to stand on. At sea the water carries bodies there; what sinks stops short of the bed.
    return !shore_.empty() && p.y > kSeaLevel + double{shore_.ground(p.x, p.z)} + 2.0 && shore_.ground(p.x, p.z) < -3.0f;
}

// ---- Queries ------------------------------------------------------------------------
Sage2WorldSurfaceSample World::sample_surface(WorldPos p) const {
    Sage2WorldSurfaceSample out{};
    const auto s = generator_.sample(p.x, p.z, *overrides_);
    out.height = s.height;
    out.standing_height = generator_.standing_height(p.x, p.z, p.y, *overrides_);
    for (std::uint32_t b = 0; b < kBiomes; ++b) { out.biome_weights[b] = s.biome[b]; if (s.biome[b] > s.biome[out.dominant_biome]) out.dominant_biome = b; }
    const double gx = generator_.height(p.x + 1, p.z, *overrides_) - generator_.height(p.x - 1, p.z, *overrides_);
    const double gz = generator_.height(p.x, p.z + 1, *overrides_) - generator_.height(p.x, p.z - 1, *overrides_);
    out.slope_deg = static_cast<float>(std::atan(std::hypot(gx, gz) * 0.5) * 57.29577951308232);
    out.snow = s.splat[kSnow];
    out.road_distance_m = s.road_distance;
    return out;
}
void World::set_grade(std::uint32_t biome, const render::ColorLut* cube) {
    grades_[biome] = cube ? std::make_unique<const render::ColorLut>(*cube) : nullptr;
    ++grade_revision_;
}
std::vector<std::uint64_t> World::grade_texels() const {
    std::vector<std::uint64_t> out;
    out.reserve(std::size_t{kBiomes} * render::ColorLut::kSize * render::ColorLut::kSize * render::ColorLut::kSize);
    for (std::uint32_t b = 0; b < kBiomes; ++b) if (grades_[b]) render::append_lut(out, *grades_[b]); else append_grade(out, generator_.biomes(), b);
    return out;
}
bool World::raycast_ground(WorldPos from, math::Vec3 direction, float max_distance, GroundHit& out) const {
    const WorldPos d{double{direction.x}, double{direction.y}, double{direction.z}};
    const auto clearance = [&](double t) { const auto p = from + d * t; return p.y - generator_.height(p.x, p.z, *overrides_); };
    // Steps follow the clearance below the ray, so a ridge thinner than a step can only be
    // missed where the ray passes well above the ground around it.
    double near = 0.0, far = 0.0;
    for (int i = 0; i < 512; ++i) {
        const double c = clearance(far);
        if (c <= 0.0) {
            if (far == 0.0) return false; // starts below ground
            for (int k = 0; k < 24; ++k) { const double mid = (near + far) * 0.5; (clearance(mid) > 0.0 ? near : far) = mid; }
            const auto p = from + d * far;
            const auto h = [&](double x, double z) { return generator_.height(x, z, *overrides_); };
            out.position = {p.x, h(p.x, p.z), p.z};
            out.normal = math::normalize({static_cast<float>(h(p.x - 0.5, p.z) - h(p.x + 0.5, p.z)), 1.0f, static_cast<float>(h(p.x, p.z - 0.5) - h(p.x, p.z + 0.5))});
            out.distance = static_cast<float>(far);
            return true;
        }
        if (far >= double{max_distance}) return false;
        near = far;
        far = std::min(far + std::max(0.25 + far * 0.002, c * 0.5), double{max_distance});
    }
    return false;
}
Sage2WorldStats World::stats() const {
    Sage2WorldStats o{};
    const auto io = file_.stats();
    o.bytes_read = io.bytes; o.nodes_streamed_in = streamed_; o.nodes_evicted = evicted_; o.nodes_generated = generated_;
    o.budget_stalls = stalls_; o.decode_failures = failures_; o.io_deadline_missed = io.deadline_missed; o.coarse_fallback_frames = fallback_frames_;
    o.total_nodes = node_count(); o.resident_nodes = resident_; o.inflight_nodes = loads_in_flight_;
    o.drawn_nodes = static_cast<std::uint32_t>(draw_.size());
    o.resident_pages = pages_; o.peak_resident_pages = peak_pages_; o.page_budget = settings_.vram_page_budget;
    o.prop_instances = prop_count_; o.foliage_instances = foliage_count_;
    o.foliage_meshes_drawn = meshes_drawn_; o.impostors_drawn = impostors_drawn_; o.grass_drawn = grass_drawn_;
    o.colliders = colliders_; o.foci = static_cast<std::uint32_t>(foci_.size()) + 1u;
    o.origin_rebases = rebases_; o.surface_tiles_uploaded = surface_uploaded_;
    if (!main_ms_.empty()) {
        auto v = main_ms_;
        std::sort(v.begin(), v.end());
        const auto at = [&](double q) { return v[std::min(v.size() - 1, static_cast<std::size_t>(q * static_cast<double>(v.size())))]; };
        o.main_ms_p50 = at(0.50); o.main_ms_p95 = at(0.95); o.main_ms_p99 = at(0.99);
    }
    o.pages_decoded_in_place = pages_direct_; o.pages_copied = pages_copied_;
    o.ground_pages_composed = ground_composed_; o.ground_pages_resident = ground_resident_; o.ground_pages_waiting = ground_waiting_;
    o.main_ms_last = main_last_; o.main_ms_max = main_max_;
    o.io_p50_ms = io.p50_ms; o.io_p95_ms = io.p95_ms; o.io_max_ms = io.max_ms;
    return o;
}
void World::nodes_snapshot(std::vector<Sage2WorldNodeInfo>& out) const {
    out.clear();
    for (std::uint32_t i = 0; i < nodes_.size(); ++i) {
        const auto& n = nodes_[i];
        const auto& s = state_[i];
        Sage2WorldNodeInfo info{};
        info.bounds_min = {n.bounds.min.x, n.bounds.min.y, n.bounds.min.z};
        info.bounds_max = {n.bounds.max.x, n.bounds.max.y, n.bounds.max.z};
        info.level = n.key.level; info.kind = static_cast<std::uint32_t>(n.key.kind);
        info.state = s.phase == Phase::Unloaded ? 0u : s.phase == Phase::Loading ? 1u : s.drawn ? 3u : 2u;
        info.pages = s.data ? s.data->page_count() : 0u;
        info.foci_mask = s.last_wanted == frame_ ? s.foci : 0u;
        info.has_collider = s.collider != 0;
        out.push_back(info);
    }
}
} // namespace sage2::world
