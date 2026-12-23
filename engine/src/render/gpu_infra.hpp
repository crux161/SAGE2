// SPDX-License-Identifier: Apache-2.0
// M5 GPU Production Infrastructure (zero exceptions, zero RTTI, editor-agnostic):
//   - StagingRingBuffer: bounded host-coherent upload ring with serial-tracked reclamation.
//   - DeferredDestructionQueue: fence/serial-tracked GPU resource retirement queue.
//   - PipelineCacheEnvelope: hardware/UUID/FNV1a-verified VkPipelineCache binary envelope.
//   - DeviceFaultState: sticky VK_EXT_device_fault breadcrumb capture state.
#pragma once

#include <sage2/sage2_abi.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <expected>
#include <span>
#include <string>
#include <vector>

#ifdef SAGE2_WITH_GRAPHICS
#include <volk.h>
#include <vk_mem_alloc.h>
#endif

namespace sage2::render {

template<class T>
using Result = std::expected<T, Sage2Result>;

inline constexpr std::uint64_t fnv1a64(std::span<const std::uint8_t> data,
                                       std::uint64_t seed = 14695981039346656037ULL) noexcept {
    std::uint64_t h = seed;
    for (const std::uint8_t b : data) {
        h ^= b;
        h *= 1099511628211ULL;
    }
    return h;
}

// ------------------------------------------------------------------ PipelineCacheEnvelope
// Salvaged & hardened from legacy M33: validates magic, version, vendor/device/UUID, length,
// and FNV-1a checksum before ever handing opaque cache bytes to vkCreatePipelineCache.
struct PipelineCacheHeader {
    std::uint32_t magic{0x43503253u}; // "S2PC"
    std::uint32_t version{1u};
    std::uint32_t vendor_id{0u};
    std::uint32_t device_id{0u};
    std::uint8_t uuid[16]{};
    std::uint64_t payload_bytes{0u};
    std::uint64_t payload_hash{0u};
};
static_assert(sizeof(PipelineCacheHeader) == 48);

struct PipelineCacheIdentity {
    std::uint32_t vendor_id{0u};
    std::uint32_t device_id{0u};
    std::uint8_t uuid[16]{};
};

class PipelineCacheEnvelope {
public:
    static std::vector<std::uint8_t> pack(const PipelineCacheIdentity& id,
                                          std::span<const std::uint8_t> payload) {
        PipelineCacheHeader hdr{};
        hdr.vendor_id = id.vendor_id;
        hdr.device_id = id.device_id;
        std::memcpy(hdr.uuid, id.uuid, sizeof(hdr.uuid));
        hdr.payload_bytes = static_cast<std::uint64_t>(payload.size());
        hdr.payload_hash = fnv1a64(payload);

        std::vector<std::uint8_t> out(sizeof(PipelineCacheHeader) + payload.size());
        std::memcpy(out.data(), &hdr, sizeof(hdr));
        if (!payload.empty()) {
            std::memcpy(out.data() + sizeof(hdr), payload.data(), payload.size());
        }
        return out;
    }

    static Result<std::span<const std::uint8_t>> validate_and_unpack(
        const PipelineCacheIdentity& expected,
        std::span<const std::uint8_t> blob) noexcept {
        if (blob.size() < sizeof(PipelineCacheHeader)) {
            return std::unexpected(SAGE2_ERROR_BUFFER_SIZE);
        }
        PipelineCacheHeader hdr{};
        std::memcpy(&hdr, blob.data(), sizeof(hdr));
        if (hdr.magic != 0x43503253u || hdr.version != 1u) {
            return std::unexpected(SAGE2_ERROR_ABI_VERSION);
        }
        if (hdr.vendor_id != expected.vendor_id || hdr.device_id != expected.device_id ||
            std::memcmp(hdr.uuid, expected.uuid, sizeof(hdr.uuid)) != 0) {
            return std::unexpected(SAGE2_ERROR_HANDLE);
        }
        if (hdr.payload_bytes != blob.size() - sizeof(PipelineCacheHeader)) {
            return std::unexpected(SAGE2_ERROR_BUFFER_SIZE);
        }
        const auto payload = blob.subspan(sizeof(PipelineCacheHeader));
        if (fnv1a64(payload) != hdr.payload_hash) {
            return std::unexpected(SAGE2_ERROR_ARGUMENT);
        }
        return payload;
    }
};

// ------------------------------------------------------------------ StagingRingBuffer
// Bounded zero-allocation host-to-device staging ring buffer with monotonic serial reclamation.
struct StagingSlice {
    std::uint64_t offset{0};
    std::uint64_t size{0};
    std::uint8_t* mapped{nullptr};
#ifdef SAGE2_WITH_GRAPHICS
    VkBuffer buffer{VK_NULL_HANDLE};
#endif
};

class StagingRingBuffer {
public:
    StagingRingBuffer() = default;
    ~StagingRingBuffer() { shutdown(); }
    StagingRingBuffer(const StagingRingBuffer&) = delete;
    StagingRingBuffer& operator=(const StagingRingBuffer&) = delete;

