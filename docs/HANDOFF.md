# Handoff — open-world look, Phase 1

Written 2026-12-23. Branch `main`, nothing pushed. Delete this file when Phase 1
is done; the lasting record belongs in [ROADMAP.md](ROADMAP.md) and `evidence/`.

## Where things stand

M8 (streamed world) and ReShade FX are finished and committed (`50ce9ff`). The
task in progress is the user's proposal for the look of the open world. Its
adapted form, with the reasons for each change, is
[OPEN_WORLD_LOOK.md](OPEN_WORLD_LOOK.md).

**No Phase 1 code exists yet.** Three pieces of work were started in parallel and
stopped, to save usage, while they were still reading the code. What they worked
out is included below. Done so far:

- the plan, and the terrain map format for Phase 2;
- ten fixed views, "before" images of them, and a script that renders them;
- a fix for a crash found while checking the baseline (next section).

### Fixed on the way: use-after-free in the physics job bridge

`m2.physics-jolt` aborted once under AddressSanitizer. Jolt's waiting thread runs
jobs itself, so a physics step can return while our job pool still holds entries
for finished jobs. If the physics world was destroyed before a worker reached
them, the worker read freed memory. The bug dates from M5.

`Sage2JoltJobSystem` in `engine/src/physics.cpp` now counts those entries and its
destructor waits for them. With a temporary 20 ms delay in the worker, the test
failed 3 of 3 runs without the fix and passed 3 of 3 with it.

**There is no automated regression test for this.** A test that only loaded the
CPU did not reproduce it. A reliable one must hold the pool's workers, step, then
destroy `PhysicsWorld`, which the engine library does not export.

### Test results

Run on 2026-12-23 with the physics fix in place, all three trees rebuilt:

| Build | Result |
| --- | --- |
| `build/m03` (Debug, editor and player) | 101/101 |
| `build/m01-sanitize` (ASan/UBSan) | 22/22 |
| `build/m01-tsan` (TSan) | 22/22 |

`m8.player-world` and `m8.editor-world`, which check streaming times, are included.

## Start here

1. Read `AGENTS.md`, `SEED.md`, this file and [OPEN_WORLD_LOOK.md](OPEN_WORLD_LOOK.md).
2. Build: `ninja -C build/m03`. On a fresh machine follow [BOOTSTRAP.md](BOOTSTRAP.md)
   and the presets in `CMakePresets.json`.
3. Render the standard views and compare them with
   `evidence/open-world-look/before/*.jpg`:

   ```sh
   tools/world_shots.sh /tmp/after
   magick /tmp/after/coast.ppm /tmp/after/coast.png
   ```

   It takes about a minute, 16 s of which is a one-time world cook. Views are listed in
   `evidence/open-world-look/views.txt`; add `rt` to a line for ray tracing.
   Four views were guesses and are poorly framed: `road_forest` is inside a tree,
   and `road_coast` looks up at a bridge. Add better eye-height road views.

## Phase 1 work packages

A, B and C touch mostly separate files and can run in parallel. The shared files are
`generator.cpp` (B owns `Generator::sample` and grass and pebble scatter; C owns the
road, masonry, tower and shrine part of `scatter()`) and `world_renderer.cpp`
(A owns looks and shadows; C owns lamps and ray proxies).

Rules for all three:

- Together they may add at most 0.8 ms of GPU time at 1280×720.
- Streaming stays at or below 1 ms p99 on the main thread; the cook stays under 30 s.
- Anchor patterns with `wnoise`/`wfbm`, which repeat every 256 m, so nothing jumps
  when the render origin moves.
- Bump `kGeneratorVersion` (`engine/src/world/generator.hpp:17`, now 6) whenever
  generator output changes. Otherwise old world files are reused.
- Rendering outside world mode must not change.

### A. Light, haze and banding

Files: `blend_look()` in `engine/src/world/world.cpp:113`, `world_look()` and
`build_cascades()` in `engine/src/render/world_renderer.cpp`,
`shaders/world_common.slangh`, `lighting_svgf.slang`, `lighting_eval.slang`,
`present.slang`, `renderer.cpp`, `reshade_fx*.cpp`.

1. **Sun at 15–25° in every biome.** Elevations today: coast 38, forest 33,
   mountain 29, city 21, islands 25. Azimuths are 58–74, which puts the sun in frame in
   several views; aim for side light. Neighbouring biomes blend as you travel, so
   keep steps small (about 25° azimuth, 6° elevation). Then rebalance exposure and
   grading so shade keeps its colour.
2. **Check shadows at low sun.** `build_cascades()` reaches the cascade radius plus
   160 m towards the sun, and no depth clamp is set. At 15° that covers casters
   only about 45 m higher than the view for the nearest cascade. Tall towers may lose
   their shadows. This is a calculation, not something seen in a capture.
3. **Height fog.** Closed-form exponential fog on top of the existing aerial
   perspective in the final pass of `lighting_svgf.slang`. Sky pixels need the same
   fog or a seam appears at silhouettes. Use absolute height (`ws.sea.w` is the origin's
   y). Per biome: sea haze, valley mist, thin mountain air, warm street haze, and a
   layer below the floating islands. M9's froxel fog will replace this term.
4. **Banding.** The normal path already dithers in `present.slang`. With ReShade effects
   on, the image is cut to RGBA8 before the effects, and `fx_stage == 2` skips the
   dither. Plan: a higher-precision effects target with an RGBA8 fallback, one dither
   after the last effect, and matching `BUFFER_COLOR_FORMAT` and
   `BUFFER_COLOR_BIT_DEPTH` macros (`reshade_fx_compile.cpp:193`). Update
   [RESHADE_FX.md](RESHADE_FX.md), which says the back buffer is always 8-bit.
