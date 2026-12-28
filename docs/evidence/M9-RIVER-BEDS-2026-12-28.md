# M9, tenth slice: river beds

- **Date:** 2026-12-28. **Host:** Apple M4 Pro, macOS, MoltenVK, Debug build of the player. Nothing here has run on Linux, on Windows or on another GPU
- **Covers:** the line "River beds with something in them" of item 3 of [M9](../ROADMAP.md). M9 is not promoted
- **Code:** `river_grain` in [`world/river_flow.cpp`](../../engine/src/world/river_flow.cpp), bars in [`world/river.cpp`](../../engine/src/world/river.cpp), placement in [`world/generator.cpp`](../../engine/src/world/generator.cpp), gravel in [`terrain_material.slangh`](../../shaders/terrain_material.slangh)

![First and second row: the same place before and after, a bank in the forest and a torrent. Last row: gravel, sand and cobbles at the water's edge; a tree stranded on a bar](m9-media/river_beds.jpg)

## What it does

- **One rule sorts the bed.** What lies at a place is about as large as the largest stone that a flood could move there: the finer went on, the coarser never came. A flood stands 0.6 m above today's water. Its depth and the river's fall give the size by Shields' law, with the threshold of Lamb and others (2008) for steep streams. In the forest that is up to some 0.3 m in mid-river, in the torrent 0.7 to 1.1 m, and sand where the water hardly pulls.
- **Gravel is part of the ground.** Up close every pebble has its own shape, tint and tilt, in three sizes, each half of the last. Further away they fade into their mean colour.
- **Stones, cobbles and boulders are models.** Single stones run from 0.14 to 3.8 m, and patches of cobbles lie between them. Those of half a metre and more stop bodies, and the 64 nearest solid ones part the moving water. Cobble patches are only there to be seen.
- **Bars** rise to just above the water, on alternate sides every four to five widths, and always on the inside of bends. A torrent keeps none.
- **Driftwood** strands on what falls dry, mostly on bars, and lies roughly along the current. Heaps gather at the upstream end of a bar. It needs trees near by.
- **Biome files can use it.** The formulas read two new inputs, `water` and `grain`; see [BIOMES.md](../BIOMES.md).

The landform changed, so the generator's version went from 11 to 12 and worlds are cooked again. The standard world takes about 7 s and 194.5 MiB.

## Checks

`m9.river-beds`, on every part of the standard world that a river crosses:

| Check | Result |
| --- | --- |
| Points of the rivers with a strong bar | 176, with 35 changes of side |
| A bar's back is dry, or at most 0.1 m under water | 96% |
| Deep water beside it | 100% |
| Finer stones on it than beside it | 100% |
| Middle size of the small stones where 0.1 m, 0.2 m, 0.4 m and more can move | 0.14, 0.26, 0.40 and 0.50 m |
| Boulders of 0.9 m and more per 1,000 m², at the same places | 2.1, 2.4, 3.2 and 46.7 |
| Stones, patches of cobbles, driftwood | 9,999, 6,522 and 78 |
| Of those, outside a bed | 0 |
| Driftwood below the water line | 0 |

`m9.rivers` pins the new course of the water: at most 2.50 m deep and 4.49 m/s.

## Cost

Five views at 1280 × 720, one run each before and after, no validation messages:

| Pass | Before | After |
| --- | --- | --- |
| G-buffer, which draws the pebbles | 1.24 to 1.73 ms | 1.24 to 1.80 ms |
| Sun shadows | 1.14 to 2.64 ms | 1.39 to 2.75 ms |

- In the three gorge views the shadows took 0.25 to 0.5 ms longer. Cobble patches cast shadows in the nearest cascade only, which is already counted here.
- Whole frames cannot be compared: the same view took 8.8 ms in one run and 14.1 ms in the next, depending on the clock of the GPU.
- Larger pictures were not measured, because heavy frames slow the whole desktop.

## Whole suites

| Build | Passed | Failed |
| --- | --- | --- |
| Debug | 203 of 204 | `bootstrap.legacy-provenance` |
| ASan and UBSan | 33 of 34 | the same |
| ThreadSanitizer | 33 of 34 | the same |

- That test needs the `legacy/sage` submodule, which this checkout does not have. The sanitizer builds have no graphics: they cover how beds are made, not how they are drawn.
- The check of the beds ran inside `m8.world-ecology` in the full suites. It was then made a test of its own, `m9.river-beds`, and both were run again in all three builds.

## Found on the way

- **A bar that choked the torrent.** At the foot of the gorge's falls the water ran at 13.3 m/s through what a bar had left open. Bars now end 150 m from any stretch that falls more than 4.5 m in 100.
- **Old pictures.** After a change of the stones the player went on showing the old ones, because a world file knows its generator's version and not its code. Pictures here come from a freshly cooked file.

## Limits

- The river's outline is still nearly straight and equally wide, and bars show best from close by. That is the next line of the roadmap, on rivers that vary.
- Nothing moves: a flood does not carry stones or driftwood away, and neither floats.
- The rule exists twice, in C++ and in the shader. No test compares the two.
- Pebbles in the ground have no height of their own, so they do not cover each other at a low angle.
- Stones carry no algae and banks no roots; those belong to the line on water plants and wet banks.
