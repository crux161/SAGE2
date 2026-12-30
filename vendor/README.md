# Vendored source inventory

The dependencies below are unmodified snapshots of pinned upstream commits or
release artifacts. [manifest.json](manifest.json) records retained paths, source
revisions, download and tree SHA256 values, file counts, and licenses. The
compiler-free bootstrap build verifies them offline.

| Directory | Upstream | Pin | Commit or archive hash prefix | License | First use |
| --- | --- | --- | --- | --- | --- |
| `entt/` | [skypjack/entt](https://github.com/skypjack/entt) | `v3.16.0` | `b4e58bdd364a` | MIT | M0.1 |
| `SDL/` | [libsdl-org/SDL](https://github.com/libsdl-org/SDL) | `release-3.4.22` | `4efb4a0d95e8` | Zlib | M0.3 |
| `Jolt/` | [jrouwe/JoltPhysics](https://github.com/jrouwe/JoltPhysics) | `v5.7.0` | `cf16769bb0ed` | MIT | M2 |
| `unordered_dense/` | [martinus/unordered_dense](https://github.com/martinus/unordered_dense) | `v5.4.0` | `6d8ee70d02c1` | MIT | M0.1 |
| `volk/` | [zeux/volk](https://github.com/zeux/volk) | `vulkan-sdk-1.4.363.0` | `54fc0d7a7288` | MIT | M0.3 |
| `VulkanMemoryAllocator/` | [GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) | `v3.5.0` | `0f1a757da579` | MIT | M0.3 |
| `Vulkan-Headers/` | [KhronosGroup/Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | `vulkan-sdk-1.4.363.0` | `6802bb4733b6` | Apache-2.0 AND MIT | M0.3 |
| `fmt/` | [fmtlib/fmt](https://github.com/fmtlib/fmt) | `12.2.1` | `208219daff58` | MIT | M0.1+ |
| `fastgltf/` | [spnda/fastgltf](https://github.com/spnda/fastgltf) | `v1.0.2` | `b19b9b410bfe` | MIT | M1 |
| `stb/` | [nothings/stb](https://github.com/nothings/stb) | `master` | `21866938dc82` | MIT OR Unlicense | M1 |
| `simdjson/` | [simdjson/simdjson](https://github.com/simdjson/simdjson) | `v5.3.0` | `34f8a72e512a` | Apache-2.0 OR MIT | M1 |
| `simdutf/` | [simdutf/simdutf](https://github.com/simdutf/simdutf) | `v9.3.3` | `59589cd3df68` | Apache-2.0 OR MIT | M1 |
| `Inter/` | [rsms/inter](https://github.com/rsms/inter) | `v4.1` | `e3a3d4c57d5e` | OFL-1.1 | M4 |
| `scintilla/` | [Scintilla](https://www.scintilla.org/ScintillaDownload.html) | `5.7.0` | `cc9a20bb7ce9` | HPND | LAB.4 |
| `lexilla/` | [Lexilla](https://www.scintilla.org/LexillaDownload.html) | `5.6.0` | `25a093ead6b5` | HPND | LAB.4 |
| `MapleMono/` | [Maple Mono](https://github.com/subframe7536/maple-font/releases/tag/v7.9) | `v7.9` | `3a35f8f0669b` | OFL-1.1 | LAB.4 |
| `Lucide/` | [lucide-static](https://www.npmjs.com/package/lucide-static/v/1.96.0) | `1.96.0` | `55faf332b704` | ISC AND MIT | LAB.4 |
| `NotoSansJP/` | [Noto Sans CJK](https://github.com/notofonts/noto-cjk/releases/tag/Sans2.004) | `Sans2.004` | `523d033d6cb4` | OFL-1.1 | LAB.4 |
| `Gruppo/` | [Google Fonts](https://github.com/google/fonts/tree/c1eda9233c33ad7775b27efd794f931095cf6133/ofl/gruppo) | Regular | `c1eda9233c33` | OFL-1.1 | LAB.4 |
| `Newsreader/` | [Google Fonts](https://github.com/google/fonts/tree/8f0bd9221b9358fc2dca3cd8919ae95050546be7/ofl/newsreader) | Variable | `8f0bd9221b93` | OFL-1.1 | LAB.4 |

## Git submodules

These are not snapshots: Git pins their commit, `manifest.json` and
`tools/vendor.py` do not cover them, and they carry no local patches. A clone
without `--recurse-submodules` still builds; features that need one are left out.

| Directory | Upstream | Commit | License | Used by |
| --- | --- | --- | --- | --- |
| `reshade/` | [crosire/reshade](https://github.com/crosire/reshade) | `5810f2f2d7d5` | BSD-3-Clause | ReShade FX compiler only (`source/effect_*.cpp`), see [docs/RESHADE_FX.md](../docs/RESHADE_FX.md) |
| `Effekseer/` | [effekseer/Effekseer](https://github.com/effekseer/Effekseer) | `b5700082b49b` | MIT | Nothing yet |
| `Terrain3D/` | [TokisanGames/Terrain3D](https://github.com/TokisanGames/Terrain3D) | `ea9067bfcecf` | MIT | Nothing yet |
| `godot_voxel/` | [Zylann/godot_voxel](https://github.com/Zylann/godot_voxel) | `5c13111d4589` | MIT | Nothing yet |
| `recastnavigation/` | [recastnavigation/recastnavigation](https://github.com/recastnavigation/recastnavigation) | `9f4ce64458df` | Zlib | Nothing yet |

## Pin choices

- EnTT stays on **v3.16.0** to retain the v3 `basic_registry<std::uint64_t>`
  API specified by SEED. A newer major release existing does not trigger an
  automatic architecture upgrade.
- volk and Vulkan-Headers use the same **vulkan-sdk-1.4.363.0** tag. The engine
  still targets Vulkan **1.3+** with explicit feature checks. Headers do not
  establish a device capability or force a 1.4 runtime requirement.
- Jolt **v5.7.0** is a fresh upstream snapshot. Its commit differs from the
  independently pinned v1 Jolt submodule; do not overwrite one with the other.
- fastgltf **v1.0.2** requires simdjson and simdutf. Their pins match its own
  production dependency versions (**5.3.0** and **9.3.3**). Provide their native
  targets before adding fastgltf and disable both `FASTGLTF_DOWNLOAD_*` options.
  Keep upstream examples, tests, modules and optional dependencies disabled.
- `stb/` retains only `stb_image.h`, README and license. `master` is the
  discovery label; the **exact commit** is frozen. Nothing follows that branch
  during configure or restore. KTX2 is deferred until selected content needs it.
- `Inter/` is a font, not code: `InterVariable.ttf` and its license. The engine
  reads its default style (regular). The Open Font License allows bundling with
  software if the license goes along; it forbids selling the font by itself.
- Selected upstream source/build/license paths are retained unmodified. Large
  samples, test assets, CI and developer instruction files are generally omitted;
  consult `include_paths` for the exact boundary. Optional upstream developer
  targets relying on omitted files are unsupported. No third-party C++ modules
  are enabled.

## External tools and editor dependencies

| Dependency | Policy | First use |
| --- | --- | --- |
| .NET 10 SDK and hosting packs | SDK 10.0.405/runtime 10.0.16; `sdk/dotnet-sdk.json`, `global.json` and NuGet lock files pin setup/restore. Installed locally, not vendored; hosting headers/libs/notices come from that SDK | M0.2 |
| Qt6 Core/Gui/Widgets | External **shared** installation only; no QML, Qt Quick or additional modules | M0.3 |
| Vulkan loader, ICD and validation layers | External platform SDK/driver; MoltenVK portability path on macOS must be checked on the actual installation | M0.3 |
| Slang or GLSL/glslc | External compiler; pick one reproducible SPIR-V path per build, later reused by hot reload | M0.3 |
| SQLite3 | External package first added to editor/offline cooker only; pin and audit when integrating. No runtime database linkage | M2 |

Qt and .NET are deliberately not copied into `vendor/`. Their SDK/distribution
sizes and platform packaging differ from small engine source dependencies.
No binary toolchain downloads run as a side effect of CMake configuration.

Licenses in the table summarize upstream terms; file-specific notices in bundled
source still apply. Vulkan-Headers contains a mix of Apache/MIT files (many
headers offer a choice, while the registry includes an MIT-only utility), so
both license texts are retained. SDL also retains its embedded source notices.

## Verify or restore

```sh
python3 tools/vendor.py verify
python3 tools/vendor.py verify entt unordered_dense
python3 tools/vendor.py sync
```

`verify` works offline and hashes all retained files, including licenses. Extra
or missing files change the tree digest; symlinks are rejected. The digest
algorithm is documented in [tools/vendor.py](../tools/vendor.py).
.gitattributes disables Git text conversion for snapshots to preserve exact
bytes on Windows. File modes and timestamps are not part of the portable hash.

`sync` restores **missing** dependency directories from pinned archives or
individual files. It checks the download hashes, stages the declared files,
verifies the final tree, then installs it. Existing directories must verify unchanged;
modified or partial snapshots fail instead of being overwritten. To repair an
intentional partial/local modification, preserve it outside `vendor/` first,
remove that dependency directory deliberately, then run `sync <name>`.

For an upgrade, explicitly select/resolve the upstream ref, inspect production
and transitive licenses, replace the selected source paths, and update the pin,
archive hash, tree hash and file count together. Retain notices and document any
patches; no patches exist in this bootstrap. Verify from a missing directory
before committing. Do not accept an archive mismatch without investigating it.
After verification, stage refreshes with `git add -f vendor/` so upstream
ignore rules cannot omit tracked source files (SDL includes tracked HLSL files
despite a local `*.hlsl` ignore rule). Confirm all manifest files are staged.

Legacy v1 dependencies stay under [legacy/sage/vendor/](../legacy/sage/vendor/)
and are not SAGE2 link dependencies. The default build never adds that project.
