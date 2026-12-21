// SPDX-License-Identifier: Apache-2.0
// SAGE2 Instanced 2D SDF Overlay (SebVis-inspired) & Resolution-Independent GPU
// Quadratic Bezier Vector Text Renderer (SebText-inspired) in Slang -> SPIR-V 1.5.
//
// Improvements over reference implementations:
//   - Zero vertex buffer: generates unit quad per instance from SV_VertexID / SV_InstanceID
//   - Fixes Draw.shader clip bounds scalar-vs-vec2 typo and zero-length line distance bug
//   - Uses Jacobian length(float2(ddx, ddy)) for rotation/scale-invariant text AA
//   - Uses precomputed per-curve [min_y, max_y] bounds for fast scanline culling

struct OverlayPush {
    float viewport_width;
    float viewport_height;
    uint apply_srgb;
    uint pad0;
};

struct OverlayShape {
    uint type;          // 0 = rect, 1 = circle, 2 = ring, 3 = line
    float param0;       // rect: corner_radius_px; ring/line: thickness_px
    float param1;       // optional AA feather override (0 = 1px)
    uint flags;
    float2 a;           // center_px or line start_px
    float2 b;           // half_extents_px, (radius, radius), or line end_px
    float4 color;       // RGBA
    float4 clip_minmax; // min_x, min_y, max_x, max_y (all 0 = unclipped)
};

struct QuadBezier {
    float2 p0;
    float2 p1;
    float2 p2;
    float min_y;
    float max_y;
};

struct GlyphInstance {
    float2 pos;        // screen top-left px
    float2 size;       // screen width, height px
    float2 glyph_size; // EM width, height
    uint curve_offset;
    uint curve_count;
    float4 color;
};

[[vk::push_constant]] ConstantBuffer<OverlayPush> ov;
[[vk::binding(0, 0)]] StructuredBuffer<OverlayShape> shapes;
[[vk::binding(1, 0)]] StructuredBuffer<GlyphInstance> glyphs;
[[vk::binding(2, 0)]] StructuredBuffer<QuadBezier> curves;

static const float2 kQuadCorners[6] = {
    float2(0.0, 0.0), float2(1.0, 0.0), float2(1.0, 1.0),
    float2(0.0, 0.0), float2(1.0, 1.0), float2(0.0, 1.0)
};

float2 px_to_ndc(float2 px) {
    float nx = (px.x / max(ov.viewport_width, 1.0)) * 2.0 - 1.0;
    float ny = (px.y / max(ov.viewport_height, 1.0)) * 2.0 - 1.0;
    return float2(nx, ny);
}

float3 maybe_srgb(float3 c) {
    if (ov.apply_srgb == 0u) return c;
    c = saturate(c);
    float3 lo = c * 12.92;
    float3 hi = 1.055 * pow(max(c, float3(1e-6, 1e-6, 1e-6)), float3(1.0 / 2.4, 1.0 / 2.4, 1.0 / 2.4)) - 0.055;
    return select(c <= 0.0031308, lo, hi);
}

// =========================================================================
// Pass A: Instanced 2D SDF Overlay Shapes (Rect, Circle, Ring, AA Line)
// =========================================================================

struct SdfVsOut {
    float4 clip_pos : SV_Position;
    float2 px_pos : TEXCOORD0;
    nointerpolation uint shape_idx : TEXCOORD1;
};

[shader("vertex")]
SdfVsOut sdf_vertex_main(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    OverlayShape s = shapes[iid];
    float2 corner = kQuadCorners[vid % 6u];
    float pad = max(2.0, s.param1 > 0.0 ? s.param1 * 2.0 : 2.0);

    float2 bmin = float2(0.0, 0.0);
    float2 bmax = float2(0.0, 0.0);
    if (s.type == 0u) {
        // Rounded rect: center=a, half_extents=b
        bmin = s.a - s.b - float2(pad, pad);
        bmax = s.a + s.b + float2(pad, pad);
    } else if (s.type == 1u || s.type == 2u) {
        // Circle or Ring: center=a, radius=b.x (+ half thickness for ring)
        float r = s.b.x + (s.type == 2u ? s.param0 * 0.5 : 0.0) + pad;
        bmin = s.a - float2(r, r);
        bmax = s.a + float2(r, r);
    } else {
        // Line segment from a to b with radius = param0 * 0.5
        float r = max(s.param0 * 0.5, 0.5) + pad;
        bmin = min(s.a, s.b) - float2(r, r);
        bmax = max(s.a, s.b) + float2(r, r);
    }

    float2 px = lerp(bmin, bmax, corner);
    SdfVsOut o;
    o.clip_pos = float4(px_to_ndc(px), 0.5, 1.0);
    o.px_pos = px;
    o.shape_idx = iid;
    return o;
}

