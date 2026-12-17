// SPDX-License-Identifier: Apache-2.0
// Lightweight M1 Vulkan 1.3+ Sync2 render-pass & barrier scheduler (~200 LOC).
// Salvages resource-state and hazard-tracking discipline from legacy SAGE
// sage_render_graph.c without recreating a multi-backend RHI graph framework.
#pragma once

#include <vulkan/vulkan_core.h>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace sage2::render {

enum class ImageUsage : std::uint8_t {
    Undefined = 0,
    ComputeStorageWrite,
    ComputeStorageReadWrite,
    ComputeSampledRead,
    FragmentSampledRead,
    ColorAttachmentWrite,
    DepthAttachmentReadWrite,
    TransferSrc,
    TransferDst,
    Present,
};

struct ImageState {
    VkImage image{};
    VkImageAspectFlags aspect{VK_IMAGE_ASPECT_COLOR_BIT};
    VkImageLayout layout{VK_IMAGE_LAYOUT_UNDEFINED};
    VkPipelineStageFlags2 stage{VK_PIPELINE_STAGE_2_NONE};
    VkAccessFlags2 access{0};
    ImageUsage usage{ImageUsage::Undefined};
};

struct PassImageUse {
    std::uint32_t handle{};
    ImageUsage usage{ImageUsage::Undefined};
};

class Sync2Scheduler {
public:
    static constexpr std::uint32_t kInvalid = UINT32_MAX;

    void reset() noexcept { images_.clear(); pending_.clear(); }

    [[nodiscard]] std::uint32_t register_image(VkImage image, VkImageAspectFlags aspect,
                                               VkImageLayout initial_layout = VK_IMAGE_LAYOUT_UNDEFINED,
                                               VkPipelineStageFlags2 initial_stage = VK_PIPELINE_STAGE_2_NONE,
                                               VkAccessFlags2 initial_access = 0) {
        const auto id = static_cast<std::uint32_t>(images_.size());
        images_.push_back(ImageState{image, aspect, initial_layout, initial_stage, initial_access,
                                     initial_layout == VK_IMAGE_LAYOUT_UNDEFINED ? ImageUsage::Undefined : ImageUsage::Present});
        return id;
    }

    // Plans all Sync2 image barriers required to enter a pass with the given resource uses.
    // Returns false if any handle is out of bounds or requests an invalid Undefined transition.
    [[nodiscard]] bool plan_pass(std::span<const PassImageUse> uses,
                                 std::vector<VkImageMemoryBarrier2>& out_barriers) {
        out_barriers.clear();
        for (const auto& use : uses) {
            if (use.handle >= images_.size() || use.usage == ImageUsage::Undefined) return false;
            auto& cur = images_[use.handle];
            const auto dst = resolve(use.usage);

            const bool layout_changed = (cur.layout != dst.layout);
            const bool prev_wrote = is_write_access(cur.access);
            const bool next_writes = is_write_access(dst.access);
            if (!layout_changed && !prev_wrote && !next_writes) {
                cur.stage |= dst.stage;
                cur.access |= dst.access;
                cur.usage = use.usage;
                continue;
            }

            VkImageMemoryBarrier2 b{};
            b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            b.srcStageMask = cur.stage == 0 ? VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT : cur.stage;
            b.srcAccessMask = cur.access;
            b.dstStageMask = dst.stage;
            b.dstAccessMask = dst.access;
            b.oldLayout = cur.layout;
            b.newLayout = dst.layout;
            b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = cur.image;
            b.subresourceRange = {cur.aspect, 0, 1, 0, 1};
            out_barriers.push_back(b);

            cur.layout = dst.layout;
            cur.stage = dst.stage;
            cur.access = dst.access;
            cur.usage = use.usage;
        }
        return true;
    }

    [[nodiscard]] const ImageState* state(std::uint32_t handle) const noexcept {
        return handle < images_.size() ? &images_[handle] : nullptr;
    }

private:
    struct Resolved {
        VkImageLayout layout;
        VkPipelineStageFlags2 stage;
        VkAccessFlags2 access;
    };

    static constexpr bool is_write_access(VkAccessFlags2 access) noexcept {
        constexpr VkAccessFlags2 kWriteMask =
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT |
            VK_ACCESS_2_SHADER_WRITE_BIT |
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_2_TRANSFER_WRITE_BIT;
        return (access & kWriteMask) != 0;
    }

    static constexpr Resolved resolve(ImageUsage usage) noexcept {
        switch (usage) {
        case ImageUsage::ComputeStorageWrite:
            return {VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
        case ImageUsage::ComputeStorageReadWrite:
            return {VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                    VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
        case ImageUsage::ComputeSampledRead:
            return {VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
        case ImageUsage::FragmentSampledRead:
            return {VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
        case ImageUsage::ColorAttachmentWrite:
            return {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
        case ImageUsage::DepthAttachmentReadWrite:
            return {VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
        case ImageUsage::TransferSrc:
            return {VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                    VK_ACCESS_2_TRANSFER_READ_BIT};
        case ImageUsage::TransferDst:
            return {VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT};
        case ImageUsage::Present:
            return {VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_NONE, 0};
        default:
            return {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, 0};
        }
    }

    std::vector<ImageState> images_;
    std::vector<VkImageMemoryBarrier2> pending_;
};

} // namespace sage2::render
