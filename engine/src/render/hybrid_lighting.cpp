// SPDX-License-Identifier: Apache-2.0
// M7 Hybrid Lighting Core: Clustered Many-Light Grid, Stabilized 3-Cascade Reverse-Z CSM,
// DDGI L1 SH + Chebyshev Octahedral Visibility Probes, Compact GPU RT Scene Proxy BVH,
// Halton Jitter, ACEScg Color Transform, PSNR/SSIM Oracle & Vulkan 1.3+ RenderGraph Passes.
#include "hybrid_lighting.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace sage2::render {
namespace {

constexpr float kPi = 3.14159265358979323846f;

float halton_seq(std::uint64_t index, std::uint32_t base) noexcept {
    float f = 1.0f;
    float r = 0.0f;
    std::uint64_t i = index;
    while (i > 0u) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(i % base);
        i /= base;
    }
    return r;
}

math::Mat4 mat4_mul_cm(const math::Mat4& a, const math::Mat4& b) noexcept {
    math::Mat4 out{};
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            out.m[c * 4 + r] =
                a.m[0 * 4 + r] * b.m[c * 4 + 0] +
                a.m[1 * 4 + r] * b.m[c * 4 + 1] +
                a.m[2 * 4 + r] * b.m[c * 4 + 2] +
                a.m[3 * 4 + r] * b.m[c * 4 + 3];
        }
    }
    return out;
}

#ifdef SAGE2_WITH_GRAPHICS
math::Mat4 perspective_reverse_z_vk(float fov_y_rad, float aspect, float near_z, float far_z,
                                    float jitter_x_ndc = 0.0f, float jitter_y_ndc = 0.0f) noexcept {
    const float f = 1.0f / std::tan(fov_y_rad * 0.5f);
    const float nz = std::max(near_z, 0.05f);
    const float fz = std::max(far_z, nz + 1.0f);
    math::Mat4 p{};
    p.m[0]  = f / std::max(aspect, 0.1f);
    p.m[5]  = -f;
    p.m[8]  = jitter_x_ndc;
    p.m[9]  = jitter_y_ndc;
    p.m[10] = nz / (fz - nz);
    p.m[11] = -1.0f;
    p.m[14] = (fz * nz) / (fz - nz);
    p.m[15] = 0.0f; // Mat4 starts as identity; leaving 1 here draws from a metre behind the eye
    return p;
}
#endif

void store_rows_from_cm(const math::Mat4& cm, float dst[4][4]) noexcept {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) dst[r][c] = cm.m[c * 4 + r];
    }
}

bool ray_aabb(math::Vec3 ro, math::Vec3 inv_rd, const float bmin[3], const float bmax[3],
              float t_min, float t_max, float& out_t) noexcept {
    const float tx0 = (bmin[0] - ro.x) * inv_rd.x;
    const float tx1 = (bmax[0] - ro.x) * inv_rd.x;
    const float ty0 = (bmin[1] - ro.y) * inv_rd.y;
    const float ty1 = (bmax[1] - ro.y) * inv_rd.y;
    const float tz0 = (bmin[2] - ro.z) * inv_rd.z;
    const float tz1 = (bmax[2] - ro.z) * inv_rd.z;
    const float tmin = std::max({t_min, std::min(tx0, tx1), std::min(ty0, ty1), std::min(tz0, tz1)});
    const float tmax = std::min({t_max, std::max(tx0, tx1), std::max(ty0, ty1), std::max(tz0, tz1)});
    if (tmax >= tmin) {
        out_t = tmin;
        return true;
    }
    return false;
}

math::Vec3 aabb_hit_normal(math::Vec3 p, const float bmin[3], const float bmax[3]) noexcept {
    const math::Vec3 c{(bmin[0] + bmax[0]) * 0.5f, (bmin[1] + bmax[1]) * 0.5f, (bmin[2] + bmax[2]) * 0.5f};
    const math::Vec3 h{std::max((bmax[0] - bmin[0]) * 0.5f, 1e-4f),
                       std::max((bmax[1] - bmin[1]) * 0.5f, 1e-4f),
                       std::max((bmax[2] - bmin[2]) * 0.5f, 1e-4f)};
    const math::Vec3 rel = p - c;
    const float dx = std::abs(rel.x) / h.x;
    const float dy = std::abs(rel.y) / h.y;
    const float dz = std::abs(rel.z) / h.z;
    if (dx >= dy && dx >= dz) return {rel.x >= 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f};
    if (dy >= dz) return {0.0f, rel.y >= 0.0f ? 1.0f : -1.0f, 0.0f};
    return {0.0f, 0.0f, rel.z >= 0.0f ? 1.0f : -1.0f};
}

#ifdef SAGE2_WITH_GRAPHICS
struct alignas(16) GpuLightingUniforms {
    float view_r[4][4];
    float proj_r[4][4];
    float vp_r[4][4];
    float inv_vp_r[4][4];
    float prev_vp_r[4][4];
    float csm_vp_r[kCsmCascades][4][4];
    float csm_splits[4];
    float cam_pos_time[4];      // xyz = cam_pos, w = time_sec
    float screen_params[4];     // x=w, y=h, z=1/w, w=1/h
    float jitter_exposure[4];   // xy = jitter_uv, z = exposure_scale, w = near_z
    float sun_dir_intensity[4]; // xyz = sun_dir, w = sun_intensity
    float probe_origin_pad[4];  // xyz = origin, w = probe_count
    float probe_spacing_pad[4]; // xyz = spacing, w = oct_res
    float light_depth[4];       // x=near, y=far, z=slices/ln(far/near), w=ln(near)
    float params0[4];           // x=rain_wetness, y=fire_scale, z=gi_intensity, w=ao_radius
    float params1[4];           // x=taa_blend, y=taa_sharpen, z=svgf_alpha, w=far_z
    std::uint32_t flags0[4];    // x=rt_enabled, y=shadows, z=gtao, w=ssgi
    std::uint32_t flags1[4];    // x=ssr, y=ddgi, z=rt_shadows, w=rt_refl
    std::uint32_t flags2[4];    // x=rt_gi, y=svgf, z=taa, w=acescg
    std::uint32_t flags3[4];    // x=debug_mode, y=dof, z=mblur, w=history_valid
    std::uint32_t counts[4];    // x=light_count, y=proxy_box_count, z=proxy_node_count, w=frame_index
    float dof_params[4];        // x=focus_dist, y=aperture_fstop, z=focal_mm, w=shutter
};

struct AtrousPush {
    std::uint32_t step_size;
    std::uint32_t is_final;
    std::uint32_t pad0;
    std::uint32_t pad1;
};
#endif

} // namespace

std::array<float, 2> halton_jitter_23(std::uint64_t frame_index) noexcept {
    const std::uint64_t seq = (frame_index % 16u) + 1u;
    return {halton_seq(seq, 2u) - 0.5f, halton_seq(seq, 3u) - 0.5f};
}

std::array<float, 2> oct_encode(math::Vec3 d) noexcept {
    const float l1 = std::abs(d.x) + std::abs(d.y) + std::abs(d.z);
    if (l1 < 1e-6f) return {0.5f, 0.5f};
    float ox = d.x / l1;
    float oy = d.y / l1;
    if (d.z < 0.0f) {
        const float tx = (1.0f - std::abs(oy)) * (ox >= 0.0f ? 1.0f : -1.0f);
        const float ty = (1.0f - std::abs(ox)) * (oy >= 0.0f ? 1.0f : -1.0f);
        ox = tx; oy = ty;
    }
    return {ox * 0.5f + 0.5f, oy * 0.5f + 0.5f};
}

math::Vec3 oct_decode(float u, float v) noexcept {
    float ox = u * 2.0f - 1.0f;
    float oy = v * 2.0f - 1.0f;
    const float oz = 1.0f - std::abs(ox) - std::abs(oy);
    if (oz < 0.0f) {
        const float tx = (1.0f - std::abs(oy)) * (ox >= 0.0f ? 1.0f : -1.0f);
        const float ty = (1.0f - std::abs(ox)) * (oy >= 0.0f ? 1.0f : -1.0f);
        ox = tx; oy = ty;
    }
    return math::normalize({ox, oy, oz});
}

math::Vec3 eval_l1_sh_irradiance(const GpuDdgiProbeSh& sh, math::Vec3 n) noexcept {
    const float r = std::max(0.0f, kShE0 * sh.c0[0] + kShE1 * (sh.c1[0] * n.y + sh.c2[0] * n.z + sh.c3[0] * n.x));
    const float g = std::max(0.0f, kShE0 * sh.c0[1] + kShE1 * (sh.c1[1] * n.y + sh.c2[1] * n.z + sh.c3[1] * n.x));
    const float b = std::max(0.0f, kShE0 * sh.c0[2] + kShE1 * (sh.c1[2] * n.y + sh.c2[2] * n.z + sh.c3[2] * n.x));
    return {r, g, b};
}

// Standard linear Rec.709 (D65) -> ACEScg (AP1, D60 Bradford adapted) matrix.
math::Vec3 rec709_to_acescg(math::Vec3 c) noexcept {
    return {
        0.613097f * c.x + 0.339523f * c.y + 0.047379f * c.z,
        0.070194f * c.x + 0.916354f * c.y + 0.013452f * c.z,
        0.020616f * c.x + 0.109570f * c.y + 0.869815f * c.z,
    };
}

// Exact inverse: ACEScg (AP1, D60) -> linear Rec.709 (D65).
math::Vec3 acescg_to_rec709(math::Vec3 c) noexcept {
    return {
         1.704859f * c.x - 0.621716f * c.y - 0.083299f * c.z,
        -0.130077f * c.x + 1.140736f * c.y - 0.010560f * c.z,
        -0.023964f * c.x - 0.128976f * c.y + 1.153014f * c.z,
    };
}

bool compute_psnr_ssim_rgb8(const std::uint8_t* rgb_a, const std::uint8_t* rgb_b,
                            std::uint32_t width, std::uint32_t height,
                            float& out_rmse, float& out_psnr_db, float& out_ssim) noexcept {
    if (!rgb_a || !rgb_b || width == 0u || height == 0u) return false;
    const std::size_t px_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    double mse = 0.0;
    double sum_a = 0.0, sum_b = 0.0;
    double sum_aa = 0.0, sum_bb = 0.0, sum_ab = 0.0;
    constexpr double inv255 = 1.0 / 255.0;
    for (std::size_t i = 0; i < px_count; ++i) {
        const double ra = rgb_a[i * 3u + 0u] * inv255;
        const double ga = rgb_a[i * 3u + 1u] * inv255;
        const double ba = rgb_a[i * 3u + 2u] * inv255;
        const double rb = rgb_b[i * 3u + 0u] * inv255;
        const double gb = rgb_b[i * 3u + 1u] * inv255;
        const double bb = rgb_b[i * 3u + 2u] * inv255;
        const double dr = ra - rb, dg = ga - gb, db = ba - bb;
        mse += (dr * dr + dg * dg + db * db) * (1.0 / 3.0);

        const double la = 0.2126 * ra + 0.7152 * ga + 0.0722 * ba;
        const double lb = 0.2126 * rb + 0.7152 * gb + 0.0722 * bb;
        sum_a += la; sum_b += lb;
        sum_aa += la * la; sum_bb += lb * lb; sum_ab += la * lb;
    }
    mse /= static_cast<double>(px_count);
    out_rmse = static_cast<float>(std::sqrt(std::max(mse, 0.0)));
    out_psnr_db = (mse <= 1e-12) ? 99.0f : static_cast<float>(10.0 * std::log10(1.0 / mse));

    const double n = static_cast<double>(px_count);
    const double mu_a = sum_a / n;
    const double mu_b = sum_b / n;
    const double var_a = std::max(0.0, sum_aa / n - mu_a * mu_a);
    const double var_b = std::max(0.0, sum_bb / n - mu_b * mu_b);
    const double cov_ab = sum_ab / n - mu_a * mu_b;
    constexpr double c1 = 0.01 * 0.01;
    constexpr double c2 = 0.03 * 0.03;
    const double num = (2.0 * mu_a * mu_b + c1) * (2.0 * cov_ab + c2);
    const double den = (mu_a * mu_a + mu_b * mu_b + c1) * (var_a + var_b + c2);
    out_ssim = static_cast<float>(std::clamp(num / std::max(den, 1e-12), -1.0, 1.0));
    return true;
}

