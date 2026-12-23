// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class FxAbiConstants
{
    public const uint AbiVersion = 1;
    public const ulong InvalidEffect = 0;
    public const uint TypeBool = 0;
    public const uint TypeInt = 1;
    public const uint TypeUint = 2;
    public const uint TypeFloat = 3;
}

/// <summary>32-bit components; booleans are 0 or 1 in as_uint.</summary>
[StructLayout(LayoutKind.Explicit)]
public unsafe struct Sage2FxValue
{
    [FieldOffset(0)] public fixed float as_float[16];
    [FieldOffset(0)] public fixed int as_int[16];
    [FieldOffset(0)] public fixed uint as_uint[16];
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2FxSettings
{
    public uint enabled;
    public uint auto_reload;
    public float depth_far_plane;
    public uint overlay_open;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2FxPointer
{
    public float x;
    public float y;
    public float wheel;
    public uint buttons;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2FxEffectInfo
{
    public ulong id;
    public uint compiled;
    public uint running;
    public uint techniques;
    public uint uniforms;
    public uint textures;
    public float compile_ms;
    public fixed byte name[64];
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2FxTechniqueInfo
{
    public ulong effect;
    public uint enabled;
    public uint passes;
    public uint hidden;
    public float gpu_ms;
    public fixed byte name[64];
    public fixed byte label[64];
    public fixed byte tooltip[256];
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2FxUniformInfo
{
    public uint type;
    public uint rows;
    public uint cols;
    public uint array_length;
    public uint components;
    public uint engine_driven;
    public float min_value;
    public float max_value;
    public float step_value;
    public uint reserved;
    public Sage2FxValue default_value;
    public fixed byte name[64];
    public fixed byte label[64];
    public fixed byte type_hint[16];
    public fixed byte category[64];
    public fixed byte tooltip[256];
    public fixed byte items[512];
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2FxStats
{
    public uint effects;
    public uint failed_effects;
    public uint techniques;
    public uint enabled_techniques;
    public uint passes;
    public uint backbuffer_copies;
    public uint textures;
    public uint reloads;
    public ulong texture_bytes;
    public float gpu_ms;
    public float compile_ms;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2FxApi
{
    public uint abi_version;
    public uint struct_size;
    public delegate* unmanaged[Cdecl]<ulong, Sage2FxSettings*, int> settings_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2FxSettings*, int> settings_set;
    public delegate* unmanaged[Cdecl]<ulong, Sage2StringView, int> add_search_path;
    public delegate* unmanaged[Cdecl]<ulong, Sage2StringView, Sage2StringView, int> set_definition;
    public delegate* unmanaged[Cdecl]<ulong, Sage2StringView, ulong*, int> load;
    public delegate* unmanaged[Cdecl]<ulong, ulong, int> unload;
    public delegate* unmanaged[Cdecl]<ulong, ulong, int> reload;
    public delegate* unmanaged[Cdecl]<ulong, Sage2FxEffectInfo*, uint, uint*, int> effects;
    public delegate* unmanaged[Cdecl]<ulong, Sage2FxTechniqueInfo*, uint, uint*, int> techniques;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2StringView, uint, int> technique_enable;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2StringView, uint, int> technique_move;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2FxUniformInfo*, uint, uint*, int> uniforms;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2StringView, uint*, int> uniform_find;
    public delegate* unmanaged[Cdecl]<ulong, ulong, uint, uint, uint, Sage2FxValue*, int> uniform_get;
    public delegate* unmanaged[Cdecl]<ulong, ulong, uint, uint, uint, Sage2FxValue*, int> uniform_set;
    public delegate* unmanaged[Cdecl]<ulong, ulong, uint, int> uniform_reset;
    public delegate* unmanaged[Cdecl]<ulong, Sage2FxPointer*, int> pointer_set;
    public delegate* unmanaged[Cdecl]<ulong, ulong, byte*, uint, uint*, int> log;
    public delegate* unmanaged[Cdecl]<ulong, Sage2FxStats*, int> stats;
    public delegate* unmanaged[Cdecl]<ulong, Sage2StringView, int> preset_save;
    public delegate* unmanaged[Cdecl]<ulong, Sage2StringView, int> preset_load;
}
