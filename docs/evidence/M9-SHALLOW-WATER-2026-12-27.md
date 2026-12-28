# M9, seventh slice: rivers and shallow water

- **Date:** 2026-12-27. **Host:** Apple M4 Pro, macOS, MoltenVK, Debug build of the player. Nothing here has run on Linux, on Windows or on another GPU
- **Covers:** the mid field of item 3 of [M9](../ROADMAP.md). Particles close to the player and planar reflection are still open, and M9 is not promoted
- **Code:** [`world/river_flow.cpp`](../../engine/src/world/river_flow.cpp) for bodies, [`render/near_water.cpp`](../../engine/src/render/near_water.cpp), [`world_near.slang`](../../shaders/world_near.slang) and
  [`world_near.slangh`](../../shaders/world_near.slangh) for the picture

![A gorge with rapids, a river in the forest, surf on a beach, someone wading, poured water, and a river from afar](m9-media/shallow_water.jpg)

## What it does

- **Rivers have water.** When a world opens, each river gets the level at which its water runs off through the ground's real cross-section, by Manning's law. It backs up behind flat stretches and at the sea. The standard world's rivers are up to 2.5 m deep and 4.5 m/s fast.
- **Bodies feel them, without a GPU.** Dynamic bodies float and drift, and `water_sample` reports depth and speed. Plain arithmetic only, so every host gets the same bits. The GPU's result is never read back.
- **Around the player the water moves.** A grid of 256 × 256 cells of 0.5 m solves the shallow-water equations 120 times a second. Boulders and piers stand in it, bodies push it aside, and blasts and anything that runs through it stir it.
- **Surf runs up the beach by itself.** In water shallower than 2.5 m the sea hands its waves over to the grid, which carries them up the sand and back.
- **Water can be poured** with the new `water_mps` of a field impulse (fields ABI version 4). It spreads, runs downhill, collects in hollows and leaves the ground wet.
- **It costs nothing elsewhere.** The grid runs only near a river, a coast, poured water, or a body in the sea. Rivers further away are drawn from the same tables that bodies use.

## Fixtures

`m9.rivers` checks the water that bodies feel.

| Check | Result |
| --- | --- |
| 24 m³/s in a bed 20 m wide that falls 1 in 50 | 0.545 m deep; 0.561 m by hand. Added up across the bed: 23.3 m³/s |
| Behind a flat stretch | backs up to 1.01 m, against 0.55 m further up; the surface never rises on the way down |
| Where the sea reaches in | stands at sea level, 3.90 m deep and 0.27 m/s, against 2.10 m/s above |
| A bank broken for 20 m, and for 200 m | the river goes on and keeps to its bed; it starts again below the long gap |
| Same bits | in the Debug, ASan and ThreadSanitizer builds. One machine only |
| Cost | 21 ms when a world opens, 6 ns for each question |

`m9.near-water` runs the engine's own class, shaders and render graph over simple grounds.

| Check | Result |
| --- | --- |
| Ponds between hills, 10 s, while the grid moves with the player | still to 0.00001 m/s, level to 0.000001 m, volume unchanged at 4,144.72 m³ |
| Water let loose over the hills, 18 s | 0.77 of 10,979 m³ off at most, no cell below zero |
| A body moving through it for 3 s and leaving | 0.63 m³ less than before |
| A breaking dam, 2 m against 0.5 m, after 3 s | depth off by 0.65 % on average from Stoker's exact solution; its front is at 12.25 m, exactly 12.50 m |
| A river fed at one end, after 40 s | discharge within 0.02 of 20 m³/s, 0.867 m deep, the same as by Manning's law |
| The picture's rivers against the ones that bodies feel, 7,168 wet cells | the same depth and speed to five decimals |
| Validation layers | 0 errors, 0 warnings |

`m8.world-abi` puts a crate into a river of the streamed world: the river is 0.92 m deep and 2.7 m/s fast there, and 4.3 m lower 260 m further on. The crate drifts 11.1 m in 6 s and floats 0.05 m above the surface. The bank beside it is dry.

## In the streamed world

`m9.player-fields`, 1280 × 720:

| Check | Result |
| --- | --- |
| A river, 30 frames later | RMSE 0.025: it moves |
| A crate thrown in | drifts 7.2 m in 4 s and floats within 0.06 m of the surface |
| Water poured on a meadow | RMSE 0.051 against the dry meadow; two pictures of the dry one differ by 0.003. 15 s later it has spread: 0.038 |
| On dry land | the grid does not run |
| Validation layers | 0 errors, 0 warnings |

Raw figures: [m9_shallow_player_result.json](m9-media/m9_shallow_player_result.json).

## Cost

GPU time of a whole frame at 1920 × 1017. "Before" is what the [report on the sea](M9-OCEAN-2026-12-27.md) recorded for the same views on the same day.

| | Open sea | Beach | Inland | River |
| --- | --- | --- | --- | --- |
| Before | 16.5 ms | 13.9 ms | 12.7 ms | not measured |
| Now | 18.5 ms | 17.7 ms | 12.8 ms | 20.1 ms |

- One run each, and the GPU changes its clock, so differences below about 2 ms mean little.
- Solving the grid takes 0.8 ms by whole submissions. For the first 8 seconds beside a river it takes about three times the steps, because the current first finds its way round the boulders unseen.
- The rest is the search for the surface in the G-buffer pass.
- **Corrected on 2026-12-28:** the size first given here was 5120 × 2880. That was only asked for: the window cannot be larger than the display, which leaves 1920 × 1017. The player now says so when it happens.

### Faster on 2026-12-28

Each picture element now looks up its river and its place in the grid once instead of several times, foam noise is worked out only where there is foam, and the search in nearly flat water stops when it has arrived.

Time from one frame to the next, median of 80 frames, asked for at 5120 × 2880 and so taken at 1920 × 1017, with `--world-shots … --timed 80`:

| | Beach | Surf | River | Gorge |
| --- | --- | --- | --- | --- |
| Before | 20.4 ms | 22.3 ms | 24.0 ms | 18.5 ms |
| Now | 19.2 ms | 20.5 ms | 21.5 ms | 17.2 ms |

- These are not the GPU times of the table above and cannot be compared with them. Nothing reads below about 16.5 ms, not even a picture of 320 × 180, so this way of timing cannot show how far below the limit a view is.
- **All four are still above the 16.67 ms of 60 frames per second**, at less than full HD, in a Debug build with everything else drawn as well.
- Pictures of six views at 1280 × 720 differ between old and new by RMSE 0.025 to 0.070, and between two runs of the new one by 0.023 to 0.067, because the waves move on. Side by side they show no other difference.
- **Tried and dropped:** letting the 64 elements of a compute group search for the sea together. The computer froze within a minute of the first build and had to be switched off. There was no panic report, so the cause is likely but not proven. That code was never committed.
- **Tests on 2026-12-28:** Debug 168 of 169, `bootstrap.legacy-provenance` as before; `m9.player-fields` reports 0 validation errors and warnings. The sanitizer builds contain no shaders and no player: building them again compiled nothing, so their results below still stand.

## Whole suites

| Build | Passed | Failed |
| --- | --- | --- |
| Debug | 168 of 169 | `bootstrap.legacy-provenance` |
| ASan and UBSan | 31 of 32 | the same |
| ThreadSanitizer | 31 of 32 | the same |

That test needs the `legacy/sage` submodule, which this checkout does not have. Afterwards `m9.rivers` got the label it lacked; it, `m9.near-water` and `m8.world-abi` passed again.

## Limits

- One grid, not a clipmap. Water that the grid leaves behind is forgotten, and beyond 64 m rivers are smooth.
- Bodies feel the steady river only. Splashes, poured water, dams and digging change the picture, not what a body floats on.
- In rivers the grid returns to that steady level within some seconds, so that floating things stay at the drawn surface. A dam therefore holds back less than it should.
- Rain does not fill rivers, and there is no underwater view inside one.
- Boulders are boxes to the water.
- A front that runs quickly up a beach can show the half-metre cells along its edge.
- Digging or building beside water has not been tried in the picture.