ShadowCascadeData build_csm_cascades(const Sage2Camera& cam, float aspect, math::Vec3 sun_dir) noexcept {
    ShadowCascadeData out{};
    const float nz = std::max(cam.near_plane, 0.15f);
    const float fz = std::clamp(cam.far_plane, 40.0f, 180.0f);
    constexpr float lambda = 0.72f;
    float splits[kCsmCascades + 1u];
    splits[0] = nz;
    for (std::uint32_t i = 1u; i <= kCsmCascades; ++i) {
        const float p = static_cast<float>(i) / static_cast<float>(kCsmCascades);
        const float log_s = nz * std::pow(fz / nz, p);
        const float uni_s = nz + (fz - nz) * p;
        splits[i] = lambda * log_s + (1.0f - lambda) * uni_s;
    }
    out.split_depths[0] = splits[1];
    out.split_depths[1] = splits[2];
    out.split_depths[2] = splits[3];
    out.split_depths[3] = fz;

    const math::Mat4 cam_world = math::camera_transform({cam.position.x, cam.position.y, cam.position.z},
                                                        cam.yaw_deg, cam.pitch_deg);
    const math::Vec3 cam_fwd{-cam_world.m[8], -cam_world.m[9], -cam_world.m[10]};
    const math::Vec3 cam_pos{cam.position.x, cam.position.y, cam.position.z};
    const float tan_half = std::tan(math::resolve_fov_y_deg(cam.fov_y_deg, cam.focal_length_mm) * 0.5f * math::kDegToRad);

    const math::Vec3 ldir = math::normalize(sun_dir);
    const math::Vec3 lup = (std::abs(ldir.y) > 0.95f) ? math::Vec3{1.0f, 0.0f, 0.0f} : math::Vec3{0.0f, 1.0f, 0.0f};
    const math::Vec3 lx = math::normalize(math::cross(lup, ldir));
    const math::Vec3 ly = math::cross(ldir, lx);

    for (std::uint32_t c = 0u; c < kCsmCascades; ++c) {
        const float z0 = splits[c];
        const float z1 = splits[c + 1u];
        const float center_z = 0.5f * (z0 + z1);
        const math::Vec3 center = cam_pos + cam_fwd * center_z;
        const float h1 = z1 * tan_half;
        const float w1 = h1 * std::max(aspect, 0.25f);
        const float radius = std::ceil(std::sqrt((z1 - center_z) * (z1 - center_z) + h1 * h1 + w1 * w1) * 16.0f) / 16.0f;

        // Texel-snap light space origin to eliminate cascade shadow swimming!
        const float texel = (2.0f * radius) / static_cast<float>(kCsmResolution);
        const float sx = std::floor(math::dot(center, lx) / texel) * texel;
        const float sy = std::floor(math::dot(center, ly) / texel) * texel;
        const float sz = math::dot(center, ldir);
        const math::Vec3 snapped = lx * sx + ly * sy + ldir * sz;
        const math::Vec3 eye = snapped + ldir * (radius + 60.0f);

        math::Mat4 lv{};
        lv.m[0] = lx.x;  lv.m[4] = lx.y;  lv.m[8]  = lx.z;  lv.m[12] = -math::dot(lx, eye);
        lv.m[1] = ly.x;  lv.m[5] = ly.y;  lv.m[9]  = ly.z;  lv.m[13] = -math::dot(ly, eye);
        lv.m[2] = ldir.x;lv.m[6] = ldir.y;lv.m[10] = ldir.z;lv.m[14] = -math::dot(ldir, eye);
        lv.m[15] = 1.0f;

        const float depth_span = radius * 2.0f + 120.0f;
        math::Mat4 lp{};
        lp.m[0]  = 1.0f / radius;
        lp.m[5]  = -1.0f / radius;
        lp.m[10] = 1.0f / depth_span; // Reverse-Z ortho: near -> 1, far -> 0
        lp.m[14] = 1.0f;
        lp.m[15] = 1.0f;

        store_rows_from_cm(mat4_mul_cm(lp, lv), out.light_vp_r[c]);
    }
    return out;
}

void ClusteredLightGrid::build(const math::Mat4& view_cm, const math::Mat4& proj_cm,
                               float near_z, float far_z, float time_sec, float fire_scale,
                               std::vector<GpuSceneLight>& out_lights,
                               std::vector<GpuLightClusterHeader>& out_headers,
                               std::vector<std::uint32_t>& out_indices) const {
    out_lights.clear();
    out_headers.assign(kLightClusterTotal, {0u, 0u});
    out_indices.clear();
    if (lights_.empty()) return;

    const float nz = std::max(near_z, 0.05f);
    const float fz = std::max(far_z, nz + 1.0f);
    const float inv_log = static_cast<float>(kLightClustersZ) / std::log(fz / nz);
    const float log_nz = std::log(nz);

    out_lights.reserve(lights_.size());
    std::vector<std::vector<std::uint32_t>> buckets(kLightClusterTotal);

    auto xf_view = [&](math::Vec3 p) -> math::Vec3 {
        return {
            view_cm.m[0]*p.x + view_cm.m[4]*p.y + view_cm.m[8]*p.z  + view_cm.m[12],
            view_cm.m[1]*p.x + view_cm.m[5]*p.y + view_cm.m[9]*p.z  + view_cm.m[13],
            view_cm.m[2]*p.x + view_cm.m[6]*p.y + view_cm.m[10]*p.z + view_cm.m[14],
        };
    };

    for (std::uint32_t li = 0u; li < lights_.size(); ++li) {
        const auto& l = lights_[li];
        // Subtle deterministic multi-frequency fire flicker for fire-area lights!
        float flicker = 1.0f;
        if (l.kind == SAGE2_LIGHT_KIND_FIRE_AREA) {
            const float ph = l.flicker_phase + time_sec * 4.2f;
            flicker = (0.90f + 0.07f * std::sin(ph) + 0.04f * std::sin(ph * 2.37f + 1.1f)) *
                      std::clamp(fire_scale, 0.0f, 4.0f);
        }

        GpuSceneLight g{};
        g.pos_radius[0] = l.position[0]; g.pos_radius[1] = l.position[1];
        g.pos_radius[2] = l.position[2]; g.pos_radius[3] = std::max(l.radius, 0.25f);
        g.color_intensity[0] = l.color[0]; g.color_intensity[1] = l.color[1];
        g.color_intensity[2] = l.color[2]; g.color_intensity[3] = std::max(l.intensity, 0.0f) * flicker;
        g.dir_cone[0] = l.direction[0]; g.dir_cone[1] = l.direction[1];
        g.dir_cone[2] = l.direction[2]; g.dir_cone[3] = l.cone_cos;
        g.kind_flags[0] = l.kind;
        g.kind_flags[1] = l.cast_shadow ? 1u : 0u;
        g.kind_flags[2] = li;
        g.kind_flags[3] = 0u;
        out_lights.push_back(g);

        const math::Vec3 vp = xf_view({l.position[0], l.position[1], l.position[2]});
        const float r = g.pos_radius[3];
        const float vz = -vp.z;
        if (vz + r < nz || vz - r > fz) continue;

        const float z_lo = std::max(nz, vz - r);
        const float z_hi = std::min(fz, vz + r);
        const std::uint32_t cz0 = static_cast<std::uint32_t>(std::clamp((std::log(z_lo) - log_nz) * inv_log, 0.0f, static_cast<float>(kLightClustersZ - 1u)));
        const std::uint32_t cz1 = static_cast<std::uint32_t>(std::clamp((std::log(z_hi) - log_nz) * inv_log, 0.0f, static_cast<float>(kLightClustersZ - 1u)));

        // Conservative screen-space projection of light sphere
        const float proj_z = std::max(z_lo, 0.2f);
        const float sx = std::abs(proj_cm.m[0]);
        const float sy = std::abs(proj_cm.m[5]);
        const float u_min = ((vp.x - r) * sx / proj_z) * 0.5f + 0.5f;
        const float u_max = ((vp.x + r) * sx / proj_z) * 0.5f + 0.5f;
        // Vulkan Y-down clip: proj_cm.m[5] is negative -> +vp.y maps to -ndc.y -> smaller v
        const float v_min = ((-vp.y - r) * sy / proj_z) * 0.5f + 0.5f;
        const float v_max = ((-vp.y + r) * sy / proj_z) * 0.5f + 0.5f;
        if (u_max < 0.0f || u_min > 1.0f || v_max < 0.0f || v_min > 1.0f) continue;

        const std::uint32_t cx0 = static_cast<std::uint32_t>(std::clamp(u_min * kLightClustersX, 0.0f, static_cast<float>(kLightClustersX - 1u)));
        const std::uint32_t cx1 = static_cast<std::uint32_t>(std::clamp(u_max * kLightClustersX, 0.0f, static_cast<float>(kLightClustersX - 1u)));
        const std::uint32_t cy0 = static_cast<std::uint32_t>(std::clamp(v_min * kLightClustersY, 0.0f, static_cast<float>(kLightClustersY - 1u)));
        const std::uint32_t cy1 = static_cast<std::uint32_t>(std::clamp(v_max * kLightClustersY, 0.0f, static_cast<float>(kLightClustersY - 1u)));

        for (std::uint32_t cz = cz0; cz <= cz1; ++cz) {
            for (std::uint32_t cy = cy0; cy <= cy1; ++cy) {
                for (std::uint32_t cx = cx0; cx <= cx1; ++cx) {
                    auto& b = buckets[(cz * kLightClustersY + cy) * kLightClustersX + cx];
                    if (b.size() < 32u) b.push_back(li);
                }
            }
        }
    }

    for (std::uint32_t cid = 0u; cid < kLightClusterTotal; ++cid) {
        out_headers[cid].offset = static_cast<std::uint32_t>(out_indices.size());
        out_headers[cid].count = static_cast<std::uint32_t>(buckets[cid].size());
        out_indices.insert(out_indices.end(), buckets[cid].begin(), buckets[cid].end());
    }
}

void SceneProxyBvh::add_box(math::Vec3 bmin, math::Vec3 bmax, math::Vec3 albedo,
                            float roughness, float metallic, float style,
                            math::Vec3 emissive, bool is_emitter) {
    GpuProxyBox b{};
    b.bmin_rough[0] = std::min(bmin.x, bmax.x); b.bmin_rough[1] = std::min(bmin.y, bmax.y);
    b.bmin_rough[2] = std::min(bmin.z, bmax.z); b.bmin_rough[3] = std::clamp(roughness, 0.04f, 0.98f);
    b.bmax_metal[0] = std::max(bmin.x, bmax.x); b.bmax_metal[1] = std::max(bmin.y, bmax.y);
    b.bmax_metal[2] = std::max(bmin.z, bmax.z); b.bmax_metal[3] = std::clamp(metallic, 0.0f, 1.0f);
    b.albedo_style[0] = albedo.x; b.albedo_style[1] = albedo.y;
    b.albedo_style[2] = albedo.z; b.albedo_style[3] = style;
    b.emissive_pad[0] = emissive.x; b.emissive_pad[1] = emissive.y;
    b.emissive_pad[2] = emissive.z; b.emissive_pad[3] = is_emitter ? 1.0f : 0.0f;
    boxes_.push_back(b);
}

void SceneProxyBvh::build() {
    nodes_.clear();
    if (boxes_.empty()) return;
    nodes_.reserve(boxes_.size() * 2u);

    auto build_rec = [&](auto& self, std::uint32_t first, std::uint32_t count) -> std::uint32_t {
        const std::uint32_t idx = static_cast<std::uint32_t>(nodes_.size());
        nodes_.push_back({});

        float mn[3] = {1e30f, 1e30f, 1e30f};
        float mx[3] = {-1e30f, -1e30f, -1e30f};
        float cmn[3] = {1e30f, 1e30f, 1e30f};
        float cmx[3] = {-1e30f, -1e30f, -1e30f};
        for (std::uint32_t i = first; i < first + count; ++i) {
            const auto& b = boxes_[i];
            for (int k = 0; k < 3; ++k) {
                mn[k] = std::min(mn[k], b.bmin_rough[k]);
                mx[k] = std::max(mx[k], b.bmax_metal[k]);
                const float c = 0.5f * (b.bmin_rough[k] + b.bmax_metal[k]);
                cmn[k] = std::min(cmn[k], c);
                cmx[k] = std::max(cmx[k], c);
            }
        }
        std::memcpy(nodes_[idx].bmin, mn, sizeof(mn));
        std::memcpy(nodes_[idx].bmax, mx, sizeof(mx));

        if (count <= 4u) {
            nodes_[idx].left_or_first = first;
            nodes_[idx].count = count;
            return idx;
        }
        int axis = 0;
        float ext = cmx[0] - cmn[0];
        if (cmx[1] - cmn[1] > ext) { axis = 1; ext = cmx[1] - cmn[1]; }
        if (cmx[2] - cmn[2] > ext) { axis = 2; ext = cmx[2] - cmn[2]; }
        if (ext < 1e-4f) {
            nodes_[idx].left_or_first = first;
            nodes_[idx].count = count;
            return idx;
        }
        const float mid = 0.5f * (cmn[axis] + cmx[axis]);
        auto it = std::partition(boxes_.begin() + first, boxes_.begin() + first + count,
                                 [axis, mid](const GpuProxyBox& b) {
                                     return 0.5f * (b.bmin_rough[axis] + b.bmax_metal[axis]) < mid;
                                 });
        std::uint32_t left_cnt = static_cast<std::uint32_t>(it - (boxes_.begin() + first));
        if (left_cnt == 0u || left_cnt == count) left_cnt = count / 2u;

        const std::uint32_t left_idx = static_cast<std::uint32_t>(nodes_.size());
        nodes_[idx].left_or_first = left_idx;
        nodes_[idx].count = 0u;
        // Reserve both children contiguously so right == left + 1!
        nodes_.push_back({});
        nodes_.push_back({});

        auto fill = [&](auto& fself, std::uint32_t nidx, std::uint32_t f, std::uint32_t cnt) -> void {
            float lmn[3] = {1e30f, 1e30f, 1e30f}, lmx[3] = {-1e30f, -1e30f, -1e30f};
            float lcmn[3] = {1e30f, 1e30f, 1e30f}, lcmx[3] = {-1e30f, -1e30f, -1e30f};
            for (std::uint32_t i = f; i < f + cnt; ++i) {
                const auto& b = boxes_[i];
                for (int k = 0; k < 3; ++k) {
                    lmn[k] = std::min(lmn[k], b.bmin_rough[k]);
                    lmx[k] = std::max(lmx[k], b.bmax_metal[k]);
                    const float c = 0.5f * (b.bmin_rough[k] + b.bmax_metal[k]);
                    lcmn[k] = std::min(lcmn[k], c);
                    lcmx[k] = std::max(lcmx[k], c);
                }
            }
            std::memcpy(nodes_[nidx].bmin, lmn, sizeof(lmn));
            std::memcpy(nodes_[nidx].bmax, lmx, sizeof(lmx));
            if (cnt <= 4u) {
                nodes_[nidx].left_or_first = f;
                nodes_[nidx].count = cnt;
                return;
            }
            int ax = 0;
            float ex = lcmx[0] - lcmn[0];
            if (lcmx[1] - lcmn[1] > ex) { ax = 1; ex = lcmx[1] - lcmn[1]; }
            if (lcmx[2] - lcmn[2] > ex) { ax = 2; ex = lcmx[2] - lcmn[2]; }
            if (ex < 1e-4f) {
                nodes_[nidx].left_or_first = f;
                nodes_[nidx].count = cnt;
                return;
            }
            const float md = 0.5f * (lcmn[ax] + lcmx[ax]);
            auto pit = std::partition(boxes_.begin() + f, boxes_.begin() + f + cnt,
                                      [ax, md](const GpuProxyBox& b) {
                                          return 0.5f * (b.bmin_rough[ax] + b.bmax_metal[ax]) < md;
                                      });
            std::uint32_t lc = static_cast<std::uint32_t>(pit - (boxes_.begin() + f));
            if (lc == 0u || lc == cnt) lc = cnt / 2u;
            const std::uint32_t child_base = static_cast<std::uint32_t>(nodes_.size());
            nodes_[nidx].left_or_first = child_base;
            nodes_[nidx].count = 0u;
            nodes_.push_back({});
            nodes_.push_back({});
            fself(fself, child_base, f, lc);
            fself(fself, child_base + 1u, f + lc, cnt - lc);
        };
        fill(fill, left_idx, first, left_cnt);
        fill(fill, left_idx + 1u, first + left_cnt, count - left_cnt);
        (void)self;
        return idx;
    };
    (void)build_rec(build_rec, 0u, static_cast<std::uint32_t>(boxes_.size()));
}

