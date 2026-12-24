// SPDX-License-Identifier: Apache-2.0
// Contrast-adaptive sharpening. Each pixel gets a negative cross kernel whose strength falls to
// zero where the neighbourhood already spans the display range, so edges do not ring or clip.
#include "ReShade.fxh"
#include "SAGE_Linear.fxh"
#include "ReShadeUI.fxh"

namespace SageSharpen
{
	uniform float Strength < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Strength"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01;
		ui_tooltip = "Blend towards the sharpened image.";
	> = 0.55;
	uniform float Bite < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Bite"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01;
		ui_tooltip = "Kernel weight in low-contrast areas.";
	> = 0.35;
	uniform float DistanceFade < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Distance fade"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01;
		ui_tooltip = "Relax sharpening towards the far plane, so haze and sky stay smooth.";
	> = 0.6;

	sampler Linear { Texture = ReShade::BackBufferTex; SAGE_LINEAR_READ MagFilter = POINT; MinFilter = POINT; };

	float3 Main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		const float2 px = ReShade::PixelSize;
		const float3 c = SageLinear::Decode(tex2Dlod(Linear, float4(uv, 0, 0)).rgb);
		const float3 n = SageLinear::Decode(tex2Dlod(Linear, float4(uv - float2(0, px.y), 0, 0)).rgb);
		const float3 s = SageLinear::Decode(tex2Dlod(Linear, float4(uv + float2(0, px.y), 0, 0)).rgb);
		const float3 w = SageLinear::Decode(tex2Dlod(Linear, float4(uv - float2(px.x, 0), 0, 0)).rgb);
		const float3 e = SageLinear::Decode(tex2Dlod(Linear, float4(uv + float2(px.x, 0), 0, 0)).rgb);

		const float3 lo = min(c, min(min(n, s), min(w, e)));
		const float3 hi = max(c, max(max(n, s), max(w, e)));
		// Headroom to black and white relative to the local peak: 1 in flat midtones, 0 at a clipped edge.
		const float3 room = sqrt(saturate(min(lo, 1.0 - hi) / max(hi, 1e-4)));
		const float fade = lerp(1.0, 1.0 - saturate(ReShade::GetLinearizedDepth(uv) * 4.0), DistanceFade);
		// Green carries most of the detail; one weight for all channels avoids colour fringes.
		const float k = -room.g * lerp(0.10, 0.20, Bite);
		const float3 sharp = (c + (n + s + w + e) * k) / (1.0 + 4.0 * k);
		return SageLinear::Encode(lerp(c, clamp(sharp, lo * 0.5, hi * 1.5), Strength * fade));
	}

	technique SAGE_Sharpen < ui_label = "SAGE Sharpen"; ui_tooltip = "Contrast-adaptive sharpening without halos."; >
	{
		pass
		{
			VertexShader = PostProcessVS;
			PixelShader = Main;
			SAGE_LINEAR_WRITE
		}
	}
}
