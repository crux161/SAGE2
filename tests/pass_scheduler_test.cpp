// SPDX-License-Identifier: Apache-2.0
// Unit tests for the M1 Vulkan 1.3+ Sync2 render-pass & barrier scheduler.
#include "render/pass_scheduler.hpp"
#include <array>
#include <cstdio>
#include <vector>

#define REQUIRE(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)

int main() {
    using namespace sage2::render;
    Sync2Scheduler sched;

    const auto accum = sched.register_image(reinterpret_cast<VkImage>(0x1001), VK_IMAGE_ASPECT_COLOR_BIT);
    const auto swap = sched.register_image(reinterpret_cast<VkImage>(0x2002), VK_IMAGE_ASPECT_COLOR_BIT);

    std::vector<VkImageMemoryBarrier2> barriers;

    // Pass 1: Compute path tracer writes HDR accum + G-buffer
    const auto gbuf = sched.register_image(reinterpret_cast<VkImage>(0x3003), VK_IMAGE_ASPECT_COLOR_BIT);
    const auto post = sched.register_image(reinterpret_cast<VkImage>(0x4004), VK_IMAGE_ASPECT_COLOR_BIT);
    const std::array<PassImageUse, 2> p1{{
        {accum, ImageUsage::ComputeStorageReadWrite},
        {gbuf, ImageUsage::ComputeStorageWrite},
    }};
    REQUIRE(sched.plan_pass(p1, barriers));
    REQUIRE(barriers.size() == 2);
    REQUIRE(barriers[0].oldLayout == VK_IMAGE_LAYOUT_UNDEFINED);
    REQUIRE(barriers[0].newLayout == VK_IMAGE_LAYOUT_GENERAL);
    REQUIRE(barriers[0].dstStageMask == VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);

    // Pass 1.5: Compute post-process reads accum + gbuf, writes post
    const std::array<PassImageUse, 3> p1b{{
        {accum, ImageUsage::ComputeSampledRead},
        {gbuf, ImageUsage::ComputeSampledRead},
        {post, ImageUsage::ComputeStorageWrite},
    }};
    REQUIRE(sched.plan_pass(p1b, barriers));
    REQUIRE(barriers.size() == 3);
    REQUIRE(barriers[0].newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    REQUIRE(barriers[2].newLayout == VK_IMAGE_LAYOUT_GENERAL);

    // Pass 2: Present pass reads post HDR + writes swapchain color attachment
    const std::array<PassImageUse, 2> p2{{
        {post, ImageUsage::FragmentSampledRead},
        {swap, ImageUsage::ColorAttachmentWrite},
    }};
    REQUIRE(sched.plan_pass(p2, barriers));
    REQUIRE(barriers.size() == 2);
    REQUIRE(barriers[0].oldLayout == VK_IMAGE_LAYOUT_GENERAL);
    REQUIRE(barriers[0].newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    REQUIRE(barriers[0].srcStageMask == VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
    REQUIRE(barriers[0].dstStageMask == VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    REQUIRE(barriers[1].newLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    // Redundant read-after-read on post emits 0 barriers
    const std::array<PassImageUse, 1> p2b{{{post, ImageUsage::FragmentSampledRead}}};
    REQUIRE(sched.plan_pass(p2b, barriers));
    REQUIRE(barriers.empty());

    // Pass 3: Capture + Present transitions on swapchain
    const std::array<PassImageUse, 1> p3{{{swap, ImageUsage::TransferSrc}}};
    REQUIRE(sched.plan_pass(p3, barriers));
    REQUIRE(barriers.size() == 1 && barriers[0].newLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

    const std::array<PassImageUse, 1> p4{{{swap, ImageUsage::Present}}};
    REQUIRE(sched.plan_pass(p4, barriers));
    REQUIRE(barriers.size() == 1 && barriers[0].newLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);

    // Invalid handle & Undefined transition rejected cleanly
    const std::array<PassImageUse, 1> bad_handle{{{99, ImageUsage::Present}}};
    REQUIRE(!sched.plan_pass(bad_handle, barriers));
    const std::array<PassImageUse, 1> bad_usage{{{swap, ImageUsage::Undefined}}};
    REQUIRE(!sched.plan_pass(bad_usage, barriers));

    std::puts("PASS M1 Sync2 render-pass & barrier scheduler");
    return 0;
}
