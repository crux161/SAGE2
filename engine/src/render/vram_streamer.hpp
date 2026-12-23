// SPDX-License-Identifier: Apache-2.0
// M6 Bounded VRAM 64 KiB Page Streamer ("Deleting Vertices"), Companion SVT LRU Tile Cache,
// and Clustered Projected PBR Decal Grid (salvaged from legacy SAGE M25).
// Pure C++23, zero exceptions, zero RTTI, works both CPU-only and Vulkan 1.3+ GPU.
#pragma once

#include "cluster_dag.hpp"
#include <sage2/sage2_visbuf_abi.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace sage2::render {

inline constexpr std::uint32_t kInvalidPhysicalSlot = UINT32_MAX;

struct PageUploadOp {
    std::uint32_t virtual_page_id{0};
    std::uint32_t physical_slot{0};
    const std::uint32_t* words{nullptr}; // kClusterPageWords (16384 uint32 = 64 KiB)
};

struct VirtualPageRecord {
    Sage2AssetHandle mesh_handle{SAGE2_INVALID_ASSET};
    std::uint32_t page_id{0};
    std::uint32_t lod_level{0};
    std::uint32_t cluster_count{0};
    std::uint32_t vertex_count{0};
    std::uint32_t triangle_count{0};
    std::uint32_t used_bytes{0};
    bool is_root{false};
    std::uint32_t physical_slot{kInvalidPhysicalSlot};
    std::uint64_t last_used_frame{0};
    const std::uint32_t* words{nullptr}; // Points into stable CookedClusterMesh storage
};

// Manages fixed-size 64 KiB physical VRAM slots with pinned Root HLODs,
// GPU residency feedback stream-in, and active cold/LRU page eviction.
class VramPageStreamer {
public:
    explicit VramPageStreamer(std::uint64_t budget_bytes = 16u * 1024u * 1024u) noexcept {
        set_budget(budget_bytes);
    }

    void reset() noexcept {
        pages_.clear();
        page_table_.clear();
        free_slots_.clear();
        slot_owner_.clear();
        foci_.clear();
        pinned_root_count_ = 0u;
        resident_count_ = 0u;
        total_streamed_in_ = 0u;
        total_evicted_ = 0u;
        last_requested_count_ = 0u;
        rebuild_slot_table(slot_capacity_);
    }

    void set_budget(std::uint64_t budget_bytes) noexcept {
        const std::uint32_t desired = static_cast<std::uint32_t>(
            std::clamp<std::uint64_t>(budget_bytes / kClusterPageBytes, 8u, 4096u));
        budget_bytes_ = static_cast<std::uint64_t>(desired) * kClusterPageBytes;
        const std::uint32_t min_needed = std::max<std::uint32_t>(desired, pinned_root_count_ + 4u);
        if (min_needed == slot_capacity_ && !slot_owner_.empty()) return;

        // If shrinking, evict non-root pages occupying slots >= min_needed (or coldest excess).
        if (min_needed < slot_capacity_) {
            const std::uint32_t cur_size = static_cast<std::uint32_t>(slot_owner_.size());
            for (std::uint32_t s = min_needed; s < cur_size; ++s) {
                const std::uint32_t pid = slot_owner_[s];
                if (pid != kInvalidPhysicalSlot && !pages_[pid].is_root) {
                    evict_page_locked(pid);
                }
            }
            // If any root pages live above min_needed, keep capacity >= max_root_slot + 1.
            std::uint32_t actual_cap = min_needed;
            for (std::uint32_t s = min_needed; s < cur_size; ++s) {
                if (slot_owner_[s] != kInvalidPhysicalSlot) actual_cap = s + 1u;
            }
            slot_owner_.resize(actual_cap, kInvalidPhysicalSlot);
            slot_capacity_ = actual_cap;
            rebuild_free_list();
        } else {
            slot_capacity_ = min_needed;
            slot_owner_.resize(slot_capacity_, kInvalidPhysicalSlot);
            rebuild_free_list();
        }
        budget_bytes_ = static_cast<std::uint64_t>(slot_capacity_) * kClusterPageBytes;
    }

