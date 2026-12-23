// SPDX-License-Identifier: Apache-2.0
// M6 Cluster-DAG Meshlet Cooker, QEM Simplifier, 64 KiB Page Streamer ("Deleting Vertices"),
// SVT Tile Cache, Clustered PBR Decals & C11 Sage2VisBufApi Unit Tests.
#include "render/cluster_dag.hpp"
#include "render/vram_streamer.hpp"
#include "check.h"
#include <sage2/sage2_abi.h>
#include <sage2/sage2_visbuf_abi.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace sage2::render;

namespace {

void test_cluster_dag_and_64k_pages() {
    const auto roof = make_pagoda_roof_tier(8.6f, 2.35f, 32, 18);
    CHECK(roof.size() >= 4000u);

    const ClusterCookOptions opts{4u, true, 1u, 1e-4f};
    const CookedClusterMesh a = cook_cluster_dag(roof, opts);
    const CookedClusterMesh b = cook_cluster_dag(roof, opts);

    // Byte-deterministic cooking!
    CHECK(a.content_checksum != 0u && a.content_checksum == b.content_checksum);
    CHECK(a.lod_count >= 3u);
    CHECK(a.lod0_triangle_count >= 4000u);
    CHECK(a.root_page_count >= 1u && a.root_cluster_count >= 1u);
    CHECK(!a.pages.empty() && !a.clusters.empty());

    // Every cluster satisfies meshlet limits (<= 64 verts / <= 124 tris) & strict monotonic parent error!
    for (const auto& c : a.clusters) {
        const std::uint32_t vc = c.counts_and_lod & 0xFFu;
        const std::uint32_t tc = (c.counts_and_lod >> 8) & 0xFFu;
        CHECK(vc >= 3u && vc <= kMeshletMaxVerts);
        CHECK(tc >= 1u && tc <= kMeshletMaxTris);
        CHECK(c.radius > 0.0f && std::isfinite(c.radius));
        CHECK(c.cluster_error >= 0.0f && c.parent_error > c.cluster_error);
        CHECK(c.page_id < a.pages.size());
        CHECK(c.cone_cutoff >= -1.01f && c.cone_cutoff <= 1.01f);
    }

    // Every page is exactly 64 KiB with valid header & FNV-1a checksum.
    for (const auto& p : a.pages) {
        CHECK(p.words.size() == kClusterPageWords);
        ClusterPageHeader hdr{};
        std::memcpy(&hdr, p.words.data(), sizeof(hdr));
        CHECK(hdr.magic == kClusterPageMagic);
        CHECK(hdr.cluster_count == p.cluster_count);
        CHECK(hdr.triangle_count == p.triangle_count);
    }

    // Binary .sage2dag serialization round-trip + corruption rejection.
    auto bin = serialize_cooked_dag(a);
    CHECK(bin.size() > a.pages.size() * kClusterPageBytes);
    CookedClusterMesh decoded{};
    CHECK(deserialize_cooked_dag(bin, decoded));
    CHECK(decoded.content_checksum == a.content_checksum);
    CHECK(decoded.pages.size() == a.pages.size());
    CHECK(decoded.clusters.size() == a.clusters.size());

    // Flip 1 byte in page payload -> must reject checksum mismatch!
    bin[bin.size() - 17u] ^= 0x5Au;
    CookedClusterMesh bad{};
    CHECK(!deserialize_cooked_dag(bin, bad));

    std::printf("  Cluster-DAG roof: lod0_tris=%u lods=%u clusters=%zu pages=%zu (64 KiB each)\n",
                a.lod0_triangle_count, a.lod_count, a.clusters.size(), a.pages.size());
}

void test_vram_page_eviction_and_svt() {
    auto roof = make_pagoda_roof_tier(8.6f, 2.35f, 36, 20);
    auto cliff = make_cliff_terrace_block(10.0f, 10.0f, 3.5f, 32, 32);
    CookedClusterMesh m1 = cook_cluster_dag(roof, {4u, true, 1u, 1e-4f});
    CookedClusterMesh m2 = cook_cluster_dag(cliff, {4u, true, 4u, 1e-4f});
    CHECK(m1.pages.size() >= 4u && m2.pages.size() >= 4u);

    // Tight 512 KiB budget = 8 fixed 64 KiB slots (fewer than total pages -> forces LRU eviction!).
    VramPageStreamer streamer(8u * kClusterPageBytes);
    std::vector<PageUploadOp> uploads;
    (void)streamer.register_mesh_pages(1u, m1, uploads);
    (void)streamer.register_mesh_pages(2u, m2, uploads);

    const std::uint32_t roots = streamer.pinned_root_pages();
    CHECK(roots >= 2u);
    CHECK(streamer.resident_pages() == roots);
    CHECK(streamer.total_pages() > streamer.slot_capacity());

    // Frame 1: GPU requests first 6 fine pages -> stream them in within bounded pool!
    std::vector<std::uint32_t> fb(streamer.total_pages(), 0u);
    std::uint32_t req_cnt = 0u;
    for (std::uint32_t p = 0; p < streamer.total_pages() && req_cnt < 6u; ++p) {
        if (streamer.page_table()[p] == kInvalidPhysicalSlot) {
            fb[p] = 100u + req_cnt;
            ++req_cnt;
        }
    }
    streamer.process_feedback(fb, /*frame=*/1u, /*max_uploads=*/6u, /*grace=*/4u, uploads);
    CHECK(!uploads.empty());
    CHECK(streamer.resident_bytes() <= streamer.pool_bytes());

    // Frame 2: GPU requests a different set of fine pages -> triggers LRU pressure eviction!
    std::fill(fb.begin(), fb.end(), 0u);
    for (std::uint32_t p = streamer.total_pages(); p > 0u; --p) {
        if (streamer.page_table()[p - 1u] == kInvalidPhysicalSlot) fb[p - 1u] = 500u;
    }
    streamer.process_feedback(fb, /*frame=*/2u, /*max_uploads=*/6u, /*grace=*/4u, uploads);
    CHECK(streamer.pages_evicted() > 0u);
    CHECK(streamer.resident_bytes() <= streamer.pool_bytes());

    // Frame 10: Camera looks away (zero feedback) -> all non-root fine pages actively evicted ("deleted")!
    std::fill(fb.begin(), fb.end(), 0u);
    streamer.process_feedback(fb, /*frame=*/10u, /*max_uploads=*/6u, /*grace=*/4u, uploads);
    CHECK(streamer.resident_pages() == roots); // ONLY pinned Root HLODs remain!
    CHECK(streamer.pages_evicted() >= 4u);

    // Verify companion SVT LRU tile cache eviction.
    SvtTileCache svt(16u * SvtTileCache::kTileBytes); // 16 tile cap
    std::vector<std::uint32_t> hits(SvtTileCache::kMaxVirtualTiles, 0u);
    for (std::uint32_t i = 0; i < 24u; ++i) hits[i] = 1u;
    svt.process_feedback(hits, 1u, 4u);
    CHECK(svt.resident_tiles() <= 16u && svt.evicted_tiles() >= 8u);

    std::printf("  VramPageStreamer: total=%u cap=%u roots=%u streamed=%llu evicted=%llu | SVT evict=%u\n",
                streamer.total_pages(), streamer.slot_capacity(), roots,
                static_cast<unsigned long long>(streamer.pages_streamed_in()),
                static_cast<unsigned long long>(streamer.pages_evicted()),
                svt.evicted_tiles());
}

void test_clustered_decals_m25_salvage() {
    ClusteredDecalGrid grid;
    for (int i = 0; i < 12; ++i) {
        Sage2DecalDesc d{};
        d.position = {static_cast<float>(i - 6) * 0.8f, 0.0f, -8.0f};
        d.opacity = 0.85f;
        d.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
        d.half_extents = {1.5f, 1.5f, 1.5f};
        d.roughness = 0.9f;
        d.tint_rgb[0] = 0.1f; d.tint_rgb[1] = 0.25f; d.tint_rgb[2] = 0.08f;
        d.edge_fade = 0.25f;
        d.angle_fade_start_deg = 60.0f;
        d.angle_fade_end_deg = 80.0f;
        d.priority = i * 10;
        d.channel_mask = SAGE2_DECAL_CHANNEL_ALL;
        d.pattern_kind = SAGE2_DECAL_PATTERN_MOSS;
        d.layer_mask = 0xFFu;
        CHECK(grid.add(d));
    }
    const auto cam_xf = sage2::math::camera_transform({0.0f, 1.5f, 5.0f}, 0.0f, -5.0f);
    const auto view = sage2::math::mat4_inverse(cam_xf);
    sage2::math::Mat4 proj{};
    const float f = 1.0f / std::tan(48.0f * 0.5f * sage2::math::kDegToRad);
    proj.m[0] = f / 1.5f; proj.m[5] = -f; proj.m[10] = 0.1f / (200.0f - 0.1f); proj.m[11] = -1.0f;
    proj.m[14] = (200.0f * 0.1f) / (200.0f - 0.1f);

    std::vector<GpuDecalRecord> recs;
    std::vector<GpuDecalClusterHeader> hdrs;
    std::vector<std::uint32_t> idxs;
    grid.build(view, proj, 0.1f, 200.0f, recs, hdrs, idxs);
    CHECK(recs.size() == 12u);
    CHECK(hdrs.size() == kDecalClusterTotal);
    std::uint32_t non_empty = 0u;
    for (const auto& h : hdrs) if (h.count > 0u) ++non_empty;
    CHECK(non_empty > 10u);
}

void test_visbuf_c11_abi_20m_courtyard() {
    Sage2EngineApi core{};
    Sage2VisBufApi vb{};
    CHECK(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(core), &core) == SAGE2_OK);
    CHECK(sage2_get_visbuf_api(999u, sizeof(vb), &vb) == SAGE2_ERROR_ABI_VERSION);
    CHECK(sage2_get_visbuf_api(SAGE2_VISBUF_ABI_VERSION, 8u, &vb) == SAGE2_ERROR_BUFFER_SIZE);
    CHECK(sage2_get_visbuf_api(SAGE2_VISBUF_ABI_VERSION, sizeof(vb), &vb) == SAGE2_OK);

