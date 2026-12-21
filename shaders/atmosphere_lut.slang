// SPDX-License-Identifier: Apache-2.0
// Hillaire EGSR 2020 Physically-Based Atmosphere Compute LUTs (Slang -> SPIR-V 1.5 / Vulkan 1.3+).
// Adapted from reference/Geographical-Adventures with Rayleigh phase restored,
// full-sphere equirectangular Sky-View LUT for path-tracer IBL, and 3D frustum
// aerial-perspective froxel LUT.
//
// Entry points:
//   - transmittance_main : 256x64  2D Transmittance LUT (cos_zenith x altitude01)
//   - sky_main           : 256x128 2D Equirectangular HDR Sky-View LUT (for pathtrace.slang)
//   - aerial_main        : 32x32x32 3D Frustum Aerial-Perspective LUT (for postprocess.slang)

static const float kPi = 3.14159265359;
static const float kInvPi = 0.31830988618;
static const float kTwoPi = 6.28318530718;

struct AtmosphereParams {
    float4 sun_dir_intensity;   // xyz = normalized sun dir, w = sun_intensity
    float4 planet_atmo;         // x = planet_radius_km, y = atmosphere_thickness_km, z = camera_altitude_km, w = cos(sun_disc_radius)
    float4 medium_scales;       // x = rayleigh_scale, y = mie_scale, z = mie_g, w = ozone_scale
    float4 cam_right;           // xyz = right,   w = focal_length
    float4 cam_up;              // xyz = up,      w = aspect
    float4 cam_forward;         // xyz = forward, w = aerial_max_distance_km
    uint4 dims;                 // x = trans_w, y = trans_h, z = sky_w, w = sky_h
    uint4 aerial_dims;          // x = aerial_size, y = pad, z = pad, w = pad
};

[[vk::binding(0, 0)]] ConstantBuffer<AtmosphereParams> atmo;
[[vk::binding(1, 0)]] RWTexture2D<float4> transmittance_out;
[[vk::binding(2, 0)]] Texture2D<float4> transmittance_in;
[[vk::binding(3, 0)]] SamplerState linear_clamp_sampler;
[[vk::binding(4, 0)]] RWTexture2D<float4> sky_out;
[[vk::binding(5, 0)]] RWTexture3D<float4> aerial_out;

struct MediumSample {
    float3 rayleigh_scattering;
    float mie_scattering;
    float3 extinction;
};

MediumSample sample_medium(float altitude_km) {
    float thickness = max(atmo.planet_atmo.y, 1.0);
    float h01 = saturate(altitude_km / thickness);

    float rayleigh_density = exp(-h01 / 0.08);
    float mie_density = exp(-h01 / 0.012);
    float ozone_density = saturate(1.0 - abs(h01 - 0.25) / 0.15);

    float3 rayleigh_base = float3(5.802e-3, 13.558e-3, 33.1e-3);
    float mie_scat_base = 3.996e-3;
    float mie_abs_base = 4.40e-3;
    float3 ozone_abs_base = float3(0.650e-3, 1.881e-3, 0.085e-3);

    MediumSample m;
    m.rayleigh_scattering = rayleigh_base * (rayleigh_density * atmo.medium_scales.x);
    m.mie_scattering = mie_scat_base * (mie_density * atmo.medium_scales.y);
    float mie_ext = (mie_scat_base + mie_abs_base) * (mie_density * atmo.medium_scales.y);
    float3 ozone_ext = ozone_abs_base * (ozone_density * atmo.medium_scales.w);
    m.extinction = m.rayleigh_scattering + float3(mie_ext, mie_ext, mie_ext) + ozone_ext;
    return m;
}

float rayleigh_phase(float cos_theta) {
    return (3.0 / (16.0 * kPi)) * (1.0 + cos_theta * cos_theta);
}

float mie_phase(float cos_theta, float g) {
    float g2 = g * g;
    float num = (1.0 - g2) * (1.0 + cos_theta * cos_theta);
    float base = max(1.0 + g2 - 2.0 * g * cos_theta, 1e-5);
    float denom = (2.0 + g2) * pow(base, 1.5);
    return (3.0 / (8.0 * kPi)) * (num / denom);
}

