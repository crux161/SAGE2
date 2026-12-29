// SPDX-License-Identifier: Apache-2.0
// M5 Live Headless Vulkan 1.3+ RenderGraph Verification:
//   - Real VMA transient buffer allocation & physical slot aliasing across non-overlapping passes
//   - Real StagingRingBuffer upload -> device-local buffer -> aliased copy -> host readback
//   - Real Vulkan hardware VkQueryPool timestamps (VK_QUERY_TYPE_TIMESTAMP)
//   - Real VkPipelineCache creation + PipelineCacheEnvelope round-trip
//   - Memory that passes from one transient to the next waits for its last use
//   - Real VK_LAYER_KHRONOS_validation with synchronization validation (0 errors, 0 warnings)
#include "render/render_graph.hpp"
#include "render/gpu_infra.hpp"
#include "vk_validation.hpp"
#include <volk.h>
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

using namespace sage2::render;

namespace {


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

} // namespace

int main() {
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

    std::vector<const char*> enabled_inst_exts;
    const bool portability = has_inst_ext(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    if (portability) enabled_inst_exts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "sage2_m5_vk_graph";
    app.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.flags = portability ? VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR : 0;
    sage2::test::Validation validation;
    validation.ask(ici, enabled_inst_exts);

    VkInstance instance = VK_NULL_HANDLE;
    CHECK(vkCreateInstance(&ici, nullptr, &instance) == VK_SUCCESS);
    volkLoadInstance(instance);
    VolkInstanceTable it{};
    volkLoadInstanceTable(&it, instance);

    validation.listen(instance);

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
    validation.prove(physical, device, family);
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

    VkQueryPool ts_pool = VK_NULL_HANDLE;
    if (qfs[family].timestampValidBits > 0u) {
        VkQueryPoolCreateInfo qpci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpci.queryCount = 16u;
        CHECK(d.vkCreateQueryPool(device, &qpci, nullptr, &ts_pool) == VK_SUCCESS);
    }

    // 1. Verify VkPipelineCache + PipelineCacheEnvelope round-trip on live device.
    VkPipelineCache pc = VK_NULL_HANDLE;
    VkPipelineCacheCreateInfo pcci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    CHECK(d.vkCreatePipelineCache(device, &pcci, nullptr, &pc) == VK_SUCCESS);
    std::size_t pc_size = 0;
    CHECK(d.vkGetPipelineCacheData(device, pc, &pc_size, nullptr) == VK_SUCCESS);
    std::vector<std::uint8_t> pc_bytes(pc_size);
    if (pc_size > 0) CHECK(d.vkGetPipelineCacheData(device, pc, &pc_size, pc_bytes.data()) == VK_SUCCESS);
    PipelineCacheIdentity pc_id{props.vendorID, props.deviceID, {}};
    std::memcpy(pc_id.uuid, props.pipelineCacheUUID, sizeof(pc_id.uuid));
    auto env_blob = PipelineCacheEnvelope::pack(pc_id, pc_bytes);
    auto env_out = PipelineCacheEnvelope::validate_and_unpack(pc_id, env_blob);
    CHECK(env_out.has_value() && env_out->size() == pc_bytes.size());
    d.vkDestroyPipelineCache(device, pc, nullptr);

    // 2. Verify StagingRingBuffer + Live RenderGraph with VMA transient aliasing + hardware timestamps!
    StagingRingBuffer staging;
    CHECK(staging.init_vulkan(allocator, 256u * 1024u).has_value());
    constexpr std::uint64_t kPayloadBytes = 4096u;
    auto slice = staging.allocate(kPayloadBytes, 256u, 1u);
    CHECK(slice.has_value() && slice->mapped != nullptr);
    for (std::uint64_t i = 0; i < kPayloadBytes; ++i) {
        slice->mapped[i] = static_cast<std::uint8_t>((i * 37u + 13u) & 0xFFu);
    }
    CHECK(staging.flush(*slice) == VK_SUCCESS);

    // Host readback buffer
    VkBuffer readback_buf = VK_NULL_HANDLE;
    VmaAllocation readback_mem = VK_NULL_HANDLE;
    void* readback_ptr = nullptr;
    {
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.size = kPayloadBytes; bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo raci{};
        raci.usage = VMA_MEMORY_USAGE_AUTO;
        raci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo out{};
        CHECK(vmaCreateBuffer(allocator, &bci, &raci, &readback_buf, &readback_mem, &out) == VK_SUCCESS);
        readback_ptr = out.pMappedData;
    }

    RenderGraph rg;
    rg.attach_vulkan(device, &d, allocator, props.limits.timestampPeriod);

    GraphBufferDesc dev_desc{kPayloadBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false};
    GraphBufferDesc rb_desc{kPayloadBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true};
    // temp_a (pass 0->1) and temp_c (pass 2->3) have disjoint lifetimes & identical shape -> MUST alias to 1 VMA buffer!
    const auto temp_a = rg.create_buffer("temp_a", dev_desc, kGraphTransient);
    const auto temp_b = rg.create_buffer("temp_b", dev_desc, kGraphTransient);
    const auto temp_c = rg.create_buffer("temp_c", dev_desc, kGraphTransient);
    const auto rb_id = rg.import_buffer("readback", rb_desc, reinterpret_cast<std::uint64_t>(readback_buf),
                                        GraphAccess::Undefined, false);

    struct CopyCtx {
        StagingSlice slice;
        GraphResourceId a, b, c, rb;
    } cctx{*slice, temp_a, temp_b, temp_c, rb_id};

    const auto p0 = rg.add_pass("UploadToA", GraphPassKind::Transfer, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* u = static_cast<CopyCtx*>(ud);
            VkBufferCopy cp{u->slice.offset, 0u, u->slice.size};
            ctx.d->vkCmdCopyBuffer(ctx.cmd, u->slice.buffer, ctx.graph->vk_buffer(u->a), 1, &cp);
            return SAGE2_OK;
        }, &cctx);
    CHECK(rg.use(p0, temp_a, GraphAccess::BufferTransferDst) == SAGE2_OK);

    const auto p1 = rg.add_pass("CopyAToB", GraphPassKind::Transfer, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* u = static_cast<CopyCtx*>(ud);
            VkBufferCopy cp{0u, 0u, u->slice.size};
            ctx.d->vkCmdCopyBuffer(ctx.cmd, ctx.graph->vk_buffer(u->a), ctx.graph->vk_buffer(u->b), 1, &cp);
            return SAGE2_OK;
        }, &cctx);
    CHECK(rg.use(p1, temp_a, GraphAccess::BufferTransferSrc) == SAGE2_OK);
    CHECK(rg.use(p1, temp_b, GraphAccess::BufferTransferDst) == SAGE2_OK);

    const auto p2 = rg.add_pass("CopyBToC", GraphPassKind::Transfer, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* u = static_cast<CopyCtx*>(ud);
            VkBufferCopy cp{0u, 0u, u->slice.size};
            ctx.d->vkCmdCopyBuffer(ctx.cmd, ctx.graph->vk_buffer(u->b), ctx.graph->vk_buffer(u->c), 1, &cp);
            return SAGE2_OK;
        }, &cctx);
    CHECK(rg.use(p2, temp_b, GraphAccess::BufferTransferSrc) == SAGE2_OK);
    CHECK(rg.use(p2, temp_c, GraphAccess::BufferTransferDst) == SAGE2_OK);

    const auto p3 = rg.add_pass("ReadbackC", GraphPassKind::Transfer, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* u = static_cast<CopyCtx*>(ud);
            VkBufferCopy cp{0u, 0u, u->slice.size};
            ctx.d->vkCmdCopyBuffer(ctx.cmd, ctx.graph->vk_buffer(u->c), ctx.graph->vk_buffer(u->rb), 1, &cp);
            return SAGE2_OK;
        }, &cctx);
    CHECK(rg.use(p3, temp_c, GraphAccess::BufferTransferSrc) == SAGE2_OK);
    CHECK(rg.use(p3, rb_id, GraphAccess::BufferTransferDst) == SAGE2_OK);
    CHECK(rg.export_resource(rb_id, GraphAccess::BufferHostRead) == SAGE2_OK);

    CHECK(rg.compile(0) == SAGE2_OK);
    const auto st = rg.stats();
    CHECK(st.aliased_reuses >= 1u && st.bytes_saved >= kPayloadBytes);
    CHECK(rg.physical_slot(temp_a) == rg.physical_slot(temp_c));
    CHECK(rg.vk_buffer(temp_a) == rg.vk_buffer(temp_c) && rg.vk_buffer(temp_a) != rg.vk_buffer(temp_b));

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    CHECK(d.vkBeginCommandBuffer(cmd, &bi) == VK_SUCCESS);
    CHECK(rg.execute(1u, cmd, ts_pool) == SAGE2_OK);
    CHECK(d.vkEndCommandBuffer(cmd) == VK_SUCCESS);

    VkCommandBufferSubmitInfo cbsi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cbsi.commandBuffer = cmd;
    VkSubmitInfo2 si{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    si.commandBufferInfoCount = 1; si.pCommandBufferInfos = &cbsi;
    CHECK(d.vkQueueSubmit2(queue, 1, &si, fence) == VK_SUCCESS);
    CHECK(d.vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS);

    if (ts_pool) rg.resolve_gpu_timestamps(ts_pool);
    CHECK(vmaInvalidateAllocation(allocator, readback_mem, 0, VK_WHOLE_SIZE) == VK_SUCCESS);
    const auto* out_bytes = static_cast<const std::uint8_t*>(readback_ptr);
    for (std::uint64_t i = 0; i < kPayloadBytes; ++i) {
        CHECK(out_bytes[i] == static_cast<std::uint8_t>((i * 37u + 13u) & 0xFFu));
    }

    // 3. Memory changes hands three times, and nothing else in this graph makes the next user wait for the last one:
    //    an image written twice, a buffer written twice, and a buffer that was only read before it is written again.
    {
        RenderGraph hands;
        hands.attach_vulkan(device, &d, allocator, props.limits.timestampPeriod);
        const GraphImageDesc picture{64, 64, 1, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 4};
        const GraphBufferDesc small{kPayloadBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, false}, both{kPayloadBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false};
        const GraphBufferDesc sink{kPayloadBytes * 2, VK_BUFFER_USAGE_TRANSFER_DST_BIT, false};
        struct Step { StagingSlice slice; GraphResourceId from, to; };
        std::vector<Step> steps; steps.reserve(8);
        const auto clear = [&](const char* name, GraphResourceId to) {
            steps.push_back({*slice, {}, to});
            const auto pass = hands.add_pass(name, GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                const VkClearColorValue black{}; const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                ctx.d->vkCmdClearColorImage(ctx.cmd, reinterpret_cast<VkImage>(ctx.graph->native_handle(static_cast<Step*>(ud)->to)), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
                return SAGE2_OK;
            }, &steps.back());
            CHECK(hands.use(pass, to, GraphAccess::ImageTransferDst) == SAGE2_OK);
        };
        const auto fill = [&](const char* name, GraphResourceId to) {
            steps.push_back({*slice, {}, to});
            const auto pass = hands.add_pass(name, GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
                const auto& s = *static_cast<Step*>(ud); const VkBufferCopy cp{s.slice.offset, 0u, s.slice.size};
                ctx.d->vkCmdCopyBuffer(ctx.cmd, s.slice.buffer, ctx.graph->vk_buffer(s.to), 1, &cp);
                return SAGE2_OK;
            }, &steps.back());
            CHECK(hands.use(pass, to, GraphAccess::BufferTransferDst) == SAGE2_OK);
        };
        const auto first = hands.create_image("first", picture, kGraphTransient), second = hands.create_image("second", picture, kGraphTransient);
        const auto small_a = hands.create_buffer("small_a", small, kGraphTransient), small_b = hands.create_buffer("small_b", small, kGraphTransient);
        const auto read = hands.create_buffer("read", both, kGraphTransient), out = hands.create_buffer("out", sink, kGraphTransient), after = hands.create_buffer("after", both, kGraphTransient);
        clear("ClearFirst", first); clear("ClearSecond", second);
        fill("FillSmallA", small_a); fill("FillSmallB", small_b);
        fill("FillRead", read);
        steps.push_back({*slice, read, out});
        const auto copy = hands.add_pass("ReadIt", GraphPassKind::Transfer, GraphQueueKind::Graphics, [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            const auto& s = *static_cast<Step*>(ud); const VkBufferCopy cp{0u, 0u, s.slice.size};
            ctx.d->vkCmdCopyBuffer(ctx.cmd, ctx.graph->vk_buffer(s.from), ctx.graph->vk_buffer(s.to), 1, &cp);
            return SAGE2_OK;
        }, &steps.back());
        CHECK(hands.use(copy, read, GraphAccess::BufferTransferSrc) == SAGE2_OK && hands.use(copy, out, GraphAccess::BufferTransferDst) == SAGE2_OK);
        fill("FillAfter", after);
        CHECK(hands.compile(1u) == SAGE2_OK);
        CHECK(hands.native_handle(first) == hands.native_handle(second) && hands.vk_buffer(small_a) == hands.vk_buffer(small_b) && hands.vk_buffer(read) == hands.vk_buffer(after));
        CHECK(hands.stats().aliased_reuses == 3u);
        CHECK(d.vkResetFences(device, 1, &fence) == VK_SUCCESS);
        CHECK(d.vkBeginCommandBuffer(cmd, &bi) == VK_SUCCESS);
        CHECK(hands.execute(2u, cmd, VK_NULL_HANDLE) == SAGE2_OK);
        CHECK(d.vkEndCommandBuffer(cmd) == VK_SUCCESS);
        CHECK(d.vkQueueSubmit2(queue, 1, &si, fence) == VK_SUCCESS);
        CHECK(d.vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS);
        hands.detach_vulkan();
    }

    CHECK(staging.reclaim(1u) == 1u && staging.used_bytes() == 0u);

    // Deferred destruction cleanup proof.
    DeferredDestructionQueue dq;
    dq.retire_buffer(1u, allocator, readback_buf, readback_mem);
    CHECK(dq.reclaim(1u) == 1u && dq.pending_count() == 0u);

    rg.detach_vulkan();
    staging.shutdown();
    if (ts_pool) d.vkDestroyQueryPool(device, ts_pool, nullptr);
    d.vkDestroyFence(device, fence, nullptr);
    d.vkDestroyCommandPool(device, pool, nullptr);
    vmaDestroyAllocator(allocator);
    d.vkDestroyDevice(device, nullptr);
    validation.close(instance);
    it.vkDestroyInstance(instance, nullptr);

    validation.passed();
    std::printf("PASS m5.vulkan-graph-live (device=%s, aliased_reuses=%u, bytes_saved=%llu, barriers=%u, validation=0/0)\n",
                props.deviceName, st.aliased_reuses,
                static_cast<unsigned long long>(st.bytes_saved), st.barrier_count);
    return 0;
}
