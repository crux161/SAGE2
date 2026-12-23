// SPDX-License-Identifier: Apache-2.0
#include "ingest.hpp"
#include <fastgltf/core.hpp>
#include <fastgltf/math.hpp>
#include <fastgltf/tools.hpp>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_SIMD
#include <stb_image.h>
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace sage2::render {
namespace {

math::Mat4 to_mat4(const fastgltf::math::fmat4x4& fm) noexcept {
    math::Mat4 out{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            out.m[col * 4 + row] = fm[col][row];
        }
    }
    return out;
}

math::Vec3 transform_normal(const math::Mat4& inv_m, math::Vec3 n) noexcept {
    // Inverse-transpose * n (column-major inv_m => row dot product).
    return math::normalize({
        inv_m.m[0] * n.x + inv_m.m[1] * n.y + inv_m.m[2] * n.z,
        inv_m.m[4] * n.x + inv_m.m[5] * n.y + inv_m.m[6] * n.z,
        inv_m.m[8] * n.x + inv_m.m[9] * n.y + inv_m.m[10] * n.z,
    });
}

LoadedTexture2D decode_gltf_image(const fastgltf::Asset& gltf, const std::filesystem::path& base_dir,
                                  std::size_t texture_idx, bool srgb) {
    LoadedTexture2D out{};
    out.srgb = srgb;
    if (texture_idx >= gltf.textures.size()) return out;
    const auto& tex = gltf.textures[texture_idx];
    if (!tex.imageIndex.has_value() || *tex.imageIndex >= gltf.images.size()) return out;
    const auto& img = gltf.images[*tex.imageIndex];

    int w = 0, h = 0, comp = 0;
    stbi_uc* pixels = nullptr;

    auto decode_bytes = [&](const std::byte* bytes, std::size_t size) {
        if (!bytes || size == 0 || size > static_cast<std::size_t>(INT_MAX)) return;
        pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes), static_cast<int>(size), &w, &h, &comp, 4);
    };

    if (const auto* bv_src = std::get_if<fastgltf::sources::BufferView>(&img.data)) {
        if (bv_src->bufferViewIndex < gltf.bufferViews.size()) {
            const auto& bv = gltf.bufferViews[bv_src->bufferViewIndex];
            if (bv.bufferIndex < gltf.buffers.size()) {
                const auto& buf = gltf.buffers[bv.bufferIndex];
                if (const auto* arr = std::get_if<fastgltf::sources::Array>(&buf.data)) {
                    if (bv.byteOffset + bv.byteLength <= arr->bytes.size())
                        decode_bytes(arr->bytes.data() + bv.byteOffset, bv.byteLength);
                } else if (const auto* vec = std::get_if<fastgltf::sources::Vector>(&buf.data)) {
                    if (bv.byteOffset + bv.byteLength <= vec->bytes.size())
                        decode_bytes(vec->bytes.data() + bv.byteOffset, bv.byteLength);
                } else if (const auto* view = std::get_if<fastgltf::sources::ByteView>(&buf.data)) {
                    if (bv.byteOffset + bv.byteLength <= view->bytes.size())
                        decode_bytes(view->bytes.data() + bv.byteOffset, bv.byteLength);
                }
            }
        }
    } else if (const auto* arr = std::get_if<fastgltf::sources::Array>(&img.data)) {
        decode_bytes(arr->bytes.data(), arr->bytes.size());
    } else if (const auto* vec = std::get_if<fastgltf::sources::Vector>(&img.data)) {
        decode_bytes(vec->bytes.data(), vec->bytes.size());
    } else if (const auto* view = std::get_if<fastgltf::sources::ByteView>(&img.data)) {
        decode_bytes(view->bytes.data(), view->bytes.size());
    } else if (const auto* uri = std::get_if<fastgltf::sources::URI>(&img.data)) {
        if (uri->uri->isLocalPath()) {
            const auto full = base_dir / uri->uri->fspath();
            pixels = stbi_load(full.string().c_str(), &w, &h, &comp, 4);
        }
    }

    if (pixels && w > 0 && h > 0) {
        out.width = static_cast<std::uint32_t>(w);
        out.height = static_cast<std::uint32_t>(h);
        out.rgba8.assign(pixels, pixels + static_cast<std::size_t>(w) * h * 4u);
    }
    if (pixels) stbi_image_free(pixels);
    return out;
}

void normalize_triangles_unit(std::vector<GpuTriangle>& tris) noexcept {
    math::Vec3 bmin{FLT_MAX, FLT_MAX, FLT_MAX}, bmax{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (const auto& t : tris) {
        bmin = math::min3(bmin, {t.v0[0], t.v0[1], t.v0[2]});
        bmin = math::min3(bmin, {t.v1[0], t.v1[1], t.v1[2]});
        bmin = math::min3(bmin, {t.v2[0], t.v2[1], t.v2[2]});
        bmax = math::max3(bmax, {t.v0[0], t.v0[1], t.v0[2]});
        bmax = math::max3(bmax, {t.v1[0], t.v1[1], t.v1[2]});
        bmax = math::max3(bmax, {t.v2[0], t.v2[1], t.v2[2]});
    }
    const math::Vec3 size = bmax - bmin;
    const float max_dim = std::max({size.x, size.y, size.z, 1e-6f});
    const float scale = 1.6f / max_dim;
    const math::Vec3 center{(bmin.x + bmax.x) * 0.5f, bmin.y, (bmin.z + bmax.z) * 0.5f};
    for (auto& t : tris) {
        auto remap = [&](float v[4]) {
            v[0] = (v[0] - center.x) * scale;
            v[1] = (v[1] - center.y) * scale;
            v[2] = (v[2] - center.z) * scale;
        };
        remap(t.v0); remap(t.v1); remap(t.v2);
    }
}

bool has_obj_extension(const std::filesystem::path& p) noexcept {
    std::string ext = p.extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".obj";
}

} // namespace

