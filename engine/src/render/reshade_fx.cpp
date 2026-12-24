// SPDX-License-Identifier: Apache-2.0
#include "reshade_fx.hpp"
#if defined(SAGE2_WITH_GRAPHICS) && defined(SAGE2_WITH_RESHADE_FX)
#include "reshade_fx_compile.hpp"
#include <open_guard.hpp>
#include <sage2_lookdev_spv.hpp>
#include <stb_image.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <random>

namespace sage2::render {
namespace {

namespace fs = std::filesystem;
namespace rfx = reshadefx::effect;
using Clock = std::chrono::steady_clock;

// Shares of the render graph's capacity (see VulkanState::render_graph) that effects may take.
constexpr std::size_t kMaxFramePasses = 200, kMaxFrameImages = 384;
constexpr const char* kPassPrefix = "Fx ";

template<std::size_t N> void copy_text(char (&out)[N], std::string_view text) noexcept {
    auto size = std::min(text.size(), N - 1);
    while (size < text.size() && size > 0 && (static_cast<unsigned char>(text[size]) & 0xC0u) == 0x80u) --size; // whole UTF-8 characters
    std::memcpy(out, text.data(), size);
    std::memset(out + size, 0, N - size);
}
std::string trim(std::string_view s) {
    const auto a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string_view::npos ? std::string{} : std::string{s.substr(a, b - a + 1)};
}
std::vector<std::string> split(std::string_view s, char separator) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at <= s.size();) {
        const auto end = std::min(s.find(separator, at), s.size());
        if (auto item = trim(s.substr(at, end - at)); !item.empty()) out.push_back(std::move(item));
        at = end + 1;
    }
    return out;
}
Result<std::string> read_file(const fs::path& path, std::uint64_t limit) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    const auto size = fs::file_size(path, ec);
    if (ec || size > limit) return std::unexpected(SAGE2_ERROR_CAPACITY);
#ifdef _WIN32
    std::FILE* file = ::_wfopen(path.c_str(), L"rb");
#else
    std::FILE* file = std::fopen(path.c_str(), "rb");
#endif
    if (!file) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    std::string text(static_cast<std::size_t>(size), '\0');
    const auto got = std::fread(text.data(), 1, text.size(), file);
    std::fclose(file);
    if (got != text.size()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    return text;
}

VkFormat vk_format(rfx::texture_format f) noexcept {
    switch (f) {
    case rfx::texture_format::r8: return VK_FORMAT_R8_UNORM;
    case rfx::texture_format::r16: return VK_FORMAT_R16_UNORM;
    case rfx::texture_format::r16f: return VK_FORMAT_R16_SFLOAT;
    case rfx::texture_format::r32f: return VK_FORMAT_R32_SFLOAT;
    case rfx::texture_format::r32u: return VK_FORMAT_R32_UINT;
    case rfx::texture_format::r32i: return VK_FORMAT_R32_SINT;
    case rfx::texture_format::rg8: return VK_FORMAT_R8G8_UNORM;
    case rfx::texture_format::rg16: return VK_FORMAT_R16G16_UNORM;
    case rfx::texture_format::rg16f: return VK_FORMAT_R16G16_SFLOAT;
    case rfx::texture_format::rg32f: return VK_FORMAT_R32G32_SFLOAT;
    case rfx::texture_format::rgba8: return VK_FORMAT_R8G8B8A8_UNORM;
    case rfx::texture_format::rgba16: return VK_FORMAT_R16G16B16A16_UNORM;
    case rfx::texture_format::rgba16f: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case rfx::texture_format::rgba32f: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case rfx::texture_format::rgba32u: return VK_FORMAT_R32G32B32A32_UINT;
    case rfx::texture_format::rgba32i: return VK_FORMAT_R32G32B32A32_SINT;
    case rfx::texture_format::rgb10a2: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case rfx::texture_format::rg11b10f: return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    default: return VK_FORMAT_UNDEFINED;
    }
}
VkFormat srgb_of(VkFormat f) noexcept {
    return f == VK_FORMAT_R8G8B8A8_UNORM ? VK_FORMAT_R8G8B8A8_SRGB : f == VK_FORMAT_B8G8R8A8_UNORM ? VK_FORMAT_B8G8R8A8_SRGB : VK_FORMAT_UNDEFINED;
}
VkBlendOp blend_op(rfx::blend_op v) noexcept {
    switch (v) {
    case rfx::blend_op::subtract: return VK_BLEND_OP_SUBTRACT;
    case rfx::blend_op::reverse_subtract: return VK_BLEND_OP_REVERSE_SUBTRACT;
    case rfx::blend_op::min: return VK_BLEND_OP_MIN;
    case rfx::blend_op::max: return VK_BLEND_OP_MAX;
    default: return VK_BLEND_OP_ADD;
    }
}
VkBlendFactor blend_factor(rfx::blend_factor v) noexcept {
    static constexpr VkBlendFactor map[] = {
        VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC_COLOR, VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,
        VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR, VK_BLEND_FACTOR_SRC_ALPHA,
        VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_DST_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA};
    const auto i = static_cast<std::size_t>(v);
    return i < std::size(map) ? map[i] : VK_BLEND_FACTOR_ONE;
}
VkStencilOp stencil_op(rfx::stencil_op v) noexcept {
    static constexpr VkStencilOp map[] = {
        VK_STENCIL_OP_ZERO, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_INCREMENT_AND_CLAMP,
        VK_STENCIL_OP_DECREMENT_AND_CLAMP, VK_STENCIL_OP_INVERT, VK_STENCIL_OP_INCREMENT_AND_WRAP, VK_STENCIL_OP_DECREMENT_AND_WRAP};
    const auto i = static_cast<std::size_t>(v);
    return i < std::size(map) ? map[i] : VK_STENCIL_OP_KEEP;
}
VkSamplerAddressMode address_mode(rfx::texture_address_mode v) noexcept {
    switch (v) {
    case rfx::texture_address_mode::wrap: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case rfx::texture_address_mode::mirror: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case rfx::texture_address_mode::border: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    default: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
}

struct Buffer { VkBuffer buffer{}; VmaAllocation memory{}; void* mapped{}; };

void free_buffer(const FxDevice& dev, Buffer& b) noexcept {
    if (b.buffer) vmaDestroyBuffer(dev.allocator, b.buffer, b.memory);
    b = {};
}
bool make_upload_buffer(const FxDevice& dev, VkDeviceSize bytes, VkBufferUsageFlags usage, Buffer& b) noexcept {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = bytes; info.usage = usage;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo out{};
    if (vmaCreateBuffer(dev.allocator, &info, &alloc, &b.buffer, &b.memory, &out) != VK_SUCCESS) return false;
    b.mapped = out.pMappedData;
    return b.mapped != nullptr;
}

struct ImageDesc {
    VkFormat format{};
    VkImageType type{VK_IMAGE_TYPE_2D};
    VkExtent3D extent{1, 1, 1};
    std::uint32_t levels{1};
    bool target{}, storage{};
    std::string source; // image file, empty = none
    bool operator==(const ImageDesc& o) const noexcept {
        return format == o.format && type == o.type && extent.width == o.extent.width && extent.height == o.extent.height &&
               extent.depth == o.extent.depth && levels == o.levels && target == o.target && storage == o.storage && source == o.source;
    }
};

// Destroyed only while no submitted command buffer can use it (see State::retired).
struct Image {
    FxDevice dev;
    ImageDesc desc;
    std::string name;
    std::uint64_t bytes{};
    VkImage image{};
    VmaAllocation memory{};
    VkImageView view{}, view_srgb{}, target{}, target_srgb{};
    std::vector<VkImageView> level_views;
    Buffer upload;       // pending file contents
    GraphAccess state{GraphAccess::Undefined}, next_state{GraphAccess::Undefined};
    bool ready{}, next_ready{};
    std::uint64_t frame{}; // of rg
    GraphResourceId rg{};

    ~Image() {
        const auto& d = *dev.d;
        free_buffer(dev, upload);
        for (auto v : {view, view_srgb, target, target_srgb}) if (v) d.vkDestroyImageView(dev.device, v, nullptr);
        for (auto v : level_views) if (v) d.vkDestroyImageView(dev.device, v, nullptr);
        if (image) vmaDestroyImage(dev.allocator, image, memory);
    }
};
using ImagePtr = std::shared_ptr<Image>;

VkFormatFeatureFlags features(const FxDevice& dev, VkFormat format) noexcept {
    VkFormatProperties p{};
    dev.i->vkGetPhysicalDeviceFormatProperties(dev.physical, format, &p);
    return p.optimalTilingFeatures;
}

ImagePtr make_image(const FxDevice& dev, const ImageDesc& desc, std::string name, std::string& error) {
    const auto supported = features(dev, desc.format);
    if (!(supported & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) || (desc.target && !(supported & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)) ||
        (desc.storage && !(supported & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT))) {
        error += "error: texture " + name + ": this GPU does not support its format for this use\n";
        return {};
    }
    auto image = std::make_shared<Image>();
    image->dev = dev; image->desc = desc; image->name = std::move(name);
    const auto fail = [&](const char* what) -> ImagePtr { error += "error: texture " + image->name + ": " + what + "\n"; return {}; };

    const VkFormat srgb = srgb_of(desc.format);
    const VkFormat formats[2] = {desc.format, srgb};
    VkImageFormatListCreateInfo list{VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO};
    list.viewFormatCount = 2; list.pViewFormats = formats;
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    if (srgb) { info.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT; info.pNext = &list; }
    info.imageType = desc.type; info.format = desc.format; info.extent = desc.extent; info.mipLevels = desc.levels; info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT; info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (desc.target) info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (desc.storage) info.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    VmaAllocationCreateInfo alloc{}; alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VmaAllocationInfo allocated{};
    if (vmaCreateImage(dev.allocator, &info, &alloc, &image->image, &image->memory, &allocated) != VK_SUCCESS) return fail("out of GPU memory");
    image->bytes = allocated.size;

    const auto view = [&](VkFormat format, VkImageUsageFlags usage, std::uint32_t level, std::uint32_t levels, VkImageView& out) {
        VkImageViewUsageCreateInfo use{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO}; use.usage = usage; // sRGB views cannot be storage
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.pNext = &use; v.image = image->image; v.format = format;
        v.viewType = desc.type == VK_IMAGE_TYPE_1D ? VK_IMAGE_VIEW_TYPE_1D : desc.type == VK_IMAGE_TYPE_3D ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
        v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, levels, 0, 1};
        return dev.d->vkCreateImageView(dev.device, &v, nullptr, &out) == VK_SUCCESS;
    };
    bool ok = view(desc.format, VK_IMAGE_USAGE_SAMPLED_BIT, 0, desc.levels, image->view);
    if (srgb) ok = ok && view(srgb, VK_IMAGE_USAGE_SAMPLED_BIT, 0, desc.levels, image->view_srgb);
    if (desc.target) ok = ok && view(desc.format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, 1, image->target);
    if (desc.target && srgb) ok = ok && view(srgb, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, 1, image->target_srgb);
    for (std::uint32_t level = 0; ok && desc.storage && level < desc.levels; ++level)
        ok = view(desc.format, VK_IMAGE_USAGE_STORAGE_BIT, level, 1, image->level_views.emplace_back());
    return ok ? image : fail("view creation failed");
}

struct PassGpu {
    struct Use { Image* image; GraphAccess access; };
    struct ColorSlot { std::uint32_t binding; VkSampler sampler; bool srgb; };
    std::string label;
    VkPipeline pipeline{};
    VkDescriptorSet textures{}, storages{};
    std::vector<Use> uses;           // everything but the back buffer and depth
    std::vector<ColorSlot> color;    // sampled back buffer
    bool reads_depth{}, compute{}, back_buffer{}, swap{}, srgb{}, clear{}, stencil{}, blends{};
    std::vector<Image*> targets, mips;
    std::uint32_t vertices{}, width{}, height{}, depth{}; // viewport or dispatch size
};

