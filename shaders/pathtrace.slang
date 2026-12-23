// SPDX-License-Identifier: Apache-2.0
// SAGE2 M1 Look-Dev Compute Path Tracer (Slang -> SPIR-V 1.5 / Vulkan 1.3+).
// Laura-inspired SAH 32-byte linear BVH + progressive accumulation + spectral
// heatmaps + equirectangular HDR skybox, upgraded with bindless glTF PBR
// textures (baseColor, metallicRoughness, normal), Halton(2,3) jitter (legacy
// SAGE), Oren-Nayar + GGX BSDF, height volumetric fog, and G-buffer output.

static const float kPi = 3.14159265359;
static const float kInvPi = 0.31830988618;
static const float kInvTwoPi = 0.15915494309;
static const float kInfT = 1e30;
static const float kSurfaceBias = 1e-4;
static const uint kNoTex = 0xFFFFFFFFu;

struct BvhNode {
    float3 bmin;
    uint left_or_first;
    float3 bmax;
    uint tri_count;
};

struct GpuTriangle {
    float4 v0; // xyz=pos, w=u0
    float4 v1; // xyz=pos, w=u1
    float4 v2; // xyz=pos, w=u2
    float4 n0; // xyz=nrm, w=v0
    float4 n1; // xyz=nrm, w=v1
    float4 n2; // xyz=nrm, w=v2
};

struct EntityEntry {
    uint root_tri;
    uint tri_count;
    uint root_node;
    uint node_count;
    uint transform_idx;
    uint material_idx;
    uint pad0;
    uint pad1;
    float4 world_min;
    float4 world_max;
};

struct TransformPair {
    float4 model_c0;
    float4 model_c1;
    float4 model_c2;
    float4 model_c3;
    float4 inv_c0;
    float4 inv_c1;
    float4 inv_c2;
    float4 inv_c3;
};

struct PbrMaterial {
    float4 base_color;
    float4 emission;   // xyz = color, w = strength
    float4 absorption; // glass: xyz=Beer-Lambert RGB, w=strength; checkered: xyz=alt RGB, w=scale
    float metallic;
    float roughness;
    float ior;
    float alpha_cutoff;
    uint base_color_tex;
    uint mr_tex;
    uint normal_tex;
    uint flags;
    uint emissive_tex, occlusion_tex, transmission_tex, alpha_mode;
    float normal_scale, occlusion_strength, transmission;
    uint double_sided;
};

static const uint kMatFlagDefault   = 0u;
static const uint kMatFlagCheckered = 1u;
static const uint kMatFlagGlass     = 2u;

struct CameraParams {
    float4 right;
    float4 up;
    float4 forward;
    float4 origin;
    float focal_length;
    float aperture_radius;
    float focus_distance;
    float aspect;
    float near_plane, far_plane;
    float2 clip_pad;
};

struct RenderParams {
    uint rays_per_pixel;
    uint bounces_per_ray;
    uint accumulated_frames;
    uint entity_count;
    uint debug_mode;
    uint aabb_cutoff;
    uint tri_cutoff;
    uint accumulate;
    float sky_intensity;
    uint width;
    uint height;
    uint frame_seed;
    float fog_density;
    float fog_height_falloff;
    uint fog_enabled;
    uint selected_entity_idx;
};

[[vk::binding(0, 0)]] RWTexture2D<float4> accum_image;
[[vk::binding(1, 0)]] Texture2D<float4> skybox_tex;
[[vk::binding(2, 0)]] SamplerState skybox_sampler;
[[vk::binding(3, 0)]] ConstantBuffer<CameraParams> cam;
[[vk::binding(4, 0)]] ConstantBuffer<RenderParams> params;
[[vk::binding(5, 0)]] StructuredBuffer<EntityEntry> entities;
[[vk::binding(6, 0)]] StructuredBuffer<TransformPair> transforms;
[[vk::binding(7, 0)]] StructuredBuffer<PbrMaterial> materials;
[[vk::binding(8, 0)]] StructuredBuffer<GpuTriangle> triangles;
[[vk::binding(9, 0)]] StructuredBuffer<BvhNode> nodes;
[[vk::binding(10, 0)]] StructuredBuffer<uint> tri_indices;
[[vk::binding(11, 0)]] Texture2D<float4> material_textures[];
[[vk::binding(12, 0)]] SamplerState material_sampler;
[[vk::binding(13, 0)]] RWTexture2D<float4> gbuf_image;

float3 mul_point(float4 c0, float4 c1, float4 c2, float4 c3, float3 p) {
    return c0.xyz * p.x + c1.xyz * p.y + c2.xyz * p.z + c3.xyz;
}

