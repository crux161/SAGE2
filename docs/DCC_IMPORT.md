# Blender asset import through Saltimbocca

SAGE·Lab loads Saltimbocca's Tier 3 `kind: process` manifest, starts a local
Blender executable with QProcess, then imports the completed glTF/JSON bundle
through `Sage2SceneApi`. Blender/Python are never loaded into the editor or
engine address space. The editor's process adapter is MPL-2.0; the engine
scene importer/C11 ABI are Apache-2.0. Saltimbocca remains separately GPL-3.0-or-later.

This is an asset-authoring path: current-frame models, scene placement and
material textures. No fluid simulation is baked or required. Volume caches are
excluded by the editor's `--models-only` request. `--static-assets` applies
Blender's evaluated modifiers and excludes animation, skin and morph channels.
Keep the original `.blend` as the editable source. This does not implement
runtime skeletal animation or a deformable solver.

## Use in SAGE·Lab

1. Build SAGE·Lab normally. Keep a Saltimbocca 0.2.0 checkout installed as a
   separate host tool. Blender 4.2+ must be installed locally.
2. **File → Configure Blender Import…** selects the Saltimbocca `bridge/plugin.json`
   and an optional exact Blender executable. **Detect / Check Blender** displays
   the detected version and executable. On macOS a typed `.app` path is accepted.
3. **File → Import Blender Scene (.blend)…** starts the export. Progress and
   native diagnostics appear in Console; the editor remains responsive during
   the worker's export/bake. **Cancel Blender Import** terminates that worker.
4. The imported root, original object hierarchy, and material-bearing primitive
   children appear in Outliner. Inspector shows local transforms, material
   parameters, source properties, collider intent and LOD tags. Parent edits
   propagate to descendants through composed world matrices.
5. Save to `.sage2scene`. Scenes containing imported bundles use format version
   2, with bundle references and overrides keyed by glTF node/primitive indices.
   Reopen recreates engine-owned entities/assets and restores hierarchy, names,
   local transform edits, typed tags, material parameters and within-bundle asset
   assignments. Runtime entity IDs are never used to identify imported nodes.

Blender selection precedence is the editor's `SAGE2_BLENDER` toolchain override,
the saved explicit path, then automatic discovery. The detector
probes `--version`, checks the manifest minimum and optional maximum-exclusive
version, and selects the newest compatible automatic candidate. PATH and
standard macOS/Windows install locations are searched; Linux also checks
`/opt/blender/blender`. An explicitly selected incompatible/missing executable
fails without falling back to another version. Version probes are bounded;
the editor displays a missing-installation/configuration error before export.

Project-local Python hooks are disabled by default in SAGE·Lab. Enable **Run
project-local Saltimbocca Python scripts** only for a project whose scripts you
intend to execute. Bundled hooks always run. Blender's `.blend` file automatic
script execution is independently disabled before the file is opened.

## Configuration and process contract

- `SAGE2_SALTIMBOCCA_MANIFEST` CMake cache variable gives the default manifest
  path, initially `../saltimbocca/bridge/plugin.json` relative to this source.
- The editor's `SAGE2_SALTIMBOCCA_MANIFEST` environment variable overrides the
  selected manifest for scripted toolchains. `SAGE2_BLENDER` overrides the saved
  executable. Neither setting embeds or copies Blender into SAGE2.
- `SAGE2_IMPORT_ROOT` optionally changes durable import storage. The default is
  the application's local data directory under `imports/<job UUID>/export`.
  Saved scenes depend on those bundles: retain them or deliberately relocate
  and update the saved references. They are source snapshots, not disposable
  frame caches. Full portable project packaging/DDC remains separate work.
- The GUI needs no system Python installation. The manifest invokes Blender
  directly with factory startup, disabled autoexec, Python-exit-code 1, and the
  worker script. The standalone Python CLI adapter remains optional.
- The manifest's `requirements.blender.minimum` is a three-part version string;
  `maximum_exclusive` can constrain a studio toolchain. `tested_versions` records
  compatibility evidence, not a claim that every future Blender exporter works.
- Worker records use a protocol prefix to distinguish JSON events from native
  Blender startup output. QProcess buffers partial lines, checks protocol v1,
  bounds line sizes, separates diagnostics, and requires one result plus normal
  exit code 0. A result followed by a crash is a failed import.
- Export output is fresh staging; failure/cancellation discards the owned job
  directory. The worker has a 30-minute timeout. The operating system's process
  termination stops Blender; custom project scripts that spawn their own child
  tools must arrange their cleanup. The adapter is not a Python sandbox.

## Scene representation and hydration

`include/sage2/sage2_scene_abi.h` is an independent versioned C11 table with
matching C# PODs and native/CoreCLR/Native AOT layout checks. Existing v1 core
and look-dev table layouts are unchanged.