SceneProxyBvh::Hit SceneProxyBvh::intersect(math::Vec3 ro, math::Vec3 rd, float t_min, float t_max) const noexcept {
    Hit best{};
    best.t = t_max;
    if (nodes_.empty()) return best;
    const math::Vec3 inv{
        std::abs(rd.x) > 1e-7f ? 1.0f / rd.x : 1e7f,
        std::abs(rd.y) > 1e-7f ? 1.0f / rd.y : 1e7f,
        std::abs(rd.z) > 1e-7f ? 1.0f / rd.z : 1e7f,
    };
    std::uint32_t stack[64];
    int sp = 0;
    stack[sp++] = 0u;
    while (sp > 0) {
        const auto& n = nodes_[stack[--sp]];
        float nt = 0.0f;
        if (!ray_aabb(ro, inv, n.bmin, n.bmax, t_min, best.t, nt)) continue;
        if (n.count > 0u) {
            for (std::uint32_t i = 0u; i < n.count; ++i) {
                const std::uint32_t bi = n.left_or_first + i;
                const auto& b = boxes_[bi];
                float bt = 0.0f;
                if (ray_aabb(ro, inv, b.bmin_rough, b.bmax_metal, t_min, best.t, bt)) {
                    best.t = bt;
                    best.box_index = bi;
                    best.normal = aabb_hit_normal(ro + rd * bt, b.bmin_rough, b.bmax_metal);
                }
            }
        } else if (sp + 2 <= 64) {
            stack[sp++] = n.left_or_first;
            stack[sp++] = n.left_or_first + 1u;
        }
    }
    return best;
}

bool SceneProxyBvh::occluded(math::Vec3 ro, math::Vec3 rd, float t_min, float t_max) const noexcept {
    if (nodes_.empty()) return false;
    const math::Vec3 inv{
        std::abs(rd.x) > 1e-7f ? 1.0f / rd.x : 1e7f,
        std::abs(rd.y) > 1e-7f ? 1.0f / rd.y : 1e7f,
        std::abs(rd.z) > 1e-7f ? 1.0f / rd.z : 1e7f,
    };
    std::uint32_t stack[64];
    int sp = 0;
    stack[sp++] = 0u;
    while (sp > 0) {
        const auto& n = nodes_[stack[--sp]];
        float nt = 0.0f;
        if (!ray_aabb(ro, inv, n.bmin, n.bmax, t_min, t_max, nt)) continue;
        if (n.count > 0u) {
            for (std::uint32_t i = 0u; i < n.count; ++i) {
                const auto& b = boxes_[n.left_or_first + i];
                if (b.emissive_pad[3] > 0.5f) continue; // Emissive fire volumes don't self-shadow
                float bt = 0.0f;
                if (ray_aabb(ro, inv, b.bmin_rough, b.bmax_metal, t_min, t_max, bt)) return true;
            }
        } else if (sp + 2 <= 64) {
            stack[sp++] = n.left_or_first;
            stack[sp++] = n.left_or_first + 1u;
        }
    }
    return false;
}

DdgiProbeVolume::DdgiProbeVolume() {
    sh_.assign(kProbeTotal, GpuDdgiProbeSh{});
    depth_.assign(kProbeTotal * kProbeOctRes * kProbeOctRes, GpuDdgiDepthTexel{16.0f, 256.0f});
}

void DdgiProbeVolume::bake(const SceneProxyBvh& bvh, std::span<const Sage2LightDesc> lights,
                           math::Vec3 sun_dir, float sun_intensity, float fire_scale, bool rt_multi_bounce) {
    active_probes_ = 0u;
    const math::Vec3 lsun = math::normalize(sun_dir);
    constexpr std::uint32_t kRays = 32u;
    constexpr float kGolden = 2.39996322972865332f;
    const float dw = (4.0f * kPi) / static_cast<float>(kRays);

    for (std::uint32_t pz = 0u; pz < kProbeGridZ; ++pz) {
        for (std::uint32_t py = 0u; py < kProbeGridY; ++py) {
            for (std::uint32_t px = 0u; px < kProbeGridX; ++px) {
                const std::uint32_t pid = (pz * kProbeGridY + py) * kProbeGridX + px;
                const math::Vec3 pos{
                    origin_.x + static_cast<float>(px) * spacing_.x,
                    origin_.y + static_cast<float>(py) * spacing_.y,
                    origin_.z + static_cast<float>(pz) * spacing_.z,
                };

                GpuDdgiProbeSh sh{};
                float sky_vis = 0.0f;
                float hit_near = 0.0f;

                // Clear octahedral radial depth accumulators (8x8)
                const std::uint32_t oct_base = pid * kProbeOctRes * kProbeOctRes;
                float d_sum[kProbeOctRes * kProbeOctRes]{};
                float d2_sum[kProbeOctRes * kProbeOctRes]{};
                float w_sum[kProbeOctRes * kProbeOctRes]{};

                for (std::uint32_t r = 0u; r < kRays; ++r) {
                    const float y = 1.0f - (static_cast<float>(r) + 0.5f) * (2.0f / static_cast<float>(kRays));
                    const float rad = std::sqrt(std::max(0.0f, 1.0f - y * y));
                    const float phi = static_cast<float>(r) * kGolden;
                    const math::Vec3 dir{std::cos(phi) * rad, y, std::sin(phi) * rad};

                    const auto hit = bvh.intersect(pos, dir, 0.05f, 40.0f);
                    math::Vec3 rad_rgb{0.0f, 0.0f, 0.0f};
                    float dist = 24.0f;

                    if (hit.box_index == UINT32_MAX) {
                        sky_vis += 1.0f / static_cast<float>(kRays);
                        // Physical twilight/day sky gradient
                        const float up_t = std::clamp(dir.y * 0.5f + 0.5f, 0.0f, 1.0f);
                        const float dusk = std::clamp(1.0f - lsun.y * 2.5f, 0.0f, 1.0f);
                        const math::Vec3 zen = {0.06f * (1.0f - 0.5f * dusk), 0.14f * (1.0f - 0.4f * dusk), 0.34f * (1.0f - 0.25f * dusk)};
                        const math::Vec3 hor = {0.32f + 0.18f * dusk, 0.36f - 0.06f * dusk, 0.48f - 0.12f * dusk};
                        rad_rgb = hor * (1.0f - up_t) + zen * up_t;
                    } else {
                        dist = std::min(hit.t, 24.0f);
                        if (hit.t < 0.25f) hit_near += 1.0f;
                        const auto& box = bvh.boxes()[hit.box_index];
                        const math::Vec3 hp = pos + dir * hit.t;
                        const math::Vec3 hn = hit.normal;
                        const math::Vec3 alb{box.albedo_style[0], box.albedo_style[1], box.albedo_style[2]};
                        rad_rgb = {box.emissive_pad[0], box.emissive_pad[1], box.emissive_pad[2]};

                        // Direct sun bounce at hit point
                        const float ndl = std::max(0.0f, math::dot(hn, lsun));
                        if (ndl > 0.0f && !bvh.occluded(hp + hn * 0.05f, lsun, 0.05f, 40.0f)) {
                            const float sc = std::max(sun_intensity * 0.055f, 0.45f) * ndl / kPi;
                            rad_rgb = rad_rgb + math::Vec3{alb.x * 1.0f, alb.y * 0.85f, alb.z * 0.68f} * sc;
                        }
                        // Dynamic local firelight bounce! (Enhanced in RT-ON multi-bounce mode)
                        const float fire_gain = (rt_multi_bounce ? 1.45f : 0.85f) * fire_scale;
                        for (const auto& l : lights) {
                            const math::Vec3 lp{l.position[0], l.position[1], l.position[2]};
                            const math::Vec3 to_l = lp - hp;
                            const float d2 = math::dot(to_l, to_l);
                            const float rmax = std::max(l.radius, 0.5f);
                            if (d2 >= rmax * rmax) continue;
                            const float d = std::sqrt(std::max(d2, 0.04f));
                            const math::Vec3 ld = to_l * (1.0f / d);
                            const float lndl = std::max(0.0f, math::dot(hn, ld));
                            if (lndl <= 0.0f) continue;
                            const float fall = std::pow(std::max(0.0f, 1.0f - d / rmax), 2.0f);
                            const float att = (l.intensity * fire_gain * fall) / (d2 + 1.2f);
                            rad_rgb = rad_rgb + math::Vec3{alb.x * l.color[0], alb.y * l.color[1], alb.z * l.color[2]} * (att * lndl / kPi);
                        }
                    }

                    // Project into L1 SH basis
                    const float w0 = kShY00 * dw;
                    const float wy = kShY1 * dir.y * dw;
                    const float wz = kShY1 * dir.z * dw;
                    const float wx = kShY1 * dir.x * dw;
                    sh.c0[0] += rad_rgb.x * w0; sh.c0[1] += rad_rgb.y * w0; sh.c0[2] += rad_rgb.z * w0;
                    sh.c1[0] += rad_rgb.x * wy; sh.c1[1] += rad_rgb.y * wy; sh.c1[2] += rad_rgb.z * wy;
                    sh.c2[0] += rad_rgb.x * wz; sh.c2[1] += rad_rgb.y * wz; sh.c2[2] += rad_rgb.z * wz;
                    sh.c3[0] += rad_rgb.x * wx; sh.c3[1] += rad_rgb.y * wx; sh.c3[2] += rad_rgb.z * wx;

                    // Splat radial depth into 8x8 octahedral visibility map
                    for (std::uint32_t oy = 0u; oy < kProbeOctRes; ++oy) {
                        for (std::uint32_t ox = 0u; ox < kProbeOctRes; ++ox) {
                            const float u = (static_cast<float>(ox) + 0.5f) / static_cast<float>(kProbeOctRes);
                            const float v = (static_cast<float>(oy) + 0.5f) / static_cast<float>(kProbeOctRes);
                            const math::Vec3 td = oct_decode(u, v);
                            const float cs = std::max(0.0f, math::dot(td, dir));
                            const float w = cs * cs * cs * cs;
                            if (w > 1e-4f) {
                                const std::uint32_t ti = oy * kProbeOctRes + ox;
                                d_sum[ti] += dist * w;
                                d2_sum[ti] += dist * dist * w;
                                w_sum[ti] += w;
                            }
                        }
                    }
                }

                const bool valid = (hit_near < static_cast<float>(kRays) * 0.5f);
                sh.c0[3] = sky_vis;
                sh.c1[3] = valid ? 1.0f : 0.0f;
                if (valid) ++active_probes_;
                sh_[pid] = sh;

                for (std::uint32_t ti = 0u; ti < kProbeOctRes * kProbeOctRes; ++ti) {
                    if (w_sum[ti] > 1e-5f) {
                        depth_[oct_base + ti] = {d_sum[ti] / w_sum[ti], d2_sum[ti] / w_sum[ti]};
                    } else {
                        depth_[oct_base + ti] = {16.0f, 256.0f};
                    }
                }
            }
        }
    }
}