float3 mul_dir(float4 c0, float4 c1, float4 c2, float3 v) {
    return c0.xyz * v.x + c1.xyz * v.y + c2.xyz * v.z;
}

float3 mul_inv_transpose(float4 ic0, float4 ic1, float4 ic2, float3 n) {
    return float3(dot(ic0.xyz, n), dot(ic1.xyz, n), dot(ic2.xyz, n));
}

// Laura's spectral wavelength heatmap for BVH/triangle cost visualization.
float3 intersections_to_rgb(uint hits, uint cutoff) {
    float t = saturate(float(hits) / max(1.0, float(cutoff)));
    float w = 380.0 + 370.0 * t;
    float3 color = float3(0.0, 0.0, 0.0);
    if (w <= 380.0) { color = float3(0.0, 0.0, 0.0); }
    else if (w <= 440.0) { color = float3((440.0 - w) / 180.0, 0.0, 0.8); }
    else if (w <= 490.0) { color = float3(0.0, (w - 440.0) / 50.0, 1.0); }
    else if (w <= 510.0) { color = float3(0.0, 1.0, (510.0 - w) / 20.0); }
    else if (w <= 580.0) { color = float3((w - 510.0) / 70.0, 1.0, 0.0); }
    else if (w <= 645.0) { color = float3(1.0, (645.0 - w) / 65.0, 0.0); }
    else if (w <= 780.0) { color = float3(1.0, 0.0, 0.0); }
    else { color = float3(1.0, 1.0, 1.0); }

    float factor = 1.0;
    if (w >= 380.0 && w < 420.0) factor = 0.3 + 0.7 * (w - 380.0) / 40.0;
    else if (w >= 701.0 && w < 781.0) {
        factor = 0.3 + 0.7 * (780.0 - w) / 80.0;
        return pow(max(color + factor * float3(1.0, 1.0, 1.0), 0.0), float3(0.8, 0.8, 0.8));
    }
    return pow(max(factor * color, 0.0), float3(0.8, 0.8, 0.8));
}

// Low-discrepancy Halton sequence (adapted from legacy SAGE sage_r3d_temporal.c).
float halton(uint index, uint base_n) {
    float f = 1.0;
    float r = 0.0;
    uint i = index;
    while (i > 0u) {
        f /= float(base_n);
        r += f * float(i % base_n);
        i /= base_n;
    }
    return r;
}

uint pcg_hash(uint v) {
    v = v * 747796405u + 2891336453u;
    v ^= v >> ((v >> 28u) + 4u);
    v *= 277803737u;
    v ^= v >> 22u;
    return v;
}

uint init_rng(uint2 pixel, uint frame, uint sample_idx) {
    uint s = pixel.x * 1973u ^ pixel.y * 9277u ^ frame * 26699u ^ sample_idx * 374761393u;
    return pcg_hash(s ^ 0x9E3779B9u);
}

float rand01(inout uint state) {
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    word = (word >> 22u) ^ word;
    return float(word) * (1.0 / 4294967296.0);
}

float3 sample_cosine_hemisphere(float3 n, inout uint state) {
    float r1 = rand01(state);
    float r2 = rand01(state);
    float phi = 2.0 * kPi * r1;
    float cos_theta = sqrt(max(0.0, 1.0 - r2));
    float sin_theta = sqrt(max(0.0, r2));

    float3 up = abs(n.y) < 0.999 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    float3 tangent = normalize(cross(up, n));
    float3 bitangent = cross(n, tangent);
    return normalize(tangent * (cos(phi) * sin_theta) + bitangent * (sin(phi) * sin_theta) + n * cos_theta);
}

float3 sample_ggx_half(float3 n, float alpha, inout uint state) {
    float r1 = rand01(state);
    float r2 = rand01(state);
    float phi = 2.0 * kPi * r1;
    float a2 = max(alpha * alpha, 1e-4);
    float cos_theta = sqrt(max(0.0, (1.0 - r2) / (1.0 + (a2 - 1.0) * r2)));
    float sin_theta = sqrt(max(0.0, 1.0 - cos_theta * cos_theta));

    float3 up = abs(n.y) < 0.999 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    float3 tangent = normalize(cross(up, n));
    float3 bitangent = cross(n, tangent);
    return normalize(tangent * (cos(phi) * sin_theta) + bitangent * (sin(phi) * sin_theta) + n * cos_theta);
}