struct EffectGpu {
    FxDevice dev;
    std::vector<ImagePtr> images; // parallel to the module's textures, null for semantics
    std::vector<VkSampler> samplers;
    Buffer uniforms;
    VkDescriptorSetLayout set_layouts[3]{};
    VkPipelineLayout layout{};
    VkDescriptorPool pool{};
    VkDescriptorSet uniform_set{};
    std::vector<std::vector<PassGpu>> techniques;
    bool reads_depth{};
    ~EffectGpu() {
        const auto& d = *dev.d;
        for (auto& technique : techniques) for (auto& pass : technique) if (pass.pipeline) d.vkDestroyPipeline(dev.device, pass.pipeline, nullptr);
        if (layout) d.vkDestroyPipelineLayout(dev.device, layout, nullptr);
        if (pool) d.vkDestroyDescriptorPool(dev.device, pool, nullptr);
        for (auto l : set_layouts) if (l) d.vkDestroyDescriptorSetLayout(dev.device, l, nullptr);
        for (auto s : samplers) if (s) d.vkDestroySampler(dev.device, s, nullptr);
        free_buffer(dev, uniforms);
    }
};

struct Effect {
    Sage2FxEffect id{};
    fs::path file;
    std::string name, log;
    bool compiled{};               // the last compile succeeded
    fx::CompiledEffect good;       // the last successful one
    std::uint32_t width{}, height{};
    bool deep{};                   // last compiled for the deep back buffer
    bool good_deep{};              // `good` was
    bool needs_8bit{};             // tried there and found to rely on sRGB views
    std::vector<std::pair<fs::path, fs::file_time_type>> watched;
    std::vector<std::uint8_t> values; // uniform block contents
    std::vector<std::uint8_t> enabled; // per technique
    std::vector<float> gpu_ms;
    std::shared_ptr<EffectGpu> gpu;
    bool gpu_failed{};
};

std::uint32_t component_count(const rfx::uniform& u) noexcept {
    return u.type.components() * (u.type.is_array() ? u.type.array_length : 1u);
}
// Byte offset of a flat component index: matrix rows and array elements are 16-byte aligned.
std::size_t component_offset(const rfx::uniform& u, std::uint32_t i) noexcept {
    const auto per = u.type.components(), element = i / per, inner = i % per;
    if (u.type.is_matrix()) return u.offset + (element * u.type.rows * 4u + inner / u.type.cols * 4u + inner % u.type.cols) * 4u;
    if (u.type.is_array()) return u.offset + (element * 4u + inner) * 4u;
    return u.offset + inner * 4u;
}
void set_number(Effect& e, const rfx::uniform& u, std::uint32_t i, double value) noexcept {
    if (i >= component_count(u)) return;
    const auto at = component_offset(u, i);
    if (at + 4 > e.values.size()) return;
    std::uint32_t bits{};
    if (u.type.is_floating_point()) { const auto f = static_cast<float>(value); std::memcpy(&bits, &f, 4); }
    else if (u.type.is_boolean()) bits = value != 0.0;
    else if (u.type.is_signed()) { const auto n = static_cast<std::int32_t>(value); std::memcpy(&bits, &n, 4); }
    else bits = static_cast<std::uint32_t>(static_cast<std::uint64_t>(std::max(value, 0.0)));
    std::memcpy(e.values.data() + at, &bits, 4);
}
double get_number(const Effect& e, const rfx::uniform& u, std::uint32_t i) noexcept {
    std::uint32_t bits{};
    if (i >= component_count(u) || component_offset(u, i) + 4 > e.values.size()) return 0.0;
    std::memcpy(&bits, e.values.data() + component_offset(u, i), 4);
    if (u.type.is_floating_point()) { float f; std::memcpy(&f, &bits, 4); return static_cast<double>(f); }
    if (u.type.is_signed()) { std::int32_t n; std::memcpy(&n, &bits, 4); return n; }
    return bits;
}
std::uint32_t initial_bits(const rfx::uniform& u, std::uint32_t i) noexcept {
    if (!u.has_initializer_value) return 0;
    const auto per = u.type.components();
    const auto* c = &u.initializer_value;
    if (u.type.is_array()) {
        if (i / per >= c->array_data.size()) return 0;
        c = &c->array_data[i / per];
    }
    const auto bits = c->as_uint[i % per];
    return u.type.is_boolean() ? bits != 0u : bits;
}
void reset_uniform(Effect& e, const rfx::uniform& u) noexcept {
    for (std::uint32_t i = 0; i < component_count(u); ++i) {
        const auto bits = initial_bits(u, i);
        if (component_offset(u, i) + 4 <= e.values.size()) std::memcpy(e.values.data() + component_offset(u, i), &bits, 4);
    }
}
std::string source_of(const rfx::uniform& u) { return fx::annotation_text(u, "source"); }
bool technique_flag(const rfx::technique& t, const char* name) noexcept { return fx::annotation_number(t, name) != 0.0f; }

} // namespace

struct ReshadeFx::State {
    struct Slot { Sage2FxEffect effect; std::uint32_t technique; };
    enum class StepKind { Initialize, Depth, Copy, Shader, Mips };
    struct Step {
        State* self{};
        StepKind kind{};
        EffectGpu* effect{};
        PassGpu* pass{};
        Image *source{}, *destination{}; // Copy; destination: the back buffer a Shader step draws into
        bool clear_stencil{};
        std::vector<Image*> images;      // Initialize
        FxFrame frame;                   // Depth
        std::uint32_t slot{UINT32_MAX};  // owner, for timings
    };
    struct DepthPush { std::uint32_t mode; float far_plane, tan_half[2], near_z, far_z; std::uint32_t width, height; };

    FxDevice dev{};
    Sage2FxSettings config{1u, 1u, 1000.0f, 0u};
    std::vector<fs::path> search;
    std::vector<std::pair<std::string, std::string>> definitions;
    std::vector<std::unique_ptr<Effect>> effects;
    std::vector<Slot> order;
    Sage2FxEffect next_id{1};
    std::string last_log;
    Sage2FxPointer pointer{}, previous_pointer{};
    std::map<std::string, std::weak_ptr<Image>> shared; // by unique name: equal textures are shared between effects

    std::uint32_t width{1920}, height{1080};
    VkFormat format{};               // of the swapchain
    bool full_blend{}, anisotropy{}, portability{};
    VkPhysicalDeviceLimits limits{};
    ImagePtr color[2], depth;
    std::uint32_t current{};
    VkImage stencil{}; VmaAllocation stencil_memory{}; VkImageView stencil_view{}; VkFormat stencil_format{};
    VkDescriptorSetLayout depth_set_layout{}; VkPipelineLayout depth_layout{}; VkPipeline depth_pipeline{};
    VkDescriptorPool depth_pool{}; VkDescriptorSet depth_set{};
    bool deep{}, deep_supported{};
    std::vector<std::shared_ptr<EffectGpu>> retired; // may still be in the frame in flight; freed after the next fence

    std::deque<Step> steps;
    std::vector<Slot> active;
    std::vector<std::uint32_t> timed; // active-slot index of every graph pass, in order
    std::vector<Slot> timed_slots;
    std::uint64_t frame{};
    std::uint32_t copies{}, passes{}, reloads{};
    float compile_ms{}, gpu_ms{};
    Clock::time_point start{Clock::now()}, previous{start}, polled{start};
    std::minstd_rand random{12345};

    // ---- bookkeeping -----------------------------------------------------------------
    Effect* find(Sage2FxEffect id) const noexcept {
        for (const auto& e : effects) if (e->id == id) return e.get();
        return nullptr;
    }
    std::uint32_t find_technique(const Effect& e, std::string_view name) const noexcept {
        for (std::uint32_t i = 0; i < e.good.module.techniques.size(); ++i)
            if (e.good.module.techniques[i].name == name) return i;
        return UINT32_MAX;
    }
    void retire(Effect& e) {
        if (e.gpu) retired.push_back(std::move(e.gpu));
        e.gpu.reset();
        e.gpu_failed = false;
    }
    void watch(Effect& e, const std::vector<fs::path>& files) {
        e.watched.clear();
        for (const auto& f : files) {
            std::error_code ec;
            const auto time = fs::last_write_time(f, ec);
            e.watched.emplace_back(f, ec ? fs::file_time_type{} : time);
        }
    }

    // Compiles for the current size. A failure keeps whatever was running.
    bool compile(Effect& e) { e.needs_8bit = false; return compile(e, deep); } // new source or definitions
    bool compile(Effect& e, bool for_deep) {
        fx::CompileRequest request;
        request.file = e.file; request.include_paths = search; request.definitions = definitions;
        request.width = width; request.height = height; request.depth_far = config.depth_far_plane; request.deep_color = for_deep;
        if (dev.physical) {
            VkPhysicalDeviceProperties p{};
            dev.i->vkGetPhysicalDeviceProperties(dev.physical, &p);
            request.vendor = p.vendorID; request.device = p.deviceID;
            request.limits.texture_dimension = std::min(request.limits.texture_dimension, p.limits.maxImageDimension2D);
            request.limits.texture_dimension_3d = std::min(request.limits.texture_dimension_3d, p.limits.maxImageDimension3D);
            request.limits.uniform_bytes = std::min(request.limits.uniform_bytes, p.limits.maxUniformBufferRange);
        }
        auto result = fx::compile_effect(request);
        compile_ms = result.milliseconds;
        e.log = last_log = result.log;
        e.compiled = result.ok;
        if (!result.dependencies.empty()) watch(e, result.dependencies);
        e.width = width; e.height = height; e.deep = for_deep;
        // A broken edit leaves the running version, and with it the buffer, alone.
        if (for_deep) e.needs_8bit = result.ok ? fx::wants_srgb_back_buffer(result.module) : !e.good_deep;
        if (!result.ok) return false;
        e.good_deep = for_deep;

        // Carry edited values and technique state over by name.
        const auto old_module = std::move(e.good.module);
        const auto old_values = std::move(e.values);
        const auto old_enabled = std::move(e.enabled);
        e.good = std::move(result);
        auto& m = e.good.module;
        e.values.assign((m.total_uniform_size + 15u) & ~15u, 0);
        for (const auto& u : m.uniforms) {
            reset_uniform(e, u);
            for (const auto& o : old_module.uniforms) {
                if (o.unique_name != u.unique_name || !(o.type == u.type)) continue;
                for (std::uint32_t i = 0; i < component_count(u); ++i) {
                    std::uint32_t bits;
                    std::memcpy(&bits, old_values.data() + component_offset(o, i), 4);
                    if (bits != initial_bits(o, i)) std::memcpy(e.values.data() + component_offset(u, i), &bits, 4);
                }
            }
        }
        e.enabled.assign(m.techniques.size(), 0);
        e.gpu_ms.assign(m.techniques.size(), 0.0f);
        std::vector<std::uint8_t> known(m.techniques.size(), 0);
        for (std::uint32_t i = 0; i < m.techniques.size(); ++i) {
            const auto old = std::find_if(old_module.techniques.begin(), old_module.techniques.end(), [&](const auto& t) { return t.name == m.techniques[i].name; });
            known[i] = old != old_module.techniques.end();
            e.enabled[i] = known[i] ? old_enabled[static_cast<std::size_t>(old - old_module.techniques.begin())] : technique_flag(m.techniques[i], "enabled");
        }
        std::erase_if(order, [&](Slot& s) { // positions survive, indices are remapped
            if (s.effect != e.id) return false;
            s.technique = find_technique(e, old_module.techniques[s.technique].name);
            return s.technique == UINT32_MAX;
        });
        for (std::uint32_t i = 0; i < m.techniques.size(); ++i) if (!known[i]) order.push_back({e.id, i});
        retire(e);
        return true;
    }

    void poll_files() {
        const auto now = Clock::now();
        if (!config.auto_reload || now - polled < std::chrono::milliseconds{500}) return;
        polled = now;
        for (auto& e : effects) {
            const bool changed = std::any_of(e->watched.begin(), e->watched.end(), [](const auto& w) {
                std::error_code ec;
                const auto time = fs::last_write_time(w.first, ec);
                return !ec && time != w.second; // a file that is being replaced is briefly missing
            });
            if (changed) { ++reloads; (void)compile(*e); }
        }
    }

