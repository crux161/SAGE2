<p align="center">
  <img src="resources/images/sage2.png" width="160" alt="The SAGE2 emblem: an orange bonsai under a crescent moon">
</p>

<h1 align="center">SAGE2</h1>

SAGE2 is a C++23 engine with C# (.NET 10) gameplay, a Vulkan 1.3+ renderer, and
the Qt6 Widgets editor SAGE·Lab. A versioned C11 ABI connects the engine to both.

**Current state:** milestones M0 to M8 have passed on macOS arm64: the path
tracer, the virtualized-geometry renderer with hybrid lighting, and the streamed
open world. M9 (wind, weather, fog, water, cloth) is in progress. The first gate
of the SAGE·Lab workbench track, standalone projects, has passed too. **Linux
and Windows have not been run yet**; they wait for a test machine. The
[roadmap](docs/ROADMAP.md) holds the evidence for each milestone and what comes next.

- [Roadmap and v1 migration decisions](docs/ROADMAP.md)
- [Make your own project](docs/PROJECTS.md)
- [.NET 10 scripting and reload contract](docs/SCRIPTING.md)
- [Architecture contract](docs/decisions/0001-sage2-architecture.md) and [C11 ABI contract](docs/ABI.md)
- [Bringing in Blender scenes](docs/DCC_IMPORT.md), [biomes](docs/BIOMES.md), [ReShade effects](docs/RESHADE_FX.md)
- [Bootstrap provenance and verification](docs/BOOTSTRAP.md)
- [Independent raylib example ports and controls](examples/raylib/README.md)
- [Dependency inventory](vendor/README.md)
- [Original implementation brief](SEED.md)
- [Frozen SAGE v1 roadmap](legacy/sage/docs/ROADMAP.md)

## Check the bootstrap

Requirements: Git, Python 3.11+, CMake 3.25+, Ninja. The bootstrap does not
require a C++ compiler, .NET SDK, Qt, or a GPU.

```sh
git submodule update --init --recursive --depth 1
python3 tools/vendor.py verify
cmake --preset bootstrap
cmake --build --preset bootstrap
ctest --preset bootstrap
```

## Build the native core

Add a C++23 compiler/STL with `std::expected` support and a C11 compiler.
The standard-library probe fails configuration if std::expected is unavailable.

```sh
cmake --preset m01
cmake --build --preset m01 -j 4
ctest --preset m01
```

This builds the `sage2_engine` shared library and runs the checks that need
neither .NET nor a GPU. Use `m01-sanitize` instead for ASan/UBSan on
Clang/GCC. See the [verification report](docs/evidence/M0.1-2026-12-15.md) for
exact tested compiler commands and unexecuted Linux/Windows recipes.

## Build the managed host and headless player

```sh
python3 tools/install_dotnet.py
cmake --preset m02
cmake --build --preset m02 -j 4
ctest --preset m02
```

This installs pinned .NET 10 locally under `.cache/dotnet`, builds the same
game for CoreCLR and Native AOT, and also creates, builds and runs a standalone
project. The installer leaves system .NET and PATH unchanged. Read [SCRIPTING.md](docs/SCRIPTING.md)
for native toolchain requirements and explicit RID-lock setup on a new platform.

## Build the renderer and SAGE·Lab

Add Qt 6 (shared libraries), the Vulkan loader and validation layers, `spirv-val`
and the Slang compiler `slangc`. On macOS, `python3 tools/install_moltenvk.py`
fetches the pinned MoltenVK driver.

```sh
cmake --preset m03
cmake --build --preset m03 -j 4
ctest --preset m03
cmake --build --preset m03 --target run-lab
```

The last line starts SAGE·Lab. `python3 tools/install_lsp.py` adds the pinned C#
language server and its test; see [LANGUAGE_SERVER.md](docs/LANGUAGE_SERVER.md). To make a project of your own, read
[PROJECTS.md](docs/PROJECTS.md).

## Sources

Vendored dependencies are committed source snapshots; ordinary configuration
and verification work offline. `python3 tools/vendor.py sync` restores missing
snapshots from their exact pinned archives (network required). It refuses to
overwrite a modified snapshot. See [vendor/README.md](vendor/README.md).

`legacy/sage/` is a fresh checkout of `crux161/sage`'s live `main`, pinned at
`4bd0caded62919652bfb0170b7072fcf8f91c7a4` on 2026-12-15, with its own
Jolt and raylib submodules. No sibling working copy was copied or modified.

## Licensing

Original SAGE2 code and documentation use Apache-2.0 unless a file says
otherwise. SAGE·Lab and project files under `editor/sagelab/`, `editor/project/`
and `tools/cli/` use MPL-2.0. Vendored and
legacy code retain their own licenses. Qt remains an external dynamically
linked dependency; distributing it needs its own notices and packaging, planned
for M11. See the [architecture decision](docs/decisions/0001-sage2-architecture.md).
