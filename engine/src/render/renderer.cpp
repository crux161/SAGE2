// SPDX-License-Identifier: Apache-2.0
#include "renderer.hpp"
#include <volk.h>
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
#include "sage2_triangle_spv.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace sage2 {
namespace {
std::mutex loader_mutex;
constexpr std::uint32_t texture_capacity = 16;
struct Vertex { float position[2], color[3], uv[2]; };
struct Push { float offset[2], depth; std::uint32_t texture; float tint[4], scale[2], padding[2]; };
static_assert(sizeof(Vertex) == 28 && sizeof(Push) == 48);
const std::array<Vertex, 3> triangle{{{{0, -.72f}, {1, .18f, .2f}, {.5f, 0}},
                                    {{.72f, .65f}, {.15f, 1, .35f}, {1, 1}},
                                    {{-.72f, .65f}, {.15f, .35f, 1}, {0, 1}}}};
}
struct VulkanState {
    PFN_vkGetInstanceProcAddr get_proc{};
    VkInstance instance{};
    VolkInstanceTable i{};
    VolkDeviceTable d{};
    VkDebugUtilsMessengerEXT messenger{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    std::uint32_t family{};
    VmaAllocator allocator{};
    VkSurfaceKHR surface{}; // Borrowed from the host.
    VkSwapchainKHR chain{};
    VkFormat format{};
    VkExtent2D extent{};
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
    std::vector<VkSemaphore> ready;
    std::vector<bool> initialized;
    VkImage depth{};
    VmaAllocation depth_memory{};
    VkImageView depth_view{};
    bool depth_initialized{};
    VkBuffer readback{};
    VmaAllocation readback_memory{};
    void* mapped_readback{};
    VkCommandPool command_pool{};
    VkCommandBuffer command{};
    VkFence fence{};
    VkSemaphore acquired{};
    VkDescriptorSetLayout set_layout{};
    VkDescriptorPool descriptor_pool{};
    VkDescriptorSet descriptor_set{};
    VkPipelineLayout pipeline_layout{};
    VkSampler sampler{};
    VkFormat pipeline_format{};
    bool dirty{}, lost{};
    std::vector<std::uint8_t> pixels;
    std::vector<Sage2AssetHandle> owned_assets;
    std::vector<Sage2Entity> owned_entities;
    Sage2AssetHandle mesh_handle{}, texture_handle{}, shader_handle{};
    Sage2GraphicsInfo stats{SAGE2_GRAPHICS_ABI_VERSION, sizeof(Sage2GraphicsInfo)};
    std::atomic<std::uint64_t> errors{}, warnings{};
    mutable std::mutex diagnostic_mutex;
    std::string diagnostic;
    std::unexpected<Sage2Result> fail(const char* operation, VkResult result = VK_ERROR_INITIALIZATION_FAILED,
                                      Sage2Result status = SAGE2_GRAPHICS_ERROR) {
        char text[512]; std::snprintf(text, sizeof(text), "%s (VkResult %d)", operation, int(result));
        { const std::lock_guard lock{diagnostic_mutex}; diagnostic = text; }
        return std::unexpected(status);
    }
    ~VulkanState() {
        if (device) {
            (void)d.vkDeviceWaitIdle(device);
            if (sampler) d.vkDestroySampler(device, sampler, nullptr);
            if (pipeline_layout) d.vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
            if (descriptor_pool) d.vkDestroyDescriptorPool(device, descriptor_pool, nullptr);
            if (set_layout) d.vkDestroyDescriptorSetLayout(device, set_layout, nullptr);
            if (acquired) d.vkDestroySemaphore(device, acquired, nullptr);
            if (fence) d.vkDestroyFence(device, fence, nullptr);
            if (command_pool) d.vkDestroyCommandPool(device, command_pool, nullptr);
            if (allocator) vmaDestroyAllocator(allocator);
            d.vkDestroyDevice(device, nullptr);
        }
        if (messenger) i.vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
        if (instance) i.vkDestroyInstance(instance, nullptr);
    }
};
struct GpuMesh {
    std::shared_ptr<VulkanState> state;
    VkBuffer buffer{}; VmaAllocation memory{};
    ~GpuMesh() { if (buffer) vmaDestroyBuffer(state->allocator, buffer, memory); }
};
struct GpuTexture {
    std::shared_ptr<VulkanState> state;
    VkImage image{}; VmaAllocation memory{}; VkImageView view{};
    std::uint32_t descriptor_index{};
    ~GpuTexture() {
        if (view) state->d.vkDestroyImageView(state->device, view, nullptr);
        if (image) vmaDestroyImage(state->allocator, image, memory);
    }
};
struct GpuMaterial { Sage2AssetHandle texture{}, shader{}; std::array<float, 4> tint{}; };
struct GpuShader {
    std::shared_ptr<VulkanState> state;
    VkPipeline pipeline{};
    ~GpuShader() { if (pipeline) state->d.vkDestroyPipeline(state->device, pipeline, nullptr); }
};
namespace {
VKAPI_ATTR VkBool32 VKAPI_CALL validation(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* message, void* user) {
    auto& s = *static_cast<VulkanState*>(user);
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) ++s.errors;
    else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) ++s.warnings;
    if (severity & (VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)) {
        std::fprintf(stderr, "[Vulkan validation] %s\n", message->pMessage);
        const std::lock_guard lock{s.diagnostic_mutex}; s.diagnostic = message->pMessage;
    }
    return VK_FALSE;
}
bool has(const std::vector<VkExtensionProperties>& values, const char* name) {
    return std::any_of(values.begin(), values.end(), [&](const auto& value) { return std::strcmp(value.extensionName, name) == 0; });
}
VkImageMemoryBarrier2 image_barrier(VkImage image, VkImageAspectFlags aspect, VkImageLayout old_layout,
    VkImageLayout new_layout, VkPipelineStageFlags2 src, VkAccessFlags2 src_access,
    VkPipelineStageFlags2 dst, VkAccessFlags2 dst_access) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = src; b.srcAccessMask = src_access; b.dstStageMask = dst; b.dstAccessMask = dst_access;
    b.oldLayout = old_layout; b.newLayout = new_layout; b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image; b.subresourceRange = {aspect, 0, 1, 0, 1}; return b;
}
void barriers(VulkanState& s, std::span<const VkImageMemoryBarrier2> images) {
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.imageMemoryBarrierCount = static_cast<std::uint32_t>(images.size()); dependency.pImageMemoryBarriers = images.data();
    s.d.vkCmdPipelineBarrier2(s.command, &dependency);
}
}
#define VK_TRY(call) do { const auto result_ = (call); if (result_ != VK_SUCCESS) return s.fail(#call, result_); } while (0)

