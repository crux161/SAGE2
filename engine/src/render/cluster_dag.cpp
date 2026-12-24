// SPDX-License-Identifier: Apache-2.0
// M6 Cluster-DAG Meshlet Partitioner, QEM Simplifier, 64 KiB Page Cooker & Architectural Builders.
#include "cluster_dag.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <queue>
#include <unordered_map>

namespace sage2::render {
namespace {

constexpr float kPi = 3.14159265358979323846f;

std::uint32_t fnv1a_32(const void* data, std::size_t bytes) noexcept {
    const auto* p = static_cast<const std::uint8_t*>(data);
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

std::uint64_t fnv1a_64(std::uint64_t h, const void* data, std::size_t bytes) noexcept {
    const auto* p = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

struct IndexedMesh {
    std::vector<ClusterVertex> vertices;
    std::vector<std::uint32_t> indices; // 3 * tri_count
};

struct WeldKey {
    std::int32_t x, y, z, nx, ny, nz, u, v;
    bool operator==(const WeldKey&) const noexcept = default;
};

struct WeldKeyHash {
    std::size_t operator()(const WeldKey& k) const noexcept {
        std::uint64_t h = 14695981039346656037ULL;
        const std::int32_t arr[6] = {k.x, k.y, k.z, k.nx, k.ny, k.nz};
        const std::uint64_t base = fnv1a_64(h, arr, sizeof(arr));
        const std::int32_t uv[2] = {k.u, k.v};
        return static_cast<std::size_t>(fnv1a_64(base, uv, sizeof(uv)));
    }
};

IndexedMesh weld_triangles(std::span<const GpuTriangle> tris, float eps, bool keep_uv) {
    IndexedMesh out;
    if (tris.empty()) return out;
    const float inv = (eps > 1e-8f) ? (1.0f / eps) : 1e5f;
    out.vertices.reserve(tris.size());
    out.indices.reserve(tris.size() * 3u);
    std::unordered_map<WeldKey, std::uint32_t, WeldKeyHash> map;
    map.reserve(tris.size() * 2u);

    auto add_vert = [&](const float p[4], const float n[4]) -> std::uint32_t {
        const WeldKey key{
            static_cast<std::int32_t>(std::llround(p[0] * inv)),
            static_cast<std::int32_t>(std::llround(p[1] * inv)),
            static_cast<std::int32_t>(std::llround(p[2] * inv)),
            static_cast<std::int32_t>(std::llround(n[0] * 32.0f)),
            static_cast<std::int32_t>(std::llround(n[1] * 32.0f)),
            static_cast<std::int32_t>(std::llround(n[2] * 32.0f)),
            keep_uv ? static_cast<std::int32_t>(std::llround(p[3] * 32.0f)) : 0, keep_uv ? static_cast<std::int32_t>(std::llround(n[3] * 32.0f)) : 0,
        };
        auto [it, inserted] = map.emplace(key, static_cast<std::uint32_t>(out.vertices.size()));
        if (inserted) {
            math::Vec3 nn = math::normalize({n[0], n[1], n[2]});
            if (math::length(nn) < 1e-4f) nn = {0.0f, 1.0f, 0.0f};
            out.vertices.push_back({p[0], p[1], p[2], p[3], nn.x, nn.y, nn.z, n[3]});
        }
        return it->second;
    };

    for (const auto& t : tris) {
        const std::uint32_t i0 = add_vert(t.v0, t.n0);
        const std::uint32_t i1 = add_vert(t.v1, t.n1);
        const std::uint32_t i2 = add_vert(t.v2, t.n2);
        if (i0 == i1 || i1 == i2 || i2 == i0) continue;
        out.indices.push_back(i0);
        out.indices.push_back(i1);
        out.indices.push_back(i2);
    }
    return out;
}

struct RawMeshlet {
    std::vector<ClusterVertex> vertices;
    std::vector<std::array<std::uint8_t, 3>> triangles;
    math::Vec3 center{};
    float radius{0.0f};
    math::Vec3 cone_axis{0.0f, 1.0f, 0.0f};
    float cone_cutoff{1.0f};
    std::uint32_t lod_level{0};
    float cluster_error{0.0f};
    float parent_error{1e30f};
    math::Vec3 parent_center{};
    float parent_radius{0.0f};
    std::uint32_t group_id{0};
};

void compute_meshlet_bounds_and_cone(RawMeshlet& m) noexcept {
    if (m.vertices.empty() || m.triangles.empty()) return;
    math::Vec3 bmin{1e30f, 1e30f, 1e30f}, bmax{-1e30f, -1e30f, -1e30f};
    for (const auto& v : m.vertices) {
        bmin.x = std::min(bmin.x, v.px); bmin.y = std::min(bmin.y, v.py); bmin.z = std::min(bmin.z, v.pz);
        bmax.x = std::max(bmax.x, v.px); bmax.y = std::max(bmax.y, v.py); bmax.z = std::max(bmax.z, v.pz);
    }
    m.center = (bmin + bmax) * 0.5f;
    float r2 = 0.0f;
    for (const auto& v : m.vertices) {
        const math::Vec3 d = math::Vec3{v.px, v.py, v.pz} - m.center;
        r2 = std::max(r2, math::dot(d, d));
    }
    m.radius = std::max(std::sqrt(r2), 1e-4f);

    // Compute backface normal cone (Zeux / meshoptimizer formula).
    math::Vec3 nsum{};
    std::vector<math::Vec3> tnorms;
    tnorms.reserve(m.triangles.size());
    for (const auto& t : m.triangles) {
        const auto& a = m.vertices[t[0]];
        const auto& b = m.vertices[t[1]];
        const auto& c = m.vertices[t[2]];
        const math::Vec3 e1{b.px - a.px, b.py - a.py, b.pz - a.pz};
        const math::Vec3 e2{c.px - a.px, c.py - a.py, c.pz - a.pz};
        const math::Vec3 fn = math::cross(e1, e2);
        const float len = math::length(fn);
        if (len > 1e-10f) {
            const math::Vec3 un = fn * (1.0f / len);
            tnorms.push_back(un);
            nsum = nsum + un;
        }
    }
    const float nsum_len = math::length(nsum);
    if (nsum_len < 1e-5f || tnorms.empty()) {
        m.cone_axis = {0.0f, 1.0f, 0.0f};
        m.cone_cutoff = 1.0f; // Cannot backface cull
        return;
    }
    m.cone_axis = nsum * (1.0f / nsum_len);
    float min_dot = 1.0f;
    for (const auto& un : tnorms) {
        min_dot = std::min(min_dot, math::dot(un, m.cone_axis));
    }
    if (min_dot <= 0.1f) {
        // Cone spans >= ~84 deg half-angle; conservatively disable cone culling.
        m.cone_cutoff = 1.0f;
    } else {
        // Conservative cone cutoff: sin(half_angle) = sqrt(1 - min_dot^2).
        m.cone_cutoff = std::sqrt(std::max(0.0f, 1.0f - min_dot * min_dot));
    }
}

// Greedy adjacency-driven meshlet partitioner (<= 64 verts / <= 124 tris).
std::vector<RawMeshlet> build_meshlets(const IndexedMesh& mesh, std::uint32_t lod_level, float cluster_error) {
    std::vector<RawMeshlet> out;
    const std::uint32_t tri_count = static_cast<std::uint32_t>(mesh.indices.size() / 3u);
    const std::uint32_t vert_count = static_cast<std::uint32_t>(mesh.vertices.size());
    if (tri_count == 0u || vert_count == 0u) return out;

    // Build vertex -> incident triangles CSR adjacency.
    std::vector<std::uint32_t> v_count(vert_count, 0u);
    for (std::uint32_t idx : mesh.indices) ++v_count[idx];
    std::vector<std::uint32_t> v_off(vert_count + 1u, 0u);
    for (std::uint32_t v = 0; v < vert_count; ++v) v_off[v + 1u] = v_off[v] + v_count[v];
    std::vector<std::uint32_t> v_tris(mesh.indices.size(), 0u);
    std::vector<std::uint32_t> v_cur(vert_count, 0u);
    for (std::uint32_t t = 0; t < tri_count; ++t) {
        for (int k = 0; k < 3; ++k) {
            const std::uint32_t v = mesh.indices[t * 3u + k];
            v_tris[v_off[v] + v_cur[v]++] = t;
        }
    }

    // Precompute triangle centroids and sort seed order by Morton-like spatial key for coherence.
    std::vector<math::Vec3> centroids(tri_count);
    math::Vec3 bmin{1e30f, 1e30f, 1e30f}, bmax{-1e30f, -1e30f, -1e30f};
    for (std::uint32_t t = 0; t < tri_count; ++t) {
        const auto& a = mesh.vertices[mesh.indices[t * 3u + 0u]];
        const auto& b = mesh.vertices[mesh.indices[t * 3u + 1u]];
        const auto& c = mesh.vertices[mesh.indices[t * 3u + 2u]];
        centroids[t] = {(a.px + b.px + c.px) * (1.0f / 3.0f),
                        (a.py + b.py + c.py) * (1.0f / 3.0f),
                        (a.pz + b.pz + c.pz) * (1.0f / 3.0f)};
        bmin.x = std::min(bmin.x, centroids[t].x); bmin.y = std::min(bmin.y, centroids[t].y); bmin.z = std::min(bmin.z, centroids[t].z);
        bmax.x = std::max(bmax.x, centroids[t].x); bmax.y = std::max(bmax.y, centroids[t].y); bmax.z = std::max(bmax.z, centroids[t].z);
    }
    const math::Vec3 inv_ext{
        1.0f / std::max(bmax.x - bmin.x, 1e-4f),
        1.0f / std::max(bmax.y - bmin.y, 1e-4f),
        1.0f / std::max(bmax.z - bmin.z, 1e-4f),
    };
    auto part1by2 = [](std::uint32_t n) noexcept -> std::uint32_t {
        n &= 0x3FFu;
        n = (n ^ (n << 16)) & 0x030000FFu;
        n = (n ^ (n << 8)) & 0x0300F00Fu;
        n = (n ^ (n << 4)) & 0x030C30C3u;
        n = (n ^ (n << 2)) & 0x09249249u;
        return n;
    };
    std::vector<std::pair<std::uint32_t, std::uint32_t>> seed_order(tri_count);
    for (std::uint32_t t = 0; t < tri_count; ++t) {
        const auto mx = static_cast<std::uint32_t>(std::clamp((centroids[t].x - bmin.x) * inv_ext.x, 0.0f, 1.0f) * 1023.0f);
        const auto my = static_cast<std::uint32_t>(std::clamp((centroids[t].y - bmin.y) * inv_ext.y, 0.0f, 1.0f) * 1023.0f);
        const auto mz = static_cast<std::uint32_t>(std::clamp((centroids[t].z - bmin.z) * inv_ext.z, 0.0f, 1.0f) * 1023.0f);
        seed_order[t] = {part1by2(mx) | (part1by2(my) << 1) | (part1by2(mz) << 2), t};
    }
    std::sort(seed_order.begin(), seed_order.end());

    std::vector<std::uint8_t> emitted(tri_count, 0u);
    std::vector<std::int16_t> local_vmap(vert_count, -1);
    std::vector<std::uint32_t> used_verts;
    used_verts.reserve(kMeshletMaxVerts);
    std::vector<std::uint32_t> frontier;
    frontier.reserve(256);
    std::vector<std::uint32_t> frontier_stamp(tri_count, 0u);
    std::uint32_t cur_stamp = 1u;

    std::uint32_t seed_cursor = 0u;
    std::uint32_t remaining = tri_count;
    while (remaining > 0u) {
        while (seed_cursor < tri_count && emitted[seed_order[seed_cursor].second]) ++seed_cursor;
        if (seed_cursor >= tri_count) break;
        const std::uint32_t seed_tri = seed_order[seed_cursor].second;

        RawMeshlet m;
        m.lod_level = lod_level;
        m.cluster_error = cluster_error;
        m.vertices.reserve(kMeshletMaxVerts);
        m.triangles.reserve(kMeshletMaxTris);
        used_verts.clear();
        frontier.clear();
        ++cur_stamp;

        math::Vec3 avg_center = centroids[seed_tri];
        auto emit_tri = [&](std::uint32_t t) {
            emitted[t] = 1u;
            --remaining;
            std::array<std::uint8_t, 3> lt{};
            for (int k = 0; k < 3; ++k) {
                const std::uint32_t gv = mesh.indices[t * 3u + k];
                if (local_vmap[gv] < 0) {
                    local_vmap[gv] = static_cast<std::int16_t>(m.vertices.size());
                    m.vertices.push_back(mesh.vertices[gv]);
                    used_verts.push_back(gv);
                    for (std::uint32_t it = v_off[gv]; it < v_off[gv + 1u]; ++it) {
                        const std::uint32_t nt = v_tris[it];
                        if (!emitted[nt] && frontier_stamp[nt] != cur_stamp) {
                            frontier_stamp[nt] = cur_stamp;
                            frontier.push_back(nt);
                        }
                    }
                }
                lt[k] = static_cast<std::uint8_t>(local_vmap[gv]);
            }
            m.triangles.push_back(lt);
            const float inv_n = 1.0f / static_cast<float>(m.triangles.size());
            avg_center = avg_center * (1.0f - inv_n) + centroids[t] * inv_n;
        };

        emit_tri(seed_tri);

        while (m.triangles.size() < kMeshletMaxTris) {
            std::uint32_t best_pos = UINT32_MAX;
            float best_score = -1e30f;
            for (std::size_t fi = 0; fi < frontier.size(); ) {
                const std::uint32_t ct = frontier[fi];
                if (emitted[ct]) {
                    frontier[fi] = frontier.back();
                    frontier.pop_back();
                    continue;
                }
                std::uint32_t new_v = 0u;
                for (int k = 0; k < 3; ++k) {
                    if (local_vmap[mesh.indices[ct * 3u + k]] < 0) ++new_v;
                }
                if (m.vertices.size() + new_v <= kMeshletMaxVerts) {
                    const math::Vec3 d = centroids[ct] - avg_center;
                    const float dist2 = math::dot(d, d);
                    const float score = static_cast<float>(3u - new_v) * 4.0f - std::sqrt(dist2);
                    if (score > best_score) {
                        best_score = score;
                        best_pos = static_cast<std::uint32_t>(fi);
                    }
                }
                ++fi;
            }
            if (best_pos != UINT32_MAX) {
                const std::uint32_t chosen = frontier[best_pos];
                frontier[best_pos] = frontier.back();
                frontier.pop_back();
                emit_tri(chosen);
                continue;
            }
            // If disconnected sub-components (e.g., individual roof tiles or hard-edged architectural
            // panels) exhausted the adjacency frontier, pack spatially adjacent Morton-ordered triangles
            // up to the 64-vertex / 124-triangle limit to avoid fragmented 2-triangle micro-meshlets.
            if (m.vertices.size() + 3u > kMeshletMaxVerts) break;
            while (seed_cursor < tri_count && emitted[seed_order[seed_cursor].second]) ++seed_cursor;
            if (seed_cursor >= tri_count) break;
            emit_tri(seed_order[seed_cursor].second);
        }

        for (std::uint32_t gv : used_verts) local_vmap[gv] = -1;
        compute_meshlet_bounds_and_cone(m);
        out.push_back(std::move(m));
    }
    return out;
}

// Symmetric 4x4 Quadric Error Matrix (Garland & Heckbert 1997): 10 upper-triangular doubles.
struct Quadric {
    double a[10]{};
    void add_plane(double nx, double ny, double nz, double d, double weight = 1.0) noexcept {
        a[0] += nx * nx * weight; a[1] += nx * ny * weight; a[2] += nx * nz * weight; a[3] += nx * d * weight;
        a[4] += ny * ny * weight; a[5] += ny * nz * weight; a[6] += ny * d * weight;
        a[7] += nz * nz * weight; a[8] += nz * d * weight;
        a[9] += d * d * weight;
    }
    Quadric& operator+=(const Quadric& o) noexcept {
        for (int i = 0; i < 10; ++i) a[i] += o.a[i];
        return *this;
    }
    [[nodiscard]] double eval(double x, double y, double z) const noexcept {
        const double v = a[0]*x*x + 2.0*a[1]*x*y + 2.0*a[2]*x*z + 2.0*a[3]*x
                       + a[4]*y*y + 2.0*a[5]*y*z + 2.0*a[6]*y
                       + a[7]*z*z + 2.0*a[8]*z + a[9];
        return v > 0.0 ? v : 0.0;
    }
};

// Fast QEM edge-collapse simplifier targeting ~50% triangle reduction with boundary-edge preservation.
IndexedMesh simplify_qem(const IndexedMesh& in, float target_ratio, float& out_error) {
    out_error = 0.0f;
    const std::uint32_t vc = static_cast<std::uint32_t>(in.vertices.size());
    const std::uint32_t tc = static_cast<std::uint32_t>(in.indices.size() / 3u);
    if (tc <= 4u || vc <= 4u) return in;

    const std::uint32_t target_tris = std::max<std::uint32_t>(4u, static_cast<std::uint32_t>(static_cast<float>(tc) * target_ratio));
    std::vector<ClusterVertex> verts = in.vertices;
    std::vector<std::array<std::uint32_t, 3>> tris(tc);
    std::vector<std::uint8_t> tri_alive(tc, 1u);
    std::vector<Quadric> quadrics(vc);

    // Count undirected edge occurrences to detect open-mesh boundary edges (preserve silhouette!).
    std::unordered_map<std::uint64_t, std::uint32_t> edge_counts;
    edge_counts.reserve(tc * 3u);
    auto edge_key = [](std::uint32_t a, std::uint32_t b) noexcept -> std::uint64_t {
        if (a > b) std::swap(a, b);
        return (static_cast<std::uint64_t>(a) << 32) | static_cast<std::uint64_t>(b);
    };

    for (std::uint32_t t = 0; t < tc; ++t) {
        const std::uint32_t i0 = in.indices[t * 3u + 0u];
        const std::uint32_t i1 = in.indices[t * 3u + 1u];
        const std::uint32_t i2 = in.indices[t * 3u + 2u];
        tris[t] = {i0, i1, i2};
        ++edge_counts[edge_key(i0, i1)];
        ++edge_counts[edge_key(i1, i2)];
        ++edge_counts[edge_key(i2, i0)];

        const auto& a = verts[i0]; const auto& b = verts[i1]; const auto& c = verts[i2];
        const double e1x = b.px - a.px, e1y = b.py - a.py, e1z = b.pz - a.pz;
        const double e2x = c.px - a.px, e2y = c.py - a.py, e2z = c.pz - a.pz;
        double nx = e1y * e2z - e1z * e2y;
        double ny = e1z * e2x - e1x * e2z;
        double nz = e1x * e2y - e1y * e2x;
        const double area2 = std::sqrt(nx*nx + ny*ny + nz*nz);
        if (area2 > 1e-12) {
            nx /= area2; ny /= area2; nz /= area2;
            const double d = -(nx * a.px + ny * a.py + nz * a.pz);
            quadrics[i0].add_plane(nx, ny, nz, d, area2);
            quadrics[i1].add_plane(nx, ny, nz, d, area2);
            quadrics[i2].add_plane(nx, ny, nz, d, area2);
        }
    }

    // Add strong perpendicular boundary planes on open edges to protect silhouettes.
    std::vector<std::uint8_t> is_boundary(vc, 0u);
    for (const auto& [ek, cnt] : edge_counts) {
        if (cnt == 1u) {
            is_boundary[static_cast<std::uint32_t>(ek >> 32)] = 1u;
            is_boundary[static_cast<std::uint32_t>(ek & 0xFFFFFFFFu)] = 1u;
        }
    }

    // Union-find / remap for collapsed vertices.
    std::vector<std::uint32_t> remap(vc);
    for (std::uint32_t v = 0; v < vc; ++v) remap[v] = v;
    auto find_rep = [&](std::uint32_t v) noexcept {
        while (remap[v] != v) {
            remap[v] = remap[remap[v]];
            v = remap[v];
        }
        return v;
    };

    // Build vertex -> incident triangles list for fast local collapse updates.
    std::vector<std::vector<std::uint32_t>> v_tris(vc);
    for (std::uint32_t t = 0; t < tc; ++t) {
        v_tris[tris[t][0]].push_back(t);
        v_tris[tris[t][1]].push_back(t);
        v_tris[tris[t][2]].push_back(t);
    }

    struct EdgeCandidate {
        float cost;
        std::uint32_t a, b;
        bool operator>(const EdgeCandidate& o) const noexcept { return cost > o.cost; }
    };
    std::priority_queue<EdgeCandidate, std::vector<EdgeCandidate>, std::greater<EdgeCandidate>> heap;
    for (const auto& [ek, cnt] : edge_counts) {
        (void)cnt;
        const auto a = static_cast<std::uint32_t>(ek >> 32);
        const auto b = static_cast<std::uint32_t>(ek & 0xFFFFFFFFu);
        Quadric q = quadrics[a];
        q += quadrics[b];
        const double mx = 0.5 * (verts[a].px + verts[b].px);
        const double my = 0.5 * (verts[a].py + verts[b].py);
        const double mz = 0.5 * (verts[a].pz + verts[b].pz);
        double cost = std::min({q.eval(verts[a].px, verts[a].py, verts[a].pz),
                                q.eval(verts[b].px, verts[b].py, verts[b].pz),
                                q.eval(mx, my, mz)});
        const double dx = verts[b].px - verts[a].px;
        const double dy = verts[b].py - verts[a].py;
        const double dz = verts[b].pz - verts[a].pz;
        const double len2 = dx*dx + dy*dy + dz*dz;
        cost += len2 * 1e-4;
        if (is_boundary[a] || is_boundary[b]) cost = cost * 8.0 + len2 * 0.25;
        heap.push({static_cast<float>(cost), a, b});
    }

    std::uint32_t live_tris = tc;
    double max_err_sq = 0.0;
    while (live_tris > target_tris && !heap.empty()) {
        const EdgeCandidate ec = heap.top();
        heap.pop();
        const std::uint32_t a = find_rep(ec.a);
        const std::uint32_t b = find_rep(ec.b);
        if (a == b) continue;

        Quadric q = quadrics[a];
        q += quadrics[b];
        const double mx = 0.5 * (verts[a].px + verts[b].px);
        const double my = 0.5 * (verts[a].py + verts[b].py);
        const double mz = 0.5 * (verts[a].pz + verts[b].pz);
        const double ca = q.eval(verts[a].px, verts[a].py, verts[a].pz);
        const double cb = q.eval(verts[b].px, verts[b].py, verts[b].pz);
        const double cm = q.eval(mx, my, mz);

        ClusterVertex merged = verts[a];
        double chosen_err = cm;
        if (is_boundary[a] && !is_boundary[b]) {
            merged = verts[a]; chosen_err = ca;
        } else if (is_boundary[b] && !is_boundary[a]) {
            merged = verts[b]; chosen_err = cb;
        } else if (ca <= cb && ca <= cm) {
            merged = verts[a]; chosen_err = ca;
        } else if (cb <= ca && cb <= cm) {
            merged = verts[b]; chosen_err = cb;
        } else {
            merged.px = static_cast<float>(mx);
            merged.py = static_cast<float>(my);
            merged.pz = static_cast<float>(mz);
            merged.u = 0.5f * (verts[a].u + verts[b].u);
            merged.v = 0.5f * (verts[a].v + verts[b].v);
            const math::Vec3 n = math::normalize({verts[a].nx + verts[b].nx,
                                                  verts[a].ny + verts[b].ny,
                                                  verts[a].nz + verts[b].nz});
            merged.nx = n.x; merged.ny = n.y; merged.nz = n.z;
            chosen_err = cm;
        }
        const double dx = verts[b].px - verts[a].px;
        const double dy = verts[b].py - verts[a].py;
        const double dz = verts[b].pz - verts[a].pz;
        max_err_sq = std::max(max_err_sq, std::max(chosen_err, (dx*dx + dy*dy + dz*dz) * 0.04));

        // Collapse b -> a
        verts[a] = merged;
        quadrics[a] = q;
        is_boundary[a] = static_cast<std::uint8_t>(is_boundary[a] | is_boundary[b]);
        remap[b] = a;

        for (std::uint32_t t : v_tris[b]) {
            if (!tri_alive[t]) continue;
            for (int k = 0; k < 3; ++k) {
                tris[t][k] = find_rep(tris[t][k]);
            }
            if (tris[t][0] == tris[t][1] || tris[t][1] == tris[t][2] || tris[t][2] == tris[t][0]) {
                tri_alive[t] = 0u;
                --live_tris;
            } else {
                v_tris[a].push_back(t);
            }
        }
        v_tris[b].clear();
    }

    IndexedMesh out;
    std::vector<std::uint32_t> compact_map(vc, UINT32_MAX);
    out.vertices.reserve(vc);
    out.indices.reserve(live_tris * 3u);
    for (std::uint32_t t = 0; t < tc; ++t) {
        if (!tri_alive[t]) continue;
        std::uint32_t idx[3];
        for (int k = 0; k < 3; ++k) {
            const std::uint32_t rep = find_rep(tris[t][k]);
            if (compact_map[rep] == UINT32_MAX) {
                compact_map[rep] = static_cast<std::uint32_t>(out.vertices.size());
                out.vertices.push_back(verts[rep]);
            }
            idx[k] = compact_map[rep];
        }
        if (idx[0] == idx[1] || idx[1] == idx[2] || idx[2] == idx[0]) continue;
        out.indices.push_back(idx[0]);
        out.indices.push_back(idx[1]);
        out.indices.push_back(idx[2]);
    }
    out_error = static_cast<float>(std::sqrt(max_err_sq));
    return out;
}

} // namespace

CookedClusterMesh cook_cluster_dag(std::span<const GpuTriangle> triangles, const ClusterCookOptions& opts) {
    CookedClusterMesh result{};
    if (triangles.empty()) return result;

    // Bounds of LOD0 input.
    math::Vec3 bmin{1e30f, 1e30f, 1e30f}, bmax{-1e30f, -1e30f, -1e30f};
    for (const auto& t : triangles) {
        const float* vs[3] = {t.v0, t.v1, t.v2};
        for (const float* v : vs) {
            bmin.x = std::min(bmin.x, v[0]); bmin.y = std::min(bmin.y, v[1]); bmin.z = std::min(bmin.z, v[2]);
            bmax.x = std::max(bmax.x, v[0]); bmax.y = std::max(bmax.y, v[1]); bmax.z = std::max(bmax.z, v[2]);
        }
    }
    result.bounds_min = bmin;
    result.bounds_max = bmax;
    const float mesh_diag = std::max(math::length(bmax - bmin), 1e-3f);

    IndexedMesh cur = weld_triangles(triangles, opts.weld_epsilon, opts.keep_uv);
    if (cur.indices.empty()) return result;

    const std::uint32_t max_lods = std::clamp(opts.max_lod_levels, 1u, 6u);
    std::vector<std::vector<RawMeshlet>> lod_meshlets;
    std::vector<float> lod_errors;

    float accum_error = 0.0f;
    for (std::uint32_t lod = 0; lod < max_lods; ++lod) {
        auto ml = build_meshlets(cur, lod, accum_error);
        if (ml.empty()) break;
        lod_meshlets.push_back(std::move(ml));
        lod_errors.push_back(accum_error);

        const std::uint32_t cur_tris = static_cast<std::uint32_t>(cur.indices.size() / 3u);
        if (lod + 1u >= max_lods || cur_tris <= 384u || lod_meshlets.back().size() <= 1u) {
            break;
        }
        float step_err = 0.0f;
        IndexedMesh next = simplify_qem(cur, 0.52f, step_err);
        if (next.indices.empty() || next.indices.size() >= cur.indices.size()) break;
        // Enforce strict monotonic error increase across LODs.
        const float min_step = mesh_diag * (0.0025f * static_cast<float>(1u << lod));
        accum_error = std::max(accum_error + std::max(step_err, min_step), accum_error * 2.0f + min_step);
        cur = std::move(next);
    }

    if (lod_meshlets.empty()) return result;
    result.lod_count = static_cast<std::uint32_t>(lod_meshlets.size());
    result.lod0_cluster_count = static_cast<std::uint32_t>(lod_meshlets[0].size());
    for (const auto& m : lod_meshlets[0]) result.lod0_triangle_count += static_cast<std::uint32_t>(m.triangles.size());

    // Propagate monotonic parent bounds & parent error across consecutive LOD levels.
    const math::Vec3 mesh_center = (bmin + bmax) * 0.5f;
    const float mesh_radius = std::max(mesh_diag * 0.5f, 1e-4f);
    for (std::uint32_t lod = 0; lod < result.lod_count; ++lod) {
        const bool is_top = (lod + 1u == result.lod_count);
        const float next_err = is_top ? 1e30f : lod_errors[lod + 1u];
        for (std::uint32_t ci = 0; ci < lod_meshlets[lod].size(); ++ci) {
            auto& m = lod_meshlets[lod][ci];
            m.parent_error = next_err;
            m.parent_center = mesh_center;
            m.parent_radius = mesh_radius;
            m.group_id = (lod << 16) | (ci >> 2);
        }
    }

    // Pack each LOD level into fixed 64 KiB (16384 uint32 words) streaming pages.
    // Record per-LOD page ranges so parent clusters reference their exact child LOD page range.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> lod_page_range(result.lod_count, {0u, 0u});

    for (std::uint32_t lod = 0; lod < result.lod_count; ++lod) {
        const bool is_root_lod = (lod + 1u == result.lod_count);
        const std::uint32_t page_first = static_cast<std::uint32_t>(result.pages.size());
        if (is_root_lod) {
            result.root_cluster_first = static_cast<std::uint32_t>(result.clusters.size());
        }

        auto start_new_page = [&]() -> ClusterPage& {
            ClusterPage p;
            p.local_page_id = static_cast<std::uint32_t>(result.pages.size());
            p.lod_level = lod;
            p.is_root = is_root_lod;
            p.used_bytes = sizeof(ClusterPageHeader);
            p.words.assign(kClusterPageWords, 0u);
            result.pages.push_back(std::move(p));
            return result.pages.back();
        };

        ClusterPage* cur_page = &start_new_page();
        std::uint32_t cur_word = sizeof(ClusterPageHeader) / 4u; // Word 8

        for (const auto& m : lod_meshlets[lod]) {
            const std::uint32_t v_words = static_cast<std::uint32_t>(m.vertices.size()) * (sizeof(ClusterVertex) / 4u);
            const std::uint32_t t_words = static_cast<std::uint32_t>(m.triangles.size());
            if (cur_word + v_words + t_words > kClusterPageWords) {
                cur_page = &start_new_page();
                cur_word = sizeof(ClusterPageHeader) / 4u;
            }

            const std::uint32_t v_off = cur_word;
            std::memcpy(cur_page->words.data() + v_off, m.vertices.data(), v_words * 4u);
            cur_word += v_words;

            const std::uint32_t t_off = cur_word;
            for (std::size_t ti = 0; ti < m.triangles.size(); ++ti) {
                const auto& tri = m.triangles[ti];
                cur_page->words[t_off + ti] =
                    static_cast<std::uint32_t>(tri[0]) |
                    (static_cast<std::uint32_t>(tri[1]) << 8) |
                    (static_cast<std::uint32_t>(tri[2]) << 16);
            }
            cur_word += t_words;

            cur_page->cluster_count += 1u;
            cur_page->vertex_count += static_cast<std::uint32_t>(m.vertices.size());
            cur_page->triangle_count += static_cast<std::uint32_t>(m.triangles.size());
            cur_page->used_bytes = cur_word * 4u;

            GpuClusterDesc gd{};
            gd.center[0] = m.center.x; gd.center[1] = m.center.y; gd.center[2] = m.center.z;
            gd.radius = m.radius;
            gd.parent_center[0] = m.parent_center.x; gd.parent_center[1] = m.parent_center.y; gd.parent_center[2] = m.parent_center.z;
            gd.parent_radius = m.parent_radius;
            gd.cone_axis[0] = m.cone_axis.x; gd.cone_axis[1] = m.cone_axis.y; gd.cone_axis[2] = m.cone_axis.z;
            gd.cone_cutoff = m.cone_cutoff;
            gd.cluster_error = m.cluster_error;
            gd.parent_error = m.parent_error;
            gd.page_id = cur_page->local_page_id;
            gd.vertex_word_off = v_off;
            gd.tri_word_off = t_off;
            const std::uint32_t flags = (is_root_lod ? kClusterFlagRoot : 0u) |
                                        (opts.displaceable ? kClusterFlagDisplaceable : 0u);
            gd.counts_and_lod = (static_cast<std::uint32_t>(m.vertices.size()) & 0xFFu) |
                                ((static_cast<std::uint32_t>(m.triangles.size()) & 0xFFu) << 8) |
                                ((lod & 0xFFu) << 16) |
                                ((flags & 0xFFu) << 24);
            if (lod > 0u) {
                gd.child_page_first = lod_page_range[lod - 1u].first;
                gd.child_page_count = lod_page_range[lod - 1u].second;
            }
            gd.material_hint = opts.material_hint;
            gd.group_id = m.group_id;
            result.clusters.push_back(gd);
        }

        const std::uint32_t page_count = static_cast<std::uint32_t>(result.pages.size()) - page_first;
        lod_page_range[lod] = {page_first, page_count};
        if (is_root_lod) {
            result.root_cluster_count = static_cast<std::uint32_t>(result.clusters.size()) - result.root_cluster_first;
            result.root_page_first = page_first;
            result.root_page_count = page_count;
        }
    }

    // Finalize 32-byte headers + FNV-1a checksums on every 64 KiB page.
    std::uint64_t total_hash = 14695981039346656037ULL;
    for (auto& p : result.pages) {
        ClusterPageHeader hdr{};
        hdr.magic = kClusterPageMagic;
        hdr.page_id = p.local_page_id;
        hdr.lod_level = p.lod_level;
        hdr.cluster_count = p.cluster_count;
        hdr.vertex_count = p.vertex_count;
        hdr.triangle_count = p.triangle_count;
        hdr.flags = p.is_root ? kClusterFlagRoot : 0u;
        hdr.checksum = fnv1a_32(p.words.data() + 8u, (kClusterPageWords - 8u) * 4u);
        std::memcpy(p.words.data(), &hdr, sizeof(hdr));
        total_hash = fnv1a_64(total_hash, p.words.data(), kClusterPageBytes);
    }
    total_hash = fnv1a_64(total_hash, result.clusters.data(), result.clusters.size() * sizeof(GpuClusterDesc));
    result.content_checksum = total_hash;
    return result;
}

namespace {
struct SerializedDagHeader {
    char magic[8]; // "SAGE2DAG"
    std::uint32_t version;
    std::uint32_t lod_count;
    std::uint32_t cluster_count;
    std::uint32_t page_count;
    std::uint32_t lod0_triangles;
    std::uint32_t lod0_clusters;
    std::uint32_t root_cluster_first;
    std::uint32_t root_cluster_count;
    std::uint32_t root_page_first;
    std::uint32_t root_page_count;
    float bounds_min[3];
    float bounds_max[3];
    std::uint64_t content_checksum;
};
} // namespace

std::vector<std::uint8_t> serialize_cooked_dag(const CookedClusterMesh& mesh) {
    SerializedDagHeader hdr{};
    std::memcpy(hdr.magic, "SAGE2DAG", 8);
    hdr.version = 1u;
    hdr.lod_count = mesh.lod_count;
    hdr.cluster_count = static_cast<std::uint32_t>(mesh.clusters.size());
    hdr.page_count = static_cast<std::uint32_t>(mesh.pages.size());
    hdr.lod0_triangles = mesh.lod0_triangle_count;
    hdr.lod0_clusters = mesh.lod0_cluster_count;
    hdr.root_cluster_first = mesh.root_cluster_first;
    hdr.root_cluster_count = mesh.root_cluster_count;
    hdr.root_page_first = mesh.root_page_first;
    hdr.root_page_count = mesh.root_page_count;
    hdr.bounds_min[0] = mesh.bounds_min.x; hdr.bounds_min[1] = mesh.bounds_min.y; hdr.bounds_min[2] = mesh.bounds_min.z;
    hdr.bounds_max[0] = mesh.bounds_max.x; hdr.bounds_max[1] = mesh.bounds_max.y; hdr.bounds_max[2] = mesh.bounds_max.z;
    hdr.content_checksum = mesh.content_checksum;

    const std::size_t total_size = sizeof(hdr)
        + mesh.clusters.size() * sizeof(GpuClusterDesc)
        + mesh.pages.size() * kClusterPageBytes;
    std::vector<std::uint8_t> buf(total_size);
    std::size_t off = 0u;
    std::memcpy(buf.data() + off, &hdr, sizeof(hdr)); off += sizeof(hdr);
    if (!mesh.clusters.empty()) {
        const std::size_t cb = mesh.clusters.size() * sizeof(GpuClusterDesc);
        std::memcpy(buf.data() + off, mesh.clusters.data(), cb);
        off += cb;
    }
    for (const auto& p : mesh.pages) {
        std::memcpy(buf.data() + off, p.words.data(), kClusterPageBytes);
        off += kClusterPageBytes;
    }
    return buf;
}

bool deserialize_cooked_dag(std::span<const std::uint8_t> bytes, CookedClusterMesh& out_mesh) {
    if (bytes.size() < sizeof(SerializedDagHeader)) return false;
    SerializedDagHeader hdr{};
    std::memcpy(&hdr, bytes.data(), sizeof(hdr));
    if (std::memcmp(hdr.magic, "SAGE2DAG", 8) != 0 || hdr.version != 1u) return false;
    const std::size_t expected = sizeof(hdr)
        + static_cast<std::size_t>(hdr.cluster_count) * sizeof(GpuClusterDesc)
        + static_cast<std::size_t>(hdr.page_count) * kClusterPageBytes;
    if (bytes.size() != expected) return false;

    CookedClusterMesh m{};
    m.lod_count = hdr.lod_count;
    m.lod0_triangle_count = hdr.lod0_triangles;
    m.lod0_cluster_count = hdr.lod0_clusters;
    m.root_cluster_first = hdr.root_cluster_first;
    m.root_cluster_count = hdr.root_cluster_count;
    m.root_page_first = hdr.root_page_first;
    m.root_page_count = hdr.root_page_count;
    m.bounds_min = {hdr.bounds_min[0], hdr.bounds_min[1], hdr.bounds_min[2]};
    m.bounds_max = {hdr.bounds_max[0], hdr.bounds_max[1], hdr.bounds_max[2]};
    m.content_checksum = hdr.content_checksum;

    std::size_t off = sizeof(hdr);
    m.clusters.resize(hdr.cluster_count);
    if (hdr.cluster_count > 0u) {
        std::memcpy(m.clusters.data(), bytes.data() + off, hdr.cluster_count * sizeof(GpuClusterDesc));
        off += hdr.cluster_count * sizeof(GpuClusterDesc);
    }
    m.pages.resize(hdr.page_count);
    std::uint64_t check_hash = 14695981039346656037ULL;
    for (std::uint32_t i = 0; i < hdr.page_count; ++i) {
        auto& p = m.pages[i];
        p.words.resize(kClusterPageWords);
        std::memcpy(p.words.data(), bytes.data() + off, kClusterPageBytes);
        off += kClusterPageBytes;
        ClusterPageHeader ph{};
        std::memcpy(&ph, p.words.data(), sizeof(ph));
        if (ph.magic != kClusterPageMagic) return false;
        const std::uint32_t calc = fnv1a_32(p.words.data() + 8u, (kClusterPageWords - 8u) * 4u);
        if (calc != ph.checksum) return false;
        p.local_page_id = ph.page_id;
        p.lod_level = ph.lod_level;
        p.cluster_count = ph.cluster_count;
        p.vertex_count = ph.vertex_count;
        p.triangle_count = ph.triangle_count;
        p.is_root = (ph.flags & kClusterFlagRoot) != 0u;
        p.used_bytes = kClusterPageBytes;
        check_hash = fnv1a_64(check_hash, p.words.data(), kClusterPageBytes);
    }
    check_hash = fnv1a_64(check_hash, m.clusters.data(), m.clusters.size() * sizeof(GpuClusterDesc));
    if (check_hash != m.content_checksum) return false;
    out_mesh = std::move(m);
    return true;
}

// =========================================================================
// Procedural High-Detail Asian Architectural & Terrain Mesh Builders (M6)
// =========================================================================
namespace {

void push_quad(std::vector<GpuTriangle>& out,
               math::Vec3 p0, math::Vec3 p1, math::Vec3 p2, math::Vec3 p3,
               math::Vec3 n0, math::Vec3 n1, math::Vec3 n2, math::Vec3 n3,
               float u0, float v0, float u1, float v1) {
    GpuTriangle a{};
    a.v0[0]=p0.x; a.v0[1]=p0.y; a.v0[2]=p0.z; a.v0[3]=u0;
    a.v1[0]=p1.x; a.v1[1]=p1.y; a.v1[2]=p1.z; a.v1[3]=u1;
    a.v2[0]=p2.x; a.v2[1]=p2.y; a.v2[2]=p2.z; a.v2[3]=u1;
    a.n0[0]=n0.x; a.n0[1]=n0.y; a.n0[2]=n0.z; a.n0[3]=v0;
    a.n1[0]=n1.x; a.n1[1]=n1.y; a.n1[2]=n1.z; a.n1[3]=v0;
    a.n2[0]=n2.x; a.n2[1]=n2.y; a.n2[2]=n2.z; a.n2[3]=v1;
    out.push_back(a);

    GpuTriangle b{};
    b.v0[0]=p0.x; b.v0[1]=p0.y; b.v0[2]=p0.z; b.v0[3]=u0;
    b.v1[0]=p2.x; b.v1[1]=p2.y; b.v1[2]=p2.z; b.v1[3]=u1;
    b.v2[0]=p3.x; b.v2[1]=p3.y; b.v2[2]=p3.z; b.v2[3]=u0;
    b.n0[0]=n0.x; b.n0[1]=n0.y; b.n0[2]=n0.z; b.n0[3]=v0;
    b.n1[0]=n2.x; b.n1[1]=n2.y; b.n1[2]=n2.z; b.n1[3]=v1;
    b.n2[0]=n3.x; b.n2[1]=n3.y; b.n2[2]=n3.z; b.n2[3]=v1;
    out.push_back(b);
}

void push_subdiv_box(std::vector<GpuTriangle>& out, math::Vec3 center, math::Vec3 half_ext,
                     std::uint32_t nx, std::uint32_t ny, std::uint32_t nz, float relief = 0.0f) {
    auto emit_face = [&](math::Vec3 origin, math::Vec3 axis_u, math::Vec3 axis_v, math::Vec3 normal,
                         std::uint32_t su, std::uint32_t sv) {
        for (std::uint32_t j = 0; j < sv; ++j) {
            for (std::uint32_t i = 0; i < su; ++i) {
                const float u0 = static_cast<float>(i) / static_cast<float>(su);
                const float u1 = static_cast<float>(i + 1u) / static_cast<float>(su);
                const float v0 = static_cast<float>(j) / static_cast<float>(sv);
                const float v1 = static_cast<float>(j + 1u) / static_cast<float>(sv);
                auto eval = [&](float u, float v) -> math::Vec3 {
                    math::Vec3 p = origin + axis_u * (u * 2.0f - 1.0f) + axis_v * (v * 2.0f - 1.0f);
                    if (relief > 0.0f) {
                        const float course = std::sin(v * kPi * 10.0f) * std::cos(u * kPi * 6.0f);
                        p = p + normal * (relief * course);
                    }
                    return p;
                };
                const math::Vec3 p0 = eval(u0, v0), p1 = eval(u1, v0), p2 = eval(u1, v1), p3 = eval(u0, v1);
                const math::Vec3 fn = math::normalize(math::cross(p1 - p0, p2 - p0));
                push_quad(out, p0, p1, p2, p3, fn, fn, fn, fn, u0 * 4.0f, v0 * 4.0f, u1 * 4.0f, v1 * 4.0f);
            }
        }
    };
    emit_face(center + math::Vec3{0, 0,  half_ext.z}, {half_ext.x, 0, 0}, {0, half_ext.y, 0}, {0, 0,  1}, nx, ny);
    emit_face(center + math::Vec3{0, 0, -half_ext.z}, {-half_ext.x, 0, 0}, {0, half_ext.y, 0}, {0, 0, -1}, nx, ny);
    emit_face(center + math::Vec3{ half_ext.x, 0, 0}, {0, 0, -half_ext.z}, {0, half_ext.y, 0}, { 1, 0, 0}, nz, ny);
    emit_face(center + math::Vec3{-half_ext.x, 0, 0}, {0, 0,  half_ext.z}, {0, half_ext.y, 0}, {-1, 0, 0}, nz, ny);
    emit_face(center + math::Vec3{0,  half_ext.y, 0}, {half_ext.x, 0, 0}, {0, 0, -half_ext.z}, {0,  1, 0}, nx, nz);
    emit_face(center + math::Vec3{0, -half_ext.y, 0}, {half_ext.x, 0, 0}, {0, 0,  half_ext.z}, {0, -1, 0}, nx, nz);
}

} // namespace

// Swept 4-sided Asian pagoda roof with upturned curved eaves, ceramic tile ribs & timber core.
std::vector<GpuTriangle> make_pagoda_roof_tier(float width, float height, std::uint32_t seg_u, std::uint32_t seg_v) {
    std::vector<GpuTriangle> tris;
    tris.reserve(seg_u * seg_v * 8u + 4096u);
    const float hw = width * 0.5f;
    const float top_hw = width * 0.24f;

    // 4 curved roof slopes with ceramic tile fluting & upturned corner eaves.
    for (int side = 0; side < 4; ++side) {
        const float ang = static_cast<float>(side) * (kPi * 0.5f);
        const float ca = std::cos(ang), sa = std::sin(ang);
        auto eval_roof = [&](float u, float v, float thickness_off) -> math::Vec3 {
            // u in [-1, 1] along eave, v in [0, 1] from eave (0) to ridge (1)
            const float half_span = hw + (top_hw - hw) * v;
            const float lx = u * half_span;
            const float lz = half_span;
            // Concave Asian roof sweep + corner eave upturn
            const float sweep = std::pow(v, 1.45f) * height;
            const float corner_lift = (1.0f - v) * (1.0f - v) * std::pow(std::abs(u), 2.4f) * (height * 0.36f);
            // Ceramic tile ribs along u
            const float rib = (thickness_off >= 0.0f)
                ? (std::sin(u * kPi * 24.0f) * 0.025f * width * (1.0f - 0.5f * v))
                : 0.0f;
            const float ly = sweep + corner_lift + rib + thickness_off;
            return {lx * ca - lz * sa, ly, lx * sa + lz * ca};
        };

        for (std::uint32_t j = 0; j < seg_v; ++j) {
            const float v0 = static_cast<float>(j) / static_cast<float>(seg_v);
            const float v1 = static_cast<float>(j + 1u) / static_cast<float>(seg_v);
            for (std::uint32_t i = 0; i < seg_u; ++i) {
                const float u0 = -1.0f + 2.0f * static_cast<float>(i) / static_cast<float>(seg_u);
                const float u1 = -1.0f + 2.0f * static_cast<float>(i + 1u) / static_cast<float>(seg_u);
                // Top tiled slope
                const math::Vec3 p0 = eval_roof(u0, v0, 0.0f);
                const math::Vec3 p1 = eval_roof(u1, v0, 0.0f);
                const math::Vec3 p2 = eval_roof(u1, v1, 0.0f);
                const math::Vec3 p3 = eval_roof(u0, v1, 0.0f);
                const math::Vec3 fn = math::normalize(math::cross(p1 - p0, p2 - p0));
                push_quad(tris, p0, p1, p2, p3, fn, fn, fn, fn, (u0 + 1.0f) * 3.0f, v0 * 3.0f, (u1 + 1.0f) * 3.0f, v1 * 3.0f);

                // Underside soffit (visible looking upward at vertical towers!)
                const math::Vec3 b0 = eval_roof(u0, v0, -height * 0.10f);
                const math::Vec3 b1 = eval_roof(u1, v0, -height * 0.10f);
                const math::Vec3 b2 = eval_roof(u1, v1, -height * 0.10f);
                const math::Vec3 b3 = eval_roof(u0, v1, -height * 0.10f);
                const math::Vec3 bn = math::normalize(math::cross(b3 - b0, b2 - b0));
                push_quad(tris, b0, b3, b2, b1, bn, bn, bn, bn, (u0 + 1.0f) * 2.0f, v0 * 2.0f, (u1 + 1.0f) * 2.0f, v1 * 2.0f);
            }
        }
    }
    // Timber core & carved bracket frieze beneath the eaves.
    push_subdiv_box(tris, {0.0f, -height * 0.42f, 0.0f}, {hw * 0.58f, height * 0.42f, hw * 0.58f}, 16, 12, 16, height * 0.015f);
    return tris;
}

// Turned stone pagoda pillar with carved pedestal, fluted shaft & dougong timber capital.
std::vector<GpuTriangle> make_ornate_pillar(float radius, float height, std::uint32_t radial, std::uint32_t rings) {
    std::vector<GpuTriangle> tris;
    tris.reserve(radial * rings * 2u + 512u);
    auto profile_r = [&](float t) noexcept -> float {
        if (t < 0.12f) return radius * (1.42f - 1.8f * t);
        if (t < 0.20f) return radius * (1.05f + 0.16f * std::sin((t - 0.12f) / 0.08f * kPi));
        if (t > 0.86f) return radius * (1.02f + 0.38f * ((t - 0.86f) / 0.14f));
        return radius * (1.0f - 0.08f * t);
    };
    for (std::uint32_t j = 0; j < rings; ++j) {
        const float t0 = static_cast<float>(j) / static_cast<float>(rings);
        const float t1 = static_cast<float>(j + 1u) / static_cast<float>(rings);
        const float y0 = t0 * height, y1 = t1 * height;
        for (std::uint32_t i = 0; i < radial; ++i) {
            const float a0 = static_cast<float>(i) / static_cast<float>(radial) * (2.0f * kPi);
            const float a1 = static_cast<float>(i + 1u) / static_cast<float>(radial) * (2.0f * kPi);
            auto pt = [&](float a, float t, float y) -> math::Vec3 {
                const float flute = (t > 0.20f && t < 0.86f) ? (1.0f + 0.03f * std::cos(a * 16.0f)) : 1.0f;
                const float r = profile_r(t) * flute;
                return {std::cos(a) * r, y, std::sin(a) * r};
            };
            const math::Vec3 p0 = pt(a0, t0, y0), p1 = pt(a1, t0, y0), p2 = pt(a1, t1, y1), p3 = pt(a0, t1, y1);
            const math::Vec3 n0 = math::normalize({std::cos(a0), 0.0f, std::sin(a0)});
            const math::Vec3 n1 = math::normalize({std::cos(a1), 0.0f, std::sin(a1)});
            push_quad(tris, p0, p3, p2, p1, n0, n0, n1, n1,
                      static_cast<float>(i) / radial * 2.0f, t0 * 4.0f,
                      static_cast<float>(i + 1u) / radial * 2.0f, t1 * 4.0f);
        }
    }
    push_subdiv_box(tris, {0.0f, height * 0.98f, 0.0f}, {radius * 1.65f, height * 0.06f, radius * 1.65f}, 8, 4, 8, 0.0f);
    push_subdiv_box(tris, {0.0f, height * 0.04f, 0.0f}, {radius * 1.70f, height * 0.05f, radius * 1.70f}, 8, 4, 8, 0.0f);
    return tris;
}

// Layered stone courtyard wall with recessed lattice relief & coping cap.
std::vector<GpuTriangle> make_layered_wall_section(float width, float height, float depth, std::uint32_t nx, std::uint32_t ny) {
    std::vector<GpuTriangle> tris;
    push_subdiv_box(tris, {0.0f, height * 0.5f, 0.0f}, {width * 0.5f, height * 0.5f, depth * 0.5f}, nx, ny, 8, depth * 0.04f);
    push_subdiv_box(tris, {0.0f, height + depth * 0.16f, 0.0f}, {width * 0.53f, depth * 0.18f, depth * 0.72f}, 24, 4, 8, 0.0f);
    return tris;
}

// Arched stone courtyard bridge with curved deck & stone balustrades.
std::vector<GpuTriangle> make_arched_bridge_span(float length, float width, float arch_h, std::uint32_t seg_len, std::uint32_t seg_w) {
    std::vector<GpuTriangle> tris;
    tris.reserve(seg_len * seg_w * 4u + 1024u);
    const float hl = length * 0.5f;
    const float hw = width * 0.5f;
    auto arch_y = [&](float u) noexcept -> float {
        const float x = u * 2.0f - 1.0f;
        return arch_h * std::max(0.0f, 1.0f - x * x);
    };
    for (std::uint32_t i = 0; i < seg_len; ++i) {
        const float u0 = static_cast<float>(i) / static_cast<float>(seg_len);
        const float u1 = static_cast<float>(i + 1u) / static_cast<float>(seg_len);
        const float x0 = -hl + u0 * length, x1 = -hl + u1 * length;
        const float y0 = arch_y(u0), y1 = arch_y(u1);
        const float thick0 = 0.35f + 0.35f * (1.0f - y0 / std::max(arch_h, 0.1f));
        const float thick1 = 0.35f + 0.35f * (1.0f - y1 / std::max(arch_h, 0.1f));
        for (std::uint32_t j = 0; j < seg_w; ++j) {
            const float v0 = static_cast<float>(j) / static_cast<float>(seg_w);
            const float v1 = static_cast<float>(j + 1u) / static_cast<float>(seg_w);
            const float z0 = -hw + v0 * width, z1 = -hw + v1 * width;
            // Top stone walkway
            const math::Vec3 p0{x0, y0, z0}, p1{x1, y1, z0}, p2{x1, y1, z1}, p3{x0, y0, z1};
            const math::Vec3 fn = math::normalize(math::cross(p3 - p0, p1 - p0));
            push_quad(tris, p0, p3, p2, p1, fn, fn, fn, fn, u0 * 8.0f, v0 * 3.0f, u1 * 8.0f, v1 * 3.0f);
            // Underside arch
            const math::Vec3 b0{x0, y0 - thick0, z0}, b1{x1, y1 - thick1, z0}, b2{x1, y1 - thick1, z1}, b3{x0, y0 - thick0, z1};
            const math::Vec3 bn = math::normalize(math::cross(b1 - b0, b2 - b0));
            push_quad(tris, b0, b1, b2, b3, bn, bn, bn, bn, u0 * 6.0f, v0 * 2.0f, u1 * 6.0f, v1 * 2.0f);
        }
        // Left & right stone parapets
        for (float sz : {-hw + 0.12f, hw - 0.12f}) {
            const float r0 = y0 + 0.65f, r1 = y1 + 0.65f;
            const math::Vec3 a0{x0, y0, sz - 0.10f}, a1{x1, y1, sz - 0.10f}, a2{x1, r1, sz - 0.10f}, a3{x0, r0, sz - 0.10f};
            const math::Vec3 b0{x0, y0, sz + 0.10f}, b1{x1, y1, sz + 0.10f}, b2{x1, r1, sz + 0.10f}, b3{x0, r0, sz + 0.10f};
            push_quad(tris, a0, a1, a2, a3, {0,0,-1}, {0,0,-1}, {0,0,-1}, {0,0,-1}, u0*6, 0, u1*6, 1);
            push_quad(tris, b0, b3, b2, b1, {0,0, 1}, {0,0, 1}, {0,0, 1}, {0,0, 1}, u0*6, 0, u1*6, 1);
            push_quad(tris, a3, a2, b2, b3, {0,1, 0}, {0,1, 0}, {0,1, 0}, {0,1, 0}, u0*6, 0, u1*6, 0.4f);
        }
    }
    return tris;
}

// Traditional carved stone garden lantern (Toro) with hexagonal fire-box & miniature pagoda cap.
std::vector<GpuTriangle> make_stone_lantern(float scale) {
    std::vector<GpuTriangle> tris;
    auto col = make_ornate_pillar(0.18f * scale, 1.25f * scale, 24, 24);
    tris.insert(tris.end(), col.begin(), col.end());
    push_subdiv_box(tris, {0.0f, 1.48f * scale, 0.0f}, {0.32f * scale, 0.24f * scale, 0.32f * scale}, 10, 8, 10, 0.01f * scale);
    auto cap = make_pagoda_roof_tier(1.15f * scale, 0.45f * scale, 20, 12);
    for (auto& t : cap) {
        t.v0[1] += 1.72f * scale;
        t.v1[1] += 1.72f * scale;
        t.v2[1] += 1.72f * scale;
    }
    tris.insert(tris.end(), cap.begin(), cap.end());
    return tris;
}

// Sculpted terraced courtyard cliff/flagstone foundation with rocky basalt sides & micro-relief.
std::vector<GpuTriangle> make_cliff_terrace_block(float width, float depth, float height, std::uint32_t nx, std::uint32_t nz) {
    std::vector<GpuTriangle> tris;
    push_subdiv_box(tris, {0.0f, -height * 0.5f, 0.0f}, {width * 0.5f, height * 0.5f, depth * 0.5f}, nx, 16, nz, height * 0.03f);
    return tris;
}

} // namespace sage2::render
