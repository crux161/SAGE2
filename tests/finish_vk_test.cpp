// SPDX-License-Identifier: Apache-2.0
// M9 surface and picture finish on the GPU:
//   - the slope of every part of the rock's relief is the slope of its height, and the normal turns only as it should
//   - bloom moves light without making any, leaves what is below the knee alone, reaches far and stays round
#include "render/portability.hpp"
#include "render/bloom.hpp"
#include "check.h"
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <random>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

using namespace sage2::render;

namespace {

std::atomic<std::uint64_t> g_val_errors{0};
std::atomic<std::uint64_t> g_val_warnings{0};

VKAPI_ATTR VkBool32 VKAPI_CALL debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                        VkDebugUtilsMessageTypeFlagsEXT,
                                        const VkDebugUtilsMessengerCallbackDataEXT* data,
                                        void*) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        g_val_errors.fetch_add(1u);
        std::fprintf(stderr, "VK ERROR: %s\n", data && data->pMessage ? data->pMessage : "");
    } else if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) && !(data && sage2::render::only_dropped_portability(data->pMessage))) {
        g_val_warnings.fetch_add(1u);
        std::fprintf(stderr, "VK WARN: %s\n", data && data->pMessage ? data->pMessage : "");
    }
    return VK_FALSE;
}

PFN_vkGetInstanceProcAddr load_vk_proc() {
#if defined(_WIN32)
    HMODULE lib = LoadLibraryA(SAGE2_VULKAN_LIBRARY);
    CHECK(lib != nullptr);
    return reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(lib, "vkGetInstanceProcAddr"));
#else
    void* lib = dlopen(SAGE2_VULKAN_LIBRARY, RTLD_NOW | RTLD_LOCAL);
    CHECK(lib != nullptr);
    return reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
#endif
}

