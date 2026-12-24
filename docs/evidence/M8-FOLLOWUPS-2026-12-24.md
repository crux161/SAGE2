# M8 follow-ups

- **Date:** 2026-12-24. **Host:** Apple M4 Pro, macOS, MoltenVK. Nothing here has run on Linux, on Windows or on a GPU with hardware ray tracing
- **Closes:** the open items of the [M8 report](M8-2026-12-23.md) and Phase 3 of the [open-world look](../OPEN_WORLD_LOOK.md), except those under "Still open"
- **Phase 2** of the look has its [own report](OPEN-WORLD-LOOK-PHASE2-2026-12-24.md)

| Follow-up | Result |
| --- | --- |
| 64-bit picking and gizmos | No error at 9.9 km from the origin, 7.5 nm at 123,456 km (`m8.picking-gizmo-64`) |
| Decoding straight into staging memory | 13,969 of 14,001 pages in the self-test were written in place; the other 32 were copied |
| Data-driven biomes | Ground, plants, light, fog and grade are read from [`default.s2biome`](../../assets/world/default.s2biome), see [BIOMES.md](../BIOMES.md). The move out of C++ changed no byte of the cooked world |
| Colour-grading LUTs | One cube per biome, from the biome file or a `.cube` file, blended by biome weight ([pictures](m8-followups-media/grades.jpg)) |
| Spline riverbeds | `river` entries in the biome file. Over 515 points a bed never rises by more than 0.47 m downstream, and 94.8 % of the banks lie above it ([pictures](m8-followups-media/riverbeds.jpg)) |
| City walls and city rebuild | Planned from terraces: citadel, walled town, outskirts ([pictures](m8-followups-media/city.jpg)) |
| Rock sets per biome | Eight rocks, five of them new, chosen by the `rocks` line of each biome ([pictures](m8-followups-media/rocks.jpg)) |
| Runtime virtual texturing | Ground pages composited on the GPU where pixels ask for them ([direct left, cached right](m8-followups-media/ground_direct_vs_cached.jpg)) |

## City

Exit criterion of Phase 3: "the skyline no longer repeats one tower, and foundations meet slopes without gaps at every level of detail."

- **Skyline.** Nineteen new building meshes. The plan has 7,300 to 7,430 pieces for the four seeds tried, with two gates each.
  The tests count 2,336 houses in it.
- **Foundations.** The test takes points along the foot of every building and compares them with the cooked terrain meshes. At
  detail levels 0, 1, 2 and 3 (62,113 points on level 0, 79,423 on each other) the shallowest foot is 0.26, 0.25, 0.25 and 0.25 m below ground.
- **Edits.** When the terrain below is edited, houses move with it. Of 1,892 houses tested all remained: 97 moved, 35 got a new podium.
- Planning takes about 50 ms, once, when a world is opened or cooked.

Not built from the Phase 3 text: stepped alleys other than the six grand stairs, and cliff meshes per biome. Cliffs are still terrain with a rock material.

## Virtual texture of the ground

Nine levels of 128 × 128 texel pages, from 8 mm to 2 m per texel, share an atlas of 576 pages (80 MB). Each frame one pixel
in 64 marks the pages it wants; at most 32 are composited per frame, coarse ones first. When more are in view than fit, the
level is lowered by up to 1.25 steps. A pixel whose page is missing works out the ground itself, so nothing is ever blank. Banks,
cliffs and walls are always worked out per pixel. `terrain_direct` in `Sage2WorldSettings` switches the pages off.

1280 × 720, standing still, ray tracing off, median of six frames, one run each, in ms:

| View | G-buffer, direct | G-buffer, pages | Whole GPU frame, direct | Whole GPU frame, pages |
| --- | --- | --- | --- | --- |
| grass | 1.76 | 1.39 | 9.31 | 9.00 |
| riverbed | 1.60 | 0.49 | 10.19 | 9.04 |
| beach | 1.65 | 0.70 | 7.76 | 6.90 |
| city road | 1.36 | 0.94 | 7.26 | 6.88 |
| mountain | 2.25 | 1.79 | 8.54 | 8.11 |
| from 150 m up | 1.88 | 1.36 | 8.02 | 7.56 |

On bare ground the two pictures agree to 42.3 dB (beach), 47.1 dB (riverbed) and 38.3 dB (city road). Two direct runs agree to
45.3, 58.0 and 44.5 dB. Whole pictures cannot be compared this way because plants sway.

The gain while travelling has not been measured: the flight without pages was locked to the display's refresh rate.

## Still open

- `io_uring` and `IoRing`, and every Linux and Windows run. They wait for the test machine.
- Ray tracing still uses boxes for props and trees, so its shadows and reflections are approximate.
- Cooking still blocks the editor, now for about 7 s.

## Tests

| Suite | Result |
| --- | --- |
| Debug | 107/107 |
| ASan and UBSan | 26/26 |
| TSan | 26/26, no warnings |

`m8.player-world`, with the validation layer on: 0 errors, 0 warnings. In its flight of 10.6 km through all biomes, in ms:

| | p50 | p99 | Max |
| --- | --- | --- | --- |
| Streaming on the main thread (limit 1 ms at p99) | 0.061 | 0.490 | 0.988 |
| Whole frame | 9.58 | 16.83 | 20.19 |

Frames over 33 ms: 0. An earlier flight with the same code had one, of 37.8 ms. The GPU composited 28,914 ground pages during the whole self-test. The world cooks in 7.6 s.

## Reproduce

```bash
cmake --build --preset m03
ctest --test-dir build/m03 --output-on-failure
```

Still views, with and without the ground's pages: `tools/world_shots.sh OUTDIR VIEWS --cook` and the same with `--direct-ground`.
