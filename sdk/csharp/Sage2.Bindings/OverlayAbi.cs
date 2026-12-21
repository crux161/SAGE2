// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class OverlayAbi
{
    public const uint Version = 1;
    public const uint Rect = 0, Circle = 1, Ring = 2, Line = 3;
    public const uint AlignLeft = 0, AlignCenter = 1, AlignRight = 2;
    public const ulong InvalidFont = 0;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2OverlayShape
{
    public uint type;
    public float param0;
    public float param1;
    public uint flags;
    public fixed float a[2];
    public fixed float b[2];
    public fixed float color[4];
    public fixed float clip_min_max[4];
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2OverlayTextDesc
{
    public ulong font;
    public float x;
    public float y;
    public float font_size_px;
    public float max_width_px;
    public fixed float color[4];
    public uint align;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2FontMetrics
{
    public uint units_per_em;
    public uint glyph_count;
    public float ascender_em;
    public float descender_em;
    public float line_height_em;
    public float space_advance_em;
    public uint total_curves;
    public uint reserved;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2OverlayApi
{
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<ulong, Sage2StringView, ulong*, int> load_font_file;
    public delegate* unmanaged[Cdecl]<ulong, byte*, uint, ulong*, int> load_font_memory;
    public delegate* unmanaged[Cdecl]<ulong, ulong, int> destroy_font;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2FontMetrics*, int> font_metrics;
    public delegate* unmanaged[Cdecl]<ulong, int> clear;
    public delegate* unmanaged[Cdecl]<ulong, Sage2OverlayShape*, int> push_shape;
    public delegate* unmanaged[Cdecl]<ulong, Sage2OverlayTextDesc*, Sage2StringView, int> push_text;
    public delegate* unmanaged[Cdecl]<ulong, ulong, float, Sage2StringView, float*, float*, int> measure_text;
    public delegate* unmanaged[Cdecl]<ulong, uint*, uint*, int> stats_get;
}