    // CPU-only logical initialization (used by headless/sanitizer tests without Vulkan).
    Result<void> init_logical(std::uint64_t capacity_bytes) {
        if (capacity_bytes < 256u) return std::unexpected(SAGE2_ERROR_ARGUMENT);
        shutdown();
        capacity_ = capacity_bytes;
        cpu_backing_.assign(static_cast<std::size_t>(capacity_bytes), 0u);
        mapped_ = cpu_backing_.data();
        reset_cursors();
        return {};
    }

#ifdef SAGE2_WITH_GRAPHICS
    Result<void> init_vulkan(VmaAllocator allocator, std::uint64_t capacity_bytes) {
        if (!allocator || capacity_bytes < 256u) return std::unexpected(SAGE2_ERROR_ARGUMENT);
        shutdown();
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.size = capacity_bytes;
        bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo aci{};
        aci.usage = VMA_MEMORY_USAGE_AUTO;
        aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo info{};
        if (vmaCreateBuffer(allocator, &bci, &aci, &vk_buffer_, &vk_alloc_, &info) != VK_SUCCESS || !info.pMappedData) {
            vk_buffer_ = VK_NULL_HANDLE;
            vk_alloc_ = VK_NULL_HANDLE;
            return std::unexpected(SAGE2_ERROR_CAPACITY);
        }
        allocator_ = allocator;
        capacity_ = capacity_bytes;
        mapped_ = static_cast<std::uint8_t*>(info.pMappedData);
        reset_cursors();
        return {};
    }
#endif

    void shutdown() noexcept {
#ifdef SAGE2_WITH_GRAPHICS
        if (allocator_ && vk_buffer_) {
            vmaDestroyBuffer(allocator_, vk_buffer_, vk_alloc_);
        }
        allocator_ = nullptr;
        vk_buffer_ = VK_NULL_HANDLE;
        vk_alloc_ = VK_NULL_HANDLE;
#endif
        cpu_backing_.clear();
        mapped_ = nullptr;
        capacity_ = 0u;
        reset_cursors();
    }

    // Allocates an aligned slice without allocating heap/GPU memory or waiting on fences.
    // Returns SAGE2_ERROR_CAPACITY when the ring is saturated (caller applies backpressure).
    [[nodiscard]] Result<StagingSlice> allocate(std::uint64_t size, std::uint64_t alignment,
                                                std::uint64_t submission_serial) noexcept {
        if (capacity_ == 0u || size == 0u || size > capacity_) {
            return std::unexpected(size == 0u ? SAGE2_ERROR_ARGUMENT : SAGE2_ERROR_CAPACITY);
        }
        const std::uint64_t align = std::max<std::uint64_t>(alignment, 1u);
        if ((align & (align - 1u)) != 0u) return std::unexpected(SAGE2_ERROR_ARGUMENT);

        auto align_up = [align](std::uint64_t v) noexcept { return (v + align - 1u) & ~(align - 1u); };

        std::uint64_t offset = 0u;
        std::uint64_t new_head = 0u;
        std::uint64_t consumed = 0u;

        if (used_ == 0u) {
            head_ = tail_ = 0u;
            offset = 0u;
            new_head = size;
            consumed = size;
        } else if (head_ == tail_) {
            return std::unexpected(SAGE2_ERROR_CAPACITY); // cursors meet with bytes in flight: exactly full
        } else if (head_ > tail_) {
            const std::uint64_t aligned_head = align_up(head_);
            if (aligned_head + size <= capacity_) {
                offset = aligned_head;
                new_head = aligned_head + size;
                consumed = new_head - head_;
            } else {
                // Wrap to offset 0 if there is space before tail_.
                if (size > tail_) return std::unexpected(SAGE2_ERROR_CAPACITY);
                offset = 0u;
                new_head = size;
                consumed = (capacity_ - head_) + size;
            }
        } else {
            const std::uint64_t aligned_head = align_up(head_);
            if (aligned_head + size > tail_) return std::unexpected(SAGE2_ERROR_CAPACITY);
            offset = aligned_head;
            new_head = aligned_head + size;
            consumed = new_head - head_;
        }

        head_ = (new_head == capacity_) ? 0u : new_head;
        used_ += consumed;
        in_flight_.push_back(Reservation{submission_serial, consumed, head_});

        StagingSlice slice{};
        slice.offset = offset;
        slice.size = size;
        slice.mapped = mapped_ ? (mapped_ + offset) : nullptr;
#ifdef SAGE2_WITH_GRAPHICS
        slice.buffer = vk_buffer_;
#endif
        return slice;
    }

