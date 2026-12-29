// SPDX-License-Identifier: Apache-2.0
// M9: shaders/world_fields.slangh and engine/src/world/weather.cpp hold the same wind function twice.
// This runs the compiled shader on the GPU and compares it with the C++ one, point by point.
#include "world/weather.hpp"
#include "vk_validation.hpp"
#include <volk.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <vector>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {
struct ParityIn { float p[4], wind[4], drift[4]; };
constexpr std::uint32_t kCount = 65536;

PFN_vkGetInstanceProcAddr load() {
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
#define VK(expr) CHECK((expr) == VK_SUCCESS)
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 2);
    std::ifstream file{argv[1], std::ios::binary};
    const std::vector<char> code{std::istreambuf_iterator<char>{file}, {}};
    CHECK(!code.empty() && code.size() % 4 == 0);
    std::vector<std::uint32_t> words(code.size() / 4);
    std::memcpy(words.data(), code.data(), code.size());

    volkInitializeCustom(load());
    std::uint32_t n = 0;
    VK(vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr));
    std::vector<VkExtensionProperties> have(n);
    VK(vkEnumerateInstanceExtensionProperties(nullptr, &n, have.data()));
    const char* portability = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
    bool enumerate = false;
    for (const auto& e : have) enumerate |= std::strcmp(e.extensionName, portability) == 0;
    VkApplicationInfo app{}; app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO; app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{}; ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO; ici.pApplicationInfo = &app;
    std::vector<const char*> extensions;
    if (enumerate) { ici.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR; extensions.push_back(portability); }
    sage2::test::Validation validation;
    validation.ask(ici, extensions);
    VkInstance instance{};
    VK(vkCreateInstance(&ici, nullptr, &instance));
    volkLoadInstance(instance);
    validation.listen(instance);
    n = 0;
    VK(vkEnumeratePhysicalDevices(instance, &n, nullptr));
    CHECK(n > 0);
    std::vector<VkPhysicalDevice> all(n);
    VK(vkEnumeratePhysicalDevices(instance, &n, all.data()));
    const VkPhysicalDevice gpu = all[0];
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, families.data());
    std::uint32_t family = 0;
    while (family < n && !(families[family].queueFlags & VK_QUEUE_COMPUTE_BIT)) ++family;
    CHECK(family < n);
    VK(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, nullptr));
    have.resize(n);
    VK(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, have.data()));
    const char* subset = "VK_KHR_portability_subset";
    bool partial = false;
    for (const auto& e : have) partial |= std::strcmp(e.extensionName, subset) == 0;
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo qci{}; qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO; qci.queueFamilyIndex = family; qci.queueCount = 1; qci.pQueuePriorities = &priority;
    VkDeviceCreateInfo dci{}; dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO; dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    if (partial) { dci.enabledExtensionCount = 1; dci.ppEnabledExtensionNames = &subset; }
    VkDevice device{};
    VK(vkCreateDevice(gpu, &dci, nullptr, &device));
    volkLoadDevice(device);
    validation.prove(gpu, device, family);
    VkQueue queue{};
    vkGetDeviceQueue(device, family, 0, &queue);

    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
    VkBuffer buffers[2]{}; VkDeviceMemory blocks[2]{}; void* mapped[2]{};
    const VkDeviceSize sizes[2] = {kCount * sizeof(ParityIn), kCount * 16};
    for (int i = 0; i < 2; ++i) {
        VkBufferCreateInfo bci{}; bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bci.size = sizes[i]; bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        VK(vkCreateBuffer(device, &bci, nullptr, &buffers[i]));
        VkMemoryRequirements need{};
        vkGetBufferMemoryRequirements(device, buffers[i], &need);
        constexpr VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        std::uint32_t type = 0;
        while (type < memory.memoryTypeCount && !((need.memoryTypeBits >> type & 1u) && (memory.memoryTypes[type].propertyFlags & want) == want)) ++type;
        CHECK(type < memory.memoryTypeCount);
        VkMemoryAllocateInfo mai{}; mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO; mai.allocationSize = need.size; mai.memoryTypeIndex = type;
        VK(vkAllocateMemory(device, &mai, nullptr, &blocks[i]));
        VK(vkBindBufferMemory(device, buffers[i], blocks[i], 0));
        VK(vkMapMemory(device, blocks[i], 0, VK_WHOLE_SIZE, 0, &mapped[i]));
    }

    std::mt19937 random{17};
    const auto between = [&](float lo, float hi) { return std::uniform_real_distribution<float>{lo, hi}(random); };
    std::vector<ParityIn> in(kCount);
    for (auto& q : in) q = {{between(-900, 5000), between(-100, 4400), between(-900, 5000), between(-5, 400)},
                            {between(-40, 40), between(-40, 40), between(0, 1), between(0, 1)},
                            {between(0, 4096), between(0, 4096), between(0, 4096), 0}};
    std::memcpy(mapped[0], in.data(), sizes[0]);
    std::memset(mapped[1], 0xFF, sizes[1]);

    VkDescriptorSetLayoutBinding b[2]{};
    for (std::uint32_t i = 0; i < 2; ++i) b[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo lci{}; lci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO; lci.bindingCount = 2; lci.pBindings = b;
    VkDescriptorSetLayout layout{};
    VK(vkCreateDescriptorSetLayout(device, &lci, nullptr, &layout));
    const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
    VkDescriptorPoolCreateInfo pci{}; pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO; pci.maxSets = 1; pci.poolSizeCount = 1; pci.pPoolSizes = &ps;
    VkDescriptorPool pool{};
    VK(vkCreateDescriptorPool(device, &pci, nullptr, &pool));
    VkDescriptorSetAllocateInfo sai{}; sai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO; sai.descriptorPool = pool; sai.descriptorSetCount = 1; sai.pSetLayouts = &layout;
    VkDescriptorSet set{};
    VK(vkAllocateDescriptorSets(device, &sai, &set));
    VkDescriptorBufferInfo info[2] = {{buffers[0], 0, VK_WHOLE_SIZE}, {buffers[1], 0, VK_WHOLE_SIZE}};
    VkWriteDescriptorSet writes[2]{};
    for (std::uint32_t i = 0; i < 2; ++i) writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &info[i], nullptr};
    vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
    VkPipelineLayoutCreateInfo plci{}; plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO; plci.setLayoutCount = 1; plci.pSetLayouts = &layout;
    VkPipelineLayout pipeline_layout{};
    VK(vkCreatePipelineLayout(device, &plci, nullptr, &pipeline_layout));
    VkShaderModuleCreateInfo mci{}; mci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO; mci.codeSize = code.size(); mci.pCode = words.data();
    VkShaderModule module{};
    VK(vkCreateShaderModule(device, &mci, nullptr, &module));
    VkComputePipelineCreateInfo cci{}; cci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO; cci.layout = pipeline_layout;
    cci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "field_parity_main", nullptr};
    VkPipeline pipeline{};
    VK(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cci, nullptr, &pipeline));

    VkCommandPoolCreateInfo cpci{}; cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO; cpci.queueFamilyIndex = family;
    VkCommandPool commands{};
    VK(vkCreateCommandPool(device, &cpci, nullptr, &commands));
    VkCommandBufferAllocateInfo cai{}; cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO; cai.commandPool = commands; cai.commandBufferCount = 1;
    VkCommandBuffer cmd{};
    VK(vkAllocateCommandBuffers(device, &cai, &cmd));
    VkCommandBufferBeginInfo begin{}; begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    VK(vkBeginCommandBuffer(cmd, &begin));
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout, 0, 1, &set, 0, nullptr);
    vkCmdDispatch(cmd, kCount / 64, 1, 1);
    VkMemoryBarrier barrier{}; barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER; barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
    VK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit{}; submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; submit.commandBufferCount = 1; submit.pCommandBuffers = &cmd;
    VK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
    VK(vkQueueWaitIdle(queue));

    const auto* out = static_cast<const float*>(mapped[1]);
    double worst = 0.0, sum = 0.0;
    for (std::uint32_t i = 0; i < kCount; ++i) {
        const auto& q = in[i];
        const auto v = sage2::world::wind_at({q.wind[0], q.wind[1], q.wind[2], q.wind[3], q.drift[0], q.drift[1], q.drift[2]}, {q.p[0], q.p[1], q.p[2]}, q.p[3]);
        const float* g = out + std::size_t{i} * 4;
        const double error = std::max({std::abs(double{v.x} - double{g[0]}), std::abs(double{v.y} - double{g[1]}), std::abs(double{v.z} - double{g[2]})});
        CHECK(error == error);
        worst = std::max(worst, error); sum += error;
    }
    std::printf("wind on GPU and CPU: %u points, mean difference %.6f m/s, largest %.6f m/s at up to 57 m/s\n", kCount, sum / kCount, worst);
    CHECK(worst < 0.02 && sum / kCount < 0.001);

    vkDestroyCommandPool(device, commands, nullptr); vkDestroyPipeline(device, pipeline, nullptr); vkDestroyShaderModule(device, module, nullptr);
    vkDestroyPipelineLayout(device, pipeline_layout, nullptr); vkDestroyDescriptorPool(device, pool, nullptr); vkDestroyDescriptorSetLayout(device, layout, nullptr);
    for (int i = 0; i < 2; ++i) { vkDestroyBuffer(device, buffers[i], nullptr); vkFreeMemory(device, blocks[i], nullptr); }
    vkDestroyDevice(device, nullptr);
    validation.close(instance);
    vkDestroyInstance(instance, nullptr);
    validation.passed();
}