std::expected<LoadedGltfMesh, std::string> load_obj_mesh(std::string_view path,
                                                         bool normalize_to_unit) {
    if (path.empty()) return std::unexpected("OBJ path is empty");
    const std::filesystem::path fs_path{path};
    std::ifstream in{fs_path, std::ios::binary};
    if (!in) return std::unexpected("Failed to open OBJ file: " + std::string{path});

    std::vector<math::Vec3> positions;
    std::vector<math::Vec3> normals;
    std::vector<std::array<float, 2>> uvs;
    struct FaceVert { int v{-1}, vt{-1}, vn{-1}; };
    struct RawTri { FaceVert a, b, c; };
    std::vector<RawTri> raw_tris;
    positions.reserve(16384);
    raw_tris.reserve(32768);

    auto resolve_idx = [](int idx, std::size_t count) noexcept -> int {
        if (idx > 0) return (static_cast<std::size_t>(idx - 1) < count) ? (idx - 1) : -1;
        if (idx < 0) {
            const long long r = static_cast<long long>(count) + idx;
            return (r >= 0 && static_cast<std::size_t>(r) < count) ? static_cast<int>(r) : -1;
        }
        return -1;
    };

    std::string line;
    std::vector<FaceVert> poly;
    while (std::getline(in, line)) {
        const char* p = line.c_str();
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '\0' || *p == '#' || *p == '\r' || *p == '\n') continue;

        if (p[0] == 'v' && (p[1] == ' ' || p[1] == '\t')) {
            char* end = nullptr;
            const float x = std::strtof(p + 1, &end);
            const float y = std::strtof(end, &end);
            const float z = std::strtof(end, &end);
            positions.push_back({x, y, z});
        } else if (p[0] == 'v' && p[1] == 'n' && (p[2] == ' ' || p[2] == '\t')) {
            char* end = nullptr;
            const float x = std::strtof(p + 2, &end);
            const float y = std::strtof(end, &end);
            const float z = std::strtof(end, &end);
            normals.push_back(math::normalize({x, y, z}));
        } else if (p[0] == 'v' && p[1] == 't' && (p[2] == ' ' || p[2] == '\t')) {
            char* end = nullptr;
            const float u = std::strtof(p + 2, &end);
            const float v = std::strtof(end, &end);
            uvs.push_back({u, v});
        } else if (p[0] == 'f' && (p[1] == ' ' || p[1] == '\t')) {
            poly.clear();
            const char* cur = p + 1;
            while (*cur) {
                while (*cur == ' ' || *cur == '\t') ++cur;
                if (*cur == '\0' || *cur == '\r' || *cur == '\n' || *cur == '#') break;
                char* next = nullptr;
                const int vi = static_cast<int>(std::strtol(cur, &next, 10));
                if (next == cur) break;
                int vti = 0, vni = 0;
                cur = next;
                if (*cur == '/') {
                    ++cur;
                    if (*cur != '/' && *cur != ' ' && *cur != '\t' && *cur != '\0' && *cur != '\r') {
                        vti = static_cast<int>(std::strtol(cur, &next, 10));
                        cur = next;
                    }
                    if (*cur == '/') {
                        ++cur;
                        if (*cur != ' ' && *cur != '\t' && *cur != '\0' && *cur != '\r') {
                            vni = static_cast<int>(std::strtol(cur, &next, 10));
                            cur = next;
                        }
                    }
                }
                while (*cur && *cur != ' ' && *cur != '\t' && *cur != '\r' && *cur != '\n') ++cur;
                poly.push_back({
                    resolve_idx(vi, positions.size()),
                    resolve_idx(vti, uvs.size()),
                    resolve_idx(vni, normals.size()),
                });
            }
            for (std::size_t i = 1; i + 1 < poly.size(); ++i) {
                if (poly[0].v >= 0 && poly[i].v >= 0 && poly[i + 1].v >= 0) {
                    raw_tris.push_back({poly[0], poly[i], poly[i + 1]});
                }
            }
        }
    }

    if (raw_tris.empty()) return std::unexpected("OBJ contained no valid triangles: " + std::string{path});

    std::vector<math::Vec3> smooth_normals;
    if (normals.empty()) {
        smooth_normals.assign(positions.size(), {0.0f, 0.0f, 0.0f});
        for (const auto& rt : raw_tris) {
            const math::Vec3 p0 = positions[static_cast<std::size_t>(rt.a.v)];
            const math::Vec3 p1 = positions[static_cast<std::size_t>(rt.b.v)];
            const math::Vec3 p2 = positions[static_cast<std::size_t>(rt.c.v)];
            const math::Vec3 fn = math::cross(p1 - p0, p2 - p0);
            smooth_normals[static_cast<std::size_t>(rt.a.v)] = smooth_normals[static_cast<std::size_t>(rt.a.v)] + fn;
            smooth_normals[static_cast<std::size_t>(rt.b.v)] = smooth_normals[static_cast<std::size_t>(rt.b.v)] + fn;
            smooth_normals[static_cast<std::size_t>(rt.c.v)] = smooth_normals[static_cast<std::size_t>(rt.c.v)] + fn;
        }
        for (auto& sn : smooth_normals) {
            sn = math::dot(sn, sn) > 1e-16f ? math::normalize(sn) : math::Vec3{0.0f, 1.0f, 0.0f};
        }
    }

    std::vector<GpuTriangle> tris;
    tris.reserve(raw_tris.size());
    for (const auto& rt : raw_tris) {
        const math::Vec3 p0 = positions[static_cast<std::size_t>(rt.a.v)];
        const math::Vec3 p1 = positions[static_cast<std::size_t>(rt.b.v)];
        const math::Vec3 p2 = positions[static_cast<std::size_t>(rt.c.v)];
        const math::Vec3 geo_n = math::cross(p1 - p0, p2 - p0);
        if (math::dot(geo_n, geo_n) <= 1e-16f) continue;
        const math::Vec3 flat_n = math::normalize(geo_n);
        auto pick_n = [&](const FaceVert& fv) -> math::Vec3 {
            if (fv.vn >= 0) return normals[static_cast<std::size_t>(fv.vn)];
            if (!smooth_normals.empty()) return smooth_normals[static_cast<std::size_t>(fv.v)];
            return flat_n;
        };
        const math::Vec3 n0 = pick_n(rt.a);
        const math::Vec3 n1 = pick_n(rt.b);
        const math::Vec3 n2 = pick_n(rt.c);
        const auto uv0 = rt.a.vt >= 0 ? uvs[static_cast<std::size_t>(rt.a.vt)] : std::array<float, 2>{0.0f, 0.0f};
        const auto uv1 = rt.b.vt >= 0 ? uvs[static_cast<std::size_t>(rt.b.vt)] : std::array<float, 2>{0.0f, 0.0f};
        const auto uv2 = rt.c.vt >= 0 ? uvs[static_cast<std::size_t>(rt.c.vt)] : std::array<float, 2>{0.0f, 0.0f};

        GpuTriangle t{};
        t.v0[0] = p0.x; t.v0[1] = p0.y; t.v0[2] = p0.z; t.v0[3] = uv0[0];
        t.v1[0] = p1.x; t.v1[1] = p1.y; t.v1[2] = p1.z; t.v1[3] = uv1[0];
        t.v2[0] = p2.x; t.v2[1] = p2.y; t.v2[2] = p2.z; t.v2[3] = uv2[0];
        t.n0[0] = n0.x; t.n0[1] = n0.y; t.n0[2] = n0.z; t.n0[3] = uv0[1];
        t.n1[0] = n1.x; t.n1[1] = n1.y; t.n1[2] = n1.z; t.n1[3] = uv1[1];
        t.n2[0] = n2.x; t.n2[1] = n2.y; t.n2[2] = n2.z; t.n2[3] = uv2[1];
        tris.push_back(t);
    }

    if (tris.empty()) return std::unexpected("OBJ contained only degenerate triangles");
    if (normalize_to_unit) normalize_triangles_unit(tris);

    LoadedGltfMesh result{};
    result.bvh = build_bvh(std::move(tris));
    result.name = fs_path.stem().string();
    return result;
}

