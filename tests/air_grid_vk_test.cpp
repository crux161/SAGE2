// SPDX-License-Identifier: Apache-2.0
// M9 air grid on the GPU against cases that can be worked out by hand: calm air, a blast in the open, wind against
// a house, and a body running through mist. The shaders are the game's own; only world and wind are replaced.
#include "render/air_grid.hpp"
#include "vk_validation.hpp"
#include <volk.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <vector>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif
using namespace sage2::render;

namespace {
constexpr int W = kAirWide, T = kAirTall;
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

struct Source { float place[4], velocity[4], effect[4]; };
struct Cell { float excess; std::uint32_t open; float kept; std::uint32_t solid; };
struct Scene {
    float wind[3]{}, floor{-1000.0f}, mist_height{5.0f};
    std::vector<std::array<float, 6>> boxes; // lower corner, upper corner
    std::function<std::vector<Source>(int)> sources = [](int) { return std::vector<Source>{}; };
    std::function<double(int)> eye = [](int) { return 0.0; }; // x of the camera
};
float half(std::uint16_t h) {
    const int e = h >> 10 & 31, m = h & 1023;
    const float v = e ? std::ldexp(1.0f + static_cast<float>(m) / 1024.0f, e - 15) : std::ldexp(static_cast<float>(m), -24);
    return h >> 15 ? -v : v;
}
struct Air { // what is left after the last frame
    std::vector<float> stir;  // difference from the wind on the lower faces, and mist
    std::vector<Cell> cells;
    AirCorner corner{};
    float wind[3]{};
    [[nodiscard]] static std::size_t at(int x, int y, int z) { return (static_cast<std::size_t>(z) * T + static_cast<std::size_t>(y)) * W + static_cast<std::size_t>(x); }
    [[nodiscard]] double v(int x, int y, int z, int a) const { return double{stir[at(x, y, z) * 4 + static_cast<std::size_t>(a)]} + double{wind[a]}; }
    [[nodiscard]] double mist(int x, int y, int z) const { return double{stir[at(x, y, z) * 4 + 3]}; }
    [[nodiscard]] bool solid(int x, int y, int z) const { return cells[at(x, y, z)].solid != 0; }
    [[nodiscard]] double gain(int x, int y, int z) const { return v(x + 1, y, z, 0) - v(x, y, z, 0) + v(x, y + 1, z, 1) - v(x, y, z, 1) + v(x, y, z + 1, 2) - v(x, y, z, 2); }
    [[nodiscard]] double spin(int x, int y, int z) const { return ((v(x, y, z, 0) - v(x, y, z - 1, 0)) - (v(x, y, z, 2) - v(x - 1, y, z, 2))) / kAirCell; } // about the vertical
};
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 5);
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
    // Uniforms, sources, cells, pressure, picture of the air.
    VkBuffer buffers[5]{}; VkDeviceMemory blocks[5]{}; void* mapped[5]{};
    const VkDeviceSize sizes[5] = {sizeof(AirUniforms), 64 * sizeof(Source), kAirCount * sizeof(Cell), kAirCount * 4, kAirCount * 8};
    static_assert(sizeof(Cell) == kAirCellBytes);
    for (int i = 0; i < 5; ++i) {
        VkBufferCreateInfo bci{}; bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bci.size = sizes[i]; bci.usage = i == 0 ? VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT : i == 4 ? VK_BUFFER_USAGE_TRANSFER_DST_BIT : VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        VK(vkCreateBuffer(device, &bci, nullptr, &buffers[i]));
        VkMemoryRequirements need{};
        vkGetBufferMemoryRequirements(device, buffers[i], &need);
        blocks[i] = allocate(need, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VK(vkBindBufferMemory(device, buffers[i], blocks[i], 0));
        VK(vkMapMemory(device, blocks[i], 0, VK_WHOLE_SIZE, 0, &mapped[i]));
    }
    VkImage images[3]{}; VkDeviceMemory image_blocks[3]{}; VkImageView views[3]{}; // state, moved, wind; always in the general layout here
    for (int i = 0; i < 3; ++i) {
        VkImageCreateInfo ci{}; ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO; ci.imageType = VK_IMAGE_TYPE_3D; ci.format = VK_FORMAT_R16G16B16A16_SFLOAT; ci.extent = {kAirWide, kAirTall, kAirWide};
        ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        VK(vkCreateImage(device, &ci, nullptr, &images[i]));
        VkMemoryRequirements need{};
        vkGetImageMemoryRequirements(device, images[i], &need);
        image_blocks[i] = allocate(need, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VK(vkBindImageMemory(device, images[i], image_blocks[i], 0));
        VkImageViewCreateInfo vi{}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO; vi.image = images[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_3D; vi.format = ci.format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK(vkCreateImageView(device, &vi, nullptr, &views[i]));
    }
    VkSamplerCreateInfo sci{}; sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO; sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler{};
    VK(vkCreateSampler(device, &sci, nullptr, &sampler));

    constexpr auto ub = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; constexpr auto sb = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; constexpr auto si = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    constexpr VkDescriptorType kinds[9] = {ub, VK_DESCRIPTOR_TYPE_SAMPLER, sb, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, si, si, si, sb, sb};
    VkDescriptorSetLayoutBinding b[9]{};
    for (std::uint32_t i = 0; i < 9; ++i) b[i] = {i, kinds[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo lci{}; lci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO; lci.bindingCount = 9; lci.pBindings = b;
    VkDescriptorSetLayout layout{};
    VK(vkCreateDescriptorSetLayout(device, &lci, nullptr, &layout));
    const VkDescriptorPoolSize ps[5] = {{ub, 1}, {VK_DESCRIPTOR_TYPE_SAMPLER, 1}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1}, {si, 3}, {sb, 3}};
    VkDescriptorPoolCreateInfo pci{}; pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO; pci.maxSets = 1; pci.poolSizeCount = 5; pci.pPoolSizes = ps;
    VkDescriptorPool pool{};
    VK(vkCreateDescriptorPool(device, &pci, nullptr, &pool));
    VkDescriptorSetAllocateInfo sai{}; sai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO; sai.descriptorPool = pool; sai.descriptorSetCount = 1; sai.pSetLayouts = &layout;
    VkDescriptorSet set{};
    VK(vkAllocateDescriptorSets(device, &sai, &set));
    constexpr auto general = VK_IMAGE_LAYOUT_GENERAL;
    const VkDescriptorImageInfo pictures[9] = {{}, {sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}, {}, {VK_NULL_HANDLE, views[0], general}, {VK_NULL_HANDLE, views[0], general}, {VK_NULL_HANDLE, views[1], general}, {VK_NULL_HANDLE, views[2], general}, {}, {}};
    const VkDescriptorBufferInfo data[9] = {{buffers[0], 0, VK_WHOLE_SIZE}, {}, {buffers[1], 0, VK_WHOLE_SIZE}, {}, {}, {}, {}, {buffers[2], 0, VK_WHOLE_SIZE}, {buffers[3], 0, VK_WHOLE_SIZE}};
    VkWriteDescriptorSet writes[9]{};
    for (std::uint32_t i = 0; i < 9; ++i) writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, i, 0, 1, kinds[i], &pictures[i], &data[i], nullptr};
    vkUpdateDescriptorSets(device, 9, writes, 0, nullptr);
    const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
    VkPipelineLayoutCreateInfo plci{}; plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO; plci.setLayoutCount = 1; plci.pSetLayouts = &layout; plci.pushConstantRangeCount = 1; plci.pPushConstantRanges = &range;
    VkPipelineLayout pipeline_layout{};
    VK(vkCreatePipelineLayout(device, &plci, nullptr, &pipeline_layout));
    VkPipeline pipelines[4]{};
    const char* entries[4] = {"air_move_main", "air_gather_main", "air_solve_main", "air_settle_main"};
    for (int i = 0; i < 4; ++i) {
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

    bool laid_out = false;
    // Runs a scene from calm air. `look` sees the air after the frames named in `stops`.
    const auto run = [&](const Scene& scene, const std::vector<int>& stops, const std::function<void(int, const Air&)>& look) {
        AirCorner was{};
        for (int f = 0; f <= stops.back(); ++f) {
            AirUniforms u{};
            const AirCorner now = air_corner(scene.eye(f), 0.0, 0.0);
            air_place(u, now, was, f > 0, {0.0, 0.0, 0.0});
            was = now;
            const auto list = scene.sources(f);
            u.step[0] = 1.0f / 60.0f; u.step[1] = kAirRelax; u.step[2] = static_cast<float>(list.size()); u.step[3] = static_cast<float>(scene.boxes.size());
            u.mist[0] = 1.0f / scene.mist_height; u.mist[1] = -1000.0f;
            for (std::size_t i = 0; i < 3; ++i) u.fixture[i] = scene.wind[i];
            u.fixture[3] = scene.floor;
            for (std::size_t i = 0; i < scene.boxes.size(); ++i)
                for (std::size_t a = 0; a < 3; ++a) { u.box_min[i][a] = scene.boxes[i][a]; u.box_max[i][a] = scene.boxes[i][a + 3]; }
            std::memcpy(mapped[0], &u, sizeof u);
            if (!list.empty()) std::memcpy(mapped[1], list.data(), list.size() * sizeof(Source));
            VkCommandBufferBeginInfo begin{}; begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            VK(vkBeginCommandBuffer(cmd, &begin));
            if (!laid_out) {
                VkImageMemoryBarrier to[3]{};
                for (int i = 0; i < 3; ++i) to[i] = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_SHADER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, general, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, images[i], {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 3, to);
                laid_out = true;
            }
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout, 0, 1, &set, 0, nullptr);
            const auto pass = [&](int p, std::uint32_t odd) {
                VkMemoryBarrier mb{}; mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER; mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
                const std::uint32_t push[4] = {odd};
                vkCmdPushConstants(cmd, pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, push);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines[p]);
                vkCmdDispatch(cmd, kAirWide / 8, kAirTall / 4, kAirWide / 8);
            };
            pass(0, 0); pass(1, 0);
            for (std::uint32_t i = 0; i < kAirRounds * 2; ++i) pass(2, i & 1);
            pass(3, 0);
            const bool stop = std::find(stops.begin(), stops.end(), f) != stops.end();
            if (stop) {
                VkMemoryBarrier mb{}; mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER; mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_HOST_READ_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
                VkBufferImageCopy copy{}; copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; copy.imageExtent = {kAirWide, kAirTall, kAirWide};
                vkCmdCopyImageToBuffer(cmd, images[0], general, buffers[4], 1, &copy);
                mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
            }
            VK(vkEndCommandBuffer(cmd));
            VkSubmitInfo submit{}; submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; submit.commandBufferCount = 1; submit.pCommandBuffers = &cmd;
            VK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
            VK(vkQueueWaitIdle(queue));
            if (!stop) continue;
            Air air;
            air.corner = now;
            std::copy(scene.wind, scene.wind + 3, air.wind);
            air.stir.resize(kAirCount * 4); air.cells.resize(kAirCount);
            const auto* halves = static_cast<const std::uint16_t*>(mapped[4]);
            for (std::size_t i = 0; i < air.stir.size(); ++i) { air.stir[i] = half(halves[i]); CHECK(std::isfinite(air.stir[i])); }
            std::memcpy(air.cells.data(), mapped[2], sizes[2]);
            look(f, air);
        }
    };

    // 1. Wind and nothing in it: not a single bit may stir, also while the camera walks.
    {
        Scene calm;
        calm.wind[0] = 5.0f; calm.wind[2] = -2.0f;
        calm.eye = [](int f) { return f * 0.11; };
        run(calm, {90}, [](int, const Air& a) { CHECK(std::all_of(a.stir.begin(), a.stir.end(), [](float v) { return v == 0.0f; })); });
        std::puts("calm air: exactly calm");
    }

    // 2. A blast in the open. What leaves a cube around it must be what the blast adds inside (Gauss), and the cells between must neither gain nor lose.
    {
        constexpr float radius = 4.0f, out = 12.0f;
        constexpr int cx = W / 2, cy = 16, cz = W / 2, reach = 12; // cells; the cube is 12 m wide
        const float y = static_cast<float>((cy - kAirBelow) * kAirCell);
        Scene blast;
        blast.sources = [&](int) { return std::vector<Source>{{{0, y, 0, 1 / radius}, {0, 0, 0, out}, {0, 0, 0, 1}}}; };
        double added = 0.0;
        for (int k = -reach; k < reach; ++k) for (int j = -reach; j < reach; ++j) for (int i = -reach; i < reach; ++i) {
            const double d2 = ((i + 0.5) * (i + 0.5) + (j + 0.5) * (j + 0.5) + (k + 0.5) * (k + 0.5)) * kAirCell * kAirCell / double(radius * radius), b1 = std::max(1.0 - d2, 0.0);
            added += 3.0 * double{out} / double{radius} * b1 * b1 * kAirCell * kAirCell * kAirCell;
        }
        run(blast, {0, 5, 20, 60}, [&](int f, const Air& a) {
            double leaves = 0.0;
            for (int j = -reach; j < reach; ++j) for (int i = -reach; i < reach; ++i)
                leaves += a.v(cx + reach, cy + i, cz + j, 0) - a.v(cx - reach, cy + i, cz + j, 0) + a.v(cx + i, cy + reach, cz + j, 1) - a.v(cx + i, cy - reach, cz + j, 1) + a.v(cx + i, cy + j, cz + reach, 2) - a.v(cx + i, cy + j, cz - reach, 2);
            leaves *= kAirCell * kAirCell;
            std::printf("blast, frame %2d: %.1f m3/s leave, %.1f m3/s are added, off by %.2f %%\n", f, leaves, added, 100.0 * std::abs(leaves / added - 1.0));
            if (f >= 20) CHECK(std::abs(leaves / added - 1.0) < 0.03);
        });
    }

    // 3. Wind against a house on the ground.
    {
        Scene house;
        house.wind[0] = 6.0f; house.floor = 0.0f;
        house.boxes = {{-2, -1, -3, 2, 5, 3}};
        run(house, {240}, [&](int, const Air& a) {
            double sum = 0.0, worst = 0.0, through = 0.0;
            int n = 0;
            for (int z = 8; z < W - 8; ++z) for (int y = 0; y < T - 6; ++y) for (int x = 8; x < W - 8; ++x) {
                if (a.solid(x, y, z)) {
                    if (!a.solid(x - 1, y, z)) through = std::max(through, std::abs(a.v(x, y, z, 0)));
                    if (!a.solid(x + 1, y, z)) through = std::max(through, std::abs(a.v(x + 1, y, z, 0)));
                    if (!a.solid(x, y, z - 1)) through = std::max(through, std::abs(a.v(x, y, z, 2)));
                    if (y + 1 < T && !a.solid(x, y + 1, z)) through = std::max(through, std::abs(a.v(x, y + 1, z, 1)));
                    continue;
                }
                const double g = std::abs(a.gain(x, y, z));
                sum += g; worst = std::max(worst, g); ++n;
            }
            const int mid = W / 2, high = kAirBelow + 4;
            const double ahead = a.v(mid - 24, high, mid, 0), beside = a.v(mid, high, mid + 9, 0), behind = a.v(mid + 8, high, mid, 0);
            std::printf("house in 6 m/s: %.2g m/s through its walls; cells gain %.4f m/s on average, %.3f at worst; %.2f m/s 12 m ahead, %.2f beside, %.2f behind\n", through, sum / n, worst, ahead, beside, behind);
            CHECK(through < 0.004 && sum / n < 0.01 && worst < 0.3); // half floats resolve 0.004 at this speed
            CHECK(ahead > 5.0 && beside > 6.3 && behind < 4.0);
        });
    }

    // 4. Someone runs through mist: opposite swirls on both sides, mist moved but not made, and calm again later.
    {
        Scene run_by;
        run_by.floor = 0.0f; run_by.mist_height = 1.5f;
        run_by.sources = [](int f) {
            const float x = -8.0f + static_cast<float>(f) * 5.0f / 60.0f;
            return x > 8.0f ? std::vector<Source>{} : std::vector<Source>{{{x, 0.9f, 0, 1 / 0.9f}, {5, 0, 0, 0}, {0, 0, 0, 1}}};
        };
        double peak = 0.0, fastest = 0.0;
        run(run_by, {150, 195 + 60, 195 + 1200}, [&](int f, const Air& a) {
            double left = 0.0, right = 0.0, fast = 0.0, net = 0.0, gross = 0.0, most = 0.0;
            for (int z = 1; z < W - 1; ++z) for (int y = kAirBelow; y < T - 1; ++y) for (int x = 1; x < W - 1; ++x) {
                if (y < kAirBelow + 4) (z <= W / 2 ? left : right) += a.spin(x, y, z) * kAirCell * kAirCell * kAirCell;
                fast = std::max(fast, std::hypot(a.v(x, y, z, 0), a.v(x, y, z, 1), a.v(x, y, z, 2)));
                net += a.mist(x, y, z); gross += std::abs(a.mist(x, y, z)); most = std::max(most, std::abs(a.mist(x, y, z)));
            }
            std::printf("runner, frame %4d: swirl %.2f and %.2f, air up to %.2f m/s, mist moved by up to %.3f, net %.1f %% of what moved\n", f, left, right, fast, most, gross > 0 ? 100.0 * net / gross : 0.0);
            if (f == 150 || f == 255) CHECK(left * right < 0.0 && std::abs(left + right) < 0.2 * std::abs(left - right) && fast > 0.3 && most > 0.05 && net < 0.0); // clear air comes in, mist is never made
            peak = std::max(peak, most); fastest = std::max(fastest, fast);
            if (f > 1000) CHECK(fast < 0.02 * fastest && most < 0.2 * peak);
        });
    }

    for (auto p : pipelines) vkDestroyPipeline(device, p, nullptr);
    vkDestroyCommandPool(device, commands, nullptr); vkDestroyPipelineLayout(device, pipeline_layout, nullptr); vkDestroyDescriptorPool(device, pool, nullptr);
    vkDestroyDescriptorSetLayout(device, layout, nullptr); vkDestroySampler(device, sampler, nullptr);
    for (int i = 0; i < 3; ++i) { vkDestroyImageView(device, views[i], nullptr); vkDestroyImage(device, images[i], nullptr); vkFreeMemory(device, image_blocks[i], nullptr); }
    for (int i = 0; i < 5; ++i) { vkDestroyBuffer(device, buffers[i], nullptr); vkFreeMemory(device, blocks[i], nullptr); }
    vkDestroyDevice(device, nullptr);
    validation.close(instance);
    vkDestroyInstance(instance, nullptr);
    validation.passed();
}
