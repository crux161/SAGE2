// SPDX-License-Identifier: Apache-2.0
// Validation for GPU tests that make their own device: core and synchronization checks, and proof that they are on.
// A Mac forgives missing barriers, so a test there only means something if the validation layer has looked at it.
#pragma once
#include "check.h"
#include "render/portability.hpp"
#include <volk.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

namespace sage2::test {
class Validation {
public:
    // Asks for the layer on an instance that is about to be made. Without the layer the test fails: it would prove little.
    void ask(VkInstanceCreateInfo& ici, std::vector<const char*>& extensions) {
        std::uint32_t n = 0;
        CHECK(vkEnumerateInstanceLayerProperties(&n, nullptr) == VK_SUCCESS);
        std::vector<VkLayerProperties> layers(n);
        CHECK(vkEnumerateInstanceLayerProperties(&n, layers.data()) == VK_SUCCESS);
        bool found = false;
        for (const auto& l : layers) found |= std::strcmp(l.layerName, kLayer) == 0;
        if (!found) std::fprintf(stderr, "%s is not installed; it comes with the Vulkan SDK\n", kLayer);
        CHECK(found);
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME); extensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
        features_.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT; talk_.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
        features_.enabledValidationFeatureCount = 1; features_.pEnabledValidationFeatures = &kSync;
        talk_.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        talk_.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        talk_.pfnUserCallback = heard; talk_.pUserData = this; talk_.pNext = &features_;
        ici.enabledLayerCount = 1; ici.ppEnabledLayerNames = &kLayer; ici.pNext = &talk_;
        ici.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size()); ici.ppEnabledExtensionNames = extensions.data();
    }
    // After volkLoadInstance().
    void listen(VkInstance instance) {
        auto alone = talk_; alone.pNext = nullptr;
        CHECK(vkCreateDebugUtilsMessengerEXT(instance, &alone, nullptr, &messenger_) == VK_SUCCESS);
    }
    // Records two writes to one buffer, with a barrier between them and without. Nothing is submitted.
    void prove(VkPhysicalDevice gpu, VkDevice device, std::uint32_t family) {
        VkBufferCreateInfo bci{}; bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bci.size = 256; bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VkBuffer buffer{}; CHECK(vkCreateBuffer(device, &bci, nullptr, &buffer) == VK_SUCCESS);
        VkMemoryRequirements need{}; vkGetBufferMemoryRequirements(device, buffer, &need);
        VkPhysicalDeviceMemoryProperties kinds{}; vkGetPhysicalDeviceMemoryProperties(gpu, &kinds);
        VkMemoryAllocateInfo mai{}; mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO; mai.allocationSize = need.size;
        while (mai.memoryTypeIndex < kinds.memoryTypeCount && !(need.memoryTypeBits >> mai.memoryTypeIndex & 1u)) ++mai.memoryTypeIndex;
        VkDeviceMemory memory{}; CHECK(vkAllocateMemory(device, &mai, nullptr, &memory) == VK_SUCCESS);
        CHECK(vkBindBufferMemory(device, buffer, memory, 0) == VK_SUCCESS);
        VkCommandPoolCreateInfo cpci{}; cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO; cpci.queueFamilyIndex = family;
        VkCommandPool pool{}; CHECK(vkCreateCommandPool(device, &cpci, nullptr, &pool) == VK_SUCCESS);
        for (const bool waits : {true, false}) {
            VkCommandBufferAllocateInfo cbai{}; cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO; cbai.commandPool = pool; cbai.commandBufferCount = 1;
            VkCommandBuffer cmd{}; CHECK(vkAllocateCommandBuffers(device, &cbai, &cmd) == VK_SUCCESS);
            VkCommandBufferBeginInfo begin{}; begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            CHECK(vkBeginCommandBuffer(cmd, &begin) == VK_SUCCESS);
            caught_ = 0; planted_ = !waits;
            vkCmdFillBuffer(cmd, buffer, 0, VK_WHOLE_SIZE, 1);
            if (waits) {
                VkMemoryBarrier b{}; b.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER; b.srcAccessMask = b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
            }
            vkCmdFillBuffer(cmd, buffer, 0, VK_WHOLE_SIZE, 2);
            CHECK(vkEndCommandBuffer(cmd) == VK_SUCCESS);
            planted_ = false;
            if (!waits && caught_ == 0) std::fprintf(stderr, "synchronization validation is off: a planted missing barrier was not reported\n");
            CHECK(waits || caught_ > 0);
        }
        vkDestroyCommandPool(device, pool, nullptr); vkDestroyBuffer(device, buffer, nullptr); vkFreeMemory(device, memory, nullptr);
        proven_ = true;
    }
    // Before the instance goes.
    void close(VkInstance instance) { vkDestroyDebugUtilsMessengerEXT(instance, messenger_, nullptr); }
    // After it has gone.
    void passed() const {
        std::printf("core and synchronization validation: %llu errors, %llu warnings\n", static_cast<unsigned long long>(errors_.load()), static_cast<unsigned long long>(warnings_.load()));
        CHECK(proven_ && errors_.load() == 0 && warnings_.load() == 0);
    }

private:
    static VKAPI_ATTR VkBool32 VKAPI_CALL heard(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
        auto& v = *static_cast<Validation*>(user);
        const char* text = data && data->pMessage ? data->pMessage : "";
        const char* name = data && data->pMessageIdName ? data->pMessageIdName : "";
        if (v.planted_ && std::strstr(name, "SYNC-HAZARD-WRITE-AFTER-WRITE")) { ++v.caught_; return VK_FALSE; }
        const bool error = (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0;
        if (!error && render::only_dropped_portability(text)) return VK_FALSE;
        ++(error ? v.errors_ : v.warnings_);
        std::fprintf(stderr, "VK %s: %s: %s\n", error ? "ERROR" : "WARN", name, text);
        return VK_FALSE;
    }
    static constexpr const char* kLayer = "VK_LAYER_KHRONOS_validation";
    static constexpr VkValidationFeatureEnableEXT kSync = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT features_{};
    VkDebugUtilsMessengerCreateInfoEXT talk_{};
    VkDebugUtilsMessengerEXT messenger_{};
    std::atomic<std::uint64_t> errors_{0}, warnings_{0};
    std::atomic<std::uint32_t> caught_{0};
    std::atomic<bool> planted_{false};
    bool proven_{};
};
} // namespace sage2::test