    // Registers all pages of a cooked Cluster-DAG mesh. Root HLOD pages are immediately
    // assigned pinned physical slots and returned as upload ops; fine pages start EVICTED
    // (or streamed on demand via GPU feedback!).
    std::uint32_t register_mesh_pages(Sage2AssetHandle mesh_handle,
                                      const CookedClusterMesh& cooked,
                                      std::vector<PageUploadOp>& out_initial_uploads) {
        const std::uint32_t base_page_id = static_cast<std::uint32_t>(pages_.size());
        pages_.reserve(pages_.size() + cooked.pages.size());
        page_table_.reserve(page_table_.size() + cooked.pages.size());

        // Ensure room for pinned root pages.
        std::uint32_t new_roots = 0u;
        for (const auto& p : cooked.pages) {
            if (p.is_root) ++new_roots;
        }
        if (pinned_root_count_ + new_roots + 4u > slot_capacity_) {
            set_budget(static_cast<std::uint64_t>(pinned_root_count_ + new_roots + 8u) * kClusterPageBytes);
        }

        for (const auto& p : cooked.pages) {
            VirtualPageRecord rec{};
            rec.mesh_handle = mesh_handle;
            rec.page_id = static_cast<std::uint32_t>(pages_.size());
            rec.lod_level = p.lod_level;
            rec.cluster_count = p.cluster_count;
            rec.vertex_count = p.vertex_count;
            rec.triangle_count = p.triangle_count;
            rec.used_bytes = p.used_bytes;
            rec.is_root = p.is_root;
            rec.physical_slot = kInvalidPhysicalSlot;
            rec.last_used_frame = 0u;
            rec.words = p.words.data();
            pages_.push_back(rec);
            page_table_.push_back(kInvalidPhysicalSlot);

            if (p.is_root) {
                const std::uint32_t slot = alloc_slot_for_page(rec.page_id, 0u, /*allow_evict=*/true);
                if (slot != kInvalidPhysicalSlot) {
                    ++pinned_root_count_;
                    out_initial_uploads.push_back({rec.page_id, slot, rec.words});
                }
            }
        }
        return base_page_id;
    }

    // Co-op multi-source streaming focus seam (ADR 0002 §6).
    void set_streaming_foci(std::span<const Sage2Vec3> foci) {
        foci_.assign(foci.begin(), foci.end());
    }
    [[nodiscard]] std::span<const Sage2Vec3> streaming_foci() const noexcept { return foci_; }

