// SPDX-License-Identifier: Apache-2.0
#include "cloth.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace sage2::render {

bool cloth_nodes(const ClothShape& s, std::span<ClothNode, kClothNodes> out) noexcept {
    const bool rope = s.hold == ClothHold::Ends || s.hold == ClothHold::OneEnd;
    if (s.rows < 2 || s.height <= 0.0f || s.weight <= 0.0f || (rope ? s.cols != 1 || s.rows * kRopeSides > kClothNodes || (kRopeSides - 1) * (s.rows - 1) * 2 > kClothTriangles || s.radius <= 0.0f
                                                                   : s.cols < 2 || s.width <= 0.0f || s.cols * s.rows > kClothNodes || (s.cols - 1) * (s.rows - 1) * 2 > kClothTriangles)) return false;
    const float dx = rope ? 0.0f : s.width / static_cast<float>(s.cols - 1), dy = s.height / static_cast<float>(s.rows - 1);
    const float narrow = std::clamp(s.gathered, 0.2f, 1.0f), fold = dx * std::sqrt(std::max(1.0f - narrow * narrow, 0.0f));
    const float span = std::sqrt(s.end.x * s.end.x + s.end.y * s.end.y + s.end.z * s.end.z), sag = std::sqrt(std::max(0.375f * span * (s.height - span), 0.0f));
    const bool side = s.hold == ClothHold::Side || s.hold == ClothHold::TopAndSide;
    for (std::uint32_t j = 0; j < s.rows; ++j) for (std::uint32_t i = 0; i < s.cols; ++i) {
        ClothNode n{};
        const float x = static_cast<float>(i) * dx, y = static_cast<float>(j) * dy;
        n.reach = -1.0f;
        const auto tie = [&](std::uint32_t node, float reach) { if (n.reach < 0.0f || reach < n.reach) { n.tether = node; n.reach = reach; } };
        if (s.hold == ClothHold::Ends) {
            const float t = static_cast<float>(j) / static_cast<float>(s.rows - 1);
            n.place[0] = s.end.x * t; n.place[1] = s.end.y * t - 4.0f * sag * t * (1.0f - t); n.place[2] = s.end.z * t;
            tie(0, y); tie(s.rows - 1, s.height - y);
            if (j + 1 == s.rows) n.reach = 0.0f; // s.height - y may not be 0 to the last bit
        } else if (s.hold == ClothHold::OneEnd) {
            n.place[1] = -y; tie(0, y);
        } else {
            constexpr float wave[4] = {0.0f, 1.0f, 0.0f, -1.0f};
            n.place[0] = side ? x : (x - s.width * 0.5f) * narrow; n.place[1] = -y; n.place[2] = side ? 0.0f : fold * wave[i & 3u];
            if (s.hold == ClothHold::Top || s.hold == ClothHold::TopAndSide) tie(i, y);
            if (side) tie(j * s.cols, x);
            if (s.hold == ClothHold::Corners) {
                const float right = s.width - x;
                const std::uint32_t last = s.cols - 1;
                if (j == 0 && i == last) tie(last, 0.0f);
                else { tie(0, std::sqrt(x * x + y * y) * (i && j ? 1.1f : 1.0f)); tie(last, std::sqrt(right * right + y * y) * (j ? 1.1f : 1.0f)); }
            }
        }
        out[j * s.cols + i] = n;
    }
    return true;
}

#if defined(SAGE2_WITH_GRAPHICS)
namespace {
constexpr std::uint32_t kBindings = 10;
constexpr VkDeviceSize kAll = VkDeviceSize{kClothSlots} * kClothNodes;
constexpr VkDescriptorType type_of(std::uint32_t i) {
    return i == 0 || i == 7 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : i == 8 ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : i == 9 ? VK_DESCRIPTOR_TYPE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
}
void put(float (&out)[4], const world::WorldPos& p, float w) { out[0] = static_cast<float>(p.x); out[1] = static_cast<float>(p.y); out[2] = static_cast<float>(p.z); out[3] = w; }
}

bool Cloth::make(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host) {
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; ci.size = size; ci.usage = usage;
    VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO;
    if (host) ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(allocator_, &ci, &ai, &b.buffer, &b.memory, &info) != VK_SUCCESS) return false;
    b.mapped = info.pMappedData; b.size = size;
    return !host || b.mapped;
}

