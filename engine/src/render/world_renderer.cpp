// SPDX-License-Identifier: Apache-2.0
#ifdef SAGE2_WITH_GRAPHICS
#include "world_renderer.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

namespace sage2::render {
namespace {
using world::WorldPos;
constexpr std::uint32_t kStaticPages = 768, kClustersPerPage = 40;
constexpr std::uint32_t kPropCapacity = 1u << 17, kFoliageCapacity = 3u << 20;
constexpr std::uint32_t kMaxInstances = 49152, kMaxCpuInstances = 4096, kMaxCards = 1u << 17, kMaxShadowClusters = 98304;
constexpr std::uint32_t kMaxBatches = 8192, kMaxChunks = 49152;
constexpr std::uint32_t kCsmSize = 1536, kArgBytes = 192;
constexpr std::uint32_t kTile = 128, kMips = 6, kViewTexels = 21840, kAzimuths = 8, kRows = 2;
constexpr std::uint32_t kSurfaceSlots = world::kSurfaceLevels * world::kSurfaceTiles * world::kSurfaceTiles;
constexpr VkDeviceSize kSurfaceTileBytes = sizeof(world::SurfaceTexel) * world::kSurfaceTileTexels * world::kSurfaceTileTexels;
constexpr float kSplits[4] = {0.1f, 20.0f, 84.0f, 330.0f};
constexpr std::uint32_t kStaticNode = UINT32_MAX;
constexpr VkFormat kGroundColorFormat = VK_FORMAT_R8G8B8A8_UNORM, kGroundTiltFormat = VK_FORMAT_R16G16_SFLOAT;
// M9 field bus; the same numbers as in world_fields.slangh.
constexpr std::uint32_t kWindLevels = 3, kWindSide = 64, kWindTall = 32, kMarkLevels = 3, kMarkSide = 256;
constexpr double kWindCell[kWindLevels] = {1.0, 4.0, 16.0}, kMarkCell[kMarkLevels] = {0.25, 1.0, 4.0};
constexpr VkFormat kFieldFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr float kFieldStep = 1.0f / 60.0f; // the visual clock counts frames, like the temporal filters
constexpr std::uint32_t kFirstMirror = 32; // of kLightTypes: the mirrored view, how far it is, and the report of visible water
constexpr std::array<VkDescriptorType, 35> kLightTypes{ // set 1 in world_common.slangh
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER,
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
    VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER,
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
    VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER,
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
    VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
constexpr std::array<VkDescriptorType, 12> kFogTypes{ // set 0 in world_fog.slang
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
    VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE};
constexpr std::array<VkDescriptorType, 11> kAirTypes{ // set 0 in world_air.slang
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
    VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE};
constexpr std::uint32_t kClothReaders = 2; // storage buffers behind them, for the vertex stage: bindings 21 and 22
constexpr std::array<VkDescriptorType, 5> kFieldReaders{ // bindings 16 to 20 of world_geometry.slang
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER};
constexpr std::array<VkDescriptorType, 4> kWaterReaders{ // bindings 23 to 26: pondweed lies in the current
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE};
constexpr std::uint32_t kFirstWater = 16 + static_cast<std::uint32_t>(kFieldReaders.size()) + kClothReaders;
static_assert(kTile * kTile + 64 * 64 + 32 * 32 + 16 * 16 + 8 * 8 + 4 * 4 == kViewTexels);

struct FieldUniforms { // world_fields.slangh
    float wind[4], drift[4], weather[4];
    std::uint32_t info[4];
    float origin[4], eye[4], wind_min[3][4];
    std::int32_t wind_shift[3][4], mark_min[3][4], mark_wrap[3][4];
};
static_assert(sizeof(FieldUniforms) == 288);
struct FieldSource { float place[4], velocity[4], effect[4]; };
struct WorldPass { // set 0 binding 1 of world_geometry.slang
    float csm_vp_r[3][4][4], sun_dir[4], foliage[4], card_extent[world::kFoliageSpeciesCount][4];
    std::uint32_t limits[4];
    float shadow[4], mirror[4];
};
struct WorldUniforms { // world_common.slangh
    float delta_aerial[4], sea[4], sun_color[4], bvh_offset[4];
    std::int32_t surface[3][4];
    float csm[4], card_extent[world::kFoliageSpeciesCount][4], biome[4], fog[4];
    std::int32_t ground[GroundPages::kLevels][4];
    float ground_info[4], fog_volume[4], cloud_layer[4], cloud_shadow[4], mirror[4];
};
struct GroundWork { float corner[2], texel; std::uint32_t place, first, pad[3]; }; // ground_page.slang
struct WorldBatch { float origin[3]; std::uint32_t first, count, kind, pad0, pad1; };
struct WorldChunk { std::uint32_t batch, offset; };
static_assert(sizeof(WorldBatch) == 32 && sizeof(WorldChunk) == 8);

std::uint64_t now_ns() noexcept {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
template<class F> void parallel(core::JobSystem* jobs, std::uint32_t count, F&& f) {
    auto thunk = [](std::uint32_t a, std::uint32_t b, std::uint32_t, void* user) noexcept { for (; a < b; ++a) (*static_cast<std::remove_reference_t<F>*>(user))(a); };
    if (!jobs || jobs->worker_count() == 0 || jobs->parallel_for(count, 1, thunk, &f) != SAGE2_OK)
        for (std::uint32_t i = 0; i < count; ++i) f(i);
}
// Vertex clustering: ornament vanishes, silhouette and mass stay. Carved props defeat
// edge-collapse simplification, so distant and shadow-only copies use this instead.
std::vector<GpuTriangle> coarsen(const std::vector<GpuTriangle>& in, float cell) {
    struct Sum { math::Vec3 p{}; float n{}; };
    std::map<std::array<int, 3>, Sum> grid;
    const auto key = [&](const float* v) { return std::array<int, 3>{static_cast<int>(std::lround(v[0] / cell)), static_cast<int>(std::lround(v[1] / cell)), static_cast<int>(std::lround(v[2] / cell))}; };
    for (const auto& t : in) for (const float* v : {t.v0, t.v1, t.v2}) { auto& s = grid[key(v)]; s.p = s.p + math::Vec3{v[0], v[1], v[2]}; s.n += 1.0f; }
    std::map<std::array<std::array<int, 3>, 3>, bool> seen;
    std::vector<GpuTriangle> out;
    for (auto t : in) {
        const auto a = key(t.v0), b = key(t.v1), c = key(t.v2);
        if (a == b || b == c || a == c) continue;
        auto id = std::array{a, b, c};
        std::rotate(id.begin(), std::min_element(id.begin(), id.end()), id.end()); // keeps winding, so thin walls keep both faces
        if (!seen.emplace(id, true).second) continue;
        math::Vec3 p[3];
        int k = 0;
        for (float* v : {t.v0, t.v1, t.v2}) { const auto& s = grid[k == 0 ? a : k == 1 ? b : c]; p[k] = s.p * (1.0f / s.n); v[0] = p[k].x; v[1] = p[k].y; v[2] = p[k].z; ++k; }
        const math::Vec3 g = math::cross(p[1] - p[0], p[2] - p[0]);
        if (math::length(g) < 1e-7f) continue;
        out.push_back(t);
    }
    return out;
}
std::uint32_t oct8(math::Vec3 n) noexcept {
    const auto e = oct_encode(n);
    const auto q = [](float v) { return static_cast<std::uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return q(e[0]) | (q(e[1]) << 8);
}
} // namespace

WorldLook world_look(const world::World& world, const Sage2AtmosphereSettings& user, WorldPos camera) noexcept {
    WorldLook out{};
    out.atmosphere = user;
    auto& a = out.atmosphere;
    a.enabled = 1u;
    a.sun_disc_radius_deg = 0.0f; // the disc is drawn analytically; a LUT texel is far too coarse
    a.camera_altitude_km = static_cast<float>(std::clamp(camera.y * 0.001, 0.002, 20.0));
    if (!world.settings().biome_atmosphere) return out;
    const auto look = world::blend_look(world.camera_biome(), world.generator().biomes());
    a.sun_elevation_deg = look.sun_elevation; a.sun_azimuth_deg = look.sun_azimuth; a.sun_intensity = look.sun_intensity;
    a.rayleigh_scale = look.rayleigh; a.mie_scale = look.mie; a.aerial_strength = user.aerial_strength * look.aerial;
    out.exposure_ev = look.exposure_ev;
    out.grade = true;
    for (int i = 0; i < 3; ++i) { out.gain_sat[i] = look.gain[i]; out.lift_con[i] = look.lift[i]; }
    out.gain_sat[3] = look.saturation; out.lift_con[3] = look.contrast;
    float total = 1e-6f;
    for (const float w : world.camera_biome()) total += w;
    for (std::size_t b = 0; b < world.camera_biome().size(); ++b) out.cubes[b] = world.camera_biome()[b] / total;
    out.fog = {look.fog_density * user.aerial_strength, look.fog_base, look.fog_falloff};
    return out;
}

// ---- Ranges ------------------------------------------------------------------
std::uint32_t WorldRenderer::Ranges::allocate(std::uint32_t count) {
    if (!count) return 0;
    for (auto it = free_.begin(); it != free_.end(); ++it) {
        if (it->second < count) continue;
        const auto [first, size] = *it;
        free_.erase(it);
        if (size > count) free_[first + count] = size - count;
        left_ -= count;
        return first;
    }
    return UINT32_MAX;
}
void WorldRenderer::Ranges::release(std::uint32_t first, std::uint32_t count) {
    if (!count) return;
    left_ += count;
    auto next = free_.lower_bound(first);
    if (next != free_.end() && first + count == next->first) { count += next->second; next = free_.erase(next); }
    if (next != free_.begin()) {
        const auto prev = std::prev(next);
        if (prev->first + prev->second == first) { prev->second += count; return; }
    }
    free_[first] = count;
}

// ---- Resources ---------------------------------------------------------------
bool WorldRenderer::make_buffer(Buf& b, VkDeviceSize bytes, VkBufferUsageFlags usage, Memory memory) {
    free_buffer(b);
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = std::max<VkDeviceSize>(bytes, 256); ci.usage = usage;
    VmaAllocationCreateInfo ai{};
    ai.usage = memory == Memory::Readback ? VMA_MEMORY_USAGE_AUTO : VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (memory == Memory::Upload) ai.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    if (memory == Memory::Readback) ai.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(allocator_, &ci, &ai, &b.buffer, &b.alloc, &info) != VK_SUCCESS) { b = {}; return false; }
    b.mapped = info.pMappedData; b.size = ci.size;
    return memory == Memory::Gpu || b.mapped;
}
// Host-cached because workers read back what they decode: checksums, validation, colliders.
class WorldRenderer::StagingPages final : public world::PageArena {
public:
    static constexpr std::uint32_t kPages = 512; // 32 MiB; a full pool falls back to the heap and a copy
    [[nodiscard]] bool create(VmaAllocator allocator) {
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size = VkDeviceSize{kPages} * kClusterPageBytes; ci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo ai{};
        ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST; ai.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
        VmaAllocationInfo info{};
        if (vmaCreateBuffer(allocator, &ci, &ai, &buffer_, &alloc_, &info) != VK_SUCCESS) return false;
        allocator_ = allocator; base_ = static_cast<std::uint32_t*>(info.pMappedData);
        free_.reset(kPages);
        return base_ != nullptr;
    }
    // The world has let go of every block by now: World::set_sink() waits for its workers.
    void destroy() noexcept {
        const std::lock_guard lock{mutex_};
        if (buffer_) vmaDestroyBuffer(allocator_, buffer_, alloc_);
        buffer_ = {}; base_ = nullptr;
    }
    std::uint32_t* acquire(std::uint32_t pages) noexcept override {
        const std::lock_guard lock{mutex_};
        if (!base_) return nullptr;
        const auto first = free_.allocate(pages);
        return first == UINT32_MAX ? nullptr : base_ + std::size_t{first} * kClusterPageWords;
    }
    void release(std::uint32_t* words, std::uint32_t pages) noexcept override {
        const std::lock_guard lock{mutex_};
        if (base_) free_.release(static_cast<std::uint32_t>((words - base_) / kClusterPageWords), pages);
    }
    // Makes one decoded page visible to the device and says where it is.
    [[nodiscard]] Copy source(const std::uint32_t* words, VkDeviceSize to) const {
        const auto at = static_cast<VkDeviceSize>(words - base_) * 4u;
        (void)vmaFlushAllocation(allocator_, alloc_, at, kClusterPageBytes);
        return {buffer_, at, to, kClusterPageBytes};
    }
private:
    std::mutex mutex_;
    Ranges free_;
    VmaAllocator allocator_{};
    VkBuffer buffer_{};
    VmaAllocation alloc_{};
    std::uint32_t* base_{};
};
std::shared_ptr<world::PageArena> WorldRenderer::arena() { return staging_pages_; }

void WorldRenderer::free_buffer(Buf& b) noexcept {
    if (b.buffer) vmaDestroyBuffer(allocator_, b.buffer, b.alloc);
    b = {};
}

bool WorldRenderer::make_shadow_map() {
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D; ci.format = VK_FORMAT_D32_SFLOAT; ci.extent = {kCsmSize, kCsmSize, 1};
    ci.mipLevels = 1; ci.arrayLayers = 3; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (vmaCreateImage(allocator_, &ci, &ai, &csm_, &csm_alloc_, nullptr) != VK_SUCCESS) return false;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = csm_; vi.format = ci.format; vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    vi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 3};
    if (d_->vkCreateImageView(device_, &vi, nullptr, &csm_view_) != VK_SUCCESS) return false;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    for (std::uint32_t c = 0; c < 3; ++c) {
        vi.subresourceRange.baseArrayLayer = c; vi.subresourceRange.layerCount = 1;
        if (d_->vkCreateImageView(device_, &vi, nullptr, &csm_layer_[c]) != VK_SUCCESS) return false;
    }
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    return d_->vkCreateSampler(device_, &si, nullptr, &csm_sampler_) == VK_SUCCESS;
}

bool WorldRenderer::make_ground(std::span<const std::uint32_t> spv) {
    for (auto [image, format] : {std::pair{&ground_color_, kGroundColorFormat}, std::pair{&ground_tilt_, kGroundTiltFormat}}) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D; ci.format = format; ci.extent = {GroundPages::kAtlasTexels, GroundPages::kAtlasTexels, 1};
        ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateImage(allocator_, &ci, &ai, &image->image, &image->alloc, nullptr) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image->image; vi.format = format; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (d_->vkCreateImageView(device_, &vi, nullptr, &image->view) != VK_SUCCESS) return false;
    }
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (d_->vkCreateSampler(device_, &si, nullptr, &ground_sampler_) != VK_SUCCESS) return false;
    const VkDescriptorSetLayoutBinding b[3] = {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                                               {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                                               {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 3; dl.pBindings = b;
    if (d_->vkCreateDescriptorSetLayout(device_, &dl, nullptr, &ground_layout_) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = pool_desc_; da.descriptorSetCount = 1; da.pSetLayouts = &ground_layout_;
    if (d_->vkAllocateDescriptorSets(device_, &da, &ground_set_) != VK_SUCCESS) return false;
    const VkDescriptorSetLayout layouts[2] = {ground_layout_, light_layout_};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 2; pl.pSetLayouts = layouts;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &ground_pl_) != VK_SUCCESS) return false;
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = spv.size_bytes(); mi.pCode = spv.data();
    VkShaderModule m{};
    if (spv.empty() || d_->vkCreateShaderModule(device_, &mi, nullptr, &m) != VK_SUCCESS) return false;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, "ground_page_main", nullptr};
    ci.layout = ground_pl_;
    const VkResult r = d_->vkCreateComputePipelines(device_, cache_, 1, &ci, nullptr, &ground_pipe_);
    d_->vkDestroyShaderModule(device_, m, nullptr);
    return r == VK_SUCCESS;
}

// Decides which pages of the ground the GPU composites this frame.
void WorldRenderer::plan_ground(WorldPos eye, WorldPos origin) {
    ground_.move(eye.x, eye.z);
    const auto* keys = static_cast<const std::int32_t*>(surface_keys_.mapped);
    const auto resident = [&](std::uint32_t level, double x, double z) {
        const double size = world::kSurfaceTexel[level] * world::kSurfaceTileTexels;
        const auto tx = static_cast<std::int32_t>(std::floor(x / size)), tz = static_cast<std::int32_t>(std::floor(z / size));
        const auto* key = keys + std::size_t{level * 64 + static_cast<std::uint32_t>(tz & 7) * 8 + static_cast<std::uint32_t>(tx & 7)} * 2;
        return key[0] == tx && key[1] == tz;
    };
    const auto work = ground_.plan([&](const GroundPages::Page& p) {
        const double size = GroundPages::page_size(p.level), x = p.x * size, z = p.z * size;
        for (std::uint32_t l = GroundPages::surface_level(p.level); l < world::kSurfaceLevels; ++l) {
            const double pad = 2.0 * world::kSurfaceTexel[l] + GroundPages::kBorder * GroundPages::texel_size(p.level);
            if (resident(l, x - pad, z - pad) && resident(l, x + size + pad, z - pad) && resident(l, x - pad, z + size + pad) && resident(l, x + size + pad, z + size + pad)) return l;
        }
        return GroundPages::kNoSource;
    });
    auto* out = static_cast<GroundWork*>(ground_work_.mapped);
    constexpr std::uint32_t pitch = GroundPages::kTexels + 2 * GroundPages::kBorder;
    for (std::size_t i = 0; i < work.size(); ++i) {
        const auto& [slot, p] = work[i];
        const double size = GroundPages::page_size(p.level), texel = GroundPages::texel_size(p.level);
        out[i] = {{static_cast<float>(p.x * size - origin.x - GroundPages::kBorder * texel), static_cast<float>(p.z * size - origin.z - GroundPages::kBorder * texel)}, static_cast<float>(texel),
                  slot % GroundPages::kAtlasPages * pitch | (slot / GroundPages::kAtlasPages * pitch) << 16, GroundPages::surface_level(p.level), {}};
    }
    ground_count_ = static_cast<std::uint32_t>(work.size());
    (void)vmaFlushAllocation(allocator_, ground_work_.alloc, 0, VK_WHOLE_SIZE);
    std::memcpy(ground_table_.mapped, ground_.table().data(), ground_.table().size_bytes());
    (void)vmaFlushAllocation(allocator_, ground_table_.alloc, 0, VK_WHOLE_SIZE);
}

// ---- M9 field bus --------------------------------------------------------------
bool WorldRenderer::make_fields(const WorldShadersSpv& spv) {
    const auto make = [&](Image& image, VkExtent3D extent, std::uint32_t layers) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = extent.depth > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D; ci.format = kFieldFormat; ci.extent = extent;
        ci.mipLevels = 1; ci.arrayLayers = layers; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateImage(allocator_, &ci, &ai, &image.image, &image.alloc, nullptr) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image.image; vi.format = kFieldFormat; vi.viewType = extent.depth > 1 ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
        return d_->vkCreateImageView(device_, &vi, nullptr, &image.view) == VK_SUCCESS;
    };
    constexpr VkExtent3D air{kWindSide, kWindTall, kWindSide * kWindLevels};
    if (!make(field_push_[0], air, 1) || !make(field_push_[1], air, 1) || !make(field_air_, air, 1) || !make(field_marks_, {kMarkSide, kMarkSide, 1}, kMarkLevels)) return false;
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (d_->vkCreateSampler(device_, &si, nullptr, &field_clamp_) != VK_SUCCESS) return false;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    if (d_->vkCreateSampler(device_, &si, nullptr, &field_wrap_) != VK_SUCCESS) return false;