// Returns (t_near clamped >= 0, segment_length) or (1e30, 0) on miss.
float2 ray_sphere_origin(float3 origin, float3 dir, float radius) {
    float b = dot(origin, dir);
    float c = dot(origin, origin) - radius * radius;
    float disc = b * b - c;
    if (disc <= 0.0) return float2(1e30, 0.0);
    float s = sqrt(disc);
    float t0 = -b - s;
    float t1 = -b + s;
    if (t1 < 0.0) return float2(1e30, 0.0);
    float near_t = max(0.0, t0);
    return float2(near_t, max(0.0, t1 - near_t));
}

float ray_intersect_sphere_nearest(float3 origin, float3 dir, float radius) {
    float b = dot(origin, dir);
    float c = dot(origin, origin) - radius * radius;
    if (c > 0.0 && b > 0.0) return -1.0;
    float disc = b * b - c;
    if (disc < 0.0) return -1.0;
    float s = sqrt(disc);
    if (disc > b * b) return -b + s;
    return -b - s;
}

float3 sample_transmittance_lut(float3 pos_km, float3 dir) {
    float r = length(pos_km);
    float h = r - atmo.planet_atmo.x;
    float h01 = saturate(h / max(atmo.planet_atmo.y, 1.0));
    float cos_z = dot(pos_km / max(r, 1e-4), dir);
    float u = saturate(0.5 - 0.5 * cos_z);
    return transmittance_in.SampleLevel(linear_clamp_sampler, float2(u, h01), 0.0).rgb;
}

struct ScatterResult {
    float3 luminance;
    float3 transmittance;
};

