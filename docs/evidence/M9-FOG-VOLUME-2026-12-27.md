# M9, second slice: the fog volume

- **Date:** 2026-12-27. **Host:** Apple M4 Pro, macOS, MoltenVK, Debug build of the player. Nothing here has run on Linux, on Windows or on another GPU
- **Covers:** the first part of item 2 of [M9](../ROADMAP.md). The Eulerian air grid and the clouds are not started, and M9 is not promoted
- **Code:** [`world_fog.slang`](../../shaders/world_fog.slang), [`world_fog.slangh`](../../shaders/world_fog.slangh), [`volume_fog.hpp`](../../engine/src/render/volume_fog.hpp)

![The coast without and with mist; sun through trees; lanterns at dusk; mist on a meadow, and the hole a blast leaves in it](m9-media/fog_volume.jpg)

## What it is

- **Volume:** 160 × 90 × 128 cells in the shape of the camera's view, 768 m deep, thin near the eye and thicker with distance. Each cell
  is sampled once a frame at a changing place and averaged over about twelve frames. The average follows the camera.
- **Haze:** the biome's haze as before. Beyond the volume the old formula carries on.
- **Mist:** new weather, 0 to 1. It lies on the ground some 5 m high, fills hollows, drifts in banks with the wind and changes over like rain does.
- **Light:** the sun through its shadow maps, the sky, and all lanterns and other local lights.
- **Air pushes:** blasts, bodies and fires from the field bus thin the mist and shove it aside. It closes again.
- **C table:** `mist` in the weather and `plain_haze` in the field settings take the place of reserved words that had to be 0. Sizes and
  offsets are the same, and callers that passed 0 get what they had. The volume is on by default; `plain_haze = 1` turns it off.

As ADR 0002 asks, `mist` is authoritative weather. The volume is cosmetic, and nothing in gameplay reads it.

## Against exact transmission

`m9.fog-volume` runs the game's own shaders with simple shapes in place of the world's air, and compares 16,384 points with exp(−extinction × distance).

| Air | Mean error | Worst error | Cells occupied |
| --- | --- | --- | --- |
| Empty | 0 | 0 | 0 % |
| The same everywhere, extinction 0.002 to 0.2 per metre, camera still or walking and turning | 0.0002 | 0.0010 | 100 % |
| A slab from 20 to 60 m | 0.0003 | 0.0095 | 16.5 % |
| A level bank 1 m thick | 0.0032 | 0.84 | 2.1 % |
| The same bank climbing 1 m/s, camera walking and turning | 0.0038 | 0.84 | 2.1 % |

The worst errors of the thin bank lie at its rim near the horizon, where it ends within one column of cells: the exact edge is sharp, the
drawn one soft. Errors above 0.05 occur at 0.7 % of the points for the still bank and 1.5 % for the moving one. Light gained and light lost agree to 0.0005 everywhere.

**Interval skipping:** leaving out blocks of 8 × 6 × 4 cells that cannot hold any of the bank saves 91 % of the samples, changes nothing and
misses nothing, so it meets the rule (≥ 25 %, ≤ 0.01, none missed). It is not used in the world, whose haze fills every cell: no block is
ever empty there. The costly part, the noise and light of mist, is already left out cell by cell where there is none.

## In the streamed world

| Check | Result |
| --- | --- |
| The volume without mist against the old haze, no plants | RMSE 0.0014. Two pictures of the same haze differ by 0.0006 |
| Mist 0.5 on a meadow | RMSE 0.16 against the clear picture |
| A blast in the mist | RMSE 0.093 against the same moment without it; 0.015 after it has closed again |
| Cost at 1280 × 720, without mist | 0.36 ms of GPU time |
| Cost at 1280 × 720, mist 0.5 | 0.67 ms of GPU time |
| Memory | 42 MiB (three volumes of 14 MiB), whatever the picture size |
| Validation layers | 0 errors, 0 warnings |

All from `m9.player-fields` except the memory, which follows from the sizes. Glow around lanterns, shafts between trees and shadows in the mist were judged by eye only.

Whole suites: 128/129 in the Debug build, 29/30 under ASan/UBSan, 29/30 under ThreadSanitizer (one run each; the sanitizer builds have no
graphics). The one failure is the same in all three: `bootstrap.legacy-provenance` needs the `legacy/sage` submodule, which was not checked out in this worktree.

Raw figures: [m9_fog_player_result.json](m9-media/m9_fog_player_result.json). To look around: `sage2_player --world --mist 0.3 --sun 2`.

## Found on the way

- The volume first held optical depth. Blended across the rim of a dense bank, that gives full darkness with only part of the light, a dark
  fringe. The fixtures showed it; the volume now holds the share of light lost.
- The first comparison with the old haze failed because grass had moved between the pictures, by as much as between two pictures of the same haze. It now runs without plants.

## Not done yet

- Air pushes thin and shift the mist, but it does not swirl or flow around anything. *Since then:* the [air grid](M9-AIR-GRID-2026-12-27.md) does that, and mist is denser at the ground than in the picture above.
- No clouds, and so no cloud shadows. The sky stays blue in rain and above thick mist.
- Mist fades out between 420 and 730 m, so from a high place distant valleys are clear.
- It follows the ground on a 16 m grid and does not know about roofs or walls: it also lies indoors.
- Local lights cast no shadows in the fog. The sun's shadows end where its shadow maps do, at about 330 m, and mountains farther off do not shade the mist.
- Reflections and the editor's other views do not show the volume. SAGE·Lab has no control for mist.