    constexpr VkDescriptorType types[7] = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER,
                                           VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    VkDescriptorSetLayoutBinding b[7]{};
    for (std::uint32_t i = 0; i < 7; ++i) b[i] = {i, types[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 7; dl.pBindings = b;
    if (d_->vkCreateDescriptorSetLayout(device_, &dl, nullptr, &field_layout_) != VK_SUCCESS) return false;
    const VkDescriptorSetLayout pair[2] = {field_layout_, field_layout_}, layouts[2] = {field_layout_, light_layout_};
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = pool_desc_; da.descriptorSetCount = 2; da.pSetLayouts = pair;
    if (d_->vkAllocateDescriptorSets(device_, &da, field_set_) != VK_SUCCESS) return false;
    const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 2; pl.pSetLayouts = layouts; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &push;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &field_pl_) != VK_SUCCESS) return false;
    const auto pipeline = [&](std::span<const std::uint32_t> code, const char* entry, VkPipeline& out) {
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize = code.size_bytes(); mi.pCode = code.data();
        VkShaderModule m{};
        if (code.empty() || d_->vkCreateShaderModule(device_, &mi, nullptr, &m) != VK_SUCCESS) return false;
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, entry, nullptr};
        ci.layout = field_pl_;
        const VkResult r = d_->vkCreateComputePipelines(device_, cache_, 1, &ci, nullptr, &out);
        d_->vkDestroyShaderModule(device_, m, nullptr);
        return r == VK_SUCCESS;
    };
    return pipeline(spv.field_wind_cs, "field_wind_main", field_wind_pipe_) && pipeline(spv.field_marks_cs, "field_marks_main", field_marks_pipe_);
}

// Centres the clipmaps on the camera and writes this frame's weather and impulses for the GPU.
void WorldRenderer::plan_fields(const Frame& frame, WorldPos eye, WorldPos origin) {
    auto& bus = *frame.fields;
    bus.frame(kFieldStep);
    const auto& s = bus.weather();
    const auto wind = bus.visual_wind();
    field_run_ = bus.settings().cosmetic_fields != 0;
    if (!field_run_) { field_history_ = false; bus.lose_probe(); }
    field_history_was_ = field_history_;
    wind_corner_was_ = wind_corner_; mark_corner_was_ = mark_corner_;
    field_eye_ = eye;

    FieldUniforms u{};
    u.wind[0] = wind.mean_x; u.wind[1] = wind.mean_z; u.wind[2] = wind.gustiness; u.wind[3] = wind.turbulence;
    u.drift[0] = wind.offset_x; u.drift[1] = wind.offset_z; u.drift[2] = wind.evolve; u.drift[3] = kFieldStep;
    u.weather[0] = s.wetness; u.weather[1] = s.standing_water; u.weather[2] = s.snow_depth_m; u.weather[3] = s.ice;
    const double at[3] = {eye.x, eye.y, eye.z}, zero[3] = {origin.x, origin.y, origin.z};
    for (std::size_t i = 0; i < 3; ++i) { u.origin[i] = static_cast<float>(world::wrap_wind(zero[i])); u.eye[i] = static_cast<float>(at[i] - zero[i]); }
    u.eye[3] = static_cast<float>(frame.world->sample_surface(eye).height - origin.y);
    constexpr std::int64_t half[3] = {kWindSide / 2, kWindTall / 2, kWindSide / 2};
    for (std::size_t l = 0; l < kWindLevels; ++l) {
        for (std::size_t i = 0; i < 3; ++i) {
            wind_corner_[l][i] = static_cast<std::int64_t>(std::floor(at[i] / kWindCell[l])) - half[i];
            u.wind_min[l][i] = static_cast<float>(static_cast<double>(wind_corner_[l][i]) * kWindCell[l] - zero[i]);
            u.wind_shift[l][i] = static_cast<std::int32_t>(std::clamp<std::int64_t>(wind_corner_[l][i] - wind_corner_was_[l][i], -4096, 4096));
        }
        u.wind_min[l][3] = static_cast<float>(1.0 / kWindCell[l]);
    }
    for (std::size_t l = 0; l < kMarkLevels; ++l)
        for (std::size_t i = 0; i < 2; ++i) {
            const double p = i ? eye.z : eye.x, o = i ? origin.z : origin.x;
            const auto base = static_cast<std::int64_t>(std::floor(o / kMarkCell[l])); // exact: the origin lies on a 256 m lattice
            mark_corner_[l][i] = static_cast<std::int64_t>(std::floor(p / kMarkCell[l])) - kMarkSide / 2;
            u.mark_min[l][i] = static_cast<std::int32_t>(mark_corner_[l][i] - base);
            u.mark_min[l][2 + i] = static_cast<std::int32_t>(std::clamp<std::int64_t>(mark_corner_was_[l][i] - base, -(1 << 28), 1 << 28));
            u.mark_wrap[l][i] = static_cast<std::int32_t>(base & (kMarkSide - 1));
        }
    auto* out = static_cast<FieldSource*>(field_sources_.mapped);
    if (field_run_)
        for (const auto& src : bus.sources()) {
            const auto& i = src.impulse;
            const WorldPos p = WorldPos{i.position.x, i.position.y, i.position.z} - origin;
            const float strength = i.duration_s > 0.0f ? std::clamp(src.left / i.duration_s, 0.0f, 1.0f) : 1.0f;
            out[u.info[0]++] = {{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z), 1.0f / i.radius_m},
                                {i.velocity.x, i.velocity.y, i.velocity.z, i.outward_mps}, {i.lift_mps, i.heat, i.press, strength}};
        }
    field_source_count_ = u.info[0];
    near_sources_.assign(bus.sources().begin(), bus.sources().end()); // before some of them go
    bus.expire(kFieldStep);
    u.info[1] = field_run_ ? 1u : 0u; u.info[2] = field_history_ ? 1u : 0u;
    (void)vmaFlushAllocation(allocator_, field_sources_.alloc, 0, VK_WHOLE_SIZE);
    std::memcpy(field_ubo_.mapped, &u, sizeof u);
    (void)vmaFlushAllocation(allocator_, field_ubo_.alloc, 0, VK_WHOLE_SIZE);
}

void WorldRenderer::record_fields(RenderGraph& rg) {
    const auto import = [&](const char* name, const Image& image, bool volume) {
        GraphImageDesc d{};
        d.width = volume ? kWindSide : kMarkSide; d.height = volume ? kWindTall : kMarkSide;
        d.depth = volume ? kWindSide * kWindLevels : 1; d.layers = volume ? 1 : kMarkLevels;
        d.vk_format = kFieldFormat; d.vk_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT; d.bytes_per_pixel = 8;
        return rg.import_image(name, d, reinterpret_cast<std::uint64_t>(image.image), reinterpret_cast<std::uint64_t>(image.view),
                               field_images_ready_ ? GraphAccess::ComputeSampledRead : GraphAccess::Undefined, field_images_ready_);
    };
    const GraphResourceId push[2] = {import("world_field_push_a", field_push_[0], true), import("world_field_push_b", field_push_[1], true)};
    rg_field_air_ = import("world_field_air", field_air_, true);
    rg_field_marks_ = import("world_field_marks", field_marks_, false);
    // Readers have the images bound even when the fields are off, so the first frame gives them a layout in any case.
    if (!field_images_ready_) {
        const auto clear = rg.add_pass("WorldFieldClear", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            auto& s = *static_cast<WorldRenderer*>(user);
            const VkClearColorValue none{};
            for (const Image* i : {&s.field_push_[0], &s.field_push_[1], &s.field_air_, &s.field_marks_}) {
                const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, i == &s.field_marks_ ? kMarkLevels : 1u};
                ctx.d->vkCmdClearColorImage(ctx.cmd, i->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &none, 1, &all);
            }
            return SAGE2_OK;
        }, this);
        for (const auto id : {push[0], push[1], rg_field_air_, rg_field_marks_}) (void)rg.use(clear, id, GraphAccess::ImageTransferDst);
    }
    field_images_were_ready_ = field_images_ready_;
    field_images_ready_ = true;
    field_was_run_ = field_run_;
    if (field_run_) {
        field_flip_ ^= 1u;
        const auto wind = rg.add_pass("WorldFieldWind", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            auto& s = *static_cast<WorldRenderer*>(user);
            const VkDescriptorSet sets[2] = {s.field_set_[s.field_flip_], s.light_set_};
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.field_wind_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.field_pl_, 0, 2, sets, 0, nullptr);
            ctx.d->vkCmdDispatch(ctx.cmd, kWindSide / 8, kWindTall / 4, kWindSide * kWindLevels / 8);
            return SAGE2_OK;
        }, this);
        (void)rg.use(wind, push[1 - field_flip_], GraphAccess::ComputeSampledRead);
        (void)rg.use(wind, push[field_flip_], GraphAccess::ComputeStorageWrite);
        (void)rg.use(wind, rg_field_air_, GraphAccess::ComputeStorageWrite);
        const auto marks = rg.add_pass("WorldFieldMarks", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            auto& s = *static_cast<WorldRenderer*>(user);
            const VkDescriptorSet sets[2] = {s.field_set_[s.field_flip_], s.light_set_};
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.field_marks_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.field_pl_, 0, 2, sets, 0, nullptr);
            for (std::uint32_t l = kMarkLevels; l-- > 0;) {
                const std::uint32_t level[4] = {l};
                ctx.d->vkCmdPushConstants(ctx.cmd, s.field_pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof level, level);
                ctx.d->vkCmdDispatch(ctx.cmd, kMarkSide / 8, kMarkSide / 8, 1);
                if (!l) break;
                VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2}; // the next finer level reads this one
                mb.srcStageMask = mb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
                ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
            }
            return SAGE2_OK;
        }, this);
        (void)rg.use(marks, rg_field_marks_, GraphAccess::ComputeStorageReadWrite);
        field_history_ = true;
    }
    rg_field_push_ = push[field_flip_];
    for (const auto id : {push[0], push[1], rg_field_air_, rg_field_marks_}) (void)rg.export_resource(id, GraphAccess::ComputeSampledRead);
}

// ---- M9 fog volume -------------------------------------------------------------
bool WorldRenderer::make_fog(const WorldShadersSpv& spv) {
    for (Image* image : {&fog_cells_[0], &fog_cells_[1], &fog_sums_}) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_3D; ci.format = kFieldFormat; ci.extent = {kFogWide, kFogHigh, kFogDeep};
        ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateImage(allocator_, &ci, &ai, &image->image, &image->alloc, nullptr) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image->image; vi.format = kFieldFormat; vi.viewType = VK_IMAGE_VIEW_TYPE_3D; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (d_->vkCreateImageView(device_, &vi, nullptr, &image->view) != VK_SUCCESS) return false;
    }
    VkDescriptorSetLayoutBinding b[kFogTypes.size()]{};
    for (std::uint32_t i = 0; i < kFogTypes.size(); ++i) b[i] = {i, kFogTypes[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = static_cast<std::uint32_t>(kFogTypes.size()); dl.pBindings = b;
    if (d_->vkCreateDescriptorSetLayout(device_, &dl, nullptr, &fog_layout_) != VK_SUCCESS) return false;
    const VkDescriptorSetLayout four[4] = {fog_layout_, fog_layout_, fog_layout_, fog_layout_}, layouts[2] = {fog_layout_, light_layout_};
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = pool_desc_; da.descriptorSetCount = 4; da.pSetLayouts = four;
    if (d_->vkAllocateDescriptorSets(device_, &da, &fog_set_[0][0]) != VK_SUCCESS) return false;
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 2; pl.pSetLayouts = layouts;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &fog_pl_) != VK_SUCCESS) return false;
    const auto pipeline = [&](std::span<const std::uint32_t> code, const char* entry, VkPipeline& out) {
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize = code.size_bytes(); mi.pCode = code.data();
        VkShaderModule m{};
        if (code.empty() || d_->vkCreateShaderModule(device_, &mi, nullptr, &m) != VK_SUCCESS) return false;
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, entry, nullptr};
        ci.layout = fog_pl_;
        const VkResult r = d_->vkCreateComputePipelines(device_, cache_, 1, &ci, nullptr, &out);
        d_->vkDestroyShaderModule(device_, m, nullptr);
        return r == VK_SUCCESS;
    };
    return pipeline(spv.fog_scatter_cs, "fog_scatter_main", fog_scatter_pipe_) && pipeline(spv.fog_integrate_cs, "fog_integrate_main", fog_integrate_pipe_);
}

void WorldRenderer::plan_fog(const Frame& frame, WorldPos eye, WorldPos origin, WorldPos moved, math::Vec3 sun) {
    const auto& cam = *frame.camera;
    const float mist = frame.fields->weather().mist;
    fog_run_ = frame.fields->settings().plain_haze == 0 && (frame.look->fog.density > 0.0f || mist > 0.0f);
    air_run_ = fog_run_ && field_run_ && mist > 0.0f; // without mist nothing would show what the grid does
    if (!air_run_) air_history_ = false;
    if (!fog_run_) { fog_settled_ = 0; return; }
    if (fog_sky_ != frame.sky_view) { // the last frame has left the GPU, so the sets are free to change
        fog_sky_ = frame.sky_view;
        const auto lights = lighting_.light_buffers();
        for (std::uint32_t f = 0; f < 2; ++f)
            for (std::uint32_t p = 0; p < 2; ++p) {
                const VkDescriptorBufferInfo buffers[kFogTypes.size()] = {{fog_ubo_.buffer, 0, VK_WHOLE_SIZE}, {}, {}, {}, {}, {}, {}, {},
                                                                          {lights[0], 0, VK_WHOLE_SIZE}, {lights[1], 0, VK_WHOLE_SIZE}, {lights[2], 0, VK_WHOLE_SIZE}};
                constexpr auto ro = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, rw = VK_IMAGE_LAYOUT_GENERAL;
                const VkDescriptorImageInfo images[kFogTypes.size()] = {{}, {field_clamp_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED},
                    {VK_NULL_HANDLE, fog_cells_[1 - f].view, ro}, {VK_NULL_HANDLE, fog_cells_[f].view, rw}, {VK_NULL_HANDLE, fog_cells_[f].view, ro}, {VK_NULL_HANDLE, fog_sums_.view, rw},
                    {VK_NULL_HANDLE, fog_sky_, ro}, {VK_NULL_HANDLE, field_push_[p].view, ro}, {}, {}, {}, {VK_NULL_HANDLE, air_state_.view, ro}};
                VkWriteDescriptorSet w[kFogTypes.size()]{};
                for (std::uint32_t i = 0; i < kFogTypes.size(); ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, fog_set_[f][p], i, 0, 1, kFogTypes[i], &images[i], &buffers[i], nullptr};
                d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(kFogTypes.size()), w, 0, nullptr);
            }
    }
    const WorldPos at = eye - origin;
    const float fov = math::resolve_fov_y_deg(cam.fov_y_deg, cam.focal_length_mm) * math::kDegToRad, aspect = static_cast<float>(frame.width) / static_cast<float>(std::max(1u, frame.height));
    const auto view = fog_view({static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)}, cam.yaw_deg, cam.pitch_deg, fov, aspect);
    FogUniforms u{};
    fog_look(u, view, fog_view_was_, {static_cast<float>(moved.x), static_cast<float>(moved.y), static_cast<float>(moved.z)}, fog_settled_, lighting_.temporal_frame());
    fog_view_was_ = view;
    fog_settled_ = std::min(fog_settled_ + 1, kFogFrames);
    u.jitter[3] = frame.lighting->enable_shadows ? 1.0f : 0.0f;
    u.sun[0] = sun.x; u.sun[1] = sun.y; u.sun[2] = sun.z; u.sun[3] = static_cast<float>(frame.lights.size() + lamps_.size());
    const float near_z = std::max(cam.near_plane, 0.1f), far_z = std::max(cam.far_plane, 160.0f); // as HybridLightingPipeline::record_passes builds its grid
    u.cluster[0] = near_z; u.cluster[1] = far_z; u.cluster[2] = static_cast<float>(kLightClustersZ) / std::log(far_z / near_z); u.cluster[3] = std::log(near_z);
    u.mist[0] = kMistPerMetre * mist; u.mist[1] = 1.0f / kMistHeight; u.mist[2] = static_cast<float>(world::kSeaLevel - origin.y); u.mist[3] = field_run_ ? mist : -mist;
    std::memcpy(u.csm_vp_r, cascades_, sizeof cascades_);
    if (air_run_) {
        plan_air(frame, eye, origin);
        std::memcpy(u.air, static_cast<const AirUniforms*>(air_ubo_.mapped)->corner, 12);
        u.air[3] = static_cast<float>(1.0 / kAirCell);
    }
    std::memcpy(fog_ubo_.mapped, &u, sizeof u);
    (void)vmaFlushAllocation(allocator_, fog_ubo_.alloc, 0, VK_WHOLE_SIZE);
}

