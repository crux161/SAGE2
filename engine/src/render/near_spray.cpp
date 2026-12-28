// SPDX-License-Identifier: Apache-2.0
#include "near_spray.hpp"
#if defined(SAGE2_WITH_GRAPHICS)
#include <algorithm>
#include <cstring>

namespace sage2::render {
namespace {
enum Pipe : std::uint32_t { Born, Args, Clear, Step, Link, Press, Shift, Settle, Land, Light };
constexpr std::uint32_t kBindings = 16, kPushBytes = 16;
constexpr VkDeviceSize kDropBytes = 48, kPressBytes = 32, kLitBytes = 96, kArgBytes = 64, kDrawArgs = 24;
constexpr VkDescriptorType type_of(std::uint32_t i) {
    return i < 3 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : i < 13 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : i < 15 ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLER;
}
}

bool NearSpray::make(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host) {
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; ci.size = size; ci.usage = usage;
    VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO;
    if (host) ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(allocator_, &ci, &ai, &b.buffer, &b.memory, &info) != VK_SUCCESS) return false;
    b.mapped = info.pMappedData; b.size = size;
    return !host || b.mapped;
}

bool NearSpray::initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const NearSprayShadersSpv& spv, VkDescriptorSetLayout world, const Grid& grid, VkFormat picture) {
    destroy();
    device_ = device; d_ = d; allocator_ = allocator; has_world_ = world != VK_NULL_HANDLE; back_ = grid.back;
    constexpr VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, src = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (!make(ubo_, sizeof(SprayUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true) || !make(view_, sizeof(SprayView), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true) ||
        !make(drops_[0], kSprayDrops * kDropBytes, storage | src, false) || !make(drops_[1], kSprayDrops * kDropBytes, storage | src, false) ||
        !make(places_, VkDeviceSize{kSprayDrops} * 3 * 16, storage, false) || !make(press_, kSprayDrops * kPressBytes, storage, false) ||
        !make(links_, VkDeviceSize{kSprayBuckets + kSprayDrops} * 4, storage, false) || !make(lit_, kSprayDrops * kLitBytes, storage, false) ||
        !make(args_, kArgBytes, storage | src | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, false)) return false;
    VkSamplerCreateInfo sm{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sm.magFilter = sm.minFilter = VK_FILTER_LINEAR; sm.addressModeU = sm.addressModeV = sm.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (d_->vkCreateSampler(device_, &sm, nullptr, &sampler_) != VK_SUCCESS) return false;

    VkDescriptorSetLayoutBinding b[kBindings]{};
    for (std::uint32_t i = 0; i < kBindings; ++i) {
        const bool drawn = i == 2 || i == 12 || i == 13;
        b[i] = {i, type_of(i), 1, VK_SHADER_STAGE_COMPUTE_BIT | (drawn ? VkShaderStageFlags{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT} : VkShaderStageFlags{}), nullptr};
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = kBindings; li.pBindings = b;
    if (d_->vkCreateDescriptorSetLayout(device_, &li, nullptr, &layout_) != VK_SUCCESS) return false;
    const VkDescriptorPoolSize sizes[4] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 6}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 20}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 4}, {VK_DESCRIPTOR_TYPE_SAMPLER, 2}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 2; pi.poolSizeCount = 4; pi.pPoolSizes = sizes;
    if (d_->vkCreateDescriptorPool(device_, &pi, nullptr, &pool_) != VK_SUCCESS) return false;
    const VkDescriptorSetLayout both[2] = {layout_, layout_};
    VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    sa.descriptorPool = pool_; sa.descriptorSetCount = 2; sa.pSetLayouts = both;
    if (d_->vkAllocateDescriptorSets(device_, &sa, sets_) != VK_SUCCESS) return false;
    for (std::uint32_t k = 0; k < 2; ++k) {
        const VkDescriptorBufferInfo info[13] = {{grid.uniforms, 0, VK_WHOLE_SIZE}, {ubo_.buffer, 0, VK_WHOLE_SIZE}, {view_.buffer, 0, VK_WHOLE_SIZE}, {grid.kept, 0, VK_WHOLE_SIZE}, {grid.cells, 0, VK_WHOLE_SIZE}, {grid.back, 0, VK_WHOLE_SIZE},
                                                 {drops_[k].buffer, 0, VK_WHOLE_SIZE}, {drops_[1 - k].buffer, 0, VK_WHOLE_SIZE}, {places_.buffer, 0, VK_WHOLE_SIZE}, {press_.buffer, 0, VK_WHOLE_SIZE}, {links_.buffer, 0, VK_WHOLE_SIZE},
                                                 {args_.buffer, 0, VK_WHOLE_SIZE}, {lit_.buffer, 0, VK_WHOLE_SIZE}};
        const VkDescriptorImageInfo smp{sampler_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        VkWriteDescriptorSet w[14]{};
        for (std::uint32_t i = 0; i < 13; ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[k], i, 0, 1, type_of(i), nullptr, &info[i], nullptr};
        w[13] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[k], 15, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLER, &smp, nullptr, nullptr};
        d_->vkUpdateDescriptorSets(device_, 14, w, 0, nullptr);
    }
    const VkDescriptorSetLayout layouts[2] = {layout_, world};
    const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, kPushBytes};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = has_world_ ? 2 : 1; pl.pSetLayouts = layouts; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &push;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &pl_) != VK_SUCCESS) return false;
    const std::span<const std::uint32_t> code[10] = {spv.born_cs, spv.args_cs, spv.clear_cs, spv.step_cs, spv.link_cs, spv.press_cs, spv.shift_cs, spv.settle_cs, spv.land_cs, spv.light_cs};
    constexpr const char* entry[10] = {"spray_born_main", "spray_args_main", "spray_clear_main", "spray_step_main", "spray_link_main", "spray_press_main", "spray_shift_main", "spray_settle_main", "spray_land_main", "spray_light_main"};
    for (std::uint32_t i = 0; i < 10; ++i) {
        if (i == Light && code[i].empty()) continue;
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize = code[i].size_bytes(); mi.pCode = code[i].data();
        VkShaderModule m{};
        if (code[i].empty() || d_->vkCreateShaderModule(device_, &mi, nullptr, &m) != VK_SUCCESS) return false;
        VkComputePipelineCreateInfo pc{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pc.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, entry[i], nullptr};
        pc.layout = pl_;
        const VkResult r = d_->vkCreateComputePipelines(device_, cache, 1, &pc, nullptr, &pipes_[i]);
        d_->vkDestroyShaderModule(device_, m, nullptr);
        if (r != VK_SUCCESS) return false;
    }
    return picture == VK_FORMAT_UNDEFINED || spv.draw_vs.empty() || make_draw(cache, spv, picture);
}

