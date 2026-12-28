// SPDX-License-Identifier: Apache-2.0
#include "ocean.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace sage2::render {
using namespace world;

SeaUniforms sea_uniforms(const SeaFrame& f, float foam_left) noexcept {
    SeaUniforms u{};
    const auto& m = f.model;
    std::copy_n(m.wind, 4, u.wind); std::copy_n(m.swell, 4, u.swell); std::copy_n(m.energy, 4, u.energy); std::copy_n(m.foam, 4, u.foam);
    std::copy_n(m.open_wind, 8, u.open_wind); std::copy_n(m.open_swell, 8, u.open_swell);
    const auto share = [](double v) { return v - std::floor(v); };
    for (std::uint32_t c = 0; c < kSeaCascades; ++c) { // nodes are the middles of texels
        u.place[c][0] = static_cast<float>(share(f.origin[0] / kSeaExtent[c]) + 0.5 / kSeaSide); u.place[c][1] = static_cast<float>(share(f.origin[2] / kSeaExtent[c]) + 0.5 / kSeaSide);
        u.place[c][2] = static_cast<float>(1.0 / kSeaExtent[c]); u.place[c][3] = static_cast<float>(kSeaSide / kSeaExtent[c]);
    }
    u.shore_size[2] = sea_clock(f.time);
    if (f.shore && !f.shore->empty()) {
        u.shore[0] = static_cast<float>(f.shore->corner_x() - f.origin[0]); u.shore[1] = static_cast<float>(f.shore->corner_z() - f.origin[2]);
        u.shore[2] = static_cast<float>(1.0 / kShoreCell); u.shore[3] = m.reach;
        u.shore_size[0] = f.shore->width(); u.shore_size[1] = f.shore->depth(); u.shore_size[3] = 1;
    }
    const std::uint64_t turns = std::uint64_t{u.shore_size[2]} * kSurfTurns;
    u.surf[0] = static_cast<float>(static_cast<std::uint32_t>(turns)) * (1.0f / 4294967296.0f); u.surf[1] = static_cast<float>(kSurfTurns / kSeaClock);
    u.surf[2] = static_cast<float>(share(f.origin[0] / kSeaNoise) * 256.0); u.surf[3] = static_cast<float>(share(f.origin[2] / kSeaNoise) * 256.0);
    u.surf_count[0] = static_cast<std::uint32_t>(turns >> 32); u.surf_count[1] = kSurfTurns;
    u.draw[0] = foam_left; u.draw[1] = 1800.0f; u.draw[2] = 3000.0f;
    return u;
}

#if defined(SAGE2_WITH_GRAPHICS)
namespace {
constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkDeviceSize kNodes = VkDeviceSize{kSeaSide} * kSeaSide * kSeaCascades, kTexelBytes = 8, kPictureBytes = VkDeviceSize{kSeaMipTexels} * kSeaCascades * kTexelBytes;
}

bool Ocean::make(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host) {
    drop(b);
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size = size; bi.usage = usage;
    VmaAllocationCreateInfo ai{}; ai.usage = host ? VMA_MEMORY_USAGE_AUTO : VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (host) ai.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(allocator_, &bi, &ai, &b.buffer, &b.memory, &info) != VK_SUCCESS || (host && !info.pMappedData)) return false;
    b.mapped = info.pMappedData; b.size = size;
    return true;
}
void Ocean::drop(Buffer& b) noexcept { if (b.buffer) vmaDestroyBuffer(allocator_, b.buffer, b.memory); b = {}; }