// The clouds follow the weather; every reader of set 1 gets this frame's pictures of them.
bool WorldRenderer::plan_sea(const Frame& frame, WorldPos eye, WorldPos origin) {
    const auto& weather = frame.fields->weather();
    const auto& shore = frame.world->shore();
    if (!ocean_.plan({&shore, world::sea_model(weather.sea_wind_x, weather.sea_wind_z, shore), frame.fields->visual_time(), {origin.x, origin.y, origin.z}, {eye.x, eye.y, eye.z}})) return false;
    // Bound anew every frame: a buffer that takes the place of another may get its handle too, so equal handles prove nothing.
    const VkDescriptorBufferInfo info{ocean_.shore(), 0, VK_WHOLE_SIZE};
    const VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, light_set_, 21, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &info, nullptr};
    d_->vkUpdateDescriptorSets(device_, 1, &w, 0, nullptr);
    return true;
}
// Moving water around the player: only where a river, the shore or poured water is within reach, and only once the fine
// ground under the whole grid has arrived.
bool WorldRenderer::in_cascade(std::uint32_t cascade, math::Vec3 middle, float reach) const noexcept {
    for (int r = 0; r < 2; ++r) {
        const float* row = cascades_[cascade][r];
        const float at = row[0] * middle.x + row[1] * middle.y + row[2] * middle.z + row[3];
        if (std::abs(at) > 1.0f + reach * std::sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2])) return false;
    }
    return true;
}
void WorldRenderer::plan_cloth(const Frame& frame, WorldPos eye, WorldPos origin) {
    cloth_order_.clear();
    for (std::uint32_t i = 0; i < cloths_.size(); ++i) {
        const auto& c = cloths_[i];
        const double away = world::length(c.at - eye), size = std::max(c.shape.width, c.shape.height);
        if (away < std::min(kHangReach, 120.0 * size)) cloth_order_.push_back({away, i});
    }
    const std::size_t shown = std::min<std::size_t>(cloth_order_.size(), kClothSlots);
    std::partial_sort(cloth_order_.begin(), cloth_order_.begin() + static_cast<std::ptrdiff_t>(shown), cloth_order_.end());
    cloths_near_.clear();
    for (std::size_t i = 0; i < shown; ++i) cloths_near_.push_back(cloths_[cloth_order_[i].second]);

    // What moves is taken for a capsule along its longest side, the nearest first.
    std::vector<std::pair<double, ClothBodyNow>> near;
    for (const auto& b : frame.fields->bodies()) {
        const WorldPos mid = (b.low + b.high) * 0.5;
        const double half[3] = {(b.high.x - b.low.x) * 0.5, (b.high.y - b.low.y) * 0.5, (b.high.z - b.low.z) * 0.5};
        const std::size_t longest = half[1] >= half[0] && half[1] >= half[2] ? 1 : half[0] >= half[2] ? 0 : 2;
        const double thick = 0.5 * (half[(longest + 1) % 3] + half[(longest + 2) % 3]), rest = std::max(half[longest] - thick, 0.0);
        if (thick > 6.0) continue; // not something that passes through a curtain
        const WorldPos along{longest == 0 ? rest : 0.0, longest == 1 ? rest : 0.0, longest == 2 ? rest : 0.0};
        near.push_back({world::length(mid - eye), {b.id, mid - along, mid + along, static_cast<float>(thick)}});
    }
    std::sort(near.begin(), near.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    cloth_bodies_.clear();
    for (std::size_t i = 0; i < std::min<std::size_t>(near.size(), kClothBodies); ++i) cloth_bodies_.push_back(near[i].second);

    ClothFrame f{};
    f.cloths = cloths_near_; f.bodies = cloth_bodies_; f.origin = origin; f.eye = eye; f.time = frame.fields->visual_time();
    const math::Mat4 look = math::camera_transform({0, 0, 0}, frame.camera->yaw_deg, frame.camera->pitch_deg);
    f.forward = {-look.m[8], -look.m[9], -look.m[10]};
    const auto wind = frame.fields->visual_wind();
    f.wind = std::hypot(wind.mean_x, wind.mean_z);
    if (frame.fields->settings().cosmetic_fields != 0)
        for (const auto& s : frame.fields->sources()) {
            const auto& i = s.impulse;
            if (world::length(WorldPos{i.position.x, i.position.y, i.position.z} - eye) < kClothMoves + i.radius_m)
                f.wind = std::max({f.wind, std::abs(i.outward_mps), std::abs(i.lift_mps), std::hypot(i.velocity.x, i.velocity.y, i.velocity.z)});
        }
    cloth_.plan(f);

    // In the picture: a ball around each against the cone around the view.
    const float aspect = static_cast<float>(frame.width) / static_cast<float>(std::max(frame.height, 1u));
    const float tall = std::tan(math::resolve_fov_y_deg(frame.camera->fov_y_deg, frame.camera->focal_length_mm) * 0.5f * math::kDegToRad), wide = tall * std::sqrt(1.0f + aspect * aspect);
    const float open = std::sqrt(1.0f + wide * wide);
    const math::Vec3 at{frame.camera->position.x, frame.camera->position.y, frame.camera->position.z};
    const auto drawn = cloth_.drawn();
    for (std::size_t i = 0; i < drawn.size(); ++i) {
        const math::Vec3 to = drawn[i].middle - at;
        const float ahead = math::dot(to, f.forward), side = std::sqrt(std::max(math::dot(to, to) - ahead * ahead, 0.0f));
        cloth_seen_[i] = side - ahead * wide < drawn[i].reach * open;
    }
}
bool WorldRenderer::plan_near(const Frame& frame, WorldPos eye, WorldPos origin) {
    const auto& shore = frame.world->shore();
    const auto& rivers = frame.world->rivers();
    NearFrame f{};
    f.rivers = &rivers; f.swimmers = frame.fields->swimmers(); f.sources = near_sources_;
    for (std::size_t i = 0; i < 3; ++i) { const double o[3] = {origin.x, origin.y, origin.z}, e[3] = {eye.x, eye.y, eye.z}; f.origin[i] = o[i]; f.eye[i] = e[i]; }
    f.time = frame.fields->visual_time(); f.sea = world::kSeaLevel; f.has_sea = !shore.empty();
    if (!field_run_) f.sources = {};
    bool wet = false;
    double highest = -1e9, lowest = 1e9; // of the shore map under the grid
    if (!shore.empty()) for (int j = -4; j <= 4; ++j) for (int i = -4; i <= 4; ++i) {
        const double h = double{shore.ground(eye.x + i * 16.0, eye.z + j * 16.0)};
        highest = std::max(highest, h); lowest = std::min(lowest, h);
    }
    wet = lowest < 0.0 && highest > -6.0;                    // a coast
    wet = wet || (lowest < 0.0 && !f.swimmers.empty());      // open sea, but something moves in it
    for (const auto& n : rivers.nodes()) if (std::abs(n.x - eye.x) < kNearHalf + 20.0 && std::abs(n.z - eye.z) < kNearHalf + 20.0) f.settles = true;
    wet = wet || f.settles;
    for (const auto& s : f.sources) if (s.impulse.water_mps > 0.0f) near_poured_ = f.time;
    wet = wet || (f.time >= near_poured_ && f.time - near_poured_ < 600.0); // the ground drinks 1 m in some 40 minutes, but it spreads
    const double height = eye.y - std::max(frame.world->sample_surface(eye).height, world::kSeaLevel);
    f.runs = wet && height < 90.0 && frame.fields->settings().cosmetic_fields != 0;
    if (height < kSprayReach) f.foci = {&eye, 1}; // one viewer so far; the solver takes several
    const auto* keys = static_cast<const std::int32_t*>(surface_keys_.mapped);
    const auto tile = [](double v) { return static_cast<std::int32_t>(std::floor(v / (world::kSurfaceTexel[0] * world::kSurfaceTileTexels))); };
    for (std::int32_t z = tile(eye.z - kNearHalf - 2.0); f.runs && z <= tile(eye.z + kNearHalf + 2.0); ++z)
        for (std::int32_t x = tile(eye.x - kNearHalf - 2.0); x <= tile(eye.x + kNearHalf + 2.0); ++x) {
            const auto* key = keys + (static_cast<std::size_t>(z & 7) * 8 + static_cast<std::size_t>(x & 7)) * 2;
            f.runs = f.runs && key[0] == x && key[1] == z;
        }
    std::vector<NearBox> boxes;
    if (f.runs && has_proxy_) { // rocks, piers and walls
        const WorldPos move = proxy_origin_ - origin, at = eye - origin;
        const float shift[3] = {static_cast<float>(move.x), static_cast<float>(move.y), static_cast<float>(move.z)}, ex = static_cast<float>(at.x), ez = static_cast<float>(at.z);
        std::vector<std::pair<float, NearBox>> near;
        for (const auto& b : lighting_.proxy_bvh().boxes()) {
            if (b.albedo_style[3] == 16.0f) continue;
            NearBox o{};
            for (std::size_t a = 0; a < 3; ++a) { // a box is wider than what stands in it
                const float lo = b.bmin_rough[a] + shift[a], hi = b.bmax_metal[a] + shift[a], in = a == 1 ? 0.0f : std::min((hi - lo) * 0.12f, 0.4f);
                o.low[a] = lo + in; o.high[a] = hi - in;
            }
            const float dx = std::max({o.low[0] - ex, ex - o.high[0], 0.0f}), dz = std::max({o.low[2] - ez, ez - o.high[2], 0.0f});
            const WorldPos mid{origin.x + double{o.low[0] + o.high[0]} * 0.5, 0.0, origin.z + double{o.low[2] + o.high[2]} * 0.5};
            if (std::max(dx, dz) > static_cast<float>(kNearHalf)) continue;
            // Only what stands where water can be: the grid has room for few.
            const auto river = rivers.at(mid.x, mid.z);
            const bool coast = !shore.empty() && shore.ground(mid.x, mid.z) < 1.5f && double{o.low[1]} + origin.y < 2.0;
            const bool poured = f.time - near_poured_ < 600.0 && f.time >= near_poured_;
            if (!coast && !poured && !(river.water && double{o.low[1]} + origin.y < river.level)) continue;
            near.push_back({dx * dx + dz * dz, o});
        }
        const auto count = std::min<std::size_t>(near.size(), kNearBoxes);
        std::partial_sort(near.begin(), near.begin() + static_cast<std::ptrdiff_t>(count), near.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (std::size_t i = 0; i < count; ++i) boxes.push_back(near[i].second);
    }
    f.boxes = boxes;
    if (!near_.plan(f)) return false;
    // Every frame, as in plan_sea(). With the freed table still bound, a pixel would walk garbage for as long as it likes.
    const VkDescriptorBufferInfo info[2] = {{near_.river_nodes(), 0, VK_WHOLE_SIZE}, {near_.river_table(), 0, VK_WHOLE_SIZE}};
    VkWriteDescriptorSet w[4];
    for (std::uint32_t i = 0; i < 4; ++i)
        w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, i < 2 ? light_set_ : set_, i < 2 ? 26 + i : kFirstWater + i - 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &info[i % 2], nullptr};
    d_->vkUpdateDescriptorSets(device_, 4, w, 0, nullptr);
    return true;
}
bool WorldRenderer::plan_clouds(const Frame& frame, WorldPos eye, WorldPos origin, WorldPos moved, math::Vec3 sun, const float* sunlight) {
    const auto& weather = frame.fields->weather();
    const auto& cam = *frame.camera;
    const WorldPos at = eye - origin;
    const float fov = math::resolve_fov_y_deg(cam.fov_y_deg, cam.focal_length_mm) * math::kDegToRad, aspect = static_cast<float>(frame.width) / static_cast<float>(std::max(1u, frame.height));
    CloudFrame c{};
    c.view = fog_view({static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)}, cam.yaw_deg, cam.pitch_deg, fov, aspect);
    c.origin[0] = origin.x; c.origin[1] = origin.y; c.origin[2] = origin.z; c.moved[0] = moved.x; c.moved[1] = moved.y; c.moved[2] = moved.z;
    c.sun = sun; std::copy_n(sunlight, 3, c.sunlight);
    c.cover = frame.fields->settings().clear_sky ? 0.0f : world::cloud_cover(weather); c.rain = weather.rain;
    const auto drift = frame.fields->visual_drift();
    c.drift[0] = drift[0]; c.drift[1] = drift[1]; c.time = frame.fields->visual_time();
    c.width = frame.width; c.height = frame.height; c.frame = lighting_.temporal_frame();
    if (!clouds_.plan(c, frame.sky_view)) return false;
    // The last frame has left the GPU, so the set is free to change.
    const VkDescriptorImageInfo images[4] = {{VK_NULL_HANDLE, clouds_.view_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {VK_NULL_HANDLE, clouds_.shadow_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                             {VK_NULL_HANDLE, clouds_.sky_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {VK_NULL_HANDLE, clouds_.dome_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet w[4]{};
    for (std::uint32_t i = 0; i < 4; ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, light_set_, 16 + i, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &images[i], nullptr, nullptr};
    d_->vkUpdateDescriptorSets(device_, 4, w, 0, nullptr);
    return true;
}

// Without ray tracing, calm water mirrors a view of its own. What it needs is decided from the last picture.
bool WorldRenderer::plan_mirror(const Frame& frame, WorldPos eye) {
    const bool wanted = !frame.lighting->rt_enabled && !(frame.world->settings().terrain_direct & 4u);
    if (!wanted) calm_.forget();
    if (!mirror_.plan(wanted && calm_.visible() && eye.y > calm_.level() + 0.05, frame.width, frame.height, visbuf_.uniform_buffer(), ubo_.buffer, frame.sky_view, field_clamp_)) return false;
    seen_from_ = eye.y;
    seen_of_ = wanted ? ((frame.width + 3) / kMirrorStep) * ((frame.height + 3) / kMirrorStep) : 0u;
    const VkDescriptorImageInfo images[2] = {{VK_NULL_HANDLE, mirror_.light_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {VK_NULL_HANDLE, mirror_.distance_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet w[2]{};
    for (std::uint32_t i = 0; i < 2; ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, light_set_, kFirstMirror + i, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &images[i], nullptr, nullptr};
    d_->vkUpdateDescriptorSets(device_, 2, w, 0, nullptr);
    return true;
}

void WorldRenderer::record_mirror(RenderGraph& rg, GraphResourceId visible, GraphResourceId csm, GraphResourceId sky) {
    mirror_.import(rg);
    light_inputs_.rg_mirror_light = mirror_.rg_light; light_inputs_.rg_mirror_distance = mirror_.rg_distance;
    if (!mirror_.on()) return;
    const auto cull = rg.add_pass("WorldMirrorCull", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        auto& s = *static_cast<WorldRenderer*>(user);
        ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.mirror_cull_);
        ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.layout_, 0, 1, &s.set_, 0, nullptr);
        ctx.d->vkCmdDispatchIndirect(ctx.cmd, s.args_.buffer, 0);
        return SAGE2_OK;
    }, this);
    (void)rg.use(cull, rg_args_, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(cull, rg_instances_, GraphAccess::BufferStorageRead);
    (void)rg.use(cull, visible, GraphAccess::BufferStorageReadWrite);
    const auto draw = rg.add_pass("WorldMirrorRaster", GraphPassKind::Raster, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        auto& s = *static_cast<WorldRenderer*>(user);
        s.mirror_.begin(ctx.cmd);
        ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.layout_, 0, 1, &s.set_, 0, nullptr);
        ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.mirror_draw_);
        ctx.d->vkCmdDrawIndirect(ctx.cmd, s.args_.buffer, 27 * 4, 1, 16);
        ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.mirror_card_);
        ctx.d->vkCmdDrawIndirect(ctx.cmd, s.args_.buffer, 16, 1, 16);
        ctx.d->vkCmdDrawIndirect(ctx.cmd, s.args_.buffer, 40 * 4, 1, 16);
        if (const auto cloths = s.cloth_.drawn(); !cloths.empty()) {
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.mirror_cloth_);
            for (const auto& k : cloths) ctx.d->vkCmdDraw(ctx.cmd, k.vertices, 1, 0, k.slot);
        }
        s.mirror_.end(ctx.cmd);
        return SAGE2_OK;
    }, this);
    (void)rg.use(draw, rg_args_, GraphAccess::BufferIndirectRead);
    for (const auto id : {visible, rg_instances_, rg_cards_, rg_pool_, cloth_.rg_shown}) (void)rg.use(draw, id, GraphAccess::BufferStorageRead);
    (void)rg.use(draw, mirror_.rg_color, GraphAccess::ColorAttachmentWrite); (void)rg.use(draw, mirror_.rg_normal, GraphAccess::ColorAttachmentWrite); (void)rg.use(draw, mirror_.rg_depth, GraphAccess::DepthAttachmentWrite);
    const std::pair<GraphResourceId, GraphAccess> reads[5] = {{csm, GraphAccess::DepthSampledComputeRead}, {clouds_.rg_shadow, GraphAccess::ComputeSampledRead}, {clouds_.rg_dome, GraphAccess::ComputeSampledRead},
                                                             {sky, GraphAccess::ComputeSampledRead}, {rg_field_marks_, GraphAccess::ComputeSampledRead}};
    mirror_.shade(rg, light_set_, reads);
}

void WorldRenderer::record_fog(RenderGraph& rg, GraphResourceId csm, GraphResourceId sky) {
    const auto import = [&](const char* name, const Image& image) {
        GraphImageDesc d{};
        d.width = kFogWide; d.height = kFogHigh; d.depth = kFogDeep; d.vk_format = kFieldFormat; d.bytes_per_pixel = 8;
        d.vk_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        return rg.import_image(name, d, reinterpret_cast<std::uint64_t>(image.image), reinterpret_cast<std::uint64_t>(image.view),
                               fog_images_ready_ ? GraphAccess::ComputeSampledRead : GraphAccess::Undefined, fog_images_ready_);
    };
    const GraphResourceId cells[2] = {import("world_fog_cells_a", fog_cells_[0]), import("world_fog_cells_b", fog_cells_[1])};
    light_inputs_.rg_fog = import("world_fog_sums", fog_sums_);
    GraphImageDesc ad{};
    ad.width = kAirWide; ad.height = kAirTall; ad.depth = kAirWide; ad.vk_format = kFieldFormat; ad.bytes_per_pixel = 8;
    ad.vk_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const auto rg_air = rg.import_image("world_air_state", ad, reinterpret_cast<std::uint64_t>(air_state_.image), reinterpret_cast<std::uint64_t>(air_state_.view),
                                        fog_images_ready_ ? GraphAccess::ComputeSampledRead : GraphAccess::Undefined, fog_images_ready_);
    if (!fog_images_ready_) { // the picture has the volume bound even when it is off
        const auto clear = rg.add_pass("WorldFogClear", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            auto& s = *static_cast<WorldRenderer*>(user);
            const VkClearColorValue none{};
            const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            for (const Image* i : {&s.fog_cells_[0], &s.fog_cells_[1], &s.fog_sums_, &s.air_state_}) ctx.d->vkCmdClearColorImage(ctx.cmd, i->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &none, 1, &all);
            return SAGE2_OK;
        }, this);
        for (const auto id : {cells[0], cells[1], light_inputs_.rg_fog, rg_air}) (void)rg.use(clear, id, GraphAccess::ImageTransferDst);
    }
    fog_images_were_ready_ = fog_images_ready_;
    fog_images_ready_ = true;
    if (air_run_) record_air(rg, rg_air);
    if (fog_run_) {
        fog_flip_ ^= 1u;
        const auto scatter = rg.add_pass("WorldFogScatter", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            auto& s = *static_cast<WorldRenderer*>(user);
            const VkDescriptorSet sets[2] = {s.fog_set_[s.fog_flip_][s.field_flip_], s.light_set_};
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.fog_scatter_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.fog_pl_, 0, 2, sets, 0, nullptr);
            ctx.d->vkCmdDispatch(ctx.cmd, kFogWide / 8, kFogHigh / 6, kFogDeep / 4);
            return SAGE2_OK;
        }, this);
        (void)rg.use(scatter, cells[1 - fog_flip_], GraphAccess::ComputeSampledRead);
        (void)rg.use(scatter, cells[fog_flip_], GraphAccess::ComputeStorageWrite);
        (void)rg.use(scatter, rg_field_push_, GraphAccess::ComputeSampledRead);
        (void)rg.use(scatter, rg_air, GraphAccess::ComputeSampledRead);
        (void)rg.use(scatter, csm, GraphAccess::DepthSampledComputeRead);
        (void)rg.use(scatter, sky, GraphAccess::ComputeSampledRead);
        (void)rg.use(scatter, clouds_.rg_dome, GraphAccess::ComputeSampledRead);
        (void)rg.use(scatter, clouds_.rg_shadow, GraphAccess::ComputeSampledRead);
        const auto integrate = rg.add_pass("WorldFogIntegrate", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            auto& s = *static_cast<WorldRenderer*>(user);
            const VkDescriptorSet sets[2] = {s.fog_set_[s.fog_flip_][s.field_flip_], s.light_set_};
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.fog_integrate_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.fog_pl_, 0, 2, sets, 0, nullptr);
            ctx.d->vkCmdDispatch(ctx.cmd, kFogWide / 8, kFogHigh / 6, 1);
            return SAGE2_OK;
        }, this);
        (void)rg.use(integrate, cells[fog_flip_], GraphAccess::ComputeSampledRead);
        (void)rg.use(integrate, light_inputs_.rg_fog, GraphAccess::ComputeStorageWrite);
    }
    for (const auto id : {cells[0], cells[1], rg_air}) (void)rg.export_resource(id, GraphAccess::ComputeSampledRead);
}