    // Processes GPU residency feedback priorities, actively evicts cold/unreferenced fine pages
    // ("deleting vertices"), and streams demanded pages into bounded 64 KiB physical VRAM slots.
    void process_feedback(std::span<const std::uint32_t> gpu_feedback_priorities,
                          std::uint64_t frame_index,
                          std::uint32_t max_uploads_per_frame,
                          std::uint32_t eviction_grace_frames,
                          std::vector<PageUploadOp>& out_uploads) {
        out_uploads.clear();
        const std::uint32_t count = static_cast<std::uint32_t>(
            std::min<std::size_t>(gpu_feedback_priorities.size(), pages_.size()));

        struct Request {
            std::uint32_t page_id;
            std::uint32_t priority;
        };
        std::vector<Request> demanded;
        demanded.reserve(64);
        std::uint32_t requested_total = 0u;

        for (std::uint32_t pid = 0; pid < count; ++pid) {
            const std::uint32_t prio = gpu_feedback_priorities[pid];
            if (prio == 0u) continue;
            ++requested_total;
            auto& p = pages_[pid];
            p.last_used_frame = frame_index;
            if (p.physical_slot == kInvalidPhysicalSlot) {
                demanded.push_back({pid, prio});
            }
        }
        last_requested_count_ = requested_total;

        // 1. Active Cold-Page Eviction ("deleting vertices" no longer visible/needed).
        if (eviction_grace_frames > 0u) {
            for (auto& p : pages_) {
                if (p.is_root || p.physical_slot == kInvalidPhysicalSlot) continue;
                if (frame_index > p.last_used_frame &&
                    (frame_index - p.last_used_frame) >= eviction_grace_frames) {
                    evict_page_locked(p.page_id);
                }
            }
        }

        // 2. Stream in highest-priority demanded pages (evicting LRU non-root pages if full).
        std::sort(demanded.begin(), demanded.end(), [](const Request& a, const Request& b) {
            if (a.priority != b.priority) return a.priority > b.priority;
            return a.page_id < b.page_id;
        });

        const std::uint32_t upload_cap = std::max(1u, max_uploads_per_frame);
        for (const auto& req : demanded) {
            if (out_uploads.size() >= upload_cap) break;
            const std::uint32_t slot = alloc_slot_for_page(req.page_id, frame_index, /*allow_evict=*/true);
            if (slot == kInvalidPhysicalSlot) break;
            out_uploads.push_back({req.page_id, slot, pages_[req.page_id].words});
        }
    }

    // Explicitly evicts all non-root pages older than grace_frames (for budget/stress tests).
    std::uint32_t evict_cold_pages(std::uint64_t frame_index, std::uint32_t grace_frames) noexcept {
        std::uint32_t evicted = 0u;
        for (auto& p : pages_) {
            if (p.is_root || p.physical_slot == kInvalidPhysicalSlot) continue;
            if (frame_index >= p.last_used_frame && (frame_index - p.last_used_frame) >= grace_frames) {
                evict_page_locked(p.page_id);
                ++evicted;
            }
        }
        return evicted;
    }

    [[nodiscard]] std::span<const std::uint32_t> page_table() const noexcept { return page_table_; }
    [[nodiscard]] std::uint32_t total_pages() const noexcept { return static_cast<std::uint32_t>(pages_.size()); }
    [[nodiscard]] std::uint32_t slot_capacity() const noexcept { return slot_capacity_; }
    [[nodiscard]] std::uint32_t resident_pages() const noexcept { return resident_count_; }
    [[nodiscard]] std::uint32_t pinned_root_pages() const noexcept { return pinned_root_count_; }
    [[nodiscard]] std::uint64_t pool_bytes() const noexcept { return budget_bytes_; }
    [[nodiscard]] std::uint64_t resident_bytes() const noexcept { return static_cast<std::uint64_t>(resident_count_) * kClusterPageBytes; }
    [[nodiscard]] std::uint64_t pages_streamed_in() const noexcept { return total_streamed_in_; }
    [[nodiscard]] std::uint64_t pages_evicted() const noexcept { return total_evicted_; }
    [[nodiscard]] std::uint32_t pages_requested_last_frame() const noexcept { return last_requested_count_; }

    void copy_page_info(std::vector<Sage2ClusterPageInfo>& out) const {
        out.clear();
        out.reserve(pages_.size());
        for (const auto& p : pages_) {
            Sage2ClusterPageInfo info{};
            info.mesh_handle = p.mesh_handle;
            info.page_id = p.page_id;
            info.lod_level = p.lod_level;
            info.cluster_count = p.cluster_count;
            info.vertex_count = p.vertex_count;
            info.triangle_count = p.triangle_count;
            info.byte_size = p.used_bytes;
            info.resident = (p.physical_slot != kInvalidPhysicalSlot) ? 1u : 0u;
            info.is_root = p.is_root ? 1u : 0u;
            info.last_used_frame = p.last_used_frame;
            out.push_back(info);
        }
    }

private:
    void rebuild_slot_table(std::uint32_t cap) {
        slot_capacity_ = std::max(8u, cap);
        budget_bytes_ = static_cast<std::uint64_t>(slot_capacity_) * kClusterPageBytes;
        slot_owner_.assign(slot_capacity_, kInvalidPhysicalSlot);
        rebuild_free_list();
    }

