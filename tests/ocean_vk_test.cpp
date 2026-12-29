// SPDX-License-Identifier: Apache-2.0
// M9 water, far field, GPU half, run by the engine's own class through its graph:
//   - the drawn surface is the one bodies float on (engine/src/world/ocean.cpp), from every render origin
//   - rays meet that surface, from above and from below, and do not pass through crests
//   - whitecaps grow with the wind; without a sea the water is a plane
#include "render/portability.hpp"
#include "render/ocean.hpp"
#include "world/generator.hpp"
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
struct Ask { Vec4 a, b; };
// The beach of sea_test.cpp: along x at z = 400 m, 1 in 10, 60 m deep at most.
constexpr std::uint32_t kWide = 400, kDeep = 300;
sage2::world::ShoreMap beach() {
    std::vector<float> h(std::size_t{kWide} * kDeep);
    for (std::uint32_t z = 0; z < kDeep; ++z) for (std::uint32_t x = 0; x < kWide; ++x) h[std::size_t{z} * kWide + x] = std::max((400.0f - static_cast<float>(z) * 8.0f) * 0.1f, -60.0f);
    return sage2::world::ShoreMap::build(std::move(h), kWide, kDeep, 0.0, 0.0);
}
Sage2WeatherState weather(float x, float z, double time) { Sage2WeatherState s{}; s.sea_wind_x = x; s.sea_wind_z = z; s.time_s = time; return s; }
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 7);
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
    app.pApplicationName = "sage2_ocean_test";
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

    const std::vector<std::uint32_t> code[6] = {spirv(argv[1]), spirv(argv[2]), spirv(argv[3]), spirv(argv[4]), spirv(argv[5]), spirv(argv[6])};
    Ocean ocean;
    CHECK(ocean.initialize(device, &d, allocator, VK_NULL_HANDLE, {code[1], code[2], code[3], code[4], code[5]}));
    constexpr std::uint32_t kAsk = 16384;
    Shared in = shared(kAsk * sizeof(Ask), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT), out = shared(kAsk * sizeof(Vec4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    struct Slot { std::uint32_t binding; VkDescriptorType type; };
    constexpr Slot slots[7] = {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, {20, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER}, {21, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER},
                               {22, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE}, {23, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE}, {24, VK_DESCRIPTOR_TYPE_SAMPLER}};
    VkDescriptorSetLayoutBinding lb[7]{};
    for (std::uint32_t i = 0; i < 7; ++i) lb[i] = {slots[i].binding, slots[i].type, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; li.bindingCount = 7; li.pBindings = lb;
    VkDescriptorSetLayout layout{};
    CHECK(d.vkCreateDescriptorSetLayout(device, &li, nullptr, &layout) == VK_SUCCESS);
    const VkDescriptorPoolSize sizes[4] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2}, {VK_DESCRIPTOR_TYPE_SAMPLER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3}};
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dpi.maxSets = 1; dpi.poolSizeCount = 4; dpi.pPoolSizes = sizes;
    VkDescriptorPool sets_pool{};
    CHECK(d.vkCreateDescriptorPool(device, &dpi, nullptr, &sets_pool) == VK_SUCCESS);
    VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; sa.descriptorPool = sets_pool; sa.descriptorSetCount = 1; sa.pSetLayouts = &layout;
    VkDescriptorSet set{};
    CHECK(d.vkAllocateDescriptorSets(device, &sa, &set) == VK_SUCCESS);
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pli.setLayoutCount = 1; pli.pSetLayouts = &layout;
    VkPipelineLayout pl{};
    CHECK(d.vkCreatePipelineLayout(device, &pli, nullptr, &pl) == VK_SUCCESS);
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; mi.codeSize = code[0].size() * 4; mi.pCode = code[0].data();
    VkShaderModule module{};
    CHECK(d.vkCreateShaderModule(device, &mi, nullptr, &module) == VK_SUCCESS);
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; ci.layout = pl;
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "sea_test_main", nullptr};
    VkPipeline pipeline{};
    CHECK(d.vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline) == VK_SUCCESS);

    std::uint64_t serial = 0;
    struct Work { const VolkDeviceTable* d; VkPipeline pipeline; VkPipelineLayout pl; VkDescriptorSet set; std::uint32_t groups; } work{&d, pipeline, pl, set, 1};
    // One frame of the engine's passes, then the questions, answered from what the passes made.
    const auto frame = [&](const SeaFrame& f, const std::vector<Ask>& questions) {
        CHECK(ocean.plan(f) && questions.size() <= kAsk);
        std::vector<Ask> padded = questions; padded.resize(kAsk, Ask{});
        std::memcpy(in.mapped, padded.data(), kAsk * sizeof(Ask));
        const VkDescriptorBufferInfo b[4] = {{in.buffer, 0, VK_WHOLE_SIZE}, {out.buffer, 0, VK_WHOLE_SIZE}, {ocean.uniforms(), 0, VK_WHOLE_SIZE}, {ocean.shore(), 0, VK_WHOLE_SIZE}};
        const VkDescriptorImageInfo im[3] = {{VK_NULL_HANDLE, ocean.waves_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {VK_NULL_HANDLE, ocean.foam_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {ocean.sampler(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}};
        VkWriteDescriptorSet w[7]{};
        for (std::uint32_t i = 0; i < 7; ++i) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, slots[i].binding, 0, 1, slots[i].type, i > 3 ? &im[i - 4] : nullptr, i > 3 ? nullptr : &b[i], nullptr};
        d.vkUpdateDescriptorSets(device, 7, w, 0, nullptr);
        RenderGraph rg; rg.attach_vulkan(device, &d, allocator, props.limits.timestampPeriod);
        const auto rg_answer = rg.import_buffer("answers", {kAsk * sizeof(Vec4), 0}, reinterpret_cast<std::uint64_t>(out.buffer), GraphAccess::Undefined, false);
        work.groups = static_cast<std::uint32_t>((questions.size() + 63) / 64);
        ocean.record(rg);
        const auto ask = rg.add_pass("Ask", GraphPassKind::Compute, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* user) noexcept -> Sage2Result {
            const auto& c = *static_cast<const Work*>(user);
            c.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, c.pipeline);
            c.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, c.pl, 0, 1, &c.set, 0, nullptr);
            c.d->vkCmdDispatch(ctx.cmd, c.groups, 1, 1);
            return SAGE2_OK;
        }, &work);
        for (const auto id : {ocean.rg_waves, ocean.rg_foam}) CHECK(rg.use(ask, id, GraphAccess::ComputeSampledRead) == SAGE2_OK);
        CHECK(rg.use(ask, ocean.rg_shore, GraphAccess::BufferStorageRead) == SAGE2_OK && rg.use(ask, rg_answer, GraphAccess::BufferStorageWrite) == SAGE2_OK);
        ocean.release(rg);
        CHECK(rg.export_resource(rg_answer, GraphAccess::BufferHostRead) == SAGE2_OK && rg.compile(serial) == SAGE2_OK);
        submit([&] { CHECK(rg.execute(++serial, cmd) == SAGE2_OK); });
        std::vector<Vec4> said(questions.size());
        std::memcpy(said.data(), out.mapped, said.size() * sizeof(Vec4));
        return said;
    };

    using sage2::world::kSeaLevel;
    const auto shore = beach();
    sage2::world::Sea sea;
    std::mt19937 random{7};
    const auto between = [&](double a, double b) { return a + (b - a) * (static_cast<double>(random()) / 4294967296.0); };
    const auto at = [&](float wx, float wz, double time, double ox, double oz) {
        SeaFrame f{}; f.shore = &shore; f.model = sage2::world::sea_model(wx, wz, shore); f.time = time;
        f.origin[0] = ox; f.origin[2] = oz; f.eye[0] = ox; f.eye[2] = oz; f.eye[1] = 5.0;
        return f;
    };

    // 1. The surface that is drawn is the one that carries bodies: in open water, in the surf and on the beach, at two origins.
    for (const auto& [name, z0, z1] : {std::tuple{"open water", 900.0, 2300.0}, std::tuple{"near the beach", 385.0, 500.0}}) for (const double ox : {1000.0, 2560.5}) {
        const double oz = 700.0, time = 1234.5;
        std::vector<Ask> q; std::vector<sage2::world::SeaPoint> want;
        for (int i = 0; i < 4000; ++i) {
            const double x = between(50.0, 3100.0), z = between(z0, z1);
            want.push_back(sea.sample(shore, weather(3.0f, -11.0f, time), x, z));
            q.push_back({{static_cast<float>(x - ox), 0, static_cast<float>(z - oz), 0}, {0, 0, 0, 0}});
        }
        const auto got = frame(at(3.0f, -11.0f, time, ox, oz), q);
        double off = 0, all = 0, worst = 0, slope_off = 0, slope_all = 0;
        for (std::size_t i = 0; i < got.size(); ++i) {
            const double h = want[i].height - kSeaLevel, e = double{got[i].x} - h;
            off += e * e; all += h * h; worst = std::max(worst, std::abs(e));
            const double sx = -double{want[i].normal.x} / double{want[i].normal.y}, sz = -double{want[i].normal.z} / double{want[i].normal.y};
            slope_off += (double{got[i].y} - sx) * (double{got[i].y} - sx) + (double{got[i].z} - sz) * (double{got[i].z} - sz); slope_all += sx * sx + sz * sz;
        }
        const double n = static_cast<double>(got.size());
        std::printf("%s, origin %.1f: heights differ by %.4f of %.3f m rms, %.3f at most; slopes by %.4f of %.4f\n", name, ox, std::sqrt(off / n), std::sqrt(all / n), worst, std::sqrt(slope_off / n), std::sqrt(slope_all / n));
        CHECK(std::sqrt(off / all) < 0.02 && worst < 0.10 && std::sqrt(slope_off / slope_all) < 0.10);
    }

    // 2. Rays from 1 to 30 m above and from below meet the surface, the first time it is in their way.
    for (const bool below : {false, true}) {
        const auto f = at(4.0f, -14.0f, 300.25, 1500.0, 1500.0);
        std::vector<Ask> rays;
        for (int i = 0; i < 400; ++i) {
            const double y = below ? -between(3.5, 12.0) : between(3.5, 30.0), turn = between(0.0, 6.2831853), dip = between(0.03, 0.9);
            const double flat = std::sqrt(1.0 - dip * dip);
            rays.push_back({{static_cast<float>(between(-400.0, 400.0)), static_cast<float>(y), static_cast<float>(between(-400.0, 400.0)), 1},
                            {static_cast<float>(std::cos(turn) * flat), static_cast<float>(below ? dip : -dip), static_cast<float>(std::sin(turn) * flat), 2000}});
        }
        const auto met = frame(f, rays);
        std::vector<Ask> before; int missed = 0, loose = 0; double worst = 0;
        for (std::size_t i = 0; i < rays.size(); ++i) {
            if (met[i].x < 0.5f || (met[i].w > 0.5f) != below) { ++missed; continue; }
            worst = std::max(worst, std::abs(double{met[i].z})); loose += std::abs(met[i].z) > 0.05f;
        }
        for (std::size_t i = 0; i < rays.size(); ++i) for (int k = 0; k < 40; ++k) { // the way there, with every ripple in it
            const float t = met[i].y * static_cast<float>(k) / 40.0f;
            before.push_back({{rays[i].a.x + rays[i].b.x * t, 0, rays[i].a.z + rays[i].b.z * t, 0}, {t * 1e-3f, -1, 0, 0}});
        }
        const auto surface = frame(f, before);
        int through = 0;
        for (std::size_t i = 0; i < rays.size(); ++i) {
            bool passed = false;
            for (std::size_t k = 0; k < 40; ++k) {
                const float y = rays[i].a.y + rays[i].b.y * met[i].y * static_cast<float>(k) / 40.0f, gap = y - surface[i * 40 + k].x;
                passed |= below ? gap > 0.05f : gap < -0.05f;
            }
            through += passed;
        }
        std::printf("rays from %s: %d of 400 missed, %d end more than 5 cm off (worst %.3f m), %d went through a crest\n", below ? "below" : "above", missed, loose, worst, through);
        CHECK(missed == 0 && loose <= 8 && through <= 12);
    }

    // 3. Whitecaps: none in a breeze, more with every step of the wind. Seen from far away the waves are gone.
    double was = -1.0;
    for (const float wind : {4.0f, 8.0f, 12.0f, 16.0f, 20.0f, 24.0f}) {
        std::vector<Ask> q;
        for (int i = 0; i < 16384; ++i) q.push_back({{static_cast<float>(between(-1400, 1400)), 0, static_cast<float>(between(300, 1500)), 0}, {0, -1, 0, 0}});
        std::vector<Vec4> got;
        for (int i = 0; i < 180; ++i) got = frame(at(0.0f, -wind, 500.0 + i / 30.0, 1500.0, 700.0), i == 179 ? q : std::vector<Ask>{q[0]});
        double white = 0;
        for (const auto& g : got) { white += double{g.w}; CHECK(g.w >= 0.0f && g.w <= 1.0f); }
        white /= static_cast<double>(got.size());
        const double law = 3.84e-6 * std::pow(double{wind}, 3.41); // Monahan and O'Muircheartaigh, 1980
        std::printf("wind %4.1f m/s: %.2f %% white, measured at sea %.2f %%\n", static_cast<double>(wind), white * 100, law * 100);
        CHECK(white > was - 1e-6 && white < law * 1.6 + 0.002 && white > law * 0.6 - 0.002);
        was = white;
    }
    const auto far = frame(at(0.0f, -22.0f, 506.0, 1500.0, 700.0), {{{100, 0, 900, 0}, {1000, -1, 0, 0}}});
    CHECK(std::abs(far[0].x) < 1e-3f);

    // 4. The cost of a frame, by whole submissions: solving the waves against an eye so far away that they are left alone.
    double cost[2]{};
    for (int k = 0; k < 2; ++k) {
        std::vector<double> t;
        for (int i = 0; i < 240; ++i) { auto f = at(0.0f, -9.0f, 700.0 + i / 60.0, 1500.0, 700.0); if (k) f.eye[1] = 9000.0; (void)frame(f, {Ask{}}); if (i >= 40) t.push_back(wall); }
        std::nth_element(t.begin(), t.begin() + 100, t.end());
        cost[k] = t[100];
    }
    std::printf("GPU: %.2f ms with the waves solved, %.2f without\n", cost[0], cost[1]);
    CHECK(cost[0] - cost[1] < 3.0);

    // 5. A world without a sea: water is a plane.
    SeaFrame none{}; none.time = 3.0; none.eye[1] = 5.0;
    const auto plain = frame(none, {{{0, 10, 0, 1}, {0.6f, -0.8f, 0, 100}}, {{0, 10, 0, 1}, {0.6f, 0.8f, 0, 100}}});
    CHECK(plain[0].x > 0.5f && std::abs(plain[0].y - 12.5f) < 1e-3f && plain[1].x < 0.5f);

    ocean.destroy();
    d.vkDestroyPipeline(device, pipeline, nullptr); d.vkDestroyShaderModule(device, module, nullptr); d.vkDestroyPipelineLayout(device, pl, nullptr);
    d.vkDestroyDescriptorPool(device, sets_pool, nullptr); d.vkDestroyDescriptorSetLayout(device, layout, nullptr);
    for (const Shared* s : {&in, &out}) vmaDestroyBuffer(allocator, s->buffer, s->memory);
    d.vkDestroyFence(device, fence, nullptr); d.vkDestroyCommandPool(device, pool, nullptr);
    vmaDestroyAllocator(allocator);
    d.vkDestroyDevice(device, nullptr);
    if (messenger) it.vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
    it.vkDestroyInstance(instance, nullptr);
    std::printf("validation %s: %llu errors, %llu warnings\n", debug_utils ? "on" : "off", static_cast<unsigned long long>(g_val_errors.load()), static_cast<unsigned long long>(g_val_warnings.load()));
    CHECK(g_val_errors.load() == 0 && g_val_warnings.load() == 0);
    return 0;
}
