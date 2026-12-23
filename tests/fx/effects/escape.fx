#include "ReShade.fxh"
#include "../outside/secret.fxh"
float3 Main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return SECRET; }
technique Escape { pass { VertexShader = PostProcessVS; PixelShader = Main; } }
