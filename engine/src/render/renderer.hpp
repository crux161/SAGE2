// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "../scene.hpp"
#include "../core/profiler.hpp"
#include "bvh.hpp"
#include "truetype.hpp"
#include <sage2/sage2_atmosphere_abi.h>
#include <sage2/sage2_graphics_abi.h>
#include <sage2/sage2_lookdev_abi.h>
#include <sage2/sage2_overlay_abi.h>
#include <sage2/sage2_telemetry_abi.h>
#include <sage2/sage2_viewport_abi.h>
#include <sage2/sage2_visbuf_abi.h>
#include <sage2/sage2_lighting_abi.h>
#include <memory>
#include <string>
#include <string_view>

namespace sage2::world { class World; class FieldBus; struct WorldPos; }
namespace sage2::render { class ReshadeFx; }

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
    Result<Sage2GraphicsFrame> draw(Assets&, Scene&, std::uint32_t width, std::uint32_t height, bool capture,
                                    core::Profiler* profiler = nullptr);
    Sage2GraphicsInfo info() const;
    const std::vector<std::uint8_t>& pixels() const;
    void release_demo(Assets&, Scene&);

    // M1 Look-Dev API (Laura-inspired compute path tracer + live shader hot-reload)
    Sage2RenderSettings settings() const noexcept;
    Result<void> set_settings(const Sage2RenderSettings& s);
    Sage2PostSettings post_settings() const noexcept;
    Result<void> set_post_settings(const Sage2PostSettings& s);
    Sage2Camera camera() const noexcept;
    Result<void> set_camera(const Sage2Camera& cam);
    Result<Sage2MaterialParams> material_params(const Assets& assets, Sage2AssetHandle material) const;
    Result<void> set_material_params(Assets& assets, Sage2AssetHandle material, const Sage2MaterialParams& params);
    void reset_accumulation() noexcept;
    Result<void> load_showcase(Assets& assets, Scene& scene, std::string_view gltf_path, std::string_view hdr_path);
    Result<std::pair<Sage2AssetHandle, Sage2AssetHandle>> load_gltf_mesh(
        Assets& assets, Sage2AssetGuid guid, std::string_view path);
    Result<Sage2Entity> import_gltf_scene(Assets&, Scene&, Sage2AssetGuid, std::string_view, float meters_per_unit);
    Result<Sage2AssetHandle> create_primitive_mesh(Assets& assets, Sage2AssetGuid guid, std::uint32_t kind);
    Result<Sage2AssetHandle> create_custom_mesh(Assets& assets, Sage2AssetGuid guid,
                                                std::uint64_t user_tag,
                                                std::vector<render::GpuTriangle> triangles);
    void release_import_textures(const Assets&,std::span<const Sage2AssetHandle>);
    Result<void> load_skybox_hdr(std::string_view path);
    Result<void> reload_shaders();
    Sage2LookDevStats lookdev_stats() const noexcept;

    // M4 Physical Atmosphere LUT & Dithering API
    Sage2AtmosphereSettings atmosphere_settings() const noexcept;
    Result<void> set_atmosphere_settings(const Sage2AtmosphereSettings& settings);

    // M4 2D SDF Overlay & GPU Vector Text Batch Synchronization
    void set_overlay_batch(std::span<const Sage2OverlayShape> shapes,
                           std::span<const render::GpuGlyphInstance> glyphs,
                           std::span<const render::GpuQuadBezier> curves,
                           std::uint64_t curves_revision);

    // M5 Render Graph, Hardware Timestamp & GPU Memory Telemetry API
    Sage2RenderGraphStats render_graph_stats() const noexcept;
    Sage2MemoryStats memory_stats() const noexcept;
    Sage2QueueCaps queue_caps() const noexcept;
    std::vector<Sage2GpuPassTiming> pass_timings() const;
    std::string export_graph_json() const;

    // M6 GPU-Driven Visibility Buffer, Virtualized Geometry & Clustered Decals API
    Sage2VisBufSettings visbuf_settings() const noexcept;
    Result<void> set_visbuf_settings(const Sage2VisBufSettings& s);
    Sage2VisBufStats visbuf_stats() const noexcept;
    Result<void> set_visbuf_streaming_foci(std::span<const Sage2Vec3> foci);
    void visbuf_decal_clear() noexcept;
    Result<void> visbuf_decal_add(const Sage2DecalDesc& decal);
    Result<std::uint32_t> visbuf_cook_mesh(const Assets& assets, Sage2AssetHandle mesh);
    Result<void> visbuf_build_courtyard_showcase(std::uint32_t target_millions_tris);
    std::vector<Sage2ClusterPageInfo> visbuf_page_snapshot() const;

    // M7 Toggleable Hybrid Lighting, Shadows, Temporal Pipeline & RT GI API
    Sage2LightingCaps lighting_caps() const noexcept;
    Sage2LightingSettings lighting_settings() const noexcept;
    Result<void> set_lighting_settings(const Sage2LightingSettings& s);
    Sage2LightingStats lighting_stats() const noexcept;
    Result<void> set_lighting_rt_enabled(bool enabled);
    void lighting_light_clear() noexcept;
    Result<void> lighting_light_add(const Sage2LightDesc& light);
    Result<void> lighting_build_firelit_courtyard_showcase(Assets& assets, Scene& scene, std::uint32_t target_millions_tris);

    // M8 streamed world. attach_world(nullptr) returns every node before the world dies.
    void attach_world(world::World* world);
    void idle_for_world() noexcept;
    void set_world_camera(world::WorldPos camera) noexcept;
    void set_fields(world::FieldBus* fields) noexcept; // M9; outlives the renderer

    render::ReshadeFx& effects() noexcept;

    // M3 Viewport Picking, Selection Outline & 3D Transform Gizmo API
    Sage2ViewportOverlay viewport_overlay() const noexcept;
    Result<void> set_viewport_overlay(const Sage2ViewportOverlay& overlay);
    // The 64-bit eye, whichever camera call set it last, and the unit view ray through a pixel.
    PrecisePosition eye() const noexcept;
    math::Vec3 view_ray(float norm_x, float norm_y, float aspect) const noexcept;
    Result<Sage2WorldPickResult> pick_ray(const Assets& assets, Scene& scene,
                                          float norm_x, float norm_y, float aspect) const;
    Result<Sage2WorldTransform> gizmo_drag(const Assets& assets, const Scene& scene, Sage2Entity entity,
                                           std::uint32_t gizmo_mode, std::uint32_t gizmo_axis,
                                           float prev_nx, float prev_ny,
                                           float cur_nx, float cur_ny, float aspect) const;
