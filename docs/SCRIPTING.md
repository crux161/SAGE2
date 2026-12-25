# .NET 10 scripting — M0.2

The headless `sage2_player` runs the same C# gameplay source in two modes:
CoreCLR with collectible game assemblies for development, or a self-contained
Native AOT shared library for shipping. Both use the unchanged engine
[C11 ABI v1](../include/sage2/sage2_abi.h). Neither mode includes a renderer.

## Install and build

```sh
python3 tools/install_dotnet.py
cmake --preset m02
cmake --build --preset m02 -j 4
ctest --preset m02
```

The installer selects the native OS/architecture, verifies Microsoft's archive
SHA512 from [sdk/dotnet-sdk.json](../sdk/dotnet-sdk.json), and installs SDK
**10.0.405** with runtime **10.0.16** into `.cache/dotnet/`. It does not modify
the global .NET installation or PATH. CMake prefers that local installation;
use `-DSAGE2_DOTNET=/absolute/path/to/dotnet` to select another copy of the
**same pinned SDK**. `global.json` disables SDK roll-forward. The host runtime
config pins runtime 10.0.16 with roll-forward disabled too.

Normal builds use locked NuGet restores, followed by `--no-restore` compilation
and publishing. `NuGet.Config` names only nuget.org and places package cache
files under `.cache/nuget/packages/`. Checked-in locks record package versions
and content hashes. The first setup/build requires network access; subsequent
builds can use those caches. CMake configuration does not install an SDK,
restore packages or fetch source code.

The checked-in native AOT locks qualify `osx-arm64`. On a new x64/arm64 Linux,
Windows or Intel macOS host, explicitly generate/review that host's RID locks
before the ordinary locked build. For example, on Linux x64:

```sh
python3 tools/install_dotnet.py
cmake --preset m02
python3 tools/build_managed.py --dotnet .cache/dotnet/dotnet \
  --build build/m02 --rid linux-x64 --update-locks
cmake --build --preset m02 -j 4
ctest --preset m02
```

Windows PowerShell uses `py -3` and `.cache/dotnet/dotnet.exe`, with RID
`win-x64` or `win-arm64`. Intel macOS uses `osx-x64`; Linux arm64 uses
`linux-arm64`. Cross-compiling and other RIDs (including musl) are not configured.
The build refuses a missing platform lock in normal locked mode. Commit new
platform locks only after reviewing the restored versions and local results.
These hosts have not been executed by the macOS arm64 verification report.

Prerequisites besides the SDK: C++23/C11 tools from M0.1, Ninja, Python 3.11+
and native AOT toolchain dependencies for the actual OS. macOS needs Xcode
command-line tools; Windows needs a suitable Visual Studio developer environment
and dumpbin; Linux needs its native linker, development libraries, ldd and nm.
The managed build selects `/usr/bin` tools first on macOS so GNU `strip` on PATH
cannot intercept Native AOT's Apple-specific stripping command. This environment
adjustment is confined to the managed build process.

## Projects and boundary

