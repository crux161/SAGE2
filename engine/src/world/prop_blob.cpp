// SPDX-License-Identifier: Apache-2.0
#include "prop_blob.hpp"
#include "../geom/spline.hpp"
#include "sage2_world_props.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace sage2::world {
namespace {
using math::Vec3;
static_assert(std::endian::native == std::endian::little, ".s2p is read in place");

constexpr std::uint32_t kMagic = 0x52503253u; // "S2PR"
constexpr std::uint32_t kVersion = 1;
struct Header { std::uint32_t magic, version, bytes, meshes; std::uint64_t hash; std::uint32_t zero[2]; };
struct Record {
    char name[16];
    float lo[3], hi[3];
    std::uint32_t vertex_offset, vertex_count, index_offset, index_count, zero[2];
};
struct Vertex { std::uint16_t p[3]; std::int16_t oct[2]; std::uint8_t material, grain; };
static_assert(sizeof(Header) == kPropBlobHeaderBytes && offsetof(Header, hash) == kPropBlobHashOffset);
static_assert(sizeof(Record) == kPropBlobRecordBytes && sizeof(Vertex) == 12);

template<class T> T read(std::span<const std::byte> blob, std::size_t at) noexcept {
    T out;
    std::memcpy(&out, blob.data() + at, sizeof out);
    return out;
}
bool array_fits(std::size_t blob, std::size_t first, std::uint32_t offset, std::uint32_t count, std::size_t stride) noexcept {
    return offset % 4 == 0 && offset >= first && offset <= blob && count <= (blob - offset) / stride;
}
} // namespace

std::uint64_t prop_blob_hash(std::span<const std::byte> body) noexcept {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (std::size_t i = 0; i + 4 <= body.size(); i += 4) h = (h ^ read<std::uint32_t>(body, i)) * 0x100000001b3ull;
    return h;
}

std::expected<std::vector<render::GpuTriangle>, PropBlobError> decode_prop(std::span<const std::byte> blob, std::string_view name) {
    if (blob.size() < sizeof(Header) || blob.size() % 4) return std::unexpected(PropBlobError::Header);
    const auto h = read<Header>(blob, 0);
    if (h.magic != kMagic || h.version != kVersion || h.bytes != blob.size() || !h.meshes || h.zero[0] || h.zero[1] ||
        h.meshes > (blob.size() - sizeof(Header)) / sizeof(Record)) return std::unexpected(PropBlobError::Header);
    if (prop_blob_hash(blob.subspan(sizeof(Header))) != h.hash) return std::unexpected(PropBlobError::Checksum);

    const std::size_t payload = sizeof(Header) + std::size_t{h.meshes} * sizeof(Record);
    for (std::uint32_t m = 0; m < h.meshes; ++m) {
        const auto r = read<Record>(blob, sizeof(Header) + std::size_t{m} * sizeof(Record));
        const std::string_view label{r.name, static_cast<std::size_t>(std::find(r.name, r.name + sizeof r.name, '\0') - r.name)};
        if (label != name) continue;
        bool sane = r.vertex_count >= 4 && r.vertex_count <= 65535 && r.index_count >= 12 && r.index_count % 3 == 0 && !r.zero[0] && !r.zero[1] &&
                    array_fits(blob.size(), payload, r.vertex_offset, r.vertex_count, sizeof(Vertex)) &&
                    array_fits(blob.size(), payload, r.index_offset, r.index_count, sizeof(std::uint16_t));
        for (int k = 0; k < 3; ++k) sane = sane && std::isfinite(r.lo[k]) && std::isfinite(r.hi[k]) && r.lo[k] < r.hi[k] && r.hi[k] - r.lo[k] < 1000.0f;
        if (!sane) return std::unexpected(PropBlobError::Record);

        struct Point { Vec3 p, n; float material{}, grain{}; };
        std::vector<Point> points(r.vertex_count);
        for (std::uint32_t i = 0; i < r.vertex_count; ++i) {
            const auto v = read<Vertex>(blob, r.vertex_offset + std::size_t{i} * sizeof(Vertex));
            if (v.material >= kPropMaterials || v.grain > 2) return std::unexpected(PropBlobError::Vertex);
            const auto at = [&](int k) { return std::lerp(r.lo[k], r.hi[k], static_cast<float>(v.p[k]) / 65535.0f); };
            const float x = std::max(static_cast<float>(v.oct[0]) / 32767.0f, -1.0f), y = std::max(static_cast<float>(v.oct[1]) / 32767.0f, -1.0f);
            const float z = 1.0f - std::abs(x) - std::abs(y), fold = std::max(-z, 0.0f);
            points[i] = {{at(0), at(1), at(2)}, math::normalize(Vec3{x - std::copysign(fold, x), y - std::copysign(fold, y), z}),
                         static_cast<float>(v.material), static_cast<float>(v.grain)};
        }
        std::vector<render::GpuTriangle> tris;
        tris.reserve(r.index_count / 3);
        for (std::uint32_t i = 0; i < r.index_count; i += 3) {
            const auto t = read<std::array<std::uint16_t, 3>>(blob, r.index_offset + std::size_t{i} * sizeof(std::uint16_t));
            if (std::max({t[0], t[1], t[2]}) >= r.vertex_count || t[0] == t[1] || t[1] == t[2] || t[2] == t[0]) return std::unexpected(PropBlobError::Index);
            const Point &a = points[t[0]], &b = points[t[1]], &c = points[t[2]];
            tris.push_back(geom::make_gpu_tri(a.p, b.p, c.p, a.n, b.n, c.n, a.material, a.grain, b.material, b.grain, c.material, c.grain));
        }
        return tris;
    }
    return std::unexpected(PropBlobError::NotFound);
}

std::span<const std::byte> embedded_props() noexcept { return std::as_bytes(std::span{world_props_s2p}); }
} // namespace sage2::world