float3 fresnel_schlick(float cos_theta, float3 f0) {
    float m = saturate(1.0 - cos_theta);
    float m2 = m * m;
    return f0 + (1.0 - f0) * (m2 * m2 * m);
}

// Qualitative Oren-Nayar rough diffuse factor (adapted from legacy SAGE sage_material.c).
float oren_nayar_factor(float n_dot_l, float n_dot_v, float l_dot_v, float roughness) {
    float sigma2 = roughness * roughness;
    float a = 1.0 - 0.5 * (sigma2 / (sigma2 + 0.33));
    float b = 0.45 * (sigma2 / (sigma2 + 0.09));
    float s = l_dot_v - n_dot_l * n_dot_v;
    float t = s > 0.0 ? max(n_dot_l, n_dot_v) : 1.0;
    return max(0.0, a + b * (s / max(t, 1e-4)));
}

float3 sample_skybox(float3 dir) {
    float u = 0.5 + atan2(dir.z, dir.x) * kInvTwoPi;
    float v = 0.5 - asin(clamp(dir.y, -1.0, 1.0)) * kInvPi;
    return skybox_tex.SampleLevel(skybox_sampler, float2(u, v), 0.0).rgb * params.sky_intensity;
}

// Analytical height-exponential atmospheric fog (Beer-Lambert transmittance + sky/sun in-scattering).
void apply_height_fog(float3 origin, float3 dir, float dist, inout float3 radiance) {
    if (params.fog_enabled == 0u || params.fog_density <= 1e-5) return;
    float d = min(dist, 40.0);
    float falloff = max(params.fog_height_falloff, 0.05);
    float y0 = max(origin.y, 0.0);
    float y1 = max(origin.y + dir.y * d, 0.0);
    float avg_h = 0.5 * (y0 + y1);
    float optical_depth = params.fog_density * d * exp(-falloff * avg_h);
    float transmittance = exp(-optical_depth);

    float3 fog_col = sample_skybox(normalize(float3(dir.x, max(dir.y, 0.08), dir.z)));
    float3 sun_dir = normalize(float3(0.55, 0.40, 0.72));
    float hg = pow(max(dot(dir, sun_dir), 0.0), 6.0);
    fog_col = fog_col * 0.65 + float3(0.95, 0.85, 0.72) * (0.28 * hg * params.sky_intensity);
    radiance = lerp(fog_col, radiance, transmittance);
}

float intersect_aabb(float3 origin, float3 inv_dir, float3 bmin, float3 bmax, float ray_t_max) {
    float3 t1 = (bmin - origin) * inv_dir;
    float3 t2 = (bmax - origin) * inv_dir;
    float3 tmin = min(t1, t2);
    float3 tmax = max(t1, t2);
    float t_near = max(max(tmin.x, tmin.y), tmin.z);
    float t_far = min(min(tmax.x, tmax.y), tmax.z);
    return (t_far >= t_near && t_near < ray_t_max && t_far > 0.0) ? max(t_near, 0.0) : kInfT;
}

// Physically exact unpolarized dielectric Fresnel reflectance (adapted from reference/Ray-Tracing).
float calc_fresnel_dielectric(float3 in_dir, float3 normal, float ior_a, float ior_b) {
    float eta = ior_a / max(ior_b, 1e-4);
    float cos_i = clamp(-dot(in_dir, normal), 0.0, 1.0);
    float sin2_t = eta * eta * max(0.0, 1.0 - cos_i * cos_i);
    if (sin2_t >= 1.0) return 1.0; // Total internal reflection
    float cos_t = sqrt(max(0.0, 1.0 - sin2_t));
    float d_perp = ior_a * cos_i + ior_b * cos_t;
    float d_par  = ior_b * cos_i + ior_a * cos_t;
    if (min(d_perp, d_par) < 1e-6) return 1.0;
    float r_perp = (ior_a * cos_i - ior_b * cos_t) / d_perp;
    float r_par  = (ior_b * cos_i - ior_a * cos_t) / d_par;
    return clamp(0.5 * (r_perp * r_perp + r_par * r_par), 0.0, 1.0);
}

float3 refract_dielectric(float3 in_dir, float3 normal, float ior_a, float ior_b) {
    float eta = ior_a / max(ior_b, 1e-4);
    float cos_i = clamp(-dot(in_dir, normal), 0.0, 1.0);
    float sin2_t = eta * eta * max(0.0, 1.0 - cos_i * cos_i);
    if (sin2_t >= 1.0) return reflect(in_dir, normal);
    float cos_t = sqrt(max(0.0, 1.0 - sin2_t));
    return normalize(eta * in_dir + (eta * cos_i - cos_t) * normal);
}