| Project | Role |
| --- | --- |
| `Sage2.Bindings` | Sequential unmanaged mirrors of every engine and host POD; explicit `delegate* unmanaged[Cdecl]` pointers |
| `Sage2.Host` | CoreCLR-only default-ALC bootstrap, collectible game loading/unloading and weak-reference proof |
| `Sage2.SampleGame` | One reflection-free gameplay implementation used in both execution modes |
| `Sage2.AbiProbe` | Measures actual sizeof/alignment/offsets/constants; built for both CoreCLR and Native AOT |
| `Sage2.SourceGen` | Source generators and the analyzer: script registration, constants for assets and scenes, `SAGE2001`–`SAGE2006` ([list](PROJECTS.md#messages-from-the-compiler)) |
| `Sage2.CodeFixes` | Quick fixes for editors. Separate, because they need Roslyn's Workspaces library, which the compiler does not have. The pinned SDK holds it in `DotnetTools/dotnet-format` |
| `Sage2.SourceGen.Tests` | Tests of the two above, in one process |

Bindings, gameplay and ABI probes enable `IsAotCompatible`, `EnableTrimAnalyzer`
and `EnableAotAnalyzer`. Warnings and trim/AOT diagnostics are errors. The
JIT-only host is not AOT-compatible: its single reflective factory lookup is
confined to development loading. Gameplay and bindings contain no reflection
or dynamic native-library resolution. AOT exports explicitly name Cdecl through
`UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])`.

The game holds only a copied engine table and uint64 entity/asset handles. C++
owns the EnTT entities and asset pools; shutdown calls back into C++ to destroy
the game's entity. Bulk transform reads use flat caller-owned unmanaged arrays.
No managed object or owning allocator crosses the engine boundary.

## Development host lifetime

The C++ [CoreClrHost](../runtime/player/script_host.hpp) discovers hostfxr using
nethost from the pinned SDK's native hosting pack: the static helper on Unix,
or the import library plus copied `nethost.dll` on Windows. The latter avoids
static-helper CRT configuration mismatches. Hostfxr initializes CoreCLR using
`Sage2.Host.runtimeconfig.json`. The `hdt_load_assembly` and
`hdt_get_function_pointer` delegates load the bootstrap and shared bindings into
**AssemblyLoadContext.Default**. The bootstrap verifies its own context before
issuing its table. Using the component loader's separate context would fail
that check.

The narrow [host C11 extension](../include/sage2/sage2_host_abi.h) has its own
version/size prefix and explicit Cdecl load/unload/stats pointers. The engine
ABI itself is unchanged. The host permits one active game ALC per process and
confines operations to its owning thread. The C++ wrapper checks its thread
before lifecycle mutation; managed entry points independently enforce theirs.

A game names its entry type with one assembly attribute,
`[assembly: Sage2Game(typeof(EntryPoint))]`. The type must be in the game
assembly itself. Its factory is `Create()`: public static, no arguments, returns
`Sage2GameApi`, allocates no native-owned state and does not initialize gameplay. The host resolves it once inside a
noninlineable load frame. The collectible loader shares the default bindings
assembly for contract identity and resolves game-local dependencies inside the
collectible context. Factory delegates, reflection objects and exceptions are
not stored in the default context after returning.

A reload follows this exact sequence on the owner thread:

1. Quiesce calls into the game. The M0.2 fixture has no background game workers.
2. Call the old `game.shutdown(user_data)`, which releases its entity and clears
   its static engine table/handles.
3. Set the authoritative native `Sage2GameApi` to zero, including all function
   pointers and user data. Every external table copy must be quiesced/cleared too.
4. Call the host unload entry point with that zeroed table. It refuses a live
   table before dropping any assembly root.
5. A noninlineable helper drops the active strong reference and calls
   `AssemblyLoadContext.Unload()`. A bounded GC/finalizer loop requires the
   resurrection-tracking `WeakReference` to die.
6. Only after collection succeeds can another assembly be loaded and initialized.

A failed load that created an ALC leaves it pending collection; another load is
blocked until an explicit unload confirms collection. Missing files that never
created an ALC return a not-found error without entering that state. An unload
failure leaves the native table zero and the host pending, so a retry can prove
collection; it cannot resume the old game or bypass the failure with a new load.
The host stats report successful loads, collected contexts (including failed-load
cleanup), failures, active/weak-reference state and the latest GC cycle count.

All unmanaged managed-code entry points contain exceptions and return integer
status codes (or perform best-effort void shutdown). ALC unloading is cooperative;
real games must stop their threads/tasks and release handles before shutdown
returns. The fixture establishes that behavior only for this single-threaded
sample. It does not prove arbitrary user code can be forcibly unloaded.

## Shipping mode

`dotnet publish` uses `PublishAot=true` and `NativeLib=Shared` on the sample game.
The resulting library exports `sage2_game_get_api(version, size, out_table)`;
it negotiates the engine ABI and returns the same lifecycle table used by JIT.
The native player loads the shared library and executes callbacks without
CoreCLR, hostfxr or a managed bootstrapper. It retains the library until process
exit: unloading Native AOT libraries with dlclose/FreeLibrary is unsupported.
Static Native AOT linkage is not claimed by this implementation.

The shipping CTest deliberately points all DOTNET_ROOT variants at a nonexistent
directory, verifies CoreCLR is absent from the process before and after the run,
and inspects the AOT artifact's native export and link dependencies. Runtime
licenses/notices from the selected SDK are copied to `build/m02/managed/notices/`.
The SDK and compiled binaries remain local build dependencies/artifacts, not
vendored source or automatically published distributions.

## Run the current fixture directly

On the verified macOS arm64 host:

```sh
build/m02/runtime/player/sage2_player --aot \
  build/m02/managed/aot/Sage2.SampleGame.dylib

build/m02/runtime/player/sage2_player --coreclr .cache/dotnet \
  build/m02/managed/host/Sage2.Host.dll \
  build/m02/managed/game-v1/Sage2.SampleGame.dll \
  build/m02/managed/game-v2/Sage2.SampleGame.dll \
  build/m02/managed/game-bad-abi/Sage2.SampleGame.dll
```

The fixture provisions one native mesh asset with a GUID above 2^53. Each game
creates a native entity with a 64-bit EnTT ID, finds that asset through the ABI,
and runs 60 update/fixed-update pairs. Version 1 moves X to approximately 1;
version 2 moves X to approximately 2; both move Y to approximately 2. The host
checks actual native transforms, exact ticks, lifecycle messages, stale-entity
rejection after shutdown and the asset's continued liveness after every reload.
This initial player is a headless verification executable, not a general game
launcher or the future SDL window loop.

## Run a standalone project without a window

For a [standalone project](PROJECTS.md), the player loads its scripts, runs the
given number of ticks and prints where each entity ended. The CoreCLR mode does
so twice, with an unload in between.

```sh
sage2_player --run-aot LIBRARY TICKS
sage2_player --run-coreclr DOTNET_ROOT HOST_DLL GAME_DLL TICKS
```

See [M0.2 evidence](evidence/M0.2-2026-12-15.md) for measured results. Source
references: [Microsoft native hosting](https://learn.microsoft.com/en-us/dotnet/core/tutorials/netcore-hosting),
[cooperative unload guidance](https://learn.microsoft.com/en-us/dotnet/standard/assembly/unloadability),
[Native AOT library restrictions](https://learn.microsoft.com/en-us/dotnet/core/deploying/native-aot/libraries),
and the pinned [default-ALC hosting implementation](https://github.com/dotnet/runtime/blob/v10.0.16/src/libraries/System.Private.CoreLib/src/Internal/Runtime/InteropServices/ComponentActivator.cs).
