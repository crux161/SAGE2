# M9, thirteenth slice: each water its own look

- **Date:** 2026-12-28. **Host:** Apple M4 Pro, macOS, MoltenVK, Debug build of the player. Nothing here has run on Linux, on Windows or on another GPU
- **Covers:** the line "Each water its own look" of item 3 of [M9](../ROADMAP.md). M9 is not promoted
- **Code:** colour and the bent view in [`lighting_gbuffer.slang`](../../shaders/lighting_gbuffer.slang), mud in [`world_near.slang`](../../shaders/world_near.slang), `silt` and `algae` in [`world/biome_graph.cpp`](../../engine/src/world/biome_graph.cpp) and [`world/river_flow.cpp`](../../engine/src/world/river_flow.cpp)

![First three rows: the same places before and after: pondweed in the forest river, its deep pool, and the clear pool in the gorge. Last row: the forest river just after someone waded through it, and in a downpour](m9-media/water_look.jpg)

## What it does

- **Every river has its own water.** The biome file says how green (`algae`) and how brown (`silt`) it is, see [BIOMES.md](../BIOMES.md). The forest river of the standard world is green, the one in the gorge is clear, and the sea keeps its blue.
- **Floods make rivers brown.** The more water stands on the ground after rain, the browner they are, until it has drained.
- **Feet stir up mud.** Whoever moves through shallow water close to the player raises a brown cloud from the bed, more from fine ground than from stones. The current carries it away, and about a third is left after 14 s.
- **The view bends where it enters the water.** The bed looks shallower than it is, and stones and plants under water shift with the waves above them.

Nothing that is cooked changed, so worlds keep generator version 14.

## Checks

| Test | What it now also checks | Result |
| --- | --- | --- |
| `m9.near-water` | someone who walks over the bed stirs up mud, a swimmer above it does not | 7.6 cells' worth of full mud against less than 0.05 |
| | mud settles | 0.33 of it left after 14 s |
| | a river carries it along | 15.5 m in 6 s |
| `m9.rivers` | each river passes on its own values; how it flows is unchanged | every node; same bits as before |
| `m8.biome-graph` | a value outside 0 to 1, or set twice, is refused with its line | both |
| `m9.player-fields` | red over blue in a pool: calm 1.08, waded 1.19, 18 s later 1.06, in a downpour 1.51 | inside its limits |

How far the view bends is only checked by eye.

## Cost

Seven river views at 1280 × 720, one run each, no validation errors. The G-buffer is the pass that draws the water:

| View | Before | Now |
| --- | --- | --- |
| Pondweed | 1.84 ms | 2.15 ms |
| Stones | 3.15 ms | 3.66 ms |
| Deep pool | 1.40 ms | 1.73 ms |
| Pool in the gorge | 2.88 ms | 3.43 ms |
| Roots at the bank | 2.08 ms | 2.24 ms |
| Broken water | 1.97 ms | 2.33 ms |
| Reeds | 1.38 ms | 1.67 ms |

- That is 0.16 to 0.55 ms more, where water fills much of the picture. It adds to the open line "Speed" of M9.
- The Vulkan SDK of this Mac, with its shader compiler, was updated to 1.4.370 on the same afternoon. The figures "before" were taken before that, so part of the difference may come from it.
- Whole frames cannot be compared, because the GPU changes its clock. Larger pictures were not measured, because heavy frames slow the whole desktop.

## A warning that is passed over

Vulkan 1.4.370 dropped the extension `VK_KHR_portability_subset`. MoltenVK still offers it and then requires it, and the new validation layers warn that they do not know its name. Six GPU tests failed on that one warning. The engine and these tests now pass over exactly this message, in [`portability.hpp`](../../engine/src/render/portability.hpp); any other warning still fails them. The plan for the driver that needs no such exception is [KOSMICKRISP_PLAN.md](../KOSMICKRISP_PLAN.md).

## Whole suites

| Build | Passed | Failed |
| --- | --- | --- |
| Debug | 203 of 204 | `bootstrap.legacy-provenance` |
| ASan and UBSan | 33 of 34 | the same |
| ThreadSanitizer | still running when this was written | |

- That test needs the `legacy/sage` submodule, which this checkout does not have. The sanitizer builds have no graphics: they cover the new values of the rivers, not how the water is drawn.
- `m9.player-fields` may now take 600 s instead of 450 s; it took 376 s.

## Limits

- What lies under water is looked up among what the picture already shows. The bend weakens towards the picture's edge, and where the bent ray finds nothing under water the straight view stays. The effect fades out between 70 and 120 m.
- Only within 128 m around the player, on the shallow-water grid, is there mud. Rivers further away turn brown by rain alone.
- Rain turns all rivers brown at once and by the same amount. It does not yet matter how much land drains into each.
- Silt is only seen. It neither settles on the bed nor changes it.
- Under water the sea keeps its own colour; there is still no view from below inside a river.