std::expected<LoadedGltfMesh, std::string> load_gltf_mesh(std::string_view path,
                                                          bool normalize_to_unit) {
    if (path.empty()) return std::unexpected("Mesh path is empty");
    const std::filesystem::path fs_path{path};
    if (has_obj_extension(fs_path)) return load_obj_mesh(path, normalize_to_unit);
    std::error_code ec;
    if (!std::filesystem::exists(fs_path, ec)) {
        return std::unexpected("glTF file not found: " + std::string{path});
    }

    auto data = fastgltf::GltfDataBuffer::FromPath(fs_path);
    if (data.error() != fastgltf::Error::None) {
        return std::unexpected(std::string{"Failed to read glTF file: "} +
                               std::string{fastgltf::getErrorMessage(data.error())});
    }

    constexpr auto extensions =
        fastgltf::Extensions::KHR_materials_emissive_strength |
        fastgltf::Extensions::KHR_materials_ior |
        fastgltf::Extensions::KHR_mesh_quantization;
    fastgltf::Parser parser{extensions};
    constexpr auto options =
        fastgltf::Options::LoadExternalBuffers |
        fastgltf::Options::LoadGLBBuffers |
        fastgltf::Options::DecomposeNodeMatrices;
    auto asset = parser.loadGltf(data.get(), fs_path.parent_path(), options);
    if (asset.error() != fastgltf::Error::None) {
        return std::unexpected(std::string{"Failed to parse glTF: "} +
                               std::string{fastgltf::getErrorMessage(asset.error())});
    }

    const auto& gltf = asset.get();
    if (gltf.meshes.empty()) {
        return std::unexpected("glTF contains no meshes");
    }

    std::vector<GpuTriangle> tris;
    LoadedMaterial primary_mat{};
    bool captured_material = false;

    auto append_mesh = [&](const fastgltf::Mesh& mesh, const math::Mat4& world) {
        const math::Mat4 inv_world = math::mat4_inverse(world);
        for (const auto& prim : mesh.primitives) {
            if (prim.type != fastgltf::PrimitiveType::Triangles) continue;
            const auto pos_it = prim.findAttribute("POSITION");
            if (pos_it == prim.attributes.end()) continue;
            const auto& pos_acc = gltf.accessors[pos_it->accessorIndex];
            if (fastgltf::validateAccessorBounds(gltf, pos_acc) != fastgltf::Error::None) continue;

            if (!captured_material && prim.materialIndex.has_value() &&
                *prim.materialIndex < gltf.materials.size()) {
                const auto& m = gltf.materials[*prim.materialIndex];
                primary_mat.base_color[0] = m.pbrData.baseColorFactor[0];
                primary_mat.base_color[1] = m.pbrData.baseColorFactor[1];
                primary_mat.base_color[2] = m.pbrData.baseColorFactor[2];
                primary_mat.base_color[3] = m.pbrData.baseColorFactor[3];
                primary_mat.metallic = m.pbrData.metallicFactor;
                primary_mat.roughness = std::clamp(m.pbrData.roughnessFactor, 0.04f, 1.0f);
                primary_mat.emission[0] = m.emissiveFactor[0];
                primary_mat.emission[1] = m.emissiveFactor[1];
                primary_mat.emission[2] = m.emissiveFactor[2];
                const float em_max = std::max({m.emissiveFactor[0], m.emissiveFactor[1], m.emissiveFactor[2]});
                // Avoid turning textured glTF emissiveFactor=[1,1,1] into a solid white lamp
                // when emissiveTexture is not sampled as a mask.
                primary_mat.emission[3] = (em_max > 0.0f && !m.emissiveTexture.has_value()) ? m.emissiveStrength : 0.0f;
                primary_mat.ior = m.ior;
                if (m.pbrData.baseColorTexture.has_value()) {
                    primary_mat.base_color_tex = decode_gltf_image(
                        gltf, fs_path.parent_path(), m.pbrData.baseColorTexture->textureIndex, true);
                }
                if (m.pbrData.metallicRoughnessTexture.has_value()) {
                    primary_mat.metallic_roughness_tex = decode_gltf_image(
                        gltf, fs_path.parent_path(), m.pbrData.metallicRoughnessTexture->textureIndex, false);
                }
                if (m.normalTexture.has_value()) {
                    primary_mat.normal_tex = decode_gltf_image(
                        gltf, fs_path.parent_path(), m.normalTexture->textureIndex, false);
                }
                captured_material = true;
            }

            std::vector<math::Vec3> positions(pos_acc.count);
            fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                gltf, pos_acc, [&](fastgltf::math::fvec3 v, std::size_t idx) {
                    positions[idx] = math::transform_point(world, {v.x(), v.y(), v.z()});
                });

            std::vector<math::Vec3> normals;
            const auto norm_it = prim.findAttribute("NORMAL");
            if (norm_it != prim.attributes.end()) {
                const auto& norm_acc = gltf.accessors[norm_it->accessorIndex];
                if (norm_acc.count == pos_acc.count &&
                    fastgltf::validateAccessorBounds(gltf, norm_acc) == fastgltf::Error::None) {
                    normals.resize(norm_acc.count);
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                        gltf, norm_acc, [&](fastgltf::math::fvec3 n, std::size_t idx) {
                            normals[idx] = transform_normal(inv_world, {n.x(), n.y(), n.z()});
                        });
                }
            }

            std::vector<std::array<float, 2>> uvs;
            const auto uv_it = prim.findAttribute("TEXCOORD_0");
            if (uv_it != prim.attributes.end()) {
                const auto& uv_acc = gltf.accessors[uv_it->accessorIndex];
                if (uv_acc.count == pos_acc.count &&
                    fastgltf::validateAccessorBounds(gltf, uv_acc) == fastgltf::Error::None) {
                    uvs.resize(uv_acc.count);
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
                        gltf, uv_acc, [&](fastgltf::math::fvec2 uv, std::size_t idx) {
                            uvs[idx] = {uv.x(), uv.y()};
                        });
                }
            }

            std::vector<std::uint32_t> indices;
            if (prim.indicesAccessor.has_value()) {
                const auto& idx_acc = gltf.accessors[*prim.indicesAccessor];
                if (fastgltf::validateAccessorBounds(gltf, idx_acc) != fastgltf::Error::None) continue;
                indices.resize(idx_acc.count);
                fastgltf::copyFromAccessor<std::uint32_t>(gltf, idx_acc, indices.data());
            } else {
                indices.resize(pos_acc.count);
                for (std::size_t i = 0; i < pos_acc.count; ++i) indices[i] = static_cast<std::uint32_t>(i);
            }

            for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
                const std::uint32_t i0 = indices[i];
                const std::uint32_t i1 = indices[i + 1];
                const std::uint32_t i2 = indices[i + 2];
                if (i0 >= positions.size() || i1 >= positions.size() || i2 >= positions.size()) continue;
                const math::Vec3 p0 = positions[i0];
                const math::Vec3 p1 = positions[i1];
                const math::Vec3 p2 = positions[i2];
                const math::Vec3 geo_n = math::cross(p1 - p0, p2 - p0);
                if (math::dot(geo_n, geo_n) <= 1e-16f) continue;
                const math::Vec3 flat_n = math::normalize(geo_n);
                const math::Vec3 n0 = normals.empty() ? flat_n : normals[i0];
                const math::Vec3 n1 = normals.empty() ? flat_n : normals[i1];
                const math::Vec3 n2 = normals.empty() ? flat_n : normals[i2];

                GpuTriangle t{};
                t.v0[0] = p0.x; t.v0[1] = p0.y; t.v0[2] = p0.z; t.v0[3] = uvs.empty() ? 0.0f : uvs[i0][0];
                t.v1[0] = p1.x; t.v1[1] = p1.y; t.v1[2] = p1.z; t.v1[3] = uvs.empty() ? 0.0f : uvs[i1][0];
                t.v2[0] = p2.x; t.v2[1] = p2.y; t.v2[2] = p2.z; t.v2[3] = uvs.empty() ? 0.0f : uvs[i2][0];
                t.n0[0] = n0.x; t.n0[1] = n0.y; t.n0[2] = n0.z; t.n0[3] = uvs.empty() ? 0.0f : uvs[i0][1];
                t.n1[0] = n1.x; t.n1[1] = n1.y; t.n1[2] = n1.z; t.n1[3] = uvs.empty() ? 0.0f : uvs[i1][1];
                t.n2[0] = n2.x; t.n2[1] = n2.y; t.n2[2] = n2.z; t.n2[3] = uvs.empty() ? 0.0f : uvs[i2][1];
                tris.push_back(t);
            }
        }
    };

    if (!gltf.scenes.empty()) {
        const std::size_t scene_idx = gltf.defaultScene.value_or(0);
        fastgltf::iterateSceneNodes(gltf, scene_idx, fastgltf::math::fmat4x4{1.0f},
            [&](const fastgltf::Node& node, const fastgltf::math::fmat4x4& matrix) {
                if (node.meshIndex.has_value() && *node.meshIndex < gltf.meshes.size()) {
                    append_mesh(gltf.meshes[*node.meshIndex], to_mat4(matrix));
                }
            });
    } else {
        for (const auto& mesh : gltf.meshes) append_mesh(mesh, math::mat4_identity());
    }

    if (tris.empty()) {
        return std::unexpected("glTF contained no valid triangle primitives");
    }

    if (normalize_to_unit) {
        normalize_triangles_unit(tris);
    }

    LoadedGltfMesh result{};
    result.bvh = build_bvh(std::move(tris));
    result.material = primary_mat;
    result.name = fs_path.stem().string();
    return result;
}


