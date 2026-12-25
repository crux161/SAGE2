# SAGE2

SAGE2 is a fresh C++23 engine with C# (.NET 10) gameplay, a Vulkan 1.3+
renderer, and the Qt6 Widgets SAGE·Lab editor. A versioned C11 ABI connects
the engine to both consumers. Development follows one finished visual showcase
before expanding into broader gameplay and authoring systems.

**Current state: M0.1 native core and M0.2 dual-mode C# hosting implemented
and verified on macOS arm64.** M0.3 Vulkan/SDL/Qt presentation is next.

- [Roadmap and v1 migration decisions](docs/ROADMAP.md)
- [Bootstrap provenance, verification, and next steps](docs/BOOTSTRAP.md)
- [Architecture contract](docs/decisions/0001-sage2-architecture.md)
- [Independent raylib example ports and controls](examples/raylib/README.md)
- [Dependency inventory](vendor/README.md)
- [C11 ABI contract](docs/ABI.md)
- [M0.1 verification](docs/evidence/M0.1-2026-12-15.md)
- [.NET 10 scripting and reload contract](docs/SCRIPTING.md)
- [M0.2 verification](docs/evidence/M0.2-2026-12-15.md)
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

This builds the `sage2_engine` shared library and runs the five M0.1 checks
plus both bootstrap checks. Use `m01-sanitize` instead for ASan/UBSan on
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
game for CoreCLR and Native AOT, and runs all 11 gate/bootstrap CTests. The
installer leaves system .NET and PATH unchanged. Read [SCRIPTING.md](docs/SCRIPTING.md)
for native toolchain requirements and explicit RID-lock setup on a new platform.

Vendored dependencies are committed source snapshots; ordinary configuration
and verification work offline. `python3 tools/vendor.py sync` restores missing
snapshots from their exact pinned archives (network required). It refuses to
overwrite a modified snapshot. See [vendor/README.md](vendor/README.md).

`legacy/sage/` is a fresh checkout of `crux161/sage`'s live `main`, pinned at
`4bd0caded62919652bfb0170b7072fcf8f91c7a4` on 2026-12-15, with its own
Jolt and raylib submodules. No sibling working copy was copied or modified.

## Licensing

Original SAGE2 code and documentation use Apache-2.0 unless a file says
otherwise. SAGE·Lab files under `editor/sagelab/` use MPL-2.0. Vendored and
legacy code retain their own licenses. Qt remains an external dynamically
linked dependency; its distribution obligations require their own notices and
packaging work at M0.3. See the [architecture decision](docs/decisions/0001-sage2-architecture.md).
