// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;

namespace Sage2.Bindings;

public static class GameplayAbi
{
    public const uint Version = 1;
    public const uint ShapeSphere = 0, ShapeBox = 1, ShapeCapsule = 2;
    public const uint MotionStatic = 0, MotionKinematic = 1, MotionDynamic = 2;
    public const uint InputBtnJump = 1, InputBtnReset = 2, InputBtnAction = 4;
    public const uint PropFloat = 0, PropInt = 1, PropBool = 2;
    public const uint ManifestVersion = 1;
}

/// <summary>Marks a gameplay class for compile-time Roslyn registration (zero runtime reflection).</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false, AllowMultiple = false)]
public sealed class Sage2ScriptAttribute(string displayName) : Attribute
{
    public string DisplayName { get; } = displayName;
}

/// <summary>Marks a blittable field/property for SAGE·Lab Inspector generation via Roslyn SourceGen.</summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property, Inherited = false, AllowMultiple = false)]
public sealed class Sage2InspectAttribute(string label) : Attribute
{
    public string Label { get; } = label;
    public float Min { get; set; } = -1000f;
    public float Max { get; set; } = 1000f;
    public float Step { get; set; } = 0.1f;
}

/// <summary>On a <c>ulong</c> field of a script: SyncFromEngine sets it to the GUID of this asset, such as
/// "Tree/Mesh/Leaves". A name the project does not have is a compile error, SAGE2004.</summary>
[AttributeUsage(AttributeTargets.Field, Inherited = false, AllowMultiple = false)]
public sealed class Sage2AssetRefAttribute(string id) : Attribute
{
    public string Id { get; } = id;
}

/// <summary>On a <c>string</c> field of a script: SyncFromEngine sets it to the file of this scene, such as
/// "Main". A name the project does not have is a compile error, SAGE2004.</summary>
[AttributeUsage(AttributeTargets.Field, Inherited = false, AllowMultiple = false)]
public sealed class Sage2SceneRefAttribute(string id) : Attribute
{
    public string Id { get; } = id;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2PhysicsBodyDesc
{
    public uint shape_type;
    public uint motion_type;
    public uint is_sensor;
    public uint reserved;
    public Sage2Vec3 half_extents;
    public float mass;
    public float friction;
    public float restitution;
    public float linear_damping;
    public float angular_damping;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2ContactEvent
{
    public ulong entity_a;
    public ulong entity_b;
    public Sage2Vec3 point;
    public Sage2Vec3 normal;
    public float impulse;
    public uint is_trigger;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2InputState
{
    public float move_x;
    public float move_y;
    public float look_x;
    public float look_y;
    public uint buttons;
    public uint reserved0;
    public uint reserved1;
    public uint reserved2;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2PropertyDesc
{
    public fixed byte name[32];
    public uint type;
    public uint property_index;
    public float min_value;
    public float max_value;
    public float step_value;
    public float default_value;
    public uint reserved0;
    public uint reserved1;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2ScriptTypeDesc
{
    public fixed byte name[32];
    public uint type_id;
    public uint property_count;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2ManifestHeader
{
    public fixed byte magic[8];
    public uint version;
    public uint entry_count;
    public ulong string_table_bytes;
    public ulong content_checksum;
}

[StructLayout(LayoutKind.Sequential)]
public struct Sage2ManifestEntry
{
    public ulong guid;
    public uint type;
    public uint path_offset;
    public uint path_len;
    public uint flags;
    public ulong byte_size;
    public ulong user_tag;
    public ulong content_hash_lo;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2GameplayApi
{
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2PhysicsBodyDesc*, int> physics_body_add;
    public delegate* unmanaged[Cdecl]<ulong, ulong, int> physics_body_remove;
    public delegate* unmanaged[Cdecl]<ulong, ulong, uint*, int> physics_body_exists;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2Transform*, Sage2Vec3*, Sage2Vec3*, int> physics_reset_pose;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2Vec3*, Sage2Vec3*, int> physics_get_velocities;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2Vec3*, int> physics_add_force;
    public delegate* unmanaged[Cdecl]<ulong, ulong, Sage2Vec3*, int> physics_add_impulse;
    public delegate* unmanaged[Cdecl]<ulong, float, int> physics_step;
    public delegate* unmanaged[Cdecl]<ulong, Sage2ContactEvent*, uint, uint*, int> physics_drain_contacts;
    public delegate* unmanaged[Cdecl]<ulong, int> physics_quiesce;
    public delegate* unmanaged[Cdecl]<ulong, Sage2InputState*, int> input_set;
    public delegate* unmanaged[Cdecl]<ulong, Sage2InputState*, int> input_get;
    public delegate* unmanaged[Cdecl]<ulong, Sage2StringView, uint*, int> manifest_load;
    public delegate* unmanaged[Cdecl]<ulong, int> script_clear_registry;
    public delegate* unmanaged[Cdecl]<ulong, Sage2ScriptTypeDesc*, Sage2PropertyDesc*, uint, int> script_register_type;
    public delegate* unmanaged[Cdecl]<ulong, uint*, int> script_type_count;
    public delegate* unmanaged[Cdecl]<ulong, uint, Sage2ScriptTypeDesc*, int> script_get_type;
    public delegate* unmanaged[Cdecl]<ulong, uint, uint, Sage2PropertyDesc*, int> script_get_property;
    public delegate* unmanaged[Cdecl]<ulong, uint, uint, float*, int> script_property_get_f32;
    public delegate* unmanaged[Cdecl]<ulong, uint, uint, float, int> script_property_set_f32;
}
