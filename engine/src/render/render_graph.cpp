// SPDX-License-Identifier: Apache-2.0
// M5 Production Vulkan 1.3+ Render Graph implementation (zero exceptions, zero RTTI).
#include "render_graph.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace sage2::render {
namespace {

std::atomic<std::uint64_t> g_graph_epoch{1u};

std::uint64_t steady_now_ns() noexcept {
    const auto d = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(d).count());
}

void copy_ascii_name(char (&dst)[48], const char* src) noexcept {
    if (!src || !src[0]) src = "unnamed";
    std::size_t i = 0;
    for (; i + 1 < sizeof(dst) && src[i]; ++i) {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        dst[i] = (c >= 32 && c < 127 && c != '"' && c != '\\') ? static_cast<char>(c) : '_';
    }
    dst[i] = '\0';
}

std::uint64_t estimate_image_bytes(const GraphImageDesc& d) noexcept {
    const std::uint64_t bpp = std::max<std::uint64_t>(d.bytes_per_pixel, 1u);
    const std::uint64_t w = std::max<std::uint64_t>(d.width, 1u);
    const std::uint64_t h = std::max<std::uint64_t>(d.height, 1u);
    const std::uint64_t z = std::max<std::uint64_t>(d.depth, 1u);
    const std::uint64_t l = std::max<std::uint64_t>(d.layers, 1u);
    std::uint64_t base = w * h * z * l * bpp;
    if (d.mip_levels > 1u) base = (base * 4u) / 3u;
    return std::max<std::uint64_t>(base, 256u);
}

#ifdef SAGE2_WITH_GRAPHICS
struct VkSyncState {
    VkImageLayout layout{VK_IMAGE_LAYOUT_UNDEFINED};
    VkPipelineStageFlags2 stage{VK_PIPELINE_STAGE_2_NONE};
    VkAccessFlags2 access{0};
};

