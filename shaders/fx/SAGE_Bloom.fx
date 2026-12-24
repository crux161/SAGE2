// SPDX-License-Identifier: Apache-2.0
// Filmic bloom with halation: a wide soft glow, plus a tight warm rim from light that would have
// scattered back through a film base. A five-level pyramid is blended back up with a tent filter.
#include "ReShade.fxh"
#include "SAGE_Linear.fxh"
#include "ReShadeUI.fxh"

namespace SageBloom
{
	uniform float Amount < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Bloom"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.22;
	uniform float Halation < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Halation"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01;
		ui_tooltip = "Warm scatter hugging bright edges."; > = 0.28;
	uniform float Threshold < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Threshold"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01;
		ui_tooltip = "Linear brightness at which highlights start to glow."; > = 0.7;
	uniform float Radius < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Radius"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.6;
	uniform float3 HalationTint < __UNIFORM_COLOR_FLOAT3
		ui_label = "Halation tint"; > = float3(1.0, 0.34, 0.12);

	texture Level1 { Width = BUFFER_WIDTH / 2; Height = BUFFER_HEIGHT / 2; Format = RGBA16F; };
	texture Level2 { Width = BUFFER_WIDTH / 4; Height = BUFFER_HEIGHT / 4; Format = RGBA16F; };
	texture Level3 { Width = BUFFER_WIDTH / 8; Height = BUFFER_HEIGHT / 8; Format = RGBA16F; };
	texture Level4 { Width = BUFFER_WIDTH / 16; Height = BUFFER_HEIGHT / 16; Format = RGBA16F; };
	texture Level5 { Width = BUFFER_WIDTH / 32; Height = BUFFER_HEIGHT / 32; Format = RGBA16F; };
	sampler S1 { Texture = Level1; };
	sampler S2 { Texture = Level2; };
	sampler S3 { Texture = Level3; };
	sampler S4 { Texture = Level4; };
	sampler S5 { Texture = Level5; };
	sampler Linear { Texture = ReShade::BackBufferTex; SAGE_LINEAR_READ };

	float3 Fetch(sampler s, float2 uv) { return tex2Dlod(s, float4(uv, 0, 0)).rgb; }

	// Undo the display shoulder a little, so near-white pixels carry more energy than grey ones.
	float3 Prefilter(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		const float2 px = ReShade::PixelSize;
		float3 sum = 0.0;
		float weight = 0.0;
		for (int i = 0; i < 4; ++i)
		{
			const float2 o = float2((i & 1) ? 1.0 : -1.0, (i & 2) ? 1.0 : -1.0) * px;
			float3 c = SageLinear::Decode(Fetch(Linear, uv + o));
			c /= max(1.0 - 0.82 * max(c.r, max(c.g, c.b)), 0.18);
			const float peak = max(c.r, max(c.g, c.b));
			const float knee = saturate((peak - Threshold) / max(Threshold, 0.05));
			c *= knee * knee / (knee * knee + 0.25) * 1.25;
			const float w = 1.0 / (1.0 + peak); // keeps lone hot pixels from flickering
			sum += c * w;
			weight += w;
		}
		return sum / weight;
	}

