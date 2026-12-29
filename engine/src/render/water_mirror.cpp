// SPDX-License-Identifier: Apache-2.0
#if defined(SAGE2_WITH_GRAPHICS)
#include "water_mirror.hpp"

namespace sage2::render {
namespace {
constexpr auto kUniform = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kRead = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kSampler = VK_DESCRIPTOR_TYPE_SAMPLER, kWrite = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
constexpr std::array<VkDescriptorType, 9> kTypes{kUniform, kUniform, kRead, kRead, kRead, kRead, kSampler, kWrite, kWrite}; // world_mirror.slang
} // namespace

bool WaterMirror::make(Image& image, VkFormat format, VkExtent2D extent, VkImageUsageFlags usage) {
    drop(image);
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D; ci.format = format; ci.extent = {extent.width, extent.height, 1}; ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL; ci.usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT;
    VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (vmaCreateImage(allocator_, &ci, &ai, &image.image, &image.memory, nullptr) != VK_SUCCESS) return false;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image.image; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = format;
    vi.subresourceRange = {static_cast<VkImageAspectFlags>(format == kDepth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, 1, 0, 1};
    if (d_->vkCreateImageView(device_, &vi, nullptr, &image.view) != VK_SUCCESS) { drop(image); return false; }
    image.format = format; image.extent = extent;
    return true;
}
void WaterMirror::drop(Image& image) noexcept {
    if (image.view) d_->vkDestroyImageView(device_, image.view, nullptr);
    if (image.image) vmaDestroyImage(allocator_, image.image, image.memory);
    image = {};
}

bool WaterMirror::initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, std::span<const std::uint32_t> shade_cs, VkDescriptorSetLayout light_layout) {
    destroy();
    device_ = device; d_ = d; allocator_ = allocator;
    std::array<VkDescriptorSetLayoutBinding, kTypes.size()> b{};
    for (std::uint32_t i = 0; i < b.size(); ++i) b[i] = {i, kTypes[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = static_cast<std::uint32_t>(b.size()); li.pBindings = b.data();
    if (d_->vkCreateDescriptorSetLayout(device_, &li, nullptr, &layout_) != VK_SUCCESS) return false;
    const VkDescriptorPoolSize sizes[4] = {{kUniform, 2}, {kRead, 4}, {kSampler, 1}, {kWrite, 2}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1; pi.poolSizeCount = 4; pi.pPoolSizes = sizes;
    if (d_->vkCreateDescriptorPool(device_, &pi, nullptr, &pool_) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    sa.descriptorPool = pool_; sa.descriptorSetCount = 1; sa.pSetLayouts = &layout_;
    if (d_->vkAllocateDescriptorSets(device_, &sa, &set_) != VK_SUCCESS) return false;
    const VkDescriptorSetLayout sets[2] = {layout_, light_layout};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 2; pl.pSetLayouts = sets;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &pl_) != VK_SUCCESS) return false;
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = shade_cs.size_bytes(); mi.pCode = shade_cs.data();
    VkShaderModule m{};
    if (shade_cs.empty() || d_->vkCreateShaderModule(device_, &mi, nullptr, &m) != VK_SUCCESS) return false;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, "mirror_shade_main", nullptr};
    ci.layout = pl_;
    const VkResult r = d_->vkCreateComputePipelines(device_, cache, 1, &ci, nullptr, &pipe_);
    d_->vkDestroyShaderModule(device_, m, nullptr);
    return r == VK_SUCCESS;
}

void WaterMirror::destroy() noexcept {
    if (!device_) return;
    for (Image* i : {&color_, &normal_, &depth_, &light_, &distance_}) drop(*i);
    if (pipe_) d_->vkDestroyPipeline(device_, pipe_, nullptr);
    if (pl_) d_->vkDestroyPipelineLayout(device_, pl_, nullptr);
    if (pool_) d_->vkDestroyDescriptorPool(device_, pool_, nullptr);
    if (layout_) d_->vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
    pipe_ = {}; pl_ = {}; pool_ = {}; set_ = {}; layout_ = {}; on_ = ready_ = false; device_ = {};
}

bool WaterMirror::plan(bool on, std::uint32_t width, std::uint32_t height, VkBuffer camera, VkBuffer pass, VkImageView clear_sky, VkSampler clamped) {
    on_ = on;
    const VkExtent2D size = on ? VkExtent2D{mirror_side(width), mirror_side(height)} : light_.image ? light_.extent : VkExtent2D{1, 1};
    if (!light_.image || light_.extent.width != size.width || light_.extent.height != size.height) {
        constexpr VkImageUsageFlags target = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, out = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (!make(color_, kColor, size, target) || !make(normal_, kColor, size, target) || !make(depth_, kDepth, size, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) ||
            !make(light_, kLight, size, out) || !make(distance_, kDistance, size, out)) return false;
        ready_ = false;
    }
    if (!on_) return true;
    constexpr auto ro = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, rw = VK_IMAGE_LAYOUT_GENERAL;
    const VkDescriptorBufferInfo buffers[2] = {{camera, 0, VK_WHOLE_SIZE}, {pass, 0, VK_WHOLE_SIZE}};
    const VkDescriptorImageInfo images[kTypes.size()] = {{}, {}, {VK_NULL_HANDLE, color_.view, ro}, {VK_NULL_HANDLE, normal_.view, ro}, {VK_NULL_HANDLE, depth_.view, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL},
        {VK_NULL_HANDLE, clear_sky, ro}, {clamped, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}, {VK_NULL_HANDLE, light_.view, rw}, {VK_NULL_HANDLE, distance_.view, rw}};
    VkWriteDescriptorSet w[kTypes.size()]{};
    for (std::uint32_t i = 0; i < kTypes.size(); ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, i, 0, 1, kTypes[i], i < 2 ? nullptr : &images[i], i < 2 ? &buffers[i] : nullptr, nullptr};
    d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(kTypes.size()), w, 0, nullptr);
    return true;
}

void WaterMirror::import(RenderGraph& rg) {
    const auto take = [&](const char* name, const Image& image, bool kept) {
        GraphImageDesc g{};
        g.width = image.extent.width; g.height = image.extent.height; g.vk_format = image.format; g.vk_usage = VK_IMAGE_USAGE_SAMPLED_BIT;
        g.bytes_per_pixel = image.format == kLight ? 8 : 4;
        if (image.format == kDepth) { g.vk_aspect = VK_IMAGE_ASPECT_DEPTH_BIT; g.vk_usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT; }
        else g.vk_usage |= image.format == kColor ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        return rg.import_image(name, g, reinterpret_cast<std::uint64_t>(image.image), reinterpret_cast<std::uint64_t>(image.view), kept ? GraphAccess::ComputeSampledRead : GraphAccess::Undefined, kept);
    };
    rg_light = take("world_mirror_light", light_, ready_); rg_distance = take("world_mirror_distance", distance_, ready_);
    if (on_) { rg_color = take("world_mirror_color", color_, false); rg_normal = take("world_mirror_normal", normal_, false); rg_depth = take("world_mirror_depth", depth_, false); }
    else if (!ready_) { // the lighting pass has them bound even when nothing is mirrored
        const auto clear = rg.add_pass("WorldMirrorClear", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            const auto& s = *static_cast<const WaterMirror*>(user);
            const VkClearColorValue none{};
            const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            for (const VkImage i : {s.light_.image, s.distance_.image}) ctx.d->vkCmdClearColorImage(ctx.cmd, i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &none, 1, &all);
            return SAGE2_OK;
        }, this);
        (void)rg.use(clear, rg_light, GraphAccess::ImageTransferDst); (void)rg.use(clear, rg_distance, GraphAccess::ImageTransferDst);
    }
    ready_ = true;
}

