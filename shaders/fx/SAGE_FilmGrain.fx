// SPDX-License-Identifier: Apache-2.0
// Subtle film grain and an optical vignette. Grain is strongest in the lower midtones, as on
// negative stock, and also hides 8-bit banding left by earlier effects.
#include "ReShade.fxh"
#include "ReShadeUI.fxh"

namespace SageGrain
{
	uniform float Grain < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Grain"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.22;
	uniform float Size < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Grain size"; ui_min = 1.0; ui_max = 3.0; ui_step = 0.05; > = 1.35;
	uniform float Colour < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Grain colour"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.15;
	uniform bool Animate < ui_label = "Animate grain"; > = true;
	uniform float Vignette < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Vignette"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.25;
	uniform float Roundness < __UNIFORM_SLIDER_FLOAT1
		ui_label = "Vignette roundness"; ui_min = 0.0; ui_max = 1.0; ui_step = 0.01; > = 0.5;
	uniform uint FrameCount < source = "framecount"; >;

	uint3 Hash(uint3 v)
	{
		v = v * 1664525u + 1013904223u;
		v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
		v ^= v >> 16u;
		v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
		return v;
	}
	float3 Noise(float2 cell, uint seed)
	{
		return float3(Hash(uint3(uint2(int2(cell) + 4096), seed)) >> 8u) / 16777215.0 - 0.5;
	}
	// Smoothly interpolated, then roughly gaussian because four lattice values are averaged.
	float3 Value(float2 p, uint seed)
	{
		const float2 i = floor(p), f = frac(p), s = f * f * (3.0 - 2.0 * f);
		return lerp(lerp(Noise(i, seed), Noise(i + float2(1, 0), seed), s.x),
		            lerp(Noise(i + float2(0, 1), seed), Noise(i + 1.0, seed), s.x), s.y);
	}

	float3 Main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
	{
		float3 c = tex2Dlod(ReShade::BackBuffer, float4(uv, 0, 0)).rgb;

		float2 d = (uv - 0.5) * 2.0;
		d.x *= lerp(1.0, ReShade::AspectRatio, Roundness);
		const float edge = dot(d, d) / dot(float2(lerp(1.0, ReShade::AspectRatio, Roundness), 1.0), float2(lerp(1.0, ReShade::AspectRatio, Roundness), 1.0));
		const float falloff = 1.0 / (1.0 + edge * Vignette * 0.9); // cos^4-like roll-off
		c *= falloff;

		const uint seed = Animate ? FrameCount % 1024u : 7u;
		// Two octaves turned against the pixel grid, so the lattice does not show.
		const float2 g = pos.xy / Size, a = float2(g.x * 0.86 - g.y * 0.51, g.x * 0.51 + g.y * 0.86), b = float2(g.x * 0.42 + g.y * 0.91, g.y * 0.42 - g.x * 0.91);
		float3 n = Value(a, seed) + 0.6 * Value(b * 1.73 + 17.0, seed + 5003u);
		n = lerp(n.ggg, n, Colour);
		const float y = saturate(dot(c, float3(0.299, 0.587, 0.114)));
		const float response = (0.25 + 1.6 * y * (1.0 - y) * (1.4 - y)) * smoothstep(0.0, 0.08, y + 0.02);
		return saturate(c + n * Grain * 0.16 * response);
	}

	technique SAGE_FilmGrain < ui_label = "SAGE Film Grain + Vignette"; >
	{
		pass { VertexShader = PostProcessVS; PixelShader = Main; }
	}
}
