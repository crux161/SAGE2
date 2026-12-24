// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class ViewportAbi
{
    public const uint Version = 1;
    public const uint GizmoNone = 0, GizmoTranslate = 1, GizmoRotate = 2, GizmoScale = 3;
    public const uint AxisNone = 0, AxisX = 1, AxisY = 2, AxisZ = 3;
    public const uint PickNothing = 0, PickEntity = 1, PickGizmo = 2, PickWorld = 3;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2ViewportOverlay
{
    public ulong selected_entity;
    public uint gizmo_mode;
    public uint hovered_axis;
    public uint active_axis;
    public uint show_outline;
    public float gizmo_scale;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2PickResult
{
    public ulong entity;
    public Sage2Vec3 world_pos;
    public Sage2Vec3 world_normal;
    public float distance;
    public uint gizmo_axis;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2WorldPickResult
{
    public ulong entity;
    public Sage2WorldPosition position;
    public Sage2Vec3 normal;
    public float distance;
    public uint gizmo_axis;
    public uint hit;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2ViewportApi
{
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<ulong, Sage2ViewportOverlay*, int> overlay_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2ViewportOverlay*, int> overlay_set;
    public delegate* unmanaged[Cdecl]<ulong, float, float, float, Sage2PickResult*, int> pick_ray;
    public delegate* unmanaged[Cdecl]<ulong, ulong, uint, uint, float, float, float, float, float, Sage2Transform*, int> gizmo_drag;
    public delegate* unmanaged[Cdecl]<ulong, float, float, float, Sage2WorldPickResult*, int> pick_ray_world;
    public delegate* unmanaged[Cdecl]<ulong, ulong, uint, uint, float, float, float, float, float, Sage2WorldTransform*, int> gizmo_drag_world;
}
