// SPDX-License-Identifier: Apache-2.0
// M9 fog volume on the GPU against exact transmission: empty air, the same air everywhere, a slab between two
// depths, and a thin level bank, still and moving. The shaders are the game's own, with the shapes as their air.
#include "render/volume_fog.hpp"
#include "vk_validation.hpp"
#include <volk.h>
#include <array>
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
using namespace sage2;
using namespace sage2::render;

namespace {
constexpr std::uint32_t kAsked = 16384;
constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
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

struct Shape { const char* name; float kind, from, to, extinction, climb; bool turning; }; // climb = m/s
struct Tally { std::uint32_t taken, found, missed; };
struct Outcome { double worst{}, mean{}, light{}, wrong{}; Tally tally{}; std::vector<double> through; };

// Optical depth from the eye to `depth` along the ray through (u, v), worked out by hand.
double exact(const Shape& s, const FogView& v, double u, double w, double depth) {
    const double x = (u * 2 - 1) * v.tan_x, y = (w * 2 - 1) * v.tan_y;
    const double ray[3] = {v.forward.x + v.right.x * x - v.up.x * y, v.forward.y + v.right.y * x - v.up.y * y, v.forward.z + v.right.z * x - v.up.z * y};
    double a = 0, b = depth;
    if (s.kind == 0) return 0;
    if (s.kind == 2) { a = double{s.from}; b = std::min(b, double{s.to}); }
    if (s.kind == 3) {
        const double p = (double{s.from} - double{v.eye.y}) / ray[1], q = (double{s.to} - double{v.eye.y}) / ray[1];
        a = std::max(a, std::min(p, q)); b = std::min(b, std::max(p, q));
    }
    return std::max(b - a, 0.0) * std::sqrt(ray[0] * ray[0] + ray[1] * ray[1] + ray[2] * ray[2]) * double{s.extinction};
}
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 4);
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
    const auto type_for = [&](std::uint32_t bits, VkMemoryPropertyFlags want) {
        std::uint32_t t = 0;
        while (t < memory.memoryTypeCount && !((bits >> t & 1u) && (memory.memoryTypes[t].propertyFlags & want) == want)) ++t;
        CHECK(t < memory.memoryTypeCount);
        return t;
    };
    const auto allocate = [&](const VkMemoryRequirements& need, VkMemoryPropertyFlags want) {
        VkMemoryAllocateInfo mai{}; mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO; mai.allocationSize = need.size; mai.memoryTypeIndex = type_for(need.memoryTypeBits, want);
        VkDeviceMemory block{};
        VK(vkAllocateMemory(device, &mai, nullptr, &block));
        return block;
    };
    // Uniforms, questions, answers, tally.
    VkBuffer buffers[4]{}; VkDeviceMemory blocks[4]{}; void* mapped[4]{};
    const VkDeviceSize sizes[4] = {sizeof(FogUniforms), kAsked * 16, kAsked * 16, 16};
    for (int i = 0; i < 4; ++i) {
        VkBufferCreateInfo bci{}; bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bci.size = sizes[i]; bci.usage = i ? VK_BUFFER_USAGE_STORAGE_BUFFER_BIT : VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        VK(vkCreateBuffer(device, &bci, nullptr, &buffers[i]));
        VkMemoryRequirements need{};
        vkGetBufferMemoryRequirements(device, buffers[i], &need);
        blocks[i] = allocate(need, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VK(vkBindBufferMemory(device, buffers[i], blocks[i], 0));
        VK(vkMapMemory(device, blocks[i], 0, VK_WHOLE_SIZE, 0, &mapped[i]));
    }
    VkImage images[3]{}; VkDeviceMemory image_blocks[3]{}; VkImageView views[3]{}; // cells a, cells b, sums; always in the general layout here
    for (int i = 0; i < 3; ++i) {
        VkImageCreateInfo ci{}; ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO; ci.imageType = VK_IMAGE_TYPE_3D; ci.format = kFormat; ci.extent = {kFogWide, kFogHigh, kFogDeep};
        ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        VK(vkCreateImage(device, &ci, nullptr, &images[i]));
        VkMemoryRequirements need{};
        vkGetImageMemoryRequirements(device, images[i], &need);
        image_blocks[i] = allocate(need, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VK(vkBindImageMemory(device, images[i], image_blocks[i], 0));
        VkImageViewCreateInfo vi{}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO; vi.image = images[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_3D; vi.format = kFormat;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK(vkCreateImageView(device, &vi, nullptr, &views[i]));
    }
    VkSamplerCreateInfo sci{}; sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO; sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler{};
    VK(vkCreateSampler(device, &sci, nullptr, &sampler));

    constexpr VkDescriptorType kinds[9] = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                                           VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
    VkDescriptorSetLayoutBinding b[9]{};
    for (std::uint32_t i = 0; i < 9; ++i) b[i] = {i, kinds[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo lci{}; lci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO; lci.bindingCount = 9; lci.pBindings = b;
    VkDescriptorSetLayout layout{};
    VK(vkCreateDescriptorSetLayout(device, &lci, nullptr, &layout));
    const VkDescriptorPoolSize ps[5] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4}, {VK_DESCRIPTOR_TYPE_SAMPLER, 4}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 8}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 8}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 12}};
    VkDescriptorPoolCreateInfo pci{}; pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO; pci.maxSets = 4; pci.poolSizeCount = 5; pci.pPoolSizes = ps;
    VkDescriptorPool pool{};
    VK(vkCreateDescriptorPool(device, &pci, nullptr, &pool));
    // Sets 0 and 1 write cells a and b; 2 and 3 only add up or answer questions: `cells` is what those entries read.
    const VkDescriptorSetLayout four[4] = {layout, layout, layout, layout};
    VkDescriptorSetAllocateInfo sai{}; sai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO; sai.descriptorPool = pool; sai.descriptorSetCount = 4; sai.pSetLayouts = four;
    VkDescriptorSet sets[4]{};
    VK(vkAllocateDescriptorSets(device, &sai, sets));
    constexpr auto general = VK_IMAGE_LAYOUT_GENERAL;
    for (int s = 0; s < 4; ++s) {
        const int now = s & 1;
        const VkDescriptorImageInfo pictures[9] = {{}, {sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}, {VK_NULL_HANDLE, views[1 - now], general}, {VK_NULL_HANDLE, views[now], general},
                                                   {VK_NULL_HANDLE, s < 2 ? views[now] : views[2], general}, {VK_NULL_HANDLE, views[2], general}, {}, {}, {}};
        const VkDescriptorBufferInfo data[9] = {{buffers[0], 0, VK_WHOLE_SIZE}, {}, {}, {}, {}, {}, {buffers[1], 0, VK_WHOLE_SIZE}, {buffers[2], 0, VK_WHOLE_SIZE}, {buffers[3], 0, VK_WHOLE_SIZE}};
        VkWriteDescriptorSet w[9]{};
        for (std::uint32_t i = 0; i < 9; ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets[s], i, 0, 1, kinds[i], &pictures[i], &data[i], nullptr};
        vkUpdateDescriptorSets(device, 9, w, 0, nullptr);
    }
    VkPipelineLayoutCreateInfo plci{}; plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO; plci.setLayoutCount = 1; plci.pSetLayouts = &layout;
    VkPipelineLayout pipeline_layout{};
    VK(vkCreatePipelineLayout(device, &plci, nullptr, &pipeline_layout));
    VkPipeline pipelines[3]{};
    const char* entries[3] = {"fog_scatter_main", "fog_integrate_main", "fog_ask_main"};
    for (int i = 0; i < 3; ++i) {
        std::ifstream file{argv[i + 1], std::ios::binary};
        const std::vector<char> code{std::istreambuf_iterator<char>{file}, {}};
        CHECK(!code.empty() && code.size() % 4 == 0);
        std::vector<std::uint32_t> words(code.size() / 4);
        std::memcpy(words.data(), code.data(), code.size());
        VkShaderModuleCreateInfo mci{}; mci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO; mci.codeSize = code.size(); mci.pCode = words.data();
        VkShaderModule module{};
        VK(vkCreateShaderModule(device, &mci, nullptr, &module));
        VkComputePipelineCreateInfo cci{}; cci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO; cci.layout = pipeline_layout;
        cci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, entries[i], nullptr};
        VK(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cci, nullptr, &pipelines[i]));
        vkDestroyShaderModule(device, module, nullptr);
    }
    VkCommandPoolCreateInfo cpci{}; cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO; cpci.queueFamilyIndex = family; cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool commands{};
    VK(vkCreateCommandPool(device, &cpci, nullptr, &commands));
    VkCommandBufferAllocateInfo cai{}; cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO; cai.commandPool = commands; cai.commandBufferCount = 1;
    VkCommandBuffer cmd{};
    VK(vkAllocateCommandBuffers(device, &cai, &cmd));

    std::mt19937 random{23};
    const auto between = [&](float lo, float hi) { return std::uniform_real_distribution<float>{lo, hi}(random); };
    std::vector<std::array<float, 4>> asked(kAsked);
    for (auto& q : asked) q = {between(0.01f, 0.99f), between(0.01f, 0.99f), std::exp(between(std::log(0.2f), std::log(kFogEnd))), 0.0f};
    std::memcpy(mapped[1], asked.data(), sizes[1]);

    bool laid_out = false;
    const auto run = [&](Shape shape, int frames, bool skipping) {
        FogView was{};
        Outcome out;
        FogView view{};
        for (int f = 0; f < frames; ++f) {
            const float t = static_cast<float>(f) / 60.0f;
            view = fog_view({shape.turning ? 5.0f * t : 0.0f, 10.0f, 0.0f}, shape.turning ? 30.0f * t : 0.0f, -18.0f, 62.0f * math::kDegToRad, 16.0f / 9.0f); // walking and turning
            if (f) { shape.from += shape.climb / 60.0f; shape.to += shape.climb / 60.0f; }
            FogUniforms u{};
            fog_look(u, view, was, {}, static_cast<std::uint32_t>(f), static_cast<std::uint64_t>(f));
            was = view;
            u.fixture[0] = shape.kind; u.fixture[1] = shape.from; u.fixture[2] = shape.to; u.fixture[3] = shape.extinction;
            u.mist[3] = skipping ? 1.0f : 0.0f;
            std::memcpy(mapped[0], &u, sizeof u);
            std::memset(mapped[3], 0, 16);
            VkCommandBufferBeginInfo begin{}; begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            VK(vkBeginCommandBuffer(cmd, &begin));
            if (!laid_out) {
                VkImageMemoryBarrier to[3]{};
                for (int i = 0; i < 3; ++i) to[i] = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_SHADER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, general, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, images[i], {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 3, to);
                laid_out = true;
            }
            const auto pass = [&](int p, int set, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
                VkMemoryBarrier mb{}; mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER; mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines[p]);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout, 0, 1, &sets[set], 0, nullptr);
                vkCmdDispatch(cmd, x, y, z);
            };
            pass(0, f & 1, kFogWide / 8, kFogHigh / 6, kFogDeep / 4);
            pass(1, f & 1, kFogWide / 8, kFogHigh / 6, 1);
            if (f == frames - 1) pass(2, 2, kAsked / 64, 1, 1);
            VkMemoryBarrier host{}; host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER; host.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr, 0, nullptr);
            VK(vkEndCommandBuffer(cmd));
            VkSubmitInfo submit{}; submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; submit.commandBufferCount = 1; submit.pCommandBuffers = &cmd;
            VK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
            VK(vkQueueWaitIdle(queue));
            Tally t2{};
            std::memcpy(&t2, mapped[3], sizeof t2);
            out.tally.taken = t2.taken; out.tally.found = t2.found; out.tally.missed += t2.missed; // misses count in every frame
        }
        const auto* a = static_cast<const float*>(mapped[2]);
        for (std::uint32_t i = 0; i < kAsked; ++i, a += 4) {
            const auto& q = asked[i];
            const double want = std::exp(-exact(shape, view, double{q[0]}, double{q[1]}, double{q[2]})), got = 1.0 - double{a[3]}, error = std::abs(got - want);
            CHECK(error == error);
            out.worst = std::max(out.worst, error); out.mean += error / kAsked; out.wrong += (error > 0.05 ? 1.0 : 0.0) / kAsked;
            out.light = std::max(out.light, std::abs(double{a[0]} - (1.0 - got))); // no light made or lost
            out.through.push_back(got);
        }
        constexpr double cells = double{kFogWide} * kFogHigh * kFogDeep;
        std::printf("%-22s %s transmission off by %.5f mean, %.5f worst, by over 0.05 at %.2f %%; light off by %.5f; samples %.1f %%, occupied %.1f %%, missed %u\n", shape.name, skipping ? "skipping" : "full    ",
                    out.mean, out.worst, 100.0 * out.wrong, out.light, 100.0 * out.tally.taken / cells, 100.0 * out.tally.found / cells, out.tally.missed);
        return out;
    };

    const auto empty = run({"empty", 0, 0, 0, 0, 0, false}, 20, false);
    CHECK(empty.worst == 0.0 && empty.light == 0.0 && empty.tally.found == 0);
    for (const float extinction : {0.002f, 0.02f, 0.2f}) {
        const auto r = run({"everywhere", 1, 0, 0, extinction, 0, false}, 20, false);
        CHECK(r.worst < 0.005 && r.light < 0.005);
        const auto moving = run({"everywhere, turning", 1, 0, 0, extinction, 0, true}, 40, false);
        CHECK(moving.worst < 0.005 && moving.light < 0.005);
    }
    const auto slab = run({"slab 20 to 60 m", 2, 20, 60, 0.03f, 0, false}, 64, false);
    CHECK(slab.mean < 0.002 && slab.worst < 0.03 && slab.light < 0.005);
    const Shape still{"bank 1 m", 3, 4, 5, 0.15f, 0, false}, moving{"bank 1 m, climbing", 3, 3, 4, 0.15f, 1.0f, true};
    const auto bank = run(still, 64, false), climbs = run(moving, 64, false);
    // Towards the horizon the bank ends within one column of cells, so its rim is soft where the exact one is sharp:
    // there the worst point says nothing, but few points may lie there, and light and loss must agree even so.
    CHECK(bank.mean < 0.01 && bank.wrong < 0.02 && bank.light < 0.005 && climbs.mean < 0.01 && climbs.wrong < 0.02 && climbs.light < 0.005);

    // Interval skipping is worth having at a quarter fewer samples, 0.01 of error at most and nothing missed.
    for (const auto& [shape, full] : {std::pair{still, &bank}, std::pair{moving, &climbs}}) {
        const auto r = run(shape, 64, true);
        double apart = 0.0;
        for (std::uint32_t i = 0; i < kAsked; ++i) apart = std::max(apart, std::abs(r.through[i] - full->through[i]));
        const double saved = 1.0 - double(r.tally.taken) / double(full->tally.taken);
        std::printf("%-22s skipping saves %.1f %% of the samples and changes transmission by %.6f at most\n", shape.name, 100.0 * saved, apart);
        CHECK(saved >= 0.25 && apart <= 0.01 && r.tally.missed == 0 && r.tally.found == full->tally.found);
    }

    for (auto p : pipelines) vkDestroyPipeline(device, p, nullptr);
    vkDestroyCommandPool(device, commands, nullptr); vkDestroyPipelineLayout(device, pipeline_layout, nullptr); vkDestroyDescriptorPool(device, pool, nullptr);
    vkDestroyDescriptorSetLayout(device, layout, nullptr); vkDestroySampler(device, sampler, nullptr);
    for (int i = 0; i < 3; ++i) { vkDestroyImageView(device, views[i], nullptr); vkDestroyImage(device, images[i], nullptr); vkFreeMemory(device, image_blocks[i], nullptr); }
    for (int i = 0; i < 4; ++i) { vkDestroyBuffer(device, buffers[i], nullptr); vkFreeMemory(device, blocks[i], nullptr); }
    vkDestroyDevice(device, nullptr);
    validation.close(instance);
    vkDestroyInstance(instance, nullptr);
    validation.passed();
}
