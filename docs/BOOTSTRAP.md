# Bootstrap handoff and verification — 2026-12-15

Historical bootstrap report. The subsequent [M0.1 implementation report](evidence/M0.1-2026-12-15.md)
supersedes the native-core status and next-task statements below. Import and
dependency provenance remain unchanged.

This task delivered repository bootstrap and the new roadmap. The user selected
**“Bootstrap and roadmap first; leave M0 implementation as the next task.”**
Accordingly, there is no implemented C11 engine ABI, AssetPool, C# host, player
or Qt editor yet. `SEED.md` is preserved unchanged as the implementation brief.

## Delivered

- Initialized a new local Git repository on `main`, separate from the v1 repo.
  No SAGE2 remote is configured and nothing was pushed.
- Cloned live `https://github.com/crux161/sage.git` `main` fresh and pinned
  it as `legacy/sage/` at `4bd0caded62919652bfb0170b7072fcf8f91c7a4`.
  Initialized its exact Jolt and raylib submodule revisions. The sibling
  `../sage` and `../sage-lab` working copies were not modified.
- Added [baseline provenance and hashes](migration/sage1-baseline.json),
  a [human-readable import record](migration/SAGE1_BASELINE.md), and an offline
  check of actual checkout revision, tree, origin, clean state and references.
- Vendored 12 unmodified source snapshots with archive/tree SHA256 pins,
  retained licenses, an [inventory](../vendor/README.md), and a verifier/restore
  tool. These are committed local sources, not download-only declarations.
- Created the directory scaffold for engine/public ABI, C# SDK, player and
  editor. The directory READMEs describe work still to implement.
- Wrote the canonical [roadmap](ROADMAP.md), root roadmap entry point, and
  [architecture decision](decisions/0001-sage2-architecture.md). The roadmap
  maps all major v1 tracks into retained lessons, replacement foundations or
  deferred work, then defines M0.1 → M0.2 → M0.3 → M1 → M2 acceptance gates.
- Added Apache-2.0 as the default original-code license and MPL-2.0 for
  `editor/sagelab/`. External Qt distribution notices remain M0.3 work.

## Commands actually executed on this macOS host

```sh
# Import, before registering the checkout as the local legacy/sage submodule:
git ls-remote --exit-code https://github.com/crux161/sage.git refs/heads/main
git clone --depth 1 --single-branch --branch main \
  https://github.com/crux161/sage.git /tmp/sage2-v1-main

# After import and submodule registration:
git -C legacy/sage submodule update --init --depth 1
git -C legacy/sage submodule status --recursive
python3 tools/vendor.py verify
python3 tools/check_bootstrap.py
cmake --preset bootstrap
cmake --build --preset bootstrap
ctest --preset bootstrap
```

The import used a temporary clone before moving it to `legacy/sage` and
absorbing its Git directory into the parent submodule metadata. The temporary
path is not needed for future checkouts. The original remote `main` tip was
checked again after import and matched the pinned revision.

| Check | Observed result |
| --- | --- |
| Fresh v1 checkout | Expected revision/tree/origin; clean; both submodules at expected commits |
| Snapshot verification | 12/12 snapshots, 3,096 retained files matched recorded hashes |
| CMake configure/build | Successful; build runs `bootstrap-check`, no native engine compilation |
| CTest | **2/2 passed**: `bootstrap.vendor-integrity`, `bootstrap.legacy-provenance` |
| Missing-dependency restore probe | Restored volk from its exact remote archive into a temporary directory; archive/tree hashes matched |
| Corruption/refusal probes | After altering the temporary volk header, both verification and restore rejected it; real snapshots were untouched |
| V1 engine tests | Not run; historical reports were read only |
| SAGE2 M0.1/M0.2/M0.3 | Not implemented or run |
| Linux/Windows execution | Not run; reproduction recipes below |

The restore/corruption probes called `tools/vendor.py`'s `sync`/`verify`
functions in a disposable temporary directory, using the checked-in volk
manifest entry. They did not remove or mutate the real vendored directory.

## Reproduce the bootstrap

From the repository root on **macOS or Linux**, with Git, Python 3.11+,
CMake 3.25+ and Ninja installed:

```sh
git submodule update --init --recursive --depth 1
python3 tools/vendor.py verify
python3 tools/check_bootstrap.py
cmake --preset bootstrap
cmake --build --preset bootstrap
ctest --preset bootstrap
```

On **Windows PowerShell**, with the same tools available on PATH:

```powershell
git submodule update --init --recursive --depth 1
py -3 tools/vendor.py verify
py -3 tools/check_bootstrap.py
cmake --preset bootstrap
cmake --build --preset bootstrap
ctest --preset bootstrap
```

The same compiler-free Ninja preset is portable across these hosts; only
macOS execution was observed in this task. To restore missing source
snapshots use `python3 tools/vendor.py sync` (Windows: `py -3 ...`), requiring
network access. Ordinary configure/build/CTest checks never fetch sources.
All M0 build/run commands must be supplied with the actual implementation;
the bootstrap preset cannot build a future engine by itself.

## Toolchain observations for the next task

These are preflight observations, **not** integration or GPU qualification:

| Tool | Observed state |
| --- | --- |
| Python / CMake / Ninja | 3.15.2 / 4.5.1 / 1.13.2 |
| Default `clang++` | Homebrew Clang 23.1.7, arm64 macOS |
| `/usr/bin/clang++` | Apple Clang 21.0.0 |
| `dotnet --info` | .NET 8.0.11 arm64 runtime; **no SDKs installed** |
| Qt config present | Qt 6.12.1; shared target/module checks have not run |
| `slangc -version` | `2026.17-25-gc7954ebd1` |
| `glslc --version` | shaderc `v2026.5-rc1` |
| `vulkaninfo --summary` | Instance 1.4.363; Apple M4 Pro enumerated via KosmicKrisp (`DRIVER_ID_MESA_KOSMICKRISP`), API 1.4.363, driver 26.2.99 |

Install/select a .NET **10 SDK** and its native hosting/AOT packs before M0.2;
an 8.0 runtime cannot fulfill that gate. M0.1 must actually compile the
required C++23 library facilities with the selected compiler/STL and engine
restrictions; `<expected>`, `<mdspan>`, `<print>`/`<format>` have not been
qualified by this compiler-free bootstrap. `{fmt}` is available as the seed's
sanctioned print/format fallback.

`vulkaninfo` succeeded but also reported an installed ICD JSON referring to
the missing `/usr/local/lib/libMoltenVK.dylib`. The available device came from
KosmicKrisp, so this run **does not establish MoltenVK compatibility**. Before
M0.3, select/repair the intended SDK/ICD installation, query the exact required
features/limits, and record the actual loader/driver used by both SDL and Qt.
No driver or system installation was changed in this task.

## Begin the next task

Read [SEED.md](../SEED.md), [ADR 0001](decisions/0001-sage2-architecture.md)
and [gate M0.1](ROADMAP.md#gate-m01--workspace-core-data-and-c11-abi).
Enable native languages, introduce the engine target and target-local compiler
policy, then implement EnTT/registry/pools and the C11 function tables with
their native tests. Keep the existing provenance checks. Advance to managed
hosting only after M0.1's actual CTests pass. Preserve the frozen v1 reference
and keep commits local unless the user explicitly requests a push.
