# Headless player — M0.2

`sage2_player` runs the shared sample game through either Native AOT or CoreCLR
hosting. It consumes only the engine's public C11 headers. `script_host.cpp`
contains the reusable nethost/hostfxr loader and owner-thread reload wrapper;
`main.cpp` is the current 60-tick verification fixture. SDL/Vulkan presentation
begins in M0.3.

```sh
python3 tools/install_dotnet.py
cmake --preset m02
cmake --build --preset m02 -j 4
ctest --preset m02
```

See [SCRIPTING.md](../../docs/SCRIPTING.md) for direct commands and the
[gate report](../../docs/evidence/M0.2-2026-12-15.md) for results. Native AOT
libraries are retained until process exit. Development reload always shuts
down and zeroes native pointers before unloading; collection must be proven
before the next assembly is accepted. Both native wrapper and managed host
reject calls from the wrong owner thread.
