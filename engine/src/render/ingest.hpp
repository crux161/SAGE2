// SPDX-License-Identifier: Apache-2.0
// Direct M1 glTF 2.0 (fastgltf) and equirectangular HDR skybox (stb_image)
// ingestion. Zero exceptions, zero RTTI, zero SQLite.
#pragma once

#include "bvh.hpp"
#include <sage2/sage2_abi.h>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace sage2::render {

struct LoadedTexture2D {
    std::uint32_t width{};
    std::uint32_t height{};
    bool srgb{true};
    std::vector<std::uint8_t> rgba8; // width * height * 4
};

struct LoadedMaterial {
    float base_color[4]{0.82f, 0.82f, 0.82f, 1.0f};
    float emission[4]{0.0f, 0.0f, 0.0f, 0.0f}; // rgb + strength
    float metallic{0.0f};
    float roughness{0.45f};
    float ior{1.5f};
    LoadedTexture2D base_color_tex;
    LoadedTexture2D metallic_roughness_tex;
    LoadedTexture2D normal_tex;
    LoadedTexture2D emissive_tex, occlusion_tex, transmission_tex;
    std::uint32_t alpha_mode{}; // glTF OPAQUE=0, MASK=1, BLEND=2
    bool double_sided{true};
    float alpha_cutoff{0.5f}, normal_scale{1.0f}, occlusion_strength{1.0f}, transmission{};
};

struct LoadedGltfMesh {
    BvhMesh bvh;
    LoadedMaterial material;
    std::string name;
};

struct LoadedScenePrimitive {
    std::uint32_t mesh_index{}, primitive_index{}, material_index{UINT32_MAX};
    BvhMesh bvh;
};
struct LoadedSceneNode {
    std::uint32_t node_index{}, parent_index{UINT32_MAX}, mesh_index{UINT32_MAX};
    math::Mat4 local;
    Sage2Transform transform{};
};
struct LoadedGltfScene {
    std::vector<LoadedSceneNode> nodes;
    std::vector<LoadedScenePrimitive> primitives;
    std::vector<LoadedMaterial> materials;
};
// Static authored scene import: exact local matrices, shared local-space
// primitives, independent materials. Unsupported deformation is an error.
[[nodiscard]] std::expected<LoadedGltfScene, std::string> load_gltf_scene(std::string_view path);

struct LoadedHdrImage {
    std::uint32_t width{};
    std::uint32_t height{};
    std::vector<float> rgba32f; // width * height * 4 linear floats
};

// Loads a .glb, .gltf, or .obj file, flattens transforms into a single
// triangle soup, optionally normalizes scale/ground-rest if normalize_to_unit
// is true, and builds an 8-bin SAH Linear BVH.
[[nodiscard]] std::expected<LoadedGltfMesh, std::string> load_gltf_mesh(
    std::string_view path, bool normalize_to_unit = true);

// Loads a Wavefront .obj mesh (with smooth normals auto-computed if absent).
[[nodiscard]] std::expected<LoadedGltfMesh, std::string> load_obj_mesh(
    std::string_view path, bool normalize_to_unit = true);

// Loads an equirectangular .hdr (Radiance RGBE) skybox into RGBA32F floats.
[[nodiscard]] std::expected<LoadedHdrImage, std::string> load_hdr_skybox(std::string_view path);

// Generates a physically-plausible procedural studio/skybox HDR environment
// (Rayleigh/Mie sky gradient + warm sun disk + soft studio floor bounce).
[[nodiscard]] LoadedHdrImage generate_procedural_skybox(std::uint32_t width = 256,
                                                        std::uint32_t height = 128);

} // namespace sage2::render
