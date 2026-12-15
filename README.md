# SAGE2

SAGE2 is a fresh C++23 engine with C# (.NET 10) gameplay, a Vulkan 1.3+
renderer, and the Qt6 Widgets SAGE·Lab editor. A versioned C11 ABI connects
the engine to both consumers. Development follows one finished visual showcase
before expanding into broader gameplay and authoring systems.

**Current state: repository bootstrap and roadmap. Milestone 0 implementation
has not started.** There is no runnable SAGE2 player or editor yet.

- [Roadmap and v1 migration decisions](docs/ROADMAP.md)
- [Bootstrap provenance, verification, and next steps](docs/BOOTSTRAP.md)
- [Architecture contract](docs/decisions/0001-sage2-architecture.md)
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
