// SPDX-License-Identifier: Apache-2.0
// Fullscreen HDR -> Filmic Tonemapping (AgX / ACES / Reinhard / Linear) +
// M3 crisp analytical 3D Transform Gizmo overlay (Translate / Rotate / Scale,
// inspired by reference/anthrax-ai). Uses VK_KHR_dynamic_rendering.

struct PresentPush {
    float exposure_ev;
    uint tonemap_mode;
    uint debug_mode;
    uint apply_srgb;
    float dither_strength;
    uint frame_index;
    uint grade;       // 0 = untouched output
    uint fx_stage;    // 0 = tonemap, gizmo and encode; 1 = tonemap only; 2 = gizmo over the finished effects image; 3 = the same, image still sRGB-encoded
    float4 gain_sat;  // rgb gain, saturation
    float4 lift_con;  // rgb lift, contrast
    float4 cubes0;    // how much of each biome's colour cube: coast, forest, mountain, city
    float4 cubes1;    // islands
};

struct GizmoOverlay {
    float4 cam_right;    // xyz = right,   w = focal_length
    float4 cam_up;       // xyz = up,      w = aspect
    float4 cam_forward;  // xyz = forward, w = gizmo_length
    float4 cam_origin;   // xyz = origin,  w = pad
    float4 pivot;        // xyz = pivot,   w = pad
    uint mode;           // 0=none, 1=translate, 2=rotate, 3=scale
    uint hovered_axis;   // 0=none, 1=X, 2=Y, 3=Z
    uint active_axis;    // 0=none, 1=X, 2=Y, 3=Z
    uint pad0;
};

[[vk::push_constant]] ConstantBuffer<PresentPush> push;
[[vk::binding(0, 0)]] Texture2D<float4> hdr_image;
[[vk::binding(1, 0)]] SamplerState linear_sampler;
[[vk::binding(2, 0)]] ConstantBuffer<GizmoOverlay> gizmo;
[[vk::binding(3, 0)]] Texture3D<float4> color_cubes; // five cubes of 32^3 stacked along z


struct VsOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

[shader("vertex")]
VsOut vertex_main(uint vid : SV_VertexID) {
    VsOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.uv = uv;
    o.pos = float4(uv * 2.0 - 1.0, 0.5, 1.0);
    return o;
}

float3 tonemap_agx(float3 x) {
    x = max(x, float3(0.0, 0.0, 0.0));
    float3 v = float3(
        0.842479062253094 * x.x + 0.0784335999999992 * x.y + 0.0792237451477643 * x.z,
        0.0423282422610123 * x.x + 0.878468636469772 * x.y + 0.0791661274605434 * x.z,
        0.0423756549057051 * x.x + 0.0784336 * x.y + 0.879142973793104 * x.z
    );
    const float min_ev = -12.47393;
    const float max_ev = 4.026069;
    float3 lv = saturate((log2(max(v, float3(1e-10, 1e-10, 1e-10))) - min_ev) / (max_ev - min_ev));
    float3 lv2 = lv * lv;
    float3 lv4 = lv2 * lv2;
    float3 sig = 15.5 * lv4 * lv2 - 40.14 * lv4 * lv + 31.96 * lv4 - 6.868 * lv2 * lv + 0.4298 * lv2 + 0.1191 * lv - 0.00232;
    float3 out_c = float3(
        1.19687900512017 * sig.x - 0.0980208811401368 * sig.y - 0.0990297440797205 * sig.z,
        -0.0528968517574562 * sig.x + 1.15190312990417 * sig.y - 0.0989611768448433 * sig.z,
        -0.0529716355144438 * sig.x - 0.0980434501171241 * sig.y + 1.15107367264116 * sig.z
    );
    float3 srgb_out = saturate(out_c);
    return pow(max(srgb_out, float3(1e-6, 1e-6, 1e-6)), float3(2.2, 2.2, 2.2));
}