bool NearSpray::make_draw(VkPipelineCache cache, const NearSprayShadersSpv& spv, VkFormat picture) {
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &layout_;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &draw_pl_) != VK_SUCCESS) return false;
    const auto module = [&](std::span<const std::uint32_t> code) {
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; mi.codeSize = code.size_bytes(); mi.pCode = code.data();
        VkShaderModule m{};
        return d_->vkCreateShaderModule(device_, &mi, nullptr, &m) == VK_SUCCESS ? m : VkShaderModule{};
    };
    const VkShaderModule vm = module(spv.draw_vs), fm = module(spv.draw_fs);
    const VkPipelineShaderStageCreateInfo st[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vm, "spray_vertex", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fm, "spray_fragment", nullptr}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState ba{};
    ba.blendEnable = VK_TRUE; ba.colorBlendOp = ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE; ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; cb.attachmentCount = 1; cb.pAttachments = &ba;
    const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO}; ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &picture;
    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    ci.pNext = &ri; ci.stageCount = 2; ci.pStages = st; ci.pVertexInputState = &vi; ci.pInputAssemblyState = &ia; ci.pViewportState = &vp;
    ci.pRasterizationState = &rs; ci.pMultisampleState = &ms; ci.pDepthStencilState = &ds; ci.pColorBlendState = &cb; ci.pDynamicState = &dy; ci.layout = draw_pl_;
    const bool ok = vm && fm && d_->vkCreateGraphicsPipelines(device_, cache, 1, &ci, nullptr, &draw_) == VK_SUCCESS;
    if (vm) d_->vkDestroyShaderModule(device_, vm, nullptr);
    if (fm) d_->vkDestroyShaderModule(device_, fm, nullptr);
    return ok;
}