bool Cloth::initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const ClothShadersSpv& spv, const Wind& wind) {
    destroy();
    device_ = device; d_ = d; allocator_ = allocator;
    constexpr VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (!make(ubo_, sizeof(ClothUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true) || !make(table_, kClothSlots * sizeof(ClothRecord), storage, true) || !make(nodes_, kAll * sizeof(ClothNode), storage, true) ||
        !make(spots_, kAll * 16, storage, false) || !make(guesses_, kAll * 32, storage, false) || !make(winds_, kAll * 16, storage, false) ||
        !make(shown_, kAll * sizeof(ClothShown), storage | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false)) return false;
    std::memset(table_.mapped, 0, table_.size);
    VkDescriptorSetLayoutBinding b[kBindings]{};
    for (std::uint32_t i = 0; i < kBindings; ++i) b[i] = {i, type_of(i), 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = wind.air ? kBindings : 7; li.pBindings = b;
    if (d_->vkCreateDescriptorSetLayout(device_, &li, nullptr, &layout_) != VK_SUCCESS) return false;
    const VkDescriptorPoolSize sizes[4] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 6}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1}, {VK_DESCRIPTOR_TYPE_SAMPLER, 1}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1; pi.poolSizeCount = 4; pi.pPoolSizes = sizes;
    if (d_->vkCreateDescriptorPool(device_, &pi, nullptr, &pool_) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    sa.descriptorPool = pool_; sa.descriptorSetCount = 1; sa.pSetLayouts = &layout_;
    if (d_->vkAllocateDescriptorSets(device_, &sa, &set_) != VK_SUCCESS) return false;
    const VkDescriptorBufferInfo info[8] = {{ubo_.buffer, 0, VK_WHOLE_SIZE}, {table_.buffer, 0, VK_WHOLE_SIZE}, {nodes_.buffer, 0, VK_WHOLE_SIZE}, {spots_.buffer, 0, VK_WHOLE_SIZE},
                                            {guesses_.buffer, 0, VK_WHOLE_SIZE}, {winds_.buffer, 0, VK_WHOLE_SIZE}, {shown_.buffer, 0, VK_WHOLE_SIZE}, {wind.fields, 0, VK_WHOLE_SIZE}};
    const VkDescriptorImageInfo picture[2] = {{VK_NULL_HANDLE, wind.air, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {wind.sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}};
    VkWriteDescriptorSet w[kBindings]{};
    for (std::uint32_t i = 0; i < kBindings; ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, i, 0, 1, type_of(i), i < 8 ? nullptr : &picture[i - 8], i < 8 ? &info[i] : nullptr, nullptr};
    d_->vkUpdateDescriptorSets(device_, li.bindingCount, w, 0, nullptr);
    const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &layout_; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &push;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &pl_) != VK_SUCCESS) return false;
    const std::span<const std::uint32_t> code[3] = {spv.begin_cs, spv.step_cs, spv.finish_cs};
    constexpr const char* entry[3] = {"cloth_begin_main", "cloth_step_main", "cloth_finish_main"};
    for (std::uint32_t i = 0; i < 3; ++i) {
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
    drawn_.reserve(kClothSlots);
    return true;
}

void Cloth::destroy() noexcept {
    if (!device_) return;
    for (VkPipeline& p : pipes_) { if (p) d_->vkDestroyPipeline(device_, p, nullptr); p = {}; }
    for (Buffer* b : {&ubo_, &table_, &nodes_, &spots_, &guesses_, &winds_, &shown_}) { if (b->buffer) vmaDestroyBuffer(allocator_, b->buffer, b->memory); *b = {}; }
    if (pl_) d_->vkDestroyPipelineLayout(device_, pl_, nullptr);
    if (pool_) d_->vkDestroyDescriptorPool(device_, pool_, nullptr);
    if (layout_) d_->vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
    pl_ = {}; pool_ = {}; layout_ = {}; set_ = {}; device_ = {};
    slots_ = {}; bodies_count_ = 0; drawn_.clear(); time_was_ = owed_ = 0.0; steps_ = moving_ = active_ = side_ = side_now_ = 0; started_ = ready_ = were_ready_ = false;
}

void Cloth::frame_lost() noexcept { // nothing that this frame should have written is there
    ready_ = were_ready_;
    for (Slot& s : slots_) if (s.key) s.fresh = true;
}

void Cloth::plan(const ClothFrame& f) {
    const double passed = f.time - time_was_;
    owed_ += started_ && passed > 0.0 && passed < 2.0 ? passed : 0.0; // a clock that was set anew moves nothing
    time_was_ = f.time; started_ = true;
    steps_ = static_cast<std::uint32_t>(std::clamp(std::floor(owed_ / kClothStep + 1e-6), 0.0, double{kClothMostSteps}));
    owed_ = std::clamp(owed_ - steps_ * kClothStep, 0.0, kClothStep);

    // Slots go to the first cloths of the list; one that was there before keeps its own.
    const auto count = std::min<std::size_t>(f.cloths.size(), kClothSlots);
    std::array<std::uint32_t, kClothSlots> slot_of{};
    for (Slot& s : slots_) s.seen = false;
    for (std::size_t i = 0; i < count; ++i) {
        slot_of[i] = kClothSlots;
        for (std::uint32_t k = 0; k < kClothSlots; ++k) if (slots_[k].key == f.cloths[i].key && !slots_[k].seen) { slot_of[i] = k; slots_[k].seen = true; break; }
    }
    for (Slot& s : slots_) if (!s.seen) s.key = 0;

    ClothUniforms u{};
    // Bodies, and where they were. One that is new has not moved.
    const auto bodies = std::min<std::size_t>(f.bodies.size(), kClothBodies);
    std::array<bool, kClothBodies> pushes{};
    for (std::size_t i = 0; i < bodies; ++i) {
        const ClothBodyNow &now = f.bodies[i], *was = &now;
        for (std::size_t k = 0; k < bodies_count_; ++k) if (bodies_was_[k].id == now.id) was = &bodies_was_[k];
        put(u.bodies[i].a, now.a - f.origin, now.radius); put(u.bodies[i].b, now.b - f.origin, now.grip);
        put(u.bodies[i].a_was, was->a - f.origin, 0.0f); put(u.bodies[i].b_was, was->b - f.origin, 0.0f);
        const auto da = now.a - was->a, db = now.b - was->b;
        pushes[i] = was == &now || std::max(da.x * da.x + da.y * da.y + da.z * da.z, db.x * db.x + db.y * db.y + db.z * db.z) > 1e-8;
    }

    drawn_.clear();
    std::array<std::uint32_t, kClothSlots> still{};
    std::uint32_t stills = 0;
    moving_ = 0;
    auto* table = static_cast<ClothRecord*>(table_.mapped);
    for (std::size_t i = 0; i < count; ++i) {
        const ClothItem& c = f.cloths[i];
        if (!c.key) continue;
        if (slot_of[i] == kClothSlots) {
            for (std::uint32_t k = 0; k < kClothSlots && slot_of[i] == kClothSlots; ++k) if (!slots_[k].key) slot_of[i] = k;
            if (slot_of[i] == kClothSlots) continue;
        }
        const std::uint32_t k = slot_of[i];
        Slot& s = slots_[k];
        if (s.key != c.key || !(s.shape == c.shape)) {
            ClothNode* nodes = static_cast<ClothNode*>(nodes_.mapped) + std::size_t{k} * kClothNodes;
            if (!cloth_nodes(c.shape, std::span<ClothNode, kClothNodes>{nodes, kClothNodes})) { s = {}; continue; }
            (void)vmaFlushAllocation(allocator_, nodes_.memory, VkDeviceSize{k} * kClothNodes * sizeof(ClothNode), kClothNodes * sizeof(ClothNode));
            s = {}; s.key = c.key; s.shape = c.shape; s.fresh = true;
        }
        if (s.fresh) { s.base = s.at = c.at; std::copy_n(c.turn, 4, s.turn); s.awake_until = f.time + kClothRest; s.moved = false; }
        ClothRecord r{};
        const auto off = c.at - s.base;
        if (off.x * off.x + off.y * off.y + off.z * off.z > 64.0) { // float positions stay fine only near it
            put(r.shift, s.base - c.at, 0.0f);
            s.base = c.at;
        }
        const bool shifted = r.shift[0] != 0.0f || r.shift[1] != 0.0f || r.shift[2] != 0.0f, rope = c.shape.hold == ClothHold::Ends || c.shape.hold == ClothHold::OneEnd;
        const std::uint32_t grid = c.shape.cols | (c.shape.rows << 8), shown = rope ? kRopeSides | (c.shape.rows << 8) : grid;
        const float dx = rope ? 0.0f : c.shape.width / static_cast<float>(c.shape.cols - 1), dy = c.shape.height / static_cast<float>(c.shape.rows - 1);
        put(r.place, s.base - f.origin, 0.0f); std::memcpy(&r.place[3], &grid, 4);
        put(r.from, s.at - s.base, dx); put(r.to, c.at - s.base, dy);
        float same = 0.0f;
        for (std::size_t a = 0; a < 4; ++a) same += s.turn[a] * c.turn[a];
        for (std::size_t a = 0; a < 4; ++a) { r.turn_from[a] = same < 0.0f ? -s.turn[a] : s.turn[a]; r.turn_to[a] = c.turn[a]; }
        r.shift[3] = static_cast<float>(std::max(c.floor - s.base.y, -1e6));
        const auto hangs = c.at - s.base;
        const bool wall = c.wall.x != 0.0f || c.wall.y != 0.0f || c.wall.z != 0.0f;
        r.wall[0] = c.wall.x; r.wall[1] = c.wall.y; r.wall[2] = c.wall.z;
        r.wall[3] = wall ? static_cast<float>(hangs.x * double{c.wall.x} + hangs.y * double{c.wall.y} + hangs.z * double{c.wall.z}) - c.wall_gap : -1e6f;
        // Half the density of air times the drag of a plate (1.2) or of a cylinder across its own width.
        r.stuff[0] = rope ? 0.5f * 1.2f * 1.1f * 2.0f * c.shape.radius / c.shape.weight : 0.5f * 1.2f * 1.2f / c.shape.weight;
        r.stuff[1] = std::clamp(c.shape.stiff, 0.0f, 0.1f); r.stuff[2] = rope ? c.shape.radius : 0.0f; r.stuff[3] = c.shape.flutter;
        std::copy_n(c.color, 3, r.color); r.color[3] = c.pattern;
        // How far it can come from its holder, and who is near enough to touch it.
        const float reach = rope ? c.shape.height : std::sqrt(c.shape.width * c.shape.width + c.shape.height * c.shape.height);
        const auto middle = c.at - f.origin;
        for (std::size_t b = 0; b < bodies; ++b) {
            const auto& o = f.bodies[b];
            const world::WorldPos mid{(o.a.x + o.b.x) * 0.5 - c.at.x, (o.a.y + o.b.y) * 0.5 - c.at.y, (o.a.z + o.b.z) * 0.5 - c.at.z}, along = o.b - o.a;
            const double wide = std::sqrt(along.x * along.x + along.y * along.y + along.z * along.z) * 0.5 + double{o.radius} + double{reach} + 0.2;
            if (mid.x * mid.x + mid.y * mid.y + mid.z * mid.z > wide * wide) continue;
            r.info[1] |= 1u << b;
            if (pushes[b]) s.awake_until = std::max(s.awake_until, f.time + kClothRest);
        }
        r.info[0] = (s.fresh ? 1u : 0u) | (rope ? 2u : 0u); r.info[2] = shown; r.info[3] = static_cast<std::uint32_t>(c.key * 2654435761u >> 16) & 1023u;

        bool held_moves = shifted || !(s.at == c.at);
        for (std::size_t a = 0; a < 4; ++a) held_moves = held_moves || s.turn[a] != c.turn[a];
        if (f.wind > kClothCalm || held_moves) s.awake_until = std::max(s.awake_until, f.time + kClothRest);
        s.awake_until = std::min(s.awake_until, f.time + kClothRest); // the clock may have been set back
        const auto away = c.at - f.eye;
        const double far = std::sqrt(away.x * away.x + away.y * away.y + away.z * away.z), ahead = away.x * double{f.forward.x} + away.y * double{f.forward.y} + away.z * double{f.forward.z};
        const bool moves = held_moves || s.fresh || (f.time < s.awake_until && far < kClothMoves && !(far > kClothUnseen && ahead < -double{reach}));
        if (moves) u.active[moving_++] = k;
        else if (s.moved) still[stills++] = k; // once more, so that it is not drawn as if it still moved
        s.moved = moves;
        if (steps_ || s.fresh) { s.at = c.at; std::copy_n(c.turn, 4, s.turn); }
        s.fresh = false;
        table[k] = r;
        const std::uint32_t cols = shown & 255u, rows = shown >> 8;
        drawn_.push_back({k, (cols - 1) * (rows - 1) * 6, {static_cast<float>(middle.x), static_cast<float>(middle.y), static_cast<float>(middle.z)}, reach});
    }
    std::copy_n(still.begin(), stills, u.active + moving_);
    active_ = moving_ + stills;
    bodies_count_ = bodies;
    if (steps_ || !bodies) std::copy_n(f.bodies.begin(), bodies, bodies_was_.begin());
    u.step[0] = static_cast<float>(kClothStep); u.step[1] = static_cast<float>(owed_); u.step[2] = static_cast<float>(std::fmod(f.time, 4096.0)); u.step[3] = 0.15f;
    u.info[0] = steps_; u.info[1] = moving_; u.info[2] = static_cast<std::uint32_t>(bodies);
    std::copy_n(f.fixture, 4, u.fixture);
    side_now_ = side_;
    if (moving_) side_ = (side_ + steps_) & 1u;
    std::memcpy(ubo_.mapped, &u, sizeof u);
    (void)vmaFlushAllocation(allocator_, ubo_.memory, 0, VK_WHOLE_SIZE); (void)vmaFlushAllocation(allocator_, table_.memory, 0, VK_WHOLE_SIZE);
}

void Cloth::solve(VkCommandBuffer cmd) const {
    d_->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl_, 0, 1, &set_, 0, nullptr);
    VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; mb.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
    const auto run = [&](std::uint32_t pipe, std::uint32_t step, std::uint32_t side, std::uint32_t cloths) {
        const std::uint32_t push[4] = {step, side, 0, 0};
        d_->vkCmdPipelineBarrier2(cmd, &dep); // the first waits for the last frame
        d_->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipes_[pipe]);
        d_->vkCmdPushConstants(cmd, pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, push);
        d_->vkCmdDispatch(cmd, kClothNodes / 64, cloths, 1);
    };
    run(0, 0, side_now_, active_);
    std::uint32_t side = side_now_;
    for (std::uint32_t i = 0; i < steps_ && moving_; ++i, side ^= 1u) run(1, i, side, moving_);
    run(2, 0, side, active_);
}