    // ---- GPU objects -----------------------------------------------------------------
    void load_pixels(Image& image, std::string& log) {
        const auto& desc = image.desc;
        const auto fail = [&](const std::string& why) { log += "warning: texture " + image.name + ": " + why + ", using black\n"; };
        const fs::path relative{desc.source};
        if (relative.is_absolute() || std::any_of(relative.begin(), relative.end(), [](const fs::path& p) { return p == ".."; }))
            return fail("'" + desc.source + "' must stay inside the texture directories");
        fs::path found;
        std::vector<fs::path> roots;
        std::error_code ec;
        for (const auto& e : effects) roots.push_back(e->file.parent_path());
        roots.insert(roots.end(), search.begin(), search.end());
        for (const auto& root : roots)
            for (const auto& candidate : {root / relative, root / "Textures" / relative})
                if (found.empty() && fs::is_regular_file(candidate, ec) && fx::inside_roots(candidate, roots)) found = candidate;
        if (found.empty()) return fail("cannot find '" + desc.source + "'");
        const std::uint32_t channels = desc.format == VK_FORMAT_R8_UNORM ? 1 : desc.format == VK_FORMAT_R8G8_UNORM ? 2 : desc.format == VK_FORMAT_R8G8B8A8_UNORM ? 4 : 0;
        if (!channels || desc.type != VK_IMAGE_TYPE_2D) return fail("only R8, RG8 and RGBA8 2D textures can be loaded from a file");
        const auto file = read_file(found, 64ull << 20);
        if (!file) return fail("cannot read '" + desc.source + "'");
        const auto* data = reinterpret_cast<const stbi_uc*>(file->data());
        int w{}, h{}, n{};
        if (!stbi_info_from_memory(data, static_cast<int>(file->size()), &w, &h, &n) || w <= 0 || h <= 0 || w > 8192 || h > 8192)
            return fail("'" + desc.source + "' is not a supported image");
        const std::unique_ptr<stbi_uc, void (*)(void*)> pixels{stbi_load_from_memory(data, static_cast<int>(file->size()), &w, &h, &n, 4), stbi_image_free};
        if (!pixels) return fail("cannot decode '" + desc.source + "'");
        const auto width_out = desc.extent.width, height_out = desc.extent.height;
        if (!make_upload_buffer(dev, VkDeviceSize{width_out} * height_out * channels, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, image.upload)) return fail("out of memory");
        auto* out = static_cast<std::uint8_t*>(image.upload.mapped);
        for (std::uint32_t y = 0; y < height_out; ++y) {
            const auto y0 = std::uint64_t{y} * static_cast<unsigned>(h) / height_out, y1 = std::max(y0 + 1, std::uint64_t{y + 1} * static_cast<unsigned>(h) / height_out);
            for (std::uint32_t x = 0; x < width_out; ++x) { // box filter down, nearest up
                const auto x0 = std::uint64_t{x} * static_cast<unsigned>(w) / width_out, x1 = std::max(x0 + 1, std::uint64_t{x + 1} * static_cast<unsigned>(w) / width_out);
                std::uint64_t sum[4]{};
                for (auto sy = y0; sy < y1; ++sy)
                    for (auto sx = x0; sx < x1; ++sx)
                        for (std::uint32_t c = 0; c < 4; ++c) sum[c] += pixels.get()[(sy * static_cast<unsigned>(w) + sx) * 4 + c];
                for (std::uint32_t c = 0; c < channels; ++c) *out++ = static_cast<std::uint8_t>(sum[c] / ((y1 - y0) * (x1 - x0)));
            }
        }
        (void)vmaFlushAllocation(dev.allocator, image.upload.memory, 0, VK_WHOLE_SIZE);
    }

    VkShaderModule shader(const std::vector<std::uint32_t>& words) const noexcept {
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = words.size() * 4; info.pCode = words.data();
        VkShaderModule module{};
        return dev.d->vkCreateShaderModule(dev.device, &info, nullptr, &module) == VK_SUCCESS ? module : VK_NULL_HANDLE;
    }

    bool ensure_stencil() {
        if (stencil) return true;
        stencil_format = VK_FORMAT_UNDEFINED;
        for (auto f : {VK_FORMAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT})
            if (!stencil_format && (features(dev, f) & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) stencil_format = f;
        if (!stencil_format) return false;
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D; info.format = stencil_format; info.extent = {width, height, 1}; info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT; info.tiling = VK_IMAGE_TILING_OPTIMAL; info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        VmaAllocationCreateInfo alloc{}; alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateImage(dev.allocator, &info, &alloc, &stencil, &stencil_memory, nullptr) != VK_SUCCESS) return false;
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image = stencil; v.viewType = VK_IMAGE_VIEW_TYPE_2D; v.format = stencil_format;
        v.subresourceRange = {stencil_aspect(), 0, 1, 0, 1};
        return dev.d->vkCreateImageView(dev.device, &v, nullptr, &stencil_view) == VK_SUCCESS;
    }
    VkImageAspectFlags stencil_aspect() const noexcept {
        return stencil_format == VK_FORMAT_S8_UINT ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_STENCIL_BIT | VK_IMAGE_ASPECT_DEPTH_BIT;
    }
    void drop_size_dependent() noexcept {
        color[0].reset(); color[1].reset();
        if (stencil_view) dev.d->vkDestroyImageView(dev.device, stencil_view, nullptr);
        if (stencil) vmaDestroyImage(dev.allocator, stencil, stencil_memory);
        stencil_view = {}; stencil = {}; stencil_memory = {};
    }

    bool make_layouts(EffectGpu& g, const rfx::effect_module& m, std::uint32_t textures, std::uint32_t storages, std::uint32_t pass_count) {
        const auto& d = *dev.d;
        const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
        const VkDescriptorType types[3] = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
        const std::uint32_t counts[3] = {m.total_uniform_size ? 1u : 0u, textures, storages};
        for (int set = 0; set < 3; ++set) {
            std::vector<VkDescriptorSetLayoutBinding> bindings(counts[set]);
            for (std::uint32_t i = 0; i < counts[set]; ++i) bindings[i] = {i, types[set], 1, set == 2 ? VkShaderStageFlags{VK_SHADER_STAGE_COMPUTE_BIT} : stages, nullptr};
            VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            info.bindingCount = counts[set]; info.pBindings = bindings.data();
            if (d.vkCreateDescriptorSetLayout(dev.device, &info, nullptr, &g.set_layouts[set]) != VK_SUCCESS) return false;
        }
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 3; pl.pSetLayouts = g.set_layouts;
        if (d.vkCreatePipelineLayout(dev.device, &pl, nullptr, &g.layout) != VK_SUCCESS) return false;
        const VkDescriptorPoolSize sizes[3] = {{types[0], 1}, {types[1], std::max(textures, 1u) * pass_count}, {types[2], std::max(storages, 1u) * pass_count}};
        VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool.maxSets = 1 + 2 * pass_count; pool.poolSizeCount = 3; pool.pPoolSizes = sizes;
        return d.vkCreateDescriptorPool(dev.device, &pool, nullptr, &g.pool) == VK_SUCCESS;
    }
    VkDescriptorSet allocate_set(EffectGpu& g, int set) const noexcept {
        VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        info.descriptorPool = g.pool; info.descriptorSetCount = 1; info.pSetLayouts = &g.set_layouts[set];
        VkDescriptorSet out{};
        return dev.d->vkAllocateDescriptorSets(dev.device, &info, &out) == VK_SUCCESS ? out : VK_NULL_HANDLE;
    }