    void rebuild_free_list() {
        free_slots_.clear();
        free_slots_.reserve(slot_capacity_);
        // Push descending so pop_back() allocates lowest physical slots first (keeps pinned roots in 0..R-1).
        for (std::uint32_t s = slot_capacity_; s > 0u; --s) {
            if (slot_owner_[s - 1u] == kInvalidPhysicalSlot) free_slots_.push_back(s - 1u);
        }
    }

    void evict_page_locked(std::uint32_t page_id) noexcept {
        auto& p = pages_[page_id];
        if (p.physical_slot == kInvalidPhysicalSlot || p.is_root) return;
        const std::uint32_t slot = p.physical_slot;
        p.physical_slot = kInvalidPhysicalSlot;
        page_table_[page_id] = kInvalidPhysicalSlot;
        if (slot < slot_owner_.size()) {
            slot_owner_[slot] = kInvalidPhysicalSlot;
            free_slots_.push_back(slot);
        }
        if (resident_count_ > 0u) --resident_count_;
        ++total_evicted_;
    }

    std::uint32_t alloc_slot_for_page(std::uint32_t page_id, std::uint64_t frame_index, bool allow_evict) noexcept {
        if (pages_[page_id].physical_slot != kInvalidPhysicalSlot) return pages_[page_id].physical_slot;
        std::uint32_t slot = kInvalidPhysicalSlot;
        if (!free_slots_.empty()) {
            slot = free_slots_.back();
            free_slots_.pop_back();
        } else if (allow_evict) {
            // Find coldest LRU non-root page (must not have been requested on this same frame unless root).
            std::uint32_t victim = kInvalidPhysicalSlot;
            std::uint64_t oldest = UINT64_MAX;
            for (const auto& cand : pages_) {
                if (cand.is_root || cand.physical_slot == kInvalidPhysicalSlot) continue;
                if (!pages_[page_id].is_root && cand.last_used_frame == frame_index) continue;
                if (cand.last_used_frame < oldest) {
                    oldest = cand.last_used_frame;
                    victim = cand.page_id;
                }
            }
            if (victim != kInvalidPhysicalSlot) {
                evict_page_locked(victim);
                if (!free_slots_.empty()) {
                    slot = free_slots_.back();
                    free_slots_.pop_back();
                }
            }
        }
        if (slot == kInvalidPhysicalSlot) return kInvalidPhysicalSlot;

        pages_[page_id].physical_slot = slot;
        pages_[page_id].last_used_frame = frame_index;
        page_table_[page_id] = slot;
        slot_owner_[slot] = page_id;
        ++resident_count_;
        ++total_streamed_in_;
        return slot;
    }

    std::uint64_t budget_bytes_{0};
    std::uint32_t slot_capacity_{0};
    std::vector<VirtualPageRecord> pages_;
    std::vector<std::uint32_t> page_table_;
    std::vector<std::uint32_t> slot_owner_;
    std::vector<std::uint32_t> free_slots_;
    std::vector<Sage2Vec3> foci_;
    std::uint32_t pinned_root_count_{0};
    std::uint32_t resident_count_{0};
    std::uint64_t total_streamed_in_{0};
    std::uint64_t total_evicted_{0};
    std::uint32_t last_requested_count_{0};
};

// Companion Sparse Virtual Texture (SVT) LRU Tile Cache (128x128 RGBA8 = 64 KiB tiles).
class SvtTileCache {
public:
    static constexpr std::uint32_t kTileBytes = 65536u;
    static constexpr std::uint32_t kMaxVirtualTiles = 1024u;

    explicit SvtTileCache(std::uint64_t budget_bytes = 8u * 1024u * 1024u) noexcept {
        set_budget(budget_bytes);
        reset();
    }