Renderer::Renderer() : state_{std::make_shared<VulkanState>()} {}
Renderer::~Renderer() { (void)idle(); clear_swapchain(); }
Result<void> Renderer::initialize(const Sage2GraphicsConfig& config) {
    auto& s = *state_;
    s.get_proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(static_cast<std::uintptr_t>(config.get_instance_proc_addr));
    const std::lock_guard loading{loader_mutex};
    volkInitializeCustom(s.get_proc);
    std::uint32_t version = VK_API_VERSION_1_0;
    if (vkEnumerateInstanceVersion) VK_TRY(vkEnumerateInstanceVersion(&version));
    if (version < VK_API_VERSION_1_3) return s.fail("Vulkan loader 1.3+ required", VK_ERROR_INCOMPATIBLE_DRIVER, SAGE2_GRAPHICS_UNSUPPORTED);
    std::uint32_t count{};
    VK_TRY(vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr));
    std::vector<VkExtensionProperties> extensions(count);
    VK_TRY(vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data()));
    std::vector<std::string> names;
    for (std::uint32_t n = 0; n < config.extension_count; ++n) {
        const auto& value = config.extensions[n];
        if (!value.data || !value.len || value.len > 255 || value.reserved) return s.fail("Invalid extension slice", VK_ERROR_EXTENSION_NOT_PRESENT, SAGE2_ERROR_ARGUMENT);
        std::string name{value.data, value.len};
        if (name.find('\0') != std::string::npos || !has(extensions, name.c_str()))
            return s.fail("Host-required Vulkan extension unavailable", VK_ERROR_EXTENSION_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
        if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(std::move(name));
    }
    const auto add = [&](const char* name) { if (std::find(names.begin(), names.end(), name) == names.end()) names.emplace_back(name); };
    if (has(extensions, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        add(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME); s.stats.portability_enumeration = 1;
    }
    const char* layer = "VK_LAYER_KHRONOS_validation";
    VkValidationFeatureEnableEXT sync = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
    features.enabledValidationFeatureCount = 1; features.pEnabledValidationFeatures = &sync;
    VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    debug.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debug.pfnUserCallback = validation; debug.pUserData = &s;
    if (config.enable_validation) {
        VK_TRY(vkEnumerateInstanceLayerProperties(&count, nullptr));
        std::vector<VkLayerProperties> layers(count); VK_TRY(vkEnumerateInstanceLayerProperties(&count, layers.data()));
        if (std::none_of(layers.begin(), layers.end(), [&](const auto& l) { return std::strcmp(l.layerName, layer) == 0; }) ||
            !has(extensions, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) return s.fail("Validation layer/debug utils required", VK_ERROR_LAYER_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
        VK_TRY(vkEnumerateInstanceExtensionProperties(layer, &count, nullptr));
        std::vector<VkExtensionProperties> layer_extensions(count);
        VK_TRY(vkEnumerateInstanceExtensionProperties(layer, &count, layer_extensions.data()));
        if (!has(layer_extensions, VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME)) return s.fail("Synchronization validation extension required", VK_ERROR_EXTENSION_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
        add(VK_EXT_DEBUG_UTILS_EXTENSION_NAME); add(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
        debug.pNext = &features; s.stats.validation_enabled = s.stats.sync_validation = 1;
    }
    std::vector<const char*> name_ptrs; for (const auto& n : names) name_ptrs.push_back(n.c_str());
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "SAGE2"; app.applicationVersion = 1; app.pEngineName = "SAGE2"; app.engineVersion = 1; app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo create{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    create.pApplicationInfo = &app; create.enabledExtensionCount = static_cast<std::uint32_t>(name_ptrs.size()); create.ppEnabledExtensionNames = name_ptrs.data();
    create.flags = s.stats.portability_enumeration ? VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR : 0;
    if (config.enable_validation) { create.enabledLayerCount = 1; create.ppEnabledLayerNames = &layer; create.pNext = &debug; }
    VK_TRY(vkCreateInstance(&create, nullptr, &s.instance));
    volkLoadInstance(s.instance); volkLoadInstanceTable(&s.i, s.instance);
    if (config.enable_validation) { debug.pNext = nullptr; VK_TRY(s.i.vkCreateDebugUtilsMessengerEXT(s.instance, &debug, nullptr, &s.messenger)); }
    VK_TRY(s.i.vkEnumeratePhysicalDevices(s.instance, &count, nullptr));
    std::vector<VkPhysicalDevice> devices(count); VK_TRY(s.i.vkEnumeratePhysicalDevices(s.instance, &count, devices.data()));
    for (auto physical : devices) {
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES}; f12.pNext = &f13;
        VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2}; f.pNext = &f12;
        s.i.vkGetPhysicalDeviceFeatures2(physical, &f);
        VkPhysicalDeviceProperties properties{}; s.i.vkGetPhysicalDeviceProperties(physical, &properties);
        if (properties.apiVersion < VK_API_VERSION_1_3 || !f13.dynamicRendering || !f13.synchronization2 ||
            !f12.runtimeDescriptorArray || !f12.descriptorBindingPartiallyBound || !f12.shaderSampledImageArrayNonUniformIndexing ||
            !f.features.shaderSampledImageArrayDynamicIndexing || properties.limits.maxPerStageDescriptorSampledImages < texture_capacity) continue;
        VK_TRY(s.i.vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr));
        std::vector<VkExtensionProperties> device_extensions(count);
        VK_TRY(s.i.vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, device_extensions.data()));
        if (!has(device_extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;
        s.physical = physical;
        s.stats.api_version = properties.apiVersion; s.stats.driver_version = properties.driverVersion;
        s.stats.vendor_id = properties.vendorID; s.stats.device_id = properties.deviceID;
        s.stats.max_sampled_images = properties.limits.maxPerStageDescriptorSampledImages;
        s.stats.dynamic_rendering = s.stats.synchronization2 = s.stats.runtime_descriptor_array = 1;
        s.stats.partially_bound = s.stats.nonuniform_sampled_images = 1;
        s.stats.portability_subset = has(device_extensions, "VK_KHR_portability_subset");
        std::snprintf(s.stats.device_name, sizeof(s.stats.device_name), "%s", properties.deviceName);
        return {};
    }
    return s.fail("Device requires Vulkan 1.3, dynamic rendering, Sync2, partially bound runtime sampled-image arrays and nonuniform indexing", VK_ERROR_FEATURE_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
}
Result<void> Renderer::device() {
    auto& s = *state_;
    std::uint32_t count{}; s.i.vkGetPhysicalDeviceQueueFamilyProperties(s.physical, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count); s.i.vkGetPhysicalDeviceQueueFamilyProperties(s.physical, &count, families.data());
    bool found = false;
    for (std::uint32_t n = 0; n < count; ++n) {
        VkBool32 present{}; VK_TRY(s.i.vkGetPhysicalDeviceSurfaceSupportKHR(s.physical, n, s.surface, &present));
        if (present && (families[n].queueFlags & VK_QUEUE_GRAPHICS_BIT)) { s.family = n; found = true; break; }
    }
    if (!found) return s.fail("A combined graphics/present queue is required", VK_ERROR_FEATURE_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
    VkFormatProperties depth_properties{}; s.i.vkGetPhysicalDeviceFormatProperties(s.physical, VK_FORMAT_D32_SFLOAT, &depth_properties);
    if (!(depth_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) return s.fail("D32 depth attachment required", VK_ERROR_FORMAT_NOT_SUPPORTED, SAGE2_GRAPHICS_UNSUPPORTED);
    const float priority = 1;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; queue.queueFamilyIndex = s.family; queue.queueCount = 1; queue.pQueuePriorities = &priority;
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES}; f13.dynamicRendering = f13.synchronization2 = VK_TRUE;
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES}; f12.pNext = &f13;
    f12.runtimeDescriptorArray = f12.descriptorBindingPartiallyBound = f12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    VkPhysicalDeviceFeatures core{}; core.shaderSampledImageArrayDynamicIndexing = VK_TRUE;
    std::vector<const char*> extensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    if (s.stats.portability_subset) extensions.push_back("VK_KHR_portability_subset");
    VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; create.pNext = &f12; create.pEnabledFeatures = &core;
    create.queueCreateInfoCount = 1; create.pQueueCreateInfos = &queue;
    create.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size()); create.ppEnabledExtensionNames = extensions.data();
    VK_TRY(s.i.vkCreateDevice(s.physical, &create, nullptr, &s.device));
    { const std::lock_guard loading{loader_mutex}; volkInitializeCustom(s.get_proc); volkLoadInstance(s.instance); volkLoadDeviceTable(&s.d, s.device); }
    s.d.vkGetDeviceQueue(s.device, s.family, 0, &s.queue);
    VmaVulkanFunctions functions{}; functions.vkGetInstanceProcAddr = s.get_proc; functions.vkGetDeviceProcAddr = s.i.vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo allocation{}; allocation.instance = s.instance; allocation.physicalDevice = s.physical;
    allocation.device = s.device; allocation.vulkanApiVersion = VK_API_VERSION_1_3; allocation.pVulkanFunctions = &functions;
    VK_TRY(vmaCreateAllocator(&allocation, &s.allocator));
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pool.queueFamilyIndex = s.family; pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VK_TRY(s.d.vkCreateCommandPool(s.device, &pool, nullptr, &s.command_pool));
    VkCommandBufferAllocateInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; commands.commandPool = s.command_pool; commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; commands.commandBufferCount = 1;
    VK_TRY(s.d.vkAllocateCommandBuffers(s.device, &commands, &s.command));
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    VK_TRY(s.d.vkCreateFence(s.device, &fence, nullptr, &s.fence));
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VK_TRY(s.d.vkCreateSemaphore(s.device, &semaphore, nullptr, &s.acquired));
    const std::array<VkDescriptorSetLayoutBinding, 2> bindings{{{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, texture_capacity, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                                               {1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}}};
    const std::array<VkDescriptorBindingFlags, 2> flags{VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT, 0};
    VkDescriptorSetLayoutBindingFlagsCreateInfo binding_flags{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO}; binding_flags.bindingCount = 2; binding_flags.pBindingFlags = flags.data();
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; layout.pNext = &binding_flags; layout.bindingCount = 2; layout.pBindings = bindings.data();
    VK_TRY(s.d.vkCreateDescriptorSetLayout(s.device, &layout, nullptr, &s.set_layout));
    const std::array<VkDescriptorPoolSize, 2> sizes{{{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, texture_capacity}, {VK_DESCRIPTOR_TYPE_SAMPLER, 1}}};
    VkDescriptorPoolCreateInfo descriptors{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; descriptors.maxSets = 1; descriptors.poolSizeCount = 2; descriptors.pPoolSizes = sizes.data();
    VK_TRY(s.d.vkCreateDescriptorPool(s.device, &descriptors, nullptr, &s.descriptor_pool));
    VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; set.descriptorPool = s.descriptor_pool; set.descriptorSetCount = 1; set.pSetLayouts = &s.set_layout;
    VK_TRY(s.d.vkAllocateDescriptorSets(s.device, &set, &s.descriptor_set));
    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo pipeline{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pipeline.setLayoutCount = 1; pipeline.pSetLayouts = &s.set_layout; pipeline.pushConstantRangeCount = 1; pipeline.pPushConstantRanges = &push;
    VK_TRY(s.d.vkCreatePipelineLayout(s.device, &pipeline, nullptr, &s.pipeline_layout));
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; sampler.magFilter = sampler.minFilter = VK_FILTER_NEAREST;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST; sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_TRY(s.d.vkCreateSampler(s.device, &sampler, nullptr, &s.sampler));
    return {};
}
Result<void> Renderer::attach(std::uint64_t surface, Assets& assets, Scene& scene) {
    auto& s = *state_;
    if (s.surface || !surface || s.lost) return std::unexpected(SAGE2_GRAPHICS_STATE);
    s.surface = reinterpret_cast<VkSurfaceKHR>(static_cast<std::uintptr_t>(surface));
    if (!s.device) { const auto result = device(); if (!result) { s.surface = {}; return result; } }
    VkBool32 supported{}; VK_TRY(s.i.vkGetPhysicalDeviceSurfaceSupportKHR(s.physical, s.family, s.surface, &supported));
    if (!supported) { s.surface = {}; return s.fail("Replacement surface cannot use this present queue", VK_ERROR_FEATURE_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED); }
    if (s.owned_assets.empty()) { const auto result = demo(assets, scene); if (!result) return result; }
    ++s.stats.surface_attaches; s.dirty = true; return {};
}
Result<void> Renderer::idle() {
    auto& s = *state_;
    if (s.device) { const auto result = s.d.vkDeviceWaitIdle(s.device); if (result != VK_SUCCESS) return s.fail("vkDeviceWaitIdle", result); }
    return {};
}
void Renderer::clear_swapchain() {
    auto& s = *state_; if (!s.device) return;
    for (auto view : s.views) s.d.vkDestroyImageView(s.device, view, nullptr);
    for (auto semaphore : s.ready) s.d.vkDestroySemaphore(s.device, semaphore, nullptr);
    s.views.clear(); s.ready.clear(); s.images.clear(); s.initialized.clear();
    if (s.depth_view) s.d.vkDestroyImageView(s.device, s.depth_view, nullptr);
    if (s.depth) vmaDestroyImage(s.allocator, s.depth, s.depth_memory);
    if (s.readback) vmaDestroyBuffer(s.allocator, s.readback, s.readback_memory);
    if (s.chain) s.d.vkDestroySwapchainKHR(s.device, s.chain, nullptr);
    s.depth_view = {}; s.depth = {}; s.depth_memory = {}; s.readback = {}; s.readback_memory = {}; s.mapped_readback = nullptr;
    s.chain = {}; s.extent = {}; s.depth_initialized = false; s.pixels.clear();
}
Result<void> Renderer::detach() {
    const auto result = idle(); clear_swapchain(); state_->surface = {}; return result;
}
Result<void> Renderer::demo(Assets& assets, Scene& scene) {
    auto& s = *state_;
    const auto make = [&](std::uint64_t guid, Sage2AssetType type, std::uint64_t bytes) -> Result<Sage2AssetHandle> {
        auto value = assets.create(guid, type, {bytes, 0}); if (value) s.owned_assets.push_back(*value); return value;
    };
    auto mh = make(0x5341474532000001, SAGE2_ASSET_MESH, sizeof(triangle)); if (!mh) return std::unexpected(mh.error());
    auto th = make(0x5341474532000002, SAGE2_ASSET_TEXTURE, 4); if (!th) return std::unexpected(th.error());
    auto sh = make(0x5341474532000003, SAGE2_ASSET_SHADER, sizeof(triangle_vertex) + sizeof(triangle_fragment)); if (!sh) return std::unexpected(sh.error());
    s.mesh_handle = *mh; s.texture_handle = *th; s.shader_handle = *sh;
    auto mesh = std::make_shared<GpuMesh>(); mesh->state = state_;
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; buffer.size = sizeof(triangle); buffer.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    VmaAllocationCreateInfo memory{}; memory.usage = VMA_MEMORY_USAGE_AUTO; memory.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo mapped{}; VK_TRY(vmaCreateBuffer(s.allocator, &buffer, &memory, &mesh->buffer, &mesh->memory, &mapped));
    std::memcpy(mapped.pMappedData, triangle.data(), sizeof(triangle)); VK_TRY(vmaFlushAllocation(s.allocator, mesh->memory, 0, VK_WHOLE_SIZE));
    (*assets.meshes.edit(*mh))->gpu = mesh;
    auto texture = std::make_shared<GpuTexture>(); texture->state = state_;
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; image.imageType = VK_IMAGE_TYPE_2D; image.format = VK_FORMAT_R8G8B8A8_UNORM;
    image.extent = {1, 1, 1}; image.mipLevels = image.arrayLayers = 1; image.samples = VK_SAMPLE_COUNT_1_BIT; image.tiling = VK_IMAGE_TILING_OPTIMAL;
    image.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    memory = {}; memory.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VK_TRY(vmaCreateImage(s.allocator, &image, &memory, &texture->image, &texture->memory, nullptr));
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; view.image = texture->image; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = image.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; VK_TRY(s.d.vkCreateImageView(s.device, &view, nullptr, &texture->view));
    (*assets.textures.edit(*th))->gpu = texture;
    auto shader = std::make_shared<GpuShader>(); shader->state = state_; (*assets.shaders.edit(*sh))->gpu = shader;
    VK_TRY(s.d.vkResetCommandBuffer(s.command, 0));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_TRY(s.d.vkBeginCommandBuffer(s.command, &begin));
    auto barrier = image_barrier(texture->image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    barriers(s, {&barrier, 1});
    const VkClearColorValue white{{1,1,1,1}}; const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    s.d.vkCmdClearColorImage(s.command, texture->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &white, 1, &range);
    barrier = image_barrier(texture->image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    barriers(s, {&barrier, 1}); VK_TRY(s.d.vkEndCommandBuffer(s.command));
    VkCommandBufferSubmitInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}; cmd.commandBuffer = s.command;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2}; submit.commandBufferInfoCount = 1; submit.pCommandBufferInfos = &cmd;
    VK_TRY(s.d.vkQueueSubmit2(s.queue, 1, &submit, VK_NULL_HANDLE)); VK_TRY(s.d.vkQueueWaitIdle(s.queue));
    const VkDescriptorImageInfo sampled{VK_NULL_HANDLE, texture->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo sampler{s.sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    std::array<VkWriteDescriptorSet,2> writes{};
    for (auto& write : writes) { write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; write.dstSet = s.descriptor_set; write.descriptorCount = 1; }
    writes[0].dstBinding = 0; writes[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; writes[0].pImageInfo = &sampled;
    writes[1].dstBinding = 1; writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER; writes[1].pImageInfo = &sampler;
    s.d.vkUpdateDescriptorSets(s.device, 2, writes.data(), 0, nullptr);
    for (int n = 0; n < 2; ++n) {
        auto material = make(0x5341474532000004 + n, SAGE2_ASSET_MATERIAL, sizeof(GpuMaterial));
        if (!material) return std::unexpected(material.error());
        auto payload = std::make_shared<GpuMaterial>(); payload->texture = *th; payload->shader = *sh;
        payload->tint = n == 0 ? std::array<float,4>{1,1,1,1} : std::array<float,4>{.03f,.03f,.03f,1};
        (*assets.materials.edit(*material))->gpu = std::move(payload);
        auto entity = scene.create(); if (!entity) return std::unexpected(entity.error()); s.owned_entities.push_back(*entity);
        auto transform = identity_transform; transform.position.z = n == 0 ? .75f : .25f;
        (void)scene.set_transform(*entity, transform); (void)scene.set_renderable(*entity, {*mh, *material});
    }
    return {};
}
Result<void> Renderer::pipeline(Assets& assets) {
    auto& s = *state_;
    const auto record = assets.shaders.get(s.shader_handle); if (!record || !(*record)->gpu) return std::unexpected(SAGE2_ERROR_HANDLE);
    auto& shader = *(*record)->gpu;
    if (shader.pipeline && s.pipeline_format == s.format) return {};
    if (shader.pipeline) { s.d.vkDestroyPipeline(s.device, shader.pipeline, nullptr); shader.pipeline = {}; }
    std::array<VkShaderModule, 2> modules{};
    VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    module.codeSize = sizeof(triangle_vertex); module.pCode = triangle_vertex;
    VK_TRY(s.d.vkCreateShaderModule(s.device, &module, nullptr, &modules[0]));
    module.codeSize = sizeof(triangle_fragment); module.pCode = triangle_fragment;
    const auto created = s.d.vkCreateShaderModule(s.device, &module, nullptr, &modules[1]);
    if (created != VK_SUCCESS) { s.d.vkDestroyShaderModule(s.device, modules[0], nullptr); return s.fail("fragment shader module", created); }
    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    for (int n=0;n<2;++n) { stages[n].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stages[n].module = modules[n]; }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].pName = triangle_vertex_entry;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].pName = triangle_fragment_entry;
    VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 3> attributes{{{0,0,VK_FORMAT_R32G32_SFLOAT,offsetof(Vertex,position)},
        {1,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Vertex,color)}, {2,0,VK_FORMAT_R32G32_SFLOAT,offsetof(Vertex,uv)}}};
    VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vertex.vertexBindingDescriptionCount = 1; vertex.pVertexBindingDescriptions = &binding; vertex.vertexAttributeDescriptionCount = 3; vertex.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; raster.polygonMode = VK_POLYGON_MODE_FILL; raster.cullMode = VK_CULL_MODE_NONE; raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO}; depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE; depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    VkPipelineColorBlendAttachmentState color{}; color.colorWriteMask = 15;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; blend.attachmentCount = 1; blend.pAttachments = &color;
    const std::array<VkDynamicState, 2> dynamics{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; dynamic.dynamicStateCount = 2; dynamic.pDynamicStates = dynamics.data();
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO}; rendering.colorAttachmentCount = 1; rendering.pColorAttachmentFormats = &s.format; rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; pipeline.pNext = &rendering;
    pipeline.stageCount = 2; pipeline.pStages = stages.data(); pipeline.pVertexInputState = &vertex; pipeline.pInputAssemblyState = &assembly;
    pipeline.pViewportState = &viewport; pipeline.pRasterizationState = &raster; pipeline.pMultisampleState = &samples;
    pipeline.pDepthStencilState = &depth; pipeline.pColorBlendState = &blend; pipeline.pDynamicState = &dynamic; pipeline.layout = s.pipeline_layout;
    const auto result = s.d.vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &shader.pipeline);
    for (auto value : modules) s.d.vkDestroyShaderModule(s.device, value, nullptr);
    if (result != VK_SUCCESS) return s.fail("dynamic rendering pipeline", result);
    s.pipeline_format = s.format; return {};
}
Result<void> Renderer::swapchain(std::uint32_t width, std::uint32_t height, Assets& assets) {
    auto& s = *state_;
    const auto waited = idle(); if (!waited) return waited;
    clear_swapchain();
    VkSurfaceCapabilitiesKHR caps{};
    auto result = s.i.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s.physical, s.surface, &caps);
    if (result == VK_ERROR_SURFACE_LOST_KHR) return s.fail("surface capabilities lost", result, SAGE2_GRAPHICS_SURFACE_LOST);
    if (result != VK_SUCCESS) return s.fail("surface capabilities", result);
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) return s.fail("Swapchain readback capability required", VK_ERROR_FEATURE_NOT_PRESENT, SAGE2_GRAPHICS_UNSUPPORTED);
    s.extent = caps.currentExtent.width != UINT32_MAX ? caps.currentExtent : VkExtent2D{
        std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width), std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height)};
    if (!s.extent.width || !s.extent.height) return {};
    if (std::uint64_t{s.extent.width} * s.extent.height * 4 > UINT32_MAX) return s.fail("Readback extent exceeds ABI capacity", VK_ERROR_OUT_OF_DEVICE_MEMORY, SAGE2_ERROR_CAPACITY);
    std::uint32_t count{}; VK_TRY(s.i.vkGetPhysicalDeviceSurfaceFormatsKHR(s.physical, s.surface, &count, nullptr));
    std::vector<VkSurfaceFormatKHR> formats(count); VK_TRY(s.i.vkGetPhysicalDeviceSurfaceFormatsKHR(s.physical, s.surface, &count, formats.data()));
    auto selected = std::find_if(formats.begin(), formats.end(), [](const auto& value) { return value.format == VK_FORMAT_B8G8R8A8_SRGB && value.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR; });
    if (selected == formats.end()) selected = std::find_if(formats.begin(), formats.end(), [](const auto& value) { return value.format == VK_FORMAT_R8G8B8A8_SRGB || value.format == VK_FORMAT_R8G8B8A8_UNORM || value.format == VK_FORMAT_B8G8R8A8_UNORM; });
    if (selected == formats.end()) return s.fail("RGBA8/BGRA8 surface format required", VK_ERROR_FORMAT_NOT_SUPPORTED, SAGE2_GRAPHICS_UNSUPPORTED);
    s.format = selected->format;
    VkSwapchainCreateInfoKHR create{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR}; create.surface = s.surface;
    create.minImageCount = caps.minImageCount + 1; if (caps.maxImageCount) create.minImageCount = std::min(create.minImageCount, caps.maxImageCount);
    create.imageFormat = s.format; create.imageColorSpace = selected->colorSpace; create.imageExtent = s.extent; create.imageArrayLayers = 1;
    create.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT; create.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    create.preTransform = caps.currentTransform; create.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & create.compositeAlpha)) create.compositeAlpha = static_cast<VkCompositeAlphaFlagBitsKHR>(caps.supportedCompositeAlpha & (~caps.supportedCompositeAlpha + 1));
    create.presentMode = VK_PRESENT_MODE_FIFO_KHR; create.clipped = VK_TRUE;
    VK_TRY(s.d.vkCreateSwapchainKHR(s.device, &create, nullptr, &s.chain));
    VK_TRY(s.d.vkGetSwapchainImagesKHR(s.device, s.chain, &count, nullptr)); s.images.resize(count);
    VK_TRY(s.d.vkGetSwapchainImagesKHR(s.device, s.chain, &count, s.images.data()));
    s.initialized.assign(count, false);
    for (auto image : s.images) {
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; view.image = image; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = s.format; view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView value{}; VK_TRY(s.d.vkCreateImageView(s.device, &view, nullptr, &value)); s.views.push_back(value);
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VkSemaphore ready{};
        VK_TRY(s.d.vkCreateSemaphore(s.device, &semaphore, nullptr, &ready)); s.ready.push_back(ready);
    }
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; image.imageType = VK_IMAGE_TYPE_2D; image.format = VK_FORMAT_D32_SFLOAT;
    image.extent = {s.extent.width, s.extent.height, 1}; image.mipLevels = image.arrayLayers = 1; image.samples = VK_SAMPLE_COUNT_1_BIT; image.tiling = VK_IMAGE_TILING_OPTIMAL; image.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    VmaAllocationCreateInfo memory{}; memory.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VK_TRY(vmaCreateImage(s.allocator, &image, &memory, &s.depth, &s.depth_memory, nullptr));
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; view.image = s.depth; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = image.format; view.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    VK_TRY(s.d.vkCreateImageView(s.device, &view, nullptr, &s.depth_view));
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; buffer.size = std::uint64_t{s.extent.width} * s.extent.height * 4; buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    memory.usage = VMA_MEMORY_USAGE_AUTO; memory.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo mapped{}; VK_TRY(vmaCreateBuffer(s.allocator, &buffer, &memory, &s.readback, &s.readback_memory, &mapped)); s.mapped_readback = mapped.pMappedData;
    const auto built = pipeline(assets); if (!built) return built;
    ++s.stats.swapchain_rebuilds; s.dirty = false; return {};
}
Result<Sage2GraphicsFrame> Renderer::draw(Assets& assets, Scene& scene, std::uint32_t width, std::uint32_t height, bool capture) {
    auto& s = *state_;
    if (!s.surface || !s.device || s.lost) return std::unexpected(SAGE2_GRAPHICS_STATE);
    Sage2GraphicsFrame frame{}; frame.frame_index = s.stats.frames;
    if (!width || !height) { frame.skipped = 1; return frame; }
    if (!s.chain || s.dirty || s.extent.width != width || s.extent.height != height) {
        const auto rebuilt = swapchain(width, height, assets); if (!rebuilt) return std::unexpected(rebuilt.error());
    }
    if (!s.chain || !s.extent.width || !s.extent.height) { frame.skipped = 1; return frame; }
    VK_TRY(s.d.vkWaitForFences(s.device, 1, &s.fence, VK_TRUE, UINT64_MAX));
    std::uint32_t index{};
    auto result = s.d.vkAcquireNextImageKHR(s.device, s.chain, UINT64_MAX, s.acquired, VK_NULL_HANDLE, &index);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) { s.dirty = true; frame.skipped = 1; return frame; }
    if (result == VK_ERROR_SURFACE_LOST_KHR) return s.fail("acquire surface lost", result, SAGE2_GRAPHICS_SURFACE_LOST);
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) return s.fail("acquire image", result);
    if (result == VK_SUBOPTIMAL_KHR) s.dirty = true;
    VK_TRY(s.d.vkResetCommandBuffer(s.command, 0));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_TRY(s.d.vkBeginCommandBuffer(s.command, &begin));
    const std::array<VkImageMemoryBarrier2, 2> initial{{image_barrier(s.images[index], VK_IMAGE_ASPECT_COLOR_BIT,
        s.initialized[index] ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT),
        image_barrier(s.depth, VK_IMAGE_ASPECT_DEPTH_BIT, s.depth_initialized ? VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, s.depth_initialized ? VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT : VK_PIPELINE_STAGE_2_NONE,
        s.depth_initialized ? VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : 0,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)}};
    barriers(s, initial);
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}; color.imageView = s.views[index]; color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; color.storeOp = VK_ATTACHMENT_STORE_OP_STORE; color.clearValue.color = {{.018f, .032f, .065f, 1}};
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}; depth.imageView = s.depth_view; depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; depth.clearValue.depthStencil = {0,0};
    VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO}; rendering.renderArea.extent = s.extent; rendering.layerCount = 1; rendering.colorAttachmentCount = 1; rendering.pColorAttachments = &color; rendering.pDepthAttachment = &depth;
    s.d.vkCmdBeginRendering(s.command, &rendering);
    const VkViewport viewport{0, 0, float(s.extent.width), float(s.extent.height), 0, 1}; const VkRect2D scissor{{0,0}, s.extent};
    s.d.vkCmdSetViewport(s.command, 0, 1, &viewport); s.d.vkCmdSetScissor(s.command, 0, 1, &scissor);
    // Extraction is a direct EnTT view. Each draw resolves only typed array
    // slots, never GUID hashes or strings. Draw near first, far last to prove Z.
    auto view = scene.registry().view<Transform, Renderable>();
    std::vector<Sage2Entity> draw_list; for (auto entity : view) draw_list.push_back(entity);
    std::sort(draw_list.begin(), draw_list.end(), [&](auto a, auto b) { return view.get<Transform>(a).position.z > view.get<Transform>(b).position.z; });
    for (auto entity : draw_list) {
        const auto& binding = view.get<Renderable>(entity); const auto& transform = view.get<Transform>(entity);
        const auto mesh = assets.meshes.get(binding.mesh); const auto material = assets.materials.get(binding.material);
        if (!mesh || !material || !(*mesh)->gpu || !(*material)->gpu) continue;
        const auto texture = assets.textures.get((*material)->gpu->texture); const auto shader = assets.shaders.get((*material)->gpu->shader);
        if (!texture || !shader || !(*texture)->gpu || !(*shader)->gpu || !(*shader)->gpu->pipeline) continue;
        Push push{}; push.offset[0] = transform.position.x; push.offset[1] = transform.position.y; push.depth = transform.position.z;
        push.texture = (*texture)->gpu->descriptor_index; push.scale[0] = transform.scale.x; push.scale[1] = transform.scale.y;
        std::copy((*material)->gpu->tint.begin(), (*material)->gpu->tint.end(), push.tint);
        s.d.vkCmdBindPipeline(s.command, VK_PIPELINE_BIND_POINT_GRAPHICS, (*shader)->gpu->pipeline);
        s.d.vkCmdBindDescriptorSets(s.command, VK_PIPELINE_BIND_POINT_GRAPHICS, s.pipeline_layout, 0, 1, &s.descriptor_set, 0, nullptr);
        s.d.vkCmdPushConstants(s.command, s.pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
        const VkDeviceSize offset{}; s.d.vkCmdBindVertexBuffers(s.command, 0, 1, &(*mesh)->gpu->buffer, &offset);
        s.d.vkCmdDraw(s.command, 3, 1, 0, 0); ++frame.draw_count;
    }
    s.d.vkCmdEndRendering(s.command);
    auto barrier = image_barrier(s.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        capture ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        capture ? VK_PIPELINE_STAGE_2_COPY_BIT : VK_PIPELINE_STAGE_2_NONE, capture ? VK_ACCESS_2_TRANSFER_READ_BIT : 0);
    barriers(s, {&barrier, 1});
    if (capture) {
        VkBufferImageCopy copy{}; copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; copy.imageExtent = {s.extent.width,s.extent.height,1};
        s.d.vkCmdCopyImageToBuffer(s.command, s.images[index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.readback, 1, &copy);
        VkBufferMemoryBarrier2 buffer{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2}; buffer.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT; buffer.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        buffer.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT; buffer.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT; buffer.srcQueueFamilyIndex = buffer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        buffer.buffer = s.readback; buffer.size = VK_WHOLE_SIZE;
        VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dependency.bufferMemoryBarrierCount = 1; dependency.pBufferMemoryBarriers = &buffer; s.d.vkCmdPipelineBarrier2(s.command, &dependency);
        barrier = image_barrier(s.images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_NONE, 0); barriers(s, {&barrier, 1});
    }
    VK_TRY(s.d.vkEndCommandBuffer(s.command));
    VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}; wait.semaphore = s.acquired; wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}; signal.semaphore = s.ready[index]; signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkCommandBufferSubmitInfo command{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}; command.commandBuffer = s.command;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2}; submit.waitSemaphoreInfoCount = 1; submit.pWaitSemaphoreInfos = &wait;
    submit.signalSemaphoreInfoCount = 1; submit.pSignalSemaphoreInfos = &signal; submit.commandBufferInfoCount = 1; submit.pCommandBufferInfos = &command;
    VK_TRY(s.d.vkResetFences(s.device, 1, &s.fence));
    result = s.d.vkQueueSubmit2(s.queue, 1, &submit, s.fence);
    if (result != VK_SUCCESS) { s.lost = true; return s.fail("vkQueueSubmit2", result); }
    s.initialized[index] = s.depth_initialized = true;
    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR}; present.waitSemaphoreCount = 1; present.pWaitSemaphores = &s.ready[index];
    present.swapchainCount = 1; present.pSwapchains = &s.chain; present.pImageIndices = &index;
    result = s.d.vkQueuePresentKHR(s.queue, &present);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) s.dirty = true;
    else if (result == VK_ERROR_SURFACE_LOST_KHR) return s.fail("present surface lost", result, SAGE2_GRAPHICS_SURFACE_LOST);
    else if (result != VK_SUCCESS) return s.fail("present", result);
    ++s.stats.frames; s.stats.draw_calls += frame.draw_count;
    frame.frame_index = s.stats.frames; frame.width = s.extent.width; frame.height = s.extent.height;
    if (capture) {
        VK_TRY(s.d.vkWaitForFences(s.device, 1, &s.fence, VK_TRUE, UINT64_MAX)); VK_TRY(vmaInvalidateAllocation(s.allocator, s.readback_memory, 0, VK_WHOLE_SIZE));
        frame.captured_bytes = frame.width * frame.height * 4; s.pixels.resize(frame.captured_bytes);
        std::memcpy(s.pixels.data(), s.mapped_readback, s.pixels.size());
        if (s.format == VK_FORMAT_B8G8R8A8_SRGB || s.format == VK_FORMAT_B8G8R8A8_UNORM)
            for (std::size_t n = 0; n < s.pixels.size(); n += 4) std::swap(s.pixels[n], s.pixels[n+2]);
    }
    return frame;
}
void Renderer::release_demo(Assets& assets, Scene& scene) {
    (void)idle();
    for (auto entity : state_->owned_entities) (void)scene.destroy(entity);
    for (auto handle : state_->owned_assets) (void)assets.erase(handle);
    state_->owned_entities.clear(); state_->owned_assets.clear();
}
Sage2GraphicsInfo Renderer::info() const {
    auto& s = *state_; auto result = s.stats;
    result.instance = reinterpret_cast<std::uintptr_t>(s.instance);
    result.validation_errors = s.errors.load(); result.validation_warnings = s.warnings.load();
    if (s.allocator) { VmaTotalStatistics statistics{}; vmaCalculateStatistics(s.allocator, &statistics); result.vma_bytes = statistics.total.statistics.allocationBytes; }
    { const std::lock_guard lock{s.diagnostic_mutex}; std::snprintf(result.diagnostic, sizeof(result.diagnostic), "%s", s.diagnostic.c_str()); }
    return result;
}
const std::vector<std::uint8_t>& Renderer::pixels() const { return state_->pixels; }
#undef VK_TRY
} // namespace sage2