void NearSpray::destroy() noexcept {
    if (!device_) return;
    for (VkPipeline& p : pipes_) { if (p) d_->vkDestroyPipeline(device_, p, nullptr); p = {}; }
    if (draw_) d_->vkDestroyPipeline(device_, draw_, nullptr);
    for (Buffer* b : {&ubo_, &view_, &drops_[0], &drops_[1], &places_, &press_, &links_, &args_, &lit_}) { if (b->buffer) vmaDestroyBuffer(allocator_, b->buffer, b->memory); *b = {}; }
    if (sampler_) d_->vkDestroySampler(device_, sampler_, nullptr);
    for (VkPipelineLayout l : {pl_, draw_pl_}) if (l) d_->vkDestroyPipelineLayout(device_, l, nullptr);
    if (pool_) d_->vkDestroyDescriptorPool(device_, pool_, nullptr);
    if (layout_) d_->vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
    draw_ = {}; sampler_ = {}; pl_ = draw_pl_ = {}; pool_ = {}; layout_ = {}; sets_[0] = sets_[1] = {}; back_ = {};
    now_ = 0; history_ = args_used_ = lit_used_ = false; device_ = {};
}

void NearSpray::plan(const SprayUniforms& u, std::uint32_t steps, bool history) noexcept {
    steps_ = steps; history_ = history;
    std::memcpy(ubo_.mapped, &u, sizeof u);
    (void)vmaFlushAllocation(allocator_, ubo_.memory, 0, VK_WHOLE_SIZE);
}
void NearSpray::look(const SprayPicture& p) noexcept {
    SprayView v{};
    const auto put = [](float (&o)[4], math::Vec3 a, float k, float w) { o[0] = a.x * k; o[1] = a.y * k; o[2] = a.z * k; o[3] = w; };
    put(v.eye, p.view.eye, 1.0f, 1.0f / 80.0f); // the exposure that draws streaks
    put(v.right, p.view.right, 1.0f / p.view.tan_x, 0.0f); put(v.up, p.view.up, 1.0f / p.view.tan_y, 0.0f); put(v.forward, p.view.forward, 1.0f, 0.0f);
    put(v.sun, p.sun, 1.0f, 0.0f);
    width_ = p.width; height_ = p.height;
    v.screen[0] = static_cast<float>(p.width); v.screen[1] = static_cast<float>(p.height); v.screen[2] = 1.0f / v.screen[0]; v.screen[3] = 1.0f / v.screen[1];
    if (p.cascades) std::memcpy(v.csm, p.cascades, sizeof v.csm);
    std::memcpy(view_.mapped, &v, sizeof v);
    (void)vmaFlushAllocation(allocator_, view_.memory, 0, VK_WHOLE_SIZE);
}

void NearSpray::solve(VkCommandBuffer cmd) const {
    VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT; mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT; mb.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
    if (!history_) {
        VkMemoryBarrier2 fresh = mb; fresh.dstStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT; fresh.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        VkDependencyInfo first{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; first.memoryBarrierCount = 1; first.pMemoryBarriers = &fresh;
        d_->vkCmdPipelineBarrier2(cmd, &first);
        d_->vkCmdFillBuffer(cmd, args_.buffer, 0, VK_WHOLE_SIZE, 0);
    }
    const VkDescriptorSet sets[2] = {sets_[1 - now_], world_}; // record() has turned the lists over: the old one is read
    d_->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl_, 0, has_world_ ? 2 : 1, sets, 0, nullptr);
    const auto run = [&](std::uint32_t pipe, std::uint32_t mode, int groups) { // groups < 0: as many as there are parcels (-1) or buckets (-2)
        d_->vkCmdPipelineBarrier2(cmd, &dep);
        d_->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipes_[pipe]);
        const std::uint32_t push[4] = {mode};
        d_->vkCmdPushConstants(cmd, pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, push);
        if (groups < 0) d_->vkCmdDispatchIndirect(cmd, args_.buffer, groups == -1 ? 0 : 12);
        else d_->vkCmdDispatch(cmd, static_cast<std::uint32_t>(groups), pipe == Born ? static_cast<std::uint32_t>(groups) : 1, 1);
    };
    run(Born, 0, 256 / 8); run(Args, 0, 1);
    for (std::uint32_t i = 0; i < steps_; ++i) {
        run(Clear, 0, -2); run(Step, i, -1); run(Link, 0, -1);
        for (std::uint32_t k = 0; k < kSprayRounds; ++k) { run(Press, k & 1, -1); run(Shift, k & 1, -1); }
        run(Settle, 0, -1);
    }
    run(Land, 0, -1); run(Args, 1, 1);
}