    void reset() noexcept {
        tile_slot_.assign(kMaxVirtualTiles, kInvalidPhysicalSlot);
        tile_last_used_.assign(kMaxVirtualTiles, 0u);
        resident_ = 0u;
        evicted_ = 0u;
    }

    void set_budget(std::uint64_t budget_bytes) noexcept {
        capacity_ = static_cast<std::uint32_t>(std::clamp<std::uint64_t>(budget_bytes / kTileBytes, 16u, kMaxVirtualTiles));
    }

    void process_feedback(std::span<const std::uint32_t> tile_hits, std::uint64_t frame_index,
                          std::uint32_t grace_frames = 8u) noexcept {
        const std::uint32_t n = static_cast<std::uint32_t>(std::min<std::size_t>(tile_hits.size(), kMaxVirtualTiles));
        for (std::uint32_t tid = 0; tid < n; ++tid) {
            if (tile_hits[tid] == 0u) continue;
            tile_last_used_[tid] = frame_index;
            if (tile_slot_[tid] == kInvalidPhysicalSlot) {
                if (resident_ >= capacity_) {
                    // Evict LRU tile
                    std::uint32_t victim = kInvalidPhysicalSlot;
                    std::uint64_t oldest = UINT64_MAX;
                    for (std::uint32_t i = 0; i < kMaxVirtualTiles; ++i) {
                        if (tile_slot_[i] != kInvalidPhysicalSlot && tile_last_used_[i] < oldest) {
                            oldest = tile_last_used_[i];
                            victim = i;
                        }
                    }
                    if (victim != kInvalidPhysicalSlot) {
                        tile_slot_[victim] = kInvalidPhysicalSlot;
                        --resident_;
                        ++evicted_;
                    }
                }
                if (resident_ < capacity_) {
                    tile_slot_[tid] = resident_;
                    ++resident_;
                }
            }
        }
        // Evict cold tiles older than grace_frames
        if (grace_frames > 0u) {
            for (std::uint32_t i = 0; i < kMaxVirtualTiles; ++i) {
                if (tile_slot_[i] != kInvalidPhysicalSlot &&
                    frame_index > tile_last_used_[i] &&
                    (frame_index - tile_last_used_[i]) >= grace_frames) {
                    tile_slot_[i] = kInvalidPhysicalSlot;
                    --resident_;
                    ++evicted_;
                }
            }
        }
    }

    [[nodiscard]] std::uint32_t resident_tiles() const noexcept { return resident_; }
    [[nodiscard]] std::uint32_t evicted_tiles() const noexcept { return evicted_; }
    [[nodiscard]] std::span<const std::uint32_t> tile_table() const noexcept { return tile_slot_; }

private:
    std::uint32_t capacity_{128u};
    std::vector<std::uint32_t> tile_slot_;
    std::vector<std::uint64_t> tile_last_used_;
    std::uint32_t resident_{0};
    std::uint32_t evicted_{0};
};

// =========================================================================
// Clustered Projected PBR Decals (salvaged from legacy SAGE M25!)
// 16 x 9 screen tiles x 24 logarithmic depth slices = 3,456 view clusters.
// =========================================================================
inline constexpr std::uint32_t kDecalClustersX = 16u;
inline constexpr std::uint32_t kDecalClustersY = 9u;
inline constexpr std::uint32_t kDecalClustersZ = 24u;
inline constexpr std::uint32_t kDecalClusterTotal = kDecalClustersX * kDecalClustersY * kDecalClustersZ;
inline constexpr std::uint32_t kMaxDecalsPerCluster = 16u;
inline constexpr std::uint32_t kMaxActiveDecals = 256u;

