// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;
namespace Sage2.Bindings;
public static class SceneAbi { public const uint Version=1; public const uint NoIndex=uint.MaxValue; public const uint TagCollider=1,TagLod=2;
    public const uint ColliderConvexHull=1,ColliderMesh=2,ColliderBox=3,ColliderSphere=4,ColliderCapsule=5; }
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2SceneNode {
    public ulong entity, parent;
    public uint node_index, primitive_index;
    public fixed float local_matrix[16];
    public fixed float world_matrix[16];
}
[StructLayout(LayoutKind.Sequential)]
public struct Sage2SceneTags { public uint flags,collider_shape,lod_tier,reserved; }
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2SceneApi {
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<ulong,ulong,Sage2StringView,float,ulong*,int> import_gltf;
    public delegate* unmanaged[Cdecl]<ulong,ulong,Sage2SceneNode*,uint,uint*,int> nodes;
    public delegate* unmanaged[Cdecl]<ulong,ulong,ulong,int> parent_set;
    public delegate* unmanaged[Cdecl]<ulong,ulong,Sage2StringView,int> metadata_set;
    public delegate* unmanaged[Cdecl]<ulong,ulong,byte*,uint,uint*,int> metadata_read;
    public delegate* unmanaged[Cdecl]<ulong,ulong,int> unload;
    public delegate* unmanaged[Cdecl]<ulong,ulong,Sage2SceneTags*,int> tags_get;
    public delegate* unmanaged[Cdecl]<ulong,ulong,Sage2SceneTags*,int> tags_set;
}
