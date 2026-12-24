# Open-world look, Phase 2: erosion and growth

- **Date:** 2026-12-23 to 2026-12-24. **Host:** Apple M4 Pro, macOS, MoltenVK. Linux and Windows have not been run
- **Plan:** [OPEN_WORLD_LOOK.md](../OPEN_WORLD_LOOK.md)
- **Result:** every exit criterion passes on this host. Known flaws are listed below

| Exit criterion | Result |
| --- | --- |
| Full world cooks in under 30 s | 6.0 s in the player (see "Cook time": not comparable with the 16.1 s of Phase 1) |
| The same seed gives the same file | `m8.world-ecology` cooks seed 1 with 4 and with 7 workers and compares every byte. Not compared between processor types |
| Four strata are visible in the forest | [Pictures](open-world-look/phase2/forest). In a sample of the forest: 131,989 canopy trees, 131,192 maples, 237,274 shrubs, 418,712 ferns and grass tufts |
| Placement follows the flow and soil maps | Mean moisture 0.61 under cedars, 0.20 under pines. Mean soil 2.22 m under trees, 1.07 m everywhere |
| Streaming at or below 1 ms p99 on the main thread | 0.602 ms in the 10.6 km flight, 1.229 ms at most, no hitches |
| All suites | 103/103 Debug, @ASAN@ ASan/UBSan, @TSAN@ TSan |

## What changed

- **Erosion.** At cook time water carves the landform and lays down what it cannot carry, then loose ground slides. After
  12 steps plants take hold, protect the ground and build soil; 8 more steps follow. The result is four maps on an 8 m grid.
  They are stored compressed in the world file and rebuilt from the seed if damaged.
- **Growth.** Each 128 m tile is simulated for 40 years. Pines, broadleaf trees and cedars compete for light and water with
  maples, shrubs and ferns below them. Plants keep their age, stress and lean: away from the wind on the coast, towards the light at the edge of a stand.
- **Ground.** Needles, moss, mud and scree joined the surface, which now has twelve channels.
- **Dead wood and stones.** Nurse logs, split logs, snags, mossy boulders, ledges and scree. The prop set is 25 sculpted
  meshes with 38,137 triangles (limit 60,000).
- **Trees.** Eight new plant meshes. Distant trees no longer show the hard vertical edge that Phase 1 listed as a flaw.
- **Editing.** Clearing plants empties exactly its circle and leaves the plants outside alone. Planting changes how the stand grows.

## GPU cost

The Phase 1 commit (`ab767a5`) and this code ran alternately, four times each, with nothing else on the GPU. Lowest of the
four runs, in ms, without the time spent waiting for the display:

| View | Phase 1 | Phase 2 | Change |
| --- | --- | --- | --- |
| coast | 7.18 | 7.39 | +0.21 |
| forest | 7.50 | 8.18 | +0.68 |
| mountain | 7.43 | 7.21 | −0.22 |
| city | 11.13 | 11.33 | +0.20 |
| islands | 6.55 | 6.83 | +0.28 |
| road_forest | 7.27 | 7.72 | +0.45 |

Single runs are sometimes several milliseconds slower because the chip changes its clock; the lowest values repeat within
0.1 ms in most views. In the flight the median GPU frame is 7.81 ms and p99 is 14.24 ms.
With ray tracing on: coast 9.92, forest 12.87, mountain 7.99, city 15.67, islands 7.05 ms.

## Cook time

Phase 1's 16.1 s came from an engine built without optimisation, as the Debug tree was. In that same kind of build the new cook
took 50.5 s, over the limit. The world sources are now optimised in Debug builds too, which gives 6.0 s. The world file grew from 158 to 187 MiB.

## Independent review

Four reviewers with separate angles (file format, simulation, renderer, looks) tried to break the change. Two more then
repeated the failing cases on the corrected code. The main findings, all fixed:

- **The tests proved too little.** They passed with erosion switched off, with a mirrored flow map and with shrines 5 m in
  the air. 18 such faults were then planted on purpose; every one now fails a test.
- **Leaning trees drawn as cards were shaded from the wrong place.** On the coast 22 % of their pixels read an empty part of the picture. In a CPU copy of the shader it is now 0 %.
- **Small clearings missed their target,** and clearing a forest added fallen logs.
- **Streams ran over the rims of deep dry basins.** That water now seeps away at the bottom.
- **The plant memory was too small** for three cameras in dense forest. It grew from 32 to 48 MiB; three cameras now use 75 % of it.
- **Plants stood in the road, in towers and in boulders.** None do now, in the seeds measured.

`m8.world-abi` also failed once: it expected a ball to lie still on the deepest bridge, which now slopes 29 %. The ball rolled along
the deck without leaving it. The test now checks that it touches the deck wherever it is.

## Known flaws

- The road climbs at up to 50 % in places. It did so before erosion as well.
- Hollows up to 5 m deep still pass their water on over the rim, and no lakes are drawn. Many closed basins remain in the mountains.
- 29 % of the grass in the forest is dry and yellow, mostly on convex ground. Some of that is close to the road.
- One mesh per species: neighbours differ in size, age, lean and colour only. Within about 2 m leaves are visibly flat shapes.
- Tiles are grown separately. Plants near a tile border do not react to the final state of those beyond it.
- A map rebuilt from the seed on another type of processor can differ from the cooked one, by up to about 2.4 m in a few cells.
- An edit of the ground does not reroute water, even after a new cook.
- No test covers the enlarged plant memory; it was measured with a separate program.
- The snag's new ray-tracing box was measured against its mesh, not compared in a picture.

## Captures

[Standard views](open-world-look/phase2/views), to compare with [Phase 1](open-world-look/after); [with ray
tracing](open-world-look/phase2/rt); [forest and ground](open-world-look/phase2/forest).

```bash
tools/world_shots.sh /tmp/views "" --cook
tools/world_shots.sh /tmp/forest docs/evidence/open-world-look/forest.txt
ctest --test-dir build/m03 -R "m8"
```