std::expected<LoadedGltfScene, std::string> load_gltf_scene(std::string_view path) {
    const std::filesystem::path fs_path{path};
    auto data = fastgltf::GltfDataBuffer::FromPath(fs_path);
    if (data.error() != fastgltf::Error::None) return std::unexpected("Cannot read glTF scene");
    fastgltf::Parser parser{fastgltf::Extensions::KHR_materials_emissive_strength |
                           fastgltf::Extensions::KHR_materials_ior |
                           fastgltf::Extensions::KHR_materials_transmission |
                           fastgltf::Extensions::KHR_mesh_quantization};
    auto asset = parser.loadGltf(data.get(), fs_path.parent_path(),
        fastgltf::Options::LoadExternalBuffers | fastgltf::Options::LoadGLBBuffers);
    if (asset.error() != fastgltf::Error::None)
        return std::unexpected(std::string{fastgltf::getErrorMessage(asset.error())});
    const auto& gltf = asset.get();
    if (fastgltf::validate(gltf) != fastgltf::Error::None)
        return std::unexpected("Invalid glTF scene/accessor references");
    if (!gltf.skins.empty() || !gltf.animations.empty())
        return std::unexpected("Animated/skinned scenes need the runtime deformation importer; export a static asset snapshot");
    if (gltf.nodes.size() > 100000 || gltf.meshes.size() > 100000)
        return std::unexpected("Scene exceeds import limits");
    LoadedGltfScene result;
    for (const auto& mat : gltf.materials) {
        LoadedMaterial material;
        for (int i=0;i<4;++i) material.base_color[i]=mat.pbrData.baseColorFactor[i];
        for (int i=0;i<3;++i) material.emission[i]=mat.emissiveFactor[i];
        material.emission[3]=mat.emissiveStrength;
        material.metallic=mat.pbrData.metallicFactor;
        material.roughness=mat.pbrData.roughnessFactor;
        material.ior=mat.ior;
        material.alpha_mode=mat.alphaMode==fastgltf::AlphaMode::Mask ? 1u : mat.alphaMode==fastgltf::AlphaMode::Blend ? 2u : 0u;
        material.alpha_cutoff=mat.alphaCutoff; material.double_sided=mat.doubleSided;
        if (mat.normalTexture) material.normal_scale=mat.normalTexture->scale;
        if (mat.occlusionTexture) material.occlusion_strength=mat.occlusionTexture->strength;
        if (mat.transmission) material.transmission=mat.transmission->transmissionFactor;
        auto texture = [&](const auto& info, bool srgb, LoadedTexture2D& output) -> bool {
            if (!info) return true;
            if (info->texCoordIndex != 0 || info->transform) return false;
            output=decode_gltf_image(gltf, fs_path.parent_path(), info->textureIndex, srgb);
            return !output.rgba8.empty();
        };
        if (!texture(mat.pbrData.baseColorTexture,true,material.base_color_tex) ||
            !texture(mat.pbrData.metallicRoughnessTexture,false,material.metallic_roughness_tex) ||
            !texture(mat.normalTexture,false,material.normal_tex) ||
            !texture(mat.emissiveTexture,true,material.emissive_tex) ||
            !texture(mat.occlusionTexture,false,material.occlusion_tex) ||
            (mat.transmission && !texture(mat.transmission->transmissionTexture,false,material.transmission_tex)))
            return std::unexpected("Missing/unsupported texture or UV mapping");
        result.materials.push_back(std::move(material));
    }
    // glTF primitives with no material use the glTF default, not an arbitrary
    // studio preview material.
    LoadedMaterial default_material;
    for (auto& c : default_material.base_color) c=1.0f;
    default_material.metallic=1.0f; default_material.roughness=1.0f;
    result.materials.push_back(default_material);
    std::vector<std::uint32_t> parent(gltf.nodes.size(), UINT32_MAX);
    for (std::size_t i=0;i<gltf.nodes.size();++i) {
        for (auto child : gltf.nodes[i].children) {
            if (child >= parent.size() || parent[child] != UINT32_MAX)
                return std::unexpected("Invalid or multiply parented node");
            parent[child]=static_cast<std::uint32_t>(i);
        }
    }
    // Iterative traversal avoids recursion/stack overflow on malformed graphs.
    std::vector<std::pair<std::uint32_t,std::uint32_t>> pending;
    if (!gltf.scenes.empty()) {
        const auto index=gltf.defaultScene.value_or(0);
        if (index >= gltf.scenes.size()) return std::unexpected("Invalid scene index");
        for (auto root : gltf.scenes[index].nodeIndices) {
            if (root >= parent.size() || parent[root] != UINT32_MAX)
                return std::unexpected("Invalid scene root");
            pending.emplace_back(static_cast<std::uint32_t>(root),UINT32_MAX);
        }
    } else {
        for (std::size_t i=0;i<parent.size();++i)
            if (parent[i]==UINT32_MAX) pending.emplace_back(static_cast<std::uint32_t>(i),UINT32_MAX);
    }
    std::vector<std::uint32_t> depth(gltf.nodes.size(),1);
    std::vector<bool> visited(gltf.nodes.size());
    std::vector<bool> used_mesh(gltf.meshes.size());
    for (std::size_t i=0;i<pending.size();++i) {
        const auto [index, parent_index]=pending[i];
        if (visited[index]) return std::unexpected("Cyclic or duplicate scene node");
        visited[index]=true;
        const auto& node=gltf.nodes[index];
        if (node.skinIndex || !node.weights.empty() || !node.instancingAttributes.empty())
            return std::unexpected("Unsupported skin/morph/GPU instancing node");
        LoadedSceneNode item;
        item.node_index=index; item.parent_index=parent_index;
        item.local=to_mat4(fastgltf::getLocalTransformMatrix(node));
        for (float value : item.local.m) if (!std::isfinite(value)) return std::unexpected("Nonfinite node transform");
        if (item.local.m[3]!=0 || item.local.m[7]!=0 || item.local.m[11]!=0 || item.local.m[15]!=1)
            return std::unexpected("Non-affine node transform");
        fastgltf::TRS trs;
        if (const auto* t=std::get_if<fastgltf::TRS>(&node.transform)) trs=*t;
        else fastgltf::math::decomposeTransformMatrix(std::get<fastgltf::math::nmat4x4>(node.transform),trs.scale,trs.rotation,trs.translation);
        item.transform={{trs.translation[0],trs.translation[1],trs.translation[2]},
                        {trs.rotation[0],trs.rotation[1],trs.rotation[2],trs.rotation[3]},
                        {trs.scale[0],trs.scale[1],trs.scale[2]}};
        if (node.meshIndex) { item.mesh_index=static_cast<std::uint32_t>(*node.meshIndex); used_mesh[*node.meshIndex]=true; }
        result.nodes.push_back(item);
        for (auto child : node.children) {
            depth[child]=depth[index]+1;
            if (depth[child]>256) return std::unexpected("Scene hierarchy exceeds 256 levels");
            pending.emplace_back(static_cast<std::uint32_t>(child),index);
        }
    }
    if (result.nodes.empty()) return std::unexpected("No scene nodes");
    for (std::size_t mesh_index=0;mesh_index<gltf.meshes.size();++mesh_index) {
        if (!used_mesh[mesh_index]) continue;
        const auto& mesh=gltf.meshes[mesh_index];
        for (std::size_t primitive_index=0;primitive_index<mesh.primitives.size();++primitive_index) {
            const auto& prim=mesh.primitives[primitive_index];
            if (prim.type!=fastgltf::PrimitiveType::Triangles || !prim.targets.empty())
                return std::unexpected("Only static triangle primitives are supported");
            if (prim.findAttribute("COLOR_0")!=prim.attributes.end())
                return std::unexpected("Vertex-color materials need renderer support before scene import");
            std::vector<GpuTriangle> tris;
            const math::Mat4 world{}, inv_world{};
            const auto pos_it = prim.findAttribute("POSITION");
            if (pos_it == prim.attributes.end()) return std::unexpected("Invalid or unsupported triangle data");
            const auto& pos_acc = gltf.accessors[pos_it->accessorIndex];
            if (fastgltf::validateAccessorBounds(gltf, pos_acc) != fastgltf::Error::None) return std::unexpected("Invalid or unsupported triangle data");

            std::vector<math::Vec3> positions(pos_acc.count);
            fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                gltf, pos_acc, [&](fastgltf::math::fvec3 v, std::size_t idx) {
                    positions[idx] = math::transform_point(world, {v.x(), v.y(), v.z()});
                });

            std::vector<math::Vec3> normals;
            const auto norm_it = prim.findAttribute("NORMAL");
            if (norm_it != prim.attributes.end()) {
                const auto& norm_acc = gltf.accessors[norm_it->accessorIndex];
                if (norm_acc.count == pos_acc.count &&
                    fastgltf::validateAccessorBounds(gltf, norm_acc) == fastgltf::Error::None) {
                    normals.resize(norm_acc.count);
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                        gltf, norm_acc, [&](fastgltf::math::fvec3 n, std::size_t idx) {
                            normals[idx] = transform_normal(inv_world, {n.x(), n.y(), n.z()});
                        });
                }
            }

            std::vector<std::array<float, 2>> uvs;
            const auto uv_it = prim.findAttribute("TEXCOORD_0");
            if (uv_it != prim.attributes.end()) {
                const auto& uv_acc = gltf.accessors[uv_it->accessorIndex];
                if (uv_acc.count == pos_acc.count &&
                    fastgltf::validateAccessorBounds(gltf, uv_acc) == fastgltf::Error::None) {
                    uvs.resize(uv_acc.count);
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
                        gltf, uv_acc, [&](fastgltf::math::fvec2 uv, std::size_t idx) {
                            uvs[idx] = {uv.x(), uv.y()};
                        });
                }
            }

            std::vector<std::uint32_t> indices;
            if (prim.indicesAccessor.has_value()) {
                const auto& idx_acc = gltf.accessors[*prim.indicesAccessor];
                if (fastgltf::validateAccessorBounds(gltf, idx_acc) != fastgltf::Error::None) return std::unexpected("Invalid or unsupported triangle data");
                indices.resize(idx_acc.count);
                fastgltf::copyFromAccessor<std::uint32_t>(gltf, idx_acc, indices.data());
            } else {
                indices.resize(pos_acc.count);
                for (std::size_t i = 0; i < pos_acc.count; ++i) indices[i] = static_cast<std::uint32_t>(i);
            }

            if (indices.size()%3) return std::unexpected("Invalid triangle index count");
            for (const auto p : positions) if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
                return std::unexpected("Nonfinite vertex position");
            for (const auto n : normals) if (!std::isfinite(n.x) || !std::isfinite(n.y) || !std::isfinite(n.z))
                return std::unexpected("Nonfinite vertex normal");
            for (const auto uv : uvs) if (!std::isfinite(uv[0]) || !std::isfinite(uv[1]))
                return std::unexpected("Nonfinite texture coordinate");
            for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
                const std::uint32_t i0 = indices[i];
                const std::uint32_t i1 = indices[i + 1];
                const std::uint32_t i2 = indices[i + 2];
                if (i0 >= positions.size() || i1 >= positions.size() || i2 >= positions.size()) return std::unexpected("Invalid or unsupported triangle data");
                const math::Vec3 p0 = positions[i0];
                const math::Vec3 p1 = positions[i1];
                const math::Vec3 p2 = positions[i2];
                // Local mesh coordinates can be tiny while a parent scales
                // them up. An absolute area cutoff discards valid geometry.
                const double ax=double(p1.x)-p0.x, ay=double(p1.y)-p0.y, az=double(p1.z)-p0.z;
                const double bx=double(p2.x)-p0.x, by=double(p2.y)-p0.y, bz=double(p2.z)-p0.z;
                const double nx=ay*bz-az*by, ny=az*bx-ax*bz, nz=ax*by-ay*bx;
                const double length=std::hypot(nx,ny,nz);
                if (length==0) continue;
                const math::Vec3 flat_n{static_cast<float>(nx/length),static_cast<float>(ny/length),static_cast<float>(nz/length)};
                const math::Vec3 n0 = normals.empty() ? flat_n : normals[i0];
                const math::Vec3 n1 = normals.empty() ? flat_n : normals[i1];
                const math::Vec3 n2 = normals.empty() ? flat_n : normals[i2];

                GpuTriangle t{};
                t.v0[0] = p0.x; t.v0[1] = p0.y; t.v0[2] = p0.z; t.v0[3] = uvs.empty() ? 0.0f : uvs[i0][0];
                t.v1[0] = p1.x; t.v1[1] = p1.y; t.v1[2] = p1.z; t.v1[3] = uvs.empty() ? 0.0f : uvs[i1][0];
                t.v2[0] = p2.x; t.v2[1] = p2.y; t.v2[2] = p2.z; t.v2[3] = uvs.empty() ? 0.0f : uvs[i2][0];
                t.n0[0] = n0.x; t.n0[1] = n0.y; t.n0[2] = n0.z; t.n0[3] = uvs.empty() ? 0.0f : uvs[i0][1];
                t.n1[0] = n1.x; t.n1[1] = n1.y; t.n1[2] = n1.z; t.n1[3] = uvs.empty() ? 0.0f : uvs[i1][1];
                t.n2[0] = n2.x; t.n2[1] = n2.y; t.n2[2] = n2.z; t.n2[3] = uvs.empty() ? 0.0f : uvs[i2][1];
                tris.push_back(t);
            }
            // Keep an empty mesh asset/primitive entity for authored helpers.
            // Rendering and picking already skip empty BVHs; hierarchy and
            // primitive associations must survive save/reopen.
            result.primitives.push_back({static_cast<std::uint32_t>(mesh_index), static_cast<std::uint32_t>(primitive_index),
                static_cast<std::uint32_t>(prim.materialIndex.value_or(gltf.materials.size())),build_bvh(std::move(tris))});
        }
    }
    return result;
}