std::vector<std::uint32_t> spirv(const char* path) {
    std::ifstream file{path, std::ios::binary};
    const std::vector<char> code{std::istreambuf_iterator<char>{file}, {}};
    CHECK(!code.empty() && code.size() % 4 == 0);
    std::vector<std::uint32_t> words(code.size() / 4);
    std::memcpy(words.data(), code.data(), code.size());
    return words;
}
struct Vec4 { float x, y, z, w; };
struct RockIn { Vec4 p, n; };
struct RockOut { Vec4 said[5], seen[5], normal; };
double dot(const Vec4& a, const Vec4& b) { return double{a.x} * double{b.x} + double{a.y} * double{b.y} + double{a.z} * double{b.z}; }
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 6);
    auto get_proc = load_vk_proc();
    CHECK(get_proc != nullptr);
    volkInitializeCustom(get_proc);

    std::uint32_t ext_count = 0;
    CHECK(vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, nullptr) == VK_SUCCESS);
    std::vector<VkExtensionProperties> inst_exts(ext_count);
    CHECK(vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, inst_exts.data()) == VK_SUCCESS);
    auto has_inst_ext = [&](const char* name) {
        for (const auto& e : inst_exts) if (std::strcmp(e.extensionName, name) == 0) return true;
        return false;
    };

    std::uint32_t layer_count = 0;
    CHECK(vkEnumerateInstanceLayerProperties(&layer_count, nullptr) == VK_SUCCESS);
    std::vector<VkLayerProperties> layers(layer_count);
    CHECK(vkEnumerateInstanceLayerProperties(&layer_count, layers.data()) == VK_SUCCESS);
    bool has_val = false;
    for (const auto& l : layers) if (std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0) has_val = true;

    std::vector<const char*> enabled_inst_exts;
    const bool portability = has_inst_ext(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    if (portability) enabled_inst_exts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    const bool debug_utils = has_val && has_inst_ext(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    if (debug_utils) enabled_inst_exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "sage2_finish_test";
    app.apiVersion = VK_API_VERSION_1_3;

    const char* val_layer = "VK_LAYER_KHRONOS_validation";
    VkDebugUtilsMessengerCreateInfoEXT dbg{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    dbg.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dbg.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                      VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dbg.pfnUserCallback = debug_cb;

    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.flags = portability ? VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR : 0;
    ici.enabledExtensionCount = static_cast<std::uint32_t>(enabled_inst_exts.size());
    ici.ppEnabledExtensionNames = enabled_inst_exts.data();
    if (debug_utils) {
        ici.enabledLayerCount = 1;
        ici.ppEnabledLayerNames = &val_layer;
        ici.pNext = &dbg;
    }

    VkInstance instance = VK_NULL_HANDLE;
    CHECK(vkCreateInstance(&ici, nullptr, &instance) == VK_SUCCESS);
    volkLoadInstance(instance);
    VolkInstanceTable it{};
    volkLoadInstanceTable(&it, instance);

    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    if (debug_utils) {
        dbg.pNext = nullptr;
        CHECK(it.vkCreateDebugUtilsMessengerEXT(instance, &dbg, nullptr, &messenger) == VK_SUCCESS);
    }

    std::uint32_t dev_count = 0;
    CHECK(it.vkEnumeratePhysicalDevices(instance, &dev_count, nullptr) == VK_SUCCESS && dev_count > 0);
    std::vector<VkPhysicalDevice> phys_list(dev_count);
    CHECK(it.vkEnumeratePhysicalDevices(instance, &dev_count, phys_list.data()) == VK_SUCCESS);

    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties props{};
    bool has_portability_subset = false;
    for (auto cand : phys_list) {
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        f2.pNext = &f13;
        it.vkGetPhysicalDeviceFeatures2(cand, &f2);
        it.vkGetPhysicalDeviceProperties(cand, &props);
        if (props.apiVersion >= VK_API_VERSION_1_3 && f13.synchronization2) {
            std::uint32_t de_count = 0;
            CHECK(it.vkEnumerateDeviceExtensionProperties(cand, nullptr, &de_count, nullptr) == VK_SUCCESS);
            std::vector<VkExtensionProperties> dexts(de_count);
            CHECK(it.vkEnumerateDeviceExtensionProperties(cand, nullptr, &de_count, dexts.data()) == VK_SUCCESS);
            for (const auto& e : dexts) {
                if (std::strcmp(e.extensionName, "VK_KHR_portability_subset") == 0) has_portability_subset = true;
            }
            physical = cand;
            break;
        }
    }
    CHECK(physical != VK_NULL_HANDLE);

    std::uint32_t qf_count = 0;
    it.vkGetPhysicalDeviceQueueFamilyProperties(physical, &qf_count, nullptr);
    std::vector<VkQueueFamilyProperties> qfs(qf_count);
    it.vkGetPhysicalDeviceQueueFamilyProperties(physical, &qf_count, qfs.data());
    std::uint32_t family = UINT32_MAX;
    for (std::uint32_t i = 0; i < qf_count; ++i) {
        if ((qfs[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ==
            (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
            family = i;
            break;
        }
    }
    CHECK(family != UINT32_MAX);

    const float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = family; qci.queueCount = 1; qci.pQueuePriorities = &prio;
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.synchronization2 = VK_TRUE;
    std::vector<const char*> dev_exts;
    if (has_portability_subset) dev_exts.push_back("VK_KHR_portability_subset");
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &f13;
    dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = static_cast<std::uint32_t>(dev_exts.size());
    dci.ppEnabledExtensionNames = dev_exts.empty() ? nullptr : dev_exts.data();

    VkDevice device = VK_NULL_HANDLE;
    CHECK(it.vkCreateDevice(physical, &dci, nullptr, &device) == VK_SUCCESS);
    VolkDeviceTable d{};
    volkLoadDeviceTable(&d, device);
    VkQueue queue = VK_NULL_HANDLE;
    d.vkGetDeviceQueue(device, family, 0, &queue);

    VmaVulkanFunctions vma_fns{};
    vma_fns.vkGetInstanceProcAddr = get_proc;
    vma_fns.vkGetDeviceProcAddr = it.vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo aci{};
    aci.instance = instance; aci.physicalDevice = physical; aci.device = device;
    aci.vulkanApiVersion = VK_API_VERSION_1_3; aci.pVulkanFunctions = &vma_fns;
    VmaAllocator allocator = nullptr;
    CHECK(vmaCreateAllocator(&aci, &allocator) == VK_SUCCESS);

    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cpci.queueFamilyIndex = family; cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    CHECK(d.vkCreateCommandPool(device, &cpci, nullptr, &pool) == VK_SUCCESS);
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cbai.commandPool = pool; cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cbai.commandBufferCount = 1;
    CHECK(d.vkAllocateCommandBuffers(device, &cbai, &cmd) == VK_SUCCESS);
    VkFence fence = VK_NULL_HANDLE;
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    CHECK(d.vkCreateFence(device, &fci, nullptr, &fence) == VK_SUCCESS);

    const auto submit = [&](const std::function<void()>& record) {
        CHECK(d.vkResetCommandBuffer(cmd, 0) == VK_SUCCESS);
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        CHECK(d.vkBeginCommandBuffer(cmd, &begin) == VK_SUCCESS);
        record();
        CHECK(d.vkEndCommandBuffer(cmd) == VK_SUCCESS);
        VkCommandBufferSubmitInfo one{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}; one.commandBuffer = cmd;
        VkSubmitInfo2 si{VK_STRUCTURE_TYPE_SUBMIT_INFO_2}; si.commandBufferInfoCount = 1; si.pCommandBufferInfos = &one;
        CHECK(d.vkQueueSubmit2(queue, 1, &si, fence) == VK_SUCCESS);
        CHECK(d.vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS && d.vkResetFences(device, 1, &fence) == VK_SUCCESS);
    };
    struct Shared { VkBuffer buffer{}; VmaAllocation memory{}; void* mapped{}; };
    const auto shared = [&](VkDeviceSize bytes, VkBufferUsageFlags usage) {
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; ci.size = bytes; ci.usage = usage;
        VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO; ai.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        Shared s; VmaAllocationInfo info{};
        CHECK(vmaCreateBuffer(allocator, &ci, &ai, &s.buffer, &s.memory, &info) == VK_SUCCESS);
        s.mapped = info.pMappedData;
        return s;
    };

    // 1. Rock.
    {
        constexpr std::uint32_t kPoints = 8192;
        std::mt19937 random{23};
        const auto between = [&](float lo, float hi) { return std::uniform_real_distribution<float>{lo, hi}(random); };
        std::vector<RockIn> in(kPoints);
        for (std::uint32_t i = 0; i < kPoints; ++i) {
            in[i] = {{between(0, 16), between(0, 16), between(0, 16), 0.05f}, {between(-1, 1), between(-1, 1), between(-1, 1), 1.0f}};
            if (dot(in[i].n, in[i].n) < 0.01) in[i].n.x = 1.0f;
            if (i % 8 == 1) in[i].p.w = 1000.0f; // far away
            if (i % 8 == 2) in[i].n.w = 0.0f;    // switched off
        }
        Shared a = shared(kPoints * sizeof(RockIn), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT), b = shared(kPoints * sizeof(RockOut), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memcpy(a.mapped, in.data(), in.size() * sizeof(RockIn));
        VkDescriptorSetLayoutBinding lb[2]{};
        for (std::uint32_t i = 0; i < 2; ++i) lb[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; li.bindingCount = 2; li.pBindings = lb;
        VkDescriptorSetLayout layout{};
        CHECK(d.vkCreateDescriptorSetLayout(device, &li, nullptr, &layout) == VK_SUCCESS);
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; pi.maxSets = 1; pi.poolSizeCount = 1; pi.pPoolSizes = &size;
        VkDescriptorPool sets{};
        CHECK(d.vkCreateDescriptorPool(device, &pi, nullptr, &sets) == VK_SUCCESS);
        VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; sa.descriptorPool = sets; sa.descriptorSetCount = 1; sa.pSetLayouts = &layout;
        VkDescriptorSet set{};
        CHECK(d.vkAllocateDescriptorSets(device, &sa, &set) == VK_SUCCESS);
        const VkDescriptorBufferInfo bi[2] = {{a.buffer, 0, VK_WHOLE_SIZE}, {b.buffer, 0, VK_WHOLE_SIZE}};
        VkWriteDescriptorSet w[2]{};
        for (std::uint32_t i = 0; i < 2; ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bi[i], nullptr};
        d.vkUpdateDescriptorSets(device, 2, w, 0, nullptr);
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pli.setLayoutCount = 1; pli.pSetLayouts = &layout;
        VkPipelineLayout pl{};
        CHECK(d.vkCreatePipelineLayout(device, &pli, nullptr, &pl) == VK_SUCCESS);
        const auto words = spirv(argv[1]);
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; mi.codeSize = words.size() * 4; mi.pCode = words.data();
        VkShaderModule module{};
        CHECK(d.vkCreateShaderModule(device, &mi, nullptr, &module) == VK_SUCCESS);
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; ci.layout = pl;
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "rock_test_main", nullptr};
        VkPipeline pipeline{};
        CHECK(d.vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline) == VK_SUCCESS);
        submit([&] {
            d.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
            d.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set, 0, nullptr);
            d.vkCmdDispatch(cmd, kPoints / 64, 1, 1);
            VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT; mb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT; mb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
            VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
            d.vkCmdPipelineBarrier2(cmd, &dep);
        });
        std::vector<RockOut> out(kPoints);
        std::memcpy(out.data(), b.mapped, out.size() * sizeof(RockOut));
        const char* parts[5] = {"broad forms", "beds", "thin beds", "joints", "grain"};
        for (std::size_t k = 0; k < 5; ++k) {
            double gap = 0.0, all_of_it = 0.0;
            for (const auto& o : out) {
                const Vec4 e{o.said[k].x - o.seen[k].x, o.said[k].y - o.seen[k].y, o.said[k].z - o.seen[k].z, 0};
                gap += dot(e, e); all_of_it += dot(o.said[k], o.said[k]);
            }
            const double share = std::sqrt(gap / all_of_it);
            std::printf("rock, %s: slope %.2f per metre, off by %.2f %%\n", parts[k], std::sqrt(all_of_it / kPoints), 100.0 * share);
            CHECK(all_of_it / kPoints > 1e-4 && share < 0.03);
        }
        double turn = 0.0; std::uint32_t near = 0;
        for (std::uint32_t i = 0; i < kPoints; ++i) {
            const double len = std::sqrt(dot(in[i].n, in[i].n)), c = dot(out[i].normal, in[i].n) / len;
            CHECK(std::abs(dot(out[i].normal, out[i].normal) - 1.0) < 1e-4);
            if (i % 8 == 1 || i % 8 == 2) { CHECK(c > 0.999999); continue; }
            CHECK(c > 0.56); // 55 degrees and a little for rounding
            turn += std::acos(std::min(c, 1.0)); ++near;
        }
        turn *= 57.29578 / near;
        std::printf("rock: normals turn by %.1f degrees on average near by, by nothing far away or without relief\n", turn);
        CHECK(turn > 5.0 && turn < 45.0);
        d.vkDestroyPipeline(device, pipeline, nullptr); d.vkDestroyShaderModule(device, module, nullptr); d.vkDestroyPipelineLayout(device, pl, nullptr);
        d.vkDestroyDescriptorPool(device, sets, nullptr); d.vkDestroyDescriptorSetLayout(device, layout, nullptr);
        vmaDestroyBuffer(allocator, a.buffer, a.memory); vmaDestroyBuffer(allocator, b.buffer, b.memory);
    }

    // 2. Bloom, run by the engine's own class through its graph.
    CHECK(bloom_share(0.0f) == 0.0f && bloom_share(4.0f) < 1.0f && bloom_levels(1280, 720) == 6 && bloom_levels(8, 8) == 0);
    {
        constexpr std::uint32_t W = 640, H = 360;
        const auto take = spirv(argv[2]), shrink = spirv(argv[3]), grow = spirv(argv[4]), give = spirv(argv[5]);
        Bloom bloom;
        CHECK(bloom.initialize(device, &d, allocator, VK_NULL_HANDLE, {take, shrink, grow, give}));
        VkImageCreateInfo ici2{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ici2.imageType = VK_IMAGE_TYPE_2D; ici2.format = VK_FORMAT_R32G32B32A32_SFLOAT; ici2.extent = {W, H, 1}; ici2.mipLevels = ici2.arrayLayers = 1; ici2.samples = VK_SAMPLE_COUNT_1_BIT;
        ici2.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        VkImage image{}; VmaAllocation memory{};
        CHECK(vmaCreateImage(allocator, &ici2, &ai, &image, &memory, nullptr) == VK_SUCCESS);
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = ici2.format; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView view{};
        CHECK(d.vkCreateImageView(device, &vi, nullptr, &view) == VK_SUCCESS);
        Shared pixels = shared(VkDeviceSize{W} * H * 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        std::uint64_t serial = 0;
        using Picture = std::vector<Vec4>;
        const auto apply = [&](const Picture& in, float exposure_ev, float gain, float knee) {
            std::memcpy(pixels.mapped, in.data(), in.size() * sizeof(Vec4));
            struct Copy { VkImage image; VkBuffer buffer; } copy{image, pixels.buffer};
            RenderGraph rg; rg.attach_vulkan(device, &d, allocator, props.limits.timestampPeriod);
            GraphImageDesc desc{}; desc.width = W; desc.height = H; desc.depth = desc.layers = desc.mip_levels = 1; desc.vk_format = ici2.format; desc.vk_usage = ici2.usage;
            desc.vk_aspect = VK_IMAGE_ASPECT_COLOR_BIT; desc.bytes_per_pixel = 16;
            const auto picture = rg.import_image("picture", desc, reinterpret_cast<std::uint64_t>(image), reinterpret_cast<std::uint64_t>(view), GraphAccess::Undefined, false);
            const auto buffer = rg.import_buffer("pixels", {VkDeviceSize{W} * H * 16, 0}, reinterpret_cast<std::uint64_t>(pixels.buffer), GraphAccess::BufferHostWrite, true);
            static constexpr VkBufferImageCopy whole{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {W, H, 1}};
            const auto up = rg.add_pass("Up", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
                const auto& c = *static_cast<const Copy*>(user);
                ctx.d->vkCmdCopyBufferToImage(ctx.cmd, c.buffer, c.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &whole);
                return SAGE2_OK;
            }, &copy);
            CHECK(rg.use(up, buffer, GraphAccess::BufferTransferSrc) == SAGE2_OK && rg.use(up, picture, GraphAccess::ImageTransferDst) == SAGE2_OK);
            CHECK(bloom.record(rg, picture, view, W, H, exposure_ev, gain, knee) == SAGE2_OK);
            const auto down = rg.add_pass("Down", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
                const auto& c = *static_cast<const Copy*>(user);
                ctx.d->vkCmdCopyImageToBuffer(ctx.cmd, c.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c.buffer, 1, &whole);
                return SAGE2_OK;
            }, &copy);
            CHECK(rg.use(down, picture, GraphAccess::ImageTransferSrc) == SAGE2_OK && rg.use(down, buffer, GraphAccess::BufferTransferDst) == SAGE2_OK);
            CHECK(rg.export_resource(buffer, GraphAccess::BufferHostRead) == SAGE2_OK);
            CHECK(rg.compile(serial) == SAGE2_OK);
            submit([&] { CHECK(rg.execute(++serial, cmd) == SAGE2_OK); });
            Picture out(in.size());
            std::memcpy(out.data(), pixels.mapped, out.size() * sizeof(Vec4));
            return out;
        };
        const auto same = [](const Picture& a, const Picture& b) { return std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec4)) == 0; };
        const auto sum = [](const Picture& p) { double s = 0.0; for (const auto& c : p) s += double{c.x} + double{c.y} + double{c.z}; return s; };
        const auto at = [](const Picture& p, std::uint32_t x, std::uint32_t y) { return double{p[std::size_t{y} * W + x].x}; };

        Picture dim(std::size_t{W} * H);
        std::mt19937 random{5};
        for (auto& c : dim) { const float v = std::uniform_real_distribution<float>{0.0f, 0.7f}(random); c = {v, v * 0.9f, v * 0.8f, 1}; }
        CHECK(same(apply(dim, 0.0f, 1.0f, 1.6f), dim));  // all of it below half the knee: not a bit changes
        CHECK(!same(apply(dim, 2.0f, 1.0f, 1.6f), dim)); // until the exposure lifts it over
        CHECK(same(apply(dim, 2.0f, 0.0f, 1.6f), dim));  // no gain, no pass

        Picture lamp(std::size_t{W} * H, Vec4{0.02f, 0.02f, 0.02f, 1});
        const std::uint32_t cx = W / 2, cy = H / 2;
        for (std::uint32_t y = cy - 8; y < cy + 8; ++y) for (std::uint32_t x = cx - 8; x < cx + 8; ++x) lamp[std::size_t{y} * W + x] = {30, 15, 5, 1};
        const auto lit = apply(lamp, 0.0f, 0.22f, 1.6f);
        const double before = sum(lamp), after = sum(lit);
        std::printf("bloom: %.0f of light before, %.0f after, off by %.2f %%; %.2f, %.3f and %.4f at 12, 40 and 120 pixels\n", before, after, 100.0 * std::abs(after / before - 1.0),
                    at(lit, cx + 12, cy), at(lit, cx + 40, cy), at(lit, cx + 120, cy));
        CHECK(std::abs(after / before - 1.0) < 0.01);
        CHECK(at(lit, cx, cy) < 30.0 && at(lit, cx, cy) > 15.0);
        double last = at(lit, cx + 12, cy);
        CHECK(last > 0.2);
        for (std::uint32_t r = 16; r <= 120; r += 4) { const double v = at(lit, cx + r, cy); CHECK(v < last); last = v; }
        CHECK(last > 0.0202);
        for (const std::uint32_t r : {12u, 24u, 48u, 96u}) { // the lamp's middle lies between pixels: both sides and up and down alike
            const double v = at(lit, cx + r, cy) - 0.02;
            for (const double o : {at(lit, cx - 1 - r, cy), at(lit, cx, cy + r), at(lit, cx, cy - 1 - r)}) CHECK(std::abs((o - 0.02) / v - 1.0) < 0.12);
        }

        // Fireflies: one broken and one absurd pixel must not spoil the picture.
        Picture broken = lamp;
        broken[std::size_t{40} * W + 40] = {std::nanf(""), 1, 1, 1};
        broken[std::size_t{300} * W + 500] = {1e9f, 1e9f, 1e9f, 1};
        const auto kept = apply(broken, 0.0f, 0.22f, 1.6f);
        std::size_t bad = 0;
        for (const auto& c : kept) bad += !std::isfinite(c.x);
        CHECK(bad <= 1 && at(kept, 510, 300) < 0.5);

        d.vkDestroyImageView(device, view, nullptr);
        vmaDestroyImage(allocator, image, memory); vmaDestroyBuffer(allocator, pixels.buffer, pixels.memory);
    }
    d.vkDestroyFence(device, fence, nullptr); d.vkDestroyCommandPool(device, pool, nullptr);
    vmaDestroyAllocator(allocator);
    d.vkDestroyDevice(device, nullptr);
    if (messenger) it.vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
    it.vkDestroyInstance(instance, nullptr);
    std::printf("validation %s: %llu errors, %llu warnings\n", debug_utils ? "on" : "off", static_cast<unsigned long long>(g_val_errors.load()), static_cast<unsigned long long>(g_val_warnings.load()));
    CHECK(g_val_errors.load() == 0 && g_val_warnings.load() == 0);
    return 0;
}
