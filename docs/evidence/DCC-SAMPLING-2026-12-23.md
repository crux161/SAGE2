# Private sample import verification — 2026-12-23 UTC

Host: macOS arm64 / Apple M4 Pro / MoltenVK. Export: separate Blender 5.3.1
processes with factory startup, disabled embedded scripts, bundled hooks only,
`--models-only --static-assets`. Top-level corpus: **17/17 exports and 17/17
SAGE·Lab imports passed**, with source `.blend` checksums unchanged.

The initial pass failed all 17 (16 unsupported surface-closure errors; Lone Monk
timed out). Fixes were verified iteratively against these files and synthetic
regressions. Export settings here are diagnostic: 32 pixels / 1 Cycles CPU sample,
except Lone Monk at 128 pixels. These are structural checks, not shipping texture
quality or authoring-render equivalence. Timings include concurrent local work;
the debug engine build is not a performance qualification.

| Source `.blend` | Export s | Nodes | Material primitives | Materials | Referenced images | Vulkan errors/warnings |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| DaisyFlower.blend | 4.99 | 95 | 162 | 14 | 12 | 0 / 0 |
| animegrass.blend | 7.49 | 1329 | 1744 | 6 | 4 | 0 / 0 |
| armorshinetut.blend | 0.85 | 4 | 4 | 1 | 1 | 0 / 0 |
| blender-4.1-splash.blend | 466.33 | 297 | 285 | 73 | 101 | 0 / 0 |
| burgertest.blend | 10.48 | 103 | 87 | 13 | 12 | 0 / 0 |
| coffeedrink.blend | 58.89 | 2778 | 5532 | 14 | 17 | 0 / 0 |
| cookiesf.blend | 4.73 | 311 | 325 | 25 | 21 | 0 / 0 |
| crzyzhaa_eggs.blend | 3.66 | 245 | 247 | 9 | 6 | 0 / 0 |
| duckbath.blend | 32.52 | 1060 | 1272 | 46 | 32 | 0 / 0 |
| eggs2025_tutorialversion.blend | 8.43 | 1096 | 645 | 25 | 30 | 0 / 0 |
| gold-splash_screen.blend | 156.12 | 6232 | 57 | 16 | 31 | 0 / 0 |
| lone-monk_cycles_and_exposure-node_demo.blend | 325.61 | 7636 | 7809 | 34 | 89 | 0 / 0 |
| pancakeDOWNLOAD.blend | 27.97 | 497 | 711 | 25 | 22 | 0 / 0 |
| ramen.blend | 30.51 | 303 | 485 | 23 | 21 | 0 / 0 |
| stylizedwaterfall.blend | 8.87 | 721 | 712 | 15 | 18 | 0 / 0 |
| wafflesgumroad.blend | 9.46 | 267 | 463 | 18 | 15 | 0 / 0 |
| water2.blend | 1.20 | 6 | 3 | 2 | 3 | 0 / 0 |

The editor checks used the real Qt process/C11/GPU path, verified complete
parent/world matrix composition and primitive counts, saved and reopened each
bundle, and captured a frame. Bundle imports use existing interchange files;
Blender is not loaded into the editor. Separate real-`.blend` CTest checks also
exercise the QProcess worker, local tool discovery, and import/unload stress.

Key corrections:

- Lone Monk: honor the authoring near plane (1.12 m) that clips past a wall
  0.56 m from the camera; retain source scale and camera position. Realize its
  plant instances rather than omitting them.
- Preserve polygon material indices while rebuilding evaluated mesh slots.
  Blender clears those indices when a slot collection is cleared. Honor
  effective OBJECT-linked overrides and keep material boundaries.
- Project shader groups, implicit color surfaces, emission, transparent mixes,
  and recognized missing legacy outline nodes into explicit PBR channels. Bake
  varying channels into per-material atlases without modifying source IDs.
- Preserve source object coordinates/colors and UV inputs during batched baking;
  remove baked vertex colors from the exported mesh to prevent double tinting.
- Alpha rejection occurs per triangle inside the BVH, including farther layers
  of the same primitive. Picking uses the same coverage and face-culling rules.
- Sample textures beyond descriptor 31; import emissive, normal-scale, AO and
  transmission channels. Keep nondefault PBR IOR values through Blender cleanup.
- Keep empty helper primitives as empty assets/entities. Use scale-relative
  triangle tests and double-precision area normalization to retain tiny local
  triangles that can be enlarged by parent transforms.

Additional verification:

- SAGE2: **73/73 CTest checks passed** after the renderer/import changes.
- Python registry/rules/hub/bridge: **9/9 passed**.
- Blender **4.2.0** (`a51f293548ad`) and **5.3.1** (`6dba84d904e6`): original
  export/reload/restoration/CLI suites passed. New static fixtures passed on both,
  including shared atlas colors, procedural alpha PNG packing, groups, HDR
  emission, normals, object overrides, collection instances, exact coordinate
  conversion and cleanup on deliberate failure.
- GPU fixtures check actual MASK/BLEND pixels and CPU picking, mirrored winding,
  same-primitive layers, >32 descriptors, near clipping, and a tiny mesh enlarged
  by a 100,000× node scale.
- Blender 4.2 extension ZIP validation, isolated extension namespace imports and
  reload checks passed for 0.3.0.

The IOR repair uses the standard standalone extension described by the
[KHR_materials_ior specification](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_ior).

Limits:

- This path imports models and material assets. Source world shaders, light rigs
  and compositor exposure are not hydrated. The engine supplies lighting; the
  dark/noisy diagnostic capture is not a matched Cycles render.
- View-dependent/toon and layered shader projections record approximations.
  Atlas resolution is per shared material, divided across users; increase
  project overrides for dense instances.
- Gold contains disabled embedded Python rig/override scripts and unsupported
  hair-curve geometry. The worker reports these limitations; it does not enable
  autoexec or pretend those systems were reproduced.
- Rolled/orthographic cameras fall back to model bounds. Hybrid/raster material
  parity, production texel density, NVIDIA/DLSS qualification, deformation and
  simulation remain separate work. No fluid simulation was baked.

No third-party sample data, derived textures, `.blend` files or rendered artwork
are committed. Private artifacts remain under Saltimbocca `.test-output/`:
`sampling-v12`, `sampling-v12-lone`, `sampling-editor-verified`,
`sampling-editor-remaining-v12`, `sampling-editor-lone-v12`,
and `sampling-editor-last-v12`. Those names identify verification passes;
corpus imports were exercised as fixes were iterated. The final synthetic suites
cover the final projection/IOR and scale/empty-geometry changes.

Reproduce exports with Saltimbocca `tools/check_samples.py`; reproduce bundle
hydration/captures with SAGE2 `tools/check_import_bundles.py`. Both launch worker
applications out of process and write per-file JSON results and logs.
