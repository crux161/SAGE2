// SPDX-License-Identifier: Apache-2.0
// Copies the picture through sRGB views whatever the bit depth, as many older effects do.
#include "ReShade.fxh"
sampler Linear { Texture = ReShade::BackBufferTex; SRGBTexture = true; };
float4 Main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return tex2Dlod(Linear, float4(uv, 0, 0)); }
technique SrgbViews { pass { VertexShader = PostProcessVS; PixelShader = Main; SRGBWriteEnable = true; } }
