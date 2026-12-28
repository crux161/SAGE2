// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class FieldsAbiConstants
{
    public const uint AbiVersion = 4;
    public const uint MaxImpulses = 64;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WeatherTarget
{
    public float wind_speed_mps;
    public float wind_heading_deg;
    public float gustiness;
    public float turbulence;
    public float rain;
    public float temperature_c;
    public float transition_s;
    public float mist;
    public float clouds;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WeatherState
{
    public double time_s;
    public double drift_x;
    public double drift_z;
    public float wind_x;
    public float wind_z;
    public float gustiness;
    public float turbulence;
    public float rain;
    public float temperature_c;
    public float wetness;
    public float standing_water;
    public float snow_depth_m;
    public float ice;
    public float transition_left_s;
    public float mist;
    public float clouds;
    public uint reserved;
    public float sea_wind_x;
    public float sea_wind_z;
    public Sage2WeatherTarget target;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2FieldSample
{
    public Sage2Vec3 wind;
    public float wetness;
    public float standing_water;
    public float snow_depth_m;
    public float ice;
    public float friction_scale;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WaterSample
{
    public double height;
    public float depth_m;
    public float openness;
    public Sage2Vec3 normal;
    public Sage2Vec3 velocity;
    public uint water;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2FieldImpulse
{
    public Sage2WorldPosition position;
    public Sage2Vec3 velocity;
    public float outward_mps;
    public float lift_mps;
    public float radius_m;
    public float duration_s;
    public float heat;
    public float press;
    public float water_mps;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2FieldSettings
{
    public uint cosmetic_fields;
    public uint plain_haze;
    public uint clear_sky;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2FieldStats
{
    public ulong ticks;
    public ulong impulses;
    public ulong impulses_dropped;
    public ulong gpu_updates;
    public uint impulses_alive;
    public uint probe_valid;
    public Sage2WorldPosition probe_position;
    public Sage2Vec3 probe_wind;
    public float probe_heat;
    public float probe_wetness;
    public float probe_snow;
    public float probe_scorch;
    public float probe_press;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2FieldsApi
{
    public uint abi_version;
    public uint struct_size;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WeatherTarget*, int> weather_target_set;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WeatherState*, int> weather_state_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WeatherState*, int> weather_state_set;
    public delegate* unmanaged[Cdecl]<ulong, float, int> weather_advance;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldPosition*, Sage2FieldSample*, int> sample;
    public delegate* unmanaged[Cdecl]<ulong, Sage2FieldImpulse*, uint, int> impulses_add;
    public delegate* unmanaged[Cdecl]<ulong, Sage2FieldSettings*, int> settings_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2FieldSettings*, int> settings_set;
    public delegate* unmanaged[Cdecl]<ulong, Sage2FieldStats*, int> stats_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldPosition*, Sage2WaterSample*, int> water_sample;
}