    // Reclaims all slices whose submission_serial <= completed_serial.
    std::uint32_t reclaim(std::uint64_t completed_serial) noexcept {
        std::uint32_t freed = 0u;
        std::size_t keep_from = 0u;
        while (keep_from < in_flight_.size() && in_flight_[keep_from].serial <= completed_serial) {
            const auto& r = in_flight_[keep_from];
            used_ = (used_ >= r.consumed) ? (used_ - r.consumed) : 0u;
            tail_ = r.end_cursor;
            ++keep_from;
            ++freed;
        }
        if (keep_from > 0u) {
            in_flight_.erase(in_flight_.begin(), in_flight_.begin() + static_cast<std::ptrdiff_t>(keep_from));
        }
        if (in_flight_.empty()) {
            head_ = tail_ = 0u;
            used_ = 0u;
        }
        return freed;
    }

#ifdef SAGE2_WITH_GRAPHICS
    VkResult flush(const StagingSlice& slice) noexcept {
        if (!allocator_ || !vk_alloc_) return VK_SUCCESS;
        return vmaFlushAllocation(allocator_, vk_alloc_, slice.offset, slice.size);
    }
#endif

    [[nodiscard]] std::uint64_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] std::uint64_t used_bytes() const noexcept { return used_; }
    [[nodiscard]] std::uint32_t pending_slices() const noexcept { return static_cast<std::uint32_t>(in_flight_.size()); }

private:
    struct Reservation {
        std::uint64_t serial{0};
        std::uint64_t consumed{0};
        std::uint64_t end_cursor{0};
    };

    void reset_cursors() noexcept {
        head_ = tail_ = used_ = 0u;
        in_flight_.clear();
    }

    std::uint64_t capacity_{0};
    std::uint64_t head_{0};
    std::uint64_t tail_{0};
    std::uint64_t used_{0};
    std::uint8_t* mapped_{nullptr};
    std::vector<std::uint8_t> cpu_backing_;
    std::vector<Reservation> in_flight_;
#ifdef SAGE2_WITH_GRAPHICS
    VmaAllocator allocator_{nullptr};
    VkBuffer vk_buffer_{VK_NULL_HANDLE};
    VmaAllocation vk_alloc_{VK_NULL_HANDLE};
#endif
};

// ------------------------------------------------------------------ DeferredDestructionQueue
// Serial-tracked GPU resource destruction queue; reclaims once fence passes completed_serial.
class DeferredDestructionQueue {
public:
    using DestroyCallback = void (*)(void* user) noexcept;

    void retire_callback(std::uint64_t serial, DestroyCallback fn, void* user) {
        if (!fn) return;
        Entry e{};
        e.kind = Kind::Callback;
        e.serial = serial;
        e.cb = fn;
        e.user = user;
        entries_.push_back(e);
    }

#ifdef SAGE2_WITH_GRAPHICS
    void retire_buffer(std::uint64_t serial, VmaAllocator alloc, VkBuffer buf, VmaAllocation mem) {
        if (!buf) return;
        Entry e{};
        e.kind = Kind::Buffer;
        e.serial = serial;
        e.allocator = alloc;
        e.buffer = buf;
        e.allocation = mem;
        entries_.push_back(e);
    }

    void retire_image(std::uint64_t serial, VkDevice dev, const VolkDeviceTable* d, VmaAllocator alloc,
                      VkImage img, VkImageView view, VmaAllocation mem) {
        if (!img && !view) return;
        Entry e{};
        e.kind = Kind::Image;
        e.serial = serial;
        e.device = dev;
        e.table = d;
        e.allocator = alloc;
        e.image = img;
        e.view = view;
        e.allocation = mem;
        entries_.push_back(e);
    }

    void retire_pipeline(std::uint64_t serial, VkDevice dev, const VolkDeviceTable* d, VkPipeline pipe) {
        if (!pipe) return;
        Entry e{};
        e.kind = Kind::Pipeline;
        e.serial = serial;
        e.device = dev;
        e.table = d;
        e.pipeline = pipe;
        entries_.push_back(e);
    }
#endif