struct HitInfo {
    float t;
    float3 normal;
    float3 tangent;
    float2 uv;
    uint material_idx;
    uint is_backface;
    uint entity_idx;
};

void traverse_bvh(float3 origin, float3 dir, EntityEntry ent, inout HitInfo local_hit,
                  inout uint aabb_hits, inout uint tri_hits, inout uint state) {
    if (ent.node_count == 0 || ent.tri_count == 0) return;

    float3 inv_dir = float3(
        abs(dir.x) > 1e-8 ? 1.0 / dir.x : (dir.x < 0.0 ? -1e8 : 1e8),
        abs(dir.y) > 1e-8 ? 1.0 / dir.y : (dir.y < 0.0 ? -1e8 : 1e8),
        abs(dir.z) > 1e-8 ? 1.0 / dir.z : (dir.z < 0.0 ? -1e8 : 1e8)
    );

    uint node_offset = ent.root_node;
    BvhNode root = nodes[node_offset];
    if (intersect_aabb(origin, inv_dir, root.bmin, root.bmax, local_hit.t) >= kInfT) return;
    aabb_hits++;

    uint stack[64];
    stack[0] = 0u;
    uint sp = 0;
    uint idx = 0;

    while (true) {
        BvhNode node = nodes[node_offset + idx];
        if (node.tri_count != 0) {
            uint first = node.left_or_first;
            uint count = node.tri_count;
            for (uint i = 0; i < count; ++i) {
                uint ti = tri_indices[ent.root_tri + first + i];
                GpuTriangle tri = triangles[ent.root_tri + ti];
                tri_hits++;

                float3 e1 = tri.v1.xyz - tri.v0.xyz;
                float3 e2 = tri.v2.xyz - tri.v0.xyz;
                float3 pvec = cross(dir, e2);
                float det = dot(e1, pvec);
                float determinant_scale = length(e1) * length(e2) * length(dir);
                if (abs(det) <= determinant_scale * 1e-7) continue;
                float inv_det = 1.0 / det;
                float3 tvec = origin - tri.v0.xyz;
                float u = dot(tvec, pvec) * inv_det;
                if (u < 0.0 || u > 1.0) continue;
                float3 qvec = cross(tvec, e1);
                float v = dot(dir, qvec) * inv_det;
                if (v < 0.0 || (u + v) > 1.0) continue;
                float t = dot(e2, qvec) * inv_det;
                if (t > 1e-5 && t < local_hit.t) {
                    float w = 1.0 - u - v;
                    PbrMaterial material = materials[ent.material_idx];
                    if (material.double_sided == 0u && det < 0.0) continue;
                    float2 hit_uv = float2(tri.v0.w, tri.n0.w) * w + float2(tri.v1.w, tri.n1.w) * u + float2(tri.v2.w, tri.n2.w) * v;
                    if (material.alpha_mode != 0u) {
                        float alpha = material.base_color.a;
                        if (material.base_color_tex != kNoTex)
                            alpha *= material_textures[NonUniformResourceIndex(material.base_color_tex)].SampleLevel(material_sampler, hit_uv, 0.0).a;
                        if (material.alpha_mode == 1u ? alpha < material.alpha_cutoff : rand01(state) >= saturate(alpha)) continue;
                    }
                    local_hit.t = t;
                    local_hit.normal = normalize(tri.n0.xyz * w + tri.n1.xyz * u + tri.n2.xyz * v);
                    float2 uv0 = float2(tri.v0.w, tri.n0.w);
                    float2 uv1 = float2(tri.v1.w, tri.n1.w);
                    float2 uv2 = float2(tri.v2.w, tri.n2.w);
                    local_hit.uv = uv0 * w + uv1 * u + uv2 * v;
                    float2 duv1 = uv1 - uv0;
                    float2 duv2 = uv2 - uv0;
                    float r = duv1.x * duv2.y - duv2.x * duv1.y;
                    float3 tang = abs(r) > 1e-7 ? normalize((e1 * duv2.y - e2 * duv1.y) / r) : normalize(e1);
                    local_hit.tangent = tang;
                    local_hit.material_idx = ent.material_idx;
                }
            }
            if (sp == 0) break;
            idx = stack[--sp];
            continue;
        }

        uint c1 = node.left_or_first;
        uint c2 = c1 + 1;
        float d1 = intersect_aabb(origin, inv_dir, nodes[node_offset + c1].bmin, nodes[node_offset + c1].bmax, local_hit.t);
        float d2 = intersect_aabb(origin, inv_dir, nodes[node_offset + c2].bmin, nodes[node_offset + c2].bmax, local_hit.t);

        if (d1 > d2) {
            float td = d1; d1 = d2; d2 = td;
            uint tc = c1; c1 = c2; c2 = tc;
        }
        if (d1 >= kInfT) {
            if (sp == 0) break;
            idx = stack[--sp];
        } else {
            aabb_hits++;
            idx = c1;
            if (d2 < kInfT && sp < 64u) {
                aabb_hits++;
                stack[sp++] = c2;
            }
        }
    }
}

