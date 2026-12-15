// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "../scene.hpp"
#include <sage2/sage2_graphics_abi.h>
#include <memory>
#include <string>

namespace sage2 {
struct VulkanState;
struct GpuMesh;
struct GpuTexture;
struct GpuMaterial;
struct GpuShader;
class Renderer {
public:
    Renderer();
    ~Renderer();
    Result<void> initialize(const Sage2GraphicsConfig& config);
    Result<void> attach(std::uint64_t surface, Assets& assets, Scene& scene);
    Result<void> detach();
    Result<void> idle();
    Result<Sage2GraphicsFrame> draw(Assets&, Scene&, std::uint32_t width, std::uint32_t height, bool capture);
    Sage2GraphicsInfo info() const;
    const std::vector<std::uint8_t>& pixels() const;
    void release_demo(Assets&, Scene&);
private:
    std::shared_ptr<VulkanState> state_;
    Result<void> device();
    Result<void> demo(Assets&, Scene&);
    Result<void> swapchain(std::uint32_t width, std::uint32_t height, Assets&);
    Result<void> pipeline(Assets&);
    void clear_swapchain();
};
} // namespace sage2