    VkSampler make_sampler(const rfx::sampler& s, VkFormat texture_format) const noexcept {
        const bool linear = (features(dev, texture_format) & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
        const auto f = static_cast<std::uint32_t>(s.filter);
        const bool aniso = s.filter == rfx::filter_mode::anisotropic;
        VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        info.minFilter = linear && (f & 0x10u) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        info.magFilter = linear && (f & 0x04u) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        info.mipmapMode = linear && (f & 0x01u) ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.addressModeU = address_mode(s.address_u); info.addressModeV = address_mode(s.address_v); info.addressModeW = address_mode(s.address_w);
        info.mipLodBias = portability ? 0.0f : std::clamp(s.lod_bias, -limits.maxSamplerLodBias, limits.maxSamplerLodBias);
        info.anisotropyEnable = aniso && linear && anisotropy; info.maxAnisotropy = info.anisotropyEnable ? std::min(16.0f, limits.maxSamplerAnisotropy) : 1.0f;
        info.minLod = std::clamp(s.min_lod, 0.0f, VK_LOD_CLAMP_NONE); info.maxLod = std::clamp(s.max_lod, info.minLod, VK_LOD_CLAMP_NONE);
        info.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        VkSampler out{};
        return dev.d->vkCreateSampler(dev.device, &info, nullptr, &out) == VK_SUCCESS ? out : VK_NULL_HANDLE;
    }

    bool make_pipeline(EffectGpu& g, const Effect& e, const rfx::pass& p, PassGpu& out, std::string& log) {
        const auto& d = *dev.d;
        const auto module_of = [&](const std::string& entry) {
            const auto it = e.good.spirv.find(entry);
            return it != e.good.spirv.end() ? shader(it->second) : VK_NULL_HANDLE;
        };
        const auto stage = [](VkShaderStageFlagBits bit, VkShaderModule module, const std::string& entry) {
            VkPipelineShaderStageCreateInfo s{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
            s.stage = bit; s.module = module; s.pName = entry.c_str();
            return s;
        };
        VkResult result = VK_ERROR_INITIALIZATION_FAILED;
        if (out.compute) {
            const auto module = module_of(p.cs_entry_point);
            VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            info.stage = stage(VK_SHADER_STAGE_COMPUTE_BIT, module, p.cs_entry_point); info.layout = g.layout;
            if (module) result = d.vkCreateComputePipelines(dev.device, dev.cache, 1, &info, nullptr, &out.pipeline);
            if (module) d.vkDestroyShaderModule(dev.device, module, nullptr);
        } else {
            const auto vs = module_of(p.vs_entry_point);
            const auto ps = p.ps_entry_point.empty() ? VK_NULL_HANDLE : module_of(p.ps_entry_point);
            const VkPipelineShaderStageCreateInfo stages[2] = {stage(VK_SHADER_STAGE_VERTEX_BIT, vs, p.vs_entry_point), stage(VK_SHADER_STAGE_FRAGMENT_BIT, ps, p.ps_entry_point)};
            const std::uint32_t count = out.back_buffer ? 1u : static_cast<std::uint32_t>(out.targets.size());
            VkFormat formats[8]{};
            VkPipelineColorBlendAttachmentState attachments[8]{};
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto base = out.back_buffer ? color[0]->desc.format : out.targets[i]->desc.format;
                formats[i] = out.srgb && srgb_of(base) ? srgb_of(base) : base;
                const auto from = full_blend ? i : 0u; // without independent blending every target follows the first
                attachments[i] = {p.blend_enable[from], blend_factor(p.source_color_blend_factor[from]), blend_factor(p.dest_color_blend_factor[from]), blend_op(p.color_blend_op[from]),
                                  blend_factor(p.source_alpha_blend_factor[from]), blend_factor(p.dest_alpha_blend_factor[from]), blend_op(p.alpha_blend_op[from]),
                                  VkColorComponentFlags{p.render_target_write_mask[from]} & 0xFu};
                if (attachments[i].blendEnable && !(features(dev, base) & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)) {
                    attachments[i].blendEnable = VK_FALSE;
                    log += "warning: " + out.label + ": this GPU cannot blend into that render target format\n";
                }
            }
            VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            switch (p.topology) {
            case rfx::primitive_topology::point_list: assembly.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST; break;
            case rfx::primitive_topology::line_list: assembly.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST; break;
            case rfx::primitive_topology::line_strip: assembly.topology = VK_PRIMITIVE_TOPOLOGY_LINE_STRIP; break;
            case rfx::primitive_topology::triangle_strip: assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP; break;
            default: assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; break;
            }
            VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            viewport.viewportCount = viewport.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            raster.polygonMode = VK_POLYGON_MODE_FILL; raster.cullMode = VK_CULL_MODE_NONE; raster.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
            ds.stencilTestEnable = out.stencil;
            ds.front = {stencil_op(p.stencil_fail_op), stencil_op(p.stencil_pass_op), stencil_op(p.stencil_depth_fail_op),
                        static_cast<VkCompareOp>(p.stencil_comparison_func), p.stencil_read_mask, p.stencil_write_mask, p.stencil_reference_value};
            ds.back = ds.front;
            VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            blend.attachmentCount = count; blend.pAttachments = attachments;
            const VkDynamicState states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dynamic.dynamicStateCount = 2; dynamic.pDynamicStates = states;
            VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
            rendering.colorAttachmentCount = count; rendering.pColorAttachmentFormats = formats;
            if (out.stencil) rendering.stencilAttachmentFormat = stencil_format;
            VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            info.pNext = &rendering; info.stageCount = ps ? 2u : 1u; info.pStages = stages;
            info.pVertexInputState = &input; info.pInputAssemblyState = &assembly; info.pViewportState = &viewport; info.pRasterizationState = &raster;
            info.pMultisampleState = &samples; info.pDepthStencilState = &ds; info.pColorBlendState = &blend; info.pDynamicState = &dynamic; info.layout = g.layout;
            if (vs && (ps || p.ps_entry_point.empty())) result = d.vkCreateGraphicsPipelines(dev.device, dev.cache, 1, &info, nullptr, &out.pipeline);
            if (vs) d.vkDestroyShaderModule(dev.device, vs, nullptr);
            if (ps) d.vkDestroyShaderModule(dev.device, ps, nullptr);
        }
        if (result != VK_SUCCESS) log += "error: " + out.label + ": pipeline creation failed (VkResult " + std::to_string(result) + ")\n";
        return result == VK_SUCCESS;
    }

    bool build(Effect& e) {
        const auto& m = e.good.module;
        auto g = std::make_shared<EffectGpu>();
        g->dev = dev;
        std::string log;
        const auto fail = [&](const std::string& why) {
            if (!why.empty()) log += "error: " + why + "\n";
            e.log += log; last_log = e.log; e.gpu_failed = true;
            return false;
        };

        for (const auto& t : m.textures) {
            if (!t.semantic.empty()) { g->images.emplace_back(); continue; }
            ImageDesc desc;
            desc.format = vk_format(t.format); desc.levels = t.levels; desc.target = t.render_target; desc.storage = t.storage_access;
            desc.type = t.type == rfx::texture_type::texture_1d ? VK_IMAGE_TYPE_1D : t.type == rfx::texture_type::texture_3d ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
            desc.extent = {t.width, t.height, t.depth};
            desc.source = fx::annotation_text(t, "source");
            auto& entry = shared[t.unique_name];
            auto image = entry.lock();
            if (!image || !(image->desc == desc)) {
                // After a resize or reload the old image lingers in `retired`; only a live one keeps its name.
                const bool taken = image && std::any_of(effects.begin(), effects.end(), [&](const auto& other) {
                    return other->gpu && std::find(other->gpu->images.begin(), other->gpu->images.end(), image) != other->gpu->images.end();
                });
                image = make_image(dev, desc, t.name, log);
                if (!image) return fail("");
                if (!desc.source.empty()) load_pixels(*image, log);
                if (!taken) entry = image; // a different texture of the same name stays private to its effect
            }
            g->images.push_back(std::move(image));
        }
        const auto texture_index = [&](const std::string& unique_name) {
            for (std::size_t i = 0; i < m.textures.size(); ++i) if (m.textures[i].unique_name == unique_name) return i;
            return m.textures.size();
        };
        for (const auto& s : m.samplers) {
            const auto t = texture_index(s.texture_name);
            if (t == m.textures.size()) return fail("sampler " + s.name + " has no texture");
            const auto format_of = g->images[t] ? g->images[t]->desc.format : m.textures[t].semantic == "DEPTH" ? VK_FORMAT_R32_SFLOAT : color[0]->desc.format;
            g->samplers.push_back(make_sampler(s, format_of));
            if (!g->samplers.back()) return fail("sampler creation failed");
        }

        std::uint32_t pass_count = 0, textures = 0, storages = 0;
        for (const auto& tech : m.techniques) {
            pass_count += static_cast<std::uint32_t>(tech.passes.size());
            for (const auto& p : tech.passes) {
                for (const auto& b : p.texture_bindings) textures = std::max(textures, b.entry_point_binding + 1);
                for (const auto& b : p.storage_bindings) storages = std::max(storages, b.entry_point_binding + 1);
            }
        }
        if (textures > std::min({limits.maxPerStageDescriptorSamplers, limits.maxPerStageDescriptorSampledImages, limits.maxDescriptorSetSamplers}) ||
            storages > limits.maxPerStageDescriptorStorageImages) return fail("a pass binds more textures than this GPU allows");
        if (!make_layouts(*g, m, textures, storages, std::max(pass_count, 1u))) return fail("descriptor layout creation failed");
        if (m.total_uniform_size) {
            if (!make_upload_buffer(dev, e.values.size(), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, g->uniforms) || !(g->uniform_set = allocate_set(*g, 0))) return fail("uniform buffer creation failed");
            const VkDescriptorBufferInfo info{g->uniforms.buffer, 0, VK_WHOLE_SIZE};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = g->uniform_set; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; w.pBufferInfo = &info;
            dev.d->vkUpdateDescriptorSets(dev.device, 1, &w, 0, nullptr);
        }

        for (const auto& tech : m.techniques) {
            auto& list = g->techniques.emplace_back();
            for (std::size_t index = 0; index < tech.passes.size(); ++index) {
                const auto& p = tech.passes[index];
                auto& out = list.emplace_back();
                out.label = kPassPrefix + tech.name + "/" + (p.name.empty() ? std::to_string(index) : p.name);
                out.compute = !p.cs_entry_point.empty();
                out.srgb = p.srgb_write_enable; out.clear = p.clear_render_targets;
                const auto use = [&](Image* image, GraphAccess access) {
                    for (auto& u : out.uses) {
                        if (u.image != image) continue;
                        if (u.access != access) u.access = GraphAccess::ComputeStorageReadWrite; // sampled and stored by one dispatch
                        return;
                    }
                    out.uses.push_back({image, access});
                };
                if (textures && !(out.textures = allocate_set(*g, 1))) return fail("descriptor allocation failed");
                if (storages && !(out.storages = allocate_set(*g, 2))) return fail("descriptor allocation failed");
                for (const auto& b : p.storage_bindings) {
                    const auto& s = m.storages[b.index];
                    const auto t = texture_index(s.texture_name);
                    auto* image = t < g->images.size() ? g->images[t].get() : nullptr;
                    if (!image) return fail("storage " + s.name + " has no texture");
                    use(image, GraphAccess::ComputeStorageReadWrite);
                    if (p.generate_mipmaps && image->desc.levels > 1 && s.level == 0 && std::find(out.mips.begin(), out.mips.end(), image) == out.mips.end()) out.mips.push_back(image);
                    const VkDescriptorImageInfo info{VK_NULL_HANDLE, image->level_views[s.level], VK_IMAGE_LAYOUT_GENERAL};
                    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                    w.dstSet = out.storages; w.dstBinding = b.entry_point_binding; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; w.pImageInfo = &info;
                    dev.d->vkUpdateDescriptorSets(dev.device, 1, &w, 0, nullptr);
                }
                for (const auto& b : p.texture_bindings) {
                    const auto& s = m.samplers[b.index];
                    const auto t = texture_index(s.texture_name);
                    auto* image = g->images[t].get();
                    VkDescriptorImageInfo info{g->samplers[b.index], VK_NULL_HANDLE, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                    if (image) {
                        use(image, out.compute ? GraphAccess::ComputeSampledRead : GraphAccess::FragmentSampledRead);
                        info.imageView = b.srgb && image->view_srgb ? image->view_srgb : image->view;
                        for (const auto& u : out.uses) if (u.image == image && u.access == GraphAccess::ComputeStorageReadWrite) info.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
                    } else if (m.textures[t].semantic == "COLOR") {
                        out.color.push_back({b.entry_point_binding, g->samplers[b.index], b.srgb});
                        continue; // which of the two back buffers holds it changes from frame to frame
                    } else {
                        out.reads_depth = g->reads_depth = true; // unknown semantics read it as well, better than an unbound slot
                        if (!depth && !make_depth(1, 1)) return fail("depth texture creation failed");
                        out.color.push_back({b.entry_point_binding | 0x80000000u, g->samplers[b.index], false});
                        continue;
                    }
                    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                    w.dstSet = out.textures; w.dstBinding = b.entry_point_binding; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &info;
                    dev.d->vkUpdateDescriptorSets(dev.device, 1, &w, 0, nullptr);
                }
                out.width = p.viewport_width; out.height = p.viewport_height; out.depth = p.viewport_dispatch_z; out.vertices = p.num_vertices;
                if (!out.compute) {
                    out.back_buffer = p.render_target_names[0].empty();
                    out.blends = std::find(std::begin(p.blend_enable), std::end(p.blend_enable), true) != std::end(p.blend_enable) ||
                                 std::any_of(std::begin(p.render_target_write_mask), std::end(p.render_target_write_mask), [](std::uint8_t mask) { return (mask & 0xF) != 0xF; });
                    for (int i = 0; i < 8 && !p.render_target_names[i].empty(); ++i) {
                        const auto t = texture_index(p.render_target_names[i]);
                        auto* image = t < g->images.size() ? g->images[t].get() : nullptr;
                        if (!image) return fail(out.label + ": missing render target");
                        out.targets.push_back(image);
                        if (p.generate_mipmaps && image->desc.levels > 1) out.mips.push_back(image);
                    }
                    if (out.back_buffer || !out.width) out.width = out.back_buffer ? width : out.targets[0]->desc.extent.width;
                    if (out.back_buffer || !out.height) out.height = out.back_buffer ? height : out.targets[0]->desc.extent.height;
                    out.stencil = p.stencil_enable && out.width == width && out.height == height;
                    if (out.stencil && !ensure_stencil()) return fail(out.label + ": no stencil format");
                    const auto ps = e.good.spirv.find(p.ps_entry_point);
                    const bool discards = ps == e.good.spirv.end() || fx::can_discard(ps->second);
                    // A pass that provably overwrites every pixel can draw into the spare buffer
                    // instead of paying for a copy of the one it samples.
                    out.swap = out.back_buffer && !out.blends && !out.stencil && !discards && p.num_vertices == 3 &&
                               p.topology == rfx::primitive_topology::triangle_list && p.vs_entry_point.ends_with("PostProcessVS");
                    // Partial coverage must keep what was there, so load the attachment.
                    out.blends = out.blends || discards || out.stencil || p.num_vertices != 3 || !p.vs_entry_point.ends_with("PostProcessVS") ||
                                 (!out.targets.empty() && (out.width < out.targets[0]->desc.extent.width || out.height < out.targets[0]->desc.extent.height));
                    for (auto* image : out.targets) use(image, out.blends ? GraphAccess::ColorAttachmentReadWrite : GraphAccess::ColorAttachmentWrite);
                }
                if (!make_pipeline(*g, e, p, out, log)) return fail("");
            }
        }
        if (!log.empty()) { e.log += log; last_log = e.log; }
        e.gpu = std::move(g);
        return true;
    }

    bool make_depth(std::uint32_t w, std::uint32_t h) {
        if (depth && depth->desc.extent.width == w && depth->desc.extent.height == h) return true;
        ImageDesc desc;
        desc.format = VK_FORMAT_R32_SFLOAT; desc.extent = {w, h, 1}; desc.storage = true;
        std::string error;
        auto image = make_image(dev, desc, "FxDepth", error);
        if (!image) { last_log = error; return false; }
        depth = std::move(image); // only reached after the frame fence
        return true;
    }
    bool make_depth_pipeline() {
        if (depth_pipeline) return true;
        const auto& d = *dev.d;
        const std::array<VkDescriptorSetLayoutBinding, 4> bindings{{
            {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
            {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}}};
        const std::array<VkDescriptorBindingFlags, 4> flags{VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT, VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT, VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT, 0};
        VkDescriptorSetLayoutBindingFlagsCreateInfo partial{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
        partial.bindingCount = 4; partial.pBindingFlags = flags.data();
        VkDescriptorSetLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        layout_info.pNext = &partial; layout_info.bindingCount = 4; layout_info.pBindings = bindings.data();
        if (d.vkCreateDescriptorSetLayout(dev.device, &layout_info, nullptr, &depth_set_layout) != VK_SUCCESS) return false;
        const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(DepthPush)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1; pl.pSetLayouts = &depth_set_layout; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &push;
        if (d.vkCreatePipelineLayout(dev.device, &pl, nullptr, &depth_layout) != VK_SUCCESS) return false;
        const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}};
        VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool.maxSets = 1; pool.poolSizeCount = 3; pool.pPoolSizes = sizes;
        if (d.vkCreateDescriptorPool(dev.device, &pool, nullptr, &depth_pool) != VK_SUCCESS) return false;
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocate.descriptorPool = depth_pool; allocate.descriptorSetCount = 1; allocate.pSetLayouts = &depth_set_layout;
        if (d.vkAllocateDescriptorSets(dev.device, &allocate, &depth_set) != VK_SUCCESS) return false;
        const auto module = shader({std::begin(fx_depth_compute), std::end(fx_depth_compute)});
        if (!module) return false;
        VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "fx_depth_main", nullptr};
        info.layout = depth_layout;
        const auto result = d.vkCreateComputePipelines(dev.device, dev.cache, 1, &info, nullptr, &depth_pipeline);
        d.vkDestroyShaderModule(dev.device, module, nullptr);
        return result == VK_SUCCESS;
    }

    // ---- frame -----------------------------------------------------------------------
    void update_uniforms(Effect& e, float frame_ms, double elapsed_ms, bool has_depth) {
        for (const auto& u : e.good.module.uniforms) {
            const auto source = source_of(u);
            if (source.empty()) continue;
            const auto number = [&](const char* name, std::uint32_t i, float fallback) { return fx::annotation_number(u, name, i, fallback); };
            if (source == "frametime") set_number(e, u, 0, static_cast<double>(frame_ms));
            else if (source == "framecount") set_number(e, u, 0, u.type.is_boolean() ? static_cast<double>(frame % 2 == 0) : static_cast<double>(frame));
            else if (source == "timer") set_number(e, u, 0, u.type.is_floating_point() ? elapsed_ms : std::fmod(elapsed_ms, 4294967296.0));
            else if (source == "random") {
                const auto lo = static_cast<std::int64_t>(number("min", 0, 0.0f)), hi = static_cast<std::int64_t>(number("max", 0, 32767.0f));
                set_number(e, u, 0, static_cast<double>(lo + static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(std::abs(hi - lo) + 1))));
            } else if (source == "date") {
                const std::time_t now = std::time(nullptr);
                std::tm t{};
#ifdef _WIN32
                (void)localtime_s(&t, &now);
#else
                (void)localtime_r(&now, &t);
#endif
                const int v[4] = {t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec};
                for (std::uint32_t i = 0; i < 4; ++i) set_number(e, u, i, v[i]);
            } else if (source == "pingpong") {
                const float lo = number("min", 0, 0.0f), hi = number("max", 0, 1.0f), a = number("step", 0, 0.0f), b = number("step", 1, 0.0f), smoothing = number("smoothing", 0, 0.0f);
                float step = b == 0.0f ? a : a + std::fmod(static_cast<float>(random() % 32768u), b - a + 1.0f);
                float value = static_cast<float>(get_number(e, u, 0)), direction = static_cast<float>(get_number(e, u, 1));
                const bool rising = direction >= 0.0f;
                step = std::max(step - std::max(0.0f, smoothing - (rising ? hi - value : value - lo)), 0.05f) * frame_ms * 1e-3f;
                value += rising ? step : -step;
                if (value >= hi) { value = hi; direction = -1.0f; } else if (value <= lo && !rising) { value = lo; direction = 1.0f; }
                set_number(e, u, 0, static_cast<double>(value)); set_number(e, u, 1, static_cast<double>(direction));
            } else if (source == "mousepoint") { set_number(e, u, 0, static_cast<double>(pointer.x)); set_number(e, u, 1, static_cast<double>(pointer.y)); }
            else if (source == "mousedelta") { set_number(e, u, 0, static_cast<double>(pointer.x - previous_pointer.x)); set_number(e, u, 1, static_cast<double>(pointer.y - previous_pointer.y)); }
            else if (source == "mousebutton") {
                const auto key = static_cast<std::uint32_t>(number("keycode", 0, 0.0f));
                const bool down = key < 32 && (pointer.buttons >> key & 1u), before = key < 32 && (previous_pointer.buttons >> key & 1u);
                const auto mode = fx::annotation_text(u, "mode");
                if (mode == "toggle" || number("toggle", 0, 0.0f) != 0.0f) { if (down && !before) set_number(e, u, 0, get_number(e, u, 0) == 0.0); }
                else set_number(e, u, 0, mode == "press" ? down && !before : down);
            } else if (source == "mousewheel") {
                const float lo = number("min", 0, 0.0f), hi = number("max", 0, 0.0f), step = number("step", 0, 1.0f);
                double value = get_number(e, u, 0) + static_cast<double>(pointer.wheel * (step == 0.0f ? 1.0f : step));
                if (lo < hi) value = std::clamp(value, static_cast<double>(lo), static_cast<double>(hi));
                set_number(e, u, 0, value); set_number(e, u, 1, static_cast<double>(pointer.wheel));
            } else if (source == "overlay_open" || source == "ui_open") set_number(e, u, 0, config.overlay_open);
            else if (source == "bufready_depth") set_number(e, u, 0, has_depth);
        }
    }

