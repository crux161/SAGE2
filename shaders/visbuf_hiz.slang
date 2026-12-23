// SPDX-License-Identifier: Apache-2.0
// M6 Reverse-Z Hi-Z Conservative Min-Depth Pyramid Builder (Vulkan 1.3+).

[[vk::binding(0, 0)]] Texture2D<float> hiz_src_tex;
[[vk::binding(1, 0)]] RWTexture2D<float> hiz_dst_tex;
[[vk::binding(2, 0)]] StructuredBuffer<uint> hiz_sw_depth;

struct HizPush {
    uint src_w;
    uint src_h;
    uint dst_w;
    uint dst_h;
    uint is_mip0; // 1 = combine hw_depth + sw_depth -> mip0; 0 = 2x2 conservative min downsample
};
[[vk::push_constant]] HizPush hiz_push;

[shader("compute")]
[numthreads(8, 8, 1)]
void hiz_build_main(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= hiz_push.dst_w || tid.y >= hiz_push.dst_h) return;
    if (hiz_push.is_mip0 != 0u) {
        float hw_z = hiz_src_tex.Load(int3(tid.x, tid.y, 0));
        uint sw_zu = hiz_sw_depth[tid.y * hiz_push.dst_w + tid.x];
        float sw_z = (sw_zu != 0u) ? asfloat(sw_zu) : 0.0;
        hiz_dst_tex[tid.xy] = max(hw_z, sw_z);
    } else {
        uint2 p = tid.xy * 2u;
        uint x0 = min(p.x, hiz_push.src_w - 1u);
        uint y0 = min(p.y, hiz_push.src_h - 1u);
        uint x1 = min(p.x + 1u, hiz_push.src_w - 1u);
        uint y1 = min(p.y + 1u, hiz_push.src_h - 1u);
        float d00 = hiz_src_tex.Load(int3(x0, y0, 0));
        float d10 = hiz_src_tex.Load(int3(x1, y0, 0));
        float d01 = hiz_src_tex.Load(int3(x0, y1, 0));
        float d11 = hiz_src_tex.Load(int3(x1, y1, 0));
        // Reverse-Z conservative occluder depth = minimum across 2x2 footprint.
        float z = min(min(d00, d10), min(d01, d11));
        // An odd source edge halves to floor(n/2): the last texel also owns the leftover row/column.
        bool ox = (hiz_push.src_w & 1u) != 0u && tid.x == hiz_push.dst_w - 1u;
        bool oy = (hiz_push.src_h & 1u) != 0u && tid.y == hiz_push.dst_h - 1u;
        uint x2 = min(p.x + 2u, hiz_push.src_w - 1u);
        uint y2 = min(p.y + 2u, hiz_push.src_h - 1u);
        if (ox) z = min(z, min(hiz_src_tex.Load(int3(x2, y0, 0)), hiz_src_tex.Load(int3(x2, y1, 0))));
        if (oy) z = min(z, min(hiz_src_tex.Load(int3(x0, y2, 0)), hiz_src_tex.Load(int3(x1, y2, 0))));
        if (ox && oy) z = min(z, hiz_src_tex.Load(int3(x2, y2, 0)));
        hiz_dst_tex[tid.xy] = z;
    }
}
