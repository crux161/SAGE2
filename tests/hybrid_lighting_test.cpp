// SPDX-License-Identifier: Apache-2.0
// M7 Hybrid Lighting Core Unit & C11 ABI Verification Test
// Runs under m03, m01-sanitize (ASan/UBSan), and m01-tsan (ThreadSanitizer).
#include "render/hybrid_lighting.hpp"
#include <sage2/sage2_abi.h>
#include <sage2/sage2_lighting_abi.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

void expect(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL [hybrid_lighting_test]: %s\n", msg);
        std::exit(1);
    }
}

sage2::math::Mat4 make_proj(float fov_y_rad, float aspect, float near_z, float far_z) noexcept {
    const float f = 1.0f / std::tan(fov_y_rad * 0.5f);
    sage2::math::Mat4 p{};
    p.m[0] = f / aspect;
    p.m[5] = -f;
    p.m[10] = near_z / (far_z - near_z);
    p.m[11] = -1.0f;
    p.m[14] = (far_z * near_z) / (far_z - near_z);
    return p;
}

void test_halton_and_acescg() {
    auto j0 = sage2::render::halton_jitter_23(0);
    auto j1 = sage2::render::halton_jitter_23(1);
    auto j2 = sage2::render::halton_jitter_23(2);
    expect(std::abs(j0[0]) <= 0.5f && std::abs(j0[1]) <= 0.5f, "Halton j0 in bounds");
    expect(std::abs(j0[0] - j1[0]) > 0.1f && std::abs(j1[1] - j2[1]) > 0.1f, "Halton sequence progresses");

    const sage2::math::Vec3 test_colors[] = {
        {1.0f, 1.0f, 1.0f},
        {0.85f, 0.32f, 0.08f},
        {0.12f, 0.45f, 0.78f},
        {0.04f, 0.65f, 0.22f},
    };
    for (const auto& c : test_colors) {
        const auto ap1 = sage2::render::rec709_to_acescg(c);
        const auto back = sage2::render::acescg_to_rec709(ap1);
        expect(std::abs(back.x - c.x) < 2e-3f && std::abs(back.y - c.y) < 2e-3f && std::abs(back.z - c.z) < 2e-3f,
               "Rec.709 <-> ACEScg AP1 roundtrip");
    }
    const auto w_ap1 = sage2::render::rec709_to_acescg({1.0f, 1.0f, 1.0f});
    expect(std::abs(w_ap1.x - 1.0f) < 5e-3f && std::abs(w_ap1.y - 1.0f) < 5e-3f && std::abs(w_ap1.z - 1.0f) < 5e-3f,
           "D65 white invariant in ACEScg");
}

void test_clustered_light_grid() {
    sage2::render::ClusteredLightGrid grid;
    for (int i = 0; i < 40; ++i) {
        Sage2LightDesc l{};
        l.position[0] = -18.0f + static_cast<float>(i % 10) * 4.0f;
        l.position[1] = 1.8f;
        l.position[2] = -2.0f - static_cast<float>(i / 10) * 6.0f;
        l.radius = 7.5f;
        l.color[0] = 1.0f; l.color[1] = 0.48f; l.color[2] = 0.14f;
        l.intensity = 16.0f;
        l.kind = SAGE2_LIGHT_KIND_FIRE_AREA;
        l.flicker_phase = static_cast<float>(i) * 0.7f;
        l.cast_shadow = (i < 8) ? 1u : 0u;
        expect(grid.add(l), "add fire light");
    }
    expect(grid.count() == 40u, "40 lights registered");
    expect(grid.shadow_caster_count() == 8u, "8 shadow-casting lights");

    const auto cam_world = sage2::math::camera_transform({0.0f, 4.5f, 18.0f}, 0.0f, -10.0f);
    const auto view = sage2::math::mat4_inverse(cam_world);
    const auto proj = make_proj(48.0f * sage2::math::kDegToRad, 16.0f / 9.0f, 0.15f, 140.0f);
    std::vector<sage2::render::GpuSceneLight> gpu_lights;
    std::vector<sage2::render::GpuLightClusterHeader> headers;
    std::vector<std::uint32_t> indices;
    grid.build(view, proj, 0.15f, 140.0f, 1.25f, 1.1f, gpu_lights, headers, indices);
    expect(headers.size() == sage2::render::kLightClusterTotal, "16x9x24 cluster header count");
    std::uint32_t nonempty_clusters = 0u;
    for (const auto& h : headers) {
        if (h.count > 0u) ++nonempty_clusters;
    }
    expect(nonempty_clusters > 300u, "lights assigned into frustum clusters");
    expect(!indices.empty(), "packed light indices populated");
}