    GraphResourceId import(RenderGraph& graph, Image& image) {
        if (image.frame == frame && image.rg) return image.rg;
        GraphImageDesc desc{};
        desc.width = image.desc.extent.width; desc.height = image.desc.extent.height; desc.depth = image.desc.extent.depth; desc.mip_levels = image.desc.levels;
        desc.vk_format = image.desc.format; desc.vk_aspect = VK_IMAGE_ASPECT_COLOR_BIT; desc.bytes_per_pixel = 4;
        image.frame = frame;
        image.next_state = image.state; image.next_ready = image.ready;
        image.rg = graph.import_image(image.name.c_str(), desc, reinterpret_cast<std::uint64_t>(image.image), reinterpret_cast<std::uint64_t>(image.view), image.state, image.ready);
        return image.rg;
    }

    static Sage2Result run(const GraphPassExecContext& ctx, void* user) noexcept {
        auto& step = *static_cast<Step*>(user);
        return step.self->execute(ctx.cmd, step);
    }
    // Adds a pass that runs after the previous effect pass; `uses` decides the barriers.
    Sage2Result add(RenderGraph& graph, const std::string& label, Step step, GraphPassKind kind, std::initializer_list<PassGpu::Use> uses,
                    std::span<const PassGpu::Use> more, GraphPassId& previous_pass) {
        step.self = this;
        auto& stored = steps.emplace_back(std::move(step));
        const auto pass = graph.add_pass(label.c_str(), kind, GraphQueueKind::Graphics, &State::run, &stored);
        if (pass == kInvalidGraphPass) return SAGE2_ERROR_CAPACITY;
        const auto apply = [&](const PassGpu::Use& u) -> Sage2Result {
            const auto id = import(graph, *u.image);
            if (const auto r = graph.use(pass, id, u.access); r != SAGE2_OK) return r;
            u.image->next_state = u.access;
            u.image->next_ready = true;
            return SAGE2_OK;
        };
        for (const auto& u : uses) if (const auto r = apply(u); r != SAGE2_OK) return r;
        for (const auto& u : more) if (const auto r = apply(u); r != SAGE2_OK) return r;
        if (previous_pass) if (const auto r = graph.add_dependency(pass, previous_pass); r != SAGE2_OK) return r;
        previous_pass = pass;
        timed.push_back(stored.slot);
        return SAGE2_OK;
    }