void NearSpray::record(RenderGraph& rg, VkDescriptorSet world, GraphResourceId grid) {
    static_assert(kSprayRounds % 2 == 0);
    world_ = world; now_ ^= 1;
    rg_args_ = rg.import_buffer("world_spray_args", {args_.size, 0}, reinterpret_cast<std::uint64_t>(args_.buffer), args_used_ ? GraphAccess::BufferIndirectRead : GraphAccess::Undefined, args_used_);
    args_used_ = true;
    const auto pass = rg.add_pass("WorldNearSpray", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        static_cast<const NearSpray*>(user)->solve(ctx.cmd);
        return SAGE2_OK;
    }, this);
    (void)rg.use(pass, grid, GraphAccess::BufferStorageRead);
    (void)rg.use(pass, rg_args_, GraphAccess::BufferStorageWrite); // and reads what it wrote before
    (void)rg.export_resource(rg_args_, GraphAccess::BufferIndirectRead);
}

bool NearSpray::draw(RenderGraph& rg, VkDescriptorSet world, std::span<const std::pair<GraphResourceId, GraphAccess>> reads, GraphResourceId scene, VkImageView scene_view, GraphResourceId sky, VkImageView sky_view, GraphResourceId picture, VkImageView picture_view) {
    if (!draw_ || !pipes_[Light]) return true;
    world_ = world; picture_ = picture_view;
    const VkDescriptorImageInfo images[2] = {{VK_NULL_HANDLE, scene_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {VK_NULL_HANDLE, sky_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet w[2]{};
    for (std::uint32_t i = 0; i < 2; ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[1 - now_], 13 + i, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &images[i], nullptr, nullptr};
    d_->vkUpdateDescriptorSets(device_, 2, w, 0, nullptr); // no frame is in flight
    rg_lit_ = rg.import_buffer("world_spray_lit", {lit_.size, 0}, reinterpret_cast<std::uint64_t>(lit_.buffer), lit_used_ ? GraphAccess::BufferStorageRead : GraphAccess::Undefined, lit_used_);
    lit_used_ = true;
    const auto light = rg.add_pass("WorldSprayLight", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        const auto& s = *static_cast<const NearSpray*>(user);
        const VkDescriptorSet sets[2] = {s.sets_[1 - s.now_], s.world_};
        ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.pipes_[Light]);
        ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.pl_, 0, s.has_world_ ? 2 : 1, sets, 0, nullptr);
        VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2}; // the parcels and their number, which the graph does not know
        mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        mb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; mb.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
        ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
        ctx.d->vkCmdDispatchIndirect(ctx.cmd, s.args_.buffer, 0);
        return SAGE2_OK;
    }, this);
    for (const auto& [id, access] : reads) (void)rg.use(light, id, access);
    (void)rg.use(light, sky, GraphAccess::ComputeSampledRead);
    (void)rg.use(light, rg_args_, GraphAccess::BufferIndirectRead);
    (void)rg.use(light, rg_lit_, GraphAccess::BufferStorageWrite);
    const auto pass = rg.add_pass("WorldSprayDraw", GraphPassKind::Raster, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        const auto& s = *static_cast<const NearSpray*>(user);
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = s.picture_; color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea.extent = {s.width_, s.height_}; ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &color;
        ctx.d->vkCmdBeginRendering(ctx.cmd, &ri);
        const VkViewport vp{0, 0, static_cast<float>(s.width_), static_cast<float>(s.height_), 0, 1};
        const VkRect2D sc{{0, 0}, {s.width_, s.height_}};
        ctx.d->vkCmdSetViewport(ctx.cmd, 0, 1, &vp); ctx.d->vkCmdSetScissor(ctx.cmd, 0, 1, &sc);
        ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.draw_);
        ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.draw_pl_, 0, 1, &s.sets_[1 - s.now_], 0, nullptr);
        ctx.d->vkCmdDrawIndirect(ctx.cmd, s.args_.buffer, kDrawArgs, 1, 16);
        ctx.d->vkCmdEndRendering(ctx.cmd);
        return SAGE2_OK;
    }, this);
    (void)rg.use(pass, rg_args_, GraphAccess::BufferIndirectRead);
    (void)rg.use(pass, rg_lit_, GraphAccess::BufferStorageRead);
    (void)rg.use(pass, scene, GraphAccess::FragmentSampledRead);
    (void)rg.use(pass, picture, GraphAccess::ColorAttachmentReadWrite);
    (void)rg.export_resource(rg_lit_, GraphAccess::BufferStorageRead);
    return true;
}

} // namespace sage2::render
#endif
