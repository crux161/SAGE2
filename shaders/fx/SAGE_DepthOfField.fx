// SPDX-License-Identifier: Apache-2.0
// Depth of field with a round aperture. Focus follows the centre of the frame through a small
// history texture, or is set by hand in metres. Foreground blur spreads over the focused subject.
#include "ReShade.fxh"
#include "SAGE_Linear.fxh"
#include "ReShadeUI.fxh"

namespace SageDof
{
	uniform bool AutoFocus < ui_label = "Autofocus"; > = true;
	uniform float2 FocusPoint < __UNIFORM_SLIDER_FLOAT2
		ui_label = "Focus point"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = float2(0.5, 0.55);
	uniform float FocusDistance < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Focus distance (m)"; ui_min = 0.3; ui_max = 200.0; ui_step = 0.1; > = 8.0;
	uniform float Aperture < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Aperture"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.28;
	uniform float MaxBlur < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Largest blur (% of height)"; ui_min = 0.2; ui_max = 3.0; ui_step = 0.05; > = 1.2;
	uniform float FrameTime < source = "frametime"; >;

	texture FocusNow { Width = 1; Height = 1; Format = R32F; };
	texture FocusPast { Width = 1; Height = 1; Format = R32F; };
	texture Half { Width = BUFFER_WIDTH / 2; Height = BUFFER_HEIGHT / 2; Format = RGBA16F; };
	texture Bokeh { Width = BUFFER_WIDTH / 2; Height = BUFFER_HEIGHT / 2; Format = RGBA16F; };
	texture Fill { Width = BUFFER_WIDTH / 2; Height = BUFFER_HEIGHT / 2; Format = RGBA16F; };
	sampler SNow { Texture = FocusNow; MinFilter = POINT; MagFilter = POINT; };
	sampler SPast { Texture = FocusPast; MinFilter = POINT; MagFilter = POINT; };
	sampler SHalf { Texture = Half; };
	sampler SBokeh { Texture = Bokeh; };
	sampler SFill { Texture = Fill; };
	sampler Linear { Texture = ReShade::BackBufferTex; SAGE_LINEAR_READ };

	float Metres(float2 uv) { return max(ReShade::GetLinearizedDepth(uv) * RESHADE_DEPTH_LINEARIZATION_FAR_PLANE, 0.05); }

	// Signed circle of confusion, -1 (nearest foreground) to 1 (background).
	float Coc(float metres)
	{
		const float focus = tex2Dlod(SNow, float4(0.5, 0.5, 0, 0)).x;
		return clamp((metres - focus) / metres * Aperture * 3.0 / (1.0 + focus * 0.08), -1.0, 1.0);
	}

	float Focus(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		if (!AutoFocus) return FocusDistance;
		float sum = 0.0;
		for (int i = 0; i < 9; ++i)
			sum += log2(min(Metres(FocusPoint + float2(i % 3 - 1, i / 3 - 1) * 0.02), 400.0));
		const float target = exp2(sum / 9.0), past = tex2Dlod(SPast, float4(0.5, 0.5, 0, 0)).x;
		return past <= 0.0 ? target : lerp(target, past, exp(-FrameTime * 0.006));
	}
	float Remember(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return tex2Dlod(SNow, float4(0.5, 0.5, 0, 0)).x; }

	float4 Prepare(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		// Undo part of the display shoulder so bright points stay bright inside the disc.
		float3 c = SageLinear::Decode(tex2Dlod(Linear, float4(uv, 0, 0)).rgb);
		c /= max(1.0 - 0.75 * max(c.r, max(c.g, c.b)), 0.25);
		return float4(c, Coc(Metres(uv)));
	}

	float4 Gather(sampler s, float2 uv, int count, float scale, float phase)
	{
		const float4 center = tex2Dlod(s, float4(uv, 0, 0));
		const float2 reach = float2(1.0 / ReShade::AspectRatio, 1.0) * MaxBlur * 0.01 * scale;
		float4 sum = float4(center.rgb, 1.0);
		float near = 0.0;
		for (int i = 1; i < count; ++i)
		{
			const float r = sqrt(float(i) / count), a = i * 2.399963 + phase;
			const float4 t = tex2Dlod(s, float4(uv + float2(cos(a), sin(a)) * r * reach, 0, 0));
			// A background sample may not bleed over something nearer; a foreground sample may.
			const float size = t.a > center.a ? min(abs(t.a), max(abs(center.a), 0.0)) : abs(t.a);
			const float w = smoothstep(-0.12, 0.06, size - r);
			sum += float4(t.rgb, 1.0) * w;
			near = max(near, t.a < 0.0 ? w * -t.a : 0.0);
		}
		return float4(sum.rgb / sum.a, center.a < 0.0 ? center.a : (near > abs(center.a) ? -near : center.a));
	}
	float4 Disc(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return Gather(SHalf, uv, 48, 1.0, 0.0); }
	float4 Smooth(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return Gather(SBokeh, uv, 10, 0.24, 1.1); }

	float3 Combine(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		const float3 c = SageLinear::Decode(tex2Dlod(Linear, float4(uv, 0, 0)).rgb);
		const float4 b = tex2Dlod(SFill, float4(uv, 0, 0));
		const float3 blurred = b.rgb / (1.0 + 0.75 * max(b.r, max(b.g, b.b)));
		const float own = abs(Coc(Metres(uv)));
		const float pixels = max(own, b.a < 0.0 ? -b.a : 0.0) * MaxBlur * 0.01 * BUFFER_HEIGHT;
		return SageLinear::Encode(lerp(c, blurred, smoothstep(0.6, 2.2, pixels)));
	}

	technique SAGE_DepthOfField < ui_label = "SAGE Depth of Field"; ui_tooltip = "Round-aperture depth of field with autofocus."; >
	{
		pass Focus { VertexShader = PostProcessVS; PixelShader = Focus; RenderTarget = FocusNow; }
		pass Remember { VertexShader = PostProcessVS; PixelShader = Remember; RenderTarget = FocusPast; }
		pass Prepare { VertexShader = PostProcessVS; PixelShader = Prepare; RenderTarget = Half; }
		pass Disc { VertexShader = PostProcessVS; PixelShader = Disc; RenderTarget = Bokeh; }
		pass Smooth { VertexShader = PostProcessVS; PixelShader = Smooth; RenderTarget = Fill; }
		pass Combine { VertexShader = PostProcessVS; PixelShader = Combine; SAGE_LINEAR_WRITE }
	}
}