float3 tonemap_aces(float3 x) {
    x = max(x, float3(0.0, 0.0, 0.0));
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float3 tonemap_reinhard(float3 x) {
    x = max(x, float3(0.0, 0.0, 0.0));
    return x / (1.0 + x);
}

float3 linear_to_srgb(float3 c) {
    c = saturate(c);
    float3 lo = c * 12.92;
    float3 hi = 1.055 * pow(max(c, float3(1e-6, 1e-6, 1e-6)), float3(1.0 / 2.4, 1.0 / 2.4, 1.0 / 2.4)) - 0.055;
    return select(c <= 0.0031308, lo, hi);
}

float3 srgb_to_linear(float3 c) {
    return select(c <= 0.04045, c / 12.92, pow((max(c, float3(0.04045, 0.04045, 0.04045)) + 0.055) / 1.055, float3(2.4, 2.4, 2.4)));
}

// Exact symmetric triangular PDF mapping from uniform u in [0, 1] to [-1, 1] (mean 0).
float remap_noise_triangular(float u) {
    u = saturate(u);
    return (u < 0.5) ? (sqrt(2.0 * u) - 1.0) : (1.0 - sqrt(2.0 * (1.0 - u)));
}

// Jimenez Interleaved Gradient Noise (high-frequency blue-noise spatial spectrum).
float interleaved_gradient_noise(float2 px) {
    return frac(52.9829189 * frac(dot(px, float2(0.06711056, 0.00583715))));
}

float3 apply_triangular_dither(float3 col, float2 pixel_pos, float strength) {
    if (strength <= 1e-4) return col;
    float n0 = remap_noise_triangular(interleaved_gradient_noise(pixel_pos));
    float n1 = remap_noise_triangular(interleaved_gradient_noise(pixel_pos + float2(17.0, 31.0)));
    float n2 = remap_noise_triangular(interleaved_gradient_noise(pixel_pos + float2(43.0, 11.0)));
    return saturate(col + float3(n0, n1, n2) * (strength / 255.0));
}

// Ray-sphere intersection returning nearest positive t or 1e20.
float hit_sphere(float3 ro, float3 rd, float3 center, float radius, out float3 out_n) {
    float3 oc = ro - center;
    float b = dot(oc, rd);
    float c = dot(oc, oc) - radius * radius;
    float disc = b * b - c;
    if (disc < 0.0) { out_n = float3(0.0, 1.0, 0.0); return 1e20; }
    float t = -b - sqrt(disc);
    if (t <= 0.0) { out_n = float3(0.0, 1.0, 0.0); return 1e20; }
    out_n = normalize(ro + rd * t - center);
    return t;
}

// Ray-box intersection returning nearest positive t or 1e20.
float hit_box(float3 ro, float3 rd, float3 bmin, float3 bmax, out float3 out_n) {
    float3 inv = float3(
        abs(rd.x) > 1e-6 ? 1.0 / rd.x : 1e6,
        abs(rd.y) > 1e-6 ? 1.0 / rd.y : 1e6,
        abs(rd.z) > 1e-6 ? 1.0 / rd.z : 1e6
    );
    float3 t0 = (bmin - ro) * inv;
    float3 t1 = (bmax - ro) * inv;
    float3 tmin = min(t0, t1);
    float3 tmax = max(t0, t1);
    float tn = max(max(tmin.x, tmin.y), tmin.z);
    float tf = min(min(tmax.x, tmax.y), tmax.z);
    if (tf < tn || tn <= 0.0) { out_n = float3(0.0, 1.0, 0.0); return 1e20; }
    float3 p = ro + rd * tn - 0.5 * (bmin + bmax);
    float3 hs = 0.5 * (bmax - bmin);
    float3 d = abs(p / max(hs, float3(1e-5, 1e-5, 1e-5)));
    if (d.x > d.y && d.x > d.z) out_n = float3(p.x > 0.0 ? 1.0 : -1.0, 0.0, 0.0);
    else if (d.y > d.z) out_n = float3(0.0, p.y > 0.0 ? 1.0 : -1.0, 0.0);
    else out_n = float3(0.0, 0.0, p.z > 0.0 ? 1.0 : -1.0);
    return tn;
}

// Closest ray approach to finite 3D segment [a, b] with variable radius (cylinder or cone).
float hit_axis_shaft(float3 ro, float3 rd, float3 a, float3 b, float r0, float r1, out float3 out_n) {
    float3 ba = b - a;
    float ba_len = length(ba);
    float3 ax = ba / max(ba_len, 1e-6);
    float3 w0 = ro - a;
    float d_dot_a = dot(rd, ax);
    float denom = max(1.0 - d_dot_a * d_dot_a, 1e-5);
    float t_ray = (dot(w0, ax) * d_dot_a - dot(w0, rd)) / denom;
    t_ray = max(t_ray, 0.0);
    float s = clamp(dot(ro + rd * t_ray - a, ax), 0.0, ba_len);
    float3 on_seg = a + ax * s;
    float3 on_ray = ro + rd * t_ray;
    float frac = s / max(ba_len, 1e-6);
    float rad = lerp(r0, r1, frac);
    float3 diff = on_ray - on_seg;
    float dist = length(diff);
    if (dist > rad || t_ray <= 0.0) { out_n = float3(0.0, 1.0, 0.0); return 1e20; }
    out_n = dist > 1e-5 ? normalize(diff) : -rd;
    return t_ray - sqrt(max(0.0, rad * rad - dist * dist));
}

float3 axis_color(uint axis_id, uint hovered, uint active) {
    if (axis_id == active) return float3(1.0, 0.90, 0.20);
    if (axis_id == hovered) return float3(1.0, 0.80, 0.25);
    if (axis_id == 1u) return float3(0.95, 0.14, 0.14); // X red (linear)
    if (axis_id == 2u) return float3(0.10, 0.84, 0.22); // Y green (linear)
    if (axis_id == 3u) return float3(0.12, 0.42, 0.98); // Z blue (linear)
    return float3(0.92, 0.93, 0.95);                    // Center white
}

void eval_gizmo_overlay(float2 uv, inout float3 color) {
    if (gizmo.mode == 0u || gizmo.cam_forward.w <= 1e-4) return;
    float ndc_x = uv.x * 2.0 - 1.0;
    float ndc_y = 1.0 - uv.y * 2.0;
    float3 ro = gizmo.cam_origin.xyz;
    float3 rd = normalize(gizmo.cam_right.xyz * (ndc_x * gizmo.cam_up.w)
                        + gizmo.cam_up.xyz * ndc_y
                        + gizmo.cam_forward.xyz * gizmo.cam_right.w);
    float3 p = gizmo.pivot.xyz;
    float L = gizmo.cam_forward.w;

    float best_t = 1e20;
    uint best_axis = 0u;
    float3 best_n = float3(0.0, 1.0, 0.0);
    float3 n_tmp;

    // Center pivot cap
    float tc = hit_sphere(ro, rd, p, L * 0.095, n_tmp);
    if (tc < best_t) { best_t = tc; best_axis = 4u; best_n = n_tmp; }

    float3 axes[3] = { float3(1.0, 0.0, 0.0), float3(0.0, 1.0, 0.0), float3(0.0, 0.0, 1.0) };

    if (gizmo.mode == 1u || gizmo.mode == 3u) {
        for (uint k = 0u; k < 3u; ++k) {
            float3 a = p + axes[k] * (L * 0.10);
            float3 b = p + axes[k] * (L * 0.92);
            float t_shaft = hit_axis_shaft(ro, rd, a, b, L * 0.032, L * 0.032, n_tmp);
            if (t_shaft < best_t) { best_t = t_shaft; best_axis = k + 1u; best_n = n_tmp; }

            if (gizmo.mode == 1u) {
                // Translate arrowhead cone
                float3 tip_a = p + axes[k] * (L * 0.90);
                float3 tip_b = p + axes[k] * (L * 1.24);
                float t_cone = hit_axis_shaft(ro, rd, tip_a, tip_b, L * 0.088, L * 0.004, n_tmp);
                if (t_cone < best_t) { best_t = t_cone; best_axis = k + 1u; best_n = n_tmp; }
            } else {
                // Scale cube cap
                float3 c = p + axes[k] * (L * 1.02);
                float hs = L * 0.085;
                float t_box = hit_box(ro, rd, c - float3(hs, hs, hs), c + float3(hs, hs, hs), n_tmp);
                if (t_box < best_t) { best_t = t_box; best_axis = k + 1u; best_n = n_tmp; }
            }
        }
    } else if (gizmo.mode == 2u) {
        // Rotate: 3 orthogonal 3D rings
        float ring_r = L * 0.88;
        float thick = L * 0.055;
        for (uint k = 0u; k < 3u; ++k) {
            float denom = dot(rd, axes[k]);
            if (abs(denom) < 1e-4) continue;
            float t_pl = dot(p - ro, axes[k]) / denom;
            if (t_pl <= 0.0 || t_pl >= best_t) continue;
            float3 hp = ro + rd * t_pl;
            float r = length(hp - p);
            if (abs(r - ring_r) <= thick) {
                best_t = t_pl;
                best_axis = k + 1u;
                best_n = normalize((hp - p) + axes[k] * (denom < 0.0 ? 0.5 : -0.5));
            }
        }
    }

    if (best_axis != 0u) {
        float3 base = axis_color(best_axis, gizmo.hovered_axis, gizmo.active_axis);
        float3 key_dir = normalize(gizmo.cam_right.xyz * 0.4 + gizmo.cam_up.xyz * 0.7 - gizmo.cam_forward.xyz * 0.6);
        float shade = 0.68 + 0.32 * saturate(dot(best_n, key_dir) * 0.5 + 0.5);
        color = saturate(base * shade);
    }
}

// Encoded sRGB in and out. Texel centres are 0 and 1, so filtering never reaches the next cube.
float3 apply_cubes(float3 color) {
    const float3 at = saturate(color) * 31.0 + 0.5;
    float3 graded = 0.0;
    for (uint b = 0u; b < 5u; ++b) {
        const float share = b < 4u ? push.cubes0[b] : push.cubes1.x;
        if (share > 0.002) graded += share * color_cubes.SampleLevel(linear_sampler, float3(at.xy / 32.0, (at.z + 32.0 * b) / 160.0), 0.0).rgb;
        else graded += share * color;
    }
    return graded;
}

[shader("fragment")]
float4 fragment_main(VsOut input) : SV_Target0 {
    float3 color = hdr_image.SampleLevel(linear_sampler, input.uv, 0.0).rgb;
    if (push.fx_stage == 3u) color = srgb_to_linear(color);
    if (push.fx_stage >= 2u) {
    } else if (push.debug_mode == 0u) {
        color *= exp2(push.exposure_ev);
        if (push.grade != 0u) {
            color = color * push.gain_sat.rgb + push.lift_con.rgb;
            color = max(lerp(dot(color, float3(0.2126, 0.7152, 0.0722)), color, push.gain_sat.w), 0.0);
            color = 0.18 * pow(color / 0.18, push.lift_con.w);
        }
        if (push.tonemap_mode == 0u) color = tonemap_agx(color);
        else if (push.tonemap_mode == 1u) color = tonemap_aces(color);
        else if (push.tonemap_mode == 2u) color = tonemap_reinhard(color);
        else color = saturate(color);
        if (push.grade != 0u) color = srgb_to_linear(apply_cubes(linear_to_srgb(color)));
    } else {
        color = saturate(color);
    }
    if (push.fx_stage != 1u) eval_gizmo_overlay(input.uv, color);
    const bool dither = push.debug_mode == 0u && push.fx_stage != 2u && push.dither_strength > 1e-4;
    // One 8-bit step is a step of encoded values: an sRGB target would amplify linear noise in the darks
    // and leave too little in a bright sky.
    const bool through_encoded = dither && push.apply_srgb == 0u && (push.grade != 0u || push.fx_stage == 3u);
    if (push.apply_srgb != 0u || through_encoded) color = linear_to_srgb(color);
    if (dither) color = apply_triangular_dither(color, input.pos.xy, push.dither_strength);
    if (through_encoded) color = srgb_to_linear(color);
    return float4(color, 1.0);
}
