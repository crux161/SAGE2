#include "ReShade.fxh"
float3 Main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	return undeclared_value * uv.x;
}
technique Broken { pass { VertexShader = PostProcessVS; PixelShader = Main; } }
