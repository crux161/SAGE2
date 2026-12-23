// SPDX-License-Identifier: Apache-2.0
// Depth-aware local contrast. The base layer is a wide blur that stops at depth edges, so
// silhouettes against the sky gain no halo; midtones receive the most.
#include "ReShade.fxh"
#include "ReShadeUI.fxh"

namespace SageClarity
{
	uniform float Amount < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Clarity"; ui_min = -1.0; ui_max = 1.0; ui_step = 0.01;
		ui_tooltip = "Negative values soften."; > = 0.35;
	uniform float Reach < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Radius"; ui_min = 0.5; ui_max = 4.0; ui_step = 0.05; > = 2.0;
	uniform float EdgeStop < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Depth edge stop"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.7;

	// x = perceptual luma, y = log2 of view distance
	texture Half { Width = BUFFER_WIDTH / 2; Height = BUFFER_HEIGHT / 2; Format = RG16F; MipLevels = 3; };
	texture BlurX { Width = BUFFER_WIDTH / 4; Height = BUFFER_HEIGHT / 4; Format = RG16F; };
	texture BlurY { Width = BUFFER_WIDTH / 4; Height = BUFFER_HEIGHT / 4; Format = RG16F; };
	sampler SHalf { Texture = Half; };
	sampler SX { Texture = BlurX; };
	sampler SY { Texture = BlurY; };

	float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
	float LogDepth(float2 uv) { return log2(ReShade::GetLinearizedDepth(uv) * RESHADE_DEPTH_LINEARIZATION_FAR_PLANE + 0.1); }

	float2 Prepare(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		return float2(Luma(tex2Dlod(ReShade::BackBuffer, float4(uv, 0, 0)).rgb), LogDepth(uv));
	}
	float2 Blur(sampler s, float2 uv, float2 direction, float level)
	{
		const float2 center = tex2Dlod(s, float4(uv, 0, level)).xy;
		float sum = center.x, weight = 1.0;
		for (int i = 1; i <= 6; ++i)
		{
			const float g = exp(-0.5 * i * i / 9.0);
			for (int side = -1; side <= 1; side += 2)
			{
				const float2 t = tex2Dlod(s, float4(uv + direction * (i * side), 0, level)).xy;
				const float w = g * exp(-abs(t.y - center.y) * EdgeStop * 6.0);
				sum += t.x * w;
				weight += w;
			}
		}
		return float2(sum / weight, center.y);
	}
	float2 Horizontal(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		return Blur(SHalf, uv, float2(ReShade::PixelSize.x * 4.0 * Reach, 0), 1.0);
	}
	float2 Vertical(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		return Blur(SX, uv, float2(0, ReShade::PixelSize.y * 4.0 * Reach), 0.0);
	}

	float3 Apply(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		const float3 c = tex2Dlod(ReShade::BackBuffer, float4(uv, 0, 0)).rgb;
		const float y = Luma(c), depth = LogDepth(uv);
		// Four quarter-resolution taps weighted by depth agreement: a joint bilateral upsample.
		const float2 size = floor(BUFFER_SCREEN_SIZE / 4.0);
		const float2 p = uv * size - 0.5, f = frac(p), b = (floor(p) + 0.5) / size;
		float sum = 0.0, weight = 1e-4;
		for (int i = 0; i < 4; ++i)
		{
			const float2 o = float2(i & 1, i >> 1);
			const float2 t = tex2Dlod(SY, float4(b + o / size, 0, 0)).xy;
			const float2 bl = lerp(1.0 - f, f, o);
			const float w = (bl.x * bl.y + 1e-3) * exp(-abs(t.y - depth) * EdgeStop * 8.0);
			sum += t.x * w;
			weight += w;
		}
		const float detail = weight > 2e-4 ? y - sum / weight : 0.0;
		const float midtones = 4.0 * y * (1.0 - y);
		// Beyond the far plane nothing separates the sun from the sky, so hold back there.
		const float sky = smoothstep(0.9, 1.0, ReShade::GetLinearizedDepth(uv));
		const float gain = Amount * (1.0 - 0.9 * sky) * midtones * detail / (1.0 + 4.0 * abs(detail)); // compress strong edges
		return saturate(c * (y + gain) / max(y, 1e-3));
	}

	technique SAGE_Clarity < ui_label = "SAGE Clarity"; ui_tooltip = "Local contrast that stops at depth edges."; >
	{
		pass Prepare { VertexShader = PostProcessVS; PixelShader = Prepare; RenderTarget = Half; }
		pass Horizontal { VertexShader = PostProcessVS; PixelShader = Horizontal; RenderTarget = BlurX; }
		pass Vertical { VertexShader = PostProcessVS; PixelShader = Vertical; RenderTarget = BlurY; }
		pass Apply { VertexShader = PostProcessVS; PixelShader = Apply; }
	}
}
