// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class SplineAbi
{
    public const uint Version = 1;
    public const uint WrapStop = 0, WrapLoop = 1, WrapReverse = 2;
    public const uint ExtrudeRoad = 0, ExtrudeTube = 1;
    public const ulong InvalidSpline = 0;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2SplineDesc
{
    public uint closed;
    public uint flip_normals;
    public float spacing;
    public float auto_control_length;
    public float global_twist_deg;
    public float reserved0;
    public uint reserved1;
    public uint reserved2;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2SplineBounds
{
    public Sage2Vec3 min_pt;
    public float total_length;
    public Sage2Vec3 max_pt;
    public uint sample_count;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2SplineSample
{
    public Sage2Vec3 position;
    public float distance;
    public Sage2Vec3 tangent;
    public float time;
    public Sage2Vec3 normal;
    public float closest_distance;
    public Sage2Vec3 binormal;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2SplineExtrudeDesc
{
    public uint kind;
    public uint radial_segments;
    public uint cap_ends;
    public uint reserved;
    public float width_or_radius;
    public float thickness;
    public float uv_scale;
    public float reserved_f;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2SplineApi
{
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<ulong, Sage2Vec3*, uint, Sage2SplineDesc*, ulong*, int> create_from_anchors;
    public delegate* unmanaged[Cdecl]<ulong, ulong, int> destroy;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2SplineBounds*, int> bounds_get;
    public delegate* unmanaged[Cdecl]<ulong, ulong, float, uint, Sage2SplineSample*, int> sample_distance;
    public delegate* unmanaged[Cdecl]<ulong, ulong, float, uint, Sage2SplineSample*, int> sample_time;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2Vec3*, Sage2SplineSample*, int> closest_point;
    public delegate* unmanaged[Cdecl]<ulong, ulong, ulong, Sage2SplineExtrudeDesc*, ulong*, int> create_mesh_asset;
    public delegate* unmanaged[Cdecl]<Sage2Vec3*, Sage2Vec3*, Sage2Vec3*, Sage2Vec3*, float, Sage2Vec3*, Sage2Vec3*, int> evaluate_cubic_cpu;
}
