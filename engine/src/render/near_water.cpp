// SPDX-License-Identifier: Apache-2.0
#include "near_water.hpp"
#if defined(SAGE2_WITH_GRAPHICS)
#include <algorithm>
#include <cmath>
#include <cstring>

namespace sage2::render {
namespace {
constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr std::uint32_t kBindings = 10;
constexpr VkDeviceSize kCells = VkDeviceSize{kNearSide} * kNearSide, kCellBytes = 48, kShownBytes = 16;
struct Node { float place[4], way[4], bed[4]; }; // RiverNode in world_near.slangh
}

bool NearWater::make(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host) {
    drop(b);
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; ci.size = size; ci.usage = usage;
    VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO;
    if (host) ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(allocator_, &ci, &ai, &b.buffer, &b.memory, &info) != VK_SUCCESS) return false;
    b.mapped = info.pMappedData; b.size = size;
    return !host || b.mapped;
}
void NearWater::drop(Buffer& b) noexcept { if (b.buffer) vmaDestroyBuffer(allocator_, b.buffer, b.memory); b = {}; }

bool NearWater::initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const NearWaterShadersSpv& spv, VkDescriptorSetLayout world, VkFormat picture) {
    destroy();
    device_ = device; d_ = d; allocator_ = allocator; has_world_ = world != VK_NULL_HANDLE;
    constexpr VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, dst = VK_BUFFER_USAGE_TRANSFER_DST_BIT, src = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (!make(ubo_, sizeof(NearUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true) || !make(kept_, kCells * 16, storage | dst | src, false) || !make(now_, kCells * 16, storage, false) ||
        !make(next_, kCells * 16, storage, false) || !make(cells_, kCells * kCellBytes, storage | src, false) || !make(shown_, kCells * kShownBytes, storage | dst | src, false) ||
        !make(nodes_, 2 * sizeof(Node), storage, true) || !make(table_, 16, storage, true) || !make(back_, kCells * 16, storage | dst | src, false)) return false;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D; ci.format = kFormat; ci.extent = {kNearSide, kNearSide, 1}; ci.mipLevels = 1; ci.arrayLayers = 2;
    ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL; ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (vmaCreateImage(allocator_, &ci, &ai, &image_, &image_memory_, nullptr) != VK_SUCCESS) return false;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image_; vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY; vi.format = kFormat; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2};
    if (d_->vkCreateImageView(device_, &vi, nullptr, &view_) != VK_SUCCESS) return false;

    VkDescriptorSetLayoutBinding b[kBindings]{};
    for (std::uint32_t i = 0; i < kBindings; ++i) b[i] = {i, i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : i == 6 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = kBindings; li.pBindings = b;
    if (d_->vkCreateDescriptorSetLayout(device_, &li, nullptr, &layout_) != VK_SUCCESS) return false;
    const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 8}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1; pi.poolSizeCount = 3; pi.pPoolSizes = sizes;
    if (d_->vkCreateDescriptorPool(device_, &pi, nullptr, &pool_) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    sa.descriptorPool = pool_; sa.descriptorSetCount = 1; sa.pSetLayouts = &layout_;
    if (d_->vkAllocateDescriptorSets(device_, &sa, &set_) != VK_SUCCESS) return false;
    write_set();
    const VkDescriptorSetLayout layouts[2] = {layout_, world};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = has_world_ ? 2 : 1; pl.pSetLayouts = layouts;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &pl_) != VK_SUCCESS) return false;
    const std::span<const std::uint32_t> code[5] = {spv.prepare_cs, spv.push_cs, spv.flow_cs, spv.show_cs, spv.slopes_cs};
    constexpr const char* entry[5] = {"near_prepare_main", "near_push_main", "near_flow_main", "near_show_main", "near_slopes_main"};
    for (std::uint32_t i = 0; i < 5; ++i) {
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
    return spv.spray.born_cs.empty() || spray_.initialize(device, d, allocator, cache, spv.spray, world, {ubo_.buffer, kept_.buffer, cells_.buffer, back_.buffer}, picture);
}