// ---- M9 air grid ---------------------------------------------------------------
bool WorldRenderer::make_air(const WorldShadersSpv& spv) {
    for (Image* image : {&air_state_, &air_moved_, &air_wind_}) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_3D; ci.format = kFieldFormat; ci.extent = {kAirWide, kAirTall, kAirWide};
        ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateImage(allocator_, &ci, &ai, &image->image, &image->alloc, nullptr) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image->image; vi.format = kFieldFormat; vi.viewType = VK_IMAGE_VIEW_TYPE_3D; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (d_->vkCreateImageView(device_, &vi, nullptr, &image->view) != VK_SUCCESS) return false;
    }
    VkDescriptorSetLayoutBinding b[kAirTypes.size()]{};
    for (std::uint32_t i = 0; i < kAirTypes.size(); ++i) b[i] = {i, kAirTypes[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = static_cast<std::uint32_t>(kAirTypes.size()); dl.pBindings = b;
    if (d_->vkCreateDescriptorSetLayout(device_, &dl, nullptr, &air_layout_) != VK_SUCCESS) return false;
    const VkDescriptorSetLayout pair[2] = {air_layout_, air_layout_}, layouts[2] = {air_layout_, light_layout_};
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = pool_desc_; da.descriptorSetCount = 2; da.pSetLayouts = pair;
    if (d_->vkAllocateDescriptorSets(device_, &da, air_set_) != VK_SUCCESS) return false;
    for (std::uint32_t p = 0; p < 2; ++p) {
        const auto whole = [](const Buf& buf) { return VkDescriptorBufferInfo{buf.buffer, 0, VK_WHOLE_SIZE}; };
        constexpr auto ro = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, rw = VK_IMAGE_LAYOUT_GENERAL;
        const VkDescriptorBufferInfo buffers[kAirTypes.size()] = {whole(air_ubo_), {}, whole(field_sources_), {}, {}, {}, {}, whole(air_cells_), whole(air_pressure_), {}, {}};
        const VkDescriptorImageInfo images[kAirTypes.size()] = {{}, {field_clamp_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}, {}, {VK_NULL_HANDLE, air_state_.view, ro},
            {VK_NULL_HANDLE, air_state_.view, rw}, {VK_NULL_HANDLE, air_moved_.view, rw}, {VK_NULL_HANDLE, air_wind_.view, rw}, {}, {}, {VK_NULL_HANDLE, field_push_[p].view, ro}, {VK_NULL_HANDLE, field_air_.view, ro}};
        VkWriteDescriptorSet w[kAirTypes.size()]{};
        for (std::uint32_t i = 0; i < kAirTypes.size(); ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, air_set_[p], i, 0, 1, kAirTypes[i], &images[i], &buffers[i], nullptr};
        d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(kAirTypes.size()), w, 0, nullptr);
    }
    const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 2; pl.pSetLayouts = layouts; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &push;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &air_pl_) != VK_SUCCESS) return false;
    const auto pipeline = [&](std::span<const std::uint32_t> code, const char* entry, VkPipeline& out) {
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize = code.size_bytes(); mi.pCode = code.data();
        VkShaderModule m{};
        if (code.empty() || d_->vkCreateShaderModule(device_, &mi, nullptr, &m) != VK_SUCCESS) return false;
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, entry, nullptr};
        ci.layout = air_pl_;
        const VkResult r = d_->vkCreateComputePipelines(device_, cache_, 1, &ci, nullptr, &out);
        d_->vkDestroyShaderModule(device_, m, nullptr);
        return r == VK_SUCCESS;
    };
    return pipeline(spv.air_move_cs, "air_move_main", air_move_pipe_) && pipeline(spv.air_gather_cs, "air_gather_main", air_gather_pipe_) &&
           pipeline(spv.air_solve_cs, "air_solve_main", air_solve_pipe_) && pipeline(spv.air_settle_cs, "air_settle_main", air_settle_pipe_);
}

void WorldRenderer::plan_air(const Frame& frame, WorldPos eye, WorldPos origin) {
    const double ground = std::max(frame.world->sample_surface(eye).height, world::kSeaLevel);
    const AirCorner corner = air_corner(eye.x, ground, eye.z);
    AirUniforms u{};
    air_place(u, corner, air_corner_, air_history_, {origin.x, origin.y, origin.z});
    air_corner_ = corner; air_history_ = true;
    // Walls and rocks from the ray-tracing proxies. Crowns let the air through.
    const math::Vec3 lo{u.corner[0], u.corner[1], u.corner[2]}, hi{lo.x + kAirWide * u.corner[3], lo.y + kAirTall * u.corner[3], lo.z + kAirWide * u.corner[3]};
    const WorldPos move = proxy_origin_ - origin, at = eye - origin;
    struct Near { float away; std::uint32_t box; };
    std::vector<Near> near;
    const auto boxes = lighting_.proxy_bvh().boxes();
    const float shift[3] = {static_cast<float>(move.x), static_cast<float>(move.y), static_cast<float>(move.z)}, half = u.corner[3] * 0.5f;
    const float from[3] = {lo.x, lo.y, lo.z}, to[3] = {hi.x, hi.y, hi.z}, eyes[3] = {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)};
    for (std::uint32_t i = 0; has_proxy_ && i < boxes.size(); ++i) {
        const auto& b = boxes[i];
        if (b.albedo_style[3] == 16.0f) continue;
        bool in = true;
        float away = 0.0f;
        for (std::size_t a = 0; a < 3 && in; ++a) {
            const float x0 = b.bmin_rough[a] + shift[a] - half, x1 = b.bmax_metal[a] + shift[a] + half, gap = std::max({x0 - eyes[a], eyes[a] - x1, 0.0f});
            in = x1 > from[a] && x0 < to[a];
            away += gap * gap;
        }
        if (in) near.push_back({away, i});
    }
    const std::size_t count = std::min<std::size_t>(near.size(), kAirBoxes);
    std::partial_sort(near.begin(), near.begin() + static_cast<std::ptrdiff_t>(count), near.end(), [](const Near& a, const Near& b) { return a.away != b.away ? a.away < b.away : a.box < b.box; });
    for (std::size_t i = 0; i < count; ++i)
        for (std::size_t a = 0; a < 3; ++a) {
            u.box_min[i][a] = boxes[near[i].box].bmin_rough[a] + shift[a] - half;
            u.box_max[i][a] = boxes[near[i].box].bmax_metal[a] + shift[a] + half;
        }
    u.step[0] = kFieldStep; u.step[1] = kAirRelax; u.step[2] = static_cast<float>(field_source_count_); u.step[3] = static_cast<float>(count);
    u.mist[0] = 1.0f / kMistHeight; u.mist[1] = static_cast<float>(world::kSeaLevel - origin.y); u.mist[2] = frame.fields->weather().mist;
    std::memcpy(air_ubo_.mapped, &u, sizeof u);
    (void)vmaFlushAllocation(allocator_, air_ubo_.alloc, 0, VK_WHOLE_SIZE);
}

void WorldRenderer::record_air(RenderGraph& rg, GraphResourceId state) {
    GraphImageDesc d{};
    d.width = kAirWide; d.height = kAirTall; d.depth = kAirWide; d.vk_format = kFieldFormat; d.bytes_per_pixel = 8; d.vk_usage = VK_IMAGE_USAGE_STORAGE_BIT;
    const auto scratch = [&](const char* name, const Image& i) { return rg.import_image(name, d, reinterpret_cast<std::uint64_t>(i.image), reinterpret_cast<std::uint64_t>(i.view), GraphAccess::Undefined, false); };
    const auto moved = scratch("world_air_moved", air_moved_), wind = scratch("world_air_wind", air_wind_);
    const auto cells = rg.import_buffer("world_air_cells", {air_cells_.size, 0}, reinterpret_cast<std::uint64_t>(air_cells_.buffer), GraphAccess::BufferStorageReadWrite, true);
    const auto pressure = rg.import_buffer("world_air_pressure", {air_pressure_.size, 0}, reinterpret_cast<std::uint64_t>(air_pressure_.buffer), GraphAccess::BufferStorageReadWrite, true);
    static constexpr auto run = [](const GraphPassExecContext& ctx, WorldRenderer& s, VkPipeline pipeline) {
        const VkDescriptorSet sets[2] = {s.air_set_[s.field_flip_], s.light_set_};
        ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.air_pl_, 0, 2, sets, 0, nullptr);
        ctx.d->vkCmdDispatch(ctx.cmd, kAirWide / 8, kAirTall / 4, kAirWide / 8);
    };
    const auto move = rg.add_pass("WorldAirMove", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        auto& s = *static_cast<WorldRenderer*>(user);
        run(ctx, s, s.air_move_pipe_);
        return SAGE2_OK;
    }, this);
    (void)rg.use(move, state, GraphAccess::ComputeSampledRead);
    (void)rg.use(move, rg_field_push_, GraphAccess::ComputeSampledRead);
    (void)rg.use(move, rg_field_air_, GraphAccess::ComputeSampledRead);
    (void)rg.use(move, moved, GraphAccess::ComputeStorageWrite);
    (void)rg.use(move, wind, GraphAccess::ComputeStorageWrite);
    (void)rg.use(move, cells, GraphAccess::BufferStorageReadWrite);
    const auto solve = rg.add_pass("WorldAirPressure", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        auto& s = *static_cast<WorldRenderer*>(user);
        run(ctx, s, s.air_gather_pipe_);
        for (std::uint32_t i = 0; i < kAirRounds * 2; ++i) { // each half of the cells reads what the other half has just written
            VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            mb.srcStageMask = mb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
            VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
            ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
            const std::uint32_t push[4] = {i & 1u};
            ctx.d->vkCmdPushConstants(ctx.cmd, s.air_pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, push);
            run(ctx, s, s.air_solve_pipe_);
        }
        return SAGE2_OK;
    }, this);
    for (const auto id : {moved, wind}) (void)rg.use(solve, id, GraphAccess::ComputeStorageReadWrite);
    for (const auto id : {cells, pressure}) (void)rg.use(solve, id, GraphAccess::BufferStorageReadWrite);
    const auto settle = rg.add_pass("WorldAirSettle", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        auto& s = *static_cast<WorldRenderer*>(user);
        run(ctx, s, s.air_settle_pipe_);
        return SAGE2_OK;
    }, this);
    for (const auto id : {moved, wind}) (void)rg.use(settle, id, GraphAccess::ComputeStorageReadWrite);
    for (const auto id : {cells, pressure}) (void)rg.use(settle, id, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(settle, state, GraphAccess::ComputeStorageWrite);
}

bool WorldRenderer::make_pipelines(const WorldShadersSpv& spv) {
    const VkShaderStageFlags all = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    std::array<VkDescriptorSetLayoutBinding, std::max(kFirstWater + kWaterReaders.size(), kLightTypes.size())> b{}; // serves both sets
    for (std::uint32_t i = 0; i < 16; ++i) b[i] = {i, i < 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, all, nullptr};
    for (std::uint32_t i = 0; i < kFieldReaders.size(); ++i) b[16 + i] = {16 + i, kFieldReaders[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    for (std::uint32_t i = 0; i < kClothReaders; ++i) b[16 + kFieldReaders.size() + i] = {static_cast<std::uint32_t>(16 + kFieldReaders.size()) + i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    for (std::uint32_t i = 0; i < kWaterReaders.size(); ++i) b[kFirstWater + i] = {kFirstWater + i, kWaterReaders[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = static_cast<std::uint32_t>(kFirstWater + kWaterReaders.size()); dl.pBindings = b.data();
    if (d_->vkCreateDescriptorSetLayout(device_, &dl, nullptr, &set_layout_) != VK_SUCCESS) return false;
    for (std::uint32_t i = 0; i < kLightTypes.size(); ++i) b[i] = {i, kLightTypes[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    dl.bindingCount = static_cast<std::uint32_t>(kLightTypes.size());
    if (d_->vkCreateDescriptorSetLayout(device_, &dl, nullptr, &light_layout_) != VK_SUCCESS) return false;

    const VkDescriptorPoolSize sizes[5] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 17}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 55}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 46}, {VK_DESCRIPTOR_TYPE_SAMPLER, 15}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 22}};
    VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pc.maxSets = 11; pc.poolSizeCount = 5; pc.pPoolSizes = sizes;
    if (d_->vkCreateDescriptorPool(device_, &pc, nullptr, &pool_desc_) != VK_SUCCESS) return false;
    const VkDescriptorSetLayout layouts[2] = {set_layout_, light_layout_};
    VkDescriptorSet sets[2]{};
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = pool_desc_; da.descriptorSetCount = 2; da.pSetLayouts = layouts;
    if (d_->vkAllocateDescriptorSets(device_, &da, sets) != VK_SUCCESS) return false;
    set_ = sets[0]; light_set_ = sets[1];

    const VkPushConstantRange push{all, 0, 16};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &set_layout_; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &push;
    if (d_->vkCreatePipelineLayout(device_, &pl, nullptr, &layout_) != VK_SUCCESS) return false;

    const auto module = [&](std::span<const std::uint32_t> code) {
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = code.size_bytes(); ci.pCode = code.data();
        VkShaderModule m{};
        if (code.empty() || d_->vkCreateShaderModule(device_, &ci, nullptr, &m) != VK_SUCCESS) return VkShaderModule{};
        return m;
    };
    const auto compute = [&](std::span<const std::uint32_t> code, const char* entry, VkPipeline& out) {
        const VkShaderModule m = module(code);
        if (!m) return false;
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, entry, nullptr};
        ci.layout = layout_;
        const VkResult r = d_->vkCreateComputePipelines(device_, cache_, 1, &ci, nullptr, &out);
        d_->vkDestroyShaderModule(device_, m, nullptr);
        return r == VK_SUCCESS;
    };
    const auto graphics = [&](std::span<const std::uint32_t> vs, const char* ve, std::span<const std::uint32_t> fs, const char* fe, std::uint32_t colors, VkPipeline& out) {
        const VkShaderModule vm = module(vs), fm = fs.empty() ? VkShaderModule{} : module(fs);
        VkPipelineShaderStageCreateInfo st[2] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vm, ve, nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fm, fe, nullptr}};
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = ds.depthWriteEnable = VK_TRUE; ds.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
        VkPipelineColorBlendAttachmentState ba[2]{}; ba[0].colorWriteMask = ba[1].colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; cb.attachmentCount = colors; cb.pAttachments = ba;
        const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
        const VkFormat cf[2] = {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = colors; ri.pColorAttachmentFormats = cf; ri.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
        VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        ci.pNext = &ri; ci.stageCount = fm ? 2u : 1u; ci.pStages = st; ci.pVertexInputState = &vi; ci.pInputAssemblyState = &ia; ci.pViewportState = &vp;
        ci.pRasterizationState = &rs; ci.pMultisampleState = &ms; ci.pDepthStencilState = &ds; ci.pColorBlendState = &cb; ci.pDynamicState = &dy; ci.layout = layout_;
        const VkResult r = vm && (fs.empty() || fm) ? d_->vkCreateGraphicsPipelines(device_, cache_, 1, &ci, nullptr, &out) : VK_ERROR_INITIALIZATION_FAILED;
        if (vm) d_->vkDestroyShaderModule(device_, vm, nullptr);
        if (fm) d_->vkDestroyShaderModule(device_, fm, nullptr);
        return r == VK_SUCCESS;
    };
    return compute(spv.reset_cs, "world_reset_main", reset_) && compute(spv.expand_cs, "world_expand_main", expand_) &&
           compute(spv.args_cs, "world_args_main", args_pipe_) && compute(spv.shadow_cull_cs, "world_shadow_cull_main", shadow_cull_) &&
           graphics(spv.shadow_vs, "world_shadow_vertex", {}, nullptr, 0, shadow_) &&
           graphics(spv.card_vs, "world_card_vertex", spv.card_fs, "world_card_fragment", 1, card_) &&
           graphics(spv.card_shadow_vs, "world_card_shadow_vertex", spv.card_shadow_fs, "world_card_shadow_fragment", 0, card_shadow_) &&
           graphics(spv.cloth_vs, "world_cloth_vertex", spv.cloth_fs, "world_cloth_fragment", 1, cloth_draw_) &&
           graphics(spv.cloth_shadow_vs, "world_cloth_shadow_vertex", {}, nullptr, 0, cloth_shadow_) &&
           compute(spv.mirror.cull_cs, "world_mirror_cull_main", mirror_cull_) &&
           graphics(spv.mirror.vs, "world_mirror_vertex", spv.mirror.fs, "world_mirror_fragment", 2, mirror_draw_) &&
           graphics(spv.mirror.card_vs, "world_mirror_card_vertex", spv.mirror.card_fs, "world_mirror_card_fragment", 2, mirror_card_) &&
           graphics(spv.mirror.cloth_vs, "world_mirror_cloth_vertex", spv.mirror.fs, "world_mirror_fragment", 2, mirror_cloth_);
}