    std::uint32_t reclaim(std::uint64_t completed_serial) noexcept {
        std::uint32_t count = 0u;
        std::size_t write = 0u;
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            if (entries_[i].serial <= completed_serial) {
                destroy_entry(entries_[i]);
                ++count;
                ++reclaimed_total_;
            } else {
                if (write != i) entries_[write] = entries_[i];
                ++write;
            }
        }
        entries_.resize(write);
        return count;
    }

    void flush_all() noexcept {
        for (auto& e : entries_) {
            destroy_entry(e);
            ++reclaimed_total_;
        }
        entries_.clear();
    }

    [[nodiscard]] std::uint32_t pending_count() const noexcept {
        return static_cast<std::uint32_t>(entries_.size());
    }
    [[nodiscard]] std::uint32_t reclaimed_total() const noexcept { return reclaimed_total_; }

private:
    enum class Kind : std::uint8_t { Callback, Buffer, Image, Pipeline };
    struct Entry {
        Kind kind{Kind::Callback};
        std::uint64_t serial{0};
        DestroyCallback cb{nullptr};
        void* user{nullptr};
#ifdef SAGE2_WITH_GRAPHICS
        VkDevice device{VK_NULL_HANDLE};
        const VolkDeviceTable* table{nullptr};
        VmaAllocator allocator{nullptr};
        VkBuffer buffer{VK_NULL_HANDLE};
        VkImage image{VK_NULL_HANDLE};
        VkImageView view{VK_NULL_HANDLE};
        VkPipeline pipeline{VK_NULL_HANDLE};
        VmaAllocation allocation{VK_NULL_HANDLE};
#endif
    };

    static void destroy_entry(const Entry& e) noexcept {
        if (e.kind == Kind::Callback) {
            if (e.cb) e.cb(e.user);
            return;
        }
#ifdef SAGE2_WITH_GRAPHICS
        if (e.kind == Kind::Buffer) {
            if (e.allocator && e.buffer) vmaDestroyBuffer(e.allocator, e.buffer, e.allocation);
        } else if (e.kind == Kind::Image) {
            if (e.device && e.table && e.view) e.table->vkDestroyImageView(e.device, e.view, nullptr);
            if (e.allocator && e.image) vmaDestroyImage(e.allocator, e.image, e.allocation);
        } else if (e.kind == Kind::Pipeline) {
            if (e.device && e.table && e.pipeline) e.table->vkDestroyPipeline(e.device, e.pipeline, nullptr);
        }
#endif
    }

    std::vector<Entry> entries_;
    std::uint32_t reclaimed_total_{0};
};

// ------------------------------------------------------------------ DeviceFaultState
// Sticky device-loss tracker with optional VK_EXT_device_fault breadcrumb query.
struct DeviceFaultState {
    bool supported{false};
    bool device_lost{false};
    std::string breadcrumb;

    void mark_lost(std::string detail) {
        device_lost = true;
        if (breadcrumb.empty()) breadcrumb = std::move(detail);
    }

#ifdef SAGE2_WITH_GRAPHICS
    void query_vk_fault(VkDevice device, const VolkDeviceTable& d) {
        device_lost = true;
        if (!supported || !device || !d.vkGetDeviceFaultInfoEXT) {
            if (breadcrumb.empty()) breadcrumb = "VK_ERROR_DEVICE_LOST (VK_EXT_device_fault unavailable)";
            return;
        }
        VkDeviceFaultCountsEXT counts{VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
        if (d.vkGetDeviceFaultInfoEXT(device, &counts, nullptr) != VK_SUCCESS) {
            breadcrumb = "VK_ERROR_DEVICE_LOST (vkGetDeviceFaultInfoEXT count query failed)";
            return;
        }
        std::vector<VkDeviceFaultAddressInfoEXT> addrs(counts.addressInfoCount);
        std::vector<VkDeviceFaultVendorInfoEXT> vendors(counts.vendorInfoCount);
        std::vector<std::uint8_t> binary(static_cast<std::size_t>(counts.vendorBinarySize));
        VkDeviceFaultInfoEXT info{VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
        info.pAddressInfos = addrs.empty() ? nullptr : addrs.data();
        info.pVendorInfos = vendors.empty() ? nullptr : vendors.data();
        info.pVendorBinaryData = binary.empty() ? nullptr : binary.data();
        if (d.vkGetDeviceFaultInfoEXT(device, &counts, &info) == VK_SUCCESS) {
            breadcrumb = std::string{"VK_EXT_device_fault: "} + info.description +
                         " (addrs=" + std::to_string(addrs.size()) +
                         ", vendor=" + std::to_string(vendors.size()) + ")";
        } else {
            breadcrumb = "VK_ERROR_DEVICE_LOST (vkGetDeviceFaultInfoEXT info query failed)";
        }
    }
#endif
};

} // namespace sage2::render