bool Ocean::initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const OceanShadersSpv& spv) {
    destroy();
    device_ = device; d_ = d; allocator_ = allocator;
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR; si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR; si.maxLod = VK_LOD_CLAMP_NONE;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    if (d_->vkCreateSampler(device_, &si, nullptr, &sampler_) != VK_SUCCESS) return false;
    constexpr VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    const auto rates = sea_rates();
    if (!make(ubo_, sizeof(SeaUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true) || !make(rates_, rates.size_bytes(), storage, true) || !make(waves_, kNodes * 16, storage, false) ||
        !make(surface_, kNodes * 16, storage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false) || !make(slopes_, kNodes * 16, storage, false) || !make(texels_, kPictureBytes * 2, storage | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false) ||
        !make(shore_, sizeof(ShoreCell) * 4, storage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false)) return false;
    std::memcpy(rates_.mapped, rates.data(), rates.size_bytes());
    (void)vmaFlushAllocation(allocator_, rates_.memory, 0, VK_WHOLE_SIZE);
    for (Image& image : images_) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D; ci.format = kFormat; ci.extent = {kSeaSide, kSeaSide, 1}; ci.mipLevels = kSeaMips; ci.arrayLayers = kSeaCascades;
        ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL; ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateImage(allocator_, &ci, &ai, &image.image, &image.memory, nullptr) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image.image; vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY; vi.format = kFormat; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, kSeaMips, 0, kSeaCascades};
        if (d_->vkCreateImageView(device_, &vi, nullptr, &image.view) != VK_SUCCESS) return false;
    }
    VkDescriptorSetLayoutBinding b[6]{};
    for (std::uint32_t i = 0; i < 6; ++i) b[i] = {i, i ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 6; li.pBindings = b;
    if (d_->vkCreateDescriptorSetLayout(device_, &li, nullptr, &layout_) != VK_SUCCESS) return false;
    const VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 5}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1; pi.poolSizeCount = 2; pi.pPoolSizes = sizes;
    if (d_->vkCreateDescriptorPool(device_, &pi, nullptr, &pool_) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    sa.descriptorPool = pool_; sa.descriptorSetCount = 1; sa.pSetLayouts = &layout_;
    if (d_->vkAllocateDescriptorSets(device_, &sa, &set_) != VK_SUCCESS) return false;
    const VkDescriptorBufferInfo info[6] = {{ubo_.buffer, 0, VK_WHOLE_SIZE}, {rates_.buffer, 0, VK_WHOLE_SIZE}, {waves_.buffer, 0, VK_WHOLE_SIZE}, {surface_.buffer, 0, VK_WHOLE_SIZE}, {slopes_.buffer, 0, VK_WHOLE_SIZE}, {texels_.buffer, 0, VK_WHOLE_SIZE}};
    VkWriteDescriptorSet w[6]{};
    for (std::uint32_t i = 0; i < 6; ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, i, 0, 1, b[i].descriptorType, nullptr, &info[i], nullptr};
    d_->vkUpdateDescriptorSets(device_, 6, w, 0, nullptr);
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &layout_;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &pl_) != VK_SUCCESS) return false;
    const std::span<const std::uint32_t> code[5] = {spv.rows_cs, spv.columns_cs, spv.surface_cs, spv.slopes_cs, spv.texels_cs};
    constexpr const char* entry[5] = {"sea_rows_main", "sea_columns_main", "sea_surface_main", "sea_slopes_main", "sea_texels_main"};
    for (std::uint32_t i = 0; i < 5; ++i) {
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize = code[i].size_bytes(); mi.pCode = code[i].data();
        VkShaderModule m{};
        if (code[i].empty() || d_->vkCreateShaderModule(device_, &mi, nullptr, &m) != VK_SUCCESS) return false;
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, entry[i], nullptr};
        ci.layout = pl_;
        const VkResult r = d_->vkCreateComputePipelines(device_, cache, 1, &ci, nullptr, &pipes_[i]);
        d_->vkDestroyShaderModule(device_, m, nullptr);
        if (r != VK_SUCCESS) return false;
    }
    return true;
}

