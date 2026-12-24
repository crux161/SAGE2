// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class WorldAbiConstants
{
    public const uint AbiVersion = 1;
    public const uint MaxFoci = 8;
    public const uint BiomeCoast = 0;
    public const uint BiomeForest = 1;
    public const uint BiomeMountain = 2;
    public const uint BiomeCity = 3;
    public const uint BiomeIslands = 4;
    public const uint BiomeCount = 5;
    public const uint OverrideRaise = 0;
    public const uint OverrideFlatten = 1;
    public const uint OverrideClearFoliage = 2;
    public const uint OverrideAddFoliage = 3;
    public const uint OverridePaintBiome = 4;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WorldPosition
{
    public double x;
    public double y;
    public double z;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WorldTransform
{
    public Sage2WorldPosition position;
    public Sage2Quat rotation;
    public Sage2Vec3 scale;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WorldCookDesc
{
    public ulong seed;
    public uint flags;
    public uint reserved;
    public Sage2StringView utf8_biomes;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WorldCookResult
{
    public ulong raw_bytes;
    public ulong file_bytes;
    public ulong triangles;
    public uint nodes;
    public uint volume_nodes;
    public uint chunks;
    public uint reserved;
    public double seconds;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WorldSettings
{
    public float detail;
    public float commit_budget_ms;
    public float foliage_density;
    public float foliage_mesh_distance_m;
    public float foliage_far_distance_m;
    public float grass_distance_m;
    public uint max_inflight_nodes;
    public uint eviction_grace_frames;
    public uint vram_page_budget;
    public uint biome_atmosphere;
    public uint terrain_sun_shadows;
    public uint terrain_direct;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WorldStats
{
    public ulong bytes_read;
    public ulong nodes_streamed_in;
    public ulong nodes_evicted;
    public ulong nodes_generated;
    public ulong budget_stalls;
    public ulong decode_failures;
    public ulong io_deadline_missed;
    public ulong coarse_fallback_frames;
    public uint total_nodes;
    public uint resident_nodes;
    public uint inflight_nodes;
    public uint drawn_nodes;
    public uint resident_pages;
    public uint peak_resident_pages;
    public uint page_budget;
    public uint prop_instances;
    public uint foliage_instances;
    public uint foliage_meshes_drawn;
    public uint impostors_drawn;
    public uint grass_drawn;
    public uint colliders;
    public uint foci;
    public uint origin_rebases;
    public uint surface_tiles_uploaded;
    public float main_ms_last;
    public float main_ms_p50;
    public float main_ms_p95;
    public float main_ms_p99;
    public float main_ms_max;
    public float io_p50_ms;
    public float io_p95_ms;
    public float io_max_ms;
    public ulong pages_decoded_in_place, pages_copied, ground_pages_composed;
    public uint ground_pages_resident, ground_pages_waiting;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2WorldSurfaceSample
{
    public double height;
    public double standing_height;
    public fixed float biome_weights[5];
    public float slope_deg;
    public float snow;
    public float road_distance_m;
    public uint dominant_biome;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WorldOverride
{
    public Sage2WorldPosition center;
    public float radius_m;
    public float strength;
    public uint kind;
    public uint biome;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WorldRay
{
    public Sage2WorldPosition origin;
    public Sage2Vec3 direction;
    public float max_distance_m;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WorldRayHit
{
    public Sage2WorldPosition position;
    public Sage2Vec3 normal;
    public float distance_m;
    public ulong entity;
    public uint hit;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WorldNodeInfo
{
    public Sage2WorldPosition bounds_min;
    public Sage2WorldPosition bounds_max;
    public uint level;
    public uint kind;
    public uint state;
    public uint pages;
    public uint foci_mask;
    public uint has_collider;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2WorldApi
{
    public uint abi_version;
    public uint struct_size;
    public delegate* unmanaged[Cdecl]<ulong, Sage2StringView, Sage2WorldCookDesc*, Sage2WorldCookResult*, int> cook;
    public delegate* unmanaged[Cdecl]<ulong, Sage2StringView, int> open;
    public delegate* unmanaged[Cdecl]<ulong, int> close;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldSettings*, int> settings_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldSettings*, int> settings_set;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldStats*, int> stats_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldPosition*, uint, int> set_foci;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldPosition*, Sage2Camera*, int> camera_set;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldPosition*, Sage2WorldPosition*, int> camera_get;
    public delegate* unmanaged[Cdecl]<ulong, float, int> update;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2WorldTransform*, int> entity_transform_get;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2WorldTransform*, int> entity_transform_set;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldPosition*, Sage2WorldSurfaceSample*, int> sample_surface;
    public delegate* unmanaged[Cdecl]<ulong, double, Sage2WorldPosition*, int> route_point;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldOverride*, ulong*, int> override_add;
    public delegate* unmanaged[Cdecl]<ulong, ulong, int> override_remove;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldNodeInfo*, uint, uint*, int> nodes_snapshot;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldOverride*, ulong*, uint, uint*, int> overrides_snapshot;
    public delegate* unmanaged[Cdecl]<ulong, Sage2WorldRay*, Sage2WorldRayHit*, int> raycast;
    public delegate* unmanaged[Cdecl]<Sage2StringView, byte*, uint, int> biomes_check;
    public delegate* unmanaged[Cdecl]<ulong, byte*, uint, uint*, int> biomes_text;
    public delegate* unmanaged[Cdecl]<ulong, uint, Sage2StringView, byte*, uint, int> grade_cube_set;
}