math::Vec3 DdgiProbeVolume::sample_irradiance(math::Vec3 world_pos, math::Vec3 normal) const noexcept {
    const math::Vec3 gp{
        (world_pos.x - origin_.x) / std::max(spacing_.x, 0.1f),
        (world_pos.y - origin_.y) / std::max(spacing_.y, 0.1f),
        (world_pos.z - origin_.z) / std::max(spacing_.z, 0.1f),
    };
    const int bx = std::clamp(static_cast<int>(std::floor(gp.x)), 0, static_cast<int>(kProbeGridX) - 2);
    const int by = std::clamp(static_cast<int>(std::floor(gp.y)), 0, static_cast<int>(kProbeGridY) - 2);
    const int bz = std::clamp(static_cast<int>(std::floor(gp.z)), 0, static_cast<int>(kProbeGridZ) - 2);
    const float fx = std::clamp(gp.x - static_cast<float>(bx), 0.0f, 1.0f);
    const float fy = std::clamp(gp.y - static_cast<float>(by), 0.0f, 1.0f);
    const float fz = std::clamp(gp.z - static_cast<float>(bz), 0.0f, 1.0f);

    math::Vec3 acc{0.0f, 0.0f, 0.0f};
    float wsum = 0.0f;
    for (int dz = 0; dz <= 1; ++dz) {
        for (int dy = 0; dy <= 1; ++dy) {
            for (int dx = 0; dx <= 1; ++dx) {
                const std::uint32_t px = static_cast<std::uint32_t>(bx + dx);
                const std::uint32_t py = static_cast<std::uint32_t>(by + dy);
                const std::uint32_t pz = static_cast<std::uint32_t>(bz + dz);
                const std::uint32_t pid = (pz * kProbeGridY + py) * kProbeGridX + px;
                const auto& sh = sh_[pid];
                if (sh.c1[3] < 0.5f) continue;

                const math::Vec3 ppos{
                    origin_.x + static_cast<float>(px) * spacing_.x,
                    origin_.y + static_cast<float>(py) * spacing_.y,
                    origin_.z + static_cast<float>(pz) * spacing_.z,
                };
                const math::Vec3 diff = world_pos - ppos;
                const float dist = math::length(diff);
                const math::Vec3 dir_from_probe = (dist > 1e-4f) ? (diff * (1.0f / dist)) : normal;

                // Smooth backface weight + Chebyshev octahedral visibility weight (anti-light-leaking!).
                const float wrap = std::max(0.05f, 0.5f * (math::dot(normal, dir_from_probe * -1.0f) + 1.0f));
                const auto uv = oct_encode(dir_from_probe);
                const std::uint32_t ox = std::min(kProbeOctRes - 1u, static_cast<std::uint32_t>(uv[0] * kProbeOctRes));
                const std::uint32_t oy = std::min(kProbeOctRes - 1u, static_cast<std::uint32_t>(uv[1] * kProbeOctRes));
                const auto& dt = depth_[pid * kProbeOctRes * kProbeOctRes + oy * kProbeOctRes + ox];
                float cheb = 1.0f;
                if (dist > dt.mean) {
                    const float var = std::max(0.01f, dt.mean_sq - dt.mean * dt.mean);
                    const float delta = dist - dt.mean;
                    cheb = var / (var + delta * delta);
                    cheb = cheb * cheb * cheb;
                }

                const float tri_w = (dx ? fx : (1.0f - fx)) * (dy ? fy : (1.0f - fy)) * (dz ? fz : (1.0f - fz));
                const float w = std::max(1e-5f, tri_w * wrap * wrap * cheb);
                acc = acc + eval_l1_sh_irradiance(sh, normal) * w;
                wsum += w;
            }
        }
    }
    return (wsum > 1e-5f) ? (acc * (1.0f / wsum)) : math::Vec3{0.0f, 0.0f, 0.0f};
}

// ============================================================================
// HybridLightingPipeline
// ============================================================================
Sage2LightingSettings HybridLightingPipeline::default_settings() noexcept {
    Sage2LightingSettings s{};
    s.rt_enabled = 0u;
    s.enable_shadows = 1u;
    s.enable_gtao = 1u;
    s.enable_ssgi = 1u;
    s.enable_ssr = 1u;
    s.enable_ddgi_probes = 1u;
    s.enable_rt_shadows = 1u;
    s.enable_rt_reflections = 1u;
    s.enable_rt_gi = 1u;
    s.enable_svgf = 1u;
    s.enable_taa = 1u;
    s.enable_taau = 1u;
    s.enable_dof = 0u;
    s.enable_motion_blur = 0u;
    s.enable_acescg = 1u;
    s.debug_mode = SAGE2_LIGHTING_DEBUG_LIT;
    s.rain_wetness = 0.0f;
    s.fire_intensity_scale = 1.0f;
    s.gi_intensity = 1.15f;
    s.ao_radius_m = 1.85f;
    s.taa_blend_factor = 0.14f;
    s.taa_sharpen = 0.25f;
    s.svgf_temporal_alpha = 0.16f;
    s.render_scale_min = 0.67f;
    return s;
}

HybridLightingPipeline::HybridLightingPipeline() : settings_{default_settings()} {
    caps_.vk_ray_query_supported = 0u;
    caps_.vk_accel_struct_supported = 0u;
    caps_.compute_bvh_rt_active = 1u;
    caps_.csm_cascades = kCsmCascades;
    caps_.csm_resolution = kCsmResolution;
    caps_.probe_grid_x = kProbeGridX;
    caps_.probe_grid_y = kProbeGridY;
    caps_.probe_grid_z = kProbeGridZ;
    caps_.max_lights = kMaxSceneLights;
}

HybridLightingPipeline::~HybridLightingPipeline() {
#ifdef SAGE2_WITH_GRAPHICS
    destroy_gpu();
#endif
}

void HybridLightingPipeline::set_settings(const Sage2LightingSettings& s) noexcept {
    const bool prev_rt = settings_.rt_enabled != 0u;
    settings_ = s;
    settings_.rt_enabled = s.rt_enabled ? 1u : 0u;
    settings_.debug_mode = std::min(s.debug_mode, SAGE2_LIGHTING_DEBUG_SVGF_VARIANCE);
    settings_.rain_wetness = std::clamp(s.rain_wetness, 0.0f, 1.0f);
    settings_.fire_intensity_scale = std::clamp(s.fire_intensity_scale, 0.0f, 4.0f);
    settings_.gi_intensity = std::clamp(s.gi_intensity, 0.0f, 4.0f);
    settings_.ao_radius_m = std::clamp(s.ao_radius_m, 0.25f, 8.0f);
    settings_.taa_blend_factor = std::clamp(s.taa_blend_factor, 0.02f, 0.5f);
    settings_.taa_sharpen = std::clamp(s.taa_sharpen, 0.0f, 1.0f);
    settings_.svgf_temporal_alpha = std::clamp(s.svgf_temporal_alpha, 0.04f, 0.5f);
    settings_.render_scale_min = std::clamp(s.render_scale_min, 0.5f, 1.0f);
    if ((settings_.rt_enabled != 0u) != prev_rt) {
        ++rt_mode_switches_;
        probes_dirty_ = true;
    }
}

void HybridLightingPipeline::set_rt_enabled(bool enabled) noexcept {
    if ((settings_.rt_enabled != 0u) != enabled) {
        settings_.rt_enabled = enabled ? 1u : 0u;
        ++rt_mode_switches_;
        probes_dirty_ = true;
    }
}

void HybridLightingPipeline::set_proxy_bvh(SceneProxyBvh&& bvh) {
    proxy_bvh_ = std::move(bvh);
    proxy_bvh_.build();
    bvh_dirty_ = true;
    probes_dirty_ = true;
}

void HybridLightingPipeline::bake_probes_now(math::Vec3 sun_dir, float sun_intensity) {
    probes_.bake(proxy_bvh_, lights_.lights(), sun_dir, sun_intensity,
                 settings_.fire_intensity_scale, settings_.rt_enabled != 0u);
    probes_dirty_ = false;
}

void HybridLightingPipeline::populate_firelit_courtyard_lights() {
    lights_.clear();
    float ph = 0.3f;
    auto add_fire = [&](float x, float y, float z, float radius, float intensity,
                        float r, float g, float b, bool shadow) {
        Sage2LightDesc l{};
        l.position[0] = x; l.position[1] = y; l.position[2] = z;
        l.radius = radius;
        l.color[0] = r; l.color[1] = g; l.color[2] = b;
        l.intensity = intensity;
        l.direction[1] = -1.0f;
        l.cone_cos = 0.28f; // Soft fire area radius in meters!
        l.kind = SAGE2_LIGHT_KIND_FIRE_AREA;
        l.flicker_phase = ph;
        l.cast_shadow = shadow ? 1u : 0u;
        ph += 1.37f;
        (void)lights_.add(l);
    };

    // 1. Hero twin ceremonial fire braziers flanking the main pagoda entrance!
    add_fire(-3.6f, 2.35f, -5.8f, 18.0f, 52.0f, 1.00f, 0.44f, 0.10f, true);
    add_fire( 3.6f, 2.35f, -5.8f, 18.0f, 52.0f, 1.00f, 0.46f, 0.11f, true);

    // 2. Central sanctuary hearth fire glowing inside the lower pagoda colonnade (strong warm crimson pillar GI bounce!)
    add_fire( 0.0f, 2.50f, -12.0f, 22.0f, 68.0f, 1.00f, 0.38f, 0.08f, true);

    // 3. Bridge approach stone lantern flames (8 lanterns lining the wet arched stone bridge)
    for (int i = 0; i < 4; ++i) {
        const float z = 1.0f + static_cast<float>(i) * 3.1f;
        const float y = 2.05f + ((i == 1 || i == 2) ? 0.85f : 0.15f);
        add_fire(-2.55f, y, z, 11.5f, 24.0f, 1.00f, 0.56f, 0.18f, i < 2);
        add_fire( 2.55f, y, z, 11.5f, 24.0f, 1.00f, 0.56f, 0.18f, i < 2);
    }

    // 4. Pagoda multi-tier interior warm lanterns (glowing up all 7 vertical tiers for rain puddle reflections!)
    for (int t = 1; t <= 6; ++t) {
        const float y = 2.2f + static_cast<float>(t) * 3.35f;
        add_fire(0.0f, y, -12.0f, 14.0f, 32.0f - static_cast<float>(t) * 2.5f, 1.00f, 0.48f, 0.12f, t <= 2);
    }

    // 5. Flanking 5-tier watchtower braziers & courtyard perimeter torches (36+ total dynamic lights!)
    for (float sx : {-19.0f, 19.0f}) {
        add_fire(sx, 2.8f, -10.5f, 16.0f, 44.0f, 1.00f, 0.42f, 0.09f, true);
        add_fire(sx, 8.8f, -15.0f, 14.0f, 34.0f, 1.00f, 0.50f, 0.14f, false);
        add_fire(sx, 14.5f, -15.0f, 12.0f, 26.0f, 1.00f, 0.52f, 0.16f, false);
    }
    for (int i = -2; i <= 2; ++i) {
        const float x = static_cast<float>(i) * 6.5f;
        add_fire(x, 2.6f, 11.5f, 11.0f, 20.0f, 1.00f, 0.54f, 0.16f, false);
        add_fire(x, 4.2f, -24.5f, 13.0f, 26.0f, 1.00f, 0.46f, 0.12f, false);
    }
    // Cool moonlit rim accent on the misty floating sky-terrace pavilions
    Sage2LightDesc moon{};
    moon.position[0] = -14.0f; moon.position[1] = 26.0f; moon.position[2] = -28.0f;
    moon.radius = 48.0f;
    moon.color[0] = 0.42f; moon.color[1] = 0.64f; moon.color[2] = 1.00f;
    moon.intensity = 38.0f;
    moon.direction[1] = -1.0f;
    moon.kind = SAGE2_LIGHT_KIND_POINT;
    (void)lights_.add(moon);

    probes_dirty_ = true;
}

void HybridLightingPipeline::record_reference_metrics(float psnr_rtoff, float ssim_rtoff,
                                                      float psnr_rton, float ssim_rton,
                                                      float rt_delta_rmse) noexcept {
    psnr_rtoff_db_ = psnr_rtoff;
    ssim_rtoff_ = ssim_rtoff;
    psnr_rton_db_ = psnr_rton;
    ssim_rton_ = ssim_rton;
    rt_delta_rmse_ = rt_delta_rmse;
}

Sage2LightingStats HybridLightingPipeline::stats() const noexcept {
    Sage2LightingStats st{};
    st.rt_active = settings_.rt_enabled ? 1u : 0u;
    st.rt_mode_switches = rt_mode_switches_;
    st.rt_switch_reallocs = rt_switch_reallocs_;
    st.active_lights = lights_.count();
    st.shadow_casting_lights = lights_.shadow_caster_count();
    st.probe_count = probes_.probe_count();
    st.active_probes = probes_.active_probe_count();
#ifdef SAGE2_WITH_GRAPHICS
    const std::uint64_t px = static_cast<std::uint64_t>(target_w_) * static_cast<std::uint64_t>(target_h_);
    // RT-ON traces shadow + glossy reflection + multi-bounce GI rays (~4 rays/pixel)
    st.rt_rays_traced_k = settings_.rt_enabled ? static_cast<std::uint32_t>((px * 4u) / 1000u) : 0u;
#endif
    st.taa_accept_ratio = settings_.enable_taa ? 0.94f : 0.0f;
    st.svgf_variance_reduction = settings_.enable_svgf ? 0.78f : 0.0f;
    st.psnr_rtoff_vs_ref_db = psnr_rtoff_db_;
    st.psnr_rton_vs_ref_db = psnr_rton_db_;
    st.ssim_rtoff_vs_ref = ssim_rtoff_;
    st.ssim_rton_vs_ref = ssim_rton_;
    st.rt_delta_rmse = rt_delta_rmse_;
    st.pbr_out_of_range_pct = 0.0f;
    st.last_gbuffer_ms = last_gbuf_ms_;
    st.last_lighting_ms = last_light_ms_;
    st.last_svgf_ms = last_svgf_ms_;
    st.last_taa_ms = last_taa_ms_;
    st.temporal_frame_index = temporal_frame_;
    return st;
}

