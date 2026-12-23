// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class VisBufAbi
{
    public const uint Version = 1;
    public const uint ClusterPageBytes = 65536;
    public const uint MeshletMaxVerts = 64;
    public const uint MeshletMaxTris = 124;

    public const uint DebugLit = 0;
    public const uint DebugClusters = 1;
    public const uint DebugTriangles = 2;
    public const uint DebugLodLevel = 3;
    public const uint DebugPageResidency = 4;
    public const uint DebugRasterPath = 5;
    public const uint DebugDisplacement = 6;
    public const uint DebugDecals = 7;

    public const uint DecalChannelAll = 15;
    public const uint DecalPatternMoss = 0;
    public const uint DecalPatternWeathering = 1;
    public const uint DecalPatternScorch = 2;
    public const uint DecalPatternRainStain = 3;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2VisBufSettings
{
    public uint debug_mode;
    public uint enable_hiz_culling;
    public uint enable_two_pass_hiz;
    public uint enable_cone_culling;
    public uint enable_sw_micro_raster;
    public uint enable_micro_displacement;
    public uint enable_decals;
    public uint enable_svt_feedback;
    public float lod_error_threshold_px;
    public float sw_raster_pixel_threshold;
    public float displacement_scale;
    public float displacement_error_px;
    public uint max_uploads_per_frame;
    public uint eviction_grace_frames;
    public ulong vram_page_budget_bytes;
    public ulong svt_cache_budget_bytes;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2VisBufStats
{
    public ulong total_virtual_triangles;
    public ulong total_virtual_clusters;
    public ulong vram_page_pool_bytes;
    public ulong vram_resident_bytes;
    public ulong pages_streamed_in;
    public ulong pages_evicted;
    public uint total_instances;
    public uint total_pages;
    public uint resident_pages;
    public uint pinned_root_pages;
    public uint pages_requested_last_frame;
    public uint pass1_visible_clusters;
    public uint pass2_disoccluded_clusters;
    public uint frustum_culled_clusters;
    public uint cone_culled_clusters;
    public uint hiz_culled_clusters;
    public uint hw_raster_clusters;
    public uint sw_raster_clusters;
    public uint displaced_clusters;
    public uint svt_resident_tiles;
    public uint svt_evicted_tiles;
    public uint active_decals;
    public uint hiz_mip_count;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2DecalDesc
{
    public Sage2Vec3 position;
    public float opacity;
    public Sage2Quat rotation;
    public Sage2Vec3 half_extents;
    public float roughness;
    public fixed float tint_rgb[3];
    public float metallic;
    public float normal_strength;
    public float edge_fade;
    public float angle_fade_start_deg;
    public float angle_fade_end_deg;
    public int priority;
    public uint channel_mask;
    public uint pattern_kind;
    public uint layer_mask;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2ClusterPageInfo
{
    public ulong mesh_handle;
    public uint page_id;
    public uint lod_level;
    public uint cluster_count;
    public uint vertex_count;
    public uint triangle_count;
    public uint byte_size;
    public uint resident;
    public uint is_root;
    public ulong last_used_frame;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2VisBufApi
{
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<ulong, Sage2VisBufSettings*, int> settings_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2VisBufSettings*, int> settings_set;
    public delegate* unmanaged[Cdecl]<ulong, Sage2VisBufStats*, int> stats_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2Vec3*, uint, int> set_streaming_foci;
    public delegate* unmanaged[Cdecl]<ulong, int> decal_clear;
    public delegate* unmanaged[Cdecl]<ulong, Sage2DecalDesc*, int> decal_add;
    public delegate* unmanaged[Cdecl]<ulong, ulong, uint*, int> cook_mesh;
    public delegate* unmanaged[Cdecl]<ulong, uint, int> build_courtyard_showcase;
    public delegate* unmanaged[Cdecl]<ulong, Sage2ClusterPageInfo*, uint, uint*, int> page_snapshot;
}