private:
    void release_material_texture(std::uint32_t);
    std::shared_ptr<VulkanState> state_;
    Result<void> device();
    Result<void> demo(Assets&, Scene&);
    Result<void> swapchain(std::uint32_t width, std::uint32_t height, Assets&);
    Result<void> pipeline(Assets&);
    Result<void> init_lookdev_resources();
    Result<void> build_lookdev_pipelines(std::span<const std::uint32_t> pt_spv,
                                         std::span<const std::uint32_t> post_spv,
                                         std::span<const std::uint32_t> pv_spv,
                                         std::span<const std::uint32_t> pf_spv,
                                         std::span<const std::uint32_t> atmo_trans_spv,
                                         std::span<const std::uint32_t> atmo_sky_spv,
                                         std::span<const std::uint32_t> atmo_aerial_spv,
                                         std::span<const std::uint32_t> ov_sdf_v_spv,
                                         std::span<const std::uint32_t> ov_sdf_f_spv,
                                         std::span<const std::uint32_t> ov_txt_v_spv,
                                         std::span<const std::uint32_t> ov_txt_f_spv);
    Result<void> ensure_accum_image(std::uint32_t width, std::uint32_t height);
    Result<void> upload_skybox(std::uint32_t width, std::uint32_t height, std::span<const float> rgba32f);
    Result<std::uint32_t> upload_material_texture(std::uint32_t width, std::uint32_t height,
                                                  bool srgb, std::span<const std::uint8_t> rgba8);
    Result<void> sync_geometry_buffers(Assets& assets);
    Result<void> draw_pathtrace(Assets& assets, Scene& scene, std::uint32_t image_index, bool capture,
                                Sage2GraphicsFrame& frame);
    Result<void> ensure_world_renderer();
    Result<void> draw_visbuf(Assets& assets, Scene& scene, std::uint32_t image_index, bool capture,
                             Sage2GraphicsFrame& frame);
    void clear_swapchain();
};
} // namespace sage2
