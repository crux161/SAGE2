// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class LightingAbiConstants
{
    public const uint AbiVersion = 1;

    public const uint RenderModeHybridRtOn = 3;

    public const uint LightKindPoint = 0;
    public const uint LightKindSpot = 1;
    public const uint LightKindFireArea = 2;

    public const uint DebugLit = 0;
    public const uint DebugShadows = 1;
    public const uint DebugGtao = 2;
    public const uint DebugIndirectGi = 3;
    public const uint DebugReflections = 4;
    public const uint DebugMotionVectors = 5;
    public const uint DebugPbrValidator = 6;
    public const uint DebugLightClusters = 7;
    public const uint DebugSvgfVariance = 8;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2LightDesc
{
    public fixed float Position[3];
    public float Radius;
    public fixed float Color[3];
    public float Intensity;
    public fixed float Direction[3];
    public float ConeCos;
    public uint Kind;
    public float FlickerPhase;
    public uint CastShadow;
    public uint Reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2LightingSettings
{
    public uint RtEnabled;
    public uint EnableShadows;
    public uint EnableGtao;
    public uint EnableSsgi;
    public uint EnableSsr;
    public uint EnableDdgiProbes;
    public uint EnableRtShadows;
    public uint EnableRtReflections;
    public uint EnableRtGi;
    public uint EnableSvgf;
    public uint EnableTaa;
    public uint EnableTaau;
    public uint EnableDof;
    public uint EnableMotionBlur;
    public uint EnableAcescg;
    public uint DebugMode;
    public float RainWetness;
    public float FireIntensityScale;
    public float GiIntensity;
    public float AoRadiusM;
    public float TaaBlendFactor;
    public float TaaSharpen;
    public float SvfgTemporalAlpha;
    public float RenderScaleMin;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2LightingCaps
{
    public uint VkRayQuerySupported;
    public uint VkAccelStructSupported;
    public uint ComputeBvhRtActive;
    public uint CsmCascades;
    public uint CsmResolution;
    public uint ProbeGridX;
    public uint ProbeGridY;
    public uint ProbeGridZ;
    public uint MaxLights;
    public uint Reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2LightingStats
{
    public uint RtActive;
    public uint RtModeSwitches;
    public uint RtSwitchReallocs;
    public uint ActiveLights;
    public uint ShadowCastingLights;
    public uint ProbeCount;
    public uint ActiveProbes;
    public uint RtRaysTracedK;
    public float TaaAcceptRatio;
    public float SvfgVarianceReduction;
    public float PsnrRtOffVsRefDb;
    public float PsnrRtOnVsRefDb;
    public float SsimRtOffVsRef;
    public float SsimRtOnVsRef;
    public float RtDeltaRmse;
    public float PbrOutOfRangePct;
    public float LastGbufferMs;
    public float LastLightingMs;
    public float LastSvgfMs;
    public float LastTaaMs;
    public ulong TemporalFrameIndex;
    public ulong Reserved;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2LightingApi
{
    public uint AbiVersion;
    public uint StructSize;
    public delegate* unmanaged[Cdecl]<ulong, Sage2LightingCaps*, int> CapsGet;
    public delegate* unmanaged[Cdecl]<ulong, Sage2LightingSettings*, int> SettingsGet;
    public delegate* unmanaged[Cdecl]<ulong, Sage2LightingSettings*, int> SettingsSet;
    public delegate* unmanaged[Cdecl]<ulong, Sage2LightingStats*, int> StatsGet;
    public delegate* unmanaged[Cdecl]<ulong, uint, int> SetRtEnabled;
    public delegate* unmanaged[Cdecl]<ulong, int> LightClear;
    public delegate* unmanaged[Cdecl]<ulong, Sage2LightDesc*, int> LightAdd;
    public delegate* unmanaged[Cdecl]<ulong, uint, int> BuildFirelitCourtyardShowcase;
    public delegate* unmanaged[Cdecl]<byte*, byte*, uint, uint, float*, float*, float*, int> CompareImagesPsnrSsim;
}