void Ocean::destroy() noexcept {
    if (!device_) return;
    for (VkPipeline& p : pipes_) { if (p) d_->vkDestroyPipeline(device_, p, nullptr); p = {}; }
    for (Image& i : images_) { if (i.view) d_->vkDestroyImageView(device_, i.view, nullptr); if (i.image) vmaDestroyImage(allocator_, i.image, i.memory); i = {}; }
    for (Buffer* b : {&ubo_, &rates_, &waves_, &surface_, &slopes_, &texels_, &shore_, &shore_upload_}) drop(*b);
    if (pl_) d_->vkDestroyPipelineLayout(device_, pl_, nullptr);
    if (pool_) d_->vkDestroyDescriptorPool(device_, pool_, nullptr);
    if (layout_) d_->vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
    if (sampler_) d_->vkDestroySampler(device_, sampler_, nullptr);
    pl_ = {}; pool_ = {}; set_ = {}; layout_ = {}; sampler_ = {};
    shore_serial_ = 0; time_was_ = 0.0; runs_ = ready_ = were_ready_ = shore_sent_ = shore_was_sent_ = false; device_ = {};
}

bool Ocean::plan(const SeaFrame& f) {
    const bool has = f.shore && !f.shore->empty();
    if (has && f.shore->serial() != shore_serial_) {
        const auto bytes = f.shore->cells().size_bytes();
        if (!make(shore_, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false) || !make(shore_upload_, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true)) return false;
        std::memcpy(shore_upload_.mapped, f.shore->cells().data(), bytes);
        (void)vmaFlushAllocation(allocator_, shore_upload_.memory, 0, VK_WHOLE_SIZE);
        shore_serial_ = f.shore->serial(); shore_sent_ = false;
    } else if (shore_sent_) drop(shore_upload_); // the frame that copied it has finished
    const double passed = f.time - time_was_;
    time_was_ = f.time;
    // Foam fades within seconds. After a jump of the clock it belongs to other waves.
    const float left = ready_ && passed >= 0.0 && passed < 1.0 ? static_cast<float>(std::exp(-passed / 2.2)) : 0.0f;
    const SeaUniforms u = sea_uniforms(f, left);
    std::memcpy(ubo_.mapped, &u, sizeof u);
    (void)vmaFlushAllocation(allocator_, ubo_.memory, 0, VK_WHOLE_SIZE);
    // Waves are only solved where they can be seen: from further away the sea is one plane, and its mean slopes change little.
    double away = 0.0;
    if (has) {
        const double dx = std::max({f.shore->corner_x() - f.eye[0], f.eye[0] - (f.shore->corner_x() + (f.shore->width() - 1) * kShoreCell), 0.0});
        const double dz = std::max({f.shore->corner_z() - f.eye[2], f.eye[2] - (f.shore->corner_z() + (f.shore->depth() - 1) * kShoreCell), 0.0});
        away = std::sqrt(dx * dx + dz * dz + f.eye[1] * f.eye[1]);
    }
    runs_ = !ready_ || (has && away < 3500.0);
    return true;
}

void Ocean::solve(VkCommandBuffer cmd) const {
    d_->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl_, 0, 1, &set_, 0, nullptr);
    VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT; mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; mb.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
    constexpr std::uint32_t groups[5][3] = {{kSeaSide, kSeaCascades, 1}, {kSeaSide, kSeaCascades, 1}, {kSeaSide / 8, kSeaSide / 8, kSeaCascades}, {kSeaSide / 8, kSeaSide / 8, kSeaCascades}, {(kSeaMipTexels * kSeaCascades + 63) / 64, 1, 1}};
    for (std::uint32_t i = 0; i < 5; ++i) {
        d_->vkCmdPipelineBarrier2(cmd, &dep); // the first waits for last frame's foam
        d_->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipes_[i]);
        d_->vkCmdDispatch(cmd, groups[i][0], groups[i][1], groups[i][2]);
    }
}

