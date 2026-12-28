// SPDX-License-Identifier: Apache-2.0
#include "bloom.hpp"
#if defined(SAGE2_WITH_GRAPHICS)
#include <array>

namespace sage2::render {
namespace {
constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr std::array<VkDescriptorType, 4> kTypes{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER};
constexpr std::uint32_t kSets = kBloomLevels * 2;
} // namespace

bool Bloom::initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const BloomShadersSpv& spv) {
    destroy();
    device_ = device; d_ = d; allocator_ = allocator;
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR; si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (d_->vkCreateSampler(device_, &si, nullptr, &sampler_) != VK_SUCCESS) return false;
    VkDescriptorSetLayoutBinding b[kTypes.size()]{};
    for (std::uint32_t i = 0; i < kTypes.size(); ++i) b[i] = {i, kTypes[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = static_cast<std::uint32_t>(kTypes.size()); li.pBindings = b;
    if (d_->vkCreateDescriptorSetLayout(device_, &li, nullptr, &layout_) != VK_SUCCESS) return false;
    const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kSets * 2}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kSets}, {VK_DESCRIPTOR_TYPE_SAMPLER, kSets}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = kSets; pi.poolSizeCount = 3; pi.pPoolSizes = sizes;
    if (d_->vkCreateDescriptorPool(device_, &pi, nullptr, &pool_) != VK_SUCCESS) return false;
    VkDescriptorSetLayout all[kSets]; std::fill_n(all, kSets, layout_);
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = pool_; ai.descriptorSetCount = kSets; ai.pSetLayouts = all;
    if (d_->vkAllocateDescriptorSets(device_, &ai, sets_) != VK_SUCCESS) return false;
    const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(BloomPush)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &layout_; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &range;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &pl_) != VK_SUCCESS) return false;
    const auto pipeline = [&](std::span<const std::uint32_t> code, const char* entry, VkPipeline& out) {
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize = code.size_bytes(); mi.pCode = code.data();
        VkShaderModule m{};
        if (code.empty() || d_->vkCreateShaderModule(device_, &mi, nullptr, &m) != VK_SUCCESS) return false;
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, entry, nullptr};
        ci.layout = pl_;
        const VkResult r = d_->vkCreateComputePipelines(device_, cache, 1, &ci, nullptr, &out);
        d_->vkDestroyShaderModule(device_, m, nullptr);
        return r == VK_SUCCESS;
    };
    return pipeline(spv.take_cs, "bloom_take_main", take_) && pipeline(spv.shrink_cs, "bloom_shrink_main", shrink_) &&
           pipeline(spv.grow_cs, "bloom_grow_main", grow_) && pipeline(spv.give_cs, "bloom_give_main", give_);
}

void Bloom::drop_image() noexcept {
    for (auto& v : views_) { if (v) d_->vkDestroyImageView(device_, v, nullptr); v = {}; }
    if (image_) vmaDestroyImage(allocator_, image_, memory_);
    image_ = {}; memory_ = {}; width_ = height_ = levels_ = 0;
}

void Bloom::destroy() noexcept {
    if (!device_) return;
    drop_image();
    for (VkPipeline* p : {&take_, &shrink_, &grow_, &give_}) { if (*p) d_->vkDestroyPipeline(device_, *p, nullptr); *p = {}; }
    if (pl_) d_->vkDestroyPipelineLayout(device_, pl_, nullptr);
    if (pool_) d_->vkDestroyDescriptorPool(device_, pool_, nullptr);
    if (layout_) d_->vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
    if (sampler_) d_->vkDestroySampler(device_, sampler_, nullptr);
    pl_ = {}; pool_ = {}; layout_ = {}; sampler_ = {}; device_ = {};
}

bool Bloom::resize(std::uint32_t width, std::uint32_t height) {
    if (image_ && width_ == width && height_ == height) return true;
    drop_image();
    const std::uint32_t levels = bloom_levels(width, height);
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D; ci.format = kFormat; ci.extent = {bloom_side(width, 0), bloom_side(height, 0), 1};
    ci.mipLevels = levels; ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (vmaCreateImage(allocator_, &ci, &ai, &image_, &memory_, nullptr) != VK_SUCCESS) return false;
    for (std::uint32_t i = 0; i < levels; ++i) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image_; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = kFormat; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, i, 1, 0, 1};
        if (d_->vkCreateImageView(device_, &vi, nullptr, &views_[i]) != VK_SUCCESS) { drop_image(); return false; }
    }
    width_ = width; height_ = height; levels_ = levels;
    return true;
}

