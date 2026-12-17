# C# SDK — M0.2

.NET SDK 10.0.405 / runtime 10.0.16, selected by the root `global.json` and
[sdk manifest](../dotnet-sdk.json). Install locally with
`python3 tools/install_dotnet.py`, then build/test with the `m02` CMake presets.

| Project | Responsibility |
| --- | --- |
| `Sage2.Bindings` | Sequential C11 POD mirrors and explicit Cdecl unmanaged pointers |
| `Sage2.Host` | Default-ALC CoreCLR bootstrap; collectible game loading/unloading |
| `Sage2.SampleGame` | Shared gameplay source for JIT and Native AOT modes |
| `Sage2.AbiProbe` | C11/CoreCLR/Native AOT sizeof/alignment/offset/constant parity |
| `Sage2.SourceGen` | Project stub; real Roslyn registration deferred to M2 |

Bindings/game/probes enforce AOT and trim analyzers. Only the development host
uses reflection, once to locate a factory in a collectible assembly. Native
memory and entity/asset ownership stay on the C++ side of the C11 engine ABI.

Read [SCRIPTING.md](../../docs/SCRIPTING.md) for package locks, execution modes,
thread/lifetime rules, the shutdown → zero table → unload → GC-proof handshake,
and native-host recipes. The [verification report](../../docs/evidence/M0.2-2026-12-15.md)
records the qualified macOS arm64 result and unverified platform limits.