HitInfo trace_scene(float3 ray_origin, float3 ray_dir, inout uint aabb_hits, inout uint tri_hits, inout uint state, float maximum) {
    HitInfo best;
    best.t = maximum;
    best.normal = float3(0.0, 1.0, 0.0);
    best.tangent = float3(1.0, 0.0, 0.0);
    best.uv = float2(0.0, 0.0);
    best.material_idx = 0;
    best.is_backface = 0u;
    best.entity_idx = 0xFFFFFFFFu;

    float3 world_inv_dir = float3(
        abs(ray_dir.x) > 1e-8 ? 1.0 / ray_dir.x : (ray_dir.x < 0.0 ? -1e8 : 1e8),
        abs(ray_dir.y) > 1e-8 ? 1.0 / ray_dir.y : (ray_dir.y < 0.0 ? -1e8 : 1e8),
        abs(ray_dir.z) > 1e-8 ? 1.0 / ray_dir.z : (ray_dir.z < 0.0 ? -1e8 : 1e8)
    );

    for (uint i = 0; i < params.entity_count; ++i) {
        EntityEntry ent = entities[i];
        if (intersect_aabb(ray_origin, world_inv_dir, ent.world_min.xyz, ent.world_max.xyz, best.t) >= kInfT) {
            continue;
        }
        aabb_hits++;

        TransformPair xf = transforms[ent.transform_idx];
        float3 local_origin = mul_point(xf.inv_c0, xf.inv_c1, xf.inv_c2, xf.inv_c3, ray_origin);
        float3 local_dir = mul_dir(xf.inv_c0, xf.inv_c1, xf.inv_c2, ray_dir);

        HitInfo local_hit;
        local_hit.t = kInfT;
        local_hit.normal = float3(0.0, 1.0, 0.0);
        local_hit.tangent = float3(1.0, 0.0, 0.0);
        local_hit.uv = float2(0.0, 0.0);
        local_hit.material_idx = ent.material_idx;
        local_hit.is_backface = 0u;
        local_hit.entity_idx = i;

        // glTF reverses face winding for negative model determinants. Testing
        // in local space already applies that convention, including mirrors.
        traverse_bvh(local_origin, local_dir, ent, local_hit, aabb_hits, tri_hits, state);

        if (local_hit.t < kInfT) {
            float3 hit_local = local_origin + local_dir * local_hit.t;
            float3 hit_world = mul_point(xf.model_c0, xf.model_c1, xf.model_c2, xf.model_c3, hit_local);
            float world_t = length(hit_world - ray_origin);
            if (world_t < best.t) {
                float3 wn = normalize(mul_inv_transpose(xf.inv_c0, xf.inv_c1, xf.inv_c2, local_hit.normal));
                float3 wt = normalize(mul_dir(xf.model_c0, xf.model_c1, xf.model_c2, local_hit.tangent));
                uint backface = 0u;
                if (dot(wn, ray_dir) > 0.0) {
                    wn = -wn;
                    backface = 1u;
                }
                wt = normalize(wt - wn * dot(wt, wn));
                best.t = world_t;
                best.normal = wn;
                best.tangent = wt;
                best.uv = local_hit.uv;
                best.material_idx = local_hit.material_idx;
                best.is_backface = backface;
                best.entity_idx = i;
            }
        }
    }
    if (best.entity_idx == 0xFFFFFFFFu) best.t = kInfT;
    return best;
}

struct EvaluatedSurface {
    float3 albedo;
    float3 normal;
    float3 emission;
    float metallic;
    float roughness;
    float ior;
    uint flags;
    float transmission;
};