void test_csm_cascades() {
    Sage2Camera cam{};
    cam.position = {0.0f, 4.5f, 18.0f};
    cam.yaw_deg = 0.0f;
    cam.pitch_deg = -10.0f;
    cam.fov_y_deg = 48.0f;
    const auto sun = sage2::math::normalize({0.35f, 0.30f, -0.88f});
    const auto csm = sage2::render::build_csm_cascades(cam, 16.0f / 9.0f, sun);
    expect(csm.split_depths[0] > 0.15f && csm.split_depths[1] > csm.split_depths[0] &&
           csm.split_depths[2] > csm.split_depths[1],
           "CSM cascades strictly increasing");
    for (std::uint32_t c = 0; c < sage2::render::kCsmCascades; ++c) {
        expect(std::isfinite(csm.light_vp_r[c][0][0]) && std::isfinite(csm.light_vp_r[c][3][3]), "CSM matrix finite");
    }
}

void test_proxy_bvh_and_ddgi_chebyshev() {
    // Thick separating wall at z = 0 with a warm fire emitter on z = -3 side
    sage2::render::SceneProxyBvh bvh;
    bvh.add_box({-10.0f, 0.0f, -0.35f}, {10.0f, 8.0f, 0.35f}, {0.45f, 0.42f, 0.40f}, 0.7f, 0.0f, 0.0f);
    bvh.add_box({-20.0f, -0.5f, -20.0f}, {20.0f, 0.0f, 20.0f}, {0.28f, 0.29f, 0.31f}, 0.4f, 0.0f, 0.0f);
    bvh.add_box({-1.0f, 0.5f, -4.0f}, {1.0f, 2.5f, -2.0f}, {1.0f, 0.5f, 0.15f}, 0.5f, 0.0f, 0.0f,
                {22.0f, 9.0f, 2.0f}, true);
    bvh.build();
    expect(!bvh.nodes().empty(), "Proxy BVH built");

    expect(bvh.occluded({0.0f, 1.5f, 3.0f}, {0.0f, 0.0f, -1.0f}, 0.05f, 6.0f), "BVH occludes ray across wall");
    const auto hit = bvh.intersect({0.0f, 1.5f, -1.0f}, {0.0f, 0.0f, -1.0f}, 0.05f, 10.0f);
    expect(hit.box_index != UINT32_MAX && bvh.boxes()[hit.box_index].emissive_pad[3] > 0.5f,
           "BVH hits fire emitter box on open side");

    const auto d0 = sage2::math::normalize({0.4f, -0.7f, 0.55f});
    const auto uv = sage2::render::oct_encode(d0);
    const auto d1 = sage2::render::oct_decode(uv[0], uv[1]);
    expect(sage2::math::dot(d0, d1) > 0.999f, "Octahedral encode/decode accuracy");

    sage2::render::DdgiProbeVolume probes;
    probes.configure({-12.0f, 0.5f, -12.0f}, {2.2f, 1.8f, 2.2f});
    std::vector<Sage2LightDesc> fire_lights(1);
    fire_lights[0].position[0] = 0.0f; fire_lights[0].position[1] = 1.5f; fire_lights[0].position[2] = -3.0f;
    fire_lights[0].radius = 12.0f;
    fire_lights[0].color[0] = 1.0f; fire_lights[0].color[1] = 0.45f; fire_lights[0].color[2] = 0.1f;
    fire_lights[0].intensity = 28.0f;
    probes.bake(bvh, fire_lights, sage2::math::normalize({0.0f, 0.4f, -0.9f}), 4.0f, 1.2f, true);
    expect(probes.active_probe_count() > 500u, "DDGI active probes baked");

    const auto front_irr = probes.sample_irradiance({0.0f, 1.5f, -1.2f}, {0.0f, 0.0f, -1.0f});
    const auto back_irr = probes.sample_irradiance({0.0f, 1.5f, 1.2f}, {0.0f, 0.0f, 1.0f});
    expect(front_irr.x > back_irr.x * 1.25f, "DDGI Chebyshev visibility suppresses fire light bleed through wall");
}

