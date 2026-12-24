// SPDX-License-Identifier: Apache-2.0
// Runs ReShade FX techniques as render graph passes between tonemapping and the HUD.
// Frame protocol, all on the render thread:
//   prepare()   after the frame fence: hot reload, rebuilds, uniforms; false = nothing to run
//   target()    the graph image the tonemapped picture must be rendered into
//   record()    adds the effect passes; output()/output_view() then hold the result
//   submitted() once the command buffer is certain to execute
#pragma once
#ifdef SAGE2_WITH_GRAPHICS
#include "render_graph.hpp"
#include "gpu_infra.hpp"
#include <sage2/sage2_fx_abi.h>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace sage2::render {

struct FxDevice {
    const VolkInstanceTable* i{};
    const VolkDeviceTable* d{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VmaAllocator allocator{};
    VkPipelineCache cache{};
};

struct FxFrame {
    enum class Depth : std::uint32_t { None, ViewDistance, RayDistance, ReverseZ };
    std::uint32_t render_width{}, render_height{};
    Depth depth{Depth::None};
    GraphResourceId rg_depth{}, rg_software_depth{};
    VkImageView depth_view{};
    VkBuffer software_depth{};
    float tan_half_width{1.0f}, tan_half_height{1.0f}, near_z{0.1f}, far_z{1000.0f}; // RayDistance, ReverseZ
};

#ifdef SAGE2_WITH_RESHADE_FX

class ReshadeFx {
public:
    ReshadeFx();
    ~ReshadeFx(); // the device must be idle
    ReshadeFx(const ReshadeFx&) = delete;
    ReshadeFx& operator=(const ReshadeFx&) = delete;

    [[nodiscard]] bool prepare(const FxDevice& device, std::uint32_t width, std::uint32_t height, VkFormat swapchain_format);
    [[nodiscard]] GraphResourceId target(RenderGraph& graph);
    [[nodiscard]] VkImageView target_view() const noexcept;
    [[nodiscard]] Sage2Result record(RenderGraph& graph, const FxFrame& frame);
    [[nodiscard]] GraphResourceId output() const noexcept;
    [[nodiscard]] VkImageView output_view() const noexcept; // decodes to linear unless deep_color()
    // This frame's back buffer is kDeepColor and holds sRGB-encoded values: every enabled effect can work on
    // one. Otherwise it is 8-bit, with the swapchain's channel order and sRGB views.
    [[nodiscard]] bool deep_color() const noexcept;
    static constexpr VkFormat kDeepColor = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    void submitted() noexcept;
    void measured(std::span<const Sage2GpuPassTiming> passes) noexcept;
    void destroy_gpu() noexcept; // the device must be idle

    [[nodiscard]] Sage2FxSettings settings() const noexcept;
    Result<void> set_settings(const Sage2FxSettings& value);
    Result<void> add_search_path(const std::filesystem::path& directory);
    Result<void> set_definition(std::string_view name, std::string_view value);
    Result<void> load(const std::filesystem::path& file, Sage2FxEffect& id);
    Result<void> unload(Sage2FxEffect id);
    Result<void> reload(Sage2FxEffect id);
    void effects(std::vector<Sage2FxEffectInfo>& out) const;
    void techniques(std::vector<Sage2FxTechniqueInfo>& out) const;
    Result<void> technique_enable(Sage2FxEffect id, std::string_view technique, bool enabled);
    Result<void> technique_move(Sage2FxEffect id, std::string_view technique, std::uint32_t position);
    Result<void> uniforms(Sage2FxEffect id, std::vector<Sage2FxUniformInfo>& out) const;
    Result<std::uint32_t> uniform_find(Sage2FxEffect id, std::string_view name) const;
    Result<void> uniform_get(Sage2FxEffect id, std::uint32_t index, std::uint32_t first, std::uint32_t count, Sage2FxValue& out) const;
    Result<void> uniform_set(Sage2FxEffect id, std::uint32_t index, std::uint32_t first, std::uint32_t count, const Sage2FxValue& value);
    Result<void> uniform_reset(Sage2FxEffect id, std::uint32_t index);
    void pointer_set(const Sage2FxPointer& pointer) noexcept;
    Result<std::string_view> log(Sage2FxEffect id) const;
    [[nodiscard]] Sage2FxStats stats() const noexcept;
    Result<void> preset_save(const std::filesystem::path& file);
    Result<void> preset_load(const std::filesystem::path& file);

private:
    struct State;
    std::unique_ptr<State> state_;
};

#else // no compiler in this build: the renderer always takes its ordinary path

class ReshadeFx {
public:
    [[nodiscard]] bool prepare(const FxDevice&, std::uint32_t, std::uint32_t, VkFormat) noexcept { return false; }
    [[nodiscard]] GraphResourceId target(RenderGraph&) noexcept { return kInvalidGraphResource; }
    [[nodiscard]] VkImageView target_view() const noexcept { return VK_NULL_HANDLE; }
    [[nodiscard]] Sage2Result record(RenderGraph&, const FxFrame&) noexcept { return SAGE2_GRAPHICS_UNSUPPORTED; }
    [[nodiscard]] GraphResourceId output() const noexcept { return kInvalidGraphResource; }
    [[nodiscard]] VkImageView output_view() const noexcept { return VK_NULL_HANDLE; }
    [[nodiscard]] bool deep_color() const noexcept { return false; }
    static constexpr VkFormat kDeepColor = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    void submitted() noexcept {}
    void measured(std::span<const Sage2GpuPassTiming>) noexcept {}
    void destroy_gpu() noexcept {}
};

#endif

} // namespace sage2::render
#endif
