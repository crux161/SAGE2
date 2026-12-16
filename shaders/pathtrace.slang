// SPDX-License-Identifier: Apache-2.0
// SAGE2 M1 Look-Dev Compute Path Tracer (Slang -> SPIR-V 1.5 / Vulkan 1.3+).
// Architecture inspired by Laura's PathTracing.comp (SAH 32-byte linear BVH,
// progressive accumulation, equirectangular HDR skybox, spectral AABB/triangle
// heatmaps), upgraded with physically-based GGX + Fresnel + Oren-Nayar rough
// diffuse BSDF (adapted from legacy SAGE sage_material.c), smooth normals,
// precomputed inverse transforms, and per-instance world AABB culling.

static const float kPi = 3.14159265359;
static const float kInvPi = 0.31830988618;
static const float kInvTwoPi = 0.15915494309;
static const float kInfT = 1e30;
static const float kSurfaceBias = 1e-4;

struct BvhNode {
    float3 bmin;
    uint left_or_first;
    float3 bmax;
    uint tri_count;
};

struct GpuTriangle {
    float4 v0;
    float4 v1;
    float4 v2;
    float4 n0;
    float4 n1;
    float4 n2;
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
    float4 emission; // xyz = color, w = strength
    float metallic;
    float roughness;
    float ior;
    float pad0;
};

struct CameraParams {
    float4 right;
    float4 up;
    float4 forward;
    float4 origin;
    float focal_length;
    float aperture_radius;
    float focus_distance;
    float aspect;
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

float intersect_aabb(float3 origin, float3 inv_dir, float3 bmin, float3 bmax, float ray_t_max) {
    float3 t1 = (bmin - origin) * inv_dir;
    float3 t2 = (bmax - origin) * inv_dir;
    float3 tmin = min(t1, t2);
    float3 tmax = max(t1, t2);
    float t_near = max(max(tmin.x, tmin.y), tmin.z);
    float t_far = min(min(tmax.x, tmax.y), tmax.z);
    return (t_far >= t_near && t_near < ray_t_max && t_far > 0.0) ? max(t_near, 0.0) : kInfT;
}

struct HitInfo {
    float t;
    float3 normal;
    uint material_idx;
};

void traverse_bvh(float3 origin, float3 dir, EntityEntry ent, inout HitInfo local_hit,
                  inout uint aabb_hits, inout uint tri_hits) {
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
                if (abs(det) < 1e-7) continue;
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
                    local_hit.t = t;
                    local_hit.normal = normalize(tri.n0.xyz * w + tri.n1.xyz * u + tri.n2.xyz * v);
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

HitInfo trace_scene(float3 ray_origin, float3 ray_dir, inout uint aabb_hits, inout uint tri_hits) {
    HitInfo best;
    best.t = kInfT;
    best.normal = float3(0.0, 1.0, 0.0);
    best.material_idx = 0;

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
        local_hit.material_idx = ent.material_idx;

        traverse_bvh(local_origin, local_dir, ent, local_hit, aabb_hits, tri_hits);

        if (local_hit.t < kInfT) {
            float3 hit_local = local_origin + local_dir * local_hit.t;
            float3 hit_world = mul_point(xf.model_c0, xf.model_c1, xf.model_c2, xf.model_c3, hit_local);
            float world_t = length(hit_world - ray_origin);
            if (world_t < best.t) {
                float3 wn = normalize(mul_inv_transpose(xf.inv_c0, xf.inv_c1, xf.inv_c2, local_hit.normal));
                if (dot(wn, ray_dir) > 0.0) wn = -wn;
                best.t = world_t;
                best.normal = wn;
                best.material_idx = local_hit.material_idx;
            }
        }
    }
    return best;
}

float3 trace_path(float3 origin, float3 dir, inout uint state, inout uint aabb_hits, inout uint tri_hits) {
    float3 throughput = float3(1.0, 1.0, 1.0);
    float3 radiance = float3(0.0, 0.0, 0.0);

    for (uint bounce = 0; bounce < params.bounces_per_ray; ++bounce) {
        HitInfo hit = trace_scene(origin, dir, aabb_hits, tri_hits);
        if (hit.t >= kInfT) {
            radiance += throughput * sample_skybox(dir);
            break;
        }

        PbrMaterial mat = materials[hit.material_idx];
        radiance += throughput * (mat.emission.xyz * mat.emission.w);

        float3 hit_pos = origin + dir * hit.t;
        float3 n = hit.normal;
        float3 v = -dir;
        float n_dot_v = max(dot(n, v), 1e-4);

        float roughness = clamp(mat.roughness, 0.04, 1.0);
        float metallic = saturate(mat.metallic);
        float3 albedo = max(mat.base_color.xyz, float3(0.0, 0.0, 0.0));
        float f0_dielectric = pow((mat.ior - 1.0) / max(mat.ior + 1.0, 1e-3), 2.0);
        float3 f0 = lerp(float3(f0_dielectric, f0_dielectric, f0_dielectric), albedo, metallic);
        float3 fresnel = fresnel_schlick(n_dot_v, f0);

        // Energy-conserving lobe selection weighted by Fresnel + metallic; avoids
        // extreme 1/p firefly amplification on rough dielectrics.
        float f_luma = dot(fresnel, float3(0.2126, 0.7152, 0.0722));
        float spec_prob = clamp(lerp(f_luma, 1.0, metallic), 0.04, 0.96);

        float3 next_dir;
        if (rand01(state) < spec_prob) {
            // GGX microfacet specular reflection (with grazing roughness preservation).
            float alpha = roughness * roughness;
            float3 h = sample_ggx_half(n, alpha, state);
            next_dir = reflect(-v, h);
            if (dot(next_dir, n) <= 0.0) {
                next_dir = sample_cosine_hemisphere(n, state);
            }
            float h_dot_v = max(dot(h, v), 1e-4);
            float3 f_spec = fresnel_schlick(h_dot_v, f0);
            throughput *= min(f_spec / max(spec_prob, 0.08), float3(2.5, 2.5, 2.5));
        } else {
            // Oren-Nayar modulated rough diffuse reflection.
            next_dir = sample_cosine_hemisphere(n, state);
            float n_dot_l = max(dot(n, next_dir), 1e-4);
            float l_dot_v = dot(next_dir, v);
            float on = oren_nayar_factor(n_dot_l, n_dot_v, l_dot_v, roughness);
            float3 kd = (1.0 - fresnel) * (1.0 - metallic);
            throughput *= min((albedo * kd * on) / max(1.0 - spec_prob, 0.08), float3(2.5, 2.5, 2.5));
        }

        origin = hit_pos + n * kSurfaceBias;
        dir = normalize(next_dir);

        // Russian roulette termination after bounce 2.
        if (bounce >= 2u) {
            float p = clamp(max(max(throughput.r, throughput.g), throughput.b), 0.05, 0.95);
            if (rand01(state) > p) break;
            throughput /= p;
        }
    }

    // Gentle firefly clamp to keep progressive accumulation clean.
    return min(radiance, float3(24.0, 24.0, 24.0));
}

[shader("compute")]
[numthreads(8, 4, 1)]
void compute_main(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= params.width || tid.y >= params.height) return;

