# M9, twelfth slice: water plants and wet banks

- **Date:** 2026-12-28. **Host:** Apple M4 Pro, macOS, MoltenVK, Debug build of the player. Nothing here has run on Linux, on Windows or on another GPU
- **Covers:** the line "Water plants and wet banks" of item 3 of [M9](../ROADMAP.md). M9 is not promoted
- **Code:** models in [`world/flora.cpp`](../../engine/src/world/flora.cpp), placement in [`world/generator.cpp`](../../engine/src/world/generator.cpp), the current in [`world_geometry.slang`](../../shaders/world_geometry.slang), algae and wet ground in [`terrain_material.slangh`](../../shaders/terrain_material.slangh) and [`lighting_gbuffer.slang`](../../shaders/lighting_gbuffer.slang)

![First and second row: the same places before and after. Third row: pondweed in the current, and reeds. Last row: roots along a bank, and algae on the stones of a riffle](m9-media/water_plants.jpg)

## What it does

- **Reeds** stand in patches at the edge of slow water, from just above it to some 0.6 m deep, where the bed is fine and light reaches the ground.
- **Pondweed** grows in patches on sand and gravel under 0.3 to 2 m of water. Its ribbons point downstream. The faster the water, the longer and flatter they lie, and they sway. Close to the player they follow the moving water of the shallow-water grid, elsewhere the river's own flow.
- **Roots** hang out of steep banks below the trees that stand there.
- **Algae** cover the stones and boulders below the water and leave a thin film on sand. Fast water keeps stones clean.
- **Wet banks.** The ground just above the water is dark and smoother, with a ragged upper edge, and fine ground turns to mud. Stones, roots and driftwood there are wet as well.
- **Grass, ferns and shrubs no longer grow under water.** Around the rivers of seed 1 that was the case for about 450 plants.

What is placed changed, so the generator's version went from 13 to 14 and worlds are cooked again.

## Checks

`m9.river-beds` now also looks at every plant and root around both rivers of the standard world, seed 1:

| Check | Result |
| --- | --- |
| Reeds | 4188, of which 929 stand in the water; fastest water 0.81 m/s; each rises at least 0.6 m above it |
| Pondweeds | 1968; fastest water 2.05 m/s; none taller than 0.78 of the water's depth |
| Grass and ferns under water | none |
| Roots | 1020, all within 5.6 m of a tree; 1019 run down the bank towards the river |

`m8.world-core` checks the size of both new models, and that pondweed streams along the axis that the shader turns downstream. How far the plants bend is only checked by eye.

## Cost

Twelve river views at 1280 × 720, before and now, one run each and no validation messages:

| Pass | Before | Now |
| --- | --- | --- |
| G-buffer | 1.39 to 3.09 ms | 1.40 to 3.33 ms |
| Sun shadows | 1.18 to 3.92 ms | 1.10 to 4.03 ms |

- The G-buffer took between 0.08 ms less and 0.27 ms more. The shadows differ by no more than runs do.
- Whole frames cannot be compared, because the GPU changes its clock. Larger pictures were not measured, because heavy frames slow the whole desktop.

## Whole suites

| Build | Passed | Failed |
| --- | --- | --- |
| Debug | 203 of 204, `m9.clouds` in a second run | `bootstrap.legacy-provenance` |
| ASan and UBSan | 33 of 34 | the same |
| ThreadSanitizer | 33 of 34 | the same |

- That test needs the `legacy/sage` submodule, which this checkout does not have. The sanitizer builds have no graphics: they cover what is planted and where, not how it is drawn.
- `m9.clouds` failed in the full run. The test wrote the clouds' values at fixed places in the world's uniforms, and two more species had moved them; the engine itself was right. The test now works the places out from the number of species, and passes. Nothing but that test changed after the full run.

## Limits

- A pondweed bends as a whole: its ribbons do not wave one by one. Like the plants on land, it has no motion vectors of its own.
- Pondweed is drawn as far as grass is, some 55 m, and thins out towards that.
- Plants do not slow the water, and nothing that wades through them pushes them aside.
- Only rivers have them. The sea has no plants, and its beach keeps the wet band it had.
- The water itself still has one colour everywhere, and hides much of what grows deep down. That belongs to the next line, "Each water its own look".