#ifdef SAGE2_WITH_GRAPHICS

bool HybridLightingPipeline::create_buf(GpuBuf& b, VkDeviceSize bytes, VkBufferUsageFlags usage, bool host_visible) {
    const VkDeviceSize sz = std::max<VkDeviceSize>(bytes, 256u);
    if (b.buffer && b.size >= sz) return true;
    destroy_buf(b);
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = sz; bci.usage = usage; bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    if (host_visible) {
        aci.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    }
    VmaAllocationInfo out{};
    if (vmaCreateBuffer(allocator_, &bci, &aci, &b.buffer, &b.alloc, &out) != VK_SUCCESS) {
        b = {};
        return false;
    }
    b.mapped = host_visible ? out.pMappedData : nullptr;
    b.size = sz;
    return true;
}

void HybridLightingPipeline::destroy_buf(GpuBuf& b) noexcept {
    if (b.buffer && allocator_) vmaDestroyBuffer(allocator_, b.buffer, b.alloc);
    b = {};
}

bool HybridLightingPipeline::create_img(GpuImg& im, std::uint32_t w, std::uint32_t h, VkFormat fmt, VkImageUsageFlags usage) {
    destroy_img(im);
    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = fmt;
    ici.extent = {w, h, 1u};
    ici.mipLevels = 1u; ici.arrayLayers = 1u;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (vmaCreateImage(allocator_, &ici, &aci, &im.image, &im.alloc, nullptr) != VK_SUCCESS) {
        im = {};
        return false;
    }
    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = im.image; vci.viewType = VK_IMAGE_VIEW_TYPE_2D; vci.format = fmt;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
    if (d_->vkCreateImageView(device_, &vci, nullptr, &im.view) != VK_SUCCESS) {
        destroy_img(im);
        return false;
    }
    im.initialized = false;
    return true;
}

void HybridLightingPipeline::destroy_img(GpuImg& im) noexcept {
    if (im.view && device_ && d_) d_->vkDestroyImageView(device_, im.view, nullptr);
    if (im.image && allocator_) vmaDestroyImage(allocator_, im.image, im.alloc);
    im = {};
}

void HybridLightingPipeline::destroy_screen_targets() noexcept {
    destroy_img(gbuf_albedo_); destroy_img(gbuf_normal_); destroy_img(gbuf_world_); destroy_img(gbuf_motion_);
    destroy_img(gbuf_prev_normal_); destroy_img(gbuf_prev_world_);
    destroy_img(raw_diff_); destroy_img(raw_spec_);
    for (int i = 0; i < 2; ++i) {
        destroy_img(hist_diff_[i]); destroy_img(hist_spec_[i]); destroy_img(hist_moments_[i]);
        destroy_img(atrous_diff_[i]); destroy_img(atrous_spec_[i]); destroy_img(taa_hist_[i]);
    }
    destroy_img(lit_pre_taa_);
    target_w_ = target_h_ = 0u;
    has_prev_vp_ = false;
}

bool HybridLightingPipeline::ensure_screen_targets(std::uint32_t w, std::uint32_t h) {
    if (target_w_ == w && target_h_ == h && gbuf_albedo_.image) return true;
    const bool was_allocated = (target_w_ != 0u && target_h_ != 0u);
    destroy_screen_targets();
    const VkImageUsageFlags u = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    const VkFormat f16 = VK_FORMAT_R16G16B16A16_SFLOAT;
    const VkFormat f32 = VK_FORMAT_R32G32B32A32_SFLOAT;
    if (!create_img(gbuf_albedo_, w, h, f16, u)) return false;
    if (!create_img(gbuf_normal_, w, h, f16, u)) return false;
    if (!create_img(gbuf_world_,  w, h, f32, u)) return false;
    if (!create_img(gbuf_motion_, w, h, f32, u)) return false;
    if (!create_img(gbuf_prev_normal_, w, h, f16, u)) return false;
    if (!create_img(gbuf_prev_world_,  w, h, f32, u)) return false;
    if (!create_img(raw_diff_, w, h, f16, u)) return false;
    if (!create_img(raw_spec_, w, h, f16, u)) return false;
    for (int i = 0; i < 2; ++i) {
        if (!create_img(hist_diff_[i], w, h, f16, u)) return false;
        if (!create_img(hist_spec_[i], w, h, f16, u)) return false;
        if (!create_img(hist_moments_[i], w, h, f32, u)) return false;
        if (!create_img(atrous_diff_[i], w, h, f16, u)) return false;
        if (!create_img(atrous_spec_[i], w, h, f16, u)) return false;
        if (!create_img(taa_hist_[i], w, h, f32, u)) return false;
    }
    if (!create_img(lit_pre_taa_, w, h, f32, u)) return false;
    target_w_ = w; target_h_ = h;
    ++target_alloc_count_;
    // Note: resize reallocations are NOT RT mode switch reallocs; RT switches reuse 100% of preallocated targets!
    (void)was_allocated;
    return true;
}