void Cloth::record(RenderGraph& rg, std::span<const std::pair<GraphResourceId, GraphAccess>> reads) {
    rg_shown = rg.import_buffer("world_cloth_shown", {shown_.size, 0}, reinterpret_cast<std::uint64_t>(shown_.buffer), ready_ ? GraphAccess::BufferStorageRead : GraphAccess::Undefined, ready_);
    were_ready_ = ready_;
    if (active_) {
        const auto pass = rg.add_pass("WorldCloth", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            static_cast<const Cloth*>(user)->solve(ctx.cmd);
            return SAGE2_OK;
        }, this);
        for (const auto& [id, access] : reads) (void)rg.use(pass, id, access);
        (void)rg.use(pass, rg_shown, GraphAccess::BufferStorageWrite); // the pass waits for itself between its steps
    } else if (!ready_) { // readers have it bound and do not look
        const auto clear = rg.add_pass("WorldNoCloth", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            ctx.d->vkCmdFillBuffer(ctx.cmd, static_cast<const Cloth*>(user)->shown_.buffer, 0, VK_WHOLE_SIZE, 0);
            return SAGE2_OK;
        }, this);
        (void)rg.use(clear, rg_shown, GraphAccess::BufferTransferDst);
    }
    ready_ = true;
}
void Cloth::release(RenderGraph& rg) const { (void)rg.export_resource(rg_shown, GraphAccess::BufferStorageRead); }
#endif

} // namespace sage2::render