ScatterResult march_atmosphere(float3 start_km, float3 dir, float ray_len, int steps, bool check_earth_shadow) {
    ScatterResult res;
    res.luminance = float3(0.0, 0.0, 0.0);
    res.transmittance = float3(1.0, 1.0, 1.0);
    if (ray_len <= 1e-5) return res;

    float3 sun_dir = atmo.sun_dir_intensity.xyz;
    float sun_intensity = atmo.sun_dir_intensity.w;
    float planet_r = atmo.planet_atmo.x;
    float ds = ray_len / float(steps);
    float cos_theta = dot(dir, sun_dir);
    float ph_r = rayleigh_phase(cos_theta);
    float ph_m = mie_phase(cos_theta, atmo.medium_scales.z);

    for (int i = 0; i < steps; ++i) {
        float3 p = start_km + dir * ((float(i) + 0.5) * ds);
        float h = length(p) - planet_r;
        MediumSample med = sample_medium(h);
        float3 sample_t = exp(-med.extinction * ds);

        float3 sun_t = sample_transmittance_lut(p, sun_dir);
        if (check_earth_shadow && ray_intersect_sphere_nearest(p, sun_dir, planet_r) > 0.0) {
            sun_t = float3(0.0, 0.0, 0.0);
        }

        float3 scatter = (med.rayleigh_scattering * ph_r + float3(med.mie_scattering, med.mie_scattering, med.mie_scattering) * ph_m)
                       * sun_t * sun_intensity;
        float3 integ = (scatter - scatter * sample_t) / max(med.extinction, float3(1e-6, 1e-6, 1e-6));
        res.luminance += integ * res.transmittance;
        res.transmittance *= sample_t;
    }
    return res;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void transmittance_main(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= atmo.dims.x || tid.y >= atmo.dims.y) return;

    float u = float(tid.x) / max(float(atmo.dims.x - 1u), 1.0);
    float v = float(tid.y) / max(float(atmo.dims.y - 1u), 1.0);
    float planet_r = atmo.planet_atmo.x;
    float thickness = atmo.planet_atmo.y;
    float atmo_r = planet_r + thickness;

    float3 origin = float3(0.0, planet_r + thickness * v, 0.0);
    float cos_z = 1.0 - 2.0 * u;
    float sin_z = sqrt(max(0.0, 1.0 - cos_z * cos_z));
    float3 dir = float3(sin_z, cos_z, 0.0);

    float2 hit = ray_sphere_origin(origin, dir, atmo_r);
    float3 optical_depth = float3(0.0, 0.0, 0.0);
    const int kSteps = 40;
    if (hit.y > 0.0) {
        float ds = hit.y / float(kSteps);
        for (int i = 0; i < kSteps; ++i) {
            float3 p = origin + dir * ((float(i) + 0.5) * ds);
            float h = length(p) - planet_r;
            MediumSample med = sample_medium(h);
            optical_depth += med.extinction * ds;
        }
    }
    float3 tr = exp(-optical_depth);
    transmittance_out[tid.xy] = float4(tr, 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void sky_main(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= atmo.dims.z || tid.y >= atmo.dims.w) return;

    // Exact inverse of pathtrace.slang sample_skybox equirectangular mapping:
    //   u = 0.5 + atan2(dir.z, dir.x) / (2*pi),  v = 0.5 - asin(dir.y) / pi
    float u = (float(tid.x) + 0.5) / float(atmo.dims.z);
    float v = (float(tid.y) + 0.5) / float(atmo.dims.w);
    float phi = (u - 0.5) * kTwoPi;
    float theta = (0.5 - v) * kPi;
    float ct = cos(theta);
    float3 dir = normalize(float3(ct * cos(phi), sin(theta), ct * sin(phi)));

    float planet_r = atmo.planet_atmo.x;
    float atmo_r = planet_r + atmo.planet_atmo.y;
    float3 origin = float3(0.0, planet_r + max(atmo.planet_atmo.z, 0.001), 0.0);

    float2 atmo_hit = ray_sphere_origin(origin, dir, atmo_r);
    float planet_t = ray_intersect_sphere_nearest(origin, dir, planet_r);
    bool hit_ground = (planet_t > 0.0 && planet_t < atmo_hit.x + atmo_hit.y);
    float ray_len = hit_ground ? max(0.0, planet_t - atmo_hit.x) : atmo_hit.y;

    ScatterResult sc = march_atmosphere(origin + dir * atmo_hit.x, dir, ray_len, 32, true);
    float3 col = sc.luminance;

    float3 sun_dir = atmo.sun_dir_intensity.xyz;
    float sun_intensity = atmo.sun_dir_intensity.w;
    if (hit_ground) {
        float3 gp = origin + dir * planet_t;
        float3 gn = normalize(gp);
        float n_dot_l = max(dot(gn, sun_dir), 0.0);
        float3 sun_t = n_dot_l > 0.0 ? sample_transmittance_lut(gp + gn * 0.01, sun_dir) : float3(0.0, 0.0, 0.0);
        float3 ground_albedo = float3(0.18, 0.19, 0.20);
        col += sc.transmittance * ground_albedo * sun_t * (n_dot_l * sun_intensity * kInvPi);
    } else {
        float cos_angle = dot(dir, sun_dir);
        float cos_disc = atmo.planet_atmo.w;
        if (cos_angle > cos_disc) {
            float edge = saturate((cos_angle - cos_disc) / max(1.0 - cos_disc, 1e-6));
            float disc = edge * edge * (3.0 - 2.0 * edge);
            col += sc.transmittance * (disc * sun_intensity * 25.0);
        }
    }

    sky_out[tid.xy] = float4(max(col, float3(0.0, 0.0, 0.0)), 1.0);
}

[shader("compute")]
[numthreads(4, 4, 4)]
void aerial_main(uint3 tid : SV_DispatchThreadID) {
    uint sz = atmo.aerial_dims.x;
    if (tid.x >= sz || tid.y >= sz || tid.z >= sz) return;

    float2 uv = (float2(tid.xy) + 0.5) / float(sz);
    float depth_t = (float(tid.z) + 0.5) / float(sz);
    float ndc_x = uv.x * 2.0 - 1.0;
    float ndc_y = 1.0 - uv.y * 2.0;
    float3 dir = normalize(atmo.cam_right.xyz * (ndc_x * atmo.cam_up.w)
                         + atmo.cam_up.xyz * ndc_y
                         + atmo.cam_forward.xyz * atmo.cam_right.w);

    float planet_r = atmo.planet_atmo.x;
    float atmo_r = planet_r + atmo.planet_atmo.y;
    float3 origin = float3(0.0, planet_r + max(atmo.planet_atmo.z, 0.001), 0.0);

    float2 atmo_hit = ray_sphere_origin(origin, dir, atmo_r);
    float target_km = depth_t * max(atmo.cam_forward.w, 0.1);
    float ray_len = min(atmo_hit.y, target_km);

    ScatterResult sc = march_atmosphere(origin + dir * atmo_hit.x, dir, ray_len, 16, false);
    float avg_t = (sc.transmittance.r + sc.transmittance.g + sc.transmittance.b) * (1.0 / 3.0);
    aerial_out[tid] = float4(max(sc.luminance, float3(0.0, 0.0, 0.0)), saturate(avg_t));
}