EvaluatedSurface eval_surface(HitInfo hit, float3 hit_pos, PbrMaterial mat) {
    EvaluatedSurface s;
    s.albedo = max(mat.base_color.xyz, float3(0.0, 0.0, 0.0));
    s.metallic = saturate(mat.metallic);
    s.roughness = clamp(mat.roughness, 0.02, 1.0);
    s.emission = mat.emission.xyz * mat.emission.w;
    s.normal = hit.normal;
    s.ior = max(mat.ior, 1.0);
    s.flags = mat.flags;
    s.transmission = saturate(mat.transmission);
    if (mat.transmission_tex != kNoTex) s.transmission *= material_textures[NonUniformResourceIndex(mat.transmission_tex)].SampleLevel(material_sampler, hit.uv, 0.0).r;
    if (mat.emissive_tex != kNoTex) s.emission *= material_textures[NonUniformResourceIndex(mat.emissive_tex)].SampleLevel(material_sampler, hit.uv, 0.0).rgb;

    if (mat.flags == kMatFlagCheckered) {
        // Triplanar procedural checkerboard (adapted from reference/Ray-Tracing RayCommon.hlsl).
        float2 cp = hit_pos.xz;
        if (abs(hit.normal.x) > abs(hit.normal.y)) cp = hit_pos.zy;
        if (abs(hit.normal.z) > max(abs(hit.normal.x), abs(hit.normal.y))) cp = hit_pos.xy;
        float scale = mat.absorption.w > 0.01 ? mat.absorption.w : 1.5;
        float2 tile = floor(cp * scale);
        float2 parity = tile - 2.0 * floor(tile * 0.5);
        float3 alt_col = (mat.absorption.x + mat.absorption.y + mat.absorption.z) > 1e-4
                         ? max(mat.absorption.xyz, float3(0.0, 0.0, 0.0))
                         : (s.albedo * 0.35 + float3(0.02, 0.02, 0.025));
        s.albedo = (abs(parity.x - parity.y) < 0.5) ? s.albedo : alt_col;
    }

    if (mat.base_color_tex != kNoTex) {
        float4 tex = material_textures[NonUniformResourceIndex(mat.base_color_tex)].SampleLevel(material_sampler, hit.uv, 0.0);
        s.albedo *= tex.rgb;
    }
    if (mat.mr_tex != kNoTex) {
        float4 mr = material_textures[NonUniformResourceIndex(mat.mr_tex)].SampleLevel(material_sampler, hit.uv, 0.0);
        // glTF 2.0 metallicRoughnessTexture: G = roughness, B = metallic
        s.roughness = clamp(s.roughness * mr.g, 0.04, 1.0);
        s.metallic = saturate(s.metallic * mr.b);
    }
    if (mat.normal_tex != kNoTex) {
        float3 n_ts = material_textures[NonUniformResourceIndex(mat.normal_tex)].SampleLevel(material_sampler, hit.uv, 0.0).xyz * 2.0 - 1.0;
        n_ts.xy *= mat.normal_scale;
        float3 t = hit.tangent;
        float3 b = cross(hit.normal, t);
        if (dot(b, b) > 1e-6) {
            float3 perturbed = normalize(t * n_ts.x + normalize(b) * n_ts.y + hit.normal * max(n_ts.z, 0.1));
            if (dot(perturbed, hit.normal) > 0.0) s.normal = perturbed;
        }
    }
    if (mat.occlusion_tex != kNoTex) {
        float ao = material_textures[NonUniformResourceIndex(mat.occlusion_tex)].SampleLevel(material_sampler, hit.uv, 0.0).r;
        s.albedo *= lerp(1.0, ao, mat.occlusion_strength);
    }
    return s;
}

