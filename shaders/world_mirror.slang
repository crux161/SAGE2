// SPDX-License-Identifier: Apache-2.0
// M9 calm water: light on the mirrored view that world_geometry.slang has drawn. Simpler than the light of the picture
// itself: the sun through its cascades, clouds and mountains, the sky, and the haze between the water and what it mirrors.
#define SAGE2_WORLD_SET
#include "world_pass.slangh"

[[vk::binding(0, 0)]] ConstantBuffer<VisBufUniforms> ubo;
[[vk::binding(1, 0)]] ConstantBuffer<WorldPass> wp;
[[vk::binding(2, 0)]] Texture2D<float4> mirror_color;
[[vk::binding(3, 0)]] Texture2D<float4> mirror_normal;
[[vk::binding(4, 0)]] Texture2D<float> mirror_depth;
[[vk::binding(5, 0)]] Texture2D<float4> clear_sky;
[[vk::binding(6, 0)]] SamplerState clamped;
[[vk::binding(7, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> out_light;
[[vk::binding(8, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> out_distance;

static const float kPi = 3.14159265359;
float detail_fade(float view_z, float feature_m) { // as in the G-buffer, for this picture's larger pixels
    return saturate(feature_m * ubo.cam_pos_fov.w * ubo.screen_params.y * 0.125 / max(view_z, 0.1) - 0.5);
}
#define ROCK_RELIEF 0.8
#include "terrain_material.slangh"

float sun_on(float3 p, float3 n, out float known) { // as in world_spray.slang
    known = 0.0;
    for (uint c = 0u; c < 3u; ++c) {
        float texel = c == 0u ? ws.csm.x : c == 1u ? ws.csm.y : ws.csm.z;
        float4 h = float4(p + n * texel * 1.8, 1.0);
        float3 q = float3(dot(wp.csm_vp_r[c][0], h), dot(wp.csm_vp_r[c][1], h), dot(wp.csm_vp_r[c][2], h));
        float edge = max(abs(q.x), abs(q.y));
        if (edge > 0.98 || q.z <= 0.0 || q.z >= 1.0) continue;
        float4 g = csm_map.GatherRed(csm_sampler, float3(q.xy * 0.5 + 0.5, float(c)));
        known = c == 2u ? saturate((0.98 - edge) * 8.0) : 1.0;
        return dot(step(g, q.z + texel * length(wp.csm_vp_r[c][2].xyz) * 1.6), 0.25);
    }
    return 1.0;
}
float3 dome(float3 d) {
    d = normalize(float3(d.x, max(d.y, 0.015), d.z));
    return ws.cloud_layer.w < 0.5 ? min(clear_sky.SampleLevel(clamped, sky_place(d), 0.0).rgb, 6.0) : cloudy_dome.SampleLevel(clamped, sky_place(d), 0.0).rgb;
}
float3 sky_on(float3 n, float3 l, float sunlit) { // sky_irradiance() in lighting_eval.slang
    float3 up = (dome(float3(n.x, 0.9 + n.y, n.z)) * 0.40 + dome(float3(0.12, 1.0, 0.09)) * 0.22 + dome(float3(n.x + 0.01, 0.22, n.z)) * 0.22 + dome(float3(-n.x, 0.22, -n.z + 0.01)) * 0.16) * kPi;
    float3 ground = float3(0.17, 0.165, 0.135) * (ws.sun_color.rgb * (max(l.y, 0.0) * sunlit) + up) * 0.75;
    return lerp(ground, up, 0.5 + 0.5 * n.y);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void mirror_shade_main(uint3 id : SV_DispatchThreadID) {
    uint2 size; out_light.GetDimensions(size.x, size.y);
    if (any(id.xy >= size)) return;
    float z = mirror_depth.Load(int3(id.xy, 0));
    if (z <= 0.0) { out_light[id.xy] = 0.0; out_distance[id.xy] = 0.0; return; }
    // The ray of the picture through this place meets the turned over world there.
    float2 ndc = ((float2(id.xy) + 0.5) / float2(size) * 2.0 - 1.0) / kMirrorGuard;
    float view_z = ubo.proj_r[2].w / (z + ubo.proj_r[2].z);
    float3 ray = ubo.view_r[0].xyz * ((ndc.x + ubo.proj_r[0].z) / ubo.proj_r[0].x) + ubo.view_r[1].xyz * ((ndc.y + ubo.proj_r[1].z) / ubo.proj_r[1].y) - ubo.view_r[2].xyz;
    float3 eye = ubo.cam_pos_fov.xyz, p = mirrored(eye + ray * view_z, wp.mirror.x), from = mirrored(eye, wp.mirror.x);
    float3 way = p - from, l = normalize(wp.sun_dir.xyz);
    float distance = length(way);
    way /= max(distance, 1e-3);

    float4 color = mirror_color.Load(int3(id.xy, 0)), tilt = mirror_normal.Load(int3(id.xy, 0));
    float3 albedo = color.rgb * color.rgb, n = normalize(tilt.xyz * 2.0 - 1.0);
    uint kind = uint(color.a * 255.0 + 0.5);
    bool leaf = kind == 4u;
    if (kind == 2u || kind == 3u) { // the ground, or that of a floating island
        Surface g = terrain_material(p, n, distance, distance > 170.0 ? 1u : 0u, kind == 3u);
        albedo = g.albedo; n = g.n;
    } else if (kind == 5u) albedo = rock_color(p, distance, albedo, ROCK_RELIEF, n);
    albedo *= 1.0 - (leaf ? 0.0 : 0.42) * smoothstep(0.30, 0.05, p.y - wp.mirror.x); // what the water has wetted
    if (n.y > 0.3) { // snow that the weather has left, as in world_marks()
        float snow = field_marks(fields, field_marks_map, field_marks_sampler, p.xz).y;
        albedo = lerp(albedo, float3(0.80, 0.835, 0.885), smoothstep(leaf ? 0.15 : 0.35, 0.80, n.y) * smoothstep(0.0, 0.035, snow) * (leaf ? 0.65 : 1.0));
    }
    float known, sunlit = cloud_shadow(p, l), ndl = dot(n, l), vis = 1.0;
    if (ndl > 0.0 || leaf) {
        vis = lerp(1.0, sun_on(p, leaf ? l : n, known), known);
        if (vis > 0.0) vis *= terrain_shadow(p + n * (0.5 + distance * 0.002), l, known > 0.5 ? 45.0 : 10.0);
    }
    float3 sun = ws.sun_color.rgb * (vis * sunlit);
    float3 light = sun * max(ndl, 0.0) + sky_on(n, l, sunlit) * (wp.mirror.w * 0.92);
    if (leaf) light += float3(1.15, 1.10, 0.55) * sun * (saturate(0.4 - ndl * 0.6) * (0.35 + 0.65 * pow(saturate(dot(way, l)), 3.0)) * 0.65); // through thin leaves
    float3 c = albedo * light * (1.0 / kPi) + albedo * kFlame * (tilt.w * kMirrorGlow);
    // Haze from the water to here; the picture adds what lies before the water.
    float above = max(p.y - wp.mirror.x, 0.0), dry = distance * saturate(above / max(p.y - from.y, 1e-3));
    if (ws.fog.x > 0.0 && dry > 0.0) {
        float3 behind = cloud_grey(clear_sky.SampleLevel(clamped, sky_place(normalize(float3(way.x, max(way.y, 0.0) + 0.03, way.z))), 0.0).rgb, ws.cloud_shadow.w);
        float left = exp(-fog_depth(wp.mirror.x, way.y, dry));
        c = c * left + (min(behind, 6.0) + ws.sun_color.rgb * (0.02 * ws.cloud_layer.z) * pow(saturate(dot(way, l)), 8.0)) * (1.0 - left);
    }
    out_light[id.xy] = float4(min(max(c, 0.0), 24.0), 1.0);
    out_distance[id.xy] = distance;
}