void Bloom::run(VkCommandBuffer cmd) const {
    const auto step = [&](VkPipeline pipeline, VkDescriptorSet set, int from, int to) { // -1 is the picture itself
        const auto side = [&](int level, std::uint32_t full) { return static_cast<std::int32_t>(level < 0 ? full : bloom_side(full, static_cast<std::uint32_t>(level))); };
        VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        mb.srcStageMask = mb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
        if (pipeline != take_) d_->vkCmdPipelineBarrier2(cmd, &dep);
        BloomPush p = push_;
        p.from[0] = side(from, width_); p.from[1] = side(from, height_); p.to[0] = side(to, width_); p.to[1] = side(to, height_);
        d_->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        d_->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl_, 0, 1, &set, 0, nullptr);
        d_->vkCmdPushConstants(cmd, pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof p, &p);
        d_->vkCmdDispatch(cmd, (static_cast<std::uint32_t>(p.to[0]) + 7) / 8, (static_cast<std::uint32_t>(p.to[1]) + 7) / 8, 1);
    };
    const int last = static_cast<int>(levels_) - 1;
    step(take_, sets_[kBloomLevels - 1], -1, 0);
    for (int i = 0; i < last; ++i) step(shrink_, sets_[i], i, i + 1);
    for (int i = last; i-- > 0;) step(grow_, sets_[kBloomLevels + static_cast<std::uint32_t>(i)], i + 1, i);
    step(give_, sets_[kSets - 1], 0, -1);
}

Sage2Result Bloom::record(RenderGraph& rg, GraphResourceId picture, VkImageView view, std::uint32_t width, std::uint32_t height, float exposure_ev, float gain, float knee) {
    if (bloom_share(gain) <= 0.0f || bloom_levels(width, height) < 2) return SAGE2_OK;
    if (!resize(width, height)) return SAGE2_ERROR_CAPACITY;
    push_.exposure = std::exp2(exposure_ev); push_.knee = std::max(knee, 0.1f); push_.share = bloom_share(gain); push_.spread = kBloomSpread;
    for (std::uint32_t s = 0; s < kSets; ++s) {
        // The two spare places hold the first step, which writes level 0, and the last, which reads it.
        const bool take = s == kBloomLevels - 1, give = s == kSets - 1, grow = s >= kBloomLevels;
        const std::uint32_t i = s % kBloomLevels;
        if (!take && !give && i + 1 >= levels_) continue;
        const std::uint32_t from = take ? 1 : give ? 0 : grow ? i + 1 : i, to = take ? 0 : give ? 1 : grow ? i : i + 1;
        const VkDescriptorImageInfo images[4] = {{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL}, {VK_NULL_HANDLE, views_[from], VK_IMAGE_LAYOUT_GENERAL},
                                                 {VK_NULL_HANDLE, views_[to], VK_IMAGE_LAYOUT_GENERAL}, {sampler_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}};
        VkWriteDescriptorSet w[4]{};
        for (std::uint32_t b = 0; b < 4; ++b) w[b] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[s], b, 0, 1, kTypes[b], &images[b], nullptr, nullptr};
        d_->vkUpdateDescriptorSets(device_, 4, w, 0, nullptr);
    }
    GraphImageDesc desc{};
    desc.width = bloom_side(width, 0); desc.height = bloom_side(height, 0); desc.depth = 1; desc.layers = 1; desc.mip_levels = levels_;
    desc.vk_format = kFormat; desc.vk_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT; desc.vk_aspect = VK_IMAGE_ASPECT_COLOR_BIT; desc.bytes_per_pixel = 8;
    const auto levels = rg.import_image("world_bloom_levels", desc, reinterpret_cast<std::uint64_t>(image_), reinterpret_cast<std::uint64_t>(views_[0]), GraphAccess::Undefined, false);
    const auto pass = rg.add_pass("WorldBloom", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        static_cast<const Bloom*>(user)->run(ctx.cmd);
        return SAGE2_OK;
    }, this);
    // Written before it is read, step by step inside the pass; nothing in it outlives the frame.
    if (const auto r = rg.use(pass, levels, GraphAccess::ComputeStorageWrite); r != SAGE2_OK) return r;
    return rg.use(pass, picture, GraphAccess::ComputeStorageReadWrite);
}

} // namespace sage2::render
#endif
