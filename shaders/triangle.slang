// SPDX-License-Identifier: Apache-2.0
struct PushData { float2 offset; float depth; uint textureIndex; float4 tint; float2 scale; float2 padding; };
[[vk::push_constant]] ConstantBuffer<PushData> draw;
[[vk::binding(0, 0)]] Texture2D<float4> textures[];
[[vk::binding(1, 0)]] SamplerState textureSampler;
struct VertexIn {
    [[vk::location(0)]] float2 position : POSITION;
    [[vk::location(1)]] float3 color : COLOR0;
    [[vk::location(2)]] float2 uv : TEXCOORD0;
};
struct VertexOut {
    float4 position : SV_Position;
    float3 color : COLOR0;
    float2 uv : TEXCOORD0;
};
[shader("vertex")]
VertexOut vertex_main(VertexIn input) {
    VertexOut output;
    output.position = float4(input.position * draw.scale + draw.offset, draw.depth, 1.0);
    output.color = input.color;
    output.uv = input.uv;
    return output;
}
[shader("fragment")]
float4 fragment_main(VertexOut input) : SV_Target {
    return float4(input.color, 1.0) * draw.tint *
        textures[NonUniformResourceIndex(draw.textureIndex)].Sample(textureSampler, input.uv);
}
