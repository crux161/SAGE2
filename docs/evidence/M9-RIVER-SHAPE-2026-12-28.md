# M9, eleventh slice: winding rivers

- **Date:** 2026-12-28. **Host:** Apple M4 Pro, macOS, MoltenVK, Debug build of the player. Nothing here has run on Linux, on Windows or on another GPU
- **Covers:** the line "Rivers that vary" of item 3 of [M9](../ROADMAP.md). M9 is not promoted
- **Code:** `RiverNet::wind` and `carve` in [`world/river.cpp`](../../engine/src/world/river.cpp), the water's course in [`world/river_flow.cpp`](../../engine/src/world/river_flow.cpp), broken water in [`world_near.slangh`](../../shaders/world_near.slangh) and [`lighting_gbuffer.slang`](../../shaders/lighting_gbuffer.slang)

![First and second row: the same place before and after, the lower gorge and the forest. Last row: a riffle in the forest with foam over its stones, and a bend in the gorge with its bar](m9-media/river_shape.jpg)

## What it does

- **Rivers wind.** The points of a biome file give the line a river winds about. It swings to alternate sides, each bend 4.4 to 6.6 widths long and up to one width off the line. The course depends on the world's seed.
- **The width varies** between 0.70 and 1.45 times the mean: narrow in the pools, broad on the riffles, with a slow change of its own on top. The water's edge is ragged and no longer drawn with a ruler.
- **Bends have two sides.** The deepest line lies on the outside, below a steep bank. The inside rises gently to a gravel bar.
- **Pools and riffles.** Pools are dug up to some 1.5 m below the river's even fall, and riffles between them stand up to a third of a metre above it. The water's course is still computed as before; from the new bed it follows by itself that pools lie nearly level and slow, and that riffles run fast and shallow.
- **Broken water.** Where the stones of the bed are about as large as the water is deep, the surface humps over them and foams, and stays in its place while the water runs through. Ripples now grow with the speed, so pools are calmer.
- **Torrents stay as they were.** All this fades where a bed falls more than some 3 m in 100 and is nearly gone at 6.

The landform changed, so the generator's version went from 12 to 13 and worlds are cooked again.

## Checks

`m9.river-beds` now also measures the shape of both rivers of the standard world, seed 1:

| Check | River 1 | River 2 |
| --- | --- | --- |
| Changes of side | 20 | 17 |
| Narrowest and widest, of the mean width | 0.74 and 1.43 | 0.70 and 1.45 |
| Mean depth halfway to the outside of strong bends | 1.45 m | 1.14 m |
| Ground halfway to the inside, above the water | 0.55 m | 0.58 m |
| Mean depth on riffles | 0.84 m | 0.75 m |
| Riffles, as wide as the pools | 1.25 times | 1.26 times |
| Share of the whole fall on the steepest quarter of the way | 70% | 53% |

- It also looks for steps in the ground at 30, 45 and 60 m from the middle, on both sides all along: none above 6 cm.
- `m9.rivers` pins the new course of the water: at most 2.15 m deep and 6.04 m/s in mid-river. It now also looks across the whole river with seeds 1, 42 and the player's own: the fastest water runs at 6.0, 4.9 and 6.8 m/s.
- The road's bridge was checked with seeds 1, 42 and the player's own: at least 9.5 m of room, with water below.

## Cost

The same six river views at 1280 × 720 in the new world, with the shaders of before and of now, one run each and no validation messages:

| Pass | Shaders before | Shaders now |
| --- | --- | --- |
| G-buffer, which draws the water's surface | 1.34 to 2.34 ms | 1.40 to 2.66 ms |
| Sun shadows, which did not change | 1.09 to 3.90 ms | 1.23 to 4.25 ms |

- The G-buffer took 0.05 to 0.33 ms longer. The shadows took up to 0.35 ms longer in the same runs without any change, so most of that may be the GPU's clock and the true cost is not known more closely.
- Whole frames cannot be compared for the same reason. Larger pictures were not measured, because heavy frames slow the whole desktop.

## Whole suites

| Build | Passed | Failed |
| --- | --- | --- |
| Debug | 203 of 204 | `bootstrap.legacy-provenance` |
| ASan and UBSan | 33 of 34 | the same |
| ThreadSanitizer | 33 of 34 | the same |

- That test needs the `legacy/sage` submodule, which this checkout does not have. The sanitizer builds have no graphics: they cover how rivers are made, not how they are drawn.
- `m9.rivers` now builds three worlds. In the full sanitizer runs it hit its limit of 120 s; with 600 s it was run again in both and passed.

## Found on the way

- **Steps in the valley's side.** Inside a bend a place can be as near to one stretch of river as to another, and those lie at different heights. The ground broke by up to 0.55 m where they changed over, and plants hung in the air. The side now takes the mean of all stretches about as near. A few steps of up to 0.15 m are left on steep banks.
- **Pale patches on steep banks and cliffs.** The moving water around the player hides its surface half a metre below dry ground. On steep ground the drawn terrain can lie lower than that, and the water showed through. It is now hidden deeper where the ground is steep. This also cleared the patches in the cliffs by the sea, which are older than this work.
- **Water that shot.** Where a bank is broken for a few metres, the level stopped at its lip and the whole river was pressed through what little stood in the bed: up to 18.6 m/s in one spot. What the bed cannot carry now runs off over the lip, and the speed there is what the fall gives. The old test missed it because it only measured mid-river.
- **A bastion of the city wall hung 1 m in the air** at its corner over a cliff, where the river now runs closer. On such ground the wall now stands up to 3 m lower.
- **A test that depended on luck.** The ball dropped on the bridge kept some speed from earlier in the test. It is put to rest first.

## Limits

- Rivers do not move: no flood shifts a bend or cuts a bank, and there are no islands, side arms or oxbow lakes.
- Bends keep to one width of the authored line. A river that swings through a whole valley has to be drawn that way in the biome file.
- Outer banks are steep ground and do not overhang. Roots and wet earth belong to the line on water plants and wet banks.
- The broken water is drawn and does not push bodies.
- In a pan from one place to another the wet edge on a beach can show small teeth for a while. The shaders of before do the same.