    Sage2Engine eng = SAGE2_INVALID_ENGINE;
    Sage2EngineConfig cfg{SAGE2_ABI_VERSION, sizeof(cfg), 64u, 64u, nullptr, nullptr};
    CHECK(core.create(&cfg, &eng) == SAGE2_OK);

    CHECK(vb.build_courtyard_showcase(eng, 20u) == SAGE2_OK);
    Sage2VisBufStats st{};
    CHECK(vb.stats_get(eng, &st) == SAGE2_OK);
    CHECK(st.total_virtual_triangles >= 20000000ULL);
    CHECK(st.total_instances >= 500u);
    CHECK(st.total_pages >= 10u && st.pinned_root_pages >= 6u);
    CHECK(st.active_decals >= 20u);

    // Multi-source streaming foci (co-op architectural seam!)
    const Sage2Vec3 foci[2] = {{0.0f, 5.0f, 18.0f}, {19.0f, 8.0f, -15.0f}};
    CHECK(vb.set_streaming_foci(eng, foci, 2u) == SAGE2_OK);

    std::uint32_t req = 0u;
    CHECK(vb.page_snapshot(eng, nullptr, 0u, &req) == SAGE2_OK && req == st.total_pages);
    std::vector<Sage2ClusterPageInfo> pages(req);
    CHECK(vb.page_snapshot(eng, pages.data(), req, &req) == SAGE2_OK);
    CHECK(pages.size() == st.total_pages);

    std::printf("  20M Courtyard C11 ABI: virtual_tris=%llu instances=%u pages=%u roots=%u decals=%u\n",
                static_cast<unsigned long long>(st.total_virtual_triangles),
                st.total_instances, st.total_pages, st.pinned_root_pages, st.active_decals);
    CHECK(core.destroy(eng) == SAGE2_OK);
}

} // namespace

int main() {
    test_cluster_dag_and_64k_pages();
    test_vram_page_eviction_and_svt();
    test_clustered_decals_m25_salvage();
    test_visbuf_c11_abi_20m_courtyard();
    std::puts("PASS m6.cluster-dag-streamer (Meshlets, QEM DAG, 64 KiB Pages, Active VRAM Eviction, SVT, Clustered Decals, 20M Courtyard C11 ABI)");
    return 0;
}