    uint aabb_hits = 0;
    uint tri_hits = 0;
    float3 pixel_color = float3(0.0, 0.0, 0.0);

    if (params.debug_mode >= 3u) {
        // Primary-ray G-buffer / Look-Dev diagnostic views.
        float ndc_x = ((float(tid.x) + 0.5) / float(params.width)) * 2.0 - 1.0;
        float ndc_y = 1.0 - ((float(tid.y) + 0.5) / float(params.height)) * 2.0;
        float3 dir = normalize(cam.right.xyz * (ndc_x * cam.aspect) + cam.up.xyz * ndc_y + cam.forward.xyz * cam.focal_length);
        HitInfo hit = trace_scene(cam.origin.xyz, dir, aabb_hits, tri_hits);
        if (hit.t < kInfT) {
            PbrMaterial mat = materials[hit.material_idx];
            if (params.debug_mode == 3u) pixel_color = hit.normal * 0.5 + 0.5;
            else if (params.debug_mode == 4u) pixel_color = mat.base_color.xyz;
            else if (params.debug_mode == 5u) pixel_color = float3(saturate(mat.emission.w * 0.25), mat.roughness, mat.metallic);
            else pixel_color = float3(1.0 / (1.0 + hit.t * 0.25), 1.0 / (1.0 + hit.t * 0.25), 1.0 / (1.0 + hit.t * 0.25));
        } else {
            pixel_color = params.debug_mode == 6u ? float3(0.0, 0.0, 0.0) : float3(0.04, 0.05, 0.07);
        }
        accum_image[tid.xy] = float4(pixel_color, 1.0);
        return;
    }

    uint spp = max(params.rays_per_pixel, 1u);
    for (uint s = 0; s < spp; ++s) {
        uint state = init_rng(tid.xy, params.frame_seed, s);
        float jx = params.accumulate != 0 ? rand01(state) : 0.5;
        float jy = params.accumulate != 0 ? rand01(state) : 0.5;
        float ndc_x = ((float(tid.x) + jx) / float(params.width)) * 2.0 - 1.0;
        float ndc_y = 1.0 - ((float(tid.y) + jy) / float(params.height)) * 2.0;

        float3 dir = normalize(cam.right.xyz * (ndc_x * cam.aspect) + cam.up.xyz * ndc_y + cam.forward.xyz * cam.focal_length);
        float3 ray_origin = cam.origin.xyz;

        // Thin-lens depth-of-field when aperture_radius > 0 (adapted from legacy SAGE physical lens).
        if (cam.aperture_radius > 1e-4) {
            float3 focal_point = ray_origin + dir * cam.focus_distance;
            float angle = 2.0 * kPi * rand01(state);
            float radius = cam.aperture_radius * sqrt(rand01(state));
            float3 lens_offset = (cam.right.xyz * cos(angle) + cam.up.xyz * sin(angle)) * radius;
            ray_origin += lens_offset;
            dir = normalize(focal_point - ray_origin);
        }

        pixel_color += trace_path(ray_origin, dir, state, aabb_hits, tri_hits);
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
}
