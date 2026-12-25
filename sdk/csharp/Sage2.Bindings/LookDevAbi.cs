// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;
namespace Sage2.Bindings;

public static class LookDevAbi
{
    public const uint Version = 1;
    public const uint RenderModeRasterPreview = 0, RenderModePathTrace = 1;
    public const uint DebugLit = 0, DebugAabbHeatmap = 1, DebugTriHeatmap = 2, DebugNormals = 3, DebugAlbedo = 4, DebugRoughnessMetallic = 5, DebugDepth = 6;
    public const uint TonemapAgx = 0, TonemapAces = 1, TonemapReinhard = 2, TonemapLinear = 3;
    public const uint PrimitiveSphere = 0, PrimitiveBox = 1, PrimitiveQuad = 2;
    public const uint MatFlagDefault = 0, MatFlagCheckered = 1, MatFlagGlass = 2;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2RenderSettings
{
    public uint render_mode;
    public uint debug_mode;
    public uint rays_per_pixel;
    public uint bounces_per_ray;
    public uint accumulate;
    public uint aabb_heatmap_cutoff;
    public uint tri_heatmap_cutoff;
    public uint tonemap_mode;
    public float exposure_ev;
    public float sky_intensity;
    public float render_scale;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2Camera
{
    public Sage2Vec3 position;
    public float fov_y_deg;
    public float yaw_deg;
    public float pitch_deg;
    public float near_plane;
    public float far_plane;
    public float focal_length_mm;
    public float aperture_fstop;
    public float focus_distance_m;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2MaterialParams
{
    public fixed float base_color[4];
    public fixed float emission[4];
    public fixed float absorption[4];
    public float metallic;
    public float roughness;
    public float ior;
    public uint flags;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2LookDevStats
{
    public ulong accumulated_frames;
    public uint total_triangles;
    public uint total_bvh_nodes;
    public uint active_instances;
    public uint skybox_width;
    public uint skybox_height;
    public uint shader_reloads;
    public float last_frame_ms;
    public float avg_frame_ms;
    public uint render_width;
    public uint render_height;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2PostSettings
{
    public float bloom_intensity;
    public float bloom_threshold;
    public float fog_density;
    public float fog_height_falloff;
    public uint denoise_enabled;
    public uint auto_exposure;
    public uint fog_enabled;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2LookDevApi
{
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<ulong, Sage2RenderSettings*, int> settings_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2RenderSettings*, int> settings_set;
    public delegate* unmanaged[Cdecl]<ulong, Sage2Camera*, int> camera_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2Camera*, int> camera_set;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2MaterialParams*, int> material_get;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2MaterialParams*, int> material_set;
    public delegate* unmanaged[Cdecl]<ulong, int> reset_accumulation;
    public delegate* unmanaged[Cdecl]<ulong, Sage2StringView, Sage2StringView, int> load_showcase;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2StringView, ulong*, ulong*, int> load_gltf_mesh;
    public delegate* unmanaged[Cdecl]<ulong, Sage2StringView, int> load_skybox_hdr;
    public delegate* unmanaged[Cdecl]<ulong, int> reload_shaders;
    public delegate* unmanaged[Cdecl]<ulong, Sage2LookDevStats*, int> stats_get;
    public delegate* unmanaged[Cdecl]<ulong, ulong, uint, ulong*, int> create_primitive_mesh;
    public delegate* unmanaged[Cdecl]<ulong, Sage2PostSettings*, int> post_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2PostSettings*, int> post_set;
}

/// <summary>GUIDs of the shapes and materials that SAGE·Lab and the look-dev scene provide.
/// They need a renderer, so <c>asset_find</c> reports not-found in a headless run.</summary>
public static class BuiltIn
{
    private const ulong Base = 0x534147454D310000;
    public const ulong Floor = Base + 1, Sphere = Base + 2, Box = Base + 3;
    public const ulong Gold = Base + 10, FloorMatte = Base + 11, Chrome = Base + 12, Clay = Base + 13,
        WarmLight = Base + 14, CoolLight = Base + 15, Glass = Base + 16;
}