void test_psnr_ssim_and_c11_abi() {
    std::vector<std::uint8_t> a(16u * 16u * 3u, 120u);
    auto b = a;
    float rmse = 0.0f, psnr = 0.0f, ssim = 0.0f;
    expect(sage2::render::compute_psnr_ssim_rgb8(a.data(), b.data(), 16u, 16u, rmse, psnr, ssim), "identical oracle");
    expect(rmse < 1e-6f && psnr > 55.0f && ssim > 0.999f, "Identical image PSNR/SSIM");

    for (std::size_t y = 0; y < 16u; ++y) {
        for (std::size_t x = 0; x < 16u; ++x) {
            const std::size_t idx = (y * 16u + x) * 3u;
            const bool hi = ((x + y) % 2u) == 0u;
            b[idx + 0] = hi ? 240u : 25u;
            b[idx + 1] = hi ? 190u : 20u;
            b[idx + 2] = hi ? 90u : 30u;
        }
    }
    expect(sage2::render::compute_psnr_ssim_rgb8(a.data(), b.data(), 16u, 16u, rmse, psnr, ssim), "modified oracle");
    expect(rmse > 0.10f && psnr > 5.0f && psnr < 25.0f && ssim < 0.85f, "Modified image PSNR/SSIM sensitivity");

    Sage2EngineApi core{};
    Sage2LightingApi lt{};
    expect(sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(core), &core) == SAGE2_OK, "engine API");
    expect(sage2_get_lighting_api(SAGE2_LIGHTING_ABI_VERSION, sizeof(lt), &lt) == SAGE2_OK, "lighting API");
    expect(sage2_get_lighting_api(99u, sizeof(lt), &lt) == SAGE2_ERROR_ABI_VERSION, "lighting ABI version guard");
    expect(sage2_get_lighting_api(SAGE2_LIGHTING_ABI_VERSION, 8u, &lt) == SAGE2_ERROR_BUFFER_SIZE, "lighting ABI size guard");

    Sage2Engine engine = SAGE2_INVALID_ENGINE;
    const Sage2EngineConfig cfg{SAGE2_ABI_VERSION, sizeof(cfg), 64u, 64u, nullptr, nullptr};
    expect(core.create(&cfg, &engine) == SAGE2_OK, "create engine");

    Sage2LightingCaps caps{};
    expect(lt.caps_get(engine, &caps) == SAGE2_OK, "caps_get");
    expect(caps.csm_cascades == 3u && caps.probe_grid_x == 12u && caps.max_lights == 256u, "caps values");

    expect(lt.build_firelit_courtyard_showcase(engine, 20u) == SAGE2_OK, "build firelit courtyard CPU");
    expect(lt.set_rt_enabled(engine, 1u) == SAGE2_OK, "enable RT CPU");
    expect(lt.set_rt_enabled(engine, 0u) == SAGE2_OK, "disable RT CPU");
    expect(lt.set_rt_enabled(engine, 1u) == SAGE2_OK, "re-enable RT CPU");

    Sage2LightingStats st{};
    expect(lt.stats_get(engine, &st) == SAGE2_OK, "stats_get");
    expect(st.rt_active == 1u && st.rt_mode_switches == 3u && st.rt_switch_reallocs == 0u,
           "zero reallocations across RT toggles");
    expect(st.active_lights >= 30u && st.active_probes > 500u, "firelit lights and DDGI probes active");

    float c_rmse = 0.0f, c_psnr = 0.0f, c_ssim = 0.0f;
    expect(lt.compare_images_psnr_ssim(a.data(), b.data(), 16u, 16u, &c_rmse, &c_psnr, &c_ssim) == SAGE2_OK,
           "C11 compare_images_psnr_ssim");
    expect(core.destroy(engine) == SAGE2_OK, "destroy engine");
    expect(c_rmse > 0.10f && c_psnr > 5.0f && c_psnr < 25.0f && c_ssim < 0.85f, "C11 PSNR/SSIM values");
}

} // namespace

int main() {
    test_halton_and_acescg();
    test_clustered_light_grid();
    test_csm_cascades();
    test_proxy_bvh_and_ddgi_chebyshev();
    test_psnr_ssim_and_c11_abi();
    std::puts("PASS m7.hybrid-lighting-core (Clustered 16x9x24 lights, 3-cascade CSM, DDGI Chebyshev probes, SAH Proxy BVH, Halton, ACEScg, PSNR/SSIM, C11 ABI)");
    return 0;
}