void Ocean::record(RenderGraph& rg) {
    GraphImageDesc g{};
    g.width = g.height = kSeaSide; g.layers = kSeaCascades; g.mip_levels = kSeaMips; g.vk_format = kFormat; g.vk_usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT; g.bytes_per_pixel = 8;
    const auto import = [&](const char* name, const Image& i) {
        return rg.import_image(name, g, reinterpret_cast<std::uint64_t>(i.image), reinterpret_cast<std::uint64_t>(i.view), ready_ ? GraphAccess::ComputeSampledRead : GraphAccess::Undefined, ready_);
    };
    rg_waves = import("world_sea_waves", images_[0]); rg_foam = import("world_sea_foam", images_[1]);
    rg_shore = rg.import_buffer("world_sea_shore", {shore_.size, 0}, reinterpret_cast<std::uint64_t>(shore_.buffer), shore_sent_ ? GraphAccess::BufferStorageRead : GraphAccess::Undefined, shore_sent_);
    were_ready_ = ready_; shore_was_sent_ = shore_sent_;
    if (shore_upload_.buffer && !shore_sent_) {
        const auto send = rg.add_pass("WorldSeaShore", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            const auto& s = *static_cast<const Ocean*>(user);
            const VkBufferCopy all{0, 0, s.shore_.size};
            ctx.d->vkCmdCopyBuffer(ctx.cmd, s.shore_upload_.buffer, s.shore_.buffer, 1, &all);
            return SAGE2_OK;
        }, this);
        (void)rg.use(send, rg_shore, GraphAccess::BufferTransferDst);
    } else if (!shore_sent_) { // no sea: readers have it bound and do not look
        const auto clear = rg.add_pass("WorldSeaNoShore", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            ctx.d->vkCmdFillBuffer(ctx.cmd, static_cast<const Ocean*>(user)->shore_.buffer, 0, VK_WHOLE_SIZE, 0);
            return SAGE2_OK;
        }, this);
        (void)rg.use(clear, rg_shore, GraphAccess::BufferTransferDst);
    }
    shore_sent_ = true;
    if (!runs_) return;
    rg_texels_ = rg.import_buffer("world_sea_texels", {texels_.size, 0}, reinterpret_cast<std::uint64_t>(texels_.buffer), GraphAccess::Undefined, false);
    const auto solve = rg.add_pass("WorldSea", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        const auto& s = *static_cast<const Ocean*>(user);
        if (!s.were_ready_) ctx.d->vkCmdFillBuffer(ctx.cmd, s.surface_.buffer, 0, VK_WHOLE_SIZE, 0);
        s.solve(ctx.cmd);
        return SAGE2_OK;
    }, this);
    (void)rg.use(solve, rg_texels_, GraphAccess::BufferStorageWrite);
    const auto copy = rg.add_pass("WorldSeaCopy", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        const auto& s = *static_cast<const Ocean*>(user);
        for (std::uint32_t p = 0; p < 2; ++p) {
            std::array<VkBufferImageCopy, kSeaMips> r{};
            VkDeviceSize at = p * kPictureBytes;
            for (std::uint32_t m = 0; m < kSeaMips; ++m) {
                const std::uint32_t side = kSeaSide >> m;
                r[m].bufferOffset = at; r[m].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, 0, kSeaCascades}; r[m].imageExtent = {side, side, 1};
                at += VkDeviceSize{side} * side * kSeaCascades * kTexelBytes;
            }
            ctx.d->vkCmdCopyBufferToImage(ctx.cmd, s.texels_.buffer, s.images_[p].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kSeaMips, r.data());
        }
        return SAGE2_OK;
    }, this);
    (void)rg.use(copy, rg_texels_, GraphAccess::BufferTransferSrc);
    (void)rg.use(copy, rg_waves, GraphAccess::ImageTransferDst); (void)rg.use(copy, rg_foam, GraphAccess::ImageTransferDst);
    ready_ = true;
}

void Ocean::release(RenderGraph& rg) const {
    for (const auto id : {rg_waves, rg_foam}) (void)rg.export_resource(id, GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_shore, GraphAccess::BufferStorageRead);
}
#endif

} // namespace sage2::render