std::expected<LoadedHdrImage, std::string> load_hdr_skybox(std::string_view path) {
    if (path.empty()) return std::unexpected("HDR skybox path is empty");
    const std::string path_str{path};
    int w = 0, h = 0, comp = 0;
    float* pixels = stbi_loadf(path_str.c_str(), &w, &h, &comp, 4);
    if (!pixels || w <= 0 || h <= 0) {
        const char* reason = stbi_failure_reason();
        return std::unexpected(std::string{"Failed to load HDR skybox: "} + (reason ? reason : "unknown error"));
    }
    LoadedHdrImage img{};
    img.width = static_cast<std::uint32_t>(w);
    img.height = static_cast<std::uint32_t>(h);
    const std::size_t count = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u;
    img.rgba32f.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        const float v = pixels[i];
        img.rgba32f[i] = std::isfinite(v) ? std::max(0.0f, v) : 0.0f;
    }
    stbi_image_free(pixels);
    return img;
}

LoadedHdrImage generate_procedural_skybox(std::uint32_t width, std::uint32_t height) {
    LoadedHdrImage img{};
    img.width = width;
    img.height = height;
    img.rgba32f.resize(static_cast<std::size_t>(width) * height * 4u);

    const math::Vec3 sun_dir = math::normalize({0.58f, 0.42f, 0.69f});
    for (std::uint32_t y = 0; y < height; ++y) {
        // v in [0,1]: 0 = zenith (+Y), 1 = nadir (-Y), matching stbi_loadf Radiance HDR row order.
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(height);
        const float elev = (0.5f - v) * math::kPi;
        const float cy = std::cos(elev);
        const float sy = std::sin(elev);

        for (std::uint32_t x = 0; x < width; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(width);
            const float azim = (u - 0.5f) * 2.0f * math::kPi;
            const math::Vec3 dir{cy * std::cos(azim), sy, cy * std::sin(azim)};

            math::Vec3 col{};
            if (dir.y >= 0.0f) {
                const float h_t = std::pow(1.0f - dir.y, 3.0f);
                const math::Vec3 zenith{0.10f, 0.24f, 0.58f};
                const math::Vec3 horizon{0.78f, 0.85f, 0.96f};
                col = zenith * (1.0f - h_t) + horizon * h_t;

                const float sun_cos = std::max(0.0f, math::dot(dir, sun_dir));
                const float mie = std::pow(sun_cos, 16.0f) * 1.4f;
                const float disk = std::pow(sun_cos, 384.0f) * 28.0f;
                col = col + math::Vec3{1.0f, 0.86f, 0.68f} * (mie + disk);
            } else {
                const float g_t = std::clamp(-dir.y * 2.5f, 0.0f, 1.0f);
                const math::Vec3 horizon{0.35f, 0.37f, 0.40f};
                const math::Vec3 nadir{0.06f, 0.07f, 0.09f};
                col = horizon * (1.0f - g_t) + nadir * g_t;
            }

            const std::size_t idx = (static_cast<std::size_t>(y) * width + x) * 4u;
            img.rgba32f[idx + 0] = col.x;
            img.rgba32f[idx + 1] = col.y;
            img.rgba32f[idx + 2] = col.z;
            img.rgba32f[idx + 3] = 1.0f;
        }
    }
    return img;
}

} // namespace sage2::render
