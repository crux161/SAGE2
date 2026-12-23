// Writes linear depth as a 16-bit number in red and green, so a capture can be measured.
#include "ReShade.fxh"
float4 Main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	const float d = floor(saturate(ReShade::GetLinearizedDepth(uv)) * 65535.0 + 0.5);
	return float4(floor(d / 256.0) / 255.0, (d - floor(d / 256.0) * 256.0) / 255.0, 0.5, 1.0);
}
technique DepthProbe { pass { VertexShader = PostProcessVS; PixelShader = Main; } }
