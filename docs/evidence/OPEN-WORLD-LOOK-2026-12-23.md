# Open-world look, Phase 1

- **Date:** 2026-12-23. **Host:** Apple M4 Pro, macOS, MoltenVK. Linux and Windows have not been run
- **Plan:** [OPEN_WORLD_LOOK.md](../OPEN_WORLD_LOOK.md)
- **Result:** every exit criterion passes on this host. Known flaws are listed below

| Exit criterion | Result |
| --- | --- |
| Views of all five biomes, ray tracing off and on | 13 views off, 5 on; compared by eye, no difference in layout or exposure |
| No torii without a shrine | `m8.world-roadside`, three seeds: each torii faces its own shrine, 3 to 8 m away |
| Streaming at or below 1 ms p99 on the main thread | 0.829 ms in the flight, 0.657 ms over the whole run (was 0.728 in the flight) |
| At most 0.8 ms more GPU time at 1280x720 | −0.28 to +0.59 ms per view, table below |
| World cook under 30 s | 16.1 s |
| All suites | 102/102 Debug, 23/23 ASan/UBSan, 23/23 TSan |

## What changed

- **Light.** The sun stands 16 to 24 degrees up and lights the route from the side. Each biome has its own height
  fog, on terrain and sky alike. The formula is checked against numeric integration.
- **Banding.** The world is dithered in encoded values, after the last effect. ReShade effects get a 10-bit buffer
  when all of them can use it, and 8 bits otherwise. Share of a still sky that shows contour steps: 0.149
  undithered, 0.011 dithered, 0.021 with effects.
- **Ground.** Props take on the terrain's soil over their lowest 20 to 50 cm. Roads have broken slabs, gravel, dirt
  and wheel wear. City terraces are coursed stone. Moss and snow follow the ground at the prop, not at the camera.
- **Road furniture.** On the default route: 10 pairs of distance mounds, 21 shrines each with a torii, two lanterns and
  a stone, 3 checkpoints, and lamps at both ends of 21 bridges. No prop carries text.
- **Towers** stand on stone podiums in 4 m tiers. A tower is left out where a podium cannot reach the ground within
  six tiers. A test checks that every podium corner rests on terrain or on another tier.
- The prop set is 28,038 triangles (limit 60,000); the largest road prop is 2,998 (limit 3,000).

## GPU cost

The old commit (`dd860c9`) and the new code ran alternately, twice each, with nothing else on the GPU. Lower of the two runs, in ms:

| View | Before | After | Change |
| --- | --- | --- | --- |
| coast | 7.31 | 7.18 | −0.13 |
| forest | 6.98 | 7.57 | +0.59 |
| mountain | 7.16 | 7.45 | +0.29 |
| city | 11.39 | 11.11 | −0.28 |
| islands | 6.93 | 7.49 | +0.56 |
| road_forest | 7.10 | 7.38 | +0.28 |

Runs of one build differed by up to 1.4 ms, so the smaller changes are within noise. Podiums first cost the city 3.3 ms of
shadow drawing. Three changes recovered it: buried stones are not placed, podiums cast shadows from their simplified
meshes, and the farthest shadow cascade uses the coarsest mesh sooner. In the flight the median GPU frame went from 8.52 to 9.20 ms.

## A test failure on the way

`m8.world-streaming` (ASan) and `m8.world-corruption` (TSan) each failed once, in the same parallel run, because
`cook_world` could not write its file. Neither failed again. Their temporary folders were gone, although a failed test leaves
its folder behind. The likely cause is that tests shared a folder: the name was only a clock reading, and macOS releases newly
built programs from its security scan at the same moment (two started 84 ns apart in a trial). An actual clash was not
reproduced. Each test now claims a folder that did not exist, and a failed cook prints its reason. Both trees then passed in full.

## Known flaws

- Distant trees show a hard vertical edge between their lit and shaded halves. The low sun makes this more visible.
- The forest's valley mist is faint from the road.
- Terrain meets the foot of a terrace wall in a soft, blurred band.
- A height edit on a steep city slope can remove a tower whose podium no longer reaches the ground.
- Lighting outside world mode still dithers in linear light, as before.
- The review of this change was done by its author, not independently.

## Carried over from earlier work

The use-after-free in the Jolt job bridge (fixed in `engine/src/physics.cpp`) still has no regression test. A reliable one has to
hold the job pool's workers, step, then destroy `PhysicsWorld`, which the engine library does not export.

To work in a second clone, link `.cache/` and `reference/` from the first: they are not in git, but the build and the M4 showcase
tests need them. Run `m8.player-world` alone, because it fails on timing when anything else uses the GPU.

## Captures

[Before](open-world-look/before), [after](open-world-look/after), [after with ray tracing](open-world-look/after-rt) and
[road furniture](open-world-look/places). The road views were moved to eye height on the road, so their "before" images
were rendered again from `dd860c9`.

```bash
tools/world_shots.sh /tmp/after
tools/world_shots.sh /tmp/places docs/evidence/open-world-look/places.txt
ctest --test-dir build/m03 -R "m8|fx"
```
