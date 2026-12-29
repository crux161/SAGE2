# M9, fourteenth slice: calm water mirrors the scene

- **Date:** 2026-12-28. **Host:** Apple M4 Pro, macOS, MoltenVK, Debug build of the player. Nothing here has run on Linux, on Windows or on another GPU
- **Covers:** the line "Planar reflection for the one calm water level in view" of item 3 of [M9](../ROADMAP.md), and one new line of [QA.3](../ROADMAP.md#gate-qa3--explicit-vulkan-on-discrete-cards). M9 is not promoted
- **Code:** [`render/water_mirror.hpp`](../../engine/src/render/water_mirror.hpp), [`world_mirror.slang`](../../shaders/world_mirror.slang), `world_mirror_*` in [`world_geometry.slang`](../../shaders/world_geometry.slang), `water_mirror` and `report_water` in [`lighting_eval.slang`](../../shaders/lighting_eval.slang)

![Left before, right after: a forest river, reeds, a bank in the forest and cliffs at the coast](m9-media/planar_reflection.jpg)

## What it does

- **One level of water is mirrored.** The lighting pass reports at what heights it sees water, and how far away. The level that fills most of the picture wins, if it is calm. It keeps its place until another is clearly larger, and changes by fading.
- **The scene is drawn a second time, turned over at that level,** at half the resolution and clipped at the water. It has its own simpler light: sun with its shadows, sky, clouds, snow, haze, lanterns, and light through leaves.
- **Waves bend it.** Each point of the water follows its own reflected ray into that picture.
- **Everything else stays as it was.** Other levels, rough water and whatever the view does not cover use screen-space reflections and the sky.
- **It costs nothing when it is not needed:** with ray tracing on, with no calm water in view, or switched off (`--plain-water`), its passes are not in the frame.

## Checks

`m9.calm-water` tests the choice of the level without a GPU: found within 0.0003 m, no flicker between two waters that take turns, no jump before the old one has faded, none in a storm or a cascade.

`m9.player-fields` looks at a forest across a river:

| Check | Result |
| --- | --- |
| Likeness of the water to the scene above it, turned over | 0.72 |
| The same without the mirrored view | 0.23 |
| Drawn with ray tracing on, looking up, or switched off | no, 0 ms |

## Stutter, and what caused it

The user saw new stutter in a demo. There were two causes.

**The mirrored view was too dear.** `sage2_player --world --pace` now walks along a river, looks from side to side and times every frame. 60 Hz allows 16.7 ms:

| Forest bank, 1280 × 720, second lap of 240 frames each | Median | Slowest 1% | Over 16.7 ms |
| --- | --- | --- | --- |
| Without the mirrored view | 13.9 ms | 14.9 ms | 0 |
| First version | 16.5 ms | 17.6 ms | 95 |
| Now | 15.6 ms | 16.6 ms | 2 |

Three things made it cheaper. It picks coarser ground tiles than the picture does. It leaves out what could only be mirrored beyond the farthest water in view, where land hides it. And small plants become cards sooner.

**About every third start hung, before this change too.** The commit before hung in 2 of 6 starts, always in the first frame, and only without validation layers. When the world's river tables arrived, the old buffer was freed and a new one made. The code compared the two handles to see whether the shaders had to be told. The driver may give the new buffer the handle of the freed one, so sometimes they were not told, and read freed memory in a loop of any length. The layers give every object a handle of its own, so no test saw it. The sea's shore map had the same mistake. Both are now bound every frame. `m9.player-start` starts the world twelve times without the layers. With the mistake put back it failed at once.

## Cost

GPU time of a frame, 1280 × 720, ray tracing off, no validation messages:

| View | Without | With | More |
| --- | --- | --- | --- |
| Forest river | 10.0 ms | 11.0 ms | 1.0 ms |
| Pool in a gorge | 9.3 ms | 10.3 ms | 1.1 ms |
| Reeds | 10.7 ms | 11.9 ms | 1.2 ms |
| Bank in the forest | 11.7 ms | 13.2 ms | 1.5 ms |
| Cliffs at the coast | 5.3 ms | 6.1 ms | 0.8 ms |
| Riffle with stones | 13.3 ms | 14.9 ms | 1.6 ms |

## Left open

- The heaviest view stays close to the limit of 16.7 ms. The line "Speed" of M9 covers that.
- One level at a time. A lake and a river below it are not mirrored together.
- Particles and spray are not in the mirrored view. Neither is ground cover beyond 30 m, nor anything narrower than five of its pixels.
- Mirrors in rooms remain [OPT.1](../ROADMAP.md#opt1--portals-mirrors-and-3d-skyboxes-p6).

## Suites

| Suite | Result |
| --- | --- |
| Debug, GPU | 37 of 37 |
| Debug, all others | 175 of 176 |
| Address sanitizer | 34 of 35 |
| Thread sanitizer, the tests that this change touches | 27 of 27 |

The one that fails is `bootstrap.legacy-provenance`. It needs the `legacy/sage` submodule, which is not checked out here.