void NearWater::write_set() noexcept {
    const VkDescriptorBufferInfo info[kBindings] = {{ubo_.buffer, 0, VK_WHOLE_SIZE}, {kept_.buffer, 0, VK_WHOLE_SIZE}, {now_.buffer, 0, VK_WHOLE_SIZE}, {next_.buffer, 0, VK_WHOLE_SIZE}, {cells_.buffer, 0, VK_WHOLE_SIZE},
                                            {shown_.buffer, 0, VK_WHOLE_SIZE}, {}, {nodes_.buffer, 0, VK_WHOLE_SIZE}, {table_.buffer, 0, VK_WHOLE_SIZE}, {back_.buffer, 0, VK_WHOLE_SIZE}};
    const VkDescriptorImageInfo picture{VK_NULL_HANDLE, view_, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w[kBindings]{};
    for (std::uint32_t i = 0; i < kBindings; ++i)
        w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, i, 0, 1, i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : i == 6 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, i == 6 ? &picture : nullptr, &info[i], nullptr};
    d_->vkUpdateDescriptorSets(device_, kBindings, w, 0, nullptr);
}

void NearWater::destroy() noexcept {
    if (!device_) return;
    spray_.destroy();
    for (VkPipeline& p : pipes_) { if (p) d_->vkDestroyPipeline(device_, p, nullptr); p = {}; }
    if (view_) d_->vkDestroyImageView(device_, view_, nullptr);
    if (image_) vmaDestroyImage(allocator_, image_, image_memory_);
    for (Buffer* b : {&ubo_, &kept_, &now_, &next_, &cells_, &shown_, &nodes_, &table_, &back_}) drop(*b);
    if (pl_) d_->vkDestroyPipelineLayout(device_, pl_, nullptr);
    if (pool_) d_->vkDestroyDescriptorPool(device_, pool_, nullptr);
    if (layout_) d_->vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
    view_ = {}; image_ = {}; image_memory_ = {}; pl_ = {}; pool_ = {}; set_ = {}; layout_ = {};
    river_serial_ = 0; swam_count_ = 0; time_was_ = owed_ = hidden_ = 0.0; steps_ = 0;
    runs_ = history_ = ready_ = were_ready_ = spray_runs_ = spray_solves_ = sprayed_ = back_full_ = false; fresh_ = true; awake_until_ = -1e9; device_ = {};
}

