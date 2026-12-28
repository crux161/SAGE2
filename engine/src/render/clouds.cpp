// SPDX-License-Identifier: Apache-2.0
#include "clouds.hpp"
#if defined(SAGE2_WITH_GRAPHICS)
#include <array>
#include <cstring>

namespace sage2::render {
namespace {
constexpr VkDescriptorType kUniform = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kRead = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kSampler = VK_DESCRIPTOR_TYPE_SAMPLER, kWrite = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
constexpr std::array<VkDescriptorType, 14> kTypes{kUniform, kRead, kRead, kSampler, kSampler, kRead, kRead, kWrite, kWrite, kWrite, kWrite, kWrite, kRead, kWrite}; // world_clouds.slangh, world_clouds.slang
constexpr VkFormat kViewFormat = VK_FORMAT_R16G16B16A16_SFLOAT, kShadowFormat = VK_FORMAT_R16_SFLOAT, kSkyFormat = VK_FORMAT_R32G32B32A32_SFLOAT, kNoiseFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
double wrap(double v, double period) noexcept { return v - std::floor(v / period) * period; }
} // namespace

bool Clouds::make(Image& image, VkFormat format, VkExtent3D extent) {
    drop(image);
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = extent.depth > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D; ci.format = format; ci.extent = extent;
    ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL; ci.usage = kUsage;
    VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (vmaCreateImage(allocator_, &ci, &ai, &image.image, &image.memory, nullptr) != VK_SUCCESS) return false;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image.image; vi.viewType = extent.depth > 1 ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D; vi.format = format; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (d_->vkCreateImageView(device_, &vi, nullptr, &image.view) != VK_SUCCESS) { drop(image); return false; }
    image.format = format; image.extent = extent;
    return true;
}
void Clouds::drop(Image& image) noexcept {
    if (image.view) d_->vkDestroyImageView(device_, image.view, nullptr);
    if (image.image) vmaDestroyImage(allocator_, image.image, image.memory);
    image = {};
}

bool Clouds::initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const CloudShadersSpv& spv, std::uint32_t sky_width, std::uint32_t sky_height) {
    destroy();
    device_ = device; d_ = d; allocator_ = allocator;
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR; si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (d_->vkCreateSampler(device_, &si, nullptr, &clamped_) != VK_SUCCESS) return false;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    if (d_->vkCreateSampler(device_, &si, nullptr, &wrapped_) != VK_SUCCESS) return false;
    if (!make(shape_, kNoiseFormat, {kCloudShapeSide, kCloudShapeSide, kCloudShapeSide}) || !make(detail_, kNoiseFormat, {kCloudDetailSide, kCloudDetailSide, kCloudDetailSide}) ||
        !make(shadow_, kShadowFormat, {kCloudShadowSide, kCloudShadowSide, 1}) || !make(sky_, kSkyFormat, {sky_width, sky_height, 1}) || !make(dome_, kViewFormat, {kCloudDomeWide, kCloudDomeHigh, 1})) return false;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size = sizeof(CloudUniforms); bi.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    VmaAllocationCreateInfo ba{}; ba.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE; ba.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(allocator_, &bi, &ba, &ubo_, &ubo_memory_, &info) != VK_SUCCESS || !info.pMappedData) return false;
    mapped_ = info.pMappedData;

    VkDescriptorSetLayoutBinding b[kTypes.size()]{};
    for (std::uint32_t i = 0; i < kTypes.size(); ++i) b[i] = {i, kTypes[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = static_cast<std::uint32_t>(kTypes.size()); li.pBindings = b;
    if (d_->vkCreateDescriptorSetLayout(device_, &li, nullptr, &layout_) != VK_SUCCESS) return false;
    const VkDescriptorPoolSize sizes[4] = {{kUniform, 1}, {kRead, 5}, {kSampler, 2}, {kWrite, 6}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1; pi.poolSizeCount = 4; pi.pPoolSizes = sizes;
    if (d_->vkCreateDescriptorPool(device_, &pi, nullptr, &pool_) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    sa.descriptorPool = pool_; sa.descriptorSetCount = 1; sa.pSetLayouts = &layout_;
    if (d_->vkAllocateDescriptorSets(device_, &sa, &set_) != VK_SUCCESS) return false;
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &layout_;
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
    return pipeline(spv.shape_cs, "cloud_shape_main", shape_pipe_) && pipeline(spv.detail_cs, "cloud_detail_main", detail_pipe_) && pipeline(spv.shadow_cs, "cloud_shadow_main", shadow_pipe_) &&
           pipeline(spv.sky_cs, "cloud_sky_main", sky_pipe_) && pipeline(spv.dome_cs, "cloud_dome_main", dome_pipe_) && pipeline(spv.view_cs, "cloud_view_main", view_pipe_);
}

void Clouds::destroy() noexcept {
    if (!device_) return;
    for (VkPipeline* p : {&shape_pipe_, &detail_pipe_, &shadow_pipe_, &sky_pipe_, &dome_pipe_, &view_pipe_}) { if (*p) d_->vkDestroyPipeline(device_, *p, nullptr); *p = {}; }
    for (Image* i : {&shape_, &detail_, &shadow_, &sky_, &dome_, &view_[0], &view_[1]}) drop(*i);
    if (ubo_) vmaDestroyBuffer(allocator_, ubo_, ubo_memory_);
    if (pl_) d_->vkDestroyPipelineLayout(device_, pl_, nullptr);
    if (pool_) d_->vkDestroyDescriptorPool(device_, pool_, nullptr);
    if (layout_) d_->vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
    if (wrapped_) d_->vkDestroySampler(device_, wrapped_, nullptr);
    if (clamped_) d_->vkDestroySampler(device_, clamped_, nullptr);
    ubo_ = {}; ubo_memory_ = {}; mapped_ = {}; pl_ = {}; pool_ = {}; set_ = {}; layout_ = {}; wrapped_ = clamped_ = {};
    on_ = ready_ = were_ready_ = baked_ = were_baked_ = false; settled_ = flip_ = 0; device_ = {};
}

bool Clouds::plan(const CloudFrame& f, VkImageView clear_sky) {
    const VkExtent3D size{cloud_side(f.width), cloud_side(f.height), 1};
    if (view_[0].extent.width != size.width || view_[0].extent.height != size.height || !view_[1].image) {
        if (!make(view_[0], kViewFormat, size) || !make(view_[1], kViewFormat, size)) return false;
        ready_ = false; settled_ = 0;
    }
    on_ = f.cover > 0.0f;
    if (!on_) settled_ = 0;
    CloudUniforms u{};
    const auto put = [](float (&o)[4], math::Vec3 v, float k, float w) { o[0] = v.x * k; o[1] = v.y * k; o[2] = v.z * k; o[3] = w; };
    // Their own way since the last frame: a jump, as after skipped time or a move across the world, starts the average again.
    const double way[2] = {(f.drift[0] - drift_was_[0]) * kCloudSpeed, (f.drift[1] - drift_was_[1]) * kCloudSpeed};
    if (std::hypot(way[0], way[1]) > 60.0) settled_ = 0;
    const auto step = static_cast<std::uint32_t>(f.frame % kCloudFrames) + 1; // the same frames over and over, like the picture's own jitter
    put(u.eye, f.view.eye, 1.0f, 0.5f / kPlanetRadius);
    put(u.forward, f.view.forward, 1.0f, fog_radical(step, 5));
    put(u.across, f.view.right, f.view.tan_x, 0.0f); put(u.down, f.view.up, -f.view.tan_y, 0.0f);
    put(u.eye_was, was_.eye, 1.0f, settled_ ? 1.0f : 0.0f);
    u.eye_was[0] -= static_cast<float>(f.moved[0] - way[0]); u.eye_was[1] -= static_cast<float>(f.moved[1]); u.eye_was[2] -= static_cast<float>(f.moved[2] - way[1]);
    put(u.forward_was, was_.forward, 1.0f, 0.0f);
    put(u.across_was, was_.right, 1.0f / was_.tan_x, 0.0f); put(u.down_was, was_.up, -1.0f / was_.tan_y, 0.0f);
    u.jitter[0] = fog_radical(step, 2); u.jitter[1] = fog_radical(step, 3); u.jitter[2] = 1.0f / static_cast<float>(std::min(settled_, kCloudFrames - 1) + 1);
    put(u.sun, f.sun, 1.0f, std::clamp(f.cover, 0.0f, 1.0f));
    for (int i = 0; i < 3; ++i) u.light[i] = f.sunlight[i];
    u.light[3] = kCloudExtinction * (1.0f + f.rain);
    u.layer[0] = static_cast<float>(kCloudBase - f.origin[1]); u.layer[1] = static_cast<float>(kCloudBase + kCloudThick - f.origin[1]);
    u.layer[2] = static_cast<float>(1.0 / kCloudThick); u.layer[3] = f.rain;
    u.drift[0] = static_cast<float>(wrap(f.origin[0] - f.drift[0] * kCloudSpeed, kCloudPeriod));
    u.drift[2] = static_cast<float>(wrap(f.origin[2] - f.drift[1] * kCloudSpeed, kCloudPeriod));
    u.drift[1] = static_cast<float>(wrap(-0.8 * f.time, kCloudPeriod / 64.0)); // small shapes rise slowly through the large ones
    u.drift[3] = on_ ? cloud_amount(u.sun[3]) : 0.0f;
    // The map lies where the sun's rays through the camera's surroundings cross the lower side, on whole texels of the world.
    const math::Vec3 l = math::normalize(math::Vec3{f.sun.x, std::max(f.sun.y, 0.10f), f.sun.z}); // cloud_sun()
    const double rise = kCloudBase - (f.origin[1] + double{f.view.eye.y}), half = kCloudShadowTexel * kCloudShadowSide * 0.5;
    const auto corner = [&](double eye, double origin, float slope) {
        return static_cast<float>(std::floor((origin + eye + double{slope / l.y} * rise - half) / kCloudShadowTexel) * kCloudShadowTexel - origin);
    };
    u.shadow[0] = corner(double{f.view.eye.x}, f.origin[0], l.x); u.shadow[1] = corner(double{f.view.eye.z}, f.origin[2], l.z);
    u.shadow[2] = static_cast<float>(kCloudShadowTexel); u.shadow[3] = cloud_mean_light(u.sun[3]);
    u.size[0] = size.width; u.size[1] = size.height; u.size[2] = kCloudShadowSide; u.size[3] = on_ ? 1u : 0u;
    std::memcpy(mapped_, &u, sizeof u);
    (void)vmaFlushAllocation(allocator_, ubo_memory_, 0, VK_WHOLE_SIZE);
    layer_[0] = u.layer[0]; layer_[1] = u.layer[1]; layer_[2] = on_ ? u.shadow[3] : 1.0f; layer_[3] = on_ ? 1.0f : 0.0f;
    shadow_place_[0] = u.shadow[0]; shadow_place_[1] = u.shadow[1]; shadow_place_[2] = static_cast<float>(1.0 / (half * 2.0)); shadow_place_[3] = on_ ? u.sun[3] : 0.0f;

    if (on_) { flip_ ^= 1u; settled_ = std::min(settled_ + 1, kCloudFrames); }
    was_ = f.view; drift_was_[0] = f.drift[0]; drift_was_[1] = f.drift[1];

    constexpr auto ro = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, rw = VK_IMAGE_LAYOUT_GENERAL;
    const VkDescriptorBufferInfo buffer{ubo_, 0, VK_WHOLE_SIZE};
    const VkDescriptorImageInfo images[kTypes.size()] = {{}, {VK_NULL_HANDLE, shape_.view, ro}, {VK_NULL_HANDLE, detail_.view, ro}, {wrapped_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}, {clamped_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED},
        {VK_NULL_HANDLE, clear_sky, ro}, {VK_NULL_HANDLE, view_[1 - flip_].view, ro}, {VK_NULL_HANDLE, view_[flip_].view, rw}, {VK_NULL_HANDLE, shadow_.view, rw}, {VK_NULL_HANDLE, sky_.view, rw},
        {VK_NULL_HANDLE, shape_.view, rw}, {VK_NULL_HANDLE, detail_.view, rw}, {VK_NULL_HANDLE, sky_.view, ro}, {VK_NULL_HANDLE, dome_.view, rw}};
    VkWriteDescriptorSet w[kTypes.size()]{};
    for (std::uint32_t i = 0; i < kTypes.size(); ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, i, 0, 1, kTypes[i], &images[i], &buffer, nullptr};
    d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(kTypes.size()), w, 0, nullptr);
    return true;
}

GraphResourceId Clouds::import(RenderGraph& rg, const char* name, const Image& image, bool ready) const {
    GraphImageDesc g{};
    g.width = image.extent.width; g.height = image.extent.height; g.depth = image.extent.depth; g.vk_format = image.format; g.vk_usage = kUsage;
    g.bytes_per_pixel = image.format == kSkyFormat ? 16 : image.format == kViewFormat ? 8 : image.format == kShadowFormat ? 2 : 4;
    return rg.import_image(name, g, reinterpret_cast<std::uint64_t>(image.image), reinterpret_cast<std::uint64_t>(image.view), ready ? GraphAccess::ComputeSampledRead : GraphAccess::Undefined, ready);
}
void Clouds::run(VkCommandBuffer cmd, VkPipeline pipeline, std::uint32_t x, std::uint32_t y, std::uint32_t z) const {
    d_->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    d_->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl_, 0, 1, &set_, 0, nullptr);
    d_->vkCmdDispatch(cmd, x, y, z);
}

void Clouds::record(RenderGraph& rg, GraphResourceId clear_sky) {
    rg_shape = import(rg, "world_cloud_shape", shape_, baked_); rg_detail = import(rg, "world_cloud_detail", detail_, baked_);
    rg_shadow = import(rg, "world_cloud_shadow", shadow_, ready_); rg_sky = import(rg, "world_cloud_sky", sky_, ready_); rg_dome = import(rg, "world_cloud_dome", dome_, ready_);
    const GraphResourceId views[2] = {import(rg, "world_cloud_view_a", view_[0], ready_), import(rg, "world_cloud_view_b", view_[1], ready_)};
    rg_view = views[flip_]; rg_was_ = views[1 - flip_];
    were_ready_ = ready_; were_baked_ = baked_;
    const auto add = [&](const char* name, GraphPassRecordFn pass) { return rg.add_pass(name, GraphPassKind::Compute, GraphQueueKind::Graphics, pass, this); };
    if (!baked_) {
        const auto bake = add("WorldCloudNoise", [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            const auto& s = *static_cast<const Clouds*>(user);
            s.run(ctx.cmd, s.shape_pipe_, kCloudShapeSide / 4, kCloudShapeSide / 4, kCloudShapeSide / 4);
            s.run(ctx.cmd, s.detail_pipe_, kCloudDetailSide / 4, kCloudDetailSide / 4, kCloudDetailSide / 4);
            return SAGE2_OK;
        });
        (void)rg.use(bake, rg_shape, GraphAccess::ComputeStorageWrite); (void)rg.use(bake, rg_detail, GraphAccess::ComputeStorageWrite);
        baked_ = true;
    }
    if (!ready_) { // readers have the pictures bound even without clouds
        const auto clear = rg.add_pass("WorldCloudClear", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            const auto& s = *static_cast<const Clouds*>(user);
            const VkClearColorValue open{{0.0f, 0.0f, 0.0f, 1.0f}}, lit{{1.0f, 0.0f, 0.0f, 0.0f}};
            const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            for (const Image& i : s.view_) ctx.d->vkCmdClearColorImage(ctx.cmd, i.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &open, 1, &all);
            ctx.d->vkCmdClearColorImage(ctx.cmd, s.dome_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &open, 1, &all);
            ctx.d->vkCmdClearColorImage(ctx.cmd, s.shadow_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &lit, 1, &all);
            return SAGE2_OK;
        }, this);
        for (const auto id : {views[0], views[1], rg_shadow, rg_dome}) (void)rg.use(clear, id, GraphAccess::ImageTransferDst);
        ready_ = true;
    }
    if (on_) {
        const auto shadow = add("WorldCloudShadow", [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            const auto& s = *static_cast<const Clouds*>(user);
            s.run(ctx.cmd, s.shadow_pipe_, kCloudShadowSide / 8, kCloudShadowSide / 8, 1);
            return SAGE2_OK;
        });
        (void)rg.use(shadow, rg_shadow, GraphAccess::ComputeStorageWrite);
        (void)rg.use(shadow, rg_shape, GraphAccess::ComputeSampledRead); (void)rg.use(shadow, rg_detail, GraphAccess::ComputeSampledRead);
    }
    const auto sky = add("WorldCloudSky", [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        const auto& s = *static_cast<const Clouds*>(user);
        s.run(ctx.cmd, s.sky_pipe_, (s.sky_.extent.width + 7) / 8, (s.sky_.extent.height + 7) / 8, 1);
        return SAGE2_OK;
    });
    (void)rg.use(sky, clear_sky, GraphAccess::ComputeSampledRead); (void)rg.use(sky, rg_sky, GraphAccess::ComputeStorageWrite);
    (void)rg.use(sky, rg_shape, GraphAccess::ComputeSampledRead); (void)rg.use(sky, rg_detail, GraphAccess::ComputeSampledRead);
    if (!on_) return;
    const auto dome = add("WorldCloudDome", [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        const auto& s = *static_cast<const Clouds*>(user);
        s.run(ctx.cmd, s.dome_pipe_, kCloudDomeWide / 8, kCloudDomeHigh / 8, 1);
        return SAGE2_OK;
    });
    (void)rg.use(dome, rg_sky, GraphAccess::ComputeSampledRead); (void)rg.use(dome, rg_dome, GraphAccess::ComputeStorageWrite);
    const auto view = add("WorldCloudView", [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        const auto& s = *static_cast<const Clouds*>(user);
        s.run(ctx.cmd, s.view_pipe_, (s.view_[0].extent.width + 7) / 8, (s.view_[0].extent.height + 7) / 8, 1);
        return SAGE2_OK;
    });
    (void)rg.use(view, clear_sky, GraphAccess::ComputeSampledRead); (void)rg.use(view, rg_was_, GraphAccess::ComputeSampledRead); (void)rg.use(view, rg_view, GraphAccess::ComputeStorageWrite);
    (void)rg.use(view, rg_shape, GraphAccess::ComputeSampledRead); (void)rg.use(view, rg_detail, GraphAccess::ComputeSampledRead);
}

void Clouds::release(RenderGraph& rg) const {
    for (const auto id : {rg_shape, rg_detail, rg_shadow, rg_sky, rg_dome, rg_view, rg_was_}) (void)rg.export_resource(id, GraphAccess::ComputeSampledRead);
}

} // namespace sage2::render
#endif