	// Thirteen taps in five overlapping boxes.
	float3 Down(sampler s, float2 uv, float2 px)
	{
		float3 near = 0.0, axis = 0.0, corner = 0.0;
		near += Fetch(s, uv + float2(-px.x, -px.y)) + Fetch(s, uv + float2(px.x, -px.y));
		near += Fetch(s, uv + float2(-px.x, px.y)) + Fetch(s, uv + float2(px.x, px.y));
		axis += Fetch(s, uv + float2(-2.0 * px.x, 0)) + Fetch(s, uv + float2(2.0 * px.x, 0));
		axis += Fetch(s, uv + float2(0, -2.0 * px.y)) + Fetch(s, uv + float2(0, 2.0 * px.y));
		corner += Fetch(s, uv - 2.0 * px) + Fetch(s, uv + 2.0 * px);
		corner += Fetch(s, uv + float2(-2.0, 2.0) * px) + Fetch(s, uv + float2(2.0, -2.0) * px);
		return near * 0.125 + Fetch(s, uv) * 0.125 + axis * 0.0625 + corner * 0.03125;
	}
	float3 Tent(sampler s, float2 uv, float2 px)
	{
		float3 c = Fetch(s, uv) * 4.0;
		c += (Fetch(s, uv + float2(px.x, 0)) + Fetch(s, uv - float2(px.x, 0)) + Fetch(s, uv + float2(0, px.y)) + Fetch(s, uv - float2(0, px.y))) * 2.0;
		c += Fetch(s, uv + px) + Fetch(s, uv - px) + Fetch(s, uv + float2(px.x, -px.y)) + Fetch(s, uv + float2(-px.x, px.y));
		return c / 16.0;
	}

	float3 Down2(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return Down(S1, uv, ReShade::PixelSize * 2.0); }
	float3 Down3(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return Down(S2, uv, ReShade::PixelSize * 4.0); }
	float3 Down4(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return Down(S3, uv, ReShade::PixelSize * 8.0); }
	float3 Down5(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return Down(S4, uv, ReShade::PixelSize * 16.0); }
	// Alpha is the weight of the coarser level when it is blended over the finer one.
	float4 Up4(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return float4(Tent(S5, uv, ReShade::PixelSize * 32.0), lerp(0.35, 0.8, Radius)); }
	float4 Up3(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return float4(Tent(S4, uv, ReShade::PixelSize * 16.0), lerp(0.35, 0.8, Radius)); }
	float4 Up2(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return float4(Tent(S3, uv, ReShade::PixelSize * 8.0), lerp(0.35, 0.8, Radius)); }

	float3 Combine(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		const float3 base = SageLinear::Decode(Fetch(Linear, uv));
		const float3 wide = Tent(S2, uv, ReShade::PixelSize * 4.0);
		const float3 tight = Tent(S1, uv, ReShade::PixelSize * 3.0);
		// Halation is what the emulsion did not already absorb, so it is subtracted under bright pixels.
		const float glow = max(dot(tight, 1.0 / 3.0) - dot(base, 1.0 / 3.0) * 0.6, 0.0);
		const float3 add = wide * Amount + glow * HalationTint * Halation;
		return SageLinear::Encode(1.0 - (1.0 - saturate(base)) * exp(-add)); // screen-like, never clips
	}

	technique SAGE_Bloom < ui_label = "SAGE Bloom"; ui_tooltip = "Filmic bloom and warm halation."; >
	{
		pass Prefilter { VertexShader = PostProcessVS; PixelShader = Prefilter; RenderTarget = Level1; }
		pass Down2 { VertexShader = PostProcessVS; PixelShader = Down2; RenderTarget = Level2; }
		pass Down3 { VertexShader = PostProcessVS; PixelShader = Down3; RenderTarget = Level3; }
		pass Down4 { VertexShader = PostProcessVS; PixelShader = Down4; RenderTarget = Level4; }
		pass Down5 { VertexShader = PostProcessVS; PixelShader = Down5; RenderTarget = Level5; }
		pass Up4 { VertexShader = PostProcessVS; PixelShader = Up4; RenderTarget = Level4; BlendEnable = true; SrcBlend = SRCALPHA; DestBlend = INVSRCALPHA; }
		pass Up3 { VertexShader = PostProcessVS; PixelShader = Up3; RenderTarget = Level3; BlendEnable = true; SrcBlend = SRCALPHA; DestBlend = INVSRCALPHA; }
		pass Up2 { VertexShader = PostProcessVS; PixelShader = Up2; RenderTarget = Level2; BlendEnable = true; SrcBlend = SRCALPHA; DestBlend = INVSRCALPHA; }
		pass Combine { VertexShader = PostProcessVS; PixelShader = Combine; SAGE_LINEAR_WRITE }
	}
}