5. **Tests.** Elevation stays 15–25° for every blend; the fog formula matches numeric
   integration for rays up, down, level and through the base height; a sky contour
   measurement that fails when dithering is off.

### B. Ground contact, roads and terrace walls

Files: material functions in `shaders/lighting_gbuffer.slang`,
`Generator::sample` and grass and pebble scatter in `engine/src/world/generator.cpp`.

1. **Contact blend.** For rocks and masonry (styles 0, 5, 9, 10, 12), blend in the terrain's
   colour, roughness and normal over the bottom 20–50 cm, using `surf_height` and
   `surf_splat`. Vary the band with noise; cap it at a fraction of the prop's size so
   pebbles are not swallowed; skip bridges and floating islands, which have no surface
   cache below them.
2. **Road edge.** Worked-out design, not tried: turn the paved splat into a linear ramp,
   1 at the centre to 0 at 9.6 m, so the nominal edge (4.8 m) is 0.5. Eight bits over the
   1 m grid still place the edge to a few centimetres. The shader thresholds ramp plus
   noise for broken slabs, puts gravel and dirt at 0.5–0.2, and draws wheel wear at about
   1.7 m and 3.2 m. Set the city plaza to 0.72 (now 0.85), which falls between the
   wear bands. **Three scatter rules read this channel** and must change with it
   (`generator.cpp:741`, `:766`, `:775`), as must the grass weight at `:263`. Bridge deck tops,
   5 cm above the road, should use the same paving function.
3. **Terrace walls.** Paving is projected straight down, so 52–63° walls smear into
   streaks. Use coursed stone projected along the face: an irregular cell pattern
   about 1.1 × 0.75 m with dark joints, blended between the x and z projections.
4. **Moss and damp.** Drive them from the local splat, not `ws.biome`. That value is taken
   at the camera, so stone would change colour as you travel.
5. **Existing bug to fix here:** paving slab tint uses `wfrac_hash(..., 512)` on both axes
   (`terrain_material`), but there are only 256 rows per 256 m in z. Slab tints change
   when the origin moves in z. Found by reading; not yet seen.

### C. Road furniture and stone foundations

Files: `assets/world/*.sculta`, `props.s2p`, `tools/bake_world_props.py`, `scatter()` and
`make_prop_mesh()` in `generator.cpp`, `PropMesh` in `generator.hpp` (its count is
repeated in `shaders/world_geometry.slang`), `world_renderer.cpp:645-665`,
`tests/world_test.cpp`.

1. **Remove the road torii.** `kPropGate` is a torii, placed across the road at
   `generator.cpp:~714` under the comment "Ceremonial gates". Torii may stand only on the
   approach to a shrine. Add a test for that.
2. **Sculpt and place** ichirizuka, dōhyō, jōyatō and sekisho as defined in
   [OPEN_WORLD_LOOK.md](OPEN_WORLD_LOOK.md#road-furniture). `lantern.sculta` already works as a
   jōyatō. Lamp height is fixed at 1.48 m × scale in `world_renderer.cpp:651`.
3. **Stone podiums for towers.** The left tower in the `city` view hangs in the air on a thin
   platform. Sculpt a battered podium, a straight wall module and a corner module that
   tile exactly; stack modules to reach the ground instead of stretching one.
4. A gate must be walkable, and its ray proxy must not close the opening
   (`world_renderer.cpp:653` skips such props).
5. Triangle limits: whole prop set 60k, road props 3k each, wall modules 2.5k.

Sculpting uses `sculta` (`~/.local/bin/sculta --help`); existing sources show the
conventions (Z up, metres). Re-bake with `tools/bake_world_props.py`, then run it with `--check`.

### Finishing Phase 1

Compare all five biomes by eye, ray tracing off and on. Run every suite. Run
`m8.player-world` alone on a quiet machine, because it fails on timing if anything else
uses the GPU. Write `docs/evidence/`, tick the roadmap, commit locally.

## Things that cost time before

- **Machine:** Apple M4 Pro, 24 GB, macOS, MoltenVK. Linux and Windows have never been
  run. The user plans to provide a Windows 11 / Linux machine with an RTX 2080 Ti.
- **Player by hand:** it needs `VK_DRIVER_FILES` set to the MoltenVK file under `.cache/`;
  copy the lines from `tools/world_shots.sh`.
- **Working in a second clone:** `.cache/` and `reference/` are not in git, but the build and the M4
  showcase tests need them; symlink both.
- **Private engine code** builds without exceptions or RTTI; SQLite and Qt stay out of the player;
  C headers must keep layout parity with the C# side.
- **Git:** local commits only, never push. `notes/` belongs to the user and stays
  untracked. `legacy/` and `vendor/` are not edited.
- `build/review-refute/` (79 MB of throwaway review programs) was left in place. It is
  git-ignored and probably safe to delete, but check first.

## After Phase 1

Phases 2 and 3 are in the plan. Phase 2 must first add a stored map to a
generator that today computes every point on demand; the format is specified there. Other open M8
items are listed in the [M8 report](evidence/M8-2026-12-23.md#still-open-in-m8).

Questions only the user can answer:

- Should the shortened ichirizuka spacing be a round in-world distance? The real spacing
  would give two or three pairs on the whole 10 km route.
- Battlefields are in the proposal as a sixth setting. Is that a biome or a location?