void WorldRenderer::write_sets() {
    const VkDescriptorBufferInfo info[16] = {
        {visbuf_.uniform_buffer(), 0, VK_WHOLE_SIZE}, {ubo_.buffer, 0, VK_WHOLE_SIZE}, {batches_.buffer, 0, VK_WHOLE_SIZE}, {chunks_.buffer, 0, VK_WHOLE_SIZE},
        {props_.buffer, 0, VK_WHOLE_SIZE}, {foliage_.buffer, 0, VK_WHOLE_SIZE}, {meshes_.buffer, 0, VK_WHOLE_SIZE}, {instances_.buffer, 0, VK_WHOLE_SIZE},
        {args_.buffer, 0, VK_WHOLE_SIZE}, {cards_.buffer, 0, VK_WHOLE_SIZE}, {shadow_cards_.buffer, 0, VK_WHOLE_SIZE}, {clusters_.buffer, 0, VK_WHOLE_SIZE},
        {page_table_.buffer, 0, VK_WHOLE_SIZE}, {pool_.buffer, 0, VK_WHOLE_SIZE}, {shadow_visible_.buffer, 0, VK_WHOLE_SIZE}, {atlas_.buffer, 0, VK_WHOLE_SIZE}};
    std::array<VkWriteDescriptorSet, 16 + kLightTypes.size() + 3 + kFieldReaders.size() + kClothReaders + kWaterReaders.size() + 14> w{};
    for (std::uint32_t i = 0; i < 16; ++i)
        w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, i, 0, 1, i < 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &info[i], nullptr};
    const VkDescriptorBufferInfo light[kLightTypes.size()] = {{uniforms_.buffer, 0, VK_WHOLE_SIZE}, {surface_.buffer, 0, VK_WHOLE_SIZE}, {surface_keys_.buffer, 0, VK_WHOLE_SIZE}, {}, {},
                                            {atlas_.buffer, 0, VK_WHOLE_SIZE}, {cards_.buffer, 0, VK_WHOLE_SIZE}, {ground_table_.buffer, 0, VK_WHOLE_SIZE}, {ground_marks_.buffer, 0, VK_WHOLE_SIZE}, {}, {}, {}, {field_ubo_.buffer, 0, VK_WHOLE_SIZE}, {}, {}, {}, {}, {}, {}, {}, {ocean_.uniforms(), 0, VK_WHOLE_SIZE}, {ocean_.shore(), 0, VK_WHOLE_SIZE}, {}, {}, {},
                                            {near_.uniforms(), 0, VK_WHOLE_SIZE}, {near_.river_nodes(), 0, VK_WHOLE_SIZE}, {near_.river_table(), 0, VK_WHOLE_SIZE}, {near_.shown(), 0, VK_WHOLE_SIZE}, {}, {cloth_.table(), 0, VK_WHOLE_SIZE}, {cloth_.shown(), 0, VK_WHOLE_SIZE}, {}, {}, {water_seen_.buffer, 0, VK_WHOLE_SIZE}};
    VkDescriptorImageInfo pictures[kLightTypes.size()]{};
    pictures[3] = {VK_NULL_HANDLE, csm_view_, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL}; pictures[4] = {csm_sampler_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    pictures[9] = {VK_NULL_HANDLE, ground_color_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}; pictures[10] = {VK_NULL_HANDLE, ground_tilt_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    pictures[11] = {ground_sampler_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    const VkDescriptorImageInfo air{VK_NULL_HANDLE, field_air_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, clamp{field_clamp_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    pictures[13] = {VK_NULL_HANDLE, field_marks_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}; pictures[14] = {field_wrap_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    pictures[15] = {VK_NULL_HANDLE, fog_sums_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    pictures[22] = {VK_NULL_HANDLE, ocean_.waves_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}; pictures[23] = {VK_NULL_HANDLE, ocean_.foam_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    pictures[24] = {ocean_.sampler(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    pictures[29] = {VK_NULL_HANDLE, near_.pictures(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    for (const std::uint32_t i : {16u, 17u, 18u, 19u, kFirstMirror, kFirstMirror + 1}) pictures[i] = pictures[9]; // plan_clouds() and plan_mirror() put the real ones there before the first frame
    for (std::uint32_t i = 0; i < kLightTypes.size(); ++i) {
        const bool image = kLightTypes[i] == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || kLightTypes[i] == VK_DESCRIPTOR_TYPE_SAMPLER;
        w[16 + i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, light_set_, i, 0, 1, kLightTypes[i], image ? &pictures[i] : nullptr, image ? nullptr : &light[i], nullptr};
    }
    const VkDescriptorBufferInfo work{ground_work_.buffer, 0, VK_WHOLE_SIZE};
    const VkDescriptorImageInfo out[2] = {{VK_NULL_HANDLE, ground_color_.view, VK_IMAGE_LAYOUT_GENERAL}, {VK_NULL_HANDLE, ground_tilt_.view, VK_IMAGE_LAYOUT_GENERAL}};
    auto* g = &w[16 + kLightTypes.size()];
    g[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ground_set_, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &work, nullptr};
    for (std::uint32_t i = 0; i < 2; ++i) g[1 + i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ground_set_, 1 + i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &out[i], nullptr, nullptr};
    auto* f = g + 3;
    const VkDescriptorImageInfo* readers[kFieldReaders.size()] = {nullptr, &air, &clamp, &pictures[13], &pictures[14]};
    for (std::uint32_t i = 0; i < kFieldReaders.size(); ++i)
        *f++ = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, 16 + i, 0, 1, kFieldReaders[i], readers[i], i ? nullptr : &light[12], nullptr};
    for (std::uint32_t i = 0; i < kClothReaders; ++i) *f++ = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, static_cast<std::uint32_t>(16 + kFieldReaders.size()) + i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &light[30 + i], nullptr};
    for (std::uint32_t i = 0; i < kWaterReaders.size(); ++i) // the same as the light set reads
        *f++ = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_, kFirstWater + i, 0, 1, kWaterReaders[i], i == 3 ? &pictures[29] : nullptr, i == 3 ? nullptr : &light[25 + i], nullptr};
    const VkDescriptorBufferInfo sources{field_sources_.buffer, 0, VK_WHOLE_SIZE};
    VkDescriptorImageInfo was[2]{}, now[2]{};
    const VkDescriptorImageInfo air_out{VK_NULL_HANDLE, field_air_.view, VK_IMAGE_LAYOUT_GENERAL}, marks_out{VK_NULL_HANDLE, field_marks_.view, VK_IMAGE_LAYOUT_GENERAL};
    for (std::uint32_t i = 0; i < 2; ++i) { // set i writes copy i
        was[i] = {VK_NULL_HANDLE, field_push_[1 - i].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}; now[i] = {VK_NULL_HANDLE, field_push_[i].view, VK_IMAGE_LAYOUT_GENERAL};
        const auto put = [&](std::uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo* image, const VkDescriptorBufferInfo* buffer) {
            *f++ = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, field_set_[i], binding, 0, 1, type, image, buffer, nullptr};
        };
        put(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &light[12]); put(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &sources);
        put(2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &was[i], nullptr); put(3, VK_DESCRIPTOR_TYPE_SAMPLER, &clamp, nullptr);
        put(4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &now[i], nullptr); put(5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &air_out, nullptr); put(6, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &marks_out, nullptr);
    }
    d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(w.size()), w.data(), 0, nullptr);
}

bool WorldRenderer::initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache,
                               const WorldShadersSpv& spv, core::JobSystem* jobs, std::uint32_t page_budget, std::uint32_t sky_width, std::uint32_t sky_height) {
    destroy();
    device_ = device; d_ = d; allocator_ = allocator; cache_ = cache; jobs_ = jobs;
    page_budget_ = page_budget;
    pool_slots_ = kStaticPages + page_budget;
    const std::uint32_t cluster_capacity = pool_slots_ * kClustersPerPage;
    constexpr VkBufferUsageFlags ssbo = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, dst = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    const bool ok =
        make_buffer(ubo_, sizeof(WorldPass), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, Memory::Upload) &&
        make_buffer(uniforms_, sizeof(WorldUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, Memory::Upload) &&
        make_buffer(pool_, VkDeviceSize{pool_slots_} * kClusterPageBytes, ssbo | dst, Memory::Gpu) &&
        make_buffer(clusters_, VkDeviceSize{cluster_capacity} * sizeof(GpuClusterDesc), ssbo, Memory::Upload) &&
        make_buffer(page_table_, VkDeviceSize{pool_slots_} * 4, ssbo, Memory::Upload) &&
        make_buffer(meshes_, sizeof mesh_ranges_, ssbo, Memory::Upload) &&
        make_buffer(props_, VkDeviceSize{kPropCapacity} * sizeof(world::PropInstance), ssbo, Memory::Upload) &&
        make_buffer(foliage_, VkDeviceSize{kFoliageCapacity} * sizeof(world::FoliagePoint), ssbo, Memory::Upload) &&
        make_buffer(batches_, VkDeviceSize{kMaxBatches} * sizeof(WorldBatch), ssbo, Memory::Upload) &&
        make_buffer(chunks_, VkDeviceSize{kMaxChunks} * sizeof(WorldChunk), ssbo, Memory::Upload) &&
        make_buffer(cpu_instances_, VkDeviceSize{kMaxCpuInstances} * sizeof(GpuVisInstance), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, Memory::Upload) &&
        make_buffer(instances_, VkDeviceSize{kMaxInstances} * sizeof(GpuVisInstance), ssbo | dst, Memory::Gpu) &&
        make_buffer(args_, kArgBytes, ssbo | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, Memory::Readback) &&
        make_buffer(cards_, VkDeviceSize{kMaxCards + kMirrorCards} * 32, ssbo, Memory::Gpu) &&
        make_buffer(shadow_cards_, VkDeviceSize{kMaxCards} * 32, ssbo, Memory::Gpu) &&
        make_buffer(shadow_visible_, VkDeviceSize{kMaxShadowClusters} * 4 * 16, ssbo, Memory::Gpu) &&
        make_buffer(atlas_, VkDeviceSize{world::kFoliageSpeciesCount} * kRows * kAzimuths * kViewTexels * 4, ssbo, Memory::Upload) &&
        make_buffer(surface_, kSurfaceSlots * kSurfaceTileBytes, ssbo, Memory::Upload) &&
        make_buffer(surface_keys_, kSurfaceSlots * 8, ssbo, Memory::Upload) &&
        make_buffer(ground_table_, VkDeviceSize{GroundPages::kEntries} * 4, ssbo, Memory::Upload) &&
        make_buffer(ground_marks_, VkDeviceSize{GroundPages::kEntries} * 4, ssbo, Memory::Readback) &&
        make_buffer(water_seen_, kMirrorSeen * 4, ssbo, Memory::Readback) &&
        make_buffer(ground_work_, VkDeviceSize{GroundPages::kBudget} * sizeof(GroundWork), ssbo, Memory::Upload) &&
        make_buffer(field_ubo_, sizeof(FieldUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, Memory::Upload) &&
        make_buffer(field_sources_, SAGE2_FIELDS_MAX_IMPULSES * sizeof(FieldSource), ssbo, Memory::Upload) &&
        make_buffer(fog_ubo_, sizeof(FogUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, Memory::Upload) &&
        make_buffer(air_ubo_, sizeof(AirUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, Memory::Upload) &&
        make_buffer(air_cells_, VkDeviceSize{kAirCount} * kAirCellBytes, ssbo, Memory::Gpu) && make_buffer(air_pressure_, VkDeviceSize{kAirCount} * 4, ssbo, Memory::Gpu) &&
        make_shadow_map() && make_pipelines(spv) && make_ground(spv.ground_page_cs) && make_fields(spv) && make_fog(spv) && make_air(spv);
    if (!ok) { destroy(); return false; }

    std::memset(args_.mapped, 0, kArgBytes);
    std::memset(ground_marks_.mapped, 0, ground_marks_.size);
    std::memset(water_seen_.mapped, 0, water_seen_.size);
    (void)vmaFlushAllocation(allocator_, water_seen_.alloc, 0, VK_WHOLE_SIZE);
    calm_.forget(); seen_of_ = 0;
    (void)vmaFlushAllocation(allocator_, ground_marks_.alloc, 0, VK_WHOLE_SIZE);
    std::fill_n(static_cast<std::int32_t*>(surface_keys_.mapped), kSurfaceSlots * 2, INT32_MIN);
    auto* table = static_cast<std::uint32_t*>(page_table_.mapped);
    for (std::uint32_t i = 0; i < pool_slots_; ++i) table[i] = i; // pages upload before the first draw that uses them
    cluster_ranges_.reset(cluster_capacity); static_ranges_.reset(kStaticPages); prop_ranges_.reset(kPropCapacity); foliage_ranges_.reset(kFoliageCapacity);
    if (auto pages = std::make_shared<StagingPages>(); pages->create(allocator)) staging_pages_ = std::move(pages); // else pages are copied
    free_slots_.clear();
    for (std::uint32_t i = page_budget; i-- > 0;) free_slots_.push_back(kStaticPages + i);

    geometry_ = {};
    geometry_.instances = instances_.buffer; geometry_.clusters = clusters_.buffer; geometry_.page_table = page_table_.buffer; geometry_.page_pool = pool_.buffer;
    geometry_.args = args_.buffer; geometry_.max_instances = kMaxInstances; geometry_.page_count = pool_slots_;
    geometry_.user = this; geometry_.lighting = &light_inputs_;
    geometry_.draw_extra = [](void* user, VkCommandBuffer cmd) {
        auto& s = *static_cast<WorldRenderer*>(user);
        const std::uint32_t push[4]{};
        s.d_->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.card_);
        s.d_->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.layout_, 0, 1, &s.set_, 0, nullptr);
        s.d_->vkCmdPushConstants(cmd, s.layout_, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, push);
        s.d_->vkCmdDrawIndirect(cmd, s.args_.buffer, 16, 1, 16);
        const auto cloths = s.cloth_.drawn();
        if (cloths.empty()) return;
        s.d_->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.cloth_draw_);
        for (std::size_t i = 0; i < cloths.size(); ++i) if (s.cloth_seen_[i]) s.d_->vkCmdDraw(cmd, cloths[i].vertices, 1, 0, cloths[i].slot);
    };
    if (!bloom_.initialize(device, d, allocator, cache, spv.bloom) || !clouds_.initialize(device, d, allocator, cache, spv.clouds, sky_width, sky_height) || !ocean_.initialize(device, d, allocator, cache, spv.ocean) ||
        !near_.initialize(device, d, allocator, cache, spv.near_water, light_layout_, spv.blended) ||
        !cloth_.initialize(device, d, allocator, cache, spv.cloth, {field_ubo_.buffer, field_air_.view, field_clamp_}) ||
        !mirror_.initialize(device, d, allocator, cache, spv.mirror.shade_cs, light_layout_)) { destroy(); return false; }
    light_inputs_ = {};
    light_inputs_.set = light_set_; light_inputs_.cascades = cascades_;
    visbuf_.use_external_geometry(&geometry_);
    if (!cook_meshes() || !visbuf_.initialize_gpu(device, d, allocator, cache, spv.visbuf) ||
        !lighting_.initialize_gpu(device, d, allocator, cache, spv.lighting, light_layout_)) { destroy(); return false; }
    write_sets();
    return true;
}

void WorldRenderer::destroy() noexcept {
    if (proxy_build_ && proxy_build_->submitted) while (!proxy_build_->done.load(std::memory_order_acquire)) std::this_thread::yield();
    proxy_build_.reset();
    if (!device_) return;
    bloom_.destroy();
    clouds_.destroy();
    ocean_.destroy();
    near_.destroy();
    cloth_.destroy(); cloths_.clear();
    mirror_.destroy();
    lighting_.destroy_gpu();
    visbuf_.destroy_gpu();
    for (Buf* b : {&ubo_, &uniforms_, &pool_, &clusters_, &page_table_, &meshes_, &props_, &foliage_, &batches_, &chunks_, &cpu_instances_, &instances_,
                   &args_, &cards_, &shadow_cards_, &shadow_visible_, &atlas_, &surface_, &surface_keys_, &burst_, &ground_table_, &ground_marks_, &water_seen_, &ground_work_, &field_ubo_, &field_sources_, &fog_ubo_, &air_ubo_, &air_cells_, &air_pressure_}) free_buffer(*b);
    for (Image* i : {&ground_color_, &ground_tilt_, &field_push_[0], &field_push_[1], &field_air_, &field_marks_, &fog_cells_[0], &fog_cells_[1], &fog_sums_, &air_state_, &air_moved_, &air_wind_}) {
        if (i->view) d_->vkDestroyImageView(device_, i->view, nullptr);
        if (i->image) vmaDestroyImage(allocator_, i->image, i->alloc);
        *i = {};
    }
    if (ground_pl_) d_->vkDestroyPipelineLayout(device_, ground_pl_, nullptr);
    if (ground_layout_) d_->vkDestroyDescriptorSetLayout(device_, ground_layout_, nullptr);
    if (ground_sampler_) d_->vkDestroySampler(device_, ground_sampler_, nullptr);
    ground_pl_ = {}; ground_layout_ = {}; ground_sampler_ = {}; ground_set_ = {};
    if (field_pl_) d_->vkDestroyPipelineLayout(device_, field_pl_, nullptr);
    if (field_layout_) d_->vkDestroyDescriptorSetLayout(device_, field_layout_, nullptr);
    if (field_clamp_) d_->vkDestroySampler(device_, field_clamp_, nullptr);
    if (field_wrap_) d_->vkDestroySampler(device_, field_wrap_, nullptr);
    field_pl_ = {}; field_layout_ = {}; field_clamp_ = field_wrap_ = {}; field_set_[0] = field_set_[1] = {};
    field_history_ = field_history_was_ = field_images_ready_ = field_images_were_ready_ = field_run_ = field_was_run_ = false; field_flip_ = 0;
    if (fog_pl_) d_->vkDestroyPipelineLayout(device_, fog_pl_, nullptr);
    if (fog_layout_) d_->vkDestroyDescriptorSetLayout(device_, fog_layout_, nullptr);
    fog_pl_ = {}; fog_layout_ = {}; fog_sky_ = {}; fog_run_ = fog_images_ready_ = fog_images_were_ready_ = false; fog_flip_ = fog_settled_ = 0;
    for (auto& pair : fog_set_) pair[0] = pair[1] = {};
    if (air_pl_) d_->vkDestroyPipelineLayout(device_, air_pl_, nullptr);
    if (air_layout_) d_->vkDestroyDescriptorSetLayout(device_, air_layout_, nullptr);
    air_pl_ = {}; air_layout_ = {}; air_set_[0] = air_set_[1] = {}; air_run_ = air_history_ = false;
    ground_.reset(); ground_ready_ = ground_was_ready_ = false; ground_count_ = 0;
    for (VkPipeline* p : {&reset_, &expand_, &args_pipe_, &shadow_cull_, &shadow_, &card_, &card_shadow_, &cloth_draw_, &cloth_shadow_, &mirror_cull_, &mirror_draw_, &mirror_card_, &mirror_cloth_, &ground_pipe_, &field_wind_pipe_, &field_marks_pipe_, &fog_scatter_pipe_, &fog_integrate_pipe_,
                          &air_move_pipe_, &air_gather_pipe_, &air_solve_pipe_, &air_settle_pipe_}) { if (*p) d_->vkDestroyPipeline(device_, *p, nullptr); *p = {}; }
    if (layout_) d_->vkDestroyPipelineLayout(device_, layout_, nullptr);
    if (pool_desc_) d_->vkDestroyDescriptorPool(device_, pool_desc_, nullptr);
    if (set_layout_) d_->vkDestroyDescriptorSetLayout(device_, set_layout_, nullptr);
    if (light_layout_) d_->vkDestroyDescriptorSetLayout(device_, light_layout_, nullptr);
    if (csm_sampler_) d_->vkDestroySampler(device_, csm_sampler_, nullptr);
    if (csm_view_) d_->vkDestroyImageView(device_, csm_view_, nullptr);
    for (auto& v : csm_layer_) { if (v) d_->vkDestroyImageView(device_, v, nullptr); v = {}; }
    if (csm_) vmaDestroyImage(allocator_, csm_, csm_alloc_);
    layout_ = {}; pool_desc_ = {}; set_layout_ = light_layout_ = {}; csm_sampler_ = {}; csm_view_ = {}; csm_ = {}; csm_alloc_ = {};
    held_.clear(); recorded_held_.clear();
    if (staging_pages_) { staging_pages_->destroy(); staging_pages_.reset(); }
    nodes_.clear(); uploads_.clear(); recorded_.clear(); mesh_pages_.clear(); scene_meshes_.clear(); free_slots_.clear(); lamps_.clear();
    csm_ready_ = has_previous_ = has_proxy_ = false;
    proxy_revision_ = light_revision_ = 0;
    device_ = {}; d_ = nullptr; allocator_ = {};
}

// ---- Shared meshes and impostor atlas ------------------------------------------
WorldRenderer::SceneMesh WorldRenderer::add_mesh(const CookedClusterMesh& mesh) {
    const auto pages = static_cast<std::uint32_t>(mesh.pages.size());
    if (!pages) return {};
    const std::uint32_t used = static_ranges_.allocate(pages);
    if (used == UINT32_MAX) return {};
    SceneMesh out_mesh{};
    MeshRange& r = out_mesh.range;
    r.cluster_count = static_cast<std::uint32_t>(mesh.clusters.size());
    r.cluster_first = cluster_ranges_.allocate(r.cluster_count);
    if (r.cluster_first == UINT32_MAX) { static_ranges_.release(used, pages); return {}; }
    out_mesh.page_first = used; out_mesh.page_count = pages;
    auto* out = static_cast<GpuClusterDesc*>(clusters_.mapped) + r.cluster_first;
    for (std::uint32_t i = 0; i < r.cluster_count; ++i) {
        GpuClusterDesc c = mesh.clusters[i];
        c.page_id += used; c.child_page_first += used; // static pages are contiguous, so child ranges stay valid
        out[i] = c;
    }
    (void)vmaFlushAllocation(allocator_, clusters_.alloc, 0, VK_WHOLE_SIZE);
    std::vector<std::uint32_t> words(std::size_t{pages} * kClusterPageWords);
    for (std::uint32_t i = 0; i < pages; ++i) std::copy(mesh.pages[i].words.begin(), mesh.pages[i].words.end(), words.begin() + std::ptrdiff_t{i} * kClusterPageWords);
    for (std::uint32_t i = 0; i < pages; ++i) uploads_.push_back({kStaticNode, used + i, words.data() + std::size_t{i} * kClusterPageWords});
    mesh_pages_.push_back({used, std::move(words)}); // moving keeps the heap block the uploads point to
    const math::Vec3 e{std::max(std::abs(mesh.bounds_min.x), std::abs(mesh.bounds_max.x)), std::max(std::abs(mesh.bounds_min.y), std::abs(mesh.bounds_max.y)),
                       std::max(std::abs(mesh.bounds_min.z), std::abs(mesh.bounds_max.z))};
    r.radius = math::length(e);
    return out_mesh;
}

bool WorldRenderer::cook_meshes() {
    constexpr std::uint32_t count = kMeshCount;
    std::vector<CookedClusterMesh> cooked(count);
    std::vector<CookedClusterMesh> proxy[2] = {std::vector<CookedClusterMesh>(count), std::vector<CookedClusterMesh>(count)};
    std::vector<std::vector<GpuTriangle>> trees(world::kFoliageSpeciesCount);
    parallel(jobs_, count, [&](std::uint32_t i) {
        ClusterCookOptions o{};
        if (i < world::kPropMeshCount) {
            o.keep_uv = true;
            const auto full = world::make_prop_mesh(static_cast<world::PropMesh>(i));
            cooked[i] = cook_cluster_dag(full, o);
            const auto& b = cooked[i];
            const float size = 0.5f * math::length(b.bounds_max - b.bounds_min); // bounding radius
            o.max_lod_levels = 1;
            for (std::uint32_t l = 0; l < 2; ++l)
                if (const auto coarse = coarsen(full, size / (l ? 5.0f : 13.0f)); coarse.size() >= 8 && coarse.size() < full.size()) proxy[l][i] = cook_cluster_dag(coarse, o);
            return;
        }
        o.max_lod_levels = 1; // distance is handled by impostors
        auto& t = trees[i - world::kPropMeshCount];
        t = world::make_tree_mesh(static_cast<world::FoliageSpecies>(i - world::kPropMeshCount));
        cooked[i] = cook_cluster_dag(t, o);
    });
    for (std::uint32_t i = 0; i < count; ++i) {
        mesh_ranges_[i] = add_mesh(cooked[i]).range;
        if (!mesh_ranges_[i].cluster_count) return false;
        for (std::uint32_t l = 0; l < 2; ++l) {
            auto& coarse = mesh_ranges_[(l + 1) * count + i];
            coarse = proxy[l][i].clusters.empty() ? mesh_ranges_[l * count + i] : add_mesh(proxy[l][i]).range;
            if (!coarse.cluster_count) return false;
            coarse.radius = mesh_ranges_[i].radius;
        }
        mesh_min_[i] = cooked[i].bounds_min; mesh_max_[i] = cooked[i].bounds_max;
    }
    std::memcpy(meshes_.mapped, mesh_ranges_, sizeof mesh_ranges_);
    (void)vmaFlushAllocation(allocator_, meshes_.alloc, 0, VK_WHOLE_SIZE);
    bake_cards(trees);
    return true;
}

// Orthographic views of every species: packed normal, shade, bark flag and coverage.
void WorldRenderer::bake_cards(const std::vector<std::vector<GpuTriangle>>& trees) {
    auto* atlas = static_cast<std::uint32_t*>(atlas_.mapped);
    for (std::uint32_t s = 0; s < trees.size(); ++s) {
        const auto lo = mesh_min_[world::kPropMeshCount + s], hi = mesh_max_[world::kPropMeshCount + s];
        const float cy = 0.5f * (lo.y + hi.y);
        float r = 0.0f;
        for (const auto& t : trees[s]) for (const float* v : {t.v0, t.v1, t.v2}) r = std::max(r, v[0] * v[0] + (v[1] - cy) * (v[1] - cy) + v[2] * v[2]);
        card_extent_[s][0] = std::sqrt(r) * 1.01f; card_extent_[s][1] = cy;
    }
    parallel(jobs_, static_cast<std::uint32_t>(trees.size()) * kRows * kAzimuths, [&](std::uint32_t view) {
        const std::uint32_t s = view / (kRows * kAzimuths), row = (view / kAzimuths) % kRows, k = view % kAzimuths;
        const float az = static_cast<float>(k) * 0.78539816f, e = row ? 0.85f : 0.12f, half = card_extent_[s][0], cy = card_extent_[s][1];
        const math::Vec3 h{std::sin(az), 0, std::cos(az)}, right{h.z, 0, -h.x}, facing{h.x * std::cos(e), std::sin(e), h.z * std::cos(e)}, up = math::cross(facing, right);
        constexpr std::uint32_t size = kTile * 2;
        struct Texel { float depth{-1e30f}, nx{}, ny{}, nz{}, shade{}, bark{}, alpha{}; };
        std::vector<Texel> hi(size * size);
        for (const auto& t : trees[s]) {
            const float* v[3] = {t.v0, t.v1, t.v2}; const float* n[3] = {t.n0, t.n1, t.n2};
            float x[3], y[3], z[3];
            for (int i = 0; i < 3; ++i) {
                const math::Vec3 p{v[i][0], v[i][1] - cy, v[i][2]};
                x[i] = (math::dot(p, right) / half * 0.5f + 0.5f) * size; y[i] = (0.5f - math::dot(p, up) / half * 0.5f) * size; z[i] = math::dot(p, facing);
            }
            const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
            if (std::abs(area) < 1e-8f) continue;
            const int x0 = std::max(0, static_cast<int>(std::min({x[0], x[1], x[2]}))), x1 = std::min<int>(size - 1, static_cast<int>(std::max({x[0], x[1], x[2]})) + 1);
            const int y0 = std::max(0, static_cast<int>(std::min({y[0], y[1], y[2]}))), y1 = std::min<int>(size - 1, static_cast<int>(std::max({y[0], y[1], y[2]})) + 1);
            for (int py = y0; py <= y1; ++py) for (int px = x0; px <= x1; ++px) {
                const float fx = static_cast<float>(px) + 0.5f, fy = static_cast<float>(py) + 0.5f;
                const float b = ((fx - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (fy - y[0])) / area, c = ((x[1] - x[0]) * (fy - y[0]) - (fx - x[0]) * (y[1] - y[0])) / area, a = 1.0f - b - c;
                if (a < -0.001f || b < -0.001f || c < -0.001f) continue;
                const float depth = z[0] * a + z[1] * b + z[2] * c;
                auto& o = hi[static_cast<std::size_t>(py) * size + static_cast<std::size_t>(px)];
                if (depth <= o.depth) continue;
                o = {depth, n[0][0] * a + n[1][0] * b + n[2][0] * c, n[0][1] * a + n[1][1] * b + n[2][1] * c, n[0][2] * a + n[1][2] * b + n[2][2] * c,
                     v[0][3] * a + v[1][3] * b + v[2][3] * c, n[0][3] * a + n[1][3] * b + n[2][3] * c < 0.0f ? 1.0f : 0.0f, 1.0f};
            }
        }
        std::uint32_t* out = atlas + std::size_t{view} * kViewTexels;
        std::vector<Texel> level = std::move(hi);
        float target = 0.0f;
        for (std::uint32_t mip = 0, side = kTile; mip < kMips; ++mip, side >>= 1) {
            std::vector<Texel> next(std::size_t{side} * side);
            for (std::uint32_t py = 0; py < side; ++py) for (std::uint32_t px = 0; px < side; ++px) {
                Texel o{}; o.depth = 0;
                for (std::uint32_t i = 0; i < 4; ++i) {
                    const auto& q = level[std::size_t{py * 2 + (i >> 1)} * side * 2 + px * 2 + (i & 1)];
                    o.nx += q.nx * q.alpha; o.ny += q.ny * q.alpha; o.nz += q.nz * q.alpha; o.shade += q.shade * q.alpha; o.bark += q.bark * q.alpha; o.alpha += q.alpha;
                }
                if (o.alpha > 0) { const float w = 1.0f / o.alpha; o.nx *= w; o.ny *= w; o.nz *= w; o.shade *= w; o.bark *= w; o.alpha *= 0.25f; }
                next[std::size_t{py} * side + px] = o;
            }
            // Keep silhouettes from thinning with distance: same covered fraction at every mip.
            constexpr float cut = 96.0f / 255.0f;
            float scale = 1.0f;
            if (mip == 0) { for (const auto& q : next) target += q.alpha >= cut; target /= static_cast<float>(next.size()); }
            else {
                std::vector<float> a; a.reserve(next.size());
                for (const auto& q : next) a.push_back(q.alpha);
                const auto keep = std::min<std::size_t>(a.size() - 1, static_cast<std::size_t>(target * static_cast<float>(a.size())));
                std::nth_element(a.begin(), a.begin() + static_cast<std::ptrdiff_t>(keep), a.end(), std::greater<>{});
                scale = cut / std::max(a[keep], 0.02f);
            }
            for (const auto& q : next) {
                const float l = std::sqrt(q.nx * q.nx + q.ny * q.ny + q.nz * q.nz);
                const math::Vec3 nn = l > 1e-4f ? math::Vec3{q.nx / l, q.ny / l, q.nz / l} : math::Vec3{0, 1, 0};
                *out++ = oct8(nn) | (static_cast<std::uint32_t>(std::clamp(q.shade, 0.0f, 1.0f) * 127.0f) << 16) | (q.bark > 0.5f ? 0x800000u : 0u) |
                         (static_cast<std::uint32_t>(std::clamp(q.alpha * scale, 0.0f, 1.0f) * 255.0f) << 24);
            }
            level = std::move(next);
        }
    });
    (void)vmaFlushAllocation(allocator_, atlas_.alloc, 0, VK_WHOLE_SIZE);
}

// Frees scene meshes nothing has drawn for a while (destroyed assets never come back).
// Runs after the frame fence, so no queued draw still reads their pages.
void WorldRenderer::trim_scene_meshes() {
    for (auto it = scene_meshes_.begin(); it != scene_meshes_.end();) {
        const auto r = it->second;
        if (r.used_frame + 240u >= frame_) { ++it; continue; }
        if (r.page_count) {
            const auto mine = [&](const Upload& u) { return u.node == kStaticNode && u.slot >= r.page_first && u.slot < r.page_first + r.page_count; };
            std::erase_if(uploads_, mine);
            std::erase_if(recorded_, mine);
            std::erase_if(mesh_pages_, [&](const MeshPages& p) { return p.first == r.page_first; });
            static_ranges_.release(r.page_first, r.page_count);
            cluster_ranges_.release(r.range.cluster_first, r.range.cluster_count);
        }
        it = scene_meshes_.erase(it);
    }
}
// The submission serial only advances when a frame reaches the queue. If the frame that
// carried the last page copies never did, those pages are still missing on the GPU.
void WorldRenderer::requeue_unsubmitted(std::uint64_t serial) {
    if (serial == recorded_serial_) {
        uploads_.insert(uploads_.begin(), recorded_.begin(), recorded_.end());
        std::move(recorded_held_.begin(), recorded_held_.end(), std::back_inserter(held_));
        ground_.cancel();
        ground_ready_ = ground_was_ready_;
        field_images_ready_ = field_images_were_ready_; // the fields themselves start over: their history was never drawn
        field_history_ = field_was_run_ = false;
        fog_images_ready_ = fog_images_were_ready_; fog_settled_ = 0; air_history_ = false;
        clouds_.frame_lost();
        ocean_.frame_lost();
        near_.frame_lost();
        cloth_.frame_lost();
        mirror_.frame_lost();
    }
    recorded_.clear();
    recorded_held_.clear(); // that frame's fence has signalled, so workers may write there again
}
float WorldRenderer::usage() const { return std::max({cluster_ranges_.usage(), prop_ranges_.usage(), foliage_ranges_.usage()}); }

// ---- Node residency ------------------------------------------------------------
bool WorldRenderer::commit_node(std::uint32_t node, world::NodeData& data) {
    if (!device_) return false;
    if (nodes_.size() <= node) nodes_.resize(std::size_t{node} + 1);
    if (nodes_[node].live) release_node(node);
    const std::uint32_t pages = data.page_count();
    if (pages > free_slots_.size()) return false;
    NodeGpu n{};
    n.cluster_count = static_cast<std::uint32_t>(data.clusters.size());
    n.prop_count = static_cast<std::uint32_t>(data.props.size());
    n.foliage_count = static_cast<std::uint32_t>(data.foliage.size());
    n.clusters = cluster_ranges_.allocate(n.cluster_count);
    n.props = prop_ranges_.allocate(n.prop_count);
    n.foliage = foliage_ranges_.allocate(n.foliage_count);
    if (n.clusters == UINT32_MAX || n.props == UINT32_MAX || n.foliage == UINT32_MAX) {
        if (n.clusters != UINT32_MAX) cluster_ranges_.release(n.clusters, n.cluster_count);
        if (n.props != UINT32_MAX) prop_ranges_.release(n.props, n.prop_count);
        if (n.foliage != UINT32_MAX) foliage_ranges_.release(n.foliage, n.foliage_count);
        return false;
    }
    for (std::uint32_t i = 0; i < pages; ++i) {
        n.slots.push_back(free_slots_.back());
        free_slots_.pop_back();
        uploads_.push_back({node, n.slots.back(), data.page_words() + std::size_t{i} * kClusterPageWords, static_cast<bool>(data.staged)});
    }
    if (n.cluster_count) {
        auto* out = static_cast<GpuClusterDesc*>(clusters_.mapped) + n.clusters;
        for (std::uint32_t i = 0; i < n.cluster_count; ++i) { GpuClusterDesc c = data.clusters[i]; c.page_id = n.slots[c.page_id]; out[i] = c; }
        (void)vmaFlushAllocation(allocator_, clusters_.alloc, VkDeviceSize{n.clusters} * sizeof(GpuClusterDesc), VkDeviceSize{n.cluster_count} * sizeof(GpuClusterDesc));
    }
    if (n.prop_count) {
        std::memcpy(static_cast<world::PropInstance*>(props_.mapped) + n.props, data.props.data(), data.props.size() * sizeof(world::PropInstance));
        (void)vmaFlushAllocation(allocator_, props_.alloc, VkDeviceSize{n.props} * sizeof(world::PropInstance), data.props.size() * sizeof(world::PropInstance));
    }
    if (n.foliage_count) {
        std::memcpy(static_cast<world::FoliagePoint*>(foliage_.mapped) + n.foliage, data.foliage.data(), data.foliage.size() * sizeof(world::FoliagePoint));
        (void)vmaFlushAllocation(allocator_, foliage_.alloc, VkDeviceSize{n.foliage} * sizeof(world::FoliagePoint), data.foliage.size() * sizeof(world::FoliagePoint));
    }
    if (pages) held_.push_back({node, std::move(data.pages), std::move(data.staged)});
    data.pages.clear();
    n.live = true;
    nodes_[node] = std::move(n);
    return true;
}
void WorldRenderer::release_node(std::uint32_t node) {
    if (node >= nodes_.size() || !nodes_[node].live) return;
    auto& n = nodes_[node];
    std::erase_if(uploads_, [&](const Upload& u) { return u.node == node; });
    std::erase_if(recorded_, [&](const Upload& u) { return u.node == node; });
    std::erase_if(held_, [&](const Held& h) { return h.node == node; });
    std::erase_if(recorded_held_, [&](const Held& h) { return h.node == node; });
    free_slots_.insert(free_slots_.end(), n.slots.begin(), n.slots.end());
    cluster_ranges_.release(n.clusters, n.cluster_count);
    prop_ranges_.release(n.props, n.prop_count);
    foliage_ranges_.release(n.foliage, n.foliage_count);
    n = {};
}

void WorldRenderer::readback(world::World& world, world::FieldBus& fields, std::uint64_t completed_frame) {
    if (!device_) return;
    (void)vmaInvalidateAllocation(allocator_, args_.alloc, 0, VK_WHOLE_SIZE);
    const auto* a = static_cast<const std::uint32_t*>(args_.mapped);
    world.set_draw_counters(a[24], a[5], a[25]);
    if (field_was_run_) { // written by world_args_main
        float v[8];
        std::memcpy(v, a + 32, sizeof v);
        Sage2FieldStats probe{};
        probe.probe_position = {field_eye_.x, field_eye_.y, field_eye_.z};
        probe.probe_wind = {v[0], v[1], v[2]}; probe.probe_heat = v[3];
        probe.probe_wetness = v[4]; probe.probe_snow = v[5]; probe.probe_scorch = v[6]; probe.probe_press = v[7];
        fields.set_probe(probe);
        field_was_run_ = false;
    }
    (void)vmaInvalidateAllocation(allocator_, ground_marks_.alloc, 0, VK_WHOLE_SIZE);
    ground_.read({static_cast<std::uint32_t*>(ground_marks_.mapped), GroundPages::kEntries});
    (void)vmaFlushAllocation(allocator_, ground_marks_.alloc, 0, VK_WHOLE_SIZE);
    if (seen_of_) {
        (void)vmaInvalidateAllocation(allocator_, water_seen_.alloc, 0, VK_WHOLE_SIZE);
        const std::span<std::uint32_t, kMirrorSeen> seen{static_cast<std::uint32_t*>(water_seen_.mapped), kMirrorSeen};
        calm_.see(seen, seen_from_, seen_of_);
        std::ranges::fill(seen, 0u);
        (void)vmaFlushAllocation(allocator_, water_seen_.alloc, 0, VK_WHOLE_SIZE);
        seen_of_ = 0;
    }
    visbuf_.process_gpu_readback(completed_frame);
}

// ---- Frame -----------------------------------------------------------------------
// Cascades snap in absolute light space, so neither camera motion nor an origin
// rebase makes shadow edges crawl.
void WorldRenderer::build_cascades(const Sage2Camera& cam, float aspect, math::Vec3 sun, WorldPos origin) noexcept {
    const math::Mat4 xf = math::camera_transform({cam.position.x, cam.position.y, cam.position.z}, cam.yaw_deg, cam.pitch_deg);
    const math::Vec3 fwd{-xf.m[8], -xf.m[9], -xf.m[10]};
    const math::Vec3 up_hint = std::abs(sun.y) > 0.95f ? math::Vec3{1, 0, 0} : math::Vec3{0, 1, 0};
    const math::Vec3 lx = math::normalize(math::cross(up_hint, sun)), ly = math::cross(sun, lx);
    const auto ddot = [](math::Vec3 a, WorldPos b) { return double{a.x} * b.x + double{a.y} * b.y + double{a.z} * b.z; };
    const float t = std::tan(math::resolve_fov_y_deg(cam.fov_y_deg, cam.focal_length_mm) * 0.5f * math::kDegToRad);
    const float k = t * t * (1.0f + aspect * aspect);
    for (std::uint32_t c = 0; c < 3; ++c) {
        const float z0 = kSplits[c], z1 = kSplits[c + 1];
        // Smallest sphere around the frustum slice, its centre clamped to the far plane.
        const float mid = std::min(0.5f * (z0 + z1) * (1.0f + k), z1);
        const float radius = std::ceil(std::sqrt((z1 - mid) * (z1 - mid) + k * z1 * z1) * 4.0f) * 0.25f;
        const double texel = 2.0 * radius / kCsmSize;
        const WorldPos center{origin.x + cam.position.x + fwd.x * mid, origin.y + cam.position.y + fwd.y * mid, origin.z + cam.position.z + fwd.z * mid};
        const float sx = static_cast<float>(std::floor(ddot(lx, center) / texel) * texel - ddot(lx, origin));
        const float sy = static_cast<float>(std::floor(ddot(ly, center) / texel) * texel - ddot(ly, origin));
        const float reach = radius + 160.0f, sz = static_cast<float>(std::floor(ddot(sun, center)) - ddot(sun, origin)) + reach;
        const float inv = 1.0f / radius, depth = 1.0f / (2.0f * radius + 320.0f);
        const float rows[4][4] = {{lx.x * inv, lx.y * inv, lx.z * inv, -sx * inv}, {-ly.x * inv, -ly.y * inv, -ly.z * inv, sy * inv},
                                  {sun.x * depth, sun.y * depth, sun.z * depth, 1.0f - sz * depth}, {0, 0, 0, 1}};
        std::memcpy(cascades_[c], rows, sizeof rows);
        cascade_texel_[c] = static_cast<float>(texel);
    }
}

// Ray proxies (GI, reflections, lamp visibility) and lantern lights around the camera.
void WorldRenderer::gather_lights_and_proxies(world::World& world, WorldPos camera) {
    if (proxy_build_ && proxy_build_->submitted && proxy_build_->done.load(std::memory_order_acquire)) {
        lighting_.set_proxy_bvh(std::move(proxy_build_->bvh));
        proxy_origin_ = proxy_build_->origin;
        has_proxy_ = true;
        proxy_build_.reset();
    }
    const std::uint64_t revision = world.draw_revision();
    // Streaming changes the surroundings of a still camera too, so revisions count wherever it
    // stands; the interval keeps a busy stream from rebuilding every frame.
    const bool moved = world::length(camera - proxy_center_) >= 24.0, changed = revision != proxy_revision_ && frame_ >= proxy_frame_ + 20u;
    if (!proxy_build_) {
        if (has_proxy_ && !moved && !changed) return;
        proxy_revision_ = revision; proxy_center_ = camera; proxy_frame_ = frame_;
        proxy_build_ = std::make_unique<ProxyBuild>();
        proxy_build_->origin = world.render_origin();
        for (const auto& item : world.draw_list()) if (world.desc(item.node).bounds.distance(camera) <= kHangReach) proxy_build_->pending.push_back(item.node);
    }
    if (proxy_build_->submitted) return;
    // A forest around the camera is a millisecond of scanning: spread it over frames.
    auto* const build = proxy_build_.get();
    camera = proxy_center_;
    std::uint32_t& boxes = build->boxes;
    const std::uint64_t begin = now_ns();
    static constexpr math::Vec3 palette[8] = {{0.075f, 0.105f, 0.125f}, {0.36f, 0.075f, 0.045f}, {0.36f, 0.345f, 0.32f}, {0.125f, 0.080f, 0.052f}, {0.42f, 0.31f, 0.15f}, {0.30f, 0.285f, 0.265f}, {0.115f, 0.112f, 0.115f}, {0.36f, 0.325f, 0.27f}};
    while (build->next < build->pending.size()) {
        const std::uint32_t node = build->pending[build->next];
        const auto* data = world.resident(node); // may have been evicted or rebuilt since the last slice
        const double away = world.desc(node).bounds.distance(camera); // beyond 180 m only large cloth matters
        const std::size_t total = data ? data->props.size() + (away <= 180.0 ? data->foliage.size() : 0u) : 0u, first = build->item;
        if (first >= total) { ++build->next; build->item = 0; continue; }
        if (now_ns() - begin > 150'000u) return;
        const std::size_t last = build->item = std::min(first + 512u, total);
        const WorldPos base = data->origin - build->origin;
        const math::Vec3 eye{static_cast<float>(camera.x - data->origin.x), static_cast<float>(camera.y - data->origin.y), static_cast<float>(camera.z - data->origin.z)};
        const math::Vec3 shift{static_cast<float>(base.x), static_cast<float>(base.y), static_cast<float>(base.z)};
        for (std::size_t i = first; i < std::min(last, data->props.size()); ++i) {
            const auto& p = data->props[i];
            auto lo = mesh_min_[p.mesh], hi = mesh_max_[p.mesh];
            if (p.mesh == world::kPropSnag) lo.x = lo.z = -0.55f, hi.x = hi.z = 0.55f; // the trunk without its spreading roots
            const math::Vec3 ex{(hi.x - lo.x) * 0.5f * p.sx, (hi.y - lo.y) * 0.5f * p.sy, (hi.z - lo.z) * 0.5f * p.sz};
            const float dx = p.px - eye.x, dy = p.py - eye.y, dz = p.pz - eye.z, reach = math::length(ex), d2 = dx * dx + dy * dy + dz * dz;
            if (bears_cloth(p.mesh) && d2 < static_cast<float>(kHangReach * kHangReach)) hang_cloth(p, data->origin, build->cloths);
            if (d2 > (160.0f + reach) * (160.0f + reach)) continue;
            const bool lamp = p.mesh == world::kPropLantern || p.mesh == world::kPropJoyato; // both burn 1.48 m up
            if (lamp && d2 < 110.0f * 110.0f && build->lamps.size() < 200)
                build->lamps.push_back({{data->origin.x + p.px, data->origin.y + p.py + 1.48 * p.sy, data->origin.z + p.pz}, static_cast<float>(p.seed % 97u)});
            // One solid box would wall up a gate's opening, shade a shrine or lamp from inside and square off a mound.
            if (lamp || p.mesh == world::kPropGate || p.mesh == world::kPropShrine || p.mesh == world::kPropSekisho || p.mesh == world::kPropIchirizuka || p.mesh == world::kPropCityGate || p.mesh == world::kPropGrandStair) continue;
            if (world::lies_flat(p.mesh) || boxes > 6000 || reach < 0.35f || reach < std::sqrt(d2) * 0.006f) continue;
            const float cy = std::cos(p.yaw), sy = std::sin(p.yaw);
            const math::Vec3 mid{(hi.x + lo.x) * 0.5f * p.sx, (hi.y + lo.y) * 0.5f * p.sy, (hi.z + lo.z) * 0.5f * p.sz};
            // Turned walls split along their length, otherwise their box would swallow the street.
            const bool long_x = ex.x > ex.z;
            const float skew = std::min(std::abs(cy), std::abs(sy));
            const int parts = skew < 0.05f ? 1 : std::clamp(static_cast<int>(std::max(ex.x, ex.z) / std::max(std::min(ex.x, ex.z), 0.2f) + 0.5f), 1, 6);
            for (int part = 0; part < parts; ++part) {
                const float f = (static_cast<float>(part) + 0.5f) / static_cast<float>(parts) * 2.0f - 1.0f;
                const float lx = mid.x + (long_x ? f * ex.x : 0.0f), lz = mid.z + (long_x ? 0.0f : f * ex.z);
                const float hx = long_x ? ex.x / static_cast<float>(parts) : ex.x, hz = long_x ? ex.z : ex.z / static_cast<float>(parts);
                const math::Vec3 c{shift.x + p.px + cy * lx + sy * lz, shift.y + p.py + mid.y, shift.z + p.pz - sy * lx + cy * lz};
                const math::Vec3 h{std::abs(cy) * hx + std::abs(sy) * hz, ex.y + std::abs(std::sin(p.pitch)) * hx, std::abs(sy) * hx + std::abs(cy) * hz};
                build->bvh.add_box(c - h, c + h, palette[std::min(p.palette, 7u)], 0.7f, 0.0f, static_cast<float>(p.style));
                ++boxes;
            }
        }
        if (away > 60.0) continue;
        for (std::size_t i = std::max(first, data->props.size()); i < last; ++i) {
            const auto& f = data->foliage[i - data->props.size()];
            const std::uint32_t species = world::foliage_species(f);
            const float dx = world::foliage_x(f) - eye.x, dz = world::foliage_z(f) - eye.z;
            if (world::kSpeciesForm[species].stratum >= world::Stratum::Shrub || dx * dx + dz * dz > 60.0f * 60.0f || boxes > 7500) continue;
            const float s = world::foliage_scale(f);
            const auto lo = mesh_min_[world::kPropMeshCount + species], hi = mesh_max_[world::kPropMeshCount + species];
            const float half = 0.5f * std::min(hi.x - lo.x, hi.z - lo.z) * s * 0.62f;
            const math::Vec3 c{shift.x + world::foliage_x(f), shift.y + f.y, shift.z + world::foliage_z(f)};
            build->bvh.add_box({c.x - half, c.y + hi.y * s * 0.32f, c.z - half}, {c.x + half, c.y + hi.y * s * 0.92f, c.z + half}, {0.05f, 0.085f, 0.03f}, 0.9f, 0.0f, 16.0f);
            ++boxes;
        }
    }
    lamps_ = std::move(build->lamps);
    cloths_ = std::move(build->cloths);
    build->submitted = true;
    core::TaskDesc task{};
    task.priority = core::TaskPriority::Low; task.flags = core::kTaskDetached; task.name = "world.proxies"; task.user_data = proxy_build_.get();
    task.function = [](const core::TaskContext&, void* user) noexcept -> Sage2Result {
        auto* b = static_cast<ProxyBuild*>(user);
        b->bvh.build();
        b->done.store(true, std::memory_order_release);
        return SAGE2_OK;
    };
    if (!jobs_ || jobs_->worker_count() == 0 || !jobs_->submit(task)) (void)task.function({}, proxy_build_.get());
}

std::uint32_t WorldRenderer::build_instances(world::World& world, const Frame& frame) {
    const WorldPos origin = world.render_origin();
    const WorldPos eye = origin + WorldPos{frame.camera->position.x, frame.camera->position.y, frame.camera->position.z};
    const auto& settings = world.settings();
    auto* inst = static_cast<GpuVisInstance*>(cpu_instances_.mapped);
    auto* batch = static_cast<WorldBatch*>(batches_.mapped);
    auto* chunk = static_cast<WorldChunk*>(chunks_.mapped);
    std::uint32_t instances = 0, batches = 0, chunks = 0;
    const auto add_batch = [&](WorldPos rel, std::uint32_t first, std::uint32_t count, std::uint32_t kind) {
        const std::uint32_t need = (count + 63) / 64;
        if (!count || batches >= kMaxBatches || chunks + need > kMaxChunks) return;
        batch[batches] = {{static_cast<float>(rel.x), static_cast<float>(rel.y), static_cast<float>(rel.z)}, first, count, kind, 0, 0};
        for (std::uint32_t i = 0; i < need; ++i) chunk[chunks++] = {batches, i * 64};
        ++batches;
    };
    mirror_finer_.resize(nodes_.size());
    for (const auto& item : world.draw_list()) {
        if (item.node >= nodes_.size() || !nodes_[item.node].live) continue;
        const auto& n = nodes_[item.node];
        const auto& desc = world.desc(item.node);
        const WorldPos rel = desc.origin - origin;
        // The mirrored view has half the resolution: it goes over to finer ground at half the distance. The list names a parent before its children.
        const bool reached = mirror_.on() && (desc.parent == UINT32_MAX || mirror_finer_[desc.parent]);
        mirror_finer_[item.node] = reached && !item.mesh && world.refined_from(item.node, eye, 0.35);
        const bool mirrored = reached && !mirror_finer_[item.node];
        if ((item.mesh || mirrored) && n.cluster_count && instances < kMaxCpuInstances) {
            GpuVisInstance g{};
            g.model_r0[3] = static_cast<float>(rel.x); g.model_r1[3] = static_cast<float>(rel.y); g.model_r2[3] = static_cast<float>(rel.z);
            g.mat_extra[1] = 1.0f; g.mat_extra[2] = 8.0f; g.mat_extra[3] = desc.key.kind == world::NodeKind::Volume ? 1.0f : 0.0f;
            g.cluster_first = n.clusters; g.cluster_count = item.mesh ? n.cluster_count : 0u;
            g.base_color[0] = mirrored ? static_cast<float>(n.cluster_count) : 0.0f; // for world_mirror_cull_main
            inst[instances++] = g;
        }
        add_batch(rel, n.props, n.prop_count, 0);
        if (n.foliage_count && desc.bounds.distance(eye) < settings.foliage_far_distance_m) add_batch(rel, n.foliage, n.foliage_count, 1);
    }
    for (const auto& m : frame.scene) {
        if (instances >= kMaxCpuInstances) break;
        auto it = scene_meshes_.find(m.mesh);
        if (it == scene_meshes_.end()) it = scene_meshes_.emplace(m.mesh, m.triangles.empty() ? SceneMesh{} : add_mesh(cook_cluster_dag(m.triangles, {}))).first;
        // A mesh that found no room ages out like an unused one and is then tried again.
        if (!it->second.range.cluster_count) { if (!it->second.used_frame) it->second.used_frame = frame_; continue; }
        it->second.used_frame = frame_;
        GpuVisInstance g{};
        std::memcpy(g.model_r0, m.rows[0], 16); std::memcpy(g.model_r1, m.rows[1], 16); std::memcpy(g.model_r2, m.rows[2], 16);
        std::memcpy(g.base_color, m.color_rough, 16);
        g.mat_extra[0] = m.metallic; g.mat_extra[1] = 1.0f; g.mat_extra[2] = 7.0f;
        g.cluster_first = it->second.range.cluster_first; g.cluster_count = it->second.range.cluster_count;
        g.max_scale = 0.0f;
        for (int c = 0; c < 3; ++c) g.max_scale = std::max(g.max_scale, math::length({m.rows[0][c], m.rows[1][c], m.rows[2][c]}));
        const float radius = it->second.range.radius * g.max_scale;
        std::memcpy(&g.lod0_tri_count, &radius, 4);
        inst[instances++] = g;
    }
    (void)vmaFlushAllocation(allocator_, cpu_instances_.alloc, 0, VkDeviceSize{instances} * sizeof(GpuVisInstance));
    (void)vmaFlushAllocation(allocator_, batches_.alloc, 0, VkDeviceSize{batches} * sizeof(WorldBatch));
    (void)vmaFlushAllocation(allocator_, chunks_.alloc, 0, VkDeviceSize{chunks} * sizeof(WorldChunk));
    chunk_count_ = chunks;
    return instances;
}

Sage2Result WorldRenderer::record(RenderGraph& rg, const Frame& frame) {
    if (!device_) return SAGE2_GRAPHICS_STATE;
    auto& world = *frame.world;
    const std::uint64_t begin = now_ns();
    const WorldPos origin = world.render_origin();
    const auto& cam = *frame.camera;
    const WorldPos eye = origin + WorldPos{cam.position.x, cam.position.y, cam.position.z};
    const auto& settings = world.settings();
    time_ = static_cast<double>(lighting_.temporal_frame()) / 60.0;
    free_buffer(burst_); // last frame's overflow staging; its fence has signalled
    ++frame_;
    requeue_unsubmitted(frame.serial);
    trim_scene_meshes();

    // Surface clipmap tiles.
    for (const auto& tile : world.take_surface_tiles(8)) {
        const std::uint32_t slot = tile.level * 64 + static_cast<std::uint32_t>(tile.z & 7) * 8 + static_cast<std::uint32_t>(tile.x & 7);
        std::memcpy(static_cast<std::byte*>(surface_.mapped) + slot * kSurfaceTileBytes, tile.texels.data(), kSurfaceTileBytes);
        (void)vmaFlushAllocation(allocator_, surface_.alloc, slot * kSurfaceTileBytes, kSurfaceTileBytes);
        auto* key = static_cast<std::int32_t*>(surface_keys_.mapped) + std::size_t{slot} * 2;
        key[0] = tile.x; key[1] = tile.z;
        (void)vmaFlushAllocation(allocator_, surface_keys_.alloc, slot * 8, 8);
        const double size = world::kSurfaceTexel[tile.level] * world::kSurfaceTileTexels;
        ground_.surface_changed(tile.level, tile.x * size, tile.z * size, size);
    }
    if (settings.terrain_direct & 1u) ground_count_ = 0;
    else plan_ground(eye, origin);
    world.set_ground_counters(ground_.composed(), ground_.resident(), ground_.waiting());
    if (!plan_mirror(frame, eye)) return SAGE2_ERROR_CAPACITY;
    const std::uint32_t instances = build_instances(world, frame);
    gather_lights_and_proxies(world, eye);

    // Every committed page is recorded this frame. Streamed ones already lie in staging memory;
    // the rest goes through the ring, or a one-frame buffer when there is more than the ring holds.
    copies_.clear();
    std::vector<const Upload*> spill;
    for (const auto& u : uploads_) {
        const VkDeviceSize to = VkDeviceSize{u.slot} * kClusterPageBytes;
        if (u.staged) { copies_.push_back(staging_pages_->source(u.words, to)); continue; }
        Result<StagingSlice> slice = std::unexpected(SAGE2_ERROR_CAPACITY);
        if (spill.empty()) slice = frame.staging->allocate(kClusterPageBytes, 256, frame.serial);
        if (!slice || !slice->mapped) { spill.push_back(&u); continue; }
        std::memcpy(slice->mapped, u.words, kClusterPageBytes);
        (void)frame.staging->flush(*slice);
        copies_.push_back({slice->buffer, slice->offset, to, kClusterPageBytes});
    }
    if (!spill.empty()) {
        if (!make_buffer(burst_, spill.size() * kClusterPageBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, Memory::Upload)) return SAGE2_ERROR_CAPACITY;
        VkDeviceSize at = 0;
        for (const auto* u : spill) {
            std::memcpy(static_cast<std::byte*>(burst_.mapped) + at, u->words, kClusterPageBytes);
            copies_.push_back({burst_.buffer, at, VkDeviceSize{u->slot} * kClusterPageBytes, kClusterPageBytes});
            at += kClusterPageBytes;
        }
        (void)vmaFlushAllocation(allocator_, burst_.alloc, 0, VK_WHOLE_SIZE);
    }
    recorded_ = std::move(uploads_);
    recorded_held_ = std::move(held_);
    held_.clear();
    recorded_serial_ = frame.serial;
    uploads_.clear();
    instance_bytes_ = VkDeviceSize{instances} * sizeof(GpuVisInstance);

    // Uniforms.
    const float aspect = static_cast<float>(frame.width) / static_cast<float>(std::max(1u, frame.height));
    const auto& atmo = frame.look->atmosphere;
    const math::Vec3 sun = sun_direction_from_angles(atmo.sun_azimuth_deg, atmo.sun_elevation_deg);
    build_cascades(cam, aspect, sun, origin);
    const float water = static_cast<float>(calm_.level() - origin.y);
    plan_fields(frame, eye, origin);
    WorldPass pass{};
    std::memcpy(pass.csm_vp_r, cascades_, sizeof cascades_);
    pass.sun_dir[0] = sun.x; pass.sun_dir[1] = sun.y; pass.sun_dir[2] = sun.z; pass.sun_dir[3] = static_cast<float>(time_);
    pass.foliage[0] = settings.foliage_mesh_distance_m; pass.foliage[1] = settings.foliage_far_distance_m;
    pass.foliage[2] = settings.grass_distance_m; pass.foliage[3] = settings.foliage_density;
    std::memcpy(pass.card_extent, card_extent_, sizeof card_extent_);
    pass.limits[0] = instances; pass.limits[1] = kMaxInstances; pass.limits[2] = kMaxCards; pass.limits[3] = kMaxShadowClusters;
    pass.shadow[0] = kSplits[3] + 10.0f; pass.shadow[1] = visbuf_.settings().lod_error_threshold_px * 1.5f;
    if (mirror_.on()) { pass.mirror[0] = water; pass.mirror[1] = static_cast<float>(calm_.farthest()); pass.mirror[2] = visbuf_.settings().lod_error_threshold_px * 4.0f; pass.mirror[3] = frame.lighting->gi_intensity; }
    std::memcpy(ubo_.mapped, &pass, sizeof pass);
    (void)vmaFlushAllocation(allocator_, ubo_.alloc, 0, VK_WHOLE_SIZE);

    const WorldPos delta = has_previous_ ? origin - previous_origin_ : WorldPos{};
    previous_origin_ = origin; has_previous_ = true;
    const math::Vec3 trans = compute_sun_transmittance({0, atmo.planet_radius_km + std::max(atmo.camera_altitude_km, 0.001f), 0}, sun, atmo);
    const auto& biome = world.camera_biome();
    WorldUniforms u{};
    const float d3[3] = {static_cast<float>(delta.x), static_cast<float>(delta.y), static_cast<float>(delta.z)};
    for (int i = 0; i < 3; ++i) { u.delta_aerial[i] = d3[i]; light_inputs_.origin_delta[i] = d3[i]; u.csm[i] = cascade_texel_[i]; u.biome[i] = biome[static_cast<std::size_t>(i)]; }
    u.delta_aerial[3] = atmo.aerial_max_distance_km * 1000.0f / std::max(atmo.aerial_strength, 0.05f);
    u.sea[0] = static_cast<float>(world::kSeaLevel - origin.y); u.sea[1] = static_cast<float>(time_);
    u.sea[2] = settings.terrain_sun_shadows ? 1.0f : 0.0f; u.sea[3] = static_cast<float>(origin.y);
    u.sun_color[0] = atmo.sun_intensity * trans.x; u.sun_color[1] = atmo.sun_intensity * trans.y; u.sun_color[2] = atmo.sun_intensity * trans.z;
    const WorldPos bvh = origin - proxy_origin_;
    u.bvh_offset[0] = static_cast<float>(bvh.x); u.bvh_offset[1] = static_cast<float>(bvh.y); u.bvh_offset[2] = static_cast<float>(bvh.z);
    for (std::uint32_t l = 0; l < 3; ++l) {
        u.surface[l][0] = static_cast<std::int32_t>(std::floor(origin.x / world::kSurfaceTexel[l]));
        u.surface[l][1] = static_cast<std::int32_t>(std::floor(origin.z / world::kSurfaceTexel[l]));
    }
    u.csm[3] = static_cast<float>(kCsmSize); u.biome[3] = biome[3];
    const auto& fog = frame.look->fog;
    u.fog[0] = fog.density; u.fog[1] = 1.0f / std::max(fog.falloff, 1.0f); u.fog[2] = static_cast<float>(fog.base - origin.y);
    std::memcpy(u.card_extent, card_extent_, sizeof card_extent_);
    for (std::uint32_t l = 0; l < GroundPages::kLevels; ++l) {
        const auto centre = ground_.centre(l);
        const std::int32_t at[2] = {static_cast<std::int32_t>(std::floor(origin.x / GroundPages::page_size(l))), static_cast<std::int32_t>(std::floor(origin.z / GroundPages::page_size(l)))};
        for (std::size_t i = 0; i < 2; ++i) { u.ground[l][i] = at[i] & 31; u.ground[l][2 + i] = centre[i] - at[i]; }
    }
    u.ground_info[0] = ground_.bias(); u.ground_info[1] = static_cast<float>(frame_ & 63u); u.ground_info[2] = settings.terrain_direct & 1u ? 0.0f : 1.0f; u.ground_info[3] = settings.terrain_direct & 2u ? 0.0f : 1.0f;
    if (!plan_sea(frame, eye, origin) || !plan_near(frame, eye, origin)) return SAGE2_ERROR_CAPACITY;
    plan_cloth(frame, eye, origin);
    if (!plan_clouds(frame, eye, origin, delta, sun, u.sun_color)) return SAGE2_ERROR_CAPACITY;
    std::copy_n(clouds_.layer(), 4, u.cloud_layer); std::copy_n(clouds_.shadow(), 4, u.cloud_shadow);
    plan_fog(frame, eye, origin, delta, sun);
    if (near_.sprays()) {
        const auto at = world::to_render(eye, origin);
        const float fov = math::resolve_fov_y_deg(cam.fov_y_deg, cam.focal_length_mm) * math::kDegToRad, aspect = static_cast<float>(frame.width) / static_cast<float>(std::max(1u, frame.height));
        near_.spray().look({fog_view(at, cam.yaw_deg, cam.pitch_deg, fov, aspect), sun, cascades_, frame.width, frame.height});
    }
    u.fog_volume[0] = kFogBegin; u.fog_volume[1] = kFogEnd; u.fog_volume[2] = std::log(kFogEnd / kFogBegin); u.fog_volume[3] = fog_run_ ? 1.0f : 0.0f;
    if (mirror_.on()) { u.mirror[0] = water; u.mirror[1] = calm_.strength(); }
    u.mirror[2] = kMirrorReach; u.mirror[3] = seen_of_ ? 1.0f : 0.0f;
    std::memcpy(uniforms_.mapped, &u, sizeof u);
    (void)vmaFlushAllocation(allocator_, uniforms_.alloc, 0, VK_WHOLE_SIZE);

    // Lighting follows the user's settings; lanterns are the world's local lights.
    auto light = *frame.lighting;
    lighting_.set_settings(light);
    lighting_.clear_lights();
    for (auto l : frame.lights) { // the host's lights first; lanterns fill what is left
        const WorldPos p = WorldPos{l.position[0], l.position[1], l.position[2]} - origin;
        l.position[0] = static_cast<float>(p.x); l.position[1] = static_cast<float>(p.y); l.position[2] = static_cast<float>(p.z);
        (void)lighting_.add_light(l);
    }
    for (const auto& lamp : lamps_) {
        const WorldPos p = lamp.p - origin;
        Sage2LightDesc l{};
        l.position[0] = static_cast<float>(p.x); l.position[1] = static_cast<float>(p.y); l.position[2] = static_cast<float>(p.z);
        l.radius = 9.0f; l.color[0] = 1.0f; l.color[1] = 0.50f; l.color[2] = 0.16f; l.intensity = 16.0f;
        l.direction[1] = -1.0f; l.cone_cos = 0.2f; l.kind = SAGE2_LIGHT_KIND_FIRE_AREA; l.flicker_phase = lamp.phase; l.cast_shadow = 1u;
        (void)lighting_.add_light(l);
    }
    world.account_main_ns(now_ns() - begin);

    // Graph.
    const auto import = [&](const char* name, const Buf& b, GraphAccess access, bool defined) {
        return rg.import_buffer(name, {b.size, 0}, reinterpret_cast<std::uint64_t>(b.buffer), access, defined);
    };
    rg_pool_ = import("world_pages", pool_, GraphAccess::BufferStorageRead, true);
    rg_instances_ = import("world_instances", instances_, GraphAccess::Undefined, false);
    rg_args_ = import("world_args", args_, GraphAccess::Undefined, false);
    rg_cards_ = import("world_cards", cards_, GraphAccess::Undefined, false);
    const auto rg_shadow_cards = import("world_shadow_cards", shadow_cards_, GraphAccess::Undefined, false);
    const auto rg_shadow_visible = import("world_shadow_visible", shadow_visible_, GraphAccess::Undefined, false);
    GraphImageDesc cd{};
    cd.width = cd.height = kCsmSize; cd.layers = 3; cd.vk_format = VK_FORMAT_D32_SFLOAT; cd.vk_aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    cd.vk_usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT; cd.bytes_per_pixel = 4;
    const auto rg_csm = rg.import_image("world_csm", cd, reinterpret_cast<std::uint64_t>(csm_), reinterpret_cast<std::uint64_t>(csm_view_),
                                        csm_ready_ ? GraphAccess::DepthSampledComputeRead : GraphAccess::Undefined, false);

    constexpr VkShaderStageFlags all = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    const auto upload = rg.add_pass("WorldUpload", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        auto& s = *static_cast<WorldRenderer*>(user);
        for (const auto& c : s.copies_) { const VkBufferCopy r{c.src_offset, c.dst_offset, c.bytes}; ctx.d->vkCmdCopyBuffer(ctx.cmd, c.src, s.pool_.buffer, 1, &r); }
        if (s.instance_bytes_) { const VkBufferCopy r{0, 0, s.instance_bytes_}; ctx.d->vkCmdCopyBuffer(ctx.cmd, s.cpu_instances_.buffer, s.instances_.buffer, 1, &r); }
        return SAGE2_OK;
    }, this);
    (void)rg.use(upload, rg_pool_, GraphAccess::BufferTransferDst);
    (void)rg.use(upload, rg_instances_, GraphAccess::BufferTransferDst);
    record_fields(rg);
    const std::pair<GraphResourceId, GraphAccess> cloth_reads[1] = {{rg_field_air_, GraphAccess::ComputeSampledRead}};
    cloth_.record(rg, cloth_reads);
    // The water moves before the plants are laid into it.
    ocean_.record(rg);
    light_inputs_.rg_sea_waves = ocean_.rg_waves; light_inputs_.rg_sea_foam = ocean_.rg_foam; light_inputs_.rg_sea_shore = ocean_.rg_shore;
    const std::pair<GraphResourceId, GraphAccess> sea_reads[2] = {{ocean_.rg_waves, GraphAccess::ComputeSampledRead}, {ocean_.rg_shore, GraphAccess::BufferStorageRead}};
    near_.record(rg, light_set_, sea_reads);
    light_inputs_.rg_near_shown = near_.rg_shown; light_inputs_.rg_near_pictures = near_.rg_pictures;
    const auto reset = rg.add_pass("WorldReset", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        auto& s = *static_cast<WorldRenderer*>(user);
        ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.reset_);
        ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.layout_, 0, 1, &s.set_, 0, nullptr);
        ctx.d->vkCmdDispatch(ctx.cmd, 1, 1, 1);
        return SAGE2_OK;
    }, this);
    (void)rg.use(reset, rg_args_, GraphAccess::BufferStorageWrite);
    const auto expand = rg.add_pass("WorldExpand", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        auto& s = *static_cast<WorldRenderer*>(user);
        if (!s.chunk_count_) return SAGE2_OK;
        ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.expand_);
        ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.layout_, 0, 1, &s.set_, 0, nullptr);
        ctx.d->vkCmdDispatch(ctx.cmd, s.chunk_count_, 1, 1);
        return SAGE2_OK;
    }, this);
    (void)rg.use(expand, rg_args_, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(expand, rg_instances_, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(expand, rg_cards_, GraphAccess::BufferStorageWrite);
    (void)rg.use(expand, rg_shadow_cards, GraphAccess::BufferStorageWrite);
    (void)rg.use(expand, rg_field_air_, GraphAccess::ComputeSampledRead);
    (void)rg.use(expand, rg_field_marks_, GraphAccess::ComputeSampledRead);
    (void)rg.use(expand, near_.rg_pictures, GraphAccess::ComputeSampledRead);
    const auto args = rg.add_pass("WorldArgs", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        auto& s = *static_cast<WorldRenderer*>(user);
        ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.args_pipe_);
        ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.layout_, 0, 1, &s.set_, 0, nullptr);
        ctx.d->vkCmdDispatch(ctx.cmd, 1, 1, 1);
        // The cull below dispatches from these arguments and also writes later words of the buffer.
        VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        mb.dstStageMask = VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT; mb.dstAccessMask = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT;
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
        ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
        return SAGE2_OK;
    }, this);
    (void)rg.use(args, rg_args_, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(args, rg_field_air_, GraphAccess::ComputeSampledRead); // the probe
    (void)rg.use(args, rg_field_marks_, GraphAccess::ComputeSampledRead);
    const auto cull = rg.add_pass("WorldShadowCull", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        auto& s = *static_cast<WorldRenderer*>(user);
        ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.shadow_cull_);
        ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.layout_, 0, 1, &s.set_, 0, nullptr);
        for (std::uint32_t c = 0; c < 3; ++c) {
            const std::uint32_t push[4] = {c};
            ctx.d->vkCmdPushConstants(ctx.cmd, s.layout_, all, 0, sizeof push, push);
            ctx.d->vkCmdDispatchIndirect(ctx.cmd, s.args_.buffer, 0);
        }
        return SAGE2_OK;
    }, this);
    (void)rg.use(cull, rg_args_, GraphAccess::BufferStorageReadWrite);
    (void)rg.use(cull, rg_instances_, GraphAccess::BufferStorageRead);
    (void)rg.use(cull, rg_shadow_visible, GraphAccess::BufferStorageWrite);
    const auto shadow = rg.add_pass("WorldShadowRaster", GraphPassKind::Raster, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
        auto& s = *static_cast<WorldRenderer*>(user);
        for (std::uint32_t c = 0; c < 3; ++c) {
            VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            depth.imageView = s.csm_layer_[c]; depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
            depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE; depth.clearValue.depthStencil = {0.0f, 0};
            VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
            ri.renderArea.extent = {kCsmSize, kCsmSize}; ri.layerCount = 1; ri.pDepthAttachment = &depth;
            ctx.d->vkCmdBeginRendering(ctx.cmd, &ri);
            const VkViewport vp{0, 0, float{kCsmSize}, float{kCsmSize}, 0, 1};
            const VkRect2D sc{{0, 0}, {kCsmSize, kCsmSize}};
            ctx.d->vkCmdSetViewport(ctx.cmd, 0, 1, &vp); ctx.d->vkCmdSetScissor(ctx.cmd, 0, 1, &sc);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.layout_, 0, 1, &s.set_, 0, nullptr);
            const std::uint32_t push[4] = {c};
            ctx.d->vkCmdPushConstants(ctx.cmd, s.layout_, all, 0, sizeof push, push);
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.shadow_);
            ctx.d->vkCmdDrawIndirect(ctx.cmd, s.args_.buffer, 48 + c * 16, 1, 16);
            // Trees near the camera cast from geometry in the first cascade; the vertex shader drops their cards there.
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.card_shadow_);
            ctx.d->vkCmdDrawIndirect(ctx.cmd, s.args_.buffer, 32, 1, 16);
            const auto cloths = s.cloth_.drawn();
            if (c < 2 && !cloths.empty()) { // a texel of the third cascade is as wide as a rope is long
                ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.cloth_shadow_);
                for (const auto& k : cloths) if (s.in_cascade(c, k.middle, k.reach)) ctx.d->vkCmdDraw(ctx.cmd, k.vertices, 1, 0, k.slot);
            }
            ctx.d->vkCmdEndRendering(ctx.cmd);
        }
        return SAGE2_OK;
    }, this);
    (void)rg.use(shadow, rg_args_, GraphAccess::BufferIndirectRead);
    (void)rg.use(shadow, rg_shadow_visible, GraphAccess::BufferStorageRead);
    (void)rg.use(shadow, rg_instances_, GraphAccess::BufferStorageRead);
    (void)rg.use(shadow, rg_shadow_cards, GraphAccess::BufferStorageRead);
    (void)rg.use(shadow, rg_pool_, GraphAccess::BufferStorageRead);
    (void)rg.use(shadow, cloth_.rg_shown, GraphAccess::BufferStorageRead);
    (void)rg.use(shadow, rg_csm, GraphAccess::DepthAttachmentWrite);

    // Pages of the ground. The atlas keeps its contents from frame to frame.
    const auto atlas = [&](const char* name, const Image& image, VkFormat format) {
        GraphImageDesc gd{};
        gd.width = gd.height = GroundPages::kAtlasTexels; gd.vk_format = format; gd.vk_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        return rg.import_image(name, gd, reinterpret_cast<std::uint64_t>(image.image), reinterpret_cast<std::uint64_t>(image.view),
                               ground_ready_ ? GraphAccess::ComputeSampledRead : GraphAccess::Undefined, ground_ready_);
    };
    const auto rg_ground_color = atlas("world_ground_color", ground_color_, kGroundColorFormat), rg_ground_tilt = atlas("world_ground_tilt", ground_tilt_, kGroundTiltFormat);
    const auto rg_ground_marks = import("world_ground_marks", ground_marks_, GraphAccess::BufferHostWrite, true);
    if (ground_count_ || !ground_ready_) {
        const auto pages = rg.add_pass("WorldGroundPages", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            auto& s = *static_cast<WorldRenderer*>(user);
            if (!s.ground_count_) return SAGE2_OK;
            const VkDescriptorSet sets[2] = {s.ground_set_, s.light_set_};
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.ground_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.ground_pl_, 0, 2, sets, 0, nullptr);
            constexpr std::uint32_t groups = (GroundPages::kTexels + 2 * GroundPages::kBorder) / 12;
            static_assert(groups * 12 == GroundPages::kTexels + 2 * GroundPages::kBorder);
            ctx.d->vkCmdDispatch(ctx.cmd, groups, groups, s.ground_count_);
            return SAGE2_OK;
        }, this);
        (void)rg.use(pages, rg_ground_color, GraphAccess::ComputeStorageWrite);
        (void)rg.use(pages, rg_ground_tilt, GraphAccess::ComputeStorageWrite);
    }
    light_inputs_.rg_ground_color = rg_ground_color; light_inputs_.rg_ground_tilt = rg_ground_tilt; light_inputs_.rg_ground_marks = rg_ground_marks; light_inputs_.rg_field_marks = rg_field_marks_;
    ground_was_ready_ = ground_ready_;
    ground_ready_ = true;

    clouds_.record(rg, frame.sky);
    light_inputs_.rg_cloud_view = clouds_.rg_view; light_inputs_.rg_cloud_shadow = clouds_.rg_shadow; light_inputs_.rg_cloudy_sky = clouds_.rg_sky; light_inputs_.rg_cloudy_dome = clouds_.rg_dome;
    record_fog(rg, rg_csm, frame.sky);
    record_mirror(rg, rg_shadow_visible, rg_csm, frame.sky);
    const auto rg_water_seen = light_inputs_.rg_water_seen = import("world_water_seen", water_seen_, GraphAccess::BufferHostWrite, true);

    geometry_.rg_pool = rg_pool_; geometry_.rg_instances = rg_instances_; geometry_.rg_args = rg_args_; geometry_.rg_cards = rg_cards_; geometry_.rg_cloth = light_inputs_.rg_cloth_shown = cloth_.rg_shown;
    const auto jitter = light.enable_taa ? halton_jitter_23(lighting_.temporal_frame()) : std::array<float, 2>{};
    geometry_.jitter_px[0] = jitter[0]; geometry_.jitter_px[1] = jitter[1];
    light_inputs_.rg_csm = rg_csm; light_inputs_.rg_cards = rg_cards_; light_inputs_.rg_instances = rg_instances_;
    std::uint32_t draws = 0;
    Sage2Result r = visbuf_.record_frame(rg, *frame.staging, frame.serial, frame.width, frame.height, cam, atmo, frame.post, frame.sky, frame.aerial,
                                               frame.post_view, frame.sky_view, frame.aerial_view, frame.sampler, draws, &lighting_, frame.exposure_ev);
    if (r == SAGE2_OK && light.debug_mode == 0u && near_.sprays()) {
        const std::pair<GraphResourceId, GraphAccess> reads[4] = {{rg_csm, GraphAccess::DepthSampledComputeRead}, {clouds_.rg_shadow, GraphAccess::ComputeSampledRead}, {clouds_.rg_dome, GraphAccess::ComputeSampledRead}, {light_inputs_.rg_fog, GraphAccess::ComputeSampledRead}};
        if (!near_.spray().draw(rg, light_set_, reads, lighting_.rg_distance(), lighting_.distance_view(), frame.sky, frame.sky_view, frame.post, frame.post_view)) r = SAGE2_ERROR_CAPACITY;
    }
    if (r == SAGE2_OK && light.debug_mode == 0u) r = bloom_.record(rg, frame.post, frame.post_view, frame.width, frame.height, frame.exposure_ev, frame.bloom_gain, frame.bloom_knee);
    (void)rg.export_resource(rg_csm, GraphAccess::DepthSampledComputeRead);
    clouds_.release(rg);
    ocean_.release(rg);
    near_.release(rg);
    cloth_.release(rg);
    mirror_.release(rg);
    (void)rg.export_resource(rg_water_seen, GraphAccess::BufferHostRead);
    (void)rg.export_resource(light_inputs_.rg_fog, GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_ground_color, GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_ground_tilt, GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_ground_marks, GraphAccess::BufferHostRead);
    csm_ready_ = true;
    return r;
}

} // namespace sage2::render
#endif
