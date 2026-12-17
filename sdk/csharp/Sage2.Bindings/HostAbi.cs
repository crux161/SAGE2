// SPDX-License-Identifier: Apache-2.0
using System.Runtime.InteropServices;
namespace Sage2.Bindings;

public static class HostAbi
{
    public const uint Version = 1;
    public const int UnloadFailed = 100, ManagedFailure = 101, InvalidState = 102;
}
[StructLayout(LayoutKind.Sequential)]
public struct Sage2ScriptHostStats
{
    public ulong loads, unloads, failures;
    public uint active, collectible_alive, last_gc_cycles, reserved;
}
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Sage2ScriptHostApi
{
    public uint abi_version, struct_size;
    public delegate* unmanaged[Cdecl]<Sage2StringView, Sage2GameApi*, int> load;
    public delegate* unmanaged[Cdecl]<Sage2GameApi*, uint*, int> unload;
    public delegate* unmanaged[Cdecl]<Sage2ScriptHostStats*, int> stats;
}