    void image_barrier(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, std::uint32_t level, std::uint32_t levels, VkImageLayout from, VkImageLayout to,
                       VkPipelineStageFlags2 src, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst, VkAccessFlags2 dst_access) const noexcept {
        VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        b.srcStageMask = src; b.srcAccessMask = src_access; b.dstStageMask = dst; b.dstAccessMask = dst_access; b.oldLayout = from; b.newLayout = to;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.image = image; b.subresourceRange = {aspect, level, levels, 0, 1};
        VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        info.imageMemoryBarrierCount = 1; info.pImageMemoryBarriers = &b;
        dev.d->vkCmdPipelineBarrier2(cmd, &info);
    }
    // The graph synchronises transfer passes on the copy stage. Clears and blits run in other
    // stages, so chain into and out of it; `images` are in TRANSFER_DST at both ends.
    static constexpr VkPipelineStageFlags2 kBlitStages = VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_BLIT_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT;
    void chain_copy(VkCommandBuffer cmd, bool enter) const noexcept {
        VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        b.srcStageMask = enter ? VkPipelineStageFlags2{VK_PIPELINE_STAGE_2_COPY_BIT} : kBlitStages; b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.dstStageMask = enter ? kBlitStages : VkPipelineStageFlags2{VK_PIPELINE_STAGE_2_COPY_BIT}; b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_TRANSFER_READ_BIT;
        VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        info.memoryBarrierCount = 1; info.pMemoryBarriers = &b;
        dev.d->vkCmdPipelineBarrier2(cmd, &info);
    }
    void build_mips(VkCommandBuffer cmd, const Image& image) const noexcept {
        const bool linear = (features(dev, image.desc.format) & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
        const auto size = [&](std::uint32_t level) {
            const auto& e = image.desc.extent;
            return VkOffset3D{static_cast<std::int32_t>(std::max(e.width >> level, 1u)), static_cast<std::int32_t>(std::max(e.height >> level, 1u)), static_cast<std::int32_t>(std::max(e.depth >> level, 1u))};
        };
        for (std::uint32_t level = 1; level < image.desc.levels; ++level) {
            image_barrier(cmd, image.image, VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          kBlitStages, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            VkImageBlit blit{};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1}; blit.srcOffsets[1] = size(level - 1);
            blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1}; blit.dstOffsets[1] = size(level);
            dev.d->vkCmdBlitImage(cmd, image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
        }
        if (image.desc.levels > 1)
            image_barrier(cmd, image.image, VK_IMAGE_ASPECT_COLOR_BIT, 0, image.desc.levels - 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    }

    Sage2Result execute(VkCommandBuffer cmd, Step& step) noexcept {
        const auto& d = *dev.d;
        switch (step.kind) {
        case StepKind::Initialize:
            chain_copy(cmd, true);
            for (auto* image : step.images) {
                const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, image->desc.levels, 0, 1};
                if (!image->upload.buffer) {
                    const VkClearColorValue zero{};
                    d.vkCmdClearColorImage(cmd, image->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &all);
                    continue;
                }
                VkBufferImageCopy copy{};
                copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; copy.imageExtent = image->desc.extent;
                d.vkCmdCopyBufferToImage(cmd, image->upload.buffer, image->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
                build_mips(cmd, *image);
            }
            chain_copy(cmd, false);
            return SAGE2_OK;
        case StepKind::Depth: {
            const auto& f = step.frame;
            const DepthPush push{static_cast<std::uint32_t>(f.depth), config.depth_far_plane, {f.tan_half_width, f.tan_half_height}, f.near_z, f.far_z, depth->desc.extent.width, depth->desc.extent.height};
            d.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, depth_pipeline);
            d.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, depth_layout, 0, 1, &depth_set, 0, nullptr);
            d.vkCmdPushConstants(cmd, depth_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
            d.vkCmdDispatch(cmd, (push.width + 7u) / 8u, (push.height + 7u) / 8u, 1);
            return SAGE2_OK;
        }
        case StepKind::Copy: {
            VkImageCopy copy{};
            copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; copy.extent = step.source->desc.extent;
            d.vkCmdCopyImage(cmd, step.source->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, step.destination->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            return SAGE2_OK;
        }
        case StepKind::Mips:
            chain_copy(cmd, true);
            build_mips(cmd, *step.destination);
            chain_copy(cmd, false);
            return SAGE2_OK;
        case StepKind::Shader: break;
        }

        const auto& pass = *step.pass;
        const auto point = pass.compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS;
        const auto bind = [&] {
            d.vkCmdBindPipeline(cmd, point, pass.pipeline);
            const VkDescriptorSet sets[3] = {step.effect->uniform_set, pass.textures, pass.storages};
            for (std::uint32_t i = 0; i < 3; ++i)
                if (sets[i]) d.vkCmdBindDescriptorSets(cmd, point, step.effect->layout, i, 1, &sets[i], 0, nullptr);
        };
        if (pass.compute) {
            bind();
            d.vkCmdDispatch(cmd, pass.width, pass.height, pass.depth);
            return SAGE2_OK;
        }
        // The graph makes sampled images visible to the fragment stage; extend that to vertex fetches.
        VkMemoryBarrier2 vertex{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        vertex.srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT; vertex.srcAccessMask = 0;
        vertex.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT; vertex.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.memoryBarrierCount = 1; dependency.pMemoryBarriers = &vertex;
        d.vkCmdPipelineBarrier2(cmd, &dependency);

        std::array<VkRenderingAttachmentInfo, 8> attachments{};
        const auto count = pass.back_buffer ? 1u : static_cast<std::uint32_t>(pass.targets.size());
        VkExtent2D extent{width, height};
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto& image = pass.back_buffer ? *step.destination : *pass.targets[i];
            auto& a = attachments[i];
            a = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            a.imageView = pass.srgb && image.target_srgb ? image.target_srgb : image.target;
            a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            a.loadOp = pass.clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : pass.blends ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            extent = {std::min(extent.width, image.desc.extent.width), std::min(extent.height, image.desc.extent.height)};
            if (i == 0) extent = {image.desc.extent.width, image.desc.extent.height};
        }
        VkRenderingAttachmentInfo stencil_info{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = extent; rendering.layerCount = 1; rendering.colorAttachmentCount = count; rendering.pColorAttachments = attachments.data();
        if (pass.stencil) {
            constexpr auto tests = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
            constexpr auto access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            image_barrier(cmd, stencil, stencil_aspect(), 0, 1, step.clear_stencil ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                          VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, tests, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, tests, access);
            stencil_info.imageView = stencil_view; stencil_info.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            stencil_info.loadOp = step.clear_stencil ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD; stencil_info.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            rendering.pStencilAttachment = &stencil_info;
        }
        d.vkCmdBeginRendering(cmd, &rendering);
        // ReShade shaders use the Direct3D clip space, so flip like upstream does.
        const VkViewport viewport{0.0f, static_cast<float>(pass.height), static_cast<float>(pass.width), -static_cast<float>(pass.height), 0.0f, 1.0f};
        const VkRect2D scissor{{0, 0}, {std::min(pass.width, extent.width), std::min(pass.height, extent.height)}};
        d.vkCmdSetViewport(cmd, 0, 1, &viewport);
        d.vkCmdSetScissor(cmd, 0, 1, &scissor);
        bind();
        d.vkCmdDraw(cmd, pass.vertices, 1, 0, 0);
        d.vkCmdEndRendering(cmd);
        return SAGE2_OK;
    }

    void bind_inputs(const PassGpu& pass, const Image& back) const noexcept {
        for (const auto& slot : pass.color) {
            const bool is_depth = (slot.binding & 0x80000000u) != 0;
            const VkDescriptorImageInfo info{slot.sampler, is_depth ? depth->view : slot.srgb ? back.view_srgb : back.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = pass.textures; w.dstBinding = slot.binding & 0x7fffffffu; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &info;
            dev.d->vkUpdateDescriptorSets(dev.device, 1, &w, 0, nullptr);
        }
    }

    Sage2Result record(RenderGraph& graph, const FxFrame& f) {
        GraphPassId previous_pass{};
        const bool depth_wanted = std::any_of(active.begin(), active.end(), [&](const Slot& s) {
            const auto& list = find(s.effect)->gpu->techniques[s.technique];
            return std::any_of(list.begin(), list.end(), [](const PassGpu& p) { return p.reads_depth; });
        });
        const auto now = Clock::now();
        const auto frame_ms = std::chrono::duration<float, std::milli>(now - previous).count();
        previous = now;
        const auto elapsed = std::chrono::duration<double, std::milli>(now - start).count();
        std::vector<Effect*> updated;
        for (const auto& s : active) {
            auto* e = find(s.effect);
            if (std::find(updated.begin(), updated.end(), e) != updated.end()) continue;
            updated.push_back(e);
            update_uniforms(*e, frame_ms, elapsed, f.depth != FxFrame::Depth::None);
            if (!e->gpu->uniforms.mapped) continue;
            std::memcpy(e->gpu->uniforms.mapped, e->values.data(), e->values.size());
            if (vmaFlushAllocation(dev.allocator, e->gpu->uniforms.memory, 0, VK_WHOLE_SIZE) != VK_SUCCESS) return SAGE2_GRAPHICS_ERROR;
        }
        previous_pointer = pointer; pointer.wheel = 0.0f;

        if (depth_wanted) {
            if (!make_depth(std::max(f.render_width, 1u), std::max(f.render_height, 1u)) || !make_depth_pipeline()) return SAGE2_GRAPHICS_ERROR;
            std::array<VkWriteDescriptorSet, 3> w{};
            std::uint32_t count = 0;
            const VkDescriptorImageInfo out{VK_NULL_HANDLE, depth->level_views[0], VK_IMAGE_LAYOUT_GENERAL};
            const VkDescriptorImageInfo in{VK_NULL_HANDLE, f.depth_view, f.depth == FxFrame::Depth::ReverseZ ? VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const VkDescriptorBufferInfo software{f.software_depth, 0, VK_WHOLE_SIZE};
            const auto write = [&](std::uint32_t binding, VkDescriptorType type) -> VkWriteDescriptorSet& {
                auto& x = w[count++];
                x = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                x.dstSet = depth_set; x.dstBinding = binding; x.descriptorCount = 1; x.descriptorType = type;
                return x;
            };
            write(3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE).pImageInfo = &out;
            if (f.depth != FxFrame::Depth::None) write(f.depth == FxFrame::Depth::ReverseZ ? 1u : 0u, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE).pImageInfo = &in;
            if (f.depth == FxFrame::Depth::ReverseZ) write(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER).pBufferInfo = &software;
            dev.d->vkUpdateDescriptorSets(dev.device, count, w.data(), 0, nullptr);
            Step step; step.kind = StepKind::Depth; step.frame = f;
            if (const auto r = add(graph, std::string{kPassPrefix} + "Depth", std::move(step), GraphPassKind::Compute, {{depth.get(), GraphAccess::ComputeStorageWrite}}, {}, previous_pass); r != SAGE2_OK) return r;
            if (f.depth != FxFrame::Depth::None)
                if (const auto r = graph.use(previous_pass, f.rg_depth, f.depth == FxFrame::Depth::ReverseZ ? GraphAccess::DepthSampledComputeRead : GraphAccess::ComputeSampledRead); r != SAGE2_OK) return r;
            if (f.depth == FxFrame::Depth::ReverseZ)
                if (const auto r = graph.use(previous_pass, f.rg_software_depth, GraphAccess::BufferStorageRead); r != SAGE2_OK) return r;
        }

        // Textures start out black, or with the contents of their file.
        Step fresh; fresh.kind = StepKind::Initialize;
        std::vector<PassGpu::Use> fresh_uses;
        for (const auto& s : active)
            for (const auto& p : find(s.effect)->gpu->techniques[s.technique])
                for (const auto& u : p.uses)
                    if (!u.image->ready && std::find(fresh.images.begin(), fresh.images.end(), u.image) == fresh.images.end()) {
                        fresh.images.push_back(u.image);
                        fresh_uses.push_back({u.image, GraphAccess::ImageTransferDst});
                    }
        if (!fresh.images.empty())
            if (const auto r = add(graph, std::string{kPassPrefix} + "Initialize", std::move(fresh), GraphPassKind::Transfer, {}, fresh_uses, previous_pass); r != SAGE2_OK) return r;

        current = 0;
        bool spare_matches = false; // the spare buffer holds a copy of the current one
        for (std::uint32_t slot = 0; slot < active.size(); ++slot) {
            auto& g = *find(active[slot].effect)->gpu;
            bool stencil_used = false;
            for (auto& p : g.techniques[active[slot].technique]) {
                ++passes;
                const auto read = p.compute ? GraphAccess::ComputeSampledRead : GraphAccess::FragmentSampledRead;
                const bool samples_back = std::any_of(p.color.begin(), p.color.end(), [](const auto& c) { return !(c.binding & 0x80000000u); });
                Image *front = color[current].get(), *spare = color[1 - current].get();
                Step step; step.kind = StepKind::Shader; step.effect = &g; step.pass = &p; step.slot = slot;
                std::vector<PassGpu::Use> uses = p.uses;
                if (p.reads_depth) uses.push_back({depth.get(), read});
                if (p.back_buffer && samples_back && p.swap) {
                    uses.push_back({front, read});
                    uses.push_back({spare, GraphAccess::ColorAttachmentWrite});
                    step.destination = spare;
                    bind_inputs(p, *front);
                    current = 1 - current;
                } else {
                    if (p.back_buffer && samples_back) { // ReShade semantics: sample a snapshot, draw over the original
                        if (!spare_matches) {
                            Step copy; copy.kind = StepKind::Copy; copy.source = front; copy.destination = spare; copy.slot = slot;
                            if (const auto r = add(graph, std::string{kPassPrefix} + "CopyBackBuffer", std::move(copy), GraphPassKind::Transfer,
                                                   {{front, GraphAccess::ImageTransferSrc}, {spare, GraphAccess::ImageTransferDst}}, {}, previous_pass); r != SAGE2_OK) return r;
                            ++copies;
                        }
                        uses.push_back({spare, read});
                        bind_inputs(p, *spare);
                    } else {
                        if (samples_back) uses.push_back({front, read});
                        bind_inputs(p, *front);
                    }
                    if (p.back_buffer) {
                        uses.push_back({front, p.blends ? GraphAccess::ColorAttachmentReadWrite : GraphAccess::ColorAttachmentWrite});
                        step.destination = front;
                    }
                }
                if (p.back_buffer) spare_matches = false;
                if (p.stencil && !stencil_used) step.clear_stencil = stencil_used = true;
                if (const auto r = add(graph, p.label, std::move(step), p.compute ? GraphPassKind::Compute : GraphPassKind::Raster, {}, uses, previous_pass); r != SAGE2_OK) return r;
                for (auto* image : p.mips) {
                    Step mips; mips.kind = StepKind::Mips; mips.destination = image; mips.slot = slot;
                    if (const auto r = add(graph, p.label + " mips", std::move(mips), GraphPassKind::Transfer, {{image, GraphAccess::ImageTransferDst}}, {}, previous_pass); r != SAGE2_OK) return r;
                }
            }
        }
        return SAGE2_OK;
    }

    void destroy_gpu() noexcept {
        if (!dev.device) return;
        for (auto& e : effects) { e->gpu.reset(); e->gpu_failed = false; }
        retired.clear(); steps.clear(); active.clear();
        drop_size_dependent();
        depth.reset();
        const auto& d = *dev.d;
        if (depth_pipeline) d.vkDestroyPipeline(dev.device, depth_pipeline, nullptr);
        if (depth_layout) d.vkDestroyPipelineLayout(dev.device, depth_layout, nullptr);
        if (depth_pool) d.vkDestroyDescriptorPool(dev.device, depth_pool, nullptr);
        if (depth_set_layout) d.vkDestroyDescriptorSetLayout(dev.device, depth_set_layout, nullptr);
        depth_pipeline = {}; depth_layout = {}; depth_pool = {}; depth_set = {}; depth_set_layout = {};
        dev = {};
    }
};

ReshadeFx::ReshadeFx() : state_{std::make_unique<State>()} {}
ReshadeFx::~ReshadeFx() { destroy_gpu(); }
void ReshadeFx::destroy_gpu() noexcept { state_->destroy_gpu(); }

bool ReshadeFx::prepare(const FxDevice& device, std::uint32_t width, std::uint32_t height, VkFormat swapchain_format) {
    auto& s = *state_;
    if (s.effects.empty() && s.retired.empty() && !s.color[0]) return false;
    if (!s.dev.device) {
        s.dev = device;
        VkPhysicalDeviceProperties p{};
        VkPhysicalDeviceFeatures f{};
        device.i->vkGetPhysicalDeviceProperties(device.physical, &p);
        device.i->vkGetPhysicalDeviceFeatures(device.physical, &f);
        constexpr VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
                                                VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
        s.deep_supported = (features(device, kDeepColor) & needed) == needed;
        s.limits = p.limits; s.full_blend = f.independentBlend; s.anisotropy = f.samplerAnisotropy;
#ifdef __APPLE__
        s.portability = true; // MoltenVK has no sampler LOD bias
#endif
    }
    ++s.frame;
    s.steps.clear(); s.active.clear(); s.timed.clear();
    s.passes = s.copies = 0;
    s.poll_files();
    if (width != s.width || height != s.height || swapchain_format != s.format) {
        s.drop_size_dependent();
        for (auto& e : s.effects) s.retire(*e); // pipelines carry the back buffer format, textures its size
        s.width = width; s.height = height; s.format = swapchain_format;
    }
    if (s.config.enabled) {
        for (const auto& slot : s.order) {
            const auto* e = s.find(slot.effect);
            if (e && slot.technique < e->enabled.size() && e->enabled[slot.technique]) s.active.push_back(slot);
        }
    }
    // One buffer serves the whole chain, so a single effect that needs sRGB views brings it back to 8 bits.
    const auto compiled_for = [&](const Effect& e, bool deep) { return e.width == width && e.height == height && e.deep == deep; };
    bool deep = s.deep_supported && !s.active.empty();
    for (const auto& slot : s.active) deep = deep && !s.find(slot.effect)->needs_8bit;
    if (deep) {
        for (auto& e : s.effects) {
            const bool wanted = std::any_of(s.active.begin(), s.active.end(), [&](const auto& slot) { return slot.effect == e->id; });
            if (wanted && !compiled_for(*e, true)) (void)s.compile(*e, true);
            if (wanted && e->needs_8bit) { deep = false; break; }
        }
        // Compiling can remove techniques; the slots left over are checked below.
    }
    if (!s.active.empty() && deep != s.deep) {
        s.deep = deep;
        s.color[0].reset(); s.color[1].reset();
        for (auto& e : s.effects) s.retire(*e); // pipelines carry the format
    }
    if (!s.active.empty() && !s.color[0]) {
        ImageDesc desc;
        desc.format = s.deep ? kDeepColor : swapchain_format == VK_FORMAT_R8G8B8A8_SRGB || swapchain_format == VK_FORMAT_R8G8B8A8_UNORM ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_B8G8R8A8_UNORM;
        desc.extent = {width, height, 1}; desc.target = true;
        std::string error;
        s.color[0] = make_image(s.dev, desc, "FxColor0", error);
        s.color[1] = make_image(s.dev, desc, "FxColor1", error);
        if (!s.color[0] || !s.color[1]) { s.last_log = error; s.color[0].reset(); s.color[1].reset(); s.active.clear(); }
    }
    if (!s.active.empty()) {
        for (auto& e : s.effects) {
            const bool wanted = std::any_of(s.active.begin(), s.active.end(), [&](const auto& slot) { return slot.effect == e->id; });
            if (wanted && !compiled_for(*e, s.deep)) (void)s.compile(*e, s.deep);
        }
        std::erase_if(s.active, [&](const auto& slot) {
            auto* e = s.find(slot.effect);
            // Recompiling can renumber or remove techniques after an edit on disk; those start next frame.
            return e->gpu_failed || slot.technique >= e->good.module.techniques.size() || !compiled_for(*e, s.deep) || (!e->gpu && !s.build(*e));
        });
    }
    std::size_t passes = 2; // Depth and Initialize
    std::vector<const Image*> images;
    std::erase_if(s.active, [&](const auto& slot) {
        auto after = passes;
        auto with = images;
        for (const auto& p : s.find(slot.effect)->gpu->techniques[slot.technique]) {
            after += 1 + (p.back_buffer && !p.swap) + p.mips.size();
            for (const auto& u : p.uses) if (std::find(with.begin(), with.end(), u.image) == with.end()) with.push_back(u.image);
        }
        if (after > kMaxFramePasses || with.size() > kMaxFrameImages) {
            s.last_log = "error: too many passes or textures enabled at once, skipping technique " + s.find(slot.effect)->good.module.techniques[slot.technique].name + "\n";
            return true;
        }
        passes = after;
        images = std::move(with);
        return false;
    });
    if (s.active.empty()) { s.drop_size_dependent(); s.depth.reset(); } // nothing enabled, no shared buffers either
    s.retired.clear(); // the fence has passed, and rebuilt effects have picked up the textures they share
    for (auto& e : s.effects)
        if (e->gpu) for (auto& image : e->gpu->images) if (image && image->ready && image->upload.buffer) free_buffer(s.dev, image->upload);
    std::erase_if(s.shared, [](const auto& item) { return item.second.expired(); });
    return !s.active.empty();
}

GraphResourceId ReshadeFx::target(RenderGraph& graph) {
    auto& s = *state_;
    for (auto& image : s.color) image->ready = false; // contents never survive a frame
    const auto id = s.import(graph, *s.color[0]);
    s.color[0]->next_state = GraphAccess::ColorAttachmentWrite;
    return id;
}
VkImageView ReshadeFx::target_view() const noexcept {
    const auto& s = *state_;
    return srgb_of(s.color[0]->desc.format) == s.format ? s.color[0]->target_srgb : s.color[0]->target;
}
Sage2Result ReshadeFx::record(RenderGraph& graph, const FxFrame& frame) {
    auto& s = *state_;
    const auto result = s.record(graph, frame);
    if (result != SAGE2_OK) s.last_log = "error: recording effects failed: " + graph.last_error() + "\n";
    s.color[s.current]->next_state = GraphAccess::FragmentSampledRead; // the composite pass
    return result;
}
GraphResourceId ReshadeFx::output() const noexcept { return state_->color[state_->current]->rg; }
VkImageView ReshadeFx::output_view() const noexcept {
    const auto& image = *state_->color[state_->current];
    return image.view_srgb ? image.view_srgb : image.view;
}
bool ReshadeFx::deep_color() const noexcept { return state_->deep; }

void ReshadeFx::submitted() noexcept {
    auto& s = *state_;
    const auto commit = [&](const ImagePtr& image) {
        if (image && image->frame == s.frame) { image->state = image->next_state; image->ready = image->next_ready; }
    };
    for (auto& image : s.color) commit(image);
    commit(s.depth);
    for (auto& e : s.effects) if (e->gpu) for (auto& image : e->gpu->images) commit(image);
    s.timed_slots.clear();
    for (const auto index : s.timed) s.timed_slots.push_back(index < s.active.size() ? s.active[index] : State::Slot{});
}

void ReshadeFx::measured(std::span<const Sage2GpuPassTiming> timings) noexcept {
    auto& s = *state_;
    if (s.effects.empty()) return;
    for (auto& e : s.effects) std::fill(e->gpu_ms.begin(), e->gpu_ms.end(), 0.0f);
    s.gpu_ms = 0.0f;
    std::size_t index = 0;
    for (const auto& t : timings) {
        if (std::strncmp(t.name, kPassPrefix, std::strlen(kPassPrefix)) != 0) continue;
        s.gpu_ms += t.gpu_ms;
        if (index < s.timed_slots.size()) {
            auto* e = s.find(s.timed_slots[index].effect);
            if (e && s.timed_slots[index].technique < e->gpu_ms.size()) e->gpu_ms[s.timed_slots[index].technique] += t.gpu_ms;
        }
        ++index;
    }
}

// ---- API -------------------------------------------------------------------------------

Sage2FxSettings ReshadeFx::settings() const noexcept { return state_->config; }
Result<void> ReshadeFx::set_settings(const Sage2FxSettings& v) {
    auto& s = *state_;
    if (v.enabled > 1u || v.auto_reload > 1u || v.overlay_open > 1u || !(v.depth_far_plane >= 1.0f && v.depth_far_plane <= 100000.0f)) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    const bool far_changed = v.depth_far_plane != s.config.depth_far_plane;
    s.config = v;
    return far_changed ? reload(SAGE2_FX_INVALID_EFFECT) : Result<void>{};
}
Result<void> ReshadeFx::add_search_path(const fs::path& directory) {
    auto& s = *state_;
    std::error_code ec;
    auto real = fs::canonical(directory, ec);
    if (ec || !fs::is_directory(real, ec)) { s.last_log = "error: no such directory '" + directory.string() + "'\n"; return std::unexpected(SAGE2_ERROR_NOT_FOUND); }
    if (std::find(s.search.begin(), s.search.end(), real) != s.search.end()) return {};
    if (s.search.size() >= 32) return std::unexpected(SAGE2_ERROR_CAPACITY);
    s.search.push_back(std::move(real));
    return {};
}
Result<void> ReshadeFx::set_definition(std::string_view name, std::string_view value) {
    auto& s = *state_;
    const auto word = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };
    if (name.empty() || name.size() > 128 || value.size() > 1024 || (name[0] >= '0' && name[0] <= '9') || !std::all_of(name.begin(), name.end(), word) ||
        value.find_first_of("\r\n") != std::string_view::npos) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    const auto it = std::find_if(s.definitions.begin(), s.definitions.end(), [&](const auto& d) { return d.first == name; });
    if (it != s.definitions.end() && it->second == value) return {};
    if (value.empty()) { if (it == s.definitions.end()) return {}; s.definitions.erase(it); }
    else if (it != s.definitions.end()) it->second = value;
    else if (s.definitions.size() >= 256) return std::unexpected(SAGE2_ERROR_CAPACITY);
    else s.definitions.emplace_back(name, value);
    return reload(SAGE2_FX_INVALID_EFFECT);
}
Result<void> ReshadeFx::load(const fs::path& file, Sage2FxEffect& id) {
    auto& s = *state_;
    id = SAGE2_FX_INVALID_EFFECT;
    std::error_code ec;
    const auto real = fs::canonical(file, ec);
    if (ec) { s.last_log = "error: cannot open effect file '" + file.string() + "'\n"; return std::unexpected(SAGE2_ERROR_NOT_FOUND); }
    for (const auto& e : s.effects) if (e->file == real) { id = e->id; return std::unexpected(SAGE2_ERROR_ALREADY_EXISTS); }
    if (s.effects.size() >= 256) return std::unexpected(SAGE2_ERROR_CAPACITY);
    auto e = std::make_unique<Effect>();
    e->id = s.next_id++; e->file = real; e->name = real.filename().string();
    if (!s.compile(*e)) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    id = e->id;
    s.effects.push_back(std::move(e));
    return {};
}
Result<void> ReshadeFx::unload(Sage2FxEffect id) {
    auto& s = *state_;
    auto* e = s.find(id);
    if (!e) return std::unexpected(SAGE2_ERROR_HANDLE);
    s.retire(*e);
    std::erase_if(s.order, [&](const auto& slot) { return slot.effect == id; });
    std::erase_if(s.effects, [&](const auto& item) { return item->id == id; });
    return {};
}
Result<void> ReshadeFx::reload(Sage2FxEffect id) {
    auto& s = *state_;
    if (id && !s.find(id)) return std::unexpected(SAGE2_ERROR_HANDLE);
    bool ok = true;
    std::string log;
    for (auto& e : s.effects) {
        if (id && e->id != id) continue;
        ++s.reloads;
        ok = s.compile(*e) && ok;
        log += e->log;
    }
    s.last_log = std::move(log);
    return ok ? Result<void>{} : std::unexpected(SAGE2_ERROR_ARGUMENT);
}
void ReshadeFx::effects(std::vector<Sage2FxEffectInfo>& out) const {
    for (const auto& e : state_->effects) {
        const auto& m = e->good.module;
        auto& i = out.emplace_back();
        i = {e->id, e->compiled, e->good.ok && !e->gpu_failed, static_cast<std::uint32_t>(m.techniques.size()), static_cast<std::uint32_t>(m.uniforms.size()),
             static_cast<std::uint32_t>(m.textures.size()), e->good.milliseconds, {}};
        copy_text(i.name, e->name);
    }
}
void ReshadeFx::techniques(std::vector<Sage2FxTechniqueInfo>& out) const {
    for (const auto& slot : state_->order) {
        const auto& e = *state_->find(slot.effect);
        const auto& t = e.good.module.techniques[slot.technique];
        auto& i = out.emplace_back();
        i = {e.id, e.enabled[slot.technique], static_cast<std::uint32_t>(t.passes.size()), technique_flag(t, "hidden"), e.gpu_ms[slot.technique], {}, {}, {}};
        copy_text(i.name, t.name);
        const auto label = fx::annotation_text(t, "ui_label");
        copy_text(i.label, label.empty() ? t.name : label);
        copy_text(i.tooltip, fx::annotation_text(t, "ui_tooltip"));
    }
}
Result<void> ReshadeFx::technique_enable(Sage2FxEffect id, std::string_view technique, bool enabled) {
    auto* e = state_->find(id);
    if (!e) return std::unexpected(SAGE2_ERROR_HANDLE);
    const auto index = state_->find_technique(*e, technique);
    if (index == UINT32_MAX) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    e->enabled[index] = enabled;
    if (!enabled) e->gpu_ms[index] = 0.0f;
    return {};
}
Result<void> ReshadeFx::technique_move(Sage2FxEffect id, std::string_view technique, std::uint32_t position) {
    auto& s = *state_;
    auto* e = s.find(id);
    if (!e) return std::unexpected(SAGE2_ERROR_HANDLE);
    const auto index = s.find_technique(*e, technique);
    if (index == UINT32_MAX) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    std::erase_if(s.order, [&](const auto& slot) { return slot.effect == id && slot.technique == index; });
    s.order.insert(s.order.begin() + std::min<std::ptrdiff_t>(position, static_cast<std::ptrdiff_t>(s.order.size())), State::Slot{id, index});
    return {};
}
Result<void> ReshadeFx::uniforms(Sage2FxEffect id, std::vector<Sage2FxUniformInfo>& out) const {
    const auto* e = state_->find(id);
    if (!e) return std::unexpected(SAGE2_ERROR_HANDLE);
    for (const auto& u : e->good.module.uniforms) {
        auto& i = out.emplace_back();
        i = {};
        i.type = u.type.is_floating_point() ? SAGE2_FX_TYPE_FLOAT : u.type.is_boolean() ? SAGE2_FX_TYPE_BOOL : u.type.is_signed() ? SAGE2_FX_TYPE_INT : SAGE2_FX_TYPE_UINT;
        i.rows = u.type.rows; i.cols = u.type.cols; i.array_length = u.type.is_array() ? u.type.array_length : 0u; i.components = component_count(u);
        i.engine_driven = !source_of(u).empty();
        i.min_value = fx::annotation_number(u, "ui_min"); i.max_value = fx::annotation_number(u, "ui_max"); i.step_value = fx::annotation_number(u, "ui_step");
        for (std::uint32_t c = 0; c < std::min(i.components, 16u); ++c) i.default_value.as_uint[c] = initial_bits(u, c);
        copy_text(i.name, u.name);
        const auto label = fx::annotation_text(u, "ui_label");
        copy_text(i.label, label.empty() ? u.name : label);
        copy_text(i.type_hint, fx::annotation_text(u, "ui_type"));
        copy_text(i.category, fx::annotation_text(u, "ui_category"));
        copy_text(i.tooltip, fx::annotation_text(u, "ui_tooltip"));
        auto items = fx::annotation_text(u, "ui_items");
        while (!items.empty() && items.back() == '\0') items.pop_back();
        std::replace(items.begin(), items.end(), '\0', '\n');
        copy_text(i.items, items);
    }
    return {};
}
Result<std::uint32_t> ReshadeFx::uniform_find(Sage2FxEffect id, std::string_view name) const {
    const auto* e = state_->find(id);
    if (!e) return std::unexpected(SAGE2_ERROR_HANDLE);
    const auto& list = e->good.module.uniforms;
    for (std::uint32_t i = 0; i < list.size(); ++i) if (list[i].name == name) return i;
    return std::unexpected(SAGE2_ERROR_NOT_FOUND);
}
Result<void> ReshadeFx::uniform_get(Sage2FxEffect id, std::uint32_t index, std::uint32_t first, std::uint32_t count, Sage2FxValue& out) const {
    const auto* e = state_->find(id);
    if (!e) return std::unexpected(SAGE2_ERROR_HANDLE);
    if (index >= e->good.module.uniforms.size()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    const auto& u = e->good.module.uniforms[index];
    if (!count || count > 16 || first >= component_count(u) || count > component_count(u) - first) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    out = {};
    for (std::uint32_t c = 0; c < count; ++c) std::memcpy(&out.as_uint[c], e->values.data() + component_offset(u, first + c), 4);
    return {};
}
Result<void> ReshadeFx::uniform_set(Sage2FxEffect id, std::uint32_t index, std::uint32_t first, std::uint32_t count, const Sage2FxValue& value) {
    auto* e = state_->find(id);
    if (!e) return std::unexpected(SAGE2_ERROR_HANDLE);
    if (index >= e->good.module.uniforms.size()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    const auto& u = e->good.module.uniforms[index];
    if (!count || count > 16 || first >= component_count(u) || count > component_count(u) - first) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    if (u.type.is_floating_point())
        for (std::uint32_t c = 0; c < count; ++c) if (!std::isfinite(value.as_float[c])) return std::unexpected(SAGE2_ERROR_ARGUMENT);
    for (std::uint32_t c = 0; c < count; ++c) {
        const auto bits = u.type.is_boolean() ? std::uint32_t{value.as_uint[c] != 0u} : value.as_uint[c];
        std::memcpy(e->values.data() + component_offset(u, first + c), &bits, 4);
    }
    return {};
}
Result<void> ReshadeFx::uniform_reset(Sage2FxEffect id, std::uint32_t index) {
    auto* e = state_->find(id);
    if (!e) return std::unexpected(SAGE2_ERROR_HANDLE);
    if (index >= e->good.module.uniforms.size()) return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    reset_uniform(*e, e->good.module.uniforms[index]);
    return {};
}
void ReshadeFx::pointer_set(const Sage2FxPointer& pointer) noexcept {
    const auto wheel = state_->pointer.wheel + pointer.wheel; // several events may arrive within a frame
    state_->pointer = pointer;
    state_->pointer.wheel = wheel;
}
Result<std::string_view> ReshadeFx::log(Sage2FxEffect id) const {
    if (!id) return std::string_view{state_->last_log};
    const auto* e = state_->find(id);
    if (!e) return std::unexpected(SAGE2_ERROR_HANDLE);
    return std::string_view{e->log};
}
Sage2FxStats ReshadeFx::stats() const noexcept {
    const auto& s = *state_;
    Sage2FxStats out{};
    out.effects = static_cast<std::uint32_t>(s.effects.size());
    out.techniques = static_cast<std::uint32_t>(s.order.size());
    out.enabled_techniques = static_cast<std::uint32_t>(s.active.size());
    out.passes = s.passes; out.backbuffer_copies = s.copies; out.reloads = s.reloads;
    out.gpu_ms = s.active.empty() ? 0.0f : s.gpu_ms; out.compile_ms = s.compile_ms;
    std::vector<const Image*> seen;
    const auto count = [&](const ImagePtr& image) {
        if (!image || std::find(seen.begin(), seen.end(), image.get()) != seen.end()) return;
        seen.push_back(image.get());
        ++out.textures; out.texture_bytes += image->bytes;
    };
    count(s.color[0]); count(s.color[1]); count(s.depth);
    for (const auto& e : s.effects) {
        out.failed_effects += !e->compiled || e->gpu_failed;
        if (e->gpu) for (const auto& image : e->gpu->images) count(image);
    }
    return out;
}

Result<void> ReshadeFx::preset_save(const fs::path& file) {
    const auto& s = *state_;
    std::string text = "PreprocessorDefinitions=", enabled, sorting;
    for (std::size_t i = 0; i < s.definitions.size(); ++i) text += (i ? "," : "") + s.definitions[i].first + "=" + s.definitions[i].second;
    for (const auto& slot : s.order) {
        const auto& e = *s.find(slot.effect);
        const auto name = e.good.module.techniques[slot.technique].name + "@" + e.name;
        sorting += (sorting.empty() ? "" : ",") + name;
        if (e.enabled[slot.technique]) enabled += (enabled.empty() ? "" : ",") + name;
    }
    text += "\nTechniques=" + enabled + "\nTechniqueSorting=" + sorting + "\n";
    for (const auto& e : s.effects) {
        std::string section;
        for (const auto& u : e->good.module.uniforms) {
            if (!source_of(u).empty()) continue;
            section += u.name + "=";
            for (std::uint32_t c = 0; c < component_count(u); ++c) {
                char number[48];
                if (u.type.is_floating_point()) std::snprintf(number, sizeof number, "%.9g", get_number(*e, u, c));
                else std::snprintf(number, sizeof number, "%.0f", get_number(*e, u, c));
                section += (c ? "," : "") + std::string{number};
            }
            section += "\n";
        }
        if (!section.empty()) text += "\n[" + e->name + "]\n" + section;
    }
    const auto temporary = fs::path{file}.concat(".tmp");
#ifdef _WIN32
    std::FILE* out = ::_wfopen(temporary.c_str(), L"wb");
#else
    std::FILE* out = std::fopen(temporary.c_str(), "wb");
#endif
    const auto fail = [&]() -> Result<void> {
        std::error_code ec;
        fs::remove(temporary, ec);
        state_->last_log = "error: cannot write preset '" + file.string() + "'\n";
        return std::unexpected(SAGE2_ERROR_NOT_FOUND);
    };
    if (!out) return fail();
    const bool written = std::fwrite(text.data(), 1, text.size(), out) == text.size();
    if (std::fclose(out) != 0 || !written) return fail();
    std::error_code ec;
    fs::rename(temporary, file, ec);
    return ec ? fail() : Result<void>{};
}

Result<void> ReshadeFx::preset_load(const fs::path& file) {
    auto& s = *state_;
    const auto text = read_file(file, 1u << 20);
    if (!text) { s.last_log = "error: cannot read preset '" + file.string() + "'\n"; return std::unexpected(text.error()); }
    std::string log;
    const auto find_named = [&](const std::string& item) -> State::Slot { // "Technique@Effect.fx" or just "Technique"
        const auto at = item.rfind('@');
        const auto name = item.substr(0, at), effect = at == std::string::npos ? std::string{} : item.substr(at + 1);
        for (const auto& e : s.effects)
            if (effect.empty() || e->name == effect)
                if (const auto t = s.find_technique(*e, name); t != UINT32_MAX) return {e->id, t};
        return {};
    };
    const auto arrange = [&](const std::vector<std::string>& names) {
        std::vector<State::Slot> front;
        for (const auto& name : names) {
            const auto slot = find_named(name);
            const auto it = std::find_if(s.order.begin(), s.order.end(), [&](const auto& o) { return o.effect == slot.effect && o.technique == slot.technique; });
            if (it == s.order.end()) continue;
            front.push_back(*it);
            s.order.erase(it);
        }
        s.order.insert(s.order.begin(), front.begin(), front.end());
    };
    Effect* section = nullptr;
    bool global = true, listed = false;
    std::vector<std::string> enabled, sorting;
    for (std::size_t at = 0; at < text->size();) {
        const auto end = std::min(text->find('\n', at), text->size());
        const auto line = trim(std::string_view{*text}.substr(at, end - at));
        at = end + 1;
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            const auto name = trim(std::string_view{line}.substr(1, line.find(']') == std::string::npos ? std::string::npos : line.find(']') - 1));
            global = false; section = nullptr;
            for (auto& e : s.effects) if (e->name == name) section = e.get();
            if (!section) log += "warning: preset section [" + name + "] has no loaded effect\n";
            continue;
        }
        const auto equals = line.find('=');
        if (equals == std::string::npos) continue;
        const auto key = trim(std::string_view{line}.substr(0, equals));
        const auto value = std::string_view{line}.substr(equals + 1);
        if (global) {
            if (key == "Techniques") { enabled = split(value, ','); listed = true; }
            else if (key == "TechniqueSorting") sorting = split(value, ',');
            else if (key == "PreprocessorDefinitions") {
                for (const auto& d : split(value, ',')) {
                    const auto e = d.find('=');
                    if (!set_definition(trim(std::string_view{d}.substr(0, e)), e == std::string::npos ? "1" : trim(std::string_view{d}.substr(e + 1)))) log += "warning: definition '" + d + "' was not applied\n";
                }
            }
        } else if (section) {
            const auto& uniforms = section->good.module.uniforms;
            const auto u = std::find_if(uniforms.begin(), uniforms.end(), [&](const auto& item) { return item.name == key; });
            if (u == uniforms.end() || !source_of(*u).empty()) { log += "warning: " + section->name + " has no uniform " + key + "\n"; continue; }
            const auto numbers = split(value, ',');
            for (std::uint32_t c = 0; c < std::min<std::size_t>(numbers.size(), component_count(*u)); ++c) {
                const auto& n = numbers[c];
                const double number = n == "true" ? 1.0 : n == "false" ? 0.0 : std::strtod(n.c_str(), nullptr);
                if (std::isfinite(number)) set_number(*section, *u, c, std::clamp(number, -2147483648.0, u->type.is_floating_point() ? 3.4e38 : u->type.is_signed() ? 2147483647.0 : 4294967295.0));
            }
        }
    }
    if (listed) {
        for (auto& e : s.effects) std::fill(e->enabled.begin(), e->enabled.end(), std::uint8_t{0});
        for (const auto& name : enabled) {
            const auto slot = find_named(name);
            if (auto* e = s.find(slot.effect)) e->enabled[slot.technique] = 1;
            else log += "warning: technique " + name + " is not loaded\n";
        }
        arrange(sorting.empty() ? enabled : sorting);
    }
    s.last_log = std::move(log);
    return {};
}

} // namespace sage2::render
#endif