VkSyncState resolve_vk_access(GraphAccess a) noexcept {
    switch (a) {
    case GraphAccess::ComputeStorageWrite:
        return {VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    case GraphAccess::ComputeStorageReadWrite:
        return {VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    case GraphAccess::ComputeSampledRead:
        return {VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
    case GraphAccess::FragmentSampledRead:
        return {VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
    case GraphAccess::ColorAttachmentRead:
        return {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT};
    case GraphAccess::ColorAttachmentWrite:
        return {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    case GraphAccess::ColorAttachmentReadWrite:
        return {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    case GraphAccess::DepthAttachmentRead:
        return {VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT};
    case GraphAccess::DepthAttachmentWrite:
        return {VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
    case GraphAccess::DepthAttachmentReadWrite:
        return {VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
    case GraphAccess::DepthSampledComputeRead:
        return {VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
    case GraphAccess::ImageTransferSrc:
        return {VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT};
    case GraphAccess::ImageTransferDst:
        return {VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
    case GraphAccess::Present:
        return {VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_NONE, 0};
    case GraphAccess::BufferStorageRead:
        return {VK_IMAGE_LAYOUT_UNDEFINED,
                VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
    case GraphAccess::BufferStorageWrite:
        return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    case GraphAccess::BufferStorageReadWrite:
        return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    case GraphAccess::BufferUniformRead:
        return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_UNIFORM_READ_BIT};
    case GraphAccess::BufferVertexRead:
        return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT, VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT};
    case GraphAccess::BufferIndexRead:
        return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT, VK_ACCESS_2_INDEX_READ_BIT};
    case GraphAccess::BufferIndirectRead:
        return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT};
    case GraphAccess::BufferTransferSrc:
        return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT};
    case GraphAccess::BufferTransferDst:
        return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
    case GraphAccess::BufferHostRead:
        return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
    case GraphAccess::BufferHostWrite:
        return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_WRITE_BIT};
    default:
        return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, 0};
    }
}
#endif

} // namespace

std::uint64_t RenderGraph::next_epoch() noexcept {
    return g_graph_epoch.fetch_add(1u, std::memory_order_relaxed);
}

RenderGraph::RenderGraph(const RenderGraphConfig& config) : cfg_{config}, epoch_{next_epoch()} {
    cfg_.max_passes = std::clamp(cfg_.max_passes, 1u, 512u);
    cfg_.max_resources = std::clamp(cfg_.max_resources, 1u, 2048u);
    cfg_.max_uses = std::clamp(cfg_.max_uses, 1u, 16384u);
    cfg_.max_physical = std::clamp(cfg_.max_physical, 1u, 2048u);
    physical_.resize(cfg_.max_physical);
    explicit_edges_.resize(static_cast<std::size_t>(cfg_.max_passes) * cfg_.max_passes, 0u);
    edges_.resize(static_cast<std::size_t>(cfg_.max_passes) * cfg_.max_passes, 0u);
}

RenderGraph::~RenderGraph() {
    for (std::uint32_t i = 0; i < physical_.size(); ++i) {
        if (physical_[i].occupied) drop_physical(i);
    }
}

#ifdef SAGE2_WITH_GRAPHICS
void RenderGraph::attach_vulkan(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator,
                                float timestamp_period_ns) noexcept {
    vk_device_ = device;
    vk_d_ = d;
    vk_allocator_ = allocator;
    timestamp_period_ns_ = timestamp_period_ns > 0.0f ? timestamp_period_ns : 1.0f;
}

void RenderGraph::detach_vulkan() noexcept {
    for (std::uint32_t i = 0; i < physical_.size(); ++i) {
        if (physical_[i].occupied) drop_physical(i);
    }
    vk_device_ = VK_NULL_HANDLE;
    vk_d_ = nullptr;
    vk_allocator_ = nullptr;
}
#endif

GraphResourceId RenderGraph::make_resource_id(std::uint32_t index) const noexcept {
    return (epoch_ << 16) | static_cast<std::uint64_t>(index & 0x7FFFu);
}

GraphPassId RenderGraph::make_pass_id(std::uint32_t index) const noexcept {
    return (epoch_ << 16) | (1ull << 15) | static_cast<std::uint64_t>(index & 0x7FFFu);
}

std::uint32_t RenderGraph::resolve_id(std::uint64_t id, bool expect_pass) const noexcept {
    if (id == 0u) return kNoSlot;
    if ((id >> 16) != epoch_) return kNoSlot;
    const bool is_pass = ((id >> 15) & 1u) != 0u;
    if (is_pass != expect_pass) return kNoSlot;
    const std::uint32_t idx = static_cast<std::uint32_t>(id & 0x7FFFu);
    const std::size_t limit = expect_pass ? passes_.size() : resources_.size();
    return idx < limit ? idx : kNoSlot;
}

Sage2Result RenderGraph::fail(Sage2Result code, std::string msg) noexcept {
    error_ = std::move(msg);
    return code;
}

void RenderGraph::drop_physical(std::uint32_t slot_index) noexcept {
    auto& p = physical_[slot_index];
    if (!p.occupied) return;
#ifdef SAGE2_WITH_GRAPHICS
    if (p.kind == GraphResourceKind::Image) {
        if (vk_device_ && vk_d_ && p.native_view) {
            vk_d_->vkDestroyImageView(vk_device_, reinterpret_cast<VkImageView>(p.native_view), nullptr);
        }
        if (vk_allocator_ && p.native_handle) {
            vmaDestroyImage(vk_allocator_, reinterpret_cast<VkImage>(p.native_handle), p.vma_alloc);
        }
    } else {
        if (vk_allocator_ && p.native_handle) {
            vmaDestroyBuffer(vk_allocator_, reinterpret_cast<VkBuffer>(p.native_handle), p.vma_alloc);
        }
    }
#endif
    p = {};
}

Sage2Result RenderGraph::reset() noexcept {
    if (executing_) return fail(SAGE2_ERROR_THREAD, "cannot reset RenderGraph while executing");
    epoch_ = next_epoch();
    compiled_ = false;
    resources_.clear();
    passes_.clear();
    uses_.clear();
    order_.clear();
    barriers_.clear();
    pass_timings_.clear();
    std::fill(explicit_edges_.begin(), explicit_edges_.end(), 0u);
    error_.clear();
    stats_ = {};
    return SAGE2_OK;
}

Sage2Result RenderGraph::trim(std::uint64_t completed_serial) noexcept {
    if (executing_) return fail(SAGE2_ERROR_THREAD, "cannot trim RenderGraph while executing");
    if (!resources_.empty() || !passes_.empty()) {
        return fail(SAGE2_ERROR_ARGUMENT, "reset RenderGraph before trimming physical pool");
    }
    for (std::uint32_t i = 0; i < physical_.size(); ++i) {
        if (physical_[i].occupied && physical_[i].last_serial <= completed_serial) {
            drop_physical(i);
        }
    }
    return SAGE2_OK;
}

GraphResourceId RenderGraph::create_image(const char* name, const GraphImageDesc& desc, std::uint32_t flags) {
    if (compiled_ || executing_ || resources_.size() >= cfg_.max_resources || desc.width == 0 || desc.height == 0) {
        return kInvalidGraphResource;
    }
    ResourceNode r{};
    copy_ascii_name(r.name, name);
    r.kind = GraphResourceKind::Image;
    r.flags = flags;
    r.img_desc = desc;
    r.estimated_bytes = estimate_image_bytes(desc);
    const auto idx = static_cast<std::uint32_t>(resources_.size());
    resources_.push_back(r);
    return make_resource_id(idx);
}

GraphResourceId RenderGraph::create_buffer(const char* name, const GraphBufferDesc& desc, std::uint32_t flags) {
    if (compiled_ || executing_ || resources_.size() >= cfg_.max_resources || desc.size_bytes == 0) {
        return kInvalidGraphResource;
    }
    ResourceNode r{};
    copy_ascii_name(r.name, name);
    r.kind = GraphResourceKind::Buffer;
    r.flags = flags;
    r.buf_desc = desc;
    r.estimated_bytes = desc.size_bytes;
    const auto idx = static_cast<std::uint32_t>(resources_.size());
    resources_.push_back(r);
    return make_resource_id(idx);
}

GraphResourceId RenderGraph::import_image(const char* name, const GraphImageDesc& desc,
                                          std::uint64_t native_image, std::uint64_t native_view,
                                          GraphAccess initial_access, bool defined) {
    if (compiled_ || executing_ || resources_.size() >= cfg_.max_resources || native_image == 0u ||
        desc.width == 0 || desc.height == 0) {
        return kInvalidGraphResource;
    }
    for (const auto& existing : resources_) {
        if (existing.imported && existing.kind == GraphResourceKind::Image && existing.native_handle == native_image) {
            (void)fail(SAGE2_ERROR_ALREADY_EXISTS, "duplicate image import aliases an existing resource");
            return kInvalidGraphResource;
        }
    }
    ResourceNode r{};
    copy_ascii_name(r.name, name);
    r.kind = GraphResourceKind::Image;
    r.flags = kGraphPersistent;
    r.imported = true;
    r.initially_defined = defined;
    r.initial_access = initial_access;
    r.img_desc = desc;
    r.estimated_bytes = estimate_image_bytes(desc);
    r.native_handle = native_image;
    r.native_view = native_view;
    const auto idx = static_cast<std::uint32_t>(resources_.size());
    resources_.push_back(r);
    return make_resource_id(idx);
}

GraphResourceId RenderGraph::import_buffer(const char* name, const GraphBufferDesc& desc,
                                           std::uint64_t native_buffer,
                                           GraphAccess initial_access, bool defined) {
    if (compiled_ || executing_ || resources_.size() >= cfg_.max_resources || native_buffer == 0u ||
        desc.size_bytes == 0) {
        return kInvalidGraphResource;
    }
    for (const auto& existing : resources_) {
        if (existing.imported && existing.kind == GraphResourceKind::Buffer && existing.native_handle == native_buffer) {
            (void)fail(SAGE2_ERROR_ALREADY_EXISTS, "duplicate buffer import aliases an existing resource");
            return kInvalidGraphResource;
        }
    }
    ResourceNode r{};
    copy_ascii_name(r.name, name);
    r.kind = GraphResourceKind::Buffer;
    r.flags = kGraphPersistent;
    r.imported = true;
    r.initially_defined = defined;
    r.initial_access = initial_access;
    r.buf_desc = desc;
    r.estimated_bytes = desc.size_bytes;
    r.native_handle = native_buffer;
    const auto idx = static_cast<std::uint32_t>(resources_.size());
    resources_.push_back(r);
    return make_resource_id(idx);
}

Sage2Result RenderGraph::bind_imports(std::span<const GraphImportBinding> bindings) noexcept {
    if (executing_) return fail(SAGE2_ERROR_THREAD, "cannot rebind imports while executing");
    if (bindings.empty()) return SAGE2_OK;

    // Validate batch atomically before mutating any resource binding.
    std::vector<std::uint64_t> final_handles(resources_.size(), 0u);
    std::vector<bool> touched(resources_.size(), false);
    for (std::size_t i = 0; i < resources_.size(); ++i) {
        if (resources_[i].imported) final_handles[i] = resources_[i].native_handle;
    }

    for (const auto& b : bindings) {
        const std::uint32_t idx = resolve_id(b.resource, false);
        if (idx == kNoSlot || !resources_[idx].imported || b.native_handle == 0u) {
            return fail(SAGE2_ERROR_HANDLE, "invalid import binding handle");
        }
        if (b.defined && b.initial_access == GraphAccess::Undefined) {
            return fail(SAGE2_ERROR_ARGUMENT, "defined import binding requires explicit initial_access");
        }
        if (touched[idx]) {
            return fail(SAGE2_ERROR_ARGUMENT, "duplicate resource in bind_imports batch");
        }
        touched[idx] = true;
        final_handles[idx] = b.native_handle;
    }

    // Check final mapping for aliasing between any two imported resources of the same kind.
    for (std::size_t i = 0; i < resources_.size(); ++i) {
        if (!resources_[i].imported) continue;
        for (std::size_t j = 0; j < i; ++j) {
            if (!resources_[j].imported || resources_[i].kind != resources_[j].kind) continue;
            if (final_handles[i] != 0u && final_handles[i] == final_handles[j]) {
                return fail(SAGE2_ERROR_ARGUMENT, "bind_imports batch would alias two logical imports");
            }
        }
    }

    // Commit atomically.
    for (const auto& b : bindings) {
        const std::uint32_t idx = resolve_id(b.resource, false);
        auto& r = resources_[idx];
        r.native_handle = b.native_handle;
        r.native_view = b.native_view;
        r.initial_access = b.initial_access;
        r.initially_defined = b.defined;
    }
    return SAGE2_OK;
}

GraphPassId RenderGraph::add_pass(const char* name, GraphPassKind kind, GraphQueueKind queue,
                                  GraphPassRecordFn record, void* user_data) {
    if (compiled_ || executing_ || passes_.size() >= cfg_.max_passes) return kInvalidGraphPass;
    PassNode p{};
    copy_ascii_name(p.name, name);
    p.kind = kind;
    p.requested_queue = queue;
    p.actual_queue = GraphQueueKind::Graphics;
    if (queue == GraphQueueKind::AsyncCompute && cfg_.has_async_compute_queue) {
        p.actual_queue = GraphQueueKind::AsyncCompute;
    } else if (queue == GraphQueueKind::Transfer && cfg_.has_dedicated_transfer_queue) {
        p.actual_queue = GraphQueueKind::Transfer;
    }
    p.record = record;
    p.user_data = user_data;
    const auto idx = static_cast<std::uint32_t>(passes_.size());
    passes_.push_back(p);
    return make_pass_id(idx);
}

Sage2Result RenderGraph::use(GraphPassId pass, GraphResourceId resource,
                             GraphAccess access, std::uint32_t use_flags) {
    if (compiled_ || executing_) return fail(SAGE2_ERROR_ARGUMENT, "cannot declare uses on compiled/executing graph");
    const std::uint32_t pi = resolve_id(pass, true);
    const std::uint32_t ri = resolve_id(resource, false);
    if (pi == kNoSlot || ri == kNoSlot) return fail(SAGE2_ERROR_HANDLE, "invalid pass or resource handle in use()");
    if (access == GraphAccess::Undefined) return fail(SAGE2_ERROR_ARGUMENT, "use() requires non-Undefined access");
    if (uses_.size() >= cfg_.max_uses) return fail(SAGE2_ERROR_CAPACITY, "max_uses exceeded");

    const auto& r = resources_[ri];
    if (r.kind == GraphResourceKind::Image && !is_image_access(access)) {
        return fail(SAGE2_ERROR_ASSET_TYPE, "buffer access used on image resource");
    }
    if (r.kind == GraphResourceKind::Buffer && !is_buffer_access(access)) {
        return fail(SAGE2_ERROR_ASSET_TYPE, "image access used on buffer resource");
    }

    for (const auto& existing : uses_) {
        if (existing.pass == pi && existing.resource == ri) {
            return fail(SAGE2_ERROR_ALREADY_EXISTS, std::string{"duplicate resource use in pass "} + passes_[pi].name);
        }
    }
    uses_.push_back(UseNode{pi, ri, access, use_flags});
    return SAGE2_OK;
}

Sage2Result RenderGraph::add_dependency(GraphPassId after, GraphPassId before) {
    if (compiled_ || executing_) return fail(SAGE2_ERROR_ARGUMENT, "cannot add dependencies after compile");
    const std::uint32_t a = resolve_id(after, true);
    const std::uint32_t b = resolve_id(before, true);
    if (a == kNoSlot || b == kNoSlot || a == b) return fail(SAGE2_ERROR_HANDLE, "invalid pass dependency handles");
    explicit_edges_[static_cast<std::size_t>(b) * cfg_.max_passes + a] = 1u;
    return SAGE2_OK;
}

Sage2Result RenderGraph::export_resource(GraphResourceId resource, GraphAccess final_access) {
    if (compiled_ || executing_) return fail(SAGE2_ERROR_ARGUMENT, "cannot export after compile");
    const std::uint32_t ri = resolve_id(resource, false);
    if (ri == kNoSlot || final_access == GraphAccess::Undefined) return fail(SAGE2_ERROR_HANDLE, "invalid export");
    auto& r = resources_[ri];
    if (r.kind == GraphResourceKind::Image && !is_image_access(final_access)) return fail(SAGE2_ERROR_ASSET_TYPE, "bad image export");
    if (r.kind == GraphResourceKind::Buffer && !is_buffer_access(final_access)) return fail(SAGE2_ERROR_ASSET_TYPE, "bad buffer export");
    r.flags |= kGraphExport;
    r.final_access = final_access;
    return SAGE2_OK;
}

Sage2Result RenderGraph::set_external_contract(GraphPassId pass, GraphQueueKind actual_queue) {
    if (compiled_ || executing_) return fail(SAGE2_ERROR_ARGUMENT, "cannot set external contract after compile");
    const std::uint32_t pi = resolve_id(pass, true);
    if (pi == kNoSlot || passes_[pi].kind != GraphPassKind::External) {
        return fail(SAGE2_ERROR_HANDLE, "invalid external pass handle");
    }
    if (actual_queue != GraphQueueKind::Graphics) {
        return fail(SAGE2_ERROR_ARGUMENT, "external passes currently require Graphics queue ownership");
    }
    passes_[pi].external_contract = true;
    return SAGE2_OK;
}

Sage2Result RenderGraph::acknowledge_external() noexcept {
    if (!executing_ || current_pass_ == kNoSlot || passes_[current_pass_].kind != GraphPassKind::External) {
        return fail(SAGE2_ERROR_ARGUMENT, "acknowledge_external() outside External pass callback");
    }
    external_ack_ = true;
    return SAGE2_OK;
}

bool RenderGraph::compatible_physical(const PhysicalSlot& slot, const ResourceNode& res) noexcept {
    if (slot.kind != res.kind) return false;
    if (res.kind == GraphResourceKind::Image) {
        const auto& a = slot.img_desc;
        const auto& b = res.img_desc;
        return a.width == b.width && a.height == b.height && a.depth == b.depth &&
               a.layers == b.layers && a.mip_levels == b.mip_levels &&
               a.vk_format == b.vk_format && a.vk_usage == b.vk_usage && a.vk_aspect == b.vk_aspect;
    }
    return slot.buf_desc.size_bytes == res.buf_desc.size_bytes &&
           slot.buf_desc.vk_usage == res.buf_desc.vk_usage &&
           slot.buf_desc.host_visible == res.buf_desc.host_visible;
}

Sage2Result RenderGraph::allocate_physical(std::uint64_t completed_serial) {
    std::uint64_t logical_bytes = 0u;
    std::uint64_t active_physical_bytes = 0u;
    std::vector<bool> slot_used_this_frame(physical_.size(), false);

    // Count existing pool commitment.
    std::uint64_t pool_bytes = 0u;
    for (const auto& p : physical_) {
        if (p.occupied) pool_bytes += p.bytes;
    }

    for (std::uint32_t i = 0; i < resources_.size(); ++i) {
        auto& r = resources_[i];
        if (r.first_pass == kNoSlot) continue;
        logical_bytes += r.estimated_bytes;
        if (r.imported) continue;

        std::uint32_t chosen = kNoSlot;
        std::uint32_t empty = kNoSlot;

        for (std::uint32_t j = 0; j < physical_.size(); ++j) {
            const auto& p = physical_[j];
            if (!p.occupied) {
                if (empty == kNoSlot) empty = j;
                continue;
            }
            if (p.last_serial > completed_serial || !compatible_physical(p, r)) continue;

            // Check interval non-overlap against all prior resources assigned to slot j.
            bool conflict = false;
            for (std::uint32_t k = 0; k < i; ++k) {
                const auto& other = resources_[k];
                if (other.imported || other.physical_slot != j) continue;
                const bool either_persistent = ((r.flags | other.flags) & kGraphPersistent) != 0u;
                const bool overlaps = !(r.last_pass < other.first_pass || other.last_pass < r.first_pass);
                if (either_persistent || overlaps) {
                    conflict = true;
                    break;
                }
            }
            if (!conflict) {
                chosen = j;
                if (slot_used_this_frame[j]) {
                    ++stats_.aliased_reuses;
                }
                break;
            }
        }

        if (chosen == kNoSlot) {
            if (r.estimated_bytes > cfg_.memory_budget_bytes) {
                return fail(SAGE2_ERROR_CAPACITY, "single graph resource exceeds memory budget");
            }
            // Evict idle unused pool entries if needed.
            if (empty == kNoSlot || pool_bytes + r.estimated_bytes > cfg_.memory_budget_bytes) {
                for (std::uint32_t j = 0; j < physical_.size(); ++j) {
                    if (!physical_[j].occupied || slot_used_this_frame[j] ||
                        physical_[j].last_serial > completed_serial) {
                        continue;
                    }
                    pool_bytes -= physical_[j].bytes;
                    drop_physical(j);
                    if (empty == kNoSlot) empty = j;
                    if (pool_bytes + r.estimated_bytes <= cfg_.memory_budget_bytes) break;
                }
            }
            if (empty == kNoSlot || pool_bytes + r.estimated_bytes > cfg_.memory_budget_bytes) {
                return fail(SAGE2_ERROR_CAPACITY, "RenderGraph physical pool budget exhausted");
            }

            chosen = empty;
            auto& p = physical_[chosen];
            p = {};
            p.occupied = true;
            p.kind = r.kind;
            p.img_desc = r.img_desc;
            p.buf_desc = r.buf_desc;
            p.bytes = r.estimated_bytes;

#ifdef SAGE2_WITH_GRAPHICS
            if (vk_device_ && vk_d_ && vk_allocator_) {
                if (r.kind == GraphResourceKind::Image) {
                    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
                    ici.imageType = r.img_desc.depth > 1u ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
                    ici.format = static_cast<VkFormat>(r.img_desc.vk_format);
                    ici.extent = {r.img_desc.width, r.img_desc.height, std::max(1u, r.img_desc.depth)};
                    ici.mipLevels = std::max(1u, r.img_desc.mip_levels);
                    ici.arrayLayers = std::max(1u, r.img_desc.layers);
                    ici.samples = VK_SAMPLE_COUNT_1_BIT;
                    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
                    ici.usage = static_cast<VkImageUsageFlags>(r.img_desc.vk_usage);
                    VmaAllocationCreateInfo aci{};
                    aci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
                    VkImage img = VK_NULL_HANDLE;
                    VmaAllocation mem = VK_NULL_HANDLE;
                    if (vmaCreateImage(vk_allocator_, &ici, &aci, &img, &mem, nullptr) != VK_SUCCESS) {
                        p = {};
                        return fail(SAGE2_ERROR_CAPACITY, std::string{"VMA image alloc failed for "} + r.name);
                    }
                    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                    vci.image = img;
                    vci.viewType = r.img_desc.depth > 1u ? VK_IMAGE_VIEW_TYPE_3D
                                 : (r.img_desc.layers > 1u ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D);
                    vci.format = ici.format;
                    vci.subresourceRange = {static_cast<VkImageAspectFlags>(r.img_desc.vk_aspect),
                                            0u, ici.mipLevels, 0u, ici.arrayLayers};
                    VkImageView view = VK_NULL_HANDLE;
                    if (vk_d_->vkCreateImageView(vk_device_, &vci, nullptr, &view) != VK_SUCCESS) {
                        vmaDestroyImage(vk_allocator_, img, mem);
                        p = {};
                        return fail(SAGE2_ERROR_CAPACITY, std::string{"VkImageView create failed for "} + r.name);
                    }
                    p.native_handle = reinterpret_cast<std::uint64_t>(img);
                    p.native_view = reinterpret_cast<std::uint64_t>(view);
                    p.vma_alloc = mem;
                } else {
                    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
                    bci.size = r.buf_desc.size_bytes;
                    bci.usage = static_cast<VkBufferUsageFlags>(r.buf_desc.vk_usage);
                    VmaAllocationCreateInfo aci{};
                    aci.usage = VMA_MEMORY_USAGE_AUTO;
                    if (r.buf_desc.host_visible) {
                        aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
                    }
                    VkBuffer buf = VK_NULL_HANDLE;
                    VmaAllocation mem = VK_NULL_HANDLE;
                    if (vmaCreateBuffer(vk_allocator_, &bci, &aci, &buf, &mem, nullptr) != VK_SUCCESS) {
                        p = {};
                        return fail(SAGE2_ERROR_CAPACITY, std::string{"VMA buffer alloc failed for "} + r.name);
                    }
                    p.native_handle = reinterpret_cast<std::uint64_t>(buf);
                    p.vma_alloc = mem;
                }
            } else
#endif
            {
                // Logical non-Vulkan handle for CPU tests.
                p.native_handle = 0x10000000ull + chosen + 1u;
            }
            pool_bytes += p.bytes;
        }

        r.physical_slot = chosen;
        r.native_handle = physical_[chosen].native_handle;
        r.native_view = physical_[chosen].native_view;
        if (!slot_used_this_frame[chosen]) {
            slot_used_this_frame[chosen] = true;
            active_physical_bytes += physical_[chosen].bytes;
            ++stats_.physical_slots;
        }
    }

    // Imported resources contribute equally to logical and physical totals so bytes_saved reflects transient aliasing only.
    for (const auto& r : resources_) {
        if (r.first_pass != kNoSlot && r.imported) {
            active_physical_bytes += r.estimated_bytes;
        }
    }
    stats_.logical_bytes = logical_bytes;
    stats_.physical_bytes = active_physical_bytes;
    stats_.bytes_saved = logical_bytes > active_physical_bytes ? (logical_bytes - active_physical_bytes) : 0u;
    return SAGE2_OK;
}

Sage2Result RenderGraph::compile(std::uint64_t completed_serial) {
    if (executing_) return fail(SAGE2_ERROR_THREAD, "cannot compile while executing");
    if (compiled_) return SAGE2_OK;

    const std::uint64_t t0 = steady_now_ns();
    error_.clear();
    stats_ = {};
    order_.clear();
    barriers_.clear();
    pass_timings_.clear();

    const std::size_t np = passes_.size();
    const std::size_t nr = resources_.size();
    edges_ = explicit_edges_;

    std::vector<std::uint32_t> last_writer(nr, kNoSlot);
    std::vector<bool> defined(nr, false);
    std::vector<std::uint8_t> readers(nr * std::max<std::size_t>(np, 1u), 0u);

    for (std::size_t i = 0; i < nr; ++i) {
        auto& r = resources_[i];
        r.first_pass = kNoSlot;
        r.last_pass = 0;
        r.physical_slot = kNoSlot;
        defined[i] = r.initially_defined;
        if (r.initially_defined && r.initial_access == GraphAccess::Undefined) {
            return fail(SAGE2_ERROR_ARGUMENT, std::string{r.name} + ": defined import requires explicit initial_access");
        }
    }

    auto add_edge = [&](std::uint32_t from, std::uint32_t to) {
        if (from != kNoSlot && from != to) {
            edges_[static_cast<std::size_t>(from) * cfg_.max_passes + to] = 1u;
        }
    };

    for (std::uint32_t pi = 0; pi < np; ++pi) {
        const auto& p = passes_[pi];
        if (p.kind == GraphPassKind::External && (!p.external_contract || !p.record)) {
            return fail(SAGE2_ERROR_ARGUMENT, std::string{p.name} + ": external pass requires contract and callback");
        }
        for (const auto& u : uses_) {
            if (u.pass != pi) continue;
            const bool reads = is_read_access(u.access);
            const bool writes = is_write_access(u.access);
            if ((u.flags & kGraphUseLoadOpLoad) != 0u) {
                ++stats_.load_continuations;
            }
            if (reads) {
                if (!defined[u.resource]) {
                    return fail(SAGE2_ERROR_ARGUMENT,
                                std::string{p.name} + " reads undefined or discarded resource " + resources_[u.resource].name);
                }
                // RAW edge from last writer.
                add_edge(last_writer[u.resource], pi);
            }
            if (writes) {
                // WAW edge from last writer + WAR edges from all intervening readers.
                add_edge(last_writer[u.resource], pi);
                for (std::uint32_t k = 0; k < np; ++k) {
                    if (readers[static_cast<std::size_t>(u.resource) * np + k]) {
                        add_edge(k, pi);
                        readers[static_cast<std::size_t>(u.resource) * np + k] = 0u;
                    }
                }
                last_writer[u.resource] = pi;
                defined[u.resource] = (u.flags & kGraphUseDiscardAfter) == 0u;
            } else if (reads) {
                readers[static_cast<std::size_t>(u.resource) * np + pi] = 1u;
            }
        }
    }

    for (std::size_t i = 0; i < nr; ++i) {
        if ((resources_[i].flags & kGraphExport) != 0u && !defined[i]) {
            return fail(SAGE2_ERROR_ARGUMENT, std::string{"cannot export undefined/discarded resource "} + resources_[i].name);
        }
    }

    // Kahn stable topological sort + cycle detection.
    std::vector<std::uint32_t> indegree(np, 0u);
    for (std::size_t i = 0; i < np; ++i) {
        for (std::size_t j = 0; j < np; ++j) {
            if (edges_[i * cfg_.max_passes + j]) {
                ++indegree[j];
                ++stats_.dependency_count;
            }
        }
    }

    order_.reserve(np);
    for (std::size_t pos = 0; pos < np; ++pos) {
        std::uint32_t next = kNoSlot;
        for (std::uint32_t i = 0; i < np; ++i) {
            if (indegree[i] == 0u) {
                next = i;
                break;
            }
        }
        if (next == kNoSlot) {
            return fail(SAGE2_ERROR_ARGUMENT, "RenderGraph dependency cycle detected");
        }
        order_.push_back(next);
        indegree[next] = kNoSlot;
        for (std::uint32_t j = 0; j < np; ++j) {
            if (edges_[static_cast<std::size_t>(next) * cfg_.max_passes + j]) {
                --indegree[j];
            }
        }
        for (const auto& u : uses_) {
            if (u.pass != next) continue;
            auto& r = resources_[u.resource];
            if (r.first_pass == kNoSlot) r.first_pass = static_cast<std::uint32_t>(pos);
            r.last_pass = static_cast<std::uint32_t>(pos);
        }
    }

    // Extend persistent & exported lifetimes across the full frame end.
    for (auto& r : resources_) {
        if (r.first_pass == kNoSlot) continue;
        if ((r.flags & kGraphPersistent) != 0u) {
            r.first_pass = 0u;
            r.last_pass = np > 0 ? static_cast<std::uint32_t>(np - 1u) : 0u;
        } else if ((r.flags & kGraphExport) != 0u && np > 0) {
            r.last_pass = static_cast<std::uint32_t>(np - 1u);
        }
    }

    // Allocate / alias physical transient slots.
    if (const Sage2Result ar = allocate_physical(completed_serial); ar != SAGE2_OK) {
        return ar;
    }

    // Derive exact per-pass Sync2 barrier transitions (eliding redundant read-after-read).
    std::vector<GraphAccess> cur_state(nr, GraphAccess::Undefined);
    for (std::size_t i = 0; i < nr; ++i) {
        cur_state[i] = resources_[i].imported ? resources_[i].initial_access : GraphAccess::Undefined;
    }
    // The last use of each piece of memory so far. Several transients may take turns with it, and a new one starts out
    // Undefined, which says nothing about whoever is still busy there.
    std::vector<GraphAccess> memory_state(physical_.size(), GraphAccess::Undefined);

    pass_timings_.resize(np);
    for (std::uint32_t pos = 0; pos < np; ++pos) {
        const std::uint32_t pi = order_[pos];
        auto& pt = pass_timings_[pos];
        std::memcpy(pt.name, passes_[pi].name, sizeof(pt.name));
        pt.queue_kind = static_cast<std::uint32_t>(passes_[pi].actual_queue);
        pt.barrier_count = 0u;

        for (const auto& u : uses_) {
            if (u.pass != pi) continue;
            const GraphAccess prev = cur_state[u.resource];
            const GraphAccess next = u.access;
            const std::uint32_t slot = resources_[u.resource].imported ? kNoSlot : resources_[u.resource].physical_slot;
            const GraphAccess handed_over = slot != kNoSlot && prev == GraphAccess::Undefined ? memory_state[slot] : GraphAccess::Undefined;
            if (slot != kNoSlot) memory_state[slot] = next;
            const bool need_barrier = (prev != next) || is_write_access(prev) || is_write_access(next);
            if (need_barrier) {
                barriers_.push_back(GraphBarrierDesc{pos, u.resource, prev, next, handed_over});
                ++pt.barrier_count;
            }
            cur_state[u.resource] = next;
        }
    }

    // Final export transitions (pass_order_index = UINT32_MAX).
    for (std::uint32_t ri = 0; ri < nr; ++ri) {
        const auto& r = resources_[ri];
        if ((r.flags & kGraphExport) == 0u || r.final_access == GraphAccess::Undefined) continue;
        const GraphAccess prev = cur_state[ri];
        if (prev != r.final_access || is_write_access(prev)) {
            barriers_.push_back(GraphBarrierDesc{UINT32_MAX, ri, prev, r.final_access});
            cur_state[ri] = r.final_access;
        }
    }

    stats_.pass_count = static_cast<std::uint32_t>(np);
    stats_.resource_count = static_cast<std::uint32_t>(nr);
    stats_.barrier_count = static_cast<std::uint32_t>(barriers_.size());
    stats_.compile_ns = steady_now_ns() - t0;
    compiled_ = true;
    return SAGE2_OK;
}

#ifdef SAGE2_WITH_GRAPHICS
void RenderGraph::emit_vk_barriers(VkCommandBuffer cmd, std::span<const GraphBarrierDesc> batch) const noexcept {
    if (!vk_d_ || !cmd || batch.empty()) return;
    std::vector<VkImageMemoryBarrier2> img_b;
    std::vector<VkBufferMemoryBarrier2> buf_b;
    img_b.reserve(batch.size());
    buf_b.reserve(batch.size());

    for (const auto& b : batch) {
        const auto& r = resources_[b.resource_index];
        VkSyncState src = resolve_vk_access(b.before);
        if (b.handed_over != GraphAccess::Undefined) { // wait for the last owner of the memory; the layout stays undefined, so its contents go
            const VkSyncState last = resolve_vk_access(b.handed_over);
            src.stage = last.stage; src.access = last.access;
        }
        const VkSyncState dst = resolve_vk_access(b.after);
        if (r.kind == GraphResourceKind::Image) {
            if (!r.native_handle) continue;
            VkImageMemoryBarrier2 imb{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
            VkPipelineStageFlags2 src_stage = src.stage;
            if (src_stage == 0) {
                if ((b.before == GraphAccess::Undefined || b.before == GraphAccess::Present) &&
                    (dst.stage & VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT) != 0) {
                    src_stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
                } else {
                    src_stage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
                }
            }
            imb.srcStageMask = src_stage;
            imb.srcAccessMask = src.access;
            imb.dstStageMask = dst.stage == 0 ? VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT : dst.stage;
            imb.dstAccessMask = dst.access;
            imb.oldLayout = src.layout;
            imb.newLayout = dst.layout;
            imb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imb.image = reinterpret_cast<VkImage>(r.native_handle);
            imb.subresourceRange = {static_cast<VkImageAspectFlags>(r.img_desc.vk_aspect),
                                    0u, std::max(1u, r.img_desc.mip_levels),
                                    0u, std::max(1u, r.img_desc.layers)};
            img_b.push_back(imb);
        } else {
            if (!r.native_handle) continue;
            VkBufferMemoryBarrier2 bmb{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
            bmb.srcStageMask = src.stage == 0 ? VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT : src.stage;
            bmb.srcAccessMask = src.access;
            bmb.dstStageMask = dst.stage == 0 ? VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT : dst.stage;
            bmb.dstAccessMask = dst.access;
            bmb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            bmb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            bmb.buffer = reinterpret_cast<VkBuffer>(r.native_handle);
            bmb.offset = 0;
            bmb.size = VK_WHOLE_SIZE;
            buf_b.push_back(bmb);
        }
    }

    if (img_b.empty() && buf_b.empty()) return;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = static_cast<std::uint32_t>(img_b.size());
    dep.pImageMemoryBarriers = img_b.empty() ? nullptr : img_b.data();
    dep.bufferMemoryBarrierCount = static_cast<std::uint32_t>(buf_b.size());
    dep.pBufferMemoryBarriers = buf_b.empty() ? nullptr : buf_b.data();
    vk_d_->vkCmdPipelineBarrier2(cmd, &dep);
}
#endif

Sage2Result RenderGraph::execute(std::uint64_t submission_serial
#ifdef SAGE2_WITH_GRAPHICS
                                 , VkCommandBuffer cmd, VkQueryPool timestamp_pool
#endif
) {
    if (!compiled_) return fail(SAGE2_ERROR_ARGUMENT, "RenderGraph must be compiled before execute()");
    if (executing_) return fail(SAGE2_ERROR_THREAD, "RenderGraph is already executing");

    const std::uint64_t exec_t0 = steady_now_ns();
    executing_ = true;

#ifdef SAGE2_WITH_GRAPHICS
    const bool use_ts = (vk_d_ && cmd && timestamp_pool && !order_.empty());
    if (use_ts) {
        vk_d_->vkCmdResetQueryPool(cmd, timestamp_pool, 0u, static_cast<std::uint32_t>(order_.size() * 2u));
    }
#endif

    std::size_t barrier_cursor = 0u;
    Sage2Result err = SAGE2_OK;

    for (std::uint32_t pos = 0; pos < order_.size(); ++pos) {
        const std::uint32_t pi = order_[pos];
        current_pass_ = pi;
        external_ack_ = false;

        const std::size_t b_start = barrier_cursor;
        while (barrier_cursor < barriers_.size() && barriers_[barrier_cursor].pass_order_index == pos) {
            ++barrier_cursor;
        }

#ifdef SAGE2_WITH_GRAPHICS
        if (cmd && barrier_cursor > b_start) {
            emit_vk_barriers(cmd, std::span<const GraphBarrierDesc>{barriers_.data() + b_start, barrier_cursor - b_start});
        }
        if (use_ts) {
            vk_d_->vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, timestamp_pool, pos * 2u);
        }
#else
        (void)b_start;
#endif

        const std::uint64_t pt0 = steady_now_ns();
        GraphPassExecContext ctx{};
        ctx.graph = this;
        ctx.pass_order_index = pos;
        ctx.actual_queue = passes_[pi].actual_queue;
#ifdef SAGE2_WITH_GRAPHICS
        ctx.cmd = cmd;
        ctx.d = vk_d_;
#endif
        if (passes_[pi].record) {
            err = passes_[pi].record(ctx, passes_[pi].user_data);
        }
        const std::uint64_t pt1 = steady_now_ns();
        pass_timings_[pos].cpu_record_ms = static_cast<float>(static_cast<double>(pt1 - pt0) * 1e-6);

#ifdef SAGE2_WITH_GRAPHICS
        if (use_ts) {
            vk_d_->vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, timestamp_pool, pos * 2u + 1u);
        }
#endif

        if (err != SAGE2_OK) {
            (void)fail(err, std::string{"pass callback failed: "} + passes_[pi].name);
            break;
        }
        if (passes_[pi].kind == GraphPassKind::External && !external_ack_) {
            err = fail(SAGE2_ERROR_ARGUMENT, std::string{"external pass did not call acknowledge_external(): "} + passes_[pi].name);
            break;
        }
    }

    if (err == SAGE2_OK) {
        const std::size_t b_start = barrier_cursor;
        while (barrier_cursor < barriers_.size() && barriers_[barrier_cursor].pass_order_index == UINT32_MAX) {
            ++barrier_cursor;
        }
#ifdef SAGE2_WITH_GRAPHICS
        if (cmd && barrier_cursor > b_start) {
            emit_vk_barriers(cmd, std::span<const GraphBarrierDesc>{barriers_.data() + b_start, barrier_cursor - b_start});
        }
#else
        (void)b_start;
#endif
        for (const auto& r : resources_) {
            if (!r.imported && r.physical_slot != kNoSlot) {
                physical_[r.physical_slot].last_serial = submission_serial;
            }
        }
    }

    current_pass_ = kNoSlot;
    executing_ = false;
    stats_.execute_cpu_ns = steady_now_ns() - exec_t0;
    return err;
}

#ifdef SAGE2_WITH_GRAPHICS
void RenderGraph::resolve_gpu_timestamps(VkQueryPool timestamp_pool) noexcept {
    if (!vk_device_ || !vk_d_ || !timestamp_pool || order_.empty()) return;
    const std::uint32_t query_count = static_cast<std::uint32_t>(order_.size() * 2u);
    std::vector<std::uint64_t> ticks(query_count, 0u);
    if (vk_d_->vkGetQueryPoolResults(vk_device_, timestamp_pool, 0u, query_count,
                                     ticks.size() * sizeof(std::uint64_t), ticks.data(),
                                     sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) {
        return;
    }
    for (std::size_t pos = 0; pos < order_.size(); ++pos) {
        const std::uint64_t t0 = ticks[pos * 2u];
        const std::uint64_t t1 = ticks[pos * 2u + 1u];
        // A driver may leave a query of an empty pass at zero; that is no start time.
        const double ns = (t0 != 0 && t1 >= t0) ? static_cast<double>(t1 - t0) * static_cast<double>(timestamp_period_ns_) : 0.0;
        pass_timings_[pos].gpu_ms = static_cast<float>(ns * 1e-6);
    }
}

VkImage RenderGraph::vk_image(GraphResourceId id) const noexcept {
    const std::uint32_t idx = resolve_id(id, false);
    if (idx == kNoSlot || resources_[idx].kind != GraphResourceKind::Image) return VK_NULL_HANDLE;
    return reinterpret_cast<VkImage>(resources_[idx].native_handle);
}

VkImageView RenderGraph::vk_image_view(GraphResourceId id) const noexcept {
    const std::uint32_t idx = resolve_id(id, false);
    if (idx == kNoSlot || resources_[idx].kind != GraphResourceKind::Image) return VK_NULL_HANDLE;
    return reinterpret_cast<VkImageView>(resources_[idx].native_view);
}

VkBuffer RenderGraph::vk_buffer(GraphResourceId id) const noexcept {
    const std::uint32_t idx = resolve_id(id, false);
    if (idx == kNoSlot || resources_[idx].kind != GraphResourceKind::Buffer) return VK_NULL_HANDLE;
    return reinterpret_cast<VkBuffer>(resources_[idx].native_handle);
}
#endif

std::uint32_t RenderGraph::physical_slot(GraphResourceId id) const noexcept {
    const std::uint32_t idx = resolve_id(id, false);
    return idx != kNoSlot ? resources_[idx].physical_slot : kNoSlot;
}

std::uint64_t RenderGraph::native_handle(GraphResourceId id) const noexcept {
    const std::uint32_t idx = resolve_id(id, false);
    return idx != kNoSlot ? resources_[idx].native_handle : 0u;
}

std::string RenderGraph::export_json() const {
    static constexpr const char* kKindNames[] = {"raster", "compute", "transfer", "external"};
    static constexpr const char* kQueueNames[] = {"graphics", "async_compute", "transfer"};
    std::string out;
    out.reserve(1024);
    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "{\"passes\":%u,\"resources\":%u,\"physical_slots\":%u,\"dependencies\":%u,"
                  "\"barriers\":%u,\"aliased_reuses\":%u,\"load_continuations\":%u,"
                  "\"logical_bytes\":%llu,\"physical_bytes\":%llu,\"bytes_saved\":%llu,\"order\":[",
                  stats_.pass_count, stats_.resource_count, stats_.physical_slots,
                  stats_.dependency_count, stats_.barrier_count, stats_.aliased_reuses,
                  stats_.load_continuations,
                  static_cast<unsigned long long>(stats_.logical_bytes),
                  static_cast<unsigned long long>(stats_.physical_bytes),
                  static_cast<unsigned long long>(stats_.bytes_saved));
    out += buf;
    for (std::size_t pos = 0; pos < order_.size(); ++pos) {
        const auto& p = passes_[order_[pos]];
        const auto& pt = pos < pass_timings_.size() ? pass_timings_[pos] : Sage2GpuPassTiming{};
        std::snprintf(buf, sizeof(buf),
                      "%s{\"name\":\"%s\",\"kind\":\"%s\",\"requested_queue\":\"%s\","
                      "\"actual_queue\":\"%s\",\"barriers\":%u,\"gpu_ms\":%.4f,\"cpu_record_ms\":%.4f}",
                      pos ? "," : "", p.name,
                      kKindNames[static_cast<std::size_t>(p.kind) % 4u],
                      kQueueNames[static_cast<std::size_t>(p.requested_queue) % 3u],
                      kQueueNames[static_cast<std::size_t>(p.actual_queue) % 3u],
                      pt.barrier_count, static_cast<double>(pt.gpu_ms), static_cast<double>(pt.cpu_record_ms));
        out += buf;
    }
    out += "],\"resources_detail\":[";
    for (std::size_t i = 0; i < resources_.size(); ++i) {
        const auto& r = resources_[i];
        std::snprintf(buf, sizeof(buf),
                      "%s{\"name\":\"%s\",\"kind\":\"%s\",\"imported\":%s,\"physical_slot\":%u,"
                      "\"first_pass\":%u,\"last_pass\":%u,\"bytes\":%llu}",
                      i ? "," : "", r.name,
                      r.kind == GraphResourceKind::Image ? "image" : "buffer",
                      r.imported ? "true" : "false",
                      r.physical_slot == kNoSlot ? 0u : r.physical_slot,
                      r.first_pass == kNoSlot ? 0u : r.first_pass,
                      r.last_pass,
                      static_cast<unsigned long long>(r.estimated_bytes));
        out += buf;
    }
    out += "]}";
    return out;
}

} // namespace sage2::render
