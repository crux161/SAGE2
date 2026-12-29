// SPDX-License-Identifier: Apache-2.0
// M9 clouds on the GPU, run by the engine's own class through its graph:
//   - the setting is the share of the sky covered, and at none the sky stays bit for bit the clear one
//   - the same sky from every render origin, carried along by the wind
//   - the shadow map and the quarter-size picture against a walk through the clouds in fine steps
#include "render/portability.hpp"
#include "render/clouds.hpp"
#include "world/flora.hpp"
#include "check.h"
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
#include <algorithm>
#include <atomic>
#include <chrono>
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
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 8);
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
    app.pApplicationName = "sage2_clouds_test";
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
    VkPhysicalDeviceFeatures features{};
    features.shaderStorageImageExtendedFormats = VK_TRUE; // r16f for the shadow map
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pEnabledFeatures = &features;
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

    double wall = 0.0; // milliseconds from handing the last work to the GPU until it was done
    const auto submit = [&](const std::function<void()>& record) {
        CHECK(d.vkResetCommandBuffer(cmd, 0) == VK_SUCCESS);
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        CHECK(d.vkBeginCommandBuffer(cmd, &begin) == VK_SUCCESS);
        record();
        CHECK(d.vkEndCommandBuffer(cmd) == VK_SUCCESS);
        VkCommandBufferSubmitInfo one{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}; one.commandBuffer = cmd;
        VkSubmitInfo2 si{VK_STRUCTURE_TYPE_SUBMIT_INFO_2}; si.commandBufferInfoCount = 1; si.pCommandBufferInfos = &one;
        const auto handed = std::chrono::steady_clock::now();
        CHECK(d.vkQueueSubmit2(queue, 1, &si, fence) == VK_SUCCESS);
        CHECK(d.vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS && d.vkResetFences(device, 1, &fence) == VK_SUCCESS);
        wall = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - handed).count();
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

    // The clear sky the clouds stand in front of, with every value different.
    constexpr std::uint32_t kSkyWide = 256, kSkyHigh = 128, W = 640, H = 360, kAsk = 16384;
    constexpr VkDeviceSize kSkyBytes = VkDeviceSize{kSkyWide} * kSkyHigh * 16;
    std::vector<Vec4> clear(std::size_t{kSkyWide} * kSkyHigh);
    for (std::size_t i = 0; i < clear.size(); ++i) { const float v = static_cast<float>(i) / static_cast<float>(clear.size()); clear[i] = {0.2f + 0.3f * v, 0.4f + 0.2f * v, 0.9f - 0.3f * v, 1}; }
    VkImageCreateInfo ici2{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici2.imageType = VK_IMAGE_TYPE_2D; ici2.format = VK_FORMAT_R32G32B32A32_SFLOAT; ici2.extent = {kSkyWide, kSkyHigh, 1}; ici2.mipLevels = ici2.arrayLayers = 1; ici2.samples = VK_SAMPLE_COUNT_1_BIT;
    ici2.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VkImage sky{}; VmaAllocation sky_memory{}; VkImageView sky_view{};
    CHECK(vmaCreateImage(allocator, &ici2, &ai, &sky, &sky_memory, nullptr) == VK_SUCCESS);
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = sky; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = ici2.format; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    CHECK(d.vkCreateImageView(device, &vi, nullptr, &sky_view) == VK_SUCCESS);
    Shared sky_in = shared(kSkyBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT), sky_out = shared(kSkyBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    std::memcpy(sky_in.mapped, clear.data(), kSkyBytes);

    const std::vector<std::uint32_t> code[7] = {spirv(argv[1]), spirv(argv[2]), spirv(argv[3]), spirv(argv[4]), spirv(argv[5]), spirv(argv[6]), spirv(argv[7])};
    Clouds clouds;
    CHECK(clouds.initialize(device, &d, allocator, VK_NULL_HANDLE, {code[1], code[2], code[3], code[4], code[5], code[6]}, kSkyWide, kSkyHigh));

    // Set 0 as in clouds_test.slang; of set 1 only what cloud_shadow() and the picture need.
    static constexpr std::size_t kWorldBytes = (23 + sage2::world::kFoliageSpeciesCount) * 16; // WorldUniforms in shaders/world_common.slangh
    Shared in = shared(kAsk * sizeof(Vec4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT), out = shared(kAsk * sizeof(Vec4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT), world = shared(kWorldBytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    VkSamplerCreateInfo smp{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    smp.magFilter = smp.minFilter = VK_FILTER_LINEAR;
    VkSampler wrapped{}, clamped{};
    CHECK(d.vkCreateSampler(device, &smp, nullptr, &wrapped) == VK_SUCCESS);
    smp.addressModeU = smp.addressModeV = smp.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    CHECK(d.vkCreateSampler(device, &smp, nullptr, &clamped) == VK_SUCCESS);
    struct Slot { std::uint32_t set, binding; VkDescriptorType type; };
    constexpr Slot slots[11] = {{0, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER}, {0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE}, {0, 2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE}, {0, 3, VK_DESCRIPTOR_TYPE_SAMPLER}, {0, 4, VK_DESCRIPTOR_TYPE_SAMPLER},
                                {0, 5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, {0, 6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, {1, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER}, {1, 11, VK_DESCRIPTOR_TYPE_SAMPLER},
                                {1, 16, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE}, {1, 17, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE}};
    VkDescriptorSetLayout layouts[2]{};
    for (std::uint32_t s = 0; s < 2; ++s) {
        std::vector<VkDescriptorSetLayoutBinding> lb;
        for (const auto& slot : slots) if (slot.set == s) lb.push_back({slot.binding, slot.type, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; li.bindingCount = static_cast<std::uint32_t>(lb.size()); li.pBindings = lb.data();
        CHECK(d.vkCreateDescriptorSetLayout(device, &li, nullptr, &layouts[s]) == VK_SUCCESS);
    }
    const VkDescriptorPoolSize sizes[4] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 4}, {VK_DESCRIPTOR_TYPE_SAMPLER, 3}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}};
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dpi.maxSets = 2; dpi.poolSizeCount = 4; dpi.pPoolSizes = sizes;
    VkDescriptorPool sets_pool{};
    CHECK(d.vkCreateDescriptorPool(device, &dpi, nullptr, &sets_pool) == VK_SUCCESS);
    VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; sa.descriptorPool = sets_pool; sa.descriptorSetCount = 2; sa.pSetLayouts = layouts;
    VkDescriptorSet sets[2]{};
    CHECK(d.vkAllocateDescriptorSets(device, &sa, sets) == VK_SUCCESS);
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pli.setLayoutCount = 2; pli.pSetLayouts = layouts;
    VkPipelineLayout pl{};
    CHECK(d.vkCreatePipelineLayout(device, &pli, nullptr, &pl) == VK_SUCCESS);
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; mi.codeSize = code[0].size() * 4; mi.pCode = code[0].data();
    VkShaderModule module{};
    CHECK(d.vkCreateShaderModule(device, &mi, nullptr, &module) == VK_SUCCESS);
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; ci.layout = pl;
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "clouds_test_main", nullptr};
    VkPipeline pipeline{};
    CHECK(d.vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline) == VK_SUCCESS);

    std::uint64_t serial = 0;
    struct Work { const VolkDeviceTable* d; VkImage sky, made; VkBuffer in, out; VkPipeline pipeline; VkPipelineLayout pl; const VkDescriptorSet* sets; std::uint32_t groups; } work{&d, sky, {}, sky_in.buffer, sky_out.buffer, pipeline, pl, sets, 1};
    static constexpr VkBufferImageCopy whole{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {kSkyWide, kSkyHigh, 1}};
    // One frame of the engine's passes, then the questions, answered from what the passes made.
    const auto frame = [&](const CloudFrame& f, const std::vector<Vec4>& questions) {
        CHECK(clouds.plan(f, sky_view) && questions.size() <= kAsk);
        std::vector<Vec4> padded = questions; padded.resize(kAsk, Vec4{0, 0, 0, 0});
        std::memcpy(in.mapped, padded.data(), kAsk * sizeof(Vec4));
        std::memset(world.mapped, 0, kWorldBytes);
        std::memcpy(static_cast<char*>(world.mapped) + kWorldBytes - 32, clouds.layer(), 16); std::memcpy(static_cast<char*>(world.mapped) + kWorldBytes - 16, clouds.shadow(), 16); // the last two of WorldUniforms
        const VkDescriptorBufferInfo b[4] = {{clouds.uniforms(), 0, VK_WHOLE_SIZE}, {in.buffer, 0, VK_WHOLE_SIZE}, {out.buffer, 0, VK_WHOLE_SIZE}, {world.buffer, 0, VK_WHOLE_SIZE}};
        constexpr auto ro = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        const VkDescriptorImageInfo im[6] = {{VK_NULL_HANDLE, clouds.shape_view(), ro}, {VK_NULL_HANDLE, clouds.detail_view(), ro}, {wrapped, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}, {clamped, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED},
                                             {VK_NULL_HANDLE, clouds.view_view(), ro}, {VK_NULL_HANDLE, clouds.shadow_view(), ro}};
        const VkDescriptorBufferInfo* of_buffer[11] = {&b[0], nullptr, nullptr, nullptr, nullptr, &b[1], &b[2], &b[3], nullptr, nullptr, nullptr};
        const VkDescriptorImageInfo* of_image[11] = {nullptr, &im[0], &im[1], &im[2], &im[3], nullptr, nullptr, nullptr, &im[3], &im[4], &im[5]};
        VkWriteDescriptorSet w[11]{};
        for (std::uint32_t i = 0; i < 11; ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets[slots[i].set], slots[i].binding, 0, 1, slots[i].type, of_image[i], of_buffer[i], nullptr};
        d.vkUpdateDescriptorSets(device, 11, w, 0, nullptr);

        RenderGraph rg; rg.attach_vulkan(device, &d, allocator, props.limits.timestampPeriod);
        GraphImageDesc desc{}; desc.width = kSkyWide; desc.height = kSkyHigh; desc.depth = desc.layers = desc.mip_levels = 1; desc.vk_format = ici2.format; desc.vk_usage = ici2.usage;
        desc.vk_aspect = VK_IMAGE_ASPECT_COLOR_BIT; desc.bytes_per_pixel = 16;
        const auto rg_sky = rg.import_image("clear_sky", desc, reinterpret_cast<std::uint64_t>(sky), reinterpret_cast<std::uint64_t>(sky_view), GraphAccess::Undefined, false);
        const auto rg_in = rg.import_buffer("sky_in", {kSkyBytes, 0}, reinterpret_cast<std::uint64_t>(sky_in.buffer), GraphAccess::BufferHostWrite, true);
        const auto rg_out = rg.import_buffer("sky_out", {kSkyBytes, 0}, reinterpret_cast<std::uint64_t>(sky_out.buffer), GraphAccess::Undefined, false);
        const auto rg_answer = rg.import_buffer("answers", {kAsk * sizeof(Vec4), 0}, reinterpret_cast<std::uint64_t>(out.buffer), GraphAccess::Undefined, false);
        work.made = clouds.sky_image();
        work.groups = static_cast<std::uint32_t>((questions.size() + 63) / 64);
        const auto up = rg.add_pass("Up", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            const auto& c = *static_cast<const Work*>(user);
            c.d->vkCmdCopyBufferToImage(ctx.cmd, c.in, c.sky, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &whole);
            return SAGE2_OK;
        }, &work);
        CHECK(rg.use(up, rg_in, GraphAccess::BufferTransferSrc) == SAGE2_OK && rg.use(up, rg_sky, GraphAccess::ImageTransferDst) == SAGE2_OK);
        clouds.record(rg, rg_sky);
        const auto down = rg.add_pass("Down", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            const auto& c = *static_cast<const Work*>(user);
            c.d->vkCmdCopyImageToBuffer(ctx.cmd, c.made, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c.out, 1, &whole);
            return SAGE2_OK;
        }, &work);
        CHECK(rg.use(down, clouds.rg_sky, GraphAccess::ImageTransferSrc) == SAGE2_OK && rg.use(down, rg_out, GraphAccess::BufferTransferDst) == SAGE2_OK);
        const auto ask = rg.add_pass("Ask", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            const auto& c = *static_cast<const Work*>(user);
            c.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, c.pipeline);
            c.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, c.pl, 0, 2, c.sets, 0, nullptr);
            c.d->vkCmdDispatch(ctx.cmd, c.groups, 1, 1);
            return SAGE2_OK;
        }, &work);
        for (const auto id : {clouds.rg_shape, clouds.rg_detail, clouds.rg_view, clouds.rg_shadow}) CHECK(rg.use(ask, id, GraphAccess::ComputeSampledRead) == SAGE2_OK);
        CHECK(rg.use(ask, rg_answer, GraphAccess::BufferStorageWrite) == SAGE2_OK);
        clouds.release(rg);
        CHECK(rg.export_resource(rg_answer, GraphAccess::BufferHostRead) == SAGE2_OK && rg.export_resource(rg_out, GraphAccess::BufferHostRead) == SAGE2_OK);
        CHECK(rg.compile(serial) == SAGE2_OK);
        submit([&] { CHECK(rg.execute(++serial, cmd) == SAGE2_OK); });
        std::vector<Vec4> said(questions.size());
        std::memcpy(said.data(), out.mapped, said.size() * sizeof(Vec4));
        return said;
    };
    const auto made_sky = [&] { std::vector<Vec4> s(clear.size()); std::memcpy(s.data(), sky_out.mapped, kSkyBytes); return s; };
    const auto same = [](const std::vector<Vec4>& a, const std::vector<Vec4>& b) { return std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec4)) == 0; };

    CloudFrame base{};
    base.view = fog_view({0, 20, 0}, 40.0f, 24.0f, 1.0f, static_cast<float>(W) / static_cast<float>(H));
    base.sun = sage2::math::normalize({0.5f, 0.6f, 0.4f});
    base.sunlight[0] = 20.0f; base.sunlight[1] = 18.0f; base.sunlight[2] = 15.0f;
    base.width = W; base.height = H; base.cover = 0.0f;
    const auto sweep = [&](double shift_x, double shift_z) { // straight up, evenly over a whole period
        std::vector<Vec4> q;
        for (std::uint32_t z = 0; z < 128; ++z) for (std::uint32_t x = 0; x < 128; ++x) q.push_back({static_cast<float>(x * kCloudPeriod / 128.0 + shift_x), 0, static_cast<float>(z * kCloudPeriod / 128.0 + shift_z), 0});
        return q;
    };

    // 1. No clouds: nothing in the way anywhere, and the sky that readers see is the clear one, bit for bit.
    for (const auto& a : frame(base, sweep(0, 0))) CHECK(a.x == 1.0f);
    CHECK(same(made_sky(), clear) && clouds.layer()[3] == 0.0f && clouds.layer()[2] == 1.0f);

    // 2. The setting is the share of the sky that is covered.
    double last = 0.0;
    std::vector<Vec4> measured;
    for (const float cover : {0.1f, 0.2f, 0.35f, 0.5f, 0.65f, 0.8f, 1.0f}) {
        auto f = base; f.cover = cover;
        double covered = 0.0, light = 0.0;
        const auto said = frame(f, sweep(0, 0));
        for (const auto& a : said) { CHECK(std::isfinite(a.x) && a.x >= 0.0f && a.x <= 1.0f); covered += a.x < 0.5f; light += double{a.x}; }
        covered /= static_cast<double>(said.size()); light /= static_cast<double>(said.size());
        std::printf("cover %.2f: %.3f of the sky covered, %.3f of the light left (far away the shadows use %.3f)\n", static_cast<double>(cover), covered, light, static_cast<double>(cloud_mean_light(cover)));
        measured.push_back({cover, static_cast<float>(covered), static_cast<float>(light), cloud_mean_light(cover)});
    }
    for (const auto& m : measured) { CHECK(double{m.y} > last); last = double{m.y}; }
    for (const auto& m : measured) CHECK(std::abs(m.x - m.y) < 0.03f && std::abs(m.z - m.w) < 0.04f);
    CHECK(last > 0.99);

    // 3. The same sky from any render origin, after a whole period, and carried along by the wind.
    {
        auto f = base; f.cover = 0.5f;
        const auto here = frame(f, sweep(0, 0));
        auto g = f; g.origin[0] = 256.0 * 40000; g.origin[2] = -256.0 * 70001;
        const double back_x = std::fmod(g.origin[0], kCloudPeriod), back_z = std::fmod(g.origin[2], kCloudPeriod);
        const auto there = frame(g, sweep(-back_x, -back_z));
        auto h = f; h.drift[0] = 1000.0; h.drift[1] = -300.0;
        const auto carried = frame(h, sweep(1000.0 * kCloudSpeed, -300.0 * kCloudSpeed)), left_behind = frame(h, sweep(0, 0));
        double apart = 0.0, blown = 0.0, moved = 0.0;
        for (std::size_t i = 0; i < here.size(); ++i) { apart += std::abs(double{here[i].x - there[i].x}); blown += std::abs(double{here[i].x - carried[i].x}); moved += std::abs(double{here[i].x - left_behind[i].x}); }
        const double n = static_cast<double>(here.size());
        std::printf("another origin: off by %.5f; carried by the wind: off by %.5f, against %.3f where they were\n", apart / n, blown / n, moved / n);
        CHECK(apart / n < 0.004 && blown / n < 0.004 && moved / n > 0.1);
    }

    // 4. Shadows on the ground against a walk in fine steps, with a high and with a low sun.
    for (const float height : {0.9f, 0.35f}) {
        auto f = base; f.cover = 0.45f; f.sun = sage2::math::normalize({0.5f, height, 0.4f});
        std::mt19937 random{11};
        std::uniform_real_distribution<float> at{-6000.0f, 6000.0f}, up{0.0f, 600.0f};
        std::vector<Vec4> q;
        for (std::uint32_t i = 0; i < 8192; ++i) q.push_back({at(random), up(random), at(random), 1});
        double gap = 0.0, level = 0.0, spread = 0.0;
        const auto said = frame(f, q);
        for (const auto& a : said) { gap += std::abs(double{a.x - a.y}); level += double{a.y}; }
        level /= static_cast<double>(said.size());
        for (const auto& a : said) spread += std::abs(double{a.y} - level);
        std::printf("shadows, sun at %.0f degrees: off by %.3f on average; light and shade differ by %.3f\n", static_cast<double>(std::asin(f.sun.y)) * 57.29578, gap / static_cast<double>(said.size()), spread / static_cast<double>(said.size()));
        CHECK(gap / static_cast<double>(said.size()) < 0.05 && spread / static_cast<double>(said.size()) > 0.25);
    }

    // 5. The picture after some frames against fine steps, standing and turning. The wind blows all the while.
    for (const float turn : {0.0f, 0.4f}) {
        auto f = base; f.cover = 0.45f;
        std::vector<Vec4> q;
        for (std::uint32_t y = 0; y < 72; ++y) for (std::uint32_t x = 0; x < 128; ++x) q.push_back({(static_cast<float>(x) + 0.5f) / 128.0f, (static_cast<float>(y) + 0.5f) / 72.0f, 0, 2});
        std::vector<Vec4> said;
        for (std::uint32_t i = 0; i < 48; ++i) {
            f.frame = i; f.drift[0] = 12.0 * i / 60.0; f.time = i / 60.0;
            f.view = fog_view({0, 20, 0}, 40.0f + turn * static_cast<float>(i), 24.0f, 1.0f, static_cast<float>(W) / static_cast<float>(H));
            said = frame(f, i == 47 ? q : std::vector<Vec4>(1, Vec4{0, 0, 0, 2}));
        }
        double gap = 0.0, open = 0.0;
        for (const auto& a : said) { CHECK(std::isfinite(a.x) && a.x >= 0.0f && a.w >= 0.0f && a.w <= 1.0f); gap += std::abs(double{a.w - a.y}); open += double{a.y}; }
        std::printf("picture, turning by %.1f degrees a frame: off by %.3f on average, %.2f of the sky open\n", static_cast<double>(turn), gap / static_cast<double>(said.size()), open / static_cast<double>(said.size()));
        CHECK(gap / static_cast<double>(said.size()) < 0.06);
    }
    // 6. What they cost: whole submissions, because the timestamps of single passes cannot be trusted on every driver.
    double cost[3]{};
    for (std::uint32_t k = 0; k < 3; ++k) {
        auto f = base; f.cover = k == 0 ? 0.0f : k == 1 ? 0.45f : 1.0f; f.width = 1280; f.height = 720;
        std::vector<double> t;
        for (std::uint32_t i = 0; i < 100; ++i) { f.frame = i; (void)frame(f, {Vec4{0, 0, 0, 9}}); if (i >= 20) t.push_back(wall); }
        std::nth_element(t.begin(), t.begin() + 40, t.end());
        cost[k] = t[40];
    }
    std::printf("GPU, 1280 x 720: %.2f ms with clouds, %.2f under a closed cover, %.2f without\n", cost[1], cost[2], cost[0]);
    CHECK(cost[1] - cost[0] < 6.0 && cost[2] - cost[0] < 6.0);
    // The clouds have gone again: the sky is the clear one at once.
    (void)frame(base, sweep(0, 0));
    CHECK(same(made_sky(), clear));

    clouds.destroy();
    d.vkDestroyPipeline(device, pipeline, nullptr); d.vkDestroyShaderModule(device, module, nullptr); d.vkDestroyPipelineLayout(device, pl, nullptr);
    d.vkDestroyDescriptorPool(device, sets_pool, nullptr); for (auto l : layouts) d.vkDestroyDescriptorSetLayout(device, l, nullptr);
    d.vkDestroySampler(device, wrapped, nullptr); d.vkDestroySampler(device, clamped, nullptr);
    d.vkDestroyImageView(device, sky_view, nullptr); vmaDestroyImage(allocator, sky, sky_memory);
    for (const Shared* s : {&sky_in, &sky_out, &in, &out, &world}) vmaDestroyBuffer(allocator, s->buffer, s->memory);
    d.vkDestroyFence(device, fence, nullptr); d.vkDestroyCommandPool(device, pool, nullptr);
    vmaDestroyAllocator(allocator);
    d.vkDestroyDevice(device, nullptr);
    if (messenger) it.vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
    it.vkDestroyInstance(instance, nullptr);
    std::printf("validation %s: %llu errors, %llu warnings\n", debug_utils ? "on" : "off", static_cast<unsigned long long>(g_val_errors.load()), static_cast<unsigned long long>(g_val_warnings.load()));
    CHECK(g_val_errors.load() == 0 && g_val_warnings.load() == 0);
    return 0;
}
