# M9, eighth slice: water thrown up close to the player

- **Date:** 2026-12-28. **Host:** Apple M4 Pro, macOS, MoltenVK, Debug build of the player. Nothing here has run on Linux, on Windows or on another GPU
- **Covers:** a first near field for item 3 of [M9](../ROADMAP.md). M9 is not promoted
- **Code:** [`render/near_spray.cpp`](../../engine/src/render/near_spray.cpp), [`world_spray.slang`](../../shaders/world_spray.slang), and the exchange with the grid in [`world_near.slang`](../../shaders/world_near.slang)

![A crate falls into a river: early, after a third of a second, and later; a blast; a crate thrown in further away; rapids in a gorge](m9-media/near_field.jpg)

## What it does

- **Water leaves the surface.** The [grid around the player](M9-SHALLOW-WATER-2026-12-27.md) is a height field and cannot throw anything. Within 28 m of the player its water can now fly, as up to 16,384 parcels of a quarter of a litre.
- **What throws it:** bodies that fall in or plough through, blasts, someone wading, breaking fronts, rapids, and a current that hits something solid.
- **No water is lost.** A parcel holds exactly one millimetre of one grid cell. The cell gives it up, and the cell it falls on gets it back, with its momentum.
- **It is a liquid while it is dense.** Parcels push each other apart (position-based fluids, two rounds per step, 120 steps a second). Spread out, they are drops that the wind takes along.
- **Nobody near, no work.** Once the last parcel has come down, none of its passes is recorded. Nearness is asked of a list of places, so further players or cameras can be added.
- It is only for the picture. Nothing is read back, and bodies do not feel it.

**What it is not:** the roadmap names a narrow-band FLIP / PBF volume. This is PBF for the water in the air, over a height field for the rest. The body of the water is not made of particles, so there are no overturning waves, no water in containers and no sheet that hangs together.

## Fixture

`m9.near-spray` runs the engine's own classes, shaders and render graph.

| Check | Result |
| --- | --- |
| Free flight for 1 s | at (3.0000, 6.0950), falling at 1.8100 m/s; exactly the calculated values |
| 1,002 parcels land | 0.250000 m³ thrown, 0.250000 m³ on the ground |
| Parcels squeezed to 3.3 times their density | 0.56 after 0.67 s, none leaves faster than 1.7 m/s |
| A body falls in at 6 m/s | 1,602 parcels, up to 2.0 m high, all back after 4 s. The total is off by 0.73 of 15,110 m³ at most, while the body itself takes up room |
| The same at 60 and 480 frames a second, and with a clock that stands still | 1,736, 1,789 and 1,780 parcels |
| Only viewer 60 m away; a second one beside it | 0 parcels; 1,588 |
| Everybody leaves | all parcels land, then the passes stop |
| 25 blasts, more than fits | 16,236 at once of 16,384, about 60,800 in all; the total is off by 0.001 of 15,110 m³ |
| Validation layers | 0 errors, 0 warnings |

## In the streamed world

`m9.player-fields`, 1280 × 720. A crate of 500 kg falls 7 m into the river, 6 m ahead of the camera:

| Check | Result |
| --- | --- |
| Two pictures of the untouched river | RMSE 0.023, because it moves |
| The splash | RMSE 0.081 |
| 420 frames after the splash | RMSE 0.028 |
| A blast in the river | RMSE 0.088 |
| From 45 m above | the river still moves, no parcel is solved or drawn |
| Validation layers | 0 errors, 0 warnings |

Raw figures: [m9_near_field_player_result.json](m9-media/m9_near_field_player_result.json).

## Cost

| | Time |
| --- | --- |
| Grid alone, calm water, nobody near | 0.89 ms by whole submissions |
| Grid and parcels ready, calm water | 1.21 ms |
| Grid and 16,000 parcels | 1.9 to 3.6 ms |
| Whole frame at the river, 1280 × 720 | 12.2 ms |
| The same during the splash, median and worst | 12.9 and 31.9 ms |

- The frame limit of 16.67 ms was already missed beside water at 1920 × 1017, and this adds to it. Larger pictures were not measured, because heavy frames slow the whole desktop.
- The slowest frame of the splash took about 32 ms in both full runs of the test and 14.6 ms when this step ran alone. Whether the spray causes it, and how many frames are that slow, is not known.

## Whole suites

| Build | Passed | Failed |
| --- | --- | --- |
| Debug | 191 of 192 | `bootstrap.legacy-provenance` |
| ASan and UBSan | 31 of 32 | the same |
| ThreadSanitizer | 31 of 32 | the same |

- That test needs the `legacy/sage` submodule, which this checkout does not have. The sanitizer builds have no graphics, so they do not cover this code.
- `lab.language-server` and `m2.sourcegen-diagnostics` failed while three suites ran at once, and passed when repeated alone.
- `m9.player-fields` failed twice in its first three runs, on two older checks that have no water in view. Both measurements were unsteady: a lantern that flickers every 1.5 s was averaged over 3 s, and a pass was timed once, while the GPU was still slow. It now averages over 6 s and takes the better of two timings; the limits are unchanged. That step then passed five times out of five, and the whole test passed with the final build.

## Found on the way

The first splash in the streamed world threw nothing. Above 120 frames a second many frames contain no step of the water, and a body could enter in just those. What it throws now depends on how deep it went in, not on the length of the frame.

## Limits

- One viewer so far: the engine passes only the camera.
- Surf throws hardly anything; at the one beach looked at, there was foam but almost no spray.
- Parcels cast no shadows, are not reflected, and do not wet what they hit. They bounce off boulders, piers and moving bodies as boxes and balls, not off their real shapes.
- They push the water only when they land, not while they are thrown.
- Seen from very close, single drops look like discs.
- Pale patches in the cliffs at the beach (480, 118) look like holes. They were there before this work and were not looked into.
