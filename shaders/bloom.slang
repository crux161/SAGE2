// SPDX-License-Identifier: Apache-2.0
// M9 bloom. A lens spreads a little of every bright light over the picture around it. A share of the light above
// the knee is taken out of its own pixel, blurred through a stack of ever smaller pictures, and added again, so
// the picture as a whole gets no brighter. Runs on light, after the temporal resolve and before exposure and tone mapping.

struct BloomPush {
    int2 from;       // size of what is read
    int2 to;         // size of what is written
    float exposure;  // what the display will multiply by; the knee counts in those units
    float knee;
    float share;     // of the light above the knee, 0 to 1
    float spread;    // weight of the next smaller picture, 0 to 1
};
[[vk::push_constant]] BloomPush push;
[[vk::binding(0, 0)]] [format("rgba32f")] RWTexture2D<float4> picture;
[[vk::binding(1, 0)]] Texture2D<float4> smaller_or_larger;
[[vk::binding(2, 0)]] [format("rgba16f")] RWTexture2D<float4> level;
[[vk::binding(3, 0)]] SamplerState smooth_clamp;

static const float kBrightest = 60.0; // exposed; a lone fiercer pixel keeps the rest to itself and cannot flash

// The part of c above the knee. It starts softly, half a knee early.
float3 bright(float3 c) {
    if (!all(isfinite(c))) return 0.0;
    c = max(c, 0.0);
    float l = dot(c, float3(0.2126, 0.7152, 0.0722)) * push.exposure, half_knee = push.knee * 0.5;
    float s = clamp(l - half_knee, 0.0, push.knee);
    float over = max(l - push.knee, s * s / (2.0 * push.knee));
    return l > half_knee ? c * (min(over, kBrightest) / l) : 0.0;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void bloom_take_main(uint3 id : SV_DispatchThreadID) {
    int2 p = int2(id.xy);
    if (any(p >= push.to)) return;
    float3 sum = 0.0;
    for (int y = -1; y <= 2; ++y)
        for (int x = -1; x <= 2; ++x) {
            float w = (x == 0 || x == 1 ? 3.0 : 1.0) * (y == 0 || y == 1 ? 3.0 : 1.0);
            sum += bright(picture[clamp(p * 2 + int2(x, y), int2(0, 0), push.from - 1)].rgb) * w;
        }
    level[p] = float4(sum * (1.0 / 64.0), 1.0);
}

float3 at(float2 uv) { return smaller_or_larger.SampleLevel(smooth_clamp, uv, 0.0).rgb; }

// Thirteen taps, five overlapping boxes: small lights neither blink nor turn into squares as they move.
[shader("compute")]
[numthreads(8, 8, 1)]
void bloom_shrink_main(uint3 id : SV_DispatchThreadID) {
    int2 p = int2(id.xy);
    if (any(p >= push.to)) return;
    float2 uv = (float2(p) + 0.5) / float2(push.to), t = 1.0 / float2(push.from);
    float3 c = at(uv) * 0.125;
    c += (at(uv + t * float2(-1, -1)) + at(uv + t * float2(1, -1)) + at(uv + t * float2(-1, 1)) + at(uv + t * float2(1, 1))) * 0.125;
    c += (at(uv + t * float2(-2, 0)) + at(uv + t * float2(2, 0)) + at(uv + t * float2(0, -2)) + at(uv + t * float2(0, 2))) * 0.0625;
    c += (at(uv + t * float2(-2, -2)) + at(uv + t * float2(2, -2)) + at(uv + t * float2(-2, 2)) + at(uv + t * float2(2, 2))) * 0.03125;
    level[p] = float4(c, 1.0);
}

float3 tent(float2 uv) {
    float2 t = 1.0 / float2(push.from);
    float3 c = at(uv) * 4.0;
    c += (at(uv + t * float2(-1, 0)) + at(uv + t * float2(1, 0)) + at(uv + t * float2(0, -1)) + at(uv + t * float2(0, 1))) * 2.0;
    c += at(uv + t * float2(-1, -1)) + at(uv + t * float2(1, -1)) + at(uv + t * float2(-1, 1)) + at(uv + t * float2(1, 1));
    return c * (1.0 / 16.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void bloom_grow_main(uint3 id : SV_DispatchThreadID) {
    int2 p = int2(id.xy);
    if (any(p >= push.to)) return;
    level[p] = float4(lerp(level[p].rgb, tent((float2(p) + 0.5) / float2(push.to)), push.spread), 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void bloom_give_main(uint3 id : SV_DispatchThreadID) {
    int2 p = int2(id.xy);
    if (any(p >= push.to)) return;
    float4 c = picture[p];
    float3 glow = tent((float2(p) + 0.5) / float2(push.to));
    c.rgb = max(c.rgb + (glow - bright(c.rgb)) * push.share, 0.0);
    picture[p] = c;
}