bool NearWater::plan(const NearFrame& f) {
    NearUniforms u{};
    // The rivers, from the render origin. A river buffer changes with the world or the origin, both of them rarely.
    const std::uint64_t serial = f.rivers ? f.rivers->serial() : 0;
    if (serial && (serial != river_serial_ || !std::equal(f.origin, f.origin + 3, river_origin_))) {
        const auto nodes = f.rivers->nodes();
        const auto table = f.rivers->table();
        if (nodes_.size != nodes.size() * sizeof(Node) || table_.size != table.size_bytes()) {
            if (!make(nodes_, nodes.size() * sizeof(Node), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true) || !make(table_, table.size_bytes(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
            write_set();
        }
        auto* out = static_cast<Node*>(nodes_.mapped);
        for (const auto& n : nodes)
            *out++ = {{static_cast<float>(n.x - f.origin[0]), static_cast<float>(n.z - f.origin[2]), static_cast<float>(n.level - f.origin[1]), n.pace}, {n.way_x, n.way_z, n.reach, n.spring}, {n.slope, n.steep, n.silt, n.algae}};
        std::memcpy(table_.mapped, table.data(), table.size_bytes());
        (void)vmaFlushAllocation(allocator_, nodes_.memory, 0, VK_WHOLE_SIZE); (void)vmaFlushAllocation(allocator_, table_.memory, 0, VK_WHOLE_SIZE);
        river_serial_ = serial; std::copy_n(f.origin, 3, river_origin_);
    }
    if (serial) {
        u.river[0] = static_cast<float>(f.rivers->corner_x() - f.origin[0]); u.river[1] = static_cast<float>(f.rivers->corner_z() - f.origin[2]);
        u.river[2] = static_cast<float>(1.0 / world::kRiverCell); u.river[3] = 1.0f;
        u.river_size[0] = f.rivers->width(); u.river_size[1] = f.rivers->depth();
    }
    u.sea[0] = static_cast<float>(f.sea - f.origin[1]); u.sea[1] = 1.0f; u.sea[2] = 2.5f; u.sea[3] = f.has_sea ? 1.0f : 0.0f;
    u.bed[0] = f.rough; u.bed[1] = static_cast<float>(kSprayVolume / (kNearCell * kNearCell));
    std::copy_n(f.fixture, 4, u.fixture);

    const double passed = f.time - time_was_;
    time_was_ = f.time;
    runs_ = f.runs;
    if (!runs_) { history_ = false; spray_runs_ = spray_solves_ = sprayed_ = false; awake_until_ = -1e9; }
    else {
        std::array<std::int64_t, 2> corner{};
        for (std::size_t i = 0; i < 2; ++i) corner[i] = static_cast<std::int64_t>(std::floor(f.eye[2 * i] / kNearCell)) - kNearSide / 2;
        const std::int64_t mx = corner[0] - corner_[0], mz = corner[1] - corner_[1];
        if (std::abs(mx) >= std::int64_t{kNearSide} || std::abs(mz) >= std::int64_t{kNearSide}) history_ = false;
        corner_ = corner;
        if (!history_) hidden_ = f.settles ? kNearSettle : 0.0;
        const double spent = history_ && passed >= 0.0 && passed < 2.0 ? passed : 0.0; // a clock that was set anew moves no water
        owed_ = history_ ? owed_ + spent : 0.0;
        steps_ = static_cast<std::uint32_t>(std::clamp(std::floor(owed_ / kNearStep + 0.25), 0.0, double{kNearMostSteps}));
        owed_ = std::clamp(owed_ - steps_ * kNearStep, -kNearStep, kNearStep);
        const bool early = history_ && hidden_ > 0.0;
        if (early) { steps_ = kNearMostSteps; owed_ = 0.0; }
        const double moved = steps_ * kNearStep;
        if (early) hidden_ = std::max(hidden_ - moved, 0.0);
        u.corner[0] = static_cast<float>(static_cast<double>(corner[0]) * kNearCell - f.origin[0]); u.corner[1] = static_cast<float>(static_cast<double>(corner[1]) * kNearCell - f.origin[2]);
        u.corner[2] = static_cast<float>(kNearCell); u.corner[3] = static_cast<float>(std::clamp(1.0 - hidden_ / kNearFade, 0.0, 1.0));
        if (history_) { u.shift[0] = static_cast<std::int32_t>(mx); u.shift[1] = static_cast<std::int32_t>(mz); u.shift[2] = 1; }
        const auto boxes = std::min<std::size_t>(f.boxes.size(), kNearBoxes);
        for (std::size_t i = 0; i < boxes; ++i) { std::copy_n(f.boxes[i].low, 3, u.box_min[i]); std::copy_n(f.boxes[i].high, 3, u.box_max[i]); }
        u.shift[3] = static_cast<std::int32_t>(boxes);
        u.step[0] = static_cast<float>(kNearStep); u.step[1] = static_cast<float>(moved); u.step[3] = f.seep * static_cast<float>(moved);
        std::uint32_t count = 0;
        const auto from = [&](const world::WorldPos& p, float (&out)[4], float w) {
            out[0] = static_cast<float>(p.x - f.origin[0]); out[1] = static_cast<float>(p.y - f.origin[1]); out[2] = static_cast<float>(p.z - f.origin[2]); out[3] = w;
        };
        std::array<bool, world::kSwimmers> found{};
        const auto was = [&](std::uint32_t id) -> const world::FieldBus::Swimmer* {
            for (std::size_t i = 0; i < swam_count_; ++i) if (swam_[i].id == id) { found[i] = true; return &swam_[i]; }
            return nullptr;
        };
        const auto body = [&](const world::FieldBus::Swimmer& now, const world::FieldBus::Swimmer& before) {
            auto& p = u.pushes[count++];
            from(now.at, p.at, now.radius); from(before.at, p.was, before.sunk);
            p.velocity[0] = now.velocity.x; p.velocity[1] = now.velocity.y; p.velocity[2] = now.velocity.z; p.velocity[3] = now.sunk;
        };
        for (const auto& s : f.swimmers) {
            if (count >= kNearPushes / 2) break;
            const auto* before = was(s.id);
            // One that has just come in displaces its water at once: that is the splash. One that jumped away left none behind.
            auto fresh = s; fresh.sunk = 0.0f;
            body(s, !history_ ? s : before ? *before : fresh);
        }
        for (std::size_t i = 0; i < swam_count_ && history_ && count < kNearPushes / 2 + world::kSwimmers / 2; ++i)
            if (!found[i]) { auto gone = swam_[i]; gone.sunk = 0.0f; gone.velocity = {}; body(gone, swam_[i]); } // the water closes over the place
        for (const auto& s : f.sources) {
            if (count >= kNearPushes) break;
            const auto& i = s.impulse;
            if (i.water_mps <= 0.0f && i.outward_mps == 0.0f && i.velocity.x == 0.0f && i.velocity.z == 0.0f) continue;
            auto& p = u.pushes[count++];
            from({i.position.x, i.position.y, i.position.z}, p.at, i.radius_m);
            p.velocity[0] = i.velocity.x; p.velocity[1] = i.velocity.y; p.velocity[2] = i.velocity.z;
            p.effect[0] = 1.0f; p.effect[1] = i.outward_mps; p.effect[2] = i.duration_s > 0.0f ? std::clamp(s.left / i.duration_s, 0.0f, 1.0f) : 1.0f; p.effect[3] = i.water_mps;
        }
        u.step[2] = static_cast<float>(count);
        if (!history_) sprayed_ = false;
        // Parcels are born only where somebody is near and the water is shown; those that are out come down before all of it sleeps.
        const bool births = spray_.ready() && !f.foci.empty() && history_ && hidden_ <= 0.0;
        if (births) awake_until_ = f.time + kSprayLongest + 0.5;
        spray_runs_ = births || (sprayed_ && f.time < awake_until_ && std::abs(passed) < 2.0); // the picture's clock may step back a little
        if (!spray_runs_) sprayed_ = false;
        const world::WorldPos origin{f.origin[0], f.origin[1], f.origin[2]};
        spray_solves_ = spray_runs_ && (steps_ > 0 || !sprayed_ || origin == spray_origin_); // parcels follow a new origin in their first step
        if (spray_solves_) {
            SprayUniforms p{};
            const auto foci = std::min<std::size_t>(f.foci.size(), kSprayFoci);
            for (std::size_t i = 0; i < foci; ++i) {
                const auto at = f.foci[i] - origin;
                p.foci[i][0] = static_cast<float>(at.x); p.foci[i][1] = static_cast<float>(at.y); p.foci[i][2] = static_cast<float>(at.z); p.foci[i][3] = static_cast<float>(kSprayReach);
            }
            if (sprayed_) { p.moved[0] = static_cast<float>(spray_origin_.x - f.origin[0]); p.moved[1] = static_cast<float>(spray_origin_.y - f.origin[1]); p.moved[2] = static_cast<float>(spray_origin_.z - f.origin[2]); }
            p.moved[3] = births ? 1.0f : 0.0f;
            p.step[0] = static_cast<float>(kNearStep); p.step[1] = static_cast<float>(moved); p.step[2] = static_cast<float>(kSprayVolume); p.step[3] = static_cast<float>(kSprayWidth);
            std::copy_n(f.spray_wind, 4, p.wind); std::copy_n(f.spray_fixture, 4, p.fixture);
            p.info[0] = ++spray_frame_; p.info[1] = static_cast<std::uint32_t>(foci);
            spray_.plan(p, steps_, sprayed_);
            spray_origin_ = origin;
        }
        history_ = true;
    }
    swam_count_ = std::min(f.swimmers.size(), swam_.size());
    std::copy_n(f.swimmers.begin(), swam_count_, swam_.begin());
    std::memcpy(ubo_.mapped, &u, sizeof u);
    (void)vmaFlushAllocation(allocator_, ubo_.memory, 0, VK_WHOLE_SIZE);
    return true;
}

void NearWater::solve(VkCommandBuffer cmd) const {
    const VkDescriptorSet sets[2] = {set_, world_};
    d_->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl_, 0, has_world_ ? 2 : 1, sets, 0, nullptr);
    VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; mb.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
    const auto run = [&](std::uint32_t pipe) {
        d_->vkCmdPipelineBarrier2(cmd, &dep); // the first waits for last frame's water
        d_->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipes_[pipe]);
        d_->vkCmdDispatch(cmd, kNearSide / 8, kNearSide / 8, 1);
    };
    const auto empty = [&] { // what the near field gave back has been taken
        VkMemoryBarrier2 in = mb, out = mb;
        in.srcAccessMask |= VK_ACCESS_2_SHADER_STORAGE_READ_BIT; in.dstStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT; in.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        out.srcStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT; out.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        VkDependencyInfo before{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}, after = before;
        before.memoryBarrierCount = after.memoryBarrierCount = 1; before.pMemoryBarriers = &in; after.pMemoryBarriers = &out;
        d_->vkCmdPipelineBarrier2(cmd, &before);
        d_->vkCmdFillBuffer(cmd, back_.buffer, 0, VK_WHOLE_SIZE, 0);
        d_->vkCmdPipelineBarrier2(cmd, &after);
    };
    if (empty_first_) empty();
    run(0);
    if (empty_after_) empty();
    for (std::uint32_t i = 0; i < steps_; ++i) { run(1); run(2); }
    run(3); run(4);
}

void NearWater::record(RenderGraph& rg, VkDescriptorSet world, std::span<const std::pair<GraphResourceId, GraphAccess>> reads) {
    world_ = world;
    empty_first_ = fresh_; empty_after_ = false;
    if (runs_) fresh_ = false;
    GraphImageDesc g{};
    g.width = g.height = kNearSide; g.layers = 2; g.vk_format = kFormat; g.vk_usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT; g.bytes_per_pixel = 8;
    rg_pictures = rg.import_image("world_near_pictures", g, reinterpret_cast<std::uint64_t>(image_), reinterpret_cast<std::uint64_t>(view_), ready_ ? GraphAccess::ComputeSampledRead : GraphAccess::Undefined, ready_);
    rg_shown = rg.import_buffer("world_near_shown", {shown_.size, 0}, reinterpret_cast<std::uint64_t>(shown_.buffer), ready_ ? GraphAccess::BufferStorageRead : GraphAccess::Undefined, ready_);
    were_ready_ = ready_;
    if (runs_) {
        const auto pass = rg.add_pass("WorldNearWater", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            static_cast<const NearWater*>(user)->solve(ctx.cmd);
            return SAGE2_OK;
        }, this);
        for (const auto& [id, access] : reads) (void)rg.use(pass, id, access);
        (void)rg.use(pass, rg_pictures, GraphAccess::ComputeStorageWrite);
        (void)rg.use(pass, rg_shown, GraphAccess::BufferStorageWrite); // the pass waits for itself between its steps
        empty_after_ = back_full_; back_full_ = false;
        if (spray_solves_) {
            spray_.record(rg, world, rg_shown);
            sprayed_ = back_full_ = true;
        }
    } else if (!ready_) { // readers have them bound and do not look
        const auto clear = rg.add_pass("WorldNoNearWater", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            const auto& s = *static_cast<const NearWater*>(user);
            const VkClearColorValue none{};
            const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2};
            ctx.d->vkCmdClearColorImage(ctx.cmd, s.image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &none, 1, &all);
            ctx.d->vkCmdFillBuffer(ctx.cmd, s.shown_.buffer, 0, VK_WHOLE_SIZE, 0);
            return SAGE2_OK;
        }, this);
        (void)rg.use(clear, rg_pictures, GraphAccess::ImageTransferDst); (void)rg.use(clear, rg_shown, GraphAccess::BufferTransferDst);
    }
    ready_ = true;
}

void NearWater::release(RenderGraph& rg) const {
    (void)rg.export_resource(rg_pictures, GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_shown, GraphAccess::BufferStorageRead);
}

} // namespace sage2::render
#endif
