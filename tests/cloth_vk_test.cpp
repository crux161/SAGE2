// SPDX-License-Identifier: Apache-2.0
// M9 cloth, run by the engine's own class through its graph in a wind that is the same everywhere:
//   - a weight on a thread swings with the period of a pendulum, a rope between two points hangs as a catenary
//   - a banner does not grow under its own weight, and leans in the wind as far as its weight and the drag of a plate say
//   - it moves the same at 30, 60 and 144 frames a second, and when the render origin moves
//   - it goes around a ball and stays in front of a wall
//   - in calm air it comes to rest, sleeps, and leaves no pass behind
#include "render/portability.hpp"
#include "render/cloth.hpp"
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
constexpr double kPi = 3.14159265358979;
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 4);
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
    app.pApplicationName = "sage2_cloth_test";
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

    const std::vector<std::uint32_t> code[3] = {spirv(argv[1]), spirv(argv[2]), spirv(argv[3])};
    Cloth cloth;
    CHECK(cloth.initialize(device, &d, allocator, VK_NULL_HANDLE, {code[0], code[1], code[2]}, {}));
    constexpr std::size_t kAll = std::size_t{kClothSlots} * kClothNodes;
    Shared copy = shared(kAll * sizeof(ClothShown), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    std::uint64_t serial = 0; std::size_t passes = 0;
    const auto frame = [&](const ClothFrame& f) {
        cloth.plan(f);
        RenderGraph rg; rg.attach_vulkan(device, &d, allocator, props.limits.timestampPeriod);
        cloth.record(rg, {});
        cloth.release(rg);
        const auto made = rg.compile(serial);
        if (made != SAGE2_OK) std::printf("graph: %s\n", rg.last_error().c_str());
        CHECK(made == SAGE2_OK);
        submit([&] { CHECK(rg.execute(++serial, cmd) == SAGE2_OK); });
        passes += cloth.moving() ? 1 : 0;
    };
    std::vector<ClothShown> all(kAll);
    const auto look = [&] {
        submit([&] {
            VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2}; mb.srcStageMask = mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; mb.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
            d.vkCmdPipelineBarrier2(cmd, &dep);
            const VkBufferCopy a{0, 0, kAll * sizeof(ClothShown)};
            d.vkCmdCopyBuffer(cmd, cloth.shown(), copy.buffer, 1, &a);
            d.vkCmdPipelineBarrier2(cmd, &dep);
        });
        std::memcpy(all.data(), copy.mapped, kAll * sizeof(ClothShown));
    };
    using sage2::world::WorldPos;
    const auto node = [&](std::uint32_t slot, std::size_t i) { const auto& n = all[std::size_t{slot} * kClothNodes + i]; return WorldPos{n.at[0], n.at[1], n.at[2]}; }; // from where it hangs
    double time = 50.0;
    std::uint64_t next_key = 1;
    const auto start = [&](const std::vector<ClothItem>& items) { ClothFrame off{}; off.time = time; frame(off); ClothFrame f{}; f.time = time; f.cloths = items; frame(f); return f; };
    const auto run = [&](ClothFrame& f, double seconds, double rate = 60.0) { for (int i = 0; i < static_cast<int>(seconds * rate + 0.5); ++i) { f.time += 1.0 / rate; frame(f); } time = f.time; };
    const auto item = [&](const ClothShape& s) { ClothItem c{}; c.key = next_key++; c.shape = s; return c; };

    { // 1. Shapes that do not fit are refused.
        std::vector<ClothNode> n(kClothNodes); const std::span<ClothNode, kClothNodes> out{n.data(), kClothNodes};
        ClothShape s{}; CHECK(cloth_nodes(s, out));
        s.cols = 40; s.rows = 40; CHECK(!cloth_nodes(s, out));
        s = {}; s.rows = 1; CHECK(!cloth_nodes(s, out));
        s = {}; s.weight = 0.0f; CHECK(!cloth_nodes(s, out));
        s = {}; s.hold = ClothHold::Ends; CHECK(!cloth_nodes(s, out));
        s.cols = 1; s.rows = 50; s.radius = 0.02f; CHECK(!cloth_nodes(s, out));
        s.rows = 49; CHECK(cloth_nodes(s, out));
        s = {}; s.gathered = 0.7f; CHECK(cloth_nodes(s, out)); // folds: the threads across keep their length
        const double fx = double{n[1].place[0]} - double{n[0].place[0]}, fz = double{n[1].place[2]} - double{n[0].place[2]};
        CHECK(std::abs(std::hypot(fx, fz) - 1.0 / 16.0) < 1e-5);
    }
    { // 2. A weight on a thread of 1 m, let go at 0.2 rad.
        ClothShape s{}; s.hold = ClothHold::OneEnd; s.cols = 1; s.rows = 2; s.height = 1.0f; s.radius = 0.01f; s.weight = 20.0f;
        std::vector<ClothItem> items{item(s)}; items[0].turn[2] = std::sin(0.1f); items[0].turn[3] = std::cos(0.1f);
        auto f = start(items);
        std::vector<double> through; double was = 1.0, length_worst = 0.0;
        for (int i = 1; i <= 360; ++i) {
            f.time += 1.0 / 60.0; frame(f); look();
            const double x = 0.5 * (all[9].at[0] + all[13].at[0]), y = 0.5 * (all[9].at[1] + all[13].at[1]); // opposite corners of the rope's end
            if (was * x < 0.0) through.push_back((i - x / (x - was)) / 60.0);
            was = x; length_worst = std::max(length_worst, std::abs(std::hypot(x, y) - 1.0));
        }
        time = f.time;
        CHECK(through.size() >= 5);
        const double period = 2.0 * (through.back() - through.front()) / static_cast<double>(through.size() - 1), exact = 2.0 * kPi * std::sqrt(1.0 / 9.81) * (1.0 + 0.04 / 16.0);
        std::printf("pendulum: %.4f s, exactly %.4f; its thread is off by %.5f m at most\n", period, exact, length_worst);
        CHECK(std::abs(period - exact) < exact * 0.01 && length_worst < 0.005);
    }
    { // 3. A rope of 5 m between two points 4 m apart: a catenary.
        ClothShape s{}; s.hold = ClothHold::Ends; s.cols = 1; s.rows = 47; s.height = 5.0f; s.radius = 0.02f; s.weight = 0.8f; s.end = {4.0f, 0.0f, 0.0f};
        std::vector<ClothItem> items{item(s)};
        auto f = start(items); f.wind = 1.0f; run(f, 12.0); look();
        double a = 1.0; for (int i = 0; i < 60; ++i) { const double g = 2.0 * a * std::sinh(2.0 / a) - 5.0, h = 2.0 * std::sinh(2.0 / a) - 4.0 / a * std::cosh(2.0 / a); a -= g / h; }
        const double sag = a * (std::cosh(2.0 / a) - 1.0), got = -0.5 * (all[23 * 9].at[1] + all[23 * 9 + 4].at[1]);
        std::printf("rope: hangs down %.3f m, a catenary %.3f\n", got, sag);
        CHECK(std::abs(got - sag) < sag * 0.03);
    }
    ClothShape banner{}; banner.width = 1.2f; banner.height = 3.0f; banner.weight = 0.25f;
    { // 4. Its own weight, then a steady wind from behind: every part of a flat sheet leans the same.
        std::vector<ClothItem> items{item(banner)};
        auto f = start(items); f.wind = 1.0f; run(f, 6.0); look();
        double low = 0, aside = 0; for (std::size_t i = 0; i < 17; ++i) { low = std::min(low, node(0, 24 * 17 + i).y); aside = std::max(aside, std::abs(node(0, 24 * 17 + i).x + node(0, 24 * 17 + 16 - i).x)); }
        std::printf("banner of 3 m: reaches %.3f m down, left and right differ by %.5f m\n", -low, aside);
        CHECK(-low > 2.95 && -low < 3.04 && aside < 1e-3);
        for (const double v : {1.0, 2.0, 4.0}) {
            f.fixture[2] = static_cast<float>(v); run(f, 14.0); look();
            const double k = 0.5 * 1.2 * 1.2 * v * v / (0.25 * 9.81), lean = std::asin((-1.0 + std::sqrt(1.0 + 4.0 * k * k)) / (2.0 * k)); // sin = k cos^2
            const auto end = node(0, 24 * 17 + 8), mid = node(0, 12 * 17 + 8);
            const double got = std::atan2(end.z, -end.y), half = std::atan2(mid.z, -mid.y);
            std::printf("wind of %.0f m/s: leans %.1f degrees (half way %.1f), by the drag of a plate %.1f\n", v, got * 180 / kPi, half * 180 / kPi, lean * 180 / kPi);
            CHECK(std::abs(got - lean) < 0.035 && std::abs(half - lean) < 0.05);
        }
    }
    { // 5. The same motion at every frame rate, and with an origin that moves.
        std::vector<WorldPos> first;
        for (int k = 0; k < 4; ++k) {
            const double rate = k == 1 ? 30.0 : k == 2 ? 144.0 : 60.0;
            std::vector<ClothItem> items{item(banner)}; items[0].at = {7000.25, 120.0, -300.0};
            auto f = start(items); f.wind = 5.0f; f.fixture[0] = 2.0f; f.fixture[2] = 3.0f; f.eye = items[0].at; f.origin = {6912.0, 0.0, -256.0};
            run(f, 1.0, rate); if (k == 3) f.origin = {7168.0, 256.0, -512.0};
            run(f, 1.0, rate); look();
            double off = 0;
            for (std::size_t i = 0; i < 425; ++i) { if (k == 0) first.push_back(node(0, i)); else off = std::max(off, length(node(0, i) - first[i])); }
            if (k) std::printf("%s: at most %.4f m from the first run\n", k == 1 ? "30 frames a second" : k == 2 ? "144 frames a second" : "origin moved", off);
            CHECK(off < 0.02);
        }
    }
    { // 6. A holder that is carried 60 m: the cloth trails behind it, whole.
        std::vector<ClothItem> items{item(banner)}; items[0].turn[1] = items[0].turn[3] = std::sqrt(0.5f); // its face ahead
        auto f = start(items);
        for (int i = 0; i < 360; ++i) { items[0].at.x += 10.0 / 60.0; f.eye = items[0].at; f.time += 1.0 / 60.0; frame(f); }
        time = f.time; look();
        const auto top = node(0, 8), end = node(0, 24 * 17 + 8);
        std::printf("carried along at 10 m/s: its end is %.2f m behind and %.2f below\n", top.x - end.x, top.y - end.y);
        CHECK(top.x - end.x > 2.5 && length(top - end) < 3.1);
        double step = 0; for (std::size_t i = 17; i < 425; ++i) step = std::max(step, length(node(0, i) - node(0, i - 17)));
        CHECK(step < 0.125 * 1.15);
    }
    { // 7. A ball that swings into it, and a wall that the wind presses it against.
        std::vector<ClothItem> items{item(banner), item(banner)};
        items[1].at = {5.0, 0.0, 0.0}; items[1].wall = {0, 0, 1}; items[1].wall_gap = 0.15f;
        std::vector<ClothBodyNow> ball(1); ball[0].id = 7; ball[0].radius = 0.35f; ball[0].a = ball[0].b = {0.05, -2.0, -1.5};
        auto f = start(items); f.bodies = ball; f.wind = 2.0f; f.fixture[2] = -3.0f;
        double nearest = 1e9, behind = 1e9, pushed = -1e9;
        for (int i = 0; i < 240; ++i) {
            if (i >= 60 && i < 120) { ball[0].a.z += 2.0 / 60.0; ball[0].b = ball[0].a; }
            f.time += 1.0 / 60.0; frame(f); look();
            if (i < 150) continue;
            for (std::size_t n = 0; n < 425; ++n) { nearest = std::min(nearest, length(node(0, n) - ball[0].a)); behind = std::min(behind, node(1, n).z); pushed = std::max(pushed, node(0, n).z); }
        }
        time = f.time;
        std::printf("ball of 0.35 m: the nearest thread is %.3f m from its middle, the cloth hangs over it up to z = %.2f; wall at -0.15: reaches %.3f\n", nearest, pushed, behind);
        CHECK(nearest > 0.33 && pushed > 0.7 && behind > -0.155);
    }
    { // 8. Thrown up in front of its wall by a gust, it falls all the way back as soon as that is over.
        ClothShape s{}; s.cols = 31; s.rows = 9; s.width = 5.15f; s.height = 0.95f; s.gathered = 0.96f; s.weight = 0.25f;
        std::vector<ClothItem> items;
        for (int i = 0; i < 6; ++i) { items.push_back(item(s)); items.back().at = {0.0, 0.0, 3.0 * i}; items.back().wall = {0, 0, 1}; items.back().wall_gap = 0.03f + 0.04f * static_cast<float>(i); }
        double thrown = 1e9, highest = -1e9;
        for (const float up : {4.0f, 8.0f, 12.0f}) {
            auto f = start(items); f.wind = 14.0f; f.fixture[1] = up; f.fixture[2] = 9.0f; run(f, 1.0); look();
            double most = -1e9;
            for (std::size_t c = 0; c < 6; ++c) for (std::size_t i = 0; i < 31; ++i) most = std::max(most, node(c, 8 * 31 + i).y);
            thrown = std::min(thrown, most);
            for (int i = 0; i < 180; ++i) { const float left = std::exp(-0.015f * static_cast<float>(i)); f.fixture[1] = up * left; f.fixture[2] = 9.0f * left; f.time += 1.0 / 60.0; frame(f); } // as the field of the world lets a blast fade
            f.wind = 0.0f; f.fixture[1] = f.fixture[2] = 0.0f; run(f, 4.0); look();
            for (std::size_t c = 0; c < 6; ++c) for (std::size_t i = 0; i < 31; ++i) highest = std::max(highest, node(c, 8 * 31 + i).y);
        }
        std::printf("thrown up to %.2f m and more by three gusts: later its lower edge hangs at %.2f or below, of -0.95\n", thrown, highest);
        CHECK(thrown > -0.2 && highest < -0.90);
    }
    { // 9. Calm air: it comes to rest and sleeps; wind wakes it. No cloth, no pass.
        std::vector<ClothItem> items{item(banner)};
        auto f = start(items); f.wind = 4.0f; f.fixture[2] = 4.0f; run(f, 2.0); f.wind = 0.0f; f.fixture[2] = 0.0f; run(f, kClothRest + 1.0);
        CHECK(cloth.moving() == 0);
        passes = 0; run(f, 1.0); look();
        double left = 0; for (std::size_t i = 0; i < 425; ++i) for (std::size_t a = 0; a < 3; ++a) left = std::max(left, std::abs(double{all[i].at[a]} - double{all[i].was[a]}));
        CHECK(passes == 0 && left == 0.0); // and it is not drawn as if it moved
        CHECK(std::abs(node(0, 24 * 17 + 8).z) < 0.15);
        f.wind = 4.0f; f.fixture[2] = 4.0f; run(f, 0.5); CHECK(cloth.moving() == 1);
        f.eye = {0, 0, 200.0}; frame(f); frame(f); CHECK(cloth.moving() == 0 && cloth.drawn().size() == 1); // far away it only keeps its shape
        ClothFrame none{}; none.time = f.time + 1.0 / 60.0; frame(none); CHECK(cloth.moving() == 0 && cloth.drawn().empty());
    }
    { // 10. As many as there is room for, against none.
        double cost[2]{};
        std::vector<ClothItem> items; for (std::uint32_t i = 0; i < kClothSlots + 5; ++i) { items.push_back(item(banner)); items.back().at = {2.0 * i - 128.0, 0.0, 0.0}; }
        for (int k = 0; k < 2; ++k) {
            const std::vector<ClothItem> nothing;
            auto f = start(k == 0 ? items : nothing); f.wind = 5.0f; f.fixture[2] = 3.0f;
            std::vector<double> t;
            for (int i = 0; i < 160; ++i) { f.time += 1.0 / 60.0; frame(f); if (i >= 40) t.push_back(wall); }
            time = f.time; CHECK(cloth.moving() == (k == 0 ? kClothSlots : 0));
            std::nth_element(t.begin(), t.begin() + 60, t.end()); cost[k] = t[60];
        }
        look();
        for (const auto& n : all) CHECK(std::isfinite(n.at[0]) && std::isfinite(n.at[1]) && std::isfinite(n.at[2]) && std::abs(n.at[1]) < 10.0f);
        std::printf("GPU: %.2f ms for %u cloths, %.2f without\n", cost[0], kClothSlots, cost[1]);
        CHECK(cost[0] - cost[1] < 4.0);
    }
    cloth.destroy();
    vmaDestroyBuffer(allocator, copy.buffer, copy.memory);
    d.vkDestroyFence(device, fence, nullptr); d.vkDestroyCommandPool(device, pool, nullptr);
    vmaDestroyAllocator(allocator);
    d.vkDestroyDevice(device, nullptr);
    if (messenger) it.vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
    it.vkDestroyInstance(instance, nullptr);
    std::printf("validation %s: %llu errors, %llu warnings\n", debug_utils ? "on" : "off", static_cast<unsigned long long>(g_val_errors.load()), static_cast<unsigned long long>(g_val_warnings.load()));
    CHECK(g_val_errors.load() == 0 && g_val_warnings.load() == 0);
    return 0;
}
