// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class Abi
{
    public const uint Version = 1;
    public const int Ok = 0, Argument = 1, VersionMismatch = 2, BufferSize = 3,
        NotFound = 4, InvalidHandle = 5, AssetTypeMismatch = 6, AlreadyExists = 7,
        Capacity = 8, WrongThread = 9, InvalidEngine = 10;
    public const uint Mesh = 1, Texture = 2, Material = 3, Shader = 4;
    public const uint Info = 0, Warning = 1, Error = 2;
    public const ulong InvalidEntity = ulong.MaxValue, InvalidAsset = 0, InvalidEngineToken = 0;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2StringView { public byte* data; public uint len, reserved; }
[StructLayout(LayoutKind.Sequential)]
public struct Sage2Vec3 { public float x, y, z; }
[StructLayout(LayoutKind.Sequential)]
public struct Sage2Quat { public float x, y, z, w; }
[StructLayout(LayoutKind.Sequential)]
public struct Sage2Transform { public Sage2Vec3 position; public Sage2Quat rotation; public Sage2Vec3 scale; }
[StructLayout(LayoutKind.Sequential)]
public struct Sage2Renderable { public ulong mesh, material; }
[StructLayout(LayoutKind.Sequential)]
public struct Sage2AssetData { public ulong byte_size, user_tag; }
[StructLayout(LayoutKind.Sequential)]
public struct Sage2AssetInfo
{
    public ulong guid, handle;
    public Sage2AssetData data;
    public uint type, reserved;
}
[StructLayout(LayoutKind.Sequential)]
public struct Sage2Timing
{
    public double elapsed_seconds;
    public ulong tick_index;
    public float delta_seconds;
    public uint reserved;
}
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2EngineConfig
{
    public uint abi_version, struct_size, max_entities, max_assets_per_type;
    public delegate* unmanaged[Cdecl]<void*, uint, Sage2StringView, void> log_callback;
    public void* log_user_data;
}
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2EngineApi
{
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<Sage2EngineConfig*, ulong*, int> create;
    public delegate* unmanaged[Cdecl]<ulong, int> destroy;
    public delegate* unmanaged[Cdecl]<ulong, uint, Sage2StringView, int> log;
    public delegate* unmanaged[Cdecl]<ulong, ulong*, int> entity_create;
    public delegate* unmanaged[Cdecl]<ulong, ulong, int> entity_destroy;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2Transform*, int> transform_get;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2Transform*, int> transform_set;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2Renderable*, int> renderable_get;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2Renderable*, int> renderable_set;
    public delegate* unmanaged[Cdecl]<ulong, ulong*, uint, Sage2Transform*, int> transforms_read;
    public delegate* unmanaged[Cdecl]<ulong, ulong, uint, Sage2AssetData*, ulong*, int> asset_create;
    public delegate* unmanaged[Cdecl]<ulong, ulong, int> asset_destroy;
    public delegate* unmanaged[Cdecl]<ulong, ulong, uint, ulong*, int> asset_find;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2AssetInfo*, int> asset_get_info;
    public delegate* unmanaged[Cdecl]<ulong, float, int> advance_time;
    public delegate* unmanaged[Cdecl]<ulong, Sage2Timing*, int> timing_get;
}
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2GameApi
{
    public uint abi_version, struct_size;
    public void* user_data;
    public delegate* unmanaged[Cdecl]<void*, Sage2EngineApi*, ulong, int> init;
    public delegate* unmanaged[Cdecl]<void*, void> shutdown;
    public delegate* unmanaged[Cdecl]<void*, float, int> update;
    public delegate* unmanaged[Cdecl]<void*, float, int> fixed_update;
}
