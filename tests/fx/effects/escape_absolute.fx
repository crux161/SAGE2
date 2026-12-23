#include "ReShade.fxh"
#include "/etc/hosts"
float3 Main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return 1; }
technique Escape { pass { VertexShader = PostProcessVS; PixelShader = Main; } }