float sd_rounded_box(float2 p, float2 half_ext, float radius) {
    float r = clamp(radius, 0.0, min(half_ext.x, half_ext.y));
    float2 q = abs(p) - (half_ext - float2(r, r));
    return length(max(q, float2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - r;
}

float sd_segment(float2 p, float2 a, float2 b) {
    float2 ab = b - a;
    float len2 = dot(ab, ab);
    if (len2 <= 1e-8) return length(p - a);
    float t = saturate(dot(p - a, ab) / len2);
    return length(p - (a + ab * t));
}

[shader("fragment")]
float4 sdf_fragment_main(SdfVsOut input) : SV_Target0 {
    OverlayShape s = shapes[input.shape_idx];
    float2 p = input.px_pos;

    bool has_clip = (s.clip_minmax.z > s.clip_minmax.x) && (s.clip_minmax.w > s.clip_minmax.y);
    if (has_clip) {
        if (p.x < s.clip_minmax.x || p.x > s.clip_minmax.z ||
            p.y < s.clip_minmax.y || p.y > s.clip_minmax.w) {
            discard;
        }
    }

    float d = 1e6;
    if (s.type == 0u) {
        d = sd_rounded_box(p - s.a, s.b, s.param0);
    } else if (s.type == 1u) {
        d = length(p - s.a) - s.b.x;
    } else if (s.type == 2u) {
        d = abs(length(p - s.a) - s.b.x) - max(s.param0 * 0.5, 0.5);
    } else {
        d = sd_segment(p, s.a, s.b) - max(s.param0 * 0.5, 0.5);
    }

    float aa = s.param1 > 0.0 ? s.param1 : 1.0;
    float cov = saturate(0.5 - d / aa);
    float alpha = cov * s.color.a;
    if (alpha <= 1e-4) discard;
    return float4(maybe_srgb(s.color.rgb), alpha);
}

// =========================================================================
// Pass B: Resolution-Independent GPU Quadratic Bezier Vector Text (SebText)
// =========================================================================

struct TextVsOut {
    float4 clip_pos : SV_Position;
    float2 local_em : TEXCOORD0;
    nointerpolation uint glyph_idx : TEXCOORD1;
};

[shader("vertex")]
TextVsOut text_vertex_main(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    GlyphInstance g = glyphs[iid];
    float2 corner = kQuadCorners[vid % 6u];
    float2 px = g.pos + g.size * corner;

    // TrueType Y points UP while screen pixels point DOWN -> flip Y into glyph EM space
    float2 local_uv = float2(corner.x, 1.0 - corner.y);
    TextVsOut o;
    o.clip_pos = float4(px_to_ndc(px), 0.5, 1.0);
    o.local_em = (local_uv - 0.5) * g.glyph_size;
    o.glyph_idx = iid;
    return o;
}

float2 solve_quadratic_roots(float a, float b, float c) {
    float2 roots = float2(-99999.0, -99999.0);
    if (abs(a) < 1e-5) {
        if (abs(b) > 1e-7) roots.x = -c / b;
    } else {
        float disc = b * b - 4.0 * a * c;
        if (disc > -1e-5) {
            float s = sqrt(max(0.0, disc));
            roots.x = (-b + s) / (2.0 * a);
            roots.y = (-b - s) / (2.0 * a);
        }
    }
    return roots;
}

float horizontal_coverage(float2 sample_pos, uint curve_offset, uint curve_count, float inv_pixel_em) {
    float coverage = 0.0;
    for (uint i = 0u; i < curve_count; ++i) {
        QuadBezier q = curves[curve_offset + i];
        if (sample_pos.y < q.min_y - 1e-5 || sample_pos.y > q.max_y + 1e-5) continue;

        float2 p0 = q.p0 - sample_pos;
        float2 p1 = q.p1 - sample_pos;
        float2 p2 = q.p2 - sample_pos;

        bool downward = (p0.y > 0.0) || (p2.y < 0.0);
        if (downward) {
            if ((p0.y < 0.0 && p2.y <= 0.0) || (p0.y > 0.0 && p2.y >= 0.0)) continue;
        } else {
            if ((p0.y <= 0.0 && p2.y < 0.0) || (p0.y >= 0.0 && p2.y > 0.0)) continue;
        }

        float2 a = p0 - 2.0 * p1 + p2;
        float2 b = 2.0 * (p1 - p0);
        float2 roots = solve_quadratic_roots(a.y, b.y, p0.y);

        float sign = downward ? 1.0 : -1.0;
        if (roots.x >= -1e-4 && roots.x <= 1.0001) {
            float t0 = saturate(roots.x);
            float ix0 = a.x * t0 * t0 + b.x * t0 + p0.x;
            coverage += saturate(0.5 + ix0 * inv_pixel_em) * sign;
        }
        if (roots.y >= -1e-4 && roots.y <= 1.0001) {
            float t1 = saturate(roots.y);
            float ix1 = a.x * t1 * t1 + b.x * t1 + p0.x;
            coverage += saturate(0.5 + ix1 * inv_pixel_em) * sign;
        }
    }
    return saturate(coverage);
}

[shader("fragment")]
float4 text_fragment_main(TextVsOut input) : SV_Target0 {
    GlyphInstance g = glyphs[input.glyph_idx];
    // Rotation/scale-invariant pixel footprint in glyph EM space
    float pixel_em = max(length(float2(ddx(input.local_em.x), ddy(input.local_em.x))), 1e-5);
    float inv_pixel_em = 1.0 / pixel_em;

    float alpha_sum = 0.0;
    for (int yo = -1; yo <= 1; ++yo) {
        float2 sp = input.local_em + float2(0.0, float(yo) * (pixel_em / 3.0));
        alpha_sum += horizontal_coverage(sp, g.curve_offset, g.curve_count, inv_pixel_em);
    }
    float alpha = (alpha_sum * (1.0 / 3.0)) * g.color.a;
    if (alpha <= 1e-4) discard;
    return float4(maybe_srgb(g.color.rgb), alpha);
}
