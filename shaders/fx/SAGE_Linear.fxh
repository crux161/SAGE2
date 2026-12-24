// SPDX-License-Identifier: Apache-2.0
// Linear light on the back buffer at either bit depth. 8-bit buffers convert in the sampler and
// blender; deeper ones have no sRGB views, so the shader converts.
#pragma once
#include "ReShade.fxh"

namespace SageLinear
{
#if BUFFER_COLOR_BIT_DEPTH == 8
	#define SAGE_LINEAR_READ SRGBTexture = true;
	#define SAGE_LINEAR_WRITE SRGBWriteEnable = true;
	float3 Decode(float3 c) { return c; }
	float3 Encode(float3 c) { return c; }
#else
	#define SAGE_LINEAR_READ
	#define SAGE_LINEAR_WRITE
	float3 Decode(float3 c) { return c <= 0.04045 ? c / 12.92 : pow((max(c, 0.04045) + 0.055) / 1.055, 2.4); }
	float3 Encode(float3 c)
	{
		c = saturate(c);
		return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(max(c, 0.0031308), 1.0 / 2.4) - 0.055;
	}
#endif
}