struct alignas(16) GpuDecalRecord {
    float inv_row0[4]{};     // world -> unit-box [-0.5, 0.5]^3 row 0
    float inv_row1[4]{};     // row 1
    float inv_row2[4]{};     // row 2
    float tint_opacity[4]{}; // rgb, opacity
    float pbr_params[4]{};   // roughness, metallic, normal_strength, edge_fade
    float fade_flags[4]{};   // cos(start), cos(end), pattern_and_channels_bits, layer_mask_bits
};
static_assert(sizeof(GpuDecalRecord) == 96);

struct GpuDecalClusterHeader {
    std::uint32_t offset{0};
    std::uint32_t count{0};
};
static_assert(sizeof(GpuDecalClusterHeader) == 8);

class ClusteredDecalGrid {
public:
    void clear() noexcept { decals_.clear(); }
    bool add(const Sage2DecalDesc& d) {
        if (decals_.size() >= kMaxActiveDecals) return false;
        if (d.half_extents.x <= 1e-4f || d.half_extents.y <= 1e-4f || d.half_extents.z <= 1e-4f) return false;
        decals_.push_back(d);
        return true;
    }
    [[nodiscard]] std::uint32_t count() const noexcept { return static_cast<std::uint32_t>(decals_.size()); }
    [[nodiscard]] std::span<const Sage2DecalDesc> decals() const noexcept { return decals_; }

    // Bins all active decals into the 16x9x24 logarithmic depth cluster grid.
    // Higher priority decals win cluster overflow and blend last (exact M25 contract).
    void build(const math::Mat4& view, const math::Mat4& proj, float near_z, float far_z,
               std::vector<GpuDecalRecord>& out_records,
               std::vector<GpuDecalClusterHeader>& out_headers,
               std::vector<std::uint32_t>& out_indices) const {
        out_records.clear();
        out_headers.assign(kDecalClusterTotal, {0u, 0u});
        out_indices.clear();
        if (decals_.empty()) return;

        // Sort descending by priority so overflow keeps highest priority decals.
        std::vector<std::uint32_t> order(decals_.size());
        for (std::uint32_t i = 0; i < decals_.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) {
            return decals_[a].priority > decals_[b].priority;
        });

        const float nz = std::max(near_z, 0.05f);
        const float fz = std::max(far_z, nz + 1.0f);
        const float log_near = std::log(nz);
        const float slice_scale = static_cast<float>(kDecalClustersZ) / std::log(fz / nz);

        struct Range { std::int32_t x0, x1, y0, y1, z0, z1; bool valid; };
        std::vector<Range> ranges(order.size());
        out_records.resize(order.size());

        std::vector<std::uint32_t> cluster_counts(kDecalClusterTotal, 0u);

