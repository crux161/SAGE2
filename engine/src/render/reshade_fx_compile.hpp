// SPDX-License-Identifier: Apache-2.0
// ReShade FX source -> SPIR-V plus reflection. CPU only; the GPU half lives in reshade_fx.cpp.
// Effects are untrusted input: opens are confined to the include roots, and everything that
// would size a GPU object or a command is checked against FxLimits before it is returned.
#pragma once
#include <effect_module.hpp>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace sage2::render::fx {

struct FxLimits {
    std::uint32_t texture_dimension{8192};
    std::uint32_t texture_dimension_3d{512};
    std::uint64_t texture_bytes{512ull << 20}; // per effect
    std::uint32_t textures{64}, samplers{128}, techniques{64}, passes{64}; // passes are per technique
    std::uint32_t uniform_bytes{16u << 10};    // the smallest maxUniformBufferRange Vulkan allows
    std::uint32_t vertices{1u << 20};
    std::uint32_t dispatch_axis{65535}, dispatch_groups{1u << 20};
    std::uint32_t nesting{200};
    std::uint64_t preprocessed_bytes{8ull << 20};
};

struct CompileRequest {
    std::filesystem::path file;
    std::vector<std::filesystem::path> include_paths; // searched in order after the including file's directory
    std::vector<std::pair<std::string, std::string>> definitions;
    std::uint32_t width{1920}, height{1080};
    bool deep_color{}; // the back buffer has 10 bits per channel and no sRGB views, instead of 8
    std::uint32_t vendor{}, device{};
    float depth_far{1000.0f};
    FxLimits limits{};
};

struct CompiledEffect {
    bool ok{};
    reshadefx::effect::effect_module module;
    std::map<std::string, std::vector<std::uint32_t>> spirv; // by entry point name
    std::vector<std::filesystem::path> dependencies;         // the effect and everything it included
    std::string log;                                         // errors and warnings, one per line
    float milliseconds{};
};

[[nodiscard]] CompiledEffect compile_effect(const CompileRequest& request);

[[nodiscard]] std::uint32_t texel_bytes(reshadefx::effect::texture_format format) noexcept; // 0 = unknown
// True when the effect lets the sampler or blender convert the back buffer between sRGB and linear.
[[nodiscard]] bool wants_srgb_back_buffer(const reshadefx::effect::effect_module& module) noexcept;
// True when the module's entry point can reach a discard.
[[nodiscard]] bool can_discard(const std::vector<std::uint32_t>& spirv) noexcept;

template<class Annotated>
[[nodiscard]] const reshadefx::effect::annotation* find_annotation(const Annotated& item, std::string_view name) noexcept {
    for (const auto& a : item.annotations)
        if (a.name == name) return &a;
    return nullptr;
}
template<class Annotated>
[[nodiscard]] std::string annotation_text(const Annotated& item, std::string_view name) {
    const auto* a = find_annotation(item, name);
    return a && a->type.base == reshadefx::type::t_string ? a->value.string_data : std::string{};
}
template<class Annotated>
[[nodiscard]] float annotation_number(const Annotated& item, std::string_view name, std::uint32_t component = 0, float fallback = 0.0f) noexcept {
    const auto* a = find_annotation(item, name);
    if (!a || !a->type.is_numeric() || component >= a->type.components()) return fallback;
    if (a->type.is_floating_point()) return a->value.as_float[component];
    return a->type.is_signed() ? static_cast<float>(a->value.as_int[component]) : static_cast<float>(a->value.as_uint[component]);
}

} // namespace sage2::render::fx
