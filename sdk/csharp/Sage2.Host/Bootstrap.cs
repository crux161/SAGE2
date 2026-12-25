// SPDX-License-Identifier: Apache-2.0
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using System.Text;
using Sage2.Bindings;

namespace Sage2.Host;

public static unsafe class Bootstrap
{
    private sealed class GameContext(string path) : AssemblyLoadContext(isCollectible: true)
    {
        private readonly AssemblyDependencyResolver resolver = new(path);
        protected override Assembly? Load(AssemblyName name)
        {
            // One contract identity is shared with the default ALC; game-local
            // dependencies otherwise remain inside this collectible context.
            if (name.Name == typeof(Sage2GameApi).Assembly.GetName().Name)
                return typeof(Sage2GameApi).Assembly;
            string? dependency = resolver.ResolveAssemblyToPath(name);
            return dependency == null ? null : LoadFromAssemblyPath(dependency);
        }
    }

    private static GameContext? current;
    private static WeakReference? pending;
    private static ulong loads, unloads, failures;
    private static uint lastGcCycles;
    private static int ownerThread;
    private static readonly UTF8Encoding StrictUtf8 = new(false, true);

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int GetApi(uint version, uint size, Sage2ScriptHostApi* output)
    {
        try
        {
            if (output == null) return Abi.Argument;
            if (version != HostAbi.Version) return Abi.VersionMismatch;
            if (size < sizeof(Sage2ScriptHostApi)) return Abi.BufferSize;
            if (AssemblyLoadContext.GetLoadContext(typeof(Bootstrap).Assembly) != AssemblyLoadContext.Default)
                return HostAbi.InvalidState;
            if (ownerThread != 0 && ownerThread != Environment.CurrentManagedThreadId) return Abi.WrongThread;
            ownerThread = Environment.CurrentManagedThreadId;
            *output = new Sage2ScriptHostApi { abi_version = HostAbi.Version,
                struct_size = (uint)sizeof(Sage2ScriptHostApi), load = &Load, unload = &Unload, stats = &Stats };
            return Abi.Ok;
        }
        catch (Exception) { return HostAbi.ManagedFailure; }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Load(Sage2StringView path, Sage2GameApi* output)
    {
        try
        {
            if (ownerThread != Environment.CurrentManagedThreadId) return Abi.WrongThread;
            if (output == null || path.data == null || path.len == 0 || path.len > int.MaxValue || path.reserved != 0)
                return Abi.Argument;
            if (current != null || pending != null) return HostAbi.InvalidState;
            string filename = StrictUtf8.GetString(new ReadOnlySpan<byte>(path.data, (int)path.len));
            if (!Path.IsPathFullyQualified(filename) || filename.Contains('\0')) return Abi.Argument;
            if (!File.Exists(filename)) { ++failures; return Abi.NotFound; }
            return LoadIsolated(filename, output);
        }
        catch (Exception) { ++failures; return HostAbi.ManagedFailure; }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static int LoadIsolated(string path, Sage2GameApi* output)
    {
        GameContext context = new(path);
        try
        {
            Assembly assembly = context.LoadFromAssemblyPath(path);
            if (!assembly.IsCollectible) throw new InvalidOperationException("Game must be collectible");
            // The single reflective factory is isolated to this JIT-only tool.
            // Gameplay and bindings contain no reflection; the factory delegate
            // and MethodInfo never escape this noninlineable frame.
            Type type = assembly.GetCustomAttribute<Sage2GameAttribute>()?.EntryPoint
                ?? throw new InvalidOperationException("The assembly has no [assembly: Sage2Game(typeof(...))]");
            if (type.Assembly != assembly) throw new InvalidOperationException("The game entry point must be in the game assembly");
            MethodInfo method = type.GetMethod("Create", BindingFlags.Public | BindingFlags.Static)
                ?? throw new MissingMethodException("Game factory not found");
            var factory = method.CreateDelegate<Func<Sage2GameApi>>();
            Sage2GameApi game = factory();
            int result = Validate(game);
            if (result != Abi.Ok)
            {
                pending = new WeakReference(context, trackResurrection: true);
                context.Unload(); ++failures;
                return result;
            }
            current = context;
            ++loads;
            *output = game;
            return Abi.Ok;
        }
        catch (Exception)
        {
            pending = new WeakReference(context, trackResurrection: true);
            context.Unload(); ++failures;
            return HostAbi.ManagedFailure;
        }
    }

    private static int Validate(Sage2GameApi api)
    {
        if (api.abi_version != Abi.Version) return Abi.VersionMismatch;
        if (api.struct_size < sizeof(Sage2GameApi)) return Abi.BufferSize;
        return api.init == null || api.shutdown == null || api.update == null || api.fixed_update == null
            ? Abi.Argument : Abi.Ok;
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void BeginUnload()
    {
        GameContext context = current!;
        current = null;
        pending = new WeakReference(context, trackResurrection: true);
        context.Unload();
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Unload(Sage2GameApi* cleared, uint* cycles)
    {
        try
        {
            if (ownerThread != Environment.CurrentManagedThreadId) return Abi.WrongThread;
            if (cleared == null || cycles == null) return Abi.Argument;
            if (cleared->abi_version != 0 || cleared->struct_size != 0 || cleared->user_data != null ||
                cleared->init != null || cleared->shutdown != null || cleared->update != null || cleared->fixed_update != null)
                return HostAbi.InvalidState;
            if (current != null) BeginUnload();
            if (pending == null) return HostAbi.InvalidState;
            // No game objects/delegates/types appear on this frame. GC cycles
            // are bounded; an uncollected ALC blocks every subsequent load.
            for (uint i = 1; i <= 20; ++i)
            {
                GC.Collect(); GC.WaitForPendingFinalizers(); GC.Collect();
                if (!pending.IsAlive)
                {
                    pending = null; lastGcCycles = i; ++unloads; *cycles = i;
                    return Abi.Ok;
                }
            }
            lastGcCycles = 20; ++failures;
            return HostAbi.UnloadFailed;
        }
        catch (Exception) { ++failures; return HostAbi.ManagedFailure; }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Stats(Sage2ScriptHostStats* output)
    {
        try
        {
            if (ownerThread != Environment.CurrentManagedThreadId) return Abi.WrongThread;
            if (output == null) return Abi.Argument;
            *output = new Sage2ScriptHostStats { loads = loads, unloads = unloads, failures = failures,
                active = current != null ? 1u : 0u, collectible_alive = current != null || pending?.IsAlive == true ? 1u : 0u,
                last_gc_cycles = lastGcCycles };
            return Abi.Ok;
        }
        catch (Exception) { return HostAbi.ManagedFailure; }
    }
}
