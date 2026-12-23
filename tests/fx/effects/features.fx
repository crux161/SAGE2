// Exercises pass state that the bundled effects do not use: compute with storage images, mip
// generation, multiple render targets, stencil, discard, line topology, vertex texture fetch,
// an image file, and every kind of uniform.
#include "ReShade.fxh"
#include "ReShadeUI.fxh"

uniform float Gain < __UNIFORM_SLIDER_FLOAT1 ui_label = "Gain"; ui_min = 0.0; ui_max = 2.0; ui_step = 0.1; ui_tooltip = "Overall gain"; ui_category = "Main"; > = 1.0;
uniform int Mode < __UNIFORM_COMBO_INT1 ui_items = "Additive\0Replace\0"; > = 1;
uniform bool Flip = true;
uniform float4 Tint < __UNIFORM_COLOR_FLOAT4 > = float4(1.0, 0.9, 0.8, 1.0);
uniform float Weights[3] = { 0.25, 0.5, 0.25 };
uniform uint Frame < source = "framecount"; >;
uniform float Elapsed < source = "timer"; >;
uniform float4 Today < source = "date"; >;
uniform float2 Bounce < source = "pingpong"; min = 0; max = 1; step = 1; >;
uniform int Dice < source = "random"; min = 1; max = 6; >;
uniform bool HasDepth < source = "bufready_depth"; >;
uniform float2 Mouse < source = "mousepoint"; >;

texture Averages { Width = 64; Height = 64; Format = RGBA16F; MipLevels = 7; };
texture Edges { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = R8; };
texture Copy { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = RGBA8; };
texture Checker < source = "checker.png"; > { Width = 8; Height = 8; Format = RGBA8; };
sampler SAverages { Texture = Averages; };
sampler SEdges { Texture = Edges; };
sampler SCopy { Texture = Copy; SRGBTexture = true; };
sampler SChecker { Texture = Checker; AddressU = WRAP; AddressV = WRAP; MinFilter = POINT; MagFilter = POINT; };
storage UAverages { Texture = Averages; };

[numthreads(8, 8, 1)]
void Shrink(uint3 id : SV_DispatchThreadID)
{
	const float2 uv = (id.xy + 0.5) / 64.0;
	tex2Dstore(UAverages, id.xy, tex2Dlod(ReShade::BackBuffer, float4(uv, 0, 0)));
}
void Split(float4 pos : SV_Position, float2 uv : TEXCOORD, out float edge : SV_Target0, out float4 copy : SV_Target1)
{
	const float d = ReShade::GetLinearizedDepth(uv);
	edge = saturate(fwidth(d) * 200.0);
	copy = tex2D(ReShade::BackBuffer, uv) * Tint * Gain;
}
float4 Mark(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	if (uv.x > 0.5 == Flip) discard;
	return 0;
}
float4 Fill(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
	const float3 average = tex2Dlod(SAverages, float4(0.5, 0.5, 0, 6)).rgb;
	const float3 pattern = tex2D(SChecker, pos.xy / 32.0).rgb;
	const float3 c = lerp(tex2D(SCopy, uv).rgb, average, 0.25) + tex2D(SEdges, uv).x * Weights[1];
	return float4(c * lerp(0.9, 1.0, pattern) + (Mode == 0 ? 0.1 : 0.0), 1.0);
}
// A bar graph of the average luminance, positioned from a vertex-stage texture fetch.
void LineVS(uint id : SV_VertexID, out float4 position : SV_Position, out float2 uv : TEXCOORD)
{
	const float y = tex2Dlod(SAverages, float4(0.5, 0.5, 0, 6)).g;
	uv = float2(id & 1, 0);
	position = float4((id & 1) ? 0.9 : -0.9, y * 2.0 - 1.0, 0, 1);
}
float4 LinePS(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target { return float4(1, 0.6, 0.1, 1); }

technique Features < ui_label = "Feature coverage"; >
{
	pass Shrink { ComputeShader = Shrink; DispatchSizeX = 8; DispatchSizeY = 8; }
	pass Split { VertexShader = PostProcessVS; PixelShader = Split; RenderTarget0 = Edges; RenderTarget1 = Copy; }
	pass Mark { VertexShader = PostProcessVS; PixelShader = Mark; RenderTargetWriteMask = 0; StencilEnable = true; StencilPass = REPLACE; StencilRef = 1; }
	pass Fill { VertexShader = PostProcessVS; PixelShader = Fill; SRGBWriteEnable = true; StencilEnable = true; StencilFunc = EQUAL; StencilRef = 1; }
	pass Line { VertexShader = LineVS; PixelShader = LinePS; PrimitiveTopology = LINELIST; VertexCount = 2; }
}
