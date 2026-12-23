#include "ReShade.fxh"
texture Huge { Width = 60000; Height = 60000; Format = RGBA32F; };
sampler SHuge { Texture = Huge; };
float3 Fill(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return uv.xyx; }
float3 Main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return tex2D(SHuge, uv).rgb; }
technique Oversized
{
	pass { VertexShader = PostProcessVS; PixelShader = Fill; RenderTarget = Huge; }
	pass { VertexShader = PostProcessVS; PixelShader = Main; }
}