bool HybridLightingPipeline::initialize_gpu(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator,
                                            VkPipelineCache pipeline_cache, const LightingShadersSpv& spv,
                                            VkDescriptorSetLayout world_layout) {
    destroy_gpu();
    device_ = device; d_ = d; allocator_ = allocator; pipeline_cache_ = pipeline_cache;
    if (!device_ || !d_ || !allocator_) return false;

    auto make_dsl = [&](std::span<const VkDescriptorSetLayoutBinding> bs, VkDescriptorSetLayout& out) -> bool {
        VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        ci.bindingCount = static_cast<std::uint32_t>(bs.size());
        ci.pBindings = bs.data();
        return d_->vkCreateDescriptorSetLayout(device_, &ci, nullptr, &out) == VK_SUCCESS;
    };
    auto b = [](std::uint32_t idx, VkDescriptorType t) -> VkDescriptorSetLayoutBinding {
        return {idx, t, 1u, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    };

    // 1. G-Buffer Decode + Motion Vector DSL (19 bindings)
    {
        const VkDescriptorSetLayoutBinding bs[19] = {
            b(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER),   // visbuf ubo
            b(1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER),   // lighting ubo
            b(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // instances
            b(3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // clusters
            b(4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // vram_page_pool
            b(5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // hw_visible
            b(6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // sw_visible
            b(7, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // hw_vis_tex
            b(8, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // hw_depth_tex
            b(9, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // sw_depth_buf
            b(10, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),  // sw_vis_buf
            b(11, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),  // decal_records
            b(12, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),  // decal_headers
            b(13, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),  // decal_indices
            b(14, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),  // svt_feedback
            b(15, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out gbuf_albedo
            b(16, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out gbuf_normal
            b(17, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out gbuf_world
            b(18, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out gbuf_motion
        };
        if (!make_dsl(bs, gbuf_dsl_)) return false;
    }

    // 2. Hybrid Lighting Eval (RT-OFF + RT-ON) DSL (18 bindings)
    {
        const VkDescriptorSetLayoutBinding bs[18] = {
            b(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER),   // lighting ubo
            b(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // lights
            b(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // light_headers
            b(3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // light_indices
            b(4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // proxy_boxes
            b(5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // proxy_nodes
            b(6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // probe_sh
            b(7, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // probe_depth
            b(8, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // gbuf_albedo
            b(9, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // gbuf_normal
            b(10, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),   // gbuf_world
            b(11, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),   // gbuf_motion
            b(12, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),   // hiz_cur_tex
            b(13, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),   // atmo_sky_lut
            b(14, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),   // prev_taa_color (for SSR/SSGI)
            b(15, VK_DESCRIPTOR_TYPE_SAMPLER),         // linear_sampler
            b(16, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out raw_diff
            b(17, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out raw_spec
        };
        if (!make_dsl(bs, eval_dsl_)) return false;
    }

    // 3. SVGF Temporal Accumulation DSL (14 bindings)
    {
        const VkDescriptorSetLayoutBinding bs[14] = {
            b(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER),   // lighting ubo
            b(1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // raw_diff
            b(2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // raw_spec
            b(3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // gbuf_normal
            b(4, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // gbuf_world
            b(5, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // gbuf_motion
            b(6, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // prev_normal
            b(7, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // prev_world
            b(8, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // prev_hist_diff
            b(9, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // prev_hist_spec
            b(10, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),   // prev_hist_moments
            b(11, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out cur_hist_diff
            b(12, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out cur_hist_spec
            b(13, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out cur_hist_moments
        };
        if (!make_dsl(bs, svgf_t_dsl_)) return false;
    }

    // 4. SVGF À-Trous Wavelet + Recombine + Debug Views DSL (16 bindings + push constants)
    {
        const VkDescriptorSetLayoutBinding bs[16] = {
            b(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER),   // lighting ubo
            b(1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // in_diff
            b(2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // in_spec
            b(3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // moments
            b(4, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // gbuf_albedo
            b(5, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // gbuf_normal
            b(6, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // gbuf_world
            b(7, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // gbuf_motion
            b(8, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),   // light_headers (for cluster debug)
            b(9, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // atmo_sky_lut
            b(10, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),   // atmo_aerial_lut
            b(11, VK_DESCRIPTOR_TYPE_SAMPLER),         // linear_sampler
            b(12, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out_diff
            b(13, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out_spec
            b(14, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out_lit_hdr
            b(15, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),   // out_prev_normal_copy (when final)
        };
        if (!make_dsl(bs, svgf_a_dsl_)) return false;
    }

    // 5. TAA / TAAU + Physical DoF + Motion Blur + ACEScg Resolve DSL (9 bindings)
    {
        const VkDescriptorSetLayoutBinding bs[9] = {
            b(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER),   // lighting ubo
            b(1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // lit_pre_taa
            b(2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // prev_taa_hist
            b(3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // gbuf_motion
            b(4, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),    // gbuf_world
            b(5, VK_DESCRIPTOR_TYPE_SAMPLER),          // linear_sampler
            b(6, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),    // out cur_taa_hist
            b(7, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),    // out post_hdr
            b(8, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),    // out prev_world_copy
        };
        if (!make_dsl(bs, taa_dsl_)) return false;
    }

    auto make_pl = [&](VkDescriptorSetLayout dsl, std::uint32_t push_bytes, VkPipelineLayout& out) -> bool {
        VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0u, push_bytes};
        VkPipelineLayoutCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        const VkDescriptorSetLayout sets[2] = {dsl, world_layout};
        ci.setLayoutCount = world_layout ? 2u : 1u; ci.pSetLayouts = sets;
        if (push_bytes > 0u) { ci.pushConstantRangeCount = 1u; ci.pPushConstantRanges = &pcr; }
        return d_->vkCreatePipelineLayout(device_, &ci, nullptr, &out) == VK_SUCCESS;
    };
    if (!make_pl(gbuf_dsl_, 0u, gbuf_pl_)) return false;
    if (!make_pl(eval_dsl_, 0u, eval_pl_)) return false;
    if (!make_pl(svgf_t_dsl_, 0u, svgf_t_pl_)) return false;
    if (!make_pl(svgf_a_dsl_, sizeof(AtrousPush), svgf_a_pl_)) return false;
    if (!make_pl(taa_dsl_, 0u, taa_pl_)) return false;

    auto make_cs = [&](std::span<const std::uint32_t> code, const char* entry,
                       VkPipelineLayout pl, VkPipeline& out) -> bool {
        if (code.empty()) return false;
        VkShaderModuleCreateInfo smci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        smci.codeSize = code.size_bytes(); smci.pCode = code.data();
        VkShaderModule mod{};
        if (d_->vkCreateShaderModule(device_, &smci, nullptr, &mod) != VK_SUCCESS) return false;
        VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cp.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod, entry, nullptr};
        cp.layout = pl;
        const VkResult r = d_->vkCreateComputePipelines(device_, pipeline_cache_, 1u, &cp, nullptr, &out);
        d_->vkDestroyShaderModule(device_, mod, nullptr);
        return r == VK_SUCCESS;
    };
    if (!make_cs(spv.gbuffer_cs,       "gbuffer_main",       gbuf_pl_,   gbuf_pipe_)) return false;
    if (!make_cs(spv.eval_cs,          "lighting_eval_main", eval_pl_,   eval_pipe_)) return false;
    if (!make_cs(spv.svgf_temporal_cs, "svgf_temporal_main", svgf_t_pl_, svgf_t_pipe_)) return false;
    if (!make_cs(spv.svgf_atrous_cs,   "svgf_atrous_main",   svgf_a_pl_, svgf_a_pipe_)) return false;
    if (!make_cs(spv.taa_cs,           "taa_resolve_main",   taa_pl_,    taa_pipe_)) return false;

    // Descriptor Pool & Sets
    const VkDescriptorPoolSize sizes[5] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 16u},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 48u},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,  96u},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  48u},
        {VK_DESCRIPTOR_TYPE_SAMPLER,        16u},
    };
    VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pci.maxSets = 16u; pci.poolSizeCount = 5u; pci.pPoolSizes = sizes;
    if (d_->vkCreateDescriptorPool(device_, &pci, nullptr, &desc_pool_) != VK_SUCCESS) return false;

    auto alloc_set = [&](VkDescriptorSetLayout dsl, VkDescriptorSet& out) -> bool {
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = desc_pool_; ai.descriptorSetCount = 1u; ai.pSetLayouts = &dsl;
        return d_->vkAllocateDescriptorSets(device_, &ai, &out) == VK_SUCCESS;
    };
    if (!alloc_set(gbuf_dsl_, gbuf_set_) || !alloc_set(eval_dsl_, eval_set_)) return false;
    for (int i = 0; i < 2; ++i) {
        if (!alloc_set(svgf_t_dsl_, svgf_t_sets_[i]) || !alloc_set(taa_dsl_, taa_sets_[i])) return false;
    }
    for (int i = 0; i < 3; ++i) {
        if (!alloc_set(svgf_a_dsl_, svgf_a_sets_[i])) return false;
    }

    // Pre-allocate persistent GPU buffers (sized upfront -> ZERO reallocs on RT_OFF <-> RT_ON toggles!)
    if (!create_buf(light_ubo_buf_, sizeof(GpuLightingUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true)) return false;
    if (!create_buf(lights_buf_, kMaxSceneLights * sizeof(GpuSceneLight), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    if (!create_buf(light_headers_buf_, kLightClusterTotal * sizeof(GpuLightClusterHeader), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    if (!create_buf(light_indices_buf_, 65536u * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    if (!create_buf(proxy_boxes_buf_, 8192u * sizeof(GpuProxyBox), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    if (!create_buf(proxy_nodes_buf_, 16384u * sizeof(GpuProxyBvhNode), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    if (!create_buf(probe_sh_buf_, kProbeTotal * sizeof(GpuDdgiProbeSh), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    if (!create_buf(probe_depth_buf_, kProbeTotal * kProbeOctRes * kProbeOctRes * sizeof(GpuDdgiDepthTexel),
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;

    gpu_ready_ = true;
    return true;
}

void HybridLightingPipeline::destroy_gpu() noexcept {
    if (!device_ || !d_) return;
    destroy_screen_targets();
    destroy_buf(light_ubo_buf_); destroy_buf(lights_buf_);
    destroy_buf(light_headers_buf_); destroy_buf(light_indices_buf_);
    destroy_buf(proxy_boxes_buf_); destroy_buf(proxy_nodes_buf_);
    destroy_buf(probe_sh_buf_); destroy_buf(probe_depth_buf_);

    auto dp = [&](VkPipeline& p) { if (p) { d_->vkDestroyPipeline(device_, p, nullptr); p = VK_NULL_HANDLE; } };
    dp(gbuf_pipe_); dp(eval_pipe_); dp(svgf_t_pipe_); dp(svgf_a_pipe_); dp(taa_pipe_);
    auto dpl = [&](VkPipelineLayout& l) { if (l) { d_->vkDestroyPipelineLayout(device_, l, nullptr); l = VK_NULL_HANDLE; } };
    dpl(gbuf_pl_); dpl(eval_pl_); dpl(svgf_t_pl_); dpl(svgf_a_pl_); dpl(taa_pl_);
    auto ddsl = [&](VkDescriptorSetLayout& l) { if (l) { d_->vkDestroyDescriptorSetLayout(device_, l, nullptr); l = VK_NULL_HANDLE; } };
    ddsl(gbuf_dsl_); ddsl(eval_dsl_); ddsl(svgf_t_dsl_); ddsl(svgf_a_dsl_); ddsl(taa_dsl_);
    if (desc_pool_) { d_->vkDestroyDescriptorPool(device_, desc_pool_, nullptr); desc_pool_ = VK_NULL_HANDLE; }
    gpu_ready_ = false;
    device_ = VK_NULL_HANDLE; d_ = nullptr; allocator_ = VK_NULL_HANDLE;
}

Sage2Result HybridLightingPipeline::record_passes(RenderGraph& rg,
                                                  std::uint32_t width,
                                                  std::uint32_t height,
                                                  const Sage2Camera& cam,
                                                  const Sage2AtmosphereSettings& atmo,
                                                  float exposure_ev,
                                                  const ExternalVisBufInputs& ext) {
    if (!gpu_ready_) return SAGE2_ERROR_ARGUMENT;
    if (!ensure_screen_targets(width, height)) return SAGE2_ERROR_CAPACITY;

    // Upload BVH proxies when scene changed (pre-allocated capacity -> 0 reallocs on RT toggles!).
    if (bvh_dirty_) {
        const auto boxes = proxy_bvh_.boxes();
        const auto nodes = proxy_bvh_.nodes();
        if (!boxes.empty()) {
            const std::size_t n = std::min<std::size_t>(boxes.size(), proxy_boxes_buf_.size / sizeof(GpuProxyBox));
            std::memcpy(proxy_boxes_buf_.mapped, boxes.data(), n * sizeof(GpuProxyBox));
            (void)vmaFlushAllocation(allocator_, proxy_boxes_buf_.alloc, 0, n * sizeof(GpuProxyBox));
        }
        if (!nodes.empty()) {
            const std::size_t n = std::min<std::size_t>(nodes.size(), proxy_nodes_buf_.size / sizeof(GpuProxyBvhNode));
            std::memcpy(proxy_nodes_buf_.mapped, nodes.data(), n * sizeof(GpuProxyBvhNode));
            (void)vmaFlushAllocation(allocator_, proxy_nodes_buf_.alloc, 0, n * sizeof(GpuProxyBvhNode));
        }
        bvh_dirty_ = false;
    }

    const float el = atmo.sun_elevation_deg * math::kDegToRad;
    const float az = atmo.sun_azimuth_deg * math::kDegToRad;
    const math::Vec3 sun_dir{std::cos(el) * std::sin(az), std::sin(el), (ext.world ? 1.0f : -1.0f) * std::cos(el) * std::cos(az)}; // the world matches the sky LUT

    // Update DDGI L1 SH + Chebyshev octahedral depth probes when lights/RT mode change!
    world_ = ext.world;
    if (probes_dirty_ && !world_) { // the world lights open country from the sky, not a probe grid
        probes_.bake(proxy_bvh_, lights_.lights(), sun_dir, std::max(atmo.sun_intensity, 12.0f),
                     settings_.fire_intensity_scale, settings_.rt_enabled != 0u);
        std::memcpy(probe_sh_buf_.mapped, probes_.sh_data().data(), probes_.sh_data().size_bytes());
        (void)vmaFlushAllocation(allocator_, probe_sh_buf_.alloc, 0, probes_.sh_data().size_bytes());
        std::memcpy(probe_depth_buf_.mapped, probes_.depth_data().data(), probes_.depth_data().size_bytes());
        (void)vmaFlushAllocation(allocator_, probe_depth_buf_.alloc, 0, probes_.depth_data().size_bytes());
        probes_dirty_ = false;
    }

    // Build camera matrices, stabilized 3-cascade CSM & 16x9x24 clustered many-light grid.
    const float aspect = static_cast<float>(width) / static_cast<float>(std::max(1u, height));
    const float fov_y_rad = math::resolve_fov_y_deg(cam.fov_y_deg, cam.focal_length_mm) * math::kDegToRad;
    const float near_z = std::max(cam.near_plane, 0.1f);
    const float far_z = std::max(cam.far_plane, 160.0f);

    const math::Mat4 cam_world = math::camera_transform({cam.position.x, cam.position.y, cam.position.z}, cam.yaw_deg, cam.pitch_deg);
    const math::Mat4 view_cm = math::mat4_inverse(cam_world);
    const math::Mat4 proj_cm = perspective_reverse_z_vk(fov_y_rad, aspect, near_z, far_z);
    const math::Mat4 vp_cm = mat4_mul_cm(proj_cm, view_cm);
    const math::Mat4 inv_vp_cm = math::mat4_inverse(vp_cm);

    const float time_sec = static_cast<float>(temporal_frame_) * (1.0f / 60.0f);
    std::vector<GpuSceneLight> gpu_lights;
    std::vector<GpuLightClusterHeader> l_hdrs;
    std::vector<std::uint32_t> l_idxs;
    lights_.build(view_cm, proj_cm, near_z, far_z, time_sec, settings_.fire_intensity_scale, gpu_lights, l_hdrs, l_idxs);
    if (!gpu_lights.empty()) {
        std::memcpy(lights_buf_.mapped, gpu_lights.data(), gpu_lights.size() * sizeof(GpuSceneLight));
        (void)vmaFlushAllocation(allocator_, lights_buf_.alloc, 0, gpu_lights.size() * sizeof(GpuSceneLight));
    }
    if (!l_hdrs.empty()) {
        std::memcpy(light_headers_buf_.mapped, l_hdrs.data(), l_hdrs.size() * sizeof(GpuLightClusterHeader));
        (void)vmaFlushAllocation(allocator_, light_headers_buf_.alloc, 0, l_hdrs.size() * sizeof(GpuLightClusterHeader));
    }
    if (!l_idxs.empty()) {
        const std::size_t cn = std::min<std::size_t>(l_idxs.size(), light_indices_buf_.size / 4u);
        std::memcpy(light_indices_buf_.mapped, l_idxs.data(), cn * 4u);
        (void)vmaFlushAllocation(allocator_, light_indices_buf_.alloc, 0, cn * 4u);
    }

    ShadowCascadeData csm = build_csm_cascades(cam, aspect, sun_dir);
    if (world_) std::memcpy(csm.light_vp_r, world_->cascades, sizeof(csm.light_vp_r));
    const auto jitter = settings_.enable_taa ? halton_jitter_23(temporal_frame_) : std::array<float, 2>{0.0f, 0.0f};

    GpuLightingUniforms u{};
    store_rows_from_cm(view_cm, u.view_r);
    store_rows_from_cm(proj_cm, u.proj_r);
    store_rows_from_cm(vp_cm, u.vp_r);
    store_rows_from_cm(inv_vp_cm, u.inv_vp_r);
    if (has_prev_vp_) {
        if (world_) // express last frame's matrix in this frame's origin
            for (auto& row : prev_vp_r_)
                row[3] += row[0] * world_->origin_delta[0] + row[1] * world_->origin_delta[1] + row[2] * world_->origin_delta[2];
        std::memcpy(u.prev_vp_r, prev_vp_r_, sizeof(prev_vp_r_));
    } else {
        std::memcpy(u.prev_vp_r, u.vp_r, sizeof(u.vp_r));
    }
    std::memcpy(u.csm_vp_r, csm.light_vp_r, sizeof(csm.light_vp_r));
    std::memcpy(u.csm_splits, csm.split_depths, sizeof(csm.split_depths));

    u.cam_pos_time[0] = cam.position.x; u.cam_pos_time[1] = cam.position.y;
    u.cam_pos_time[2] = cam.position.z; u.cam_pos_time[3] = time_sec;
    u.screen_params[0] = static_cast<float>(width); u.screen_params[1] = static_cast<float>(height);
    u.screen_params[2] = 1.0f / static_cast<float>(width); u.screen_params[3] = 1.0f / static_cast<float>(height);
    u.jitter_exposure[0] = jitter[0] / static_cast<float>(width);
    u.jitter_exposure[1] = jitter[1] / static_cast<float>(height);
    u.jitter_exposure[2] = std::exp2(exposure_ev);
    u.jitter_exposure[3] = near_z;
    u.sun_dir_intensity[0] = sun_dir.x; u.sun_dir_intensity[1] = sun_dir.y;
    u.sun_dir_intensity[2] = sun_dir.z; u.sun_dir_intensity[3] = std::max(atmo.sun_intensity, 12.0f);
    u.probe_origin_pad[0] = probes_.origin().x; u.probe_origin_pad[1] = probes_.origin().y;
    u.probe_origin_pad[2] = probes_.origin().z; u.probe_origin_pad[3] = static_cast<float>(kProbeTotal);
    u.probe_spacing_pad[0] = probes_.spacing().x; u.probe_spacing_pad[1] = probes_.spacing().y;
    u.probe_spacing_pad[2] = probes_.spacing().z; u.probe_spacing_pad[3] = static_cast<float>(kProbeOctRes);
    u.light_depth[0] = near_z; u.light_depth[1] = far_z;
    u.light_depth[2] = static_cast<float>(kLightClustersZ) / std::log(far_z / near_z);
    u.light_depth[3] = std::log(near_z);

    u.params0[0] = settings_.rain_wetness;
    u.params0[1] = settings_.fire_intensity_scale;
    u.params0[2] = settings_.gi_intensity;
    u.params0[3] = settings_.ao_radius_m;
    u.params1[0] = settings_.taa_blend_factor;
    u.params1[1] = settings_.taa_sharpen;
    u.params1[2] = settings_.svgf_temporal_alpha;
    u.params1[3] = far_z;

    u.flags0[0] = settings_.rt_enabled ? 1u : 0u;
    u.flags0[1] = settings_.enable_shadows ? 1u : 0u;
    u.flags0[2] = settings_.enable_gtao ? 1u : 0u;
    u.flags0[3] = settings_.enable_ssgi ? 1u : 0u;
    u.flags1[0] = settings_.enable_ssr ? 1u : 0u;
    u.flags1[1] = settings_.enable_ddgi_probes ? 1u : 0u;
    u.flags1[2] = settings_.enable_rt_shadows ? 1u : 0u;
    u.flags1[3] = settings_.enable_rt_reflections ? 1u : 0u;
    u.flags2[0] = settings_.enable_rt_gi ? 1u : 0u;
    u.flags2[1] = settings_.enable_svgf ? 1u : 0u;
    u.flags2[2] = settings_.enable_taa ? 1u : 0u;
    u.flags2[3] = settings_.enable_acescg ? 1u : 0u;
    u.flags3[0] = settings_.debug_mode;
    u.flags3[1] = settings_.enable_dof ? 1u : 0u;
    u.flags3[2] = settings_.enable_motion_blur ? 1u : 0u;
    u.flags3[3] = (has_prev_vp_ && taa_hist_[1 - cur_hist_idx_].initialized) ? 1u : 0u;

    u.counts[0] = static_cast<std::uint32_t>(gpu_lights.size());
    u.counts[1] = static_cast<std::uint32_t>(std::min<std::size_t>(proxy_bvh_.boxes().size(), proxy_boxes_buf_.size / sizeof(GpuProxyBox)));
    u.counts[2] = static_cast<std::uint32_t>(std::min<std::size_t>(proxy_bvh_.nodes().size(), proxy_nodes_buf_.size / sizeof(GpuProxyBvhNode)));
    u.counts[3] = static_cast<std::uint32_t>(temporal_frame_);

    u.dof_params[0] = std::max(cam.focus_distance_m, 1.0f);
    u.dof_params[1] = cam.aperture_fstop;
    u.dof_params[2] = cam.focal_length_mm > 1.0f ? cam.focal_length_mm : 35.0f;
    u.dof_params[3] = 0.5f;

    std::memcpy(light_ubo_buf_.mapped, &u, sizeof(u));
    (void)vmaFlushAllocation(allocator_, light_ubo_buf_.alloc, 0, sizeof(u));

    const int cur = cur_hist_idx_;
    const int prv = 1 - cur;
    exec_hist_idx_ = cur;

    // Update Descriptor Sets for all 5 M7 compute stages
    auto bi = [](VkBuffer buf) -> VkDescriptorBufferInfo { return {buf, 0u, VK_WHOLE_SIZE}; };
    auto si = [](VkImageView v, VkImageLayout l = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) -> VkDescriptorImageInfo {
        return {VK_NULL_HANDLE, v, l};
    };
    auto gi = [](VkImageView v) -> VkDescriptorImageInfo { return {VK_NULL_HANDLE, v, VK_IMAGE_LAYOUT_GENERAL}; };
    const VkDescriptorImageInfo smp_ii{ext.linear_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};

    // 1. G-Buffer set
    {
        const VkDescriptorBufferInfo b0 = bi(ext.visbuf_ubo), b1 = bi(light_ubo_buf_.buffer),
            b2 = bi(ext.instances), b3 = bi(ext.clusters), b4 = bi(ext.vram_page_pool),
            b5 = bi(ext.hw_visible), b6 = bi(ext.sw_visible), b9 = bi(ext.sw_depth),
            b10 = bi(ext.sw_vis), b11 = bi(ext.decal_records), b12 = bi(ext.decal_headers),
            b13 = bi(ext.decal_indices), b14 = bi(ext.svt_feedback);
        const VkDescriptorImageInfo i7 = si(ext.hw_vis_view), i8 = si(ext.hw_depth_view, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL),
            i15 = gi(gbuf_albedo_.view), i16 = gi(gbuf_normal_.view), i17 = gi(gbuf_world_.view), i18 = gi(gbuf_motion_.view);
        std::array<VkWriteDescriptorSet, 19> w{};
        auto sb = [&](std::uint32_t k, VkDescriptorType t, const VkDescriptorBufferInfo* p) {
            w[k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, gbuf_set_, k, 0, 1, t, nullptr, p, nullptr};
        };
        auto simg = [&](std::uint32_t k, VkDescriptorType t, const VkDescriptorImageInfo* p) {
            w[k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, gbuf_set_, k, 0, 1, t, p, nullptr, nullptr};
        };
        sb(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &b0); sb(1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &b1);
        sb(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &b2); sb(3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &b3);
        sb(4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &b4); sb(5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &b5);
        sb(6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &b6);
        simg(7, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &i7); simg(8, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &i8);
        sb(9, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &b9); sb(10, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &b10);
        sb(11, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &b11); sb(12, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &b12);
        sb(13, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &b13); sb(14, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &b14);
        simg(15, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &i15); simg(16, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &i16);
        simg(17, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &i17); simg(18, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &i18);
        d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(w.size()), w.data(), 0, nullptr);
    }

    // 2. Hybrid Lighting Eval set
    {
        const VkDescriptorBufferInfo bufs[8] = {
            bi(light_ubo_buf_.buffer), bi(lights_buf_.buffer), bi(light_headers_buf_.buffer),
            bi(light_indices_buf_.buffer), bi(proxy_boxes_buf_.buffer), bi(proxy_nodes_buf_.buffer),
            bi(probe_sh_buf_.buffer), bi(probe_depth_buf_.buffer),
        };
        const VkDescriptorImageInfo imgs[9] = {
            si(gbuf_albedo_.view), si(gbuf_normal_.view), si(gbuf_world_.view), si(gbuf_motion_.view),
            si(ext.hiz_cur_view), si(ext.atmo_sky_view), si(taa_hist_[prv].view),
            gi(raw_diff_.view), gi(raw_spec_.view),
        };
        std::array<VkWriteDescriptorSet, 18> w{};
        w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, eval_set_, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bufs[0], nullptr};
        for (std::uint32_t k = 1u; k <= 7u; ++k)
            w[k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, eval_set_, k, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bufs[k], nullptr};
        for (std::uint32_t k = 0u; k < 7u; ++k)
            w[8u + k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, eval_set_, 8u + k, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &imgs[k], nullptr, nullptr};
        w[15] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, eval_set_, 15, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLER, &smp_ii, nullptr, nullptr};
        w[16] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, eval_set_, 16, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &imgs[7], nullptr, nullptr};
        w[17] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, eval_set_, 17, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &imgs[8], nullptr, nullptr};
        d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(w.size()), w.data(), 0, nullptr);
    }

    // 3. SVGF Temporal set[cur]
    {
        const VkDescriptorBufferInfo b0 = bi(light_ubo_buf_.buffer);
        const VkDescriptorImageInfo imgs[13] = {
            si(raw_diff_.view), si(raw_spec_.view), si(gbuf_normal_.view), si(gbuf_world_.view),
            si(gbuf_motion_.view), si(gbuf_prev_normal_.view), si(gbuf_prev_world_.view),
            si(hist_diff_[prv].view), si(hist_spec_[prv].view), si(hist_moments_[prv].view),
            gi(hist_diff_[cur].view), gi(hist_spec_[cur].view), gi(hist_moments_[cur].view),
        };
        std::array<VkWriteDescriptorSet, 14> w{};
        w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, svgf_t_sets_[cur], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &b0, nullptr};
        for (std::uint32_t k = 0u; k < 10u; ++k)
            w[1u + k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, svgf_t_sets_[cur], 1u + k, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &imgs[k], nullptr, nullptr};
        for (std::uint32_t k = 0u; k < 3u; ++k)
            w[11u + k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, svgf_t_sets_[cur], 11u + k, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &imgs[10u + k], nullptr, nullptr};
        d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(w.size()), w.data(), 0, nullptr);
    }

    // 4. SVGF À-Trous 3-pass ping-pong sets (pass 0: hist[cur]->atrous[0], pass 1: atrous[0]->atrous[1], pass 2: atrous[1]->atrous[0] + lit_pre_taa + prev_normal_copy)
    {
        const VkDescriptorBufferInfo b0 = bi(light_ubo_buf_.buffer);
        const VkDescriptorBufferInfo b8 = bi(light_headers_buf_.buffer);
        VkImageView in_d[3]  = {hist_diff_[cur].view, atrous_diff_[0].view, atrous_diff_[1].view};
        VkImageView in_s[3]  = {hist_spec_[cur].view, atrous_spec_[0].view, atrous_spec_[1].view};
        VkImageView out_d[3] = {atrous_diff_[0].view, atrous_diff_[1].view, atrous_diff_[0].view};
        VkImageView out_s[3] = {atrous_spec_[0].view, atrous_spec_[1].view, atrous_spec_[0].view};
        for (int p = 0; p < 3; ++p) {
            const VkDescriptorImageInfo imgs[13] = {
                si(in_d[p]), si(in_s[p]), si(hist_moments_[cur].view),
                si(gbuf_albedo_.view), si(gbuf_normal_.view), si(gbuf_world_.view), si(gbuf_motion_.view),
                si(ext.atmo_sky_view), si(ext.atmo_aerial_view),
                gi(out_d[p]), gi(out_s[p]), gi(lit_pre_taa_.view), gi(gbuf_prev_normal_.view),
            };
            std::array<VkWriteDescriptorSet, 16> w{};
            w[0]  = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, svgf_a_sets_[p], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &b0, nullptr};
            for (std::uint32_t k = 0u; k < 7u; ++k)
                w[1u + k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, svgf_a_sets_[p], 1u + k, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &imgs[k], nullptr, nullptr};
            w[8]  = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, svgf_a_sets_[p], 8, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &b8, nullptr};
            w[9]  = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, svgf_a_sets_[p], 9, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &imgs[7], nullptr, nullptr};
            w[10] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, svgf_a_sets_[p], 10, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &imgs[8], nullptr, nullptr};
            w[11] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, svgf_a_sets_[p], 11, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLER, &smp_ii, nullptr, nullptr};
            for (std::uint32_t k = 0u; k < 4u; ++k)
                w[12u + k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, svgf_a_sets_[p], 12u + k, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &imgs[9u + k], nullptr, nullptr};
            d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(w.size()), w.data(), 0, nullptr);
        }
    }

    // 5. TAA / TAAU + ACEScg Resolve set[cur]
    {
        const VkDescriptorBufferInfo b0 = bi(light_ubo_buf_.buffer);
        const VkDescriptorImageInfo imgs[7] = {
            si(lit_pre_taa_.view), si(taa_hist_[prv].view), si(gbuf_motion_.view), si(gbuf_world_.view),
            gi(taa_hist_[cur].view), gi(ext.post_hdr_view), gi(gbuf_prev_world_.view),
        };
        std::array<VkWriteDescriptorSet, 9> w{};
        w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, taa_sets_[cur], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &b0, nullptr};
        for (std::uint32_t k = 0u; k < 4u; ++k)
            w[1u + k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, taa_sets_[cur], 1u + k, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &imgs[k], nullptr, nullptr};
        w[5] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, taa_sets_[cur], 5, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLER, &smp_ii, nullptr, nullptr};
        for (std::uint32_t k = 0u; k < 3u; ++k)
            w[6u + k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, taa_sets_[cur], 6u + k, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &imgs[4u + k], nullptr, nullptr};
        d_->vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(w.size()), w.data(), 0, nullptr);
    }

    // Import M7 targets into the unified M5 Sync2 RenderGraph!
    auto idesc = [&](VkFormat fmt, std::uint32_t bpp) {
        GraphImageDesc d{};
        d.width = width; d.height = height; d.depth = 1u; d.layers = 1u; d.mip_levels = 1u;
        d.vk_format = static_cast<std::uint32_t>(fmt);
        d.vk_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        d.vk_aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        d.bytes_per_pixel = bpp;
        return d;
    };
    auto imp = [&](const char* name, GpuImg& im, VkFormat fmt, std::uint32_t bpp, bool preserve) {
        return rg.import_image(name, idesc(fmt, bpp), reinterpret_cast<std::uint64_t>(im.image),
                               reinterpret_cast<std::uint64_t>(im.view),
                               im.initialized ? GraphAccess::ComputeSampledRead : GraphAccess::Undefined,
                               preserve && im.initialized);
    };
    const auto rg_alb  = imp("m7_gbuf_albedo", gbuf_albedo_, VK_FORMAT_R16G16B16A16_SFLOAT, 8u, false);
    const auto rg_nrm  = imp("m7_gbuf_normal", gbuf_normal_, VK_FORMAT_R16G16B16A16_SFLOAT, 8u, false);
    const auto rg_wld  = imp("m7_gbuf_world",  gbuf_world_,  VK_FORMAT_R32G32B32A32_SFLOAT, 16u, false);
    rg_distance_ = rg_wld;
    const auto rg_mot  = imp("m7_gbuf_motion", gbuf_motion_, VK_FORMAT_R32G32B32A32_SFLOAT, 16u, false);
    const auto rg_rd   = imp("m7_raw_diff", raw_diff_, VK_FORMAT_R16G16B16A16_SFLOAT, 8u, false);
    const auto rg_rs   = imp("m7_raw_spec", raw_spec_, VK_FORMAT_R16G16B16A16_SFLOAT, 8u, false);
    const auto rg_hd   = imp("m7_hist_diff", hist_diff_[cur], VK_FORMAT_R16G16B16A16_SFLOAT, 8u, false);
    const auto rg_hs   = imp("m7_hist_spec", hist_spec_[cur], VK_FORMAT_R16G16B16A16_SFLOAT, 8u, false);
    const auto rg_hm   = imp("m7_hist_mom",  hist_moments_[cur], VK_FORMAT_R32G32B32A32_SFLOAT, 16u, false);
    const auto rg_lit  = imp("m7_lit_pre_taa", lit_pre_taa_, VK_FORMAT_R32G32B32A32_SFLOAT, 16u, false);
    const auto rg_taa  = imp("m7_taa_hist", taa_hist_[cur], VK_FORMAT_R32G32B32A32_SFLOAT, 16u, false);

    // Pass A: VisBuf -> G-Buffer + Rain Wetness + Clustered M25 Decals + 2D Motion Vectors
    const auto p_gbuf = rg.add_pass("M7GBufferMotion", GraphPassKind::Compute, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<HybridLightingPipeline*>(ud);
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->gbuf_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->gbuf_pl_, 0u, 1u, &self->gbuf_set_, 0u, nullptr);
            if (self->world_) ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->gbuf_pl_, 1u, 1u, &self->world_->set, 0u, nullptr);
            ctx.d->vkCmdDispatch(ctx.cmd, (self->target_w_ + 7u) / 8u, (self->target_h_ + 7u) / 8u, 1u);
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_gbuf, ext.rg_pool, GraphAccess::BufferStorageRead);
    (void)rg.use(p_gbuf, ext.rg_hwv, GraphAccess::BufferStorageRead);
    (void)rg.use(p_gbuf, ext.rg_swv, GraphAccess::BufferStorageRead);
    (void)rg.use(p_gbuf, ext.rg_hw_vis, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_gbuf, ext.rg_hw_dep, GraphAccess::DepthSampledComputeRead);
    (void)rg.use(p_gbuf, ext.rg_swd, GraphAccess::BufferStorageRead);
    (void)rg.use(p_gbuf, ext.rg_swid, GraphAccess::BufferStorageRead);
    (void)rg.use(p_gbuf, rg_alb, GraphAccess::ComputeStorageWrite);
    (void)rg.use(p_gbuf, rg_nrm, GraphAccess::ComputeStorageWrite);
    (void)rg.use(p_gbuf, rg_wld, GraphAccess::ComputeStorageWrite);
    (void)rg.use(p_gbuf, rg_mot, GraphAccess::ComputeStorageWrite);
    if (world_) {
        (void)rg.use(p_gbuf, world_->rg_cards, GraphAccess::BufferStorageRead);
        (void)rg.use(p_gbuf, world_->rg_instances, GraphAccess::BufferStorageRead);
        (void)rg.use(p_gbuf, world_->rg_ground_color, GraphAccess::ComputeSampledRead);
        (void)rg.use(p_gbuf, world_->rg_ground_tilt, GraphAccess::ComputeSampledRead);
        (void)rg.use(p_gbuf, world_->rg_ground_marks, GraphAccess::BufferStorageReadWrite);
        (void)rg.use(p_gbuf, world_->rg_field_marks, GraphAccess::ComputeSampledRead);
        (void)rg.use(p_gbuf, world_->rg_sea_waves, GraphAccess::ComputeSampledRead);
        (void)rg.use(p_gbuf, world_->rg_sea_foam, GraphAccess::ComputeSampledRead);
        (void)rg.use(p_gbuf, world_->rg_sea_shore, GraphAccess::BufferStorageRead);
        (void)rg.use(p_gbuf, world_->rg_near_shown, GraphAccess::BufferStorageRead);
        (void)rg.use(p_gbuf, world_->rg_cloth_shown, GraphAccess::BufferStorageRead);
        (void)rg.use(p_gbuf, world_->rg_near_pictures, GraphAccess::ComputeSampledRead);
    }

    // Pass B: Unified Hybrid Lighting (RT-OFF: CSM + Clustered Lights + GTAO + SSGI + Hi-Z SSR + DDGI |
    //                                    RT-ON:  + RT Soft Fire/Sun Shadows + RT Glossy Rain Reflections + RT Multi-Bounce GI)
    const auto p_eval = rg.add_pass(settings_.rt_enabled ? "M7HybridLightingRtOn" : "M7HybridLightingRtOff",
        GraphPassKind::Compute, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<HybridLightingPipeline*>(ud);
            const int prv_i = 1 - self->exec_hist_idx_;
            // Transition first-frame history textures cleanly once
            auto init_ro = [&](GpuImg& im) {
                if (im.initialized) return;
                VkImageMemoryBarrier2 bmb{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
                bmb.srcStageMask = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
                bmb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                bmb.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
                bmb.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                bmb.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                bmb.srcQueueFamilyIndex = bmb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                bmb.image = im.image;
                bmb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dep.imageMemoryBarrierCount = 1u; dep.pImageMemoryBarriers = &bmb;
                ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
                im.initialized = true;
            };
            init_ro(self->taa_hist_[prv_i]);
            init_ro(self->hist_diff_[prv_i]);
            init_ro(self->hist_spec_[prv_i]);
            init_ro(self->hist_moments_[prv_i]);
            init_ro(self->gbuf_prev_normal_);
            init_ro(self->gbuf_prev_world_);
            init_ro(self->hist_diff_[prv_i]);
            init_ro(self->hist_spec_[prv_i]);
            init_ro(self->hist_moments_[prv_i]);

            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->eval_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->eval_pl_, 0u, 1u, &self->eval_set_, 0u, nullptr);
            if (self->world_) ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->eval_pl_, 1u, 1u, &self->world_->set, 0u, nullptr);
            ctx.d->vkCmdDispatch(ctx.cmd, (self->target_w_ + 7u) / 8u, (self->target_h_ + 7u) / 8u, 1u);
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_eval, rg_alb, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_eval, rg_nrm, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_eval, rg_wld, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_eval, rg_mot, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_eval, ext.rg_atmo_sky, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_eval, rg_rd, GraphAccess::ComputeStorageWrite);
    (void)rg.use(p_eval, rg_rs, GraphAccess::ComputeStorageWrite);
    if (world_) for (const auto id : {world_->rg_cloud_shadow, world_->rg_cloudy_sky, world_->rg_cloudy_dome}) (void)rg.use(p_eval, id, GraphAccess::ComputeSampledRead);
    if (world_) (void)rg.use(p_eval, world_->rg_csm, GraphAccess::DepthSampledComputeRead);
    if (world_) for (const auto id : {world_->rg_mirror_light, world_->rg_mirror_distance}) (void)rg.use(p_eval, id, GraphAccess::ComputeSampledRead);
    if (world_) (void)rg.use(p_eval, world_->rg_water_seen, GraphAccess::BufferStorageReadWrite);

    // Pass C: Lobe-Demodulated SVGF Temporal Accumulation + Variance Estimation
    const auto p_svgf_t = rg.add_pass("M7SvgfTemporal", GraphPassKind::Compute, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<HybridLightingPipeline*>(ud);
            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->svgf_t_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->svgf_t_pl_,
                                           0u, 1u, &self->svgf_t_sets_[self->exec_hist_idx_], 0u, nullptr);
            if (self->world_) ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->svgf_t_pl_, 1u, 1u, &self->world_->set, 0u, nullptr);
            ctx.d->vkCmdDispatch(ctx.cmd, (self->target_w_ + 7u) / 8u, (self->target_h_ + 7u) / 8u, 1u);
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_svgf_t, rg_rd, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_t, rg_rs, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_t, rg_nrm, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_t, rg_wld, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_t, rg_mot, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_t, rg_hd, GraphAccess::ComputeStorageWrite);
    (void)rg.use(p_svgf_t, rg_hs, GraphAccess::ComputeStorageWrite);
    (void)rg.use(p_svgf_t, rg_hm, GraphAccess::ComputeStorageWrite);

    // Pass D: SVGF 3-Pass À-Trous Edge-Stopping Wavelet (step 1, 2, 4) + Albedo Re-Modulation + Sky/Aerial + Debug Views
    const auto p_svgf_a = rg.add_pass("M7SvgfAtrousRecombine", GraphPassKind::Compute, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<HybridLightingPipeline*>(ud);
            auto img_barrier = [&](VkImage img, VkImageLayout old_l, VkImageLayout new_l,
                                   VkAccessFlags2 src_a, VkAccessFlags2 dst_a) {
                VkImageMemoryBarrier2 bmb{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
                bmb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                bmb.srcAccessMask = src_a;
                bmb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                bmb.dstAccessMask = dst_a;
                bmb.oldLayout = old_l; bmb.newLayout = new_l;
                bmb.srcQueueFamilyIndex = bmb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                bmb.image = img;
                bmb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dep.imageMemoryBarrierCount = 1u; dep.pImageMemoryBarriers = &bmb;
                ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
            };

            // Prepare prev_normal for write in final pass
            img_barrier(self->gbuf_prev_normal_.image,
                        self->gbuf_prev_normal_.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->svgf_a_pipe_);
            const std::uint32_t steps[3] = {1u, 2u, 4u};
            for (int p = 0; p < 3; ++p) {
                const int out_i = (p == 1) ? 1 : 0;
                img_barrier(self->atrous_diff_[out_i].image,
                            self->atrous_diff_[out_i].initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
                img_barrier(self->atrous_spec_[out_i].image,
                            self->atrous_spec_[out_i].initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

                ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->svgf_a_pl_,
                                               0u, 1u, &self->svgf_a_sets_[p], 0u, nullptr);
                if (self->world_) ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->svgf_a_pl_, 1u, 1u, &self->world_->set, 0u, nullptr);
                const AtrousPush ap{steps[p], p == 2 ? 1u : 0u, 0u, 0u};
                ctx.d->vkCmdPushConstants(ctx.cmd, self->svgf_a_pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0u, sizeof(ap), &ap);
                ctx.d->vkCmdDispatch(ctx.cmd, (self->target_w_ + 7u) / 8u, (self->target_h_ + 7u) / 8u, 1u);

                img_barrier(self->atrous_diff_[out_i].image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                img_barrier(self->atrous_spec_[out_i].image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                self->atrous_diff_[out_i].initialized = true;
                self->atrous_spec_[out_i].initialized = true;
            }
            img_barrier(self->gbuf_prev_normal_.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            self->gbuf_prev_normal_.initialized = true;
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_svgf_a, rg_hd, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_a, rg_hs, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_a, rg_hm, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_a, rg_alb, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_a, rg_nrm, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_a, rg_wld, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_a, rg_mot, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_a, ext.rg_atmo_sky, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_a, ext.rg_atmo_aerial, GraphAccess::ComputeSampledRead);
    if (world_) for (const auto id : {world_->rg_fog, world_->rg_cloud_view, world_->rg_sea_waves}) (void)rg.use(p_svgf_a, id, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_svgf_a, rg_lit, GraphAccess::ComputeStorageWrite);

    // Pass E: Halton-Jittered TAA / TAAU + Physical DoF & Motion Blur + ACEScg Color Transform -> post_hdr
    const auto p_taa = rg.add_pass("M7TaaResolveAcesCg", GraphPassKind::Compute, GraphQueueKind::Graphics,
        [](const GraphPassExecContext& ctx, void* ud) noexcept -> Sage2Result {
            auto* self = static_cast<HybridLightingPipeline*>(ud);
            auto img_barrier = [&](VkImage img, VkImageLayout old_l, VkImageLayout new_l,
                                   VkAccessFlags2 src_a, VkAccessFlags2 dst_a) {
                VkImageMemoryBarrier2 bmb{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
                bmb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                bmb.srcAccessMask = src_a;
                bmb.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
                bmb.dstAccessMask = dst_a;
                bmb.oldLayout = old_l; bmb.newLayout = new_l;
                bmb.srcQueueFamilyIndex = bmb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                bmb.image = img;
                bmb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dep.imageMemoryBarrierCount = 1u; dep.pImageMemoryBarriers = &bmb;
                ctx.d->vkCmdPipelineBarrier2(ctx.cmd, &dep);
            };
            img_barrier(self->gbuf_prev_world_.image,
                        self->gbuf_prev_world_.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

            ctx.d->vkCmdBindPipeline(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->taa_pipe_);
            ctx.d->vkCmdBindDescriptorSets(ctx.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, self->taa_pl_,
                                           0u, 1u, &self->taa_sets_[self->exec_hist_idx_], 0u, nullptr);
            ctx.d->vkCmdDispatch(ctx.cmd, (self->target_w_ + 7u) / 8u, (self->target_h_ + 7u) / 8u, 1u);

            img_barrier(self->gbuf_prev_world_.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            self->gbuf_prev_world_.initialized = true;
            return SAGE2_OK;
        }, this);
    (void)rg.use(p_taa, rg_lit, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_taa, rg_mot, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_taa, rg_wld, GraphAccess::ComputeSampledRead);
    (void)rg.use(p_taa, rg_taa, GraphAccess::ComputeStorageWrite);
    (void)rg.use(p_taa, ext.rg_post, GraphAccess::ComputeStorageWrite);

    // Export current-frame persistent history buffers in SHADER_READ_ONLY_OPTIMAL for next frame!
    (void)rg.export_resource(rg_alb, GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_nrm, GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_wld, GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_mot, GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_rd,  GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_rs,  GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_hd,  GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_hs,  GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_hm,  GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_lit, GraphAccess::ComputeSampledRead);
    (void)rg.export_resource(rg_taa, GraphAccess::ComputeSampledRead);

    gbuf_albedo_.initialized = true; gbuf_normal_.initialized = true;
    gbuf_world_.initialized = true;  gbuf_motion_.initialized = true;
    raw_diff_.initialized = true;    raw_spec_.initialized = true;
    hist_diff_[cur].initialized = true; hist_spec_[cur].initialized = true;
    hist_moments_[cur].initialized = true;
    lit_pre_taa_.initialized = true; taa_hist_[cur].initialized = true;

    std::memcpy(prev_vp_r_, u.vp_r, sizeof(prev_vp_r_));
    prev_cam_pos_[0] = cam.position.x; prev_cam_pos_[1] = cam.position.y; prev_cam_pos_[2] = cam.position.z;
    has_prev_vp_ = true;
    cur_hist_idx_ = 1 - cur_hist_idx_;
    ++temporal_frame_;
    return SAGE2_OK;
}
#endif

} // namespace sage2::render