void WaterMirror::begin(VkCommandBuffer cmd) const {
    VkRenderingAttachmentInfo color[2]{}, depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    for (std::uint32_t i = 0; i < 2; ++i) {
        color[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO; color[i].imageView = i ? normal_.view : color_.view; color[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; color[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    depth.imageView = depth_.view; depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL; depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.extent = light_.extent; ri.layerCount = 1; ri.colorAttachmentCount = 2; ri.pColorAttachments = color; ri.pDepthAttachment = &depth;
    d_->vkCmdBeginRendering(cmd, &ri);
    const VkViewport vp{0, 0, static_cast<float>(light_.extent.width), static_cast<float>(light_.extent.height), 0, 1};
    const VkRect2D sc{{0, 0}, light_.extent};
    d_->vkCmdSetViewport(cmd, 0, 1, &vp); d_->vkCmdSetScissor(cmd, 0, 1, &sc);
}

void WaterMirror::shade(RenderGraph& rg, VkDescriptorSet light, std::span<const std::pair<GraphResourceId, GraphAccess>> reads) {
    light_set_ = light;
    const auto pass = rg.add_pass("WorldMirrorLight", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        const auto& s = *static_cast<const WaterMirror*>(user);
        const VkDescriptorSet sets[2] = {s.set_, s.light_set_};
        ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.pipe_);
        ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.pl_, 0, 2, sets, 0, nullptr);
        ctx.d->vkCmdDispatch(ctx.cmd, (s.light_.extent.width + 7) / 8, (s.light_.extent.height + 7) / 8, 1);
        return SAGE2_OK;
    }, this);
    (void)rg.use(pass, rg_color, GraphAccess::ComputeSampledRead); (void)rg.use(pass, rg_normal, GraphAccess::ComputeSampledRead); (void)rg.use(pass, rg_depth, GraphAccess::DepthSampledComputeRead);
    (void)rg.use(pass, rg_light, GraphAccess::ComputeStorageWrite); (void)rg.use(pass, rg_distance, GraphAccess::ComputeStorageWrite);
    for (const auto& [id, access] : reads) (void)rg.use(pass, id, access);
}

void WaterMirror::release(RenderGraph& rg) const {
    (void)rg.export_resource(rg_light, GraphAccess::ComputeSampledRead); (void)rg.export_resource(rg_distance, GraphAccess::ComputeSampledRead);
}

} // namespace sage2::render
#endif