        for (std::size_t ri = 0; ri < order.size(); ++ri) {
            const auto& d = decals_[order[ri]];
            // Build world -> unit-box [-0.5, 0.5]^3 inverse transform.
            const float qlen = std::sqrt(d.rotation.x*d.rotation.x + d.rotation.y*d.rotation.y +
                                         d.rotation.z*d.rotation.z + d.rotation.w*d.rotation.w);
            const float invq = qlen > 1e-6f ? (1.0f / qlen) : 1.0f;
            const float qx = d.rotation.x * invq, qy = d.rotation.y * invq,
                        qz = d.rotation.z * invq, qw = d.rotation.w * invq;
            const math::Vec3 rx{1.0f - 2.0f*(qy*qy + qz*qz), 2.0f*(qx*qy + qw*qz), 2.0f*(qx*qz - qw*qy)};
            const math::Vec3 ry{2.0f*(qx*qy - qw*qz), 1.0f - 2.0f*(qx*qx + qz*qz), 2.0f*(qy*qz + qw*qx)};
            const math::Vec3 rz{2.0f*(qx*qz + qw*qy), 2.0f*(qy*qz - qw*qx), 1.0f - 2.0f*(qx*qx + qy*qy)};

            const float sx = 0.5f / d.half_extents.x;
            const float sy = 0.5f / d.half_extents.y;
            const float sz = 0.5f / d.half_extents.z;
            const math::Vec3 pos{d.position.x, d.position.y, d.position.z};

            GpuDecalRecord rec{};
            rec.inv_row0[0] = rx.x * sx; rec.inv_row0[1] = rx.y * sx; rec.inv_row0[2] = rx.z * sx;
            rec.inv_row0[3] = -math::dot(rx, pos) * sx;
            rec.inv_row1[0] = ry.x * sy; rec.inv_row1[1] = ry.y * sy; rec.inv_row1[2] = ry.z * sy;
            rec.inv_row1[3] = -math::dot(ry, pos) * sy;
            rec.inv_row2[0] = rz.x * sz; rec.inv_row2[1] = rz.y * sz; rec.inv_row2[2] = rz.z * sz;
            rec.inv_row2[3] = -math::dot(rz, pos) * sz;

            rec.tint_opacity[0] = d.tint_rgb[0]; rec.tint_opacity[1] = d.tint_rgb[1];
            rec.tint_opacity[2] = d.tint_rgb[2]; rec.tint_opacity[3] = std::clamp(d.opacity, 0.0f, 1.0f);
            rec.pbr_params[0] = std::clamp(d.roughness, 0.04f, 1.0f);
            rec.pbr_params[1] = std::clamp(d.metallic, 0.0f, 1.0f);
            rec.pbr_params[2] = std::clamp(d.normal_strength, 0.0f, 1.0f);
            rec.pbr_params[3] = std::clamp(d.edge_fade, 0.01f, 0.5f);

            const float deg2rad = 3.14159265358979323846f / 180.0f;
            rec.fade_flags[0] = std::cos(std::clamp(d.angle_fade_start_deg, 0.0f, 89.0f) * deg2rad);
            rec.fade_flags[1] = std::cos(std::clamp(d.angle_fade_end_deg, 1.0f, 90.0f) * deg2rad);
            const std::uint32_t packed_flags = (d.channel_mask & 0xFFu) | ((d.pattern_kind & 0xFFu) << 8);
            std::memcpy(&rec.fade_flags[2], &packed_flags, 4);
            std::memcpy(&rec.fade_flags[3], &d.layer_mask, 4);
            out_records[ri] = rec;

            // Project 8 OBB corners into view/clip space to find cluster AABB.
            float min_nx = 1e30f, max_nx = -1e30f, min_ny = 1e30f, max_ny = -1e30f;
            float min_vz = 1e30f, max_vz = -1e30f;
            bool any_in_front = false;
            for (int c = 0; c < 8; ++c) {
                const float sx_c = (c & 1) ? d.half_extents.x : -d.half_extents.x;
                const float sy_c = (c & 2) ? d.half_extents.y : -d.half_extents.y;
                const float sz_c = (c & 4) ? d.half_extents.z : -d.half_extents.z;
                const math::Vec3 wp = pos + rx * sx_c + ry * sy_c + rz * sz_c;
                // Column-major view transform (view * [wp, 1])
                const float vx = view.m[0]*wp.x + view.m[4]*wp.y + view.m[8]*wp.z + view.m[12];
                const float vy = view.m[1]*wp.x + view.m[5]*wp.y + view.m[9]*wp.z + view.m[13];
                const float vz = view.m[2]*wp.x + view.m[6]*wp.y + view.m[10]*wp.z + view.m[14];
                const float depth = -vz; // Right-handed camera looks down -Z
                min_vz = std::min(min_vz, depth);
                max_vz = std::max(max_vz, depth);
                if (depth > nz * 0.5f) any_in_front = true;
                const float clamped_z = -std::max(depth, nz);
                const float cx = proj.m[0]*vx + proj.m[4]*vy + proj.m[8]*clamped_z + proj.m[12];
                const float cy = proj.m[1]*vx + proj.m[5]*vy + proj.m[9]*clamped_z + proj.m[13];
                const float cw = std::max(proj.m[3]*vx + proj.m[7]*vy + proj.m[11]*clamped_z + proj.m[15], 1e-4f);
                const float ndc_x = cx / cw;
                const float ndc_y = cy / cw;
                min_nx = std::min(min_nx, ndc_x); max_nx = std::max(max_nx, ndc_x);
                min_ny = std::min(min_ny, ndc_y); max_ny = std::max(max_ny, ndc_y);
            }
            if (!any_in_front || max_vz < nz || min_vz > fz || max_nx < -1.0f || min_nx > 1.0f || max_ny < -1.0f || min_ny > 1.0f) {
                ranges[ri] = {0, 0, 0, 0, 0, 0, false};
                continue;
            }
            auto clampi = [](std::int32_t v, std::int32_t lo, std::int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); };
            const std::int32_t x0 = clampi(static_cast<std::int32_t>(std::floor((min_nx * 0.5f + 0.5f) * kDecalClustersX)), 0, static_cast<std::int32_t>(kDecalClustersX) - 1);
            const std::int32_t x1 = clampi(static_cast<std::int32_t>(std::floor((max_nx * 0.5f + 0.5f) * kDecalClustersX)), 0, static_cast<std::int32_t>(kDecalClustersX) - 1);
            const std::int32_t y0 = clampi(static_cast<std::int32_t>(std::floor((min_ny * 0.5f + 0.5f) * kDecalClustersY)), 0, static_cast<std::int32_t>(kDecalClustersY) - 1);
            const std::int32_t y1 = clampi(static_cast<std::int32_t>(std::floor((max_ny * 0.5f + 0.5f) * kDecalClustersY)), 0, static_cast<std::int32_t>(kDecalClustersY) - 1);
            const std::int32_t z0 = clampi(static_cast<std::int32_t>(std::floor((std::log(std::max(min_vz, nz)) - log_near) * slice_scale)), 0, static_cast<std::int32_t>(kDecalClustersZ) - 1);
            const std::int32_t z1 = clampi(static_cast<std::int32_t>(std::floor((std::log(std::max(max_vz, nz)) - log_near) * slice_scale)), 0, static_cast<std::int32_t>(kDecalClustersZ) - 1);
            ranges[ri] = {x0, x1, y0, y1, z0, z1, true};
            for (std::int32_t z = z0; z <= z1; ++z) {
                for (std::int32_t y = y0; y <= y1; ++y) {
                    for (std::int32_t x = x0; x <= x1; ++x) {
                        const std::uint32_t cid = static_cast<std::uint32_t>((z * kDecalClustersY + y) * kDecalClustersX + x);
                        if (cluster_counts[cid] < kMaxDecalsPerCluster) ++cluster_counts[cid];
                    }
                }
            }
        }

        std::uint32_t total_indices = 0u;
        for (std::uint32_t cid = 0; cid < kDecalClusterTotal; ++cid) {
            out_headers[cid].offset = total_indices;
            out_headers[cid].count = 0u;
            total_indices += cluster_counts[cid];
        }
        out_indices.assign(std::max(1u, total_indices), 0u);
        for (std::uint32_t ri = 0; ri < static_cast<std::uint32_t>(ranges.size()); ++ri) {
            const auto& r = ranges[ri];
            if (!r.valid) continue;
            for (std::int32_t z = r.z0; z <= r.z1; ++z) {
                for (std::int32_t y = r.y0; y <= r.y1; ++y) {
                    for (std::int32_t x = r.x0; x <= r.x1; ++x) {
                        const std::uint32_t cid = static_cast<std::uint32_t>((z * kDecalClustersY + y) * kDecalClustersX + x);
                        if (out_headers[cid].count < kMaxDecalsPerCluster) {
                            out_indices[out_headers[cid].offset + out_headers[cid].count++] = ri;
                        }
                    }
                }
            }
        }
    }

private:
    std::vector<Sage2DecalDesc> decals_;
};

} // namespace sage2::render
