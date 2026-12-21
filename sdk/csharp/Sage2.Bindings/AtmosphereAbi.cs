// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class AtmosphereAbi
{
    public const uint Version = 1;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2AtmosphereSettings
{
    public uint enabled;
    public uint dither_enabled;
    public float sun_azimuth_deg;
    public float sun_elevation_deg;
    public float sun_intensity;
    public float sun_disc_radius_deg;
    public float planet_radius_km;
    public float atmosphere_thickness_km;
    public float camera_altitude_km;
    public float rayleigh_scale;
    public float mie_scale;
    public float mie_anisotropy;
    public float ozone_scale;
    public float aerial_strength;
    public float aerial_max_distance_km;
    public float dither_strength;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2AtmosphereSample
{
    public fixed float radiance[4];
    public fixed float transmittance[4];
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2AtmosphereApi
{
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<ulong, Sage2AtmosphereSettings*, int> settings_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2AtmosphereSettings*, int> settings_set;
    public delegate* unmanaged[Cdecl]<Sage2AtmosphereSettings*, Sage2Vec3*, Sage2AtmosphereSample*, int> evaluate_sky_cpu;
    public delegate* unmanaged[Cdecl]<Sage2AtmosphereSettings*, float, float, Sage2Vec3*, int> evaluate_transmittance_cpu;
}