float3 trace_path(float3 origin, float3 dir, inout uint state, inout uint aabb_hits, inout uint tri_hits,
                  inout float4 primary_gbuf, bool capture_gbuf) {
    float3 throughput = float3(1.0, 1.0, 1.0);
    float3 radiance = float3(0.0, 0.0, 0.0);
    float3 primary_origin = origin;
    float3 primary_dir = dir;
    float primary_dist = kInfT;
    // Camera clip planes affect primary visibility only. Later bounces still
    // see geometry outside the camera frustum, as in the authoring renderer.
    float clip_cos = max(dot(dir, cam.forward.xyz), 1e-4);
    float primary_start = cam.near_plane / clip_cos;
    origin += dir * primary_start;

    for (uint bounce = 0; bounce < params.bounces_per_ray; ++bounce) {
        HitInfo hit = trace_scene(origin, dir, aabb_hits, tri_hits, state, bounce == 0u ? (cam.far_plane-cam.near_plane)/clip_cos : kInfT);
        if (hit.t >= kInfT) {
            radiance += throughput * sample_skybox(dir);
            break;
        }

        float3 hit_pos = origin + dir * hit.t;
        PbrMaterial mat = materials[hit.material_idx];
        EvaluatedSurface surf = eval_surface(hit, hit_pos, mat);
        if (bounce == 0u) {
            primary_dist = hit.t + primary_start;
            if (capture_gbuf) {
                float depth = hit.t + primary_start;
                float enc_depth = (hit.entity_idx == params.selected_entity_idx) ? -depth : depth;
                primary_gbuf = float4(surf.normal, enc_depth);
            }
        }

        radiance += throughput * surf.emission;
        float3 n = surf.normal;

        if (surf.flags == kMatFlagGlass || (surf.transmission > 0.0 && rand01(state) < surf.transmission)) {
            // Dielectric Glass with Beer-Lambert volumetric interior absorption + exact Fresnel + frosted scatter.
            if (hit.is_backface != 0u) {
                float3 absorb = max(mat.absorption.rgb, float3(0.0, 0.0, 0.0)) * max(mat.absorption.w, 0.0);
                throughput *= exp(-hit.t * absorb);
            }

            float ior_a = hit.is_backface != 0u ? surf.ior : 1.0;
            float ior_b = hit.is_backface != 0u ? 1.0 : surf.ior;
            float reflect_weight = calc_fresnel_dielectric(dir, n, ior_a, ior_b);
            float3 refl_dir = reflect(dir, n);
            float3 refr_dir = refract_dielectric(dir, n, ior_a, ior_b);

            float frost = saturate(surf.roughness * surf.roughness);
            if (frost > 1e-4) {
                float3 diff_hemi = sample_cosine_hemisphere(n, state);
                refl_dir = normalize(lerp(refl_dir, diff_hemi, frost));
                refr_dir = normalize(lerp(refr_dir, -diff_hemi, frost));
            }

            bool do_reflect = rand01(state) < reflect_weight;
            float3 next_dir = do_reflect ? refl_dir : refr_dir;
            if (!do_reflect) {
                throughput *= lerp(float3(1.0, 1.0, 1.0), max(surf.albedo, float3(0.05, 0.05, 0.05)), 0.12);
            }
            float offset_sign = dot(hit.normal, next_dir) >= 0.0 ? 1.0 : -1.0;
            origin = hit_pos + hit.normal * (offset_sign * 5e-4);
            dir = normalize(next_dir);
        } else {
            float3 v = -dir;
            float n_dot_v = max(dot(n, v), 1e-4);

            float f0_dielectric = pow((surf.ior - 1.0) / max(surf.ior + 1.0, 1e-3), 2.0);
            float3 f0 = lerp(float3(f0_dielectric, f0_dielectric, f0_dielectric), surf.albedo, surf.metallic);
            float3 fresnel = fresnel_schlick(n_dot_v, f0);

            float f_luma = dot(fresnel, float3(0.2126, 0.7152, 0.0722));
            float spec_prob = clamp(lerp(f_luma, 1.0, surf.metallic), 0.04, 0.96);

            float3 next_dir;
            if (rand01(state) < spec_prob) {
                float alpha = surf.roughness * surf.roughness;
                float3 h = sample_ggx_half(n, alpha, state);
                next_dir = reflect(-v, h);
                if (dot(next_dir, n) <= 0.0) {
                    next_dir = sample_cosine_hemisphere(n, state);
                }
                float h_dot_v = max(dot(h, v), 1e-4);
                float3 f_spec = fresnel_schlick(h_dot_v, f0);
                throughput *= min(f_spec / max(spec_prob, 0.08), float3(2.5, 2.5, 2.5));
            } else {
                next_dir = sample_cosine_hemisphere(n, state);
                float n_dot_l = max(dot(n, next_dir), 1e-4);
                float l_dot_v = dot(next_dir, v);
                float on = oren_nayar_factor(n_dot_l, n_dot_v, l_dot_v, surf.roughness);
                float3 kd = (1.0 - fresnel) * (1.0 - surf.metallic);
                throughput *= min((surf.albedo * kd * on) / max(1.0 - spec_prob, 0.08), float3(2.5, 2.5, 2.5));
            }

            origin = hit_pos + hit.normal * kSurfaceBias;
            dir = normalize(next_dir);
        }

        if (bounce >= 3u) {
            float p = clamp(max(max(throughput.r, throughput.g), throughput.b), 0.05, 0.95);
            if (rand01(state) > p) break;
            throughput /= p;
        }
    }

    if (primary_dist < kInfT) {
        apply_height_fog(primary_origin, primary_dir, primary_dist, radiance);
    }
    return min(radiance, float3(24.0, 24.0, 24.0));
}

