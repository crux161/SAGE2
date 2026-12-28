// SPDX-License-Identifier: Apache-2.0
// Composites pages of the ground's virtual texture: 128 x 128 texels and a border of two for filtering.
#define SAGE2_WORLD_SET
#include "world_common.slangh"
float detail_fade(float texel_m, float feature_m) { return saturate(feature_m / max(texel_m * 2.0, 1e-4) - 0.5); }
#define ROCK_RELIEF 0.0
#include "terrain_material.slangh"

struct GroundPage {
    float2 corner; // of texel (0, 0), border included, from the render origin
    float  texel;  // metres
    uint   place;  // in the atlas, in texels: x | y << 16
    uint   first;  // finest surface level to read
    uint   pad0, pad1, pad2;
};
[[vk::binding(0, 0)]] StructuredBuffer<GroundPage> pages;
[[vk::binding(1, 0)]] RWTexture2D<float4> out_color;
[[vk::binding(2, 0)]] RWTexture2D<float2> out_tilt;

[shader("compute")]
[numthreads(12, 12, 1)]
void ground_page_main(uint3 tid : SV_DispatchThreadID) {
    GroundPage page = pages[tid.z];
    float2 xz = page.corner + (float2(tid.xy) + 0.5) * page.texel;
    float height;
    if (!surf_height(xz, page.first, height)) height = 0.0;
    // Pixels use pages where the ground is nearly level. Steeper texels are kept from turning into cliff or masonry.
    float3 n = surf_normal(xz, page.first);
    float2 lean = n.xz / max(n.y, 0.05);
    float steep = length(lean);
    n = normalize(float3(lean * min(1.0, 0.48 / max(steep, 1e-4)), 1.0).xzy);
    Surface s = terrain_material(float3(xz.x, height, xz.y), n, page.texel, page.first, false);
    uint2 at = uint2(page.place & 0xFFFFu, page.place >> 16) + tid.xy;
    out_color[at] = float4(sqrt(saturate(s.albedo)), s.rough);
    out_tilt[at] = s.n.xz / max(s.n.y, 0.05) - n.xz / n.y;
}
