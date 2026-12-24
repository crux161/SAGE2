// SPDX-License-Identifier: Apache-2.0
// M6 Offline & Runtime Cluster-DAG Meshlet Partitioner, QEM Simplifier & 64 KiB Page Cooker.
// Pure C++23, zero exceptions, zero RTTI, zero external dependencies, byte-deterministic.
#pragma once

#include "bvh.hpp"
#include <sage2/sage2_visbuf_abi.h>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sage2::render {

inline constexpr std::uint32_t kClusterPageBytes = SAGE2_CLUSTER_PAGE_BYTES;      // 65536
inline constexpr std::uint32_t kClusterPageWords = kClusterPageBytes / 4u;        // 16384
inline constexpr std::uint32_t kClusterPageMagic = 0x36474144u;                   // "DAG6"
inline constexpr std::uint32_t kMeshletMaxVerts  = SAGE2_MESHLET_MAX_VERTS;       // 64
inline constexpr std::uint32_t kMeshletMaxTris   = SAGE2_MESHLET_MAX_TRIS;        // 124
inline constexpr std::uint32_t kClusterFlagRoot        = 1u << 0;
inline constexpr std::uint32_t kClusterFlagDisplaceable = 1u << 1;

// GPU-resident 32-byte packed vertex stored inside 64 KiB streaming pages.
struct alignas(16) ClusterVertex {
    float px{}, py{}, pz{}, u{};
    float nx{}, ny{}, nz{}, v{};
};
static_assert(sizeof(ClusterVertex) == 32);

// 32-byte header at word 0..7 of every 64 KiB streaming page.
struct ClusterPageHeader {
    std::uint32_t magic{kClusterPageMagic};
    std::uint32_t page_id{0};
    std::uint32_t lod_level{0};
    std::uint32_t cluster_count{0};
    std::uint32_t vertex_count{0};
    std::uint32_t triangle_count{0};
    std::uint32_t flags{0};       // bit 0 = is_root
    std::uint32_t checksum{0};    // FNV-1a 32-bit over page words [8..kClusterPageWords)
};
static_assert(sizeof(ClusterPageHeader) == 32);

// 96-byte std430 cluster descriptor (always resident in GPU cluster metadata SSBO).
// Supports exact monotonic DAG cut + watertight evicted-page fallback via child page ranges.
struct alignas(16) GpuClusterDesc {
    float center[3]{};
    float radius{0.0f};
    float parent_center[3]{};
    float parent_radius{0.0f};
    float cone_axis[3]{};
    float cone_cutoff{1.0f};        // >= 1.0 disables cone culling (degenerate/wide cone)
    float cluster_error{0.0f};      // Object-space geometric error (0 for LOD0)
    float parent_error{1e30f};      // Monotonic parent group error (> cluster_error)
    std::uint32_t page_id{0};       // Virtual page index -> page_table[page_id]
    std::uint32_t vertex_word_off{0}; // uint32 word offset within 64 KiB page
    std::uint32_t tri_word_off{0};    // uint32 word offset within 64 KiB page
    std::uint32_t counts_and_lod{0};  // vcnt[7:0] | tcnt[15:8] | lod[23:16] | flags[31:24]
    std::uint32_t child_page_first{0}; // Global page ID start of child LOD pages (0 if leaf)
    std::uint32_t child_page_count{0}; // Number of child pages to verify resident
    std::uint32_t material_hint{0};    // Per-cluster material / displacement pattern hint
    std::uint32_t group_id{0};         // DAG simplification group ID
    std::uint32_t pad0{0};
    std::uint32_t pad1{0};
};
static_assert(sizeof(GpuClusterDesc) == 96);

struct ClusterPage {
    std::uint32_t local_page_id{0};
    std::uint32_t lod_level{0};
    std::uint32_t cluster_count{0};
    std::uint32_t vertex_count{0};
    std::uint32_t triangle_count{0};
    std::uint32_t used_bytes{0};
    bool is_root{false};
    std::vector<std::uint32_t> words; // Exactly kClusterPageWords (16384 uint32 = 65536 bytes)
};

struct CookedClusterMesh {
    std::vector<GpuClusterDesc> clusters; // Indexed [0 .. clusters.size()-1]
    std::vector<ClusterPage> pages;       // Fixed 64 KiB binary pages; root pages last & marked is_root
    std::uint32_t lod_count{0};
    std::uint32_t lod0_triangle_count{0};
    std::uint32_t lod0_cluster_count{0};
    std::uint32_t root_cluster_first{0};
    std::uint32_t root_cluster_count{0};
    std::uint32_t root_page_first{0};
    std::uint32_t root_page_count{0};
    math::Vec3 bounds_min{};
    math::Vec3 bounds_max{};
    std::uint64_t content_checksum{0};    // Deterministic FNV-1a 64-bit over all pages + clusters
};

struct ClusterCookOptions {
    std::uint32_t max_lod_levels{5};
    bool displaceable{false};
    std::uint32_t material_hint{0};
    float weld_epsilon{1e-5f};
    bool keep_uv{false}; // uv is a material, not a position on a texture: vertices that differ in it stay apart
};

// Cooks arbitrary triangle geometry into a monotonic multi-LOD Cluster-DAG packed into
// deterministic 64 KiB streaming pages with backface cones and pinned Root HLOD pages.
[[nodiscard]] CookedClusterMesh cook_cluster_dag(std::span<const GpuTriangle> triangles,
                                                 const ClusterCookOptions& opts = {});

// Deterministic binary serialization for offline cooker (editor/assetdb / sage2_cooker).
[[nodiscard]] std::vector<std::uint8_t> serialize_cooked_dag(const CookedClusterMesh& mesh);
[[nodiscard]] bool deserialize_cooked_dag(std::span<const std::uint8_t> bytes,
                                          CookedClusterMesh& out_mesh);

// High-detail procedural Asian architectural & terrain builders for the 20M+ poly M6 showcase.
[[nodiscard]] std::vector<GpuTriangle> make_pagoda_roof_tier(float width, float height,
                                                             std::uint32_t seg_u = 40,
                                                             std::uint32_t seg_v = 24);
[[nodiscard]] std::vector<GpuTriangle> make_ornate_pillar(float radius, float height,
                                                          std::uint32_t radial = 36,
                                                          std::uint32_t rings = 44);
[[nodiscard]] std::vector<GpuTriangle> make_layered_wall_section(float width, float height, float depth,
                                                                 std::uint32_t nx = 44,
                                                                 std::uint32_t ny = 32);
[[nodiscard]] std::vector<GpuTriangle> make_arched_bridge_span(float length, float width, float arch_h,
                                                               std::uint32_t seg_len = 52,
                                                               std::uint32_t seg_w = 24);
[[nodiscard]] std::vector<GpuTriangle> make_stone_lantern(float scale = 1.0f);
[[nodiscard]] std::vector<GpuTriangle> make_cliff_terrace_block(float width, float depth, float height,
                                                                std::uint32_t nx = 48,
                                                                std::uint32_t nz = 48);

} // namespace sage2::render