The engine reads the active glTF scene into original node entities and one
child renderable per mesh primitive. Geometry remains in mesh-local space and
is shared by instances. Material factors, base-color/metallic-roughness/normal
textures and per-primitive assignments remain independent. Nothing goes through
the older unit-normalizing, single-material preview importer.

Exact local affine matrices are retained, including matrix-authored transforms;
world matrices compose the complete parent chain for rendering and picking.
The import root applies `scene_meters_per_unit` once, because Blender's exporter
otherwise emits one Blender coordinate unit per glTF meter. No source mesh is
centered, grounded or normalized. Local TRS edits preserve a retained affine
residual. Zero-scale imported transforms can be retained but cannot be inverted
for an affine TRS edit.

The host validates sidecar schema/version, object-key/node associations, property
types, tag ranges and local resource paths before hydration. `ImportedMetadata`
is an engine-owned EnTT component containing inert UTF-8 JSON. Validated collider
and LOD intent also populate a typed `ImportedTags` component exposed through
`Sage2SceneTags`; these are authored data, not automatically running Jolt bodies
or LOD simulation. Arbitrary property strings cannot instantiate arbitrary
component classes or invoke functions. Shader remap names remain authored intent
until a matching engine shader implementation is registered.

Import is transactional: parser, capacity, texture upload or metadata failures
remove newly created entities/assets. Import/unload reclaims material texture
descriptor slots; the path tracer uses a runtime descriptor array with a
hardware-derived budget capped at 4096, replacing the fixed 32-texture ceiling.
Snapshot/unload work preserves sharing, and import builds node/primitive lookup
maps rather than repeatedly scanning the entire scene. Current limits include
65,536 editor entities, 16,384 assets per type, 100,000 source nodes/meshes, and
256 hierarchy levels; resource limits fail explicitly rather than dropping data.

The initial renderer path supports static opaque metallic/roughness triangle
assets with UV0 PBR textures. The scene path rejects unsupported extensions,
skinning/animation/morph channels, vertex-color materials, alpha materials,
emissive/AO textures, texture transforms/other UV sets and normal-map strengths
other than 1. The worker's static snapshot mode handles ordinary object animation
by exporting the selected frame. More complete renderer/material/deformation
support is independent of process loading; unsupported features are reported.
The reference Cycles baker also has its own documented surface-closure limits.

Scene saves use atomic file replacement. Imported groups can restore saved
deletions and bindings to their own imported assets; assigning unrelated engine
assets across bundles needs a future persistent asset-GUID binding policy and
is rejected when saving that group. This extends the original scene-save path;
it is not the M11 prefab/DDC/shipping scene format or a SAGEPAK cooker.

## NVIDIA desktop direction

The top target is an NVIDIA RTX discrete-GPU desktop; Apple Silicon remains a
development/portability host. Asset import is GPU-vendor-independent. Preserve
the world scale, object identities, primitive material boundaries and original
source bundles for subsequent renderer/cooker/deformation work instead of baking
renderer-specific behavior into the GPL worker.

DLSS 4.5 Ray Reconstruction is a renderer-side neural reconstruction feature;
it belongs behind capability/SDK checks, with the engine supplying the required
rendering signals. It is not a Blender export operation. NVIDIA documents the
current feature and integration entry points in its
[DLSS developer page](https://developer.nvidia.com/rtx/dlss) and
[4.5 Ray Reconstruction announcement](https://www.nvidia.com/en-us/geforce/news/gamescom-2026-nvidia-geforce-rtx-dlss-4-5-announcements/).

NeDO is a learned iterative deformable optimizer. Its standalone implementation
currently lists Linux with an NVIDIA GPU/CUDA 12 as its tested environment.
Bringing it into SAGE2 needs authored solver topology/rest state, constraints,
runtime ownership, GPU interoperability and temporal/deformation history. Those
are distinct from a static render mesh/BVH and from exported metadata tags. See
the [authors' project](https://ankachan.github.io/Projects/NeDO/) and
[implementation](https://github.com/zhojyu/nedo).

No DLSS SDK, CUDA/NeDO solver or NVIDIA qualification is added or claimed by
this change. `notes/thoughts.md` motivates the reactive world/cloth direction;
the authoring bridge supplies assets without moving runtime simulation into
Blender. Existing Vulkan/RT fallback paths remain independent.

## Verify

```sh
cmake --preset m03
cmake --build --preset m03
ctest --test-dir build/m03 -R '^(dcc\.|m02.abi-parity|m03.qt-policy)' --output-on-failure
```

`dcc.scene-import` exercises public C11 hierarchy/matrices, shared meshes,
separate materials, typed metadata, transactional failure, saved overrides and
QProcess framing/version/error/cancellation behavior. `dcc.blend-editor` is
registered when local Blender and the separate manifest exist; set the
`SAGE2_TEST_BLENDER` CMake cache path to choose its test executable. It generates
an original `.blend`, launches the real Qt editor and real worker, checks exact
matrix composition and material associations after save/reopen, stresses GPU
texture reclamation, and captures a validation-enabled frame.
