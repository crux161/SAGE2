// SPDX-License-Identifier: Apache-2.0
// M9 water, middle field, run by the engine's own class through its graph over simple grounds:
//   - still water stays still over uneven ground, also while the grid moves with the player
//   - no water is lost or made: not by waves, not at wet and dry edges, not by bodies
//   - a breaking dam follows Stoker's exact solution
//   - a river fed at one end carries the discharge and stands at the level that engine/src/world/river_flow.cpp gives
// Given the shaders of the near field as well, it tests that instead:
//   - parcels thrown up follow the exact parabola, parcels squeezed together come apart without being shot away
//   - what leaves the grid as parcels and what comes back is the same water, also when there are more than fit
//   - nobody near, nothing thrown; and once nobody is near, all of it comes down and no pass is left
#include "render/portability.hpp"
#include "render/near_water.hpp"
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
#include <tuple>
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
struct Cell { float ground, calm, flow[2], hold, waves, heading[2], wave; std::uint32_t solid; float mud; std::uint32_t pad; };
static_assert(sizeof(Cell) == 48);
constexpr double kPi = 3.14159265358979;
constexpr std::size_t kSide = kNearSide, kCells = kSide * kSide;
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 6 || argc == 15);
    const bool sprays = argc == 15;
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
    app.pApplicationName = "sage2_near_water_test";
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

    const std::vector<std::uint32_t> code[5] = {spirv(argv[1]), spirv(argv[2]), spirv(argv[3]), spirv(argv[4]), spirv(argv[5])};
    std::vector<std::uint32_t> more[9];
    for (int i = 0; sprays && i < 9; ++i) more[i] = spirv(argv[6 + i]);
    const NearSprayShadersSpv thrown{more[0], more[1], more[2], more[3], more[4], more[5], more[6], more[7], more[8], {}, {}, {}};
    NearWater water;
    CHECK(water.initialize(device, &d, allocator, VK_NULL_HANDLE, {code[0], code[1], code[2], code[3], code[4], thrown}, VK_NULL_HANDLE));
    CHECK(water.spray().ready() == sprays);
    Shared depths = shared(kCells * sizeof(Vec4), VK_BUFFER_USAGE_TRANSFER_DST_BIT), grounds = shared(kCells * sizeof(Cell), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    std::uint64_t serial = 0;
    const auto frame = [&](const NearFrame& f) {
        CHECK(water.plan(f));
        RenderGraph rg; rg.attach_vulkan(device, &d, allocator, props.limits.timestampPeriod);
        water.record(rg, VK_NULL_HANDLE, {});
        water.release(rg);
        const auto made = rg.compile(serial);
        if (made != SAGE2_OK) std::printf("graph: %s\n", rg.last_error().c_str());
        CHECK(made == SAGE2_OK);
        submit([&] { CHECK(rg.execute(++serial, cmd) == SAGE2_OK); });
    };
    std::vector<Vec4> s(kCells); std::vector<Cell> cells(kCells);
    const auto look = [&] {
        submit([&] {
            VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2}; mb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; mb.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT; mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
            d.vkCmdPipelineBarrier2(cmd, &dep);
            const VkBufferCopy a{0, 0, kCells * sizeof(Vec4)}, b{0, 0, kCells * sizeof(Cell)};
            d.vkCmdCopyBuffer(cmd, water.kept(), depths.buffer, 1, &a); d.vkCmdCopyBuffer(cmd, water.cells(), grounds.buffer, 1, &b);
            d.vkCmdPipelineBarrier2(cmd, &dep);
        });
        std::memcpy(s.data(), depths.mapped, kCells * sizeof(Vec4)); std::memcpy(cells.data(), grounds.mapped, kCells * sizeof(Cell));
    };
    const auto volume = [&] { double v = 0; for (const auto& c : s) v += double{c.x}; return v * kNearCell * kNearCell; };
    double time = 100.0;
    const auto scene = [&](float kind, float fall, float left, float right) {
        NearFrame f{}; f.runs = true; f.seep = 0.0f; f.fixture[0] = kind; f.fixture[1] = fall; f.fixture[2] = left; f.fixture[3] = right;
        NearFrame off{}; off.time = f.time = time; frame(off); // nothing is left of the water before
        return f;
    };
    const auto run = [&](NearFrame& f, double seconds) { for (int i = 0; i < static_cast<int>(seconds * 60.0 + 0.5); ++i) { f.time += 1.0 / 60.0; frame(f); } time = f.time; };

    if (sprays) {
        using sage2::world::FieldBus; using sage2::world::WorldPos;
        struct Drop { float at[3], age, speed[3], seed, dense, pad[3]; };
        static_assert(sizeof(Drop) == 48);
        Shared list = shared(kSprayDrops * sizeof(Drop), VK_BUFFER_USAGE_TRANSFER_DST_BIT), numbers = shared(64, VK_BUFFER_USAGE_TRANSFER_DST_BIT), given = shared(kCells * 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        std::vector<Drop> out; std::uint32_t born = 0, landed = 0; double owed = 0;
        const auto watch = [&] { // the grid, what is out, and what was handed back but not yet poured in
            look();
            submit([&] {
                const VkBufferCopy a{0, 0, kSprayDrops * sizeof(Drop)}, b{0, 0, 64}, c{0, 0, kCells * 16};
                d.vkCmdCopyBuffer(cmd, water.spray().drops(), list.buffer, 1, &a); d.vkCmdCopyBuffer(cmd, water.spray().args(), numbers.buffer, 1, &b); d.vkCmdCopyBuffer(cmd, water.back(), given.buffer, 1, &c);
                VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2}; mb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; mb.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT; mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
                d.vkCmdPipelineBarrier2(cmd, &dep);
            });
            const auto* n = static_cast<const std::uint32_t*>(numbers.mapped);
            born = n[13]; landed = n[14];
            CHECK(n[10] <= kSprayDrops && n[7] == n[10] && n[0] == (n[10] + 63) / 64);
            out.resize(n[10]); std::memcpy(out.data(), list.mapped, n[10] * sizeof(Drop));
            owed = 0; for (std::size_t i = 0; i < kCells; ++i) owed += static_cast<const std::int32_t*>(given.mapped)[i * 4];
        };
        const auto all = [&] { return volume() + (static_cast<double>(out.size()) + owed) * kSprayVolume; };
        const auto densest = [&] { // 1 = as close as water is; the solver's own kernel, summed here over every pair
            const double h = kSprayWidth * 2.4, k = 315.0 / (64.0 * kPi * std::pow(h, 9.0)) * kSprayVolume; double most = 0;
            for (const auto& a : out) {
                double sum = 0;
                for (const auto& b : out) { double r2 = 0; for (int i = 0; i < 3; ++i) { const double g = double{a.at[i]} - double{b.at[i]}; r2 += g * g; } if (r2 < h * h) sum += k * std::pow(h * h - r2, 3.0); }
                most = std::max(most, sum);
            }
            return most;
        };
        const std::vector<WorldPos> here{{0.0, 1.0, 0.0}};
        { // 1. Free flight: 1000 parcels, thrown up at 8 m/s and along at 3, no air.
            auto f = scene(0, 0, 0, 0); f.foci = here; f.spray_wind[2] = f.spray_wind[3] = 0.0f;
            frame(f);
            f.spray_fixture[0] = 1000; f.spray_fixture[1] = 8; f.spray_fixture[2] = 3; f.spray_fixture[3] = 1.02f;
            f.time += 1.0 / 60.0; frame(f); f.spray_fixture[0] = 0;
            for (int i = 1; i < 60; ++i) { f.time += 1.0 / 60.0; frame(f); }
            time = f.time; watch();
            CHECK(out.size() == 1000);
            double x = 0, y = 0, vy = 0; for (const auto& a : out) { x += double{a.at[0]} / 1000; y += double{a.at[1]} / 1000; vy += double{a.speed[1]} / 1000; }
            std::printf("free flight: after 1 s at (%.4f, %.4f), exactly (3, %.4f); falling at %.4f, exactly %.4f\n", x, y, 3.0 + 8.0 - 0.5 * 9.81, vy, 8.0 - 9.81);
            CHECK(std::abs(x - 3.0) < 0.01 && std::abs(y - (11.0 - 4.905)) < 0.01 && std::abs(vy + 1.81) < 0.01);
            run(f, 4.0); watch(); look();
            std::printf("landed: %u of %u; the ground holds %.6f m^3, thrown were %.6f\n", landed, born, volume(), 1000 * kSprayVolume);
            CHECK(out.empty() && std::abs(volume() - 1000 * kSprayVolume) < 1e-5);
        }
        { // 2. A cube squeezed to nearly three times the density of water.
            auto f = scene(0, 0, 0, 0); f.foci = here; f.spray_wind[2] = f.spray_wind[3] = 0.0f;
            frame(f);
            f.spray_fixture[0] = 1000; f.spray_fixture[1] = 6; f.spray_fixture[2] = 0; f.spray_fixture[3] = 0.72f;
            f.time += 1.0 / 60.0; frame(f); f.spray_fixture[0] = 0; watch();
            const double before = densest();
            for (int i = 1; i < 40; ++i) { f.time += 1.0 / 60.0; frame(f); }
            time = f.time; watch();
            double fastest = 0; for (const auto& a : out) fastest = std::max(fastest, std::hypot(double{a.speed[0]}, double{a.speed[2]}, double{a.speed[1]} - (6.0 - 9.81 * 40.0 / 60.0)));
            std::printf("squeezed: density %.2f at first, %.2f after 0.67 s; none leaves the middle faster than %.2f m/s\n", before, densest(), fastest);
            CHECK(before > 1.8 && densest() < 1.2 && fastest < 2.0);
            run(f, 4.0);
        }
        FieldBus::Swimmer body{7, {0.0, 0.0, 0.0}, 0.6f, 0.0f, {0.0f, -6.0f, 0.0f}};
        const auto plunge = [&](NearFrame& f, int frames, auto&& each) { // in at 6 m/s, 1.2 m deep, and it stays there
            for (int i = 0; i < frames; ++i) {
                body.sunk = std::min(1.2f, 0.1f * static_cast<float>(i + 1)); body.velocity.y = body.sunk < 1.2f ? -6.0f : 0.0f; body.at.y = 1.5 - double{body.sunk};
                f.swimmers = {&body, 1}; f.time += 1.0 / 60.0; frame(f); each(i);
            }
            time = f.time;
        };
        { // 3. A body falls into 1.5 m of water in a walled basin.
            auto f = scene(1, 0, 0, 0); f.has_sea = true; f.sea = 1.5; f.foci = here;
            run(f, 0.5); watch(); const double before = all();
            CHECK(out.empty() && born == 0); // calm water throws nothing up
            double worst = 0, high = 0; std::size_t most = 0;
            plunge(f, 240, [&](int i) {
                if (i % 6) return;
                watch(); worst = std::max(worst, std::abs(all() - before - 0.0)); most = std::max(most, out.size());
                for (const auto& a : out) { high = std::max(high, double{a.at[1]} - 1.5); for (float v : a.at) CHECK(std::isfinite(v)); }
            });
            std::printf("plunge: %u parcels in all, %zu at once, up to %.2f m high; %u back after 4 s; %.1f m^3 of water, off by %.4f at most\n", born, most, high, landed, before, worst);
            CHECK(most > 150 && born == landed && out.empty() && high > 0.6 && high < 4.0);
            CHECK(worst < before * 2e-3);
        }
        { // 3b. The splash does not depend on the frame rate: at 480 a second most frames have no step, and the clock may even stand still.
            std::uint32_t thrown[3]{};
            for (int k = 0; k < 3; ++k) {
                auto f = scene(1, 0, 0, 0); f.has_sea = true; f.sea = 1.5; f.foci = here;
                run(f, 0.2);
                const int parts = k == 0 ? 1 : 8;
                for (int i = 0; i < 12 * parts; ++i) {
                    body.sunk = std::min(1.2f, 0.1f * static_cast<float>(i + 1) / static_cast<float>(parts)); body.velocity.y = -6.0f; body.at.y = 1.5 - double{body.sunk};
                    f.swimmers = {&body, 1}; if (k < 2) f.time += 1.0 / (60.0 * parts);
                    frame(f);
                }
                body.velocity.y = 0.0f;
                for (int i = 0; i < 6; ++i) { f.time += 1.0 / 60.0; frame(f); }
                time = f.time; watch(); thrown[k] = born;
            }
            std::printf("frame rate: %u parcels at 60 a second, %u at 480, %u with the clock standing still\n", thrown[0], thrown[1], thrown[2]);
            CHECK(thrown[0] > 150);
            for (int k = 1; k < 3; ++k) CHECK(thrown[k] > thrown[0] * 3 / 4 && thrown[k] < thrown[0] * 5 / 4);
        }
        { // 4. The same with the only viewer 60 m away, and with a second one beside it.
            const std::vector<WorldPos> away{{40.0, 1.0, 45.0}}, two{{40.0, 1.0, 45.0}, {3.0, 1.0, 0.0}};
            for (const auto* who : {&away, &two}) {
                auto f = scene(1, 0, 0, 0); f.has_sea = true; f.sea = 1.5; f.foci = *who;
                run(f, 0.2); plunge(f, 20, [](int) {}); watch();
                std::printf("%zu viewers: %u parcels\n", who->size(), born);
                CHECK(who->size() == 1 ? born == 0 : born > 150);
                if (who->size() == 2) { // 5. Everybody leaves: it comes down, and then nothing runs any more.
                    f.foci = {}; CHECK(water.sprays());
                    run(f, 4.5); watch(); CHECK(out.empty() && born == landed);
                    run(f, 1.5);
                    CHECK(!water.sprays() && water.runs());
                }
            }
        }
        { // 6. More than fits: blasts all over the place.
            auto f = scene(1, 0, 0, 0); f.has_sea = true; f.sea = 1.5; f.foci = here;
            run(f, 0.2); watch(); const double before = all();
            std::vector<FieldBus::Source> blasts;
            for (int i = 0; i < 25; ++i) { FieldBus::Source b; b.impulse.position = {-12.0 + 6.0 * (i % 5), 1.5, -12.0 + 6.0 * (i / 5)}; b.impulse.radius_m = 4.0f; b.impulse.outward_mps = 9.0f; b.impulse.duration_s = 0.3f; b.left = 0.3f; blasts.push_back(b); }
            std::size_t most = 0; std::vector<double> t;
            for (int i = 0; i < 40; ++i) { f.sources = i < 12 ? std::span<const FieldBus::Source>{blasts} : std::span<const FieldBus::Source>{}; f.time += 1.0 / 60.0; frame(f); if (i >= 6 && i < 26) t.push_back(wall); if (i % 4 == 3) { watch(); most = std::max(most, out.size()); } }
            time = f.time; std::sort(t.begin(), t.end());
            const double full = t[t.size() / 2];
            run(f, 5.0); watch();
            std::printf("blasts: %zu parcels at once of %u, %u in all, %u back; water off by %.4f of %.1f m^3; %.2f ms for the grid and the parcels\n", most, kSprayDrops, born, landed, all() - before, before, full);
            CHECK(most > kSprayDrops * 9 / 10 && most <= kSprayDrops && born == landed + out.size() && born > 30000 && std::abs(all() - before) < 0.05);
        }
        { // 7. What it costs with nothing out, against the grid alone.
            double cost[2]{};
            for (int k = 0; k < 2; ++k) {
                auto f = scene(1, 0, 0, 0); f.has_sea = true; f.sea = 0.35; if (k == 0) f.foci = here;
                std::vector<double> t;
                for (int i = 0; i < 160; ++i) { f.time += 1.0 / 60.0; frame(f); if (i >= 40) t.push_back(wall); }
                time = f.time; std::nth_element(t.begin(), t.begin() + 60, t.end()); cost[k] = t[60];
                CHECK(water.sprays() == (k == 0));
            }
            std::printf("GPU: %.2f ms while watching calm water, %.2f with nobody near\n", cost[0], cost[1]);
            CHECK(cost[0] - cost[1] < 1.0);
        }
        for (Shared* b : {&list, &numbers, &given}) vmaDestroyBuffer(allocator, b->buffer, b->memory);
    } else {
    { // 1. Ponds between hills in a walled basin, with the player walking away under them.
        auto f = scene(1, 0, 0, 0); f.has_sea = true; f.sea = 0.35;
        frame(f); look();
        const double before = volume();
        std::size_t wet = 0; for (const auto& c : s) wet += c.x > 0.0f;
        for (int i = 0; i < 600; ++i) { f.time += 1.0 / 60.0; f.eye[0] = 8.0 * std::sin(i * 0.02); f.eye[2] = i * 0.012; frame(f); }
        time = f.time; look();
        double fastest = 0, off = 0;
        for (std::size_t i = 0; i < kCells; ++i) {
            fastest = std::max({fastest, std::abs(double{s[i].y}), std::abs(double{s[i].z})});
            if (s[i].x > 0.001f) off = std::max(off, std::abs(double{cells[i].ground} + double{s[i].x} - 0.35));
        }
        std::printf("still ponds: %.1f m^3 in %zu cells, after 10 s and a walk %.4f; fastest %.6f m/s, surface off by %.6f m\n", before, wet, volume(), fastest, off);
        CHECK(wet > 5000 && std::abs(volume() - before) < before * 1e-3 && fastest < 2e-3 && off < 1e-3);
    }
    { // 2. The same basin, but the water starts as a wall in one half. It sloshes over the hills and leaves none behind.
        auto f = scene(1, 0, 1.5f, 0.0f);
        frame(f); look();
        // What stood on the walls runs down; the sides of the grid take none of it.
        run(f, 1.0); look(); const double before = volume();
        double worst = 0, least = 1;
        for (int k = 0; k < 6; ++k) { run(f, 3.0); look(); worst = std::max(worst, std::abs(volume() - before)); for (const auto& c : s) { least = std::min(least, double{c.x}); CHECK(std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z)); } }
        std::printf("sloshing: %.1f m^3, off by %.4f at most in 18 s; the emptiest cell holds %.4f m\n", before, worst, least);
        CHECK(worst < before * 2e-3 && least >= 0.0);
        // 3. A body crosses it, a barrel comes up again.
        std::vector<sage2::world::FieldBus::Swimmer> one(1);
        double high = 0;
        for (int i = 0; i < 240; ++i) {
            one[0] = {7, {-20.0 + i * 0.05, 0.0, -10.0}, 0.6f, 0.5f, {3.0f, 0.0f, 0.0f}};
            f.swimmers = i < 200 ? std::span<const sage2::world::FieldBus::Swimmer>{one} : std::span<const sage2::world::FieldBus::Swimmer>{};
            f.time += 1.0 / 60.0; frame(f);
            if (i == 150) { look(); for (const auto& c : s) high = std::max(high, std::sqrt(double{c.y} * double{c.y} + double{c.z} * double{c.z})); }
        }
        time = f.time; look();
        std::printf("a swimmer: %.4f m^3 more or less than before, water as fast as %.2f m/s beside it\n", volume() - before, high);
        CHECK(std::abs(volume() - before) < before * 4e-3 && high > 0.5);
    }
    { // 4. Stoker's dam: 2 m against 0.5 m, no friction.
        auto f = scene(0, 0, 2.0f, 0.5f); f.rough = 0.0f;
        frame(f); run(f, 3.0); look();
        constexpr double g = 9.81, hl = 2.0, hr = 0.5;
        const double cl = std::sqrt(g * hl), cr = std::sqrt(g * hr);
        double lo = hr, hi = hl; // depth between the waves
        for (int i = 0; i < 60; ++i) { const double h = 0.5 * (lo + hi), u = (h - hr) * std::sqrt(0.5 * g * (h + hr) / (h * hr)); if (u < 2.0 * (cl - std::sqrt(g * h))) lo = h; else hi = h; }
        const double hm = 0.5 * (lo + hi), um = 2.0 * (cl - std::sqrt(g * hm)), front = hm * um / (hm - hr), t = 3.0;
        double off = 0, all = 0, front_x = 0;
        const std::size_t row = kSide / 2;
        for (std::size_t i = 0; i < kSide; ++i) {
            const double x = (static_cast<double>(i) + 0.5) * kNearCell - kNearHalf, r = x / t;
            if (std::abs(x) > 40.0) continue;
            const double want = r < -cl ? hl : r < um - std::sqrt(g * hm) ? (2.0 * cl - r) * (2.0 * cl - r) / (9.0 * g) : r < front ? hm : hr, got = double{s[row * kSide + i].x};
            off += std::abs(got - want); all += want;
            if (got > 0.5 * (hm + hr)) front_x = x;
            if (i % 8 == 0) std::printf("%s%.2f/%.2f", i ? " " : "", got, want);
        }
        std::printf("\ndam: off by %.2f %% on average; the front is at %.2f m, exactly %.2f (water behind it %.3f m deep at %.2f m/s)\n", 100.0 * off / all, front_x, front * t, hm, um);
        CHECK(off / all < 0.02 && std::abs(front_x - front * t) < 1.0);
        (void)cr;
    }
    { // 5. A river down a channel falling 1 in 50: the picture's tables are the ones of the CPU, and the moving water agrees with them.
        const auto ground = [](const void*, double x, double z) { const double a = z / 9.0; return -x * 0.02 + std::min(a * a * 1.4, 1.4 + std::abs(z) * 0.05); };
        std::vector<sage2::world::RiverPoint> line; for (int i = 0; i <= 30; ++i) line.push_back({-180.0 + i * 12.0, 0.0, (180.0 - i * 12.0) * 0.02});
        sage2::world::RiverFlow river; river.add(line, 9.0, 20.0, ground, nullptr, -1e9); river.index();
        CHECK(!river.empty());
        auto f = scene(2, 0.02f, 0, 0); f.rivers = &river; f.sea = -1e6;
        frame(f); look();
        double level_off = 0, flow_off = 0; std::size_t asked = 0;
        for (std::size_t i = 0; i < kCells; ++i) {
            const double x = (static_cast<double>(i % kSide) + 0.5) * kNearCell - kNearHalf, z = (static_cast<double>(i / kSide) + 0.5) * kNearCell - kNearHalf;
            const auto r = river.at(x, z);
            const double deep = r.water ? std::max(r.level - ground(nullptr, x, z), 0.0) : 0.0;
            level_off = std::max(level_off, std::abs(deep - double{cells[i].calm}));
            flow_off = std::max(flow_off, std::abs(double{r.way_x * r.pace * sage2::world::two_thirds(static_cast<float>(deep))} - double{cells[i].flow[0]})); asked += deep > 0.0;
        }
        std::printf("river tables: %zu wet cells, depth off by %.5f m, speed by %.5f m/s\n", asked, level_off, flow_off);
        CHECK(asked > 5000 && level_off < 2e-3 && flow_off < 5e-3);
        run(f, 40.0); look();
        double worst = 0, depth = 0, want = 0; int n = 0;
        for (std::size_t x = 40; x < kSide - 40; x += 16) {
            double q = 0;
            for (std::size_t z = 1; z + 1 < kSide; ++z) {
                const auto &a = s[z * kSide + x - 1], &b = s[z * kSide + x];
                const double ga = double{cells[z * kSide + x - 1].ground}, gb = double{cells[z * kSide + x].ground}, up = b.y > 0.0f ? ga + double{a.x} : gb + double{b.x};
                q += std::max(up - std::max(ga, gb), 0.0) * double{b.y} * kNearCell;
            }
            worst = std::max(worst, std::abs(q - 20.0));
            depth += double{s[kSide / 2 * kSide + x].x}; want += double{cells[kSide / 2 * kSide + x].calm}; ++n;
        }
        std::printf("river after 40 s: discharge within %.2f of 20 m^3/s, %.3f m deep in the middle, %.3f by Manning's law\n", worst, depth / n, want / n);
        CHECK(worst < 1.6 && std::abs(depth - want) < want * 0.08);
    }
    { // 6. Whoever treads on the bed stirs up mud; it sinks back, and a river carries it along. Whoever swims well above it stirs up none.
        double mass = 0, middle = 0, most = 0;
        const auto mud = [&] { look(); mass = middle = most = 0; for (std::size_t i = 0; i < kCells; ++i) { const double m = double{cells[i].mud}; CHECK(m >= 0.0 && m <= 1.0); mass += m; middle += m * (static_cast<double>(i % kSide) + 0.5) * kNearCell; most = std::max(most, m); } middle = middle / std::max(mass, 1e-9) - kNearHalf; };
        const auto walk = [&](NearFrame& f, double above, float speed) {
            std::vector<sage2::world::FieldBus::Swimmer> one(1);
            for (int i = 0; i < 120; ++i) { one[0] = {9, {-20.0 + i * double{speed} / 60.0, above + (f.fixture[0] == 2.0f ? 0.4 - i * double{speed} / 60.0 * 0.02 : 0.0), 0.0}, 0.5f, 0.6f, {speed, 0.0f, 0.0f}}; f.swimmers = one; f.time += 1.0 / 60.0; frame(f); }
            f.swimmers = {}; time = f.time;
        };
        auto still = scene(0, 0, 1.0f, 1.0f);
        run(still, 0.5); walk(still, 0.8, 2.0f); mud();
        CHECK(mass < 0.05); // it swam
        walk(still, 0.05, 2.0f); mud();
        const double made = mass, high = most, place = middle;
        run(still, 14.0); mud();
        const double after = mass;
        std::printf("mud: %.1f cells' worth, at most %.2f; %.2f of it after 14 s, %.2f m away\n", made, high, after / made, std::abs(middle - place));
        CHECK(made > 3.0 && high > 0.15 && after / made > 0.27 && after / made < 0.40 && std::abs(middle - place) < 8.0); // a third, and it drifts with the water that the walker dragged along
        const auto ground = [](const void*, double x, double z) { const double a = z / 9.0; return -x * 0.02 + std::min(a * a * 1.4, 1.4 + std::abs(z) * 0.05); };
        std::vector<sage2::world::RiverPoint> line; for (int i = 0; i <= 30; ++i) line.push_back({-180.0 + i * 12.0, 0.0, (180.0 - i * 12.0) * 0.02});
        sage2::world::RiverFlow river; river.add(line, 9.0, 20.0, ground, nullptr, -1e9); river.index();
        auto flows = scene(2, 0.02f, 0, 0); flows.rivers = &river; flows.sea = -1e6;
        run(flows, 0.5); walk(flows, 0.05, 1.0f); mud();
        const double from = middle, stirred = mass;
        run(flows, 6.0); mud();
        std::printf("mud in a river: %.1f cells' worth went %.1f m in 6 s\n", stirred, middle - from);
        CHECK(stirred > 0.3 && middle - from > 6.0 && middle - from < 20.0);
    }
    { // 7. What a frame costs, by whole submissions, against one that leaves the water alone.
        double cost[2]{};
        for (int k = 0; k < 2; ++k) {
            auto f = scene(1, 0, 0, 0); f.has_sea = true; f.sea = 0.35; f.runs = k == 0;
            std::vector<double> t;
            for (int i = 0; i < 240; ++i) { f.time += 1.0 / 60.0; frame(f); if (i >= 40) t.push_back(wall); }
            time = f.time;
            std::nth_element(t.begin(), t.begin() + 100, t.end());
            cost[k] = t[100];
        }
        std::printf("GPU: %.2f ms with the water moving, %.2f without\n", cost[0], cost[1]);
        CHECK(cost[0] - cost[1] < 3.0);
    }
    }
    (void)kPi;
    water.destroy();
    for (Shared* b : {&depths, &grounds}) vmaDestroyBuffer(allocator, b->buffer, b->memory);
    d.vkDestroyFence(device, fence, nullptr); d.vkDestroyCommandPool(device, pool, nullptr);
    vmaDestroyAllocator(allocator);
    d.vkDestroyDevice(device, nullptr);
    if (messenger) it.vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
    it.vkDestroyInstance(instance, nullptr);
    std::printf("validation %s: %llu errors, %llu warnings\n", debug_utils ? "on" : "off", static_cast<unsigned long long>(g_val_errors.load()), static_cast<unsigned long long>(g_val_warnings.load()));
    CHECK(g_val_errors.load() == 0 && g_val_warnings.load() == 0);
    return 0;
}