[shader("compute")]
[numthreads(8, 4, 1)]
void compute_main(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= params.width || tid.y >= params.height) return;

    uint aabb_hits = 0;
    uint tri_hits = 0;
    float3 pixel_color = float3(0.0, 0.0, 0.0);
    float4 primary_gbuf = float4(0.0, 0.0, 0.0, 0.0);

    if (params.debug_mode >= 3u) {
        float ndc_x = ((float(tid.x) + 0.5) / float(params.width)) * 2.0 - 1.0;
        float ndc_y = 1.0 - ((float(tid.y) + 0.5) / float(params.height)) * 2.0;
        float3 dir = normalize(cam.right.xyz * (ndc_x * cam.aspect) + cam.up.xyz * ndc_y + cam.forward.xyz * cam.focal_length);
        uint alpha_state = init_rng(tid.xy, params.frame_seed, 0u);
        float clip_cos = max(dot(dir, cam.forward.xyz), 1e-4);
        float primary_start = cam.near_plane / clip_cos;
        HitInfo hit = trace_scene(cam.origin.xyz + dir * primary_start, dir, aabb_hits, tri_hits, alpha_state, (cam.far_plane-cam.near_plane)/clip_cos);
        if (hit.t < kInfT) {
            float3 hit_pos = cam.origin.xyz + dir * (hit.t+primary_start);
            EvaluatedSurface surf = eval_surface(hit, hit_pos, materials[hit.material_idx]);
            float depth = hit.t + primary_start;
            float enc_depth = (hit.entity_idx == params.selected_entity_idx) ? -depth : depth;
            primary_gbuf = float4(surf.normal, enc_depth);
            if (params.debug_mode == 3u) pixel_color = surf.normal * 0.5 + 0.5;
            else if (params.debug_mode == 4u) pixel_color = surf.albedo;
            else if (params.debug_mode == 5u) pixel_color = float3(saturate(length(surf.emission) * 0.25), surf.roughness, surf.metallic);
            else pixel_color = float3(1.0 / (1.0 + hit.t * 0.25), 1.0 / (1.0 + hit.t * 0.25), 1.0 / (1.0 + hit.t * 0.25));
        } else {
            pixel_color = params.debug_mode == 6u ? float3(0.0, 0.0, 0.0) : float3(0.04, 0.05, 0.07);
        }
        accum_image[tid.xy] = float4(pixel_color, 1.0);
        gbuf_image[tid.xy] = primary_gbuf;
        return;
    }

    uint spp = max(params.rays_per_pixel, 1u);
    for (uint s = 0; s < spp; ++s) {
        uint state = init_rng(tid.xy, params.frame_seed, s);
        uint halton_idx = ((params.frame_seed * spp + s) & 63u) + 1u;
        float jx = params.accumulate != 0 ? halton(halton_idx, 2u) : 0.5;
        float jy = params.accumulate != 0 ? halton(halton_idx, 3u) : 0.5;
        float ndc_x = ((float(tid.x) + jx) / float(params.width)) * 2.0 - 1.0;
        float ndc_y = 1.0 - ((float(tid.y) + jy) / float(params.height)) * 2.0;

        float3 dir = normalize(cam.right.xyz * (ndc_x * cam.aspect) + cam.up.xyz * ndc_y + cam.forward.xyz * cam.focal_length);
        float3 ray_origin = cam.origin.xyz;

        if (cam.aperture_radius > 1e-4) {
            float3 focal_point = ray_origin + dir * cam.focus_distance;
            float angle = 2.0 * kPi * rand01(state);
            float radius = cam.aperture_radius * sqrt(rand01(state));
            float3 lens_offset = (cam.right.xyz * cos(angle) + cam.up.xyz * sin(angle)) * radius;
            ray_origin += lens_offset;
            dir = normalize(focal_point - ray_origin);
        }

        pixel_color += trace_path(ray_origin, dir, state, aabb_hits, tri_hits, primary_gbuf, s == 0u);
    }

    if (params.debug_mode == 0u) {
        pixel_color /= float(spp);
    } else if (params.debug_mode == 1u) {
        pixel_color = intersections_to_rgb(aabb_hits / spp, params.aabb_cutoff);
    } else {
        pixel_color = intersections_to_rgb(tri_hits / spp, params.tri_cutoff);
    }

    if (params.accumulate != 0 && params.debug_mode == 0u && params.accumulated_frames > 0u) {
        float weight = 1.0 / float(params.accumulated_frames + 1u);
        float3 prev = accum_image[tid.xy].rgb;
        pixel_color = lerp(prev, pixel_color, weight);
    }
    accum_image[tid.xy] = float4(pixel_color, 1.0);
    gbuf_image[tid.xy] = primary_gbuf;
}
