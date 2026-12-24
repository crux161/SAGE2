// SPDX-License-Identifier: Apache-2.0
// Cinematic grade without a lookup table: white balance, lift/gamma/gain, a filmic contrast
// curve that holds middle grey, split toning and vibrance. All in linear light.
#include "ReShade.fxh"
#include "SAGE_Linear.fxh"
#include "ReShadeUI.fxh"

namespace SageGrade
{
	uniform float Temperature < __UNIFORM_SLIDER_FLOAT1
		ui_category = "White balance"; ui_label = "Temperature"; ui_min = -1.0; ui_max = 1.0; ui_step = 0.01; > = 0.04;
	uniform float Tint < __UNIFORM_SLIDER_FLOAT1
		ui_category = "White balance"; ui_label = "Tint"; ui_min = -1.0; ui_max = 1.0; ui_step = 0.01; > = 0.0;
	uniform float3 Lift < __UNIFORM_COLOR_FLOAT3
		ui_category = "Tone"; ui_label = "Lift"; ui_tooltip = "0.5 grey is neutral."; > = float3(0.5, 0.5, 0.5);
	uniform float3 Gamma < __UNIFORM_COLOR_FLOAT3
		ui_category = "Tone"; ui_label = "Gamma"; ui_tooltip = "0.5 grey is neutral."; > = float3(0.5, 0.5, 0.5);
	uniform float3 Gain < __UNIFORM_COLOR_FLOAT3
		ui_category = "Tone"; ui_label = "Gain"; ui_tooltip = "0.5 grey is neutral."; > = float3(0.5, 0.5, 0.5);
	uniform float Contrast < __UNIFORM_SLIDER_FLOAT1
		ui_category = "Tone"; ui_label = "Contrast"; ui_min = 0.5; ui_max = 1.8; ui_step = 0.01; > = 1.10;
	uniform float3 ShadowTone < __UNIFORM_COLOR_FLOAT3
		ui_category = "Split toning"; ui_label = "Shadows"; > = float3(0.36, 0.52, 0.62);
	uniform float3 HighlightTone < __UNIFORM_COLOR_FLOAT3
		ui_category = "Split toning"; ui_label = "Highlights"; > = float3(0.60, 0.52, 0.40);
	uniform float ToneAmount < __UNIFORM_SLIDER_FLOAT1
		ui_category = "Split toning"; ui_label = "Amount"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.22;
	uniform float Saturation < __UNIFORM_SLIDER_FLOAT1
		ui_category = "Colour"; ui_label = "Saturation"; ui_min = 0.0; ui_max = 2.0; ui_step = 0.01; > = 1.0;
	uniform float Vibrance < __UNIFORM_SLIDER_FLOAT1
		ui_category = "Colour"; ui_label = "Vibrance"; ui_min = -1.0; ui_max = 1.0; ui_step = 0.01;
		ui_tooltip = "Saturates muted colours first."; > = 0.14;

	sampler Linear { Texture = ReShade::BackBufferTex; SAGE_LINEAR_READ };

	float Luminance(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

	float3 Main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		float3 c = SageLinear::Decode(tex2Dlod(Linear, float4(uv, 0, 0)).rgb);

		float3 balance = exp2(float3(Temperature * 0.45, Tint * -0.25, Temperature * -0.45));
		c *= balance / Luminance(balance);

		// Lift/gamma/gain on a perceptual axis, neutral at 0.5
		float3 g = pow(max(c, 0.0), 1.0 / 2.2);
		g = g * exp2((Gain - 0.5) * 1.5) + (Lift - 0.5) * 0.35 * (1.0 - saturate(g));
		g = pow(max(g, 0.0), exp2((0.5 - Gamma) * 1.5));
		c = pow(g, 2.2);

		// A rational curve through (0,0), middle grey and (1,1): contrast is its slope at grey in log space.
		const float grey = 0.18;
		const float y = max(Luminance(c), 1e-5);
		const float x = pow(y / grey, Contrast);
		const float white = pow(1.0 / grey, Contrast);
		const float shoulder = (1.0 - grey) / grey;
		const float toned = x / (x + shoulder) * (white + shoulder) / white;
		const float neutral = (y / grey) / (y / grey + shoulder) * (1.0 / grey + shoulder) * grey;
		c *= toned / max(neutral, 1e-5);

		const float tone = saturate(sqrt(saturate(Luminance(c))));
		const float3 split = lerp(ShadowTone, HighlightTone, smoothstep(0.15, 0.75, tone)) * 2.0;
		const float3 tinted = c * split / max(Luminance(split), 1e-3);
		c = lerp(c, tinted, ToneAmount);

		const float l = Luminance(c);
		const float peak = max(c.r, max(c.g, c.b)), low = min(c.r, min(c.g, c.b));
		const float colourful = (peak - low) / max(peak, 1e-4);
		c = max(lerp(l.xxx, c, Saturation * (1.0 + Vibrance * (1.0 - colourful))), 0.0);
		return SageLinear::Encode(c / max(1.0, max(c.r, max(c.g, c.b)))); // keep hue when a channel would clip
	}

	technique SAGE_Grade < ui_label = "SAGE Cinematic Grade"; ui_tooltip = "White balance, tone, split toning and vibrance."; >
	{
		pass { VertexShader = PostProcessVS; PixelShader = Main; SAGE_LINEAR_WRITE }
	}
}
