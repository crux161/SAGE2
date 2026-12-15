// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;
namespace Sage2.Bindings;
public static class GraphicsAbi
{
    public const uint Version = 1;
    public const int Unsupported = 200, Error = 201, SurfaceLost = 202, State = 203;
}
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2GraphicsConfig
{
    public uint abi_version, struct_size;
    public ulong get_instance_proc_addr;
    public Sage2StringView* extensions;
    public uint extension_count, enable_validation;
}
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2GraphicsInfo
{
    public uint abi_version, struct_size;
    public ulong instance;
    public uint api_version, driver_version, vendor_id, device_id;
    public uint dynamic_rendering, synchronization2, runtime_descriptor_array;
    public uint partially_bound, nonuniform_sampled_images, max_sampled_images;
    public uint portability_enumeration, portability_subset, validation_enabled, sync_validation;
    public ulong frames, draw_calls, swapchain_rebuilds, surface_attaches;
    public ulong validation_errors, validation_warnings, vma_bytes;
    public fixed byte device_name[256];
    public fixed byte diagnostic[512];
}
[StructLayout(LayoutKind.Sequential)]
public struct Sage2GraphicsFrame
{
    public ulong frame_index;
    public uint width, height, draw_count, skipped, captured_bytes, reserved;
}
[StructLayout(LayoutKind.Sequential)]
public struct Sage2SceneItem
{
    public ulong entity;
    public Sage2Transform transform;
    public Sage2Renderable renderable;
    public uint has_renderable, reserved;
}
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2GraphicsApi
{
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<ulong, Sage2GraphicsConfig*, int> create;
    public delegate* unmanaged[Cdecl]<ulong, int> destroy;
    public delegate* unmanaged[Cdecl]<ulong, ulong, int> attach_surface;
    public delegate* unmanaged[Cdecl]<ulong, int> detach_surface;
    public delegate* unmanaged[Cdecl]<ulong, uint, uint, uint, Sage2GraphicsFrame*, int> draw;
    public delegate* unmanaged[Cdecl]<ulong, Sage2GraphicsInfo*, int> info;
    public delegate* unmanaged[Cdecl]<ulong, byte*, uint, uint*, int> read_pixels;
    public delegate* unmanaged[Cdecl]<ulong, Sage2SceneItem*, uint, uint*, int> scene_items;
    public delegate* unmanaged[Cdecl]<ulong, Sage2AssetInfo*, uint, uint*, int> asset_items;
}
