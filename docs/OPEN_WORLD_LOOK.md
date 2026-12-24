# Open-world look plan

Status: Phase 1 done, 2026-12-23 ([report](evidence/OPEN-WORLD-LOOK-2026-12-23.md)).
Phase 2 done, 2026-12-24 ([report](evidence/OPEN-WORLD-LOOK-PHASE2-2026-12-24.md)).
Phase 3 done, 2026-12-24 ([report](evidence/M8-FOLLOWUPS-2026-12-24.md)). Phase 4 is M9.

This plan adapts the proposal "Meiro Open-World Visual, Ecological &
Architectural Considerations" to the engine as it exists. The proposal was
written from captures, without access to the code. Its direction is adopted;
this page records what changes on contact with the code and which milestone owns
each part. [ROADMAP.md](ROADMAP.md) stays the canonical status page.

## What the proposal assumes, and what is true here

| Proposal | In the engine | Decision |
| --- | --- | --- |
| Sky needs dithering against banding | The final 8-bit image is already dithered (triangular noise). With ReShade effects on, the image is cut to 8 bits before the effects and not dithered after them | Fix the effects path; add a banding measurement that fails without dithering |
| Rayleigh/Mie scattering | Present since M4 (Hillaire lookup tables, aerial perspective) | Keep; add height fog on top |
| Hardware or compute tessellation | Tessellation shaders are ruled out by [ADR 0002](decisions/0002-hybrid-gpu-driven-architecture.md) §2 | Compute displacement only |
| GPU-driven visibility, LOD and culling | Present since M6 and M8 | No new work; measure only |
| Global illumination with a ray-tracing switch | Present since M7 | Validate per biome; interiors and alleys come with the city rebuild |
| Export to "SAGEPAK2" | Does not exist yet; [DCC_IMPORT.md](DCC_IMPORT.md) only names it as a future cooker. The world file is `.sage2world` | Extend `.sage2world` with a version bump |
| Splat and tessellation masks | Splat weights exist (eight channels before Phase 2, now twelve) in a three-level surface cache | Extend the splat; no tessellation mask |
| "Vibrant" fog | A separate project that plays back recorded volumes; M20 of the old roadmap | Candidate for authored volumes in M9, not for ambient haze |
| Reactive water, fog and cloth | Planned as M9 | Stays in M9 |
| Torii used as road markers | True: the generator puts one across the road at intervals | Remove; torii only in front of shrines |

## Phases

### Phase 1: light, ground contact and wayfinding (M8 follow-up)

- Sun between 15° and 25° in every biome, warm key against cool sky fill.
- Closed-form height fog per biome, on sky pixels too. M9 froxel fog replaces it.
- No visible sky banding, with effects off or on, shown by measurement.
- Rocks and masonry take on the terrain's colour, roughness and normal over
  their bottom 20–50 cm.
- Roads get broken paving edges, gravel shoulders, ruts and verge plants.
- Steep city terraces get a coursed-stone surface instead of stretched paving.
- Road torii are replaced by secular road furniture (below).
- Towers stand on battered stone podiums that reach the ground.

**Exit:** the standard views of all five biomes, ray tracing off and on, show
the points above; no torii stands without a shrine; streaming stays at or below
1 ms p99 on the main thread; all test suites pass.

### Phase 2: erosion and growth (M8 "data-driven biome graphs")

1. **Erosion pre-pass** at cook time, hydraulic then thermal, writing the maps below.
2. **Growth.** Four strata (canopy, sub-canopy, shrubs, ground cover) compete for
   light, through a tracked canopy height field, and for moisture over 20–50
   simulated years. This follows the dense, layered planting of the Miyawaki method.
3. **Feedback.** Root density lowers erodibility, collects soil and moss; bare
   steep slopes shed scree. One feedback pass, not a loop to convergence.
4. **Output.** Instances gain age, lean and stress; the splat gains needles, moss,
   mud and scree.

**Exit** (passed, 2026-12-24): the full world still cooks in under 30 s (the proposal
asked this only of a test sector), the same seed gives the same file, four
strata are visible in the forest, and placement follows the flow and soil maps.

### Phase 3: city and per-biome assets (M8 "per-biome asset libraries, city walls")

Retaining-wall kits for 35–45° slopes, hero roofs and joinery, and rock and
cliff sets per biome. The city is rebuilt in three tiers: landmarks; terraced
housing, markets and stepped alleys; street clutter and overgrowth. Hero pieces
are sculpted with `sculta`; broad surfaces share trim materials.

**Exit** (passed, 2026-12-24): the skyline no longer repeats one tower, and foundations
meet slopes without gaps at every level of detail. Cliff meshes per biome and stepped
alleys beyond the grand stairs were not built.

### Phase 4: reactive world (M9)

Shoreline water, moving fog, cloth and wind through the shared field bus. The
M9 section of the roadmap remains the specification. **Exit:** M9's exit gate,
plus a stable 60 fps on the M4 Pro at 1280×720 with ray tracing off and on.

## Terrain map interface (Phase 2 specification)

Before Phase 2 the generator was a pure function: any point could be sampled without
stored data, and the editor re-cooks single nodes from it after an edit.
Erosion is not local, so its result has to be stored and shipped.

- One grid over the whole world (14,336 × 8,192 m) at 8 m: 1,792 × 1,024 cells.
- It is held in memory by the generator and stored compressed in `.sage2world`,
  between the nodes and the index. Damaged maps are rebuilt from the seed on opening.
- `Generator::sample` adds the height change to the natural height, before roads and
  user overrides. Roads and edits therefore keep their exact shape. The height change
  is read with a quadratic B-spline, not bilinearly as first planned: low sun would
  show the creases of an 8 m bilinear grid. The other maps are bilinear.
- The road's profile follows the eroded ground.

| Map | Encoding | Meaning | Used by |
| --- | --- | --- | --- |
| `height_delta` | i16, 1/64 m (±512 m) | deposition minus erosion: negative where ground was removed | terrain height |
| `flow_accumulation` | u8, log2 of upstream area | where water collects | moisture, wet and mud splat, stream beds |
| `soil_depth` | u8, 1/32 m (0–8 m) | loose material over rock | tree size and density, rock splat |
| `curvature` | i8, scaled Laplacian | ridge or hollow | moss, snow, shrub layer |

These take 5 bytes per cell, 8.8 MiB in memory. `slope` is derived from the final
height at the point of use: a stored copy would go stale after an edit.

Known limits:

- An edit in the editor changes height, not flow. Water does not reroute, and a new
  cook does not change that: erosion works on the landform of the seed, not on edits.
- The map rebuilt for a damaged file matches the cooked one on the same kind of
  processor. Elsewhere the mathematics library may round differently.
- Deep hollows without an outlet (more than 5 m) hold no lake. Their water seeps away
  at the lowest point; streams used to run on over the rim.
- The feedback pass of the erosion uses an estimate of the plant cover per 8 m cell
  (`stand_cover`), from fertility, soil and moisture. Single plants are grown later,
  tile by tile, from the finished maps.

## Road furniture

| Name | What it is | Where |
| --- | --- | --- |
| Ichirizuka (一里塚) | Earthen distance mound with one marker tree, in facing pairs | At regular distances along the open road. The historical spacing, one ri (about 3.9 km), is shortened to about 1.2 km to suit a 10 km route |
| Dōhyō (道標) | Carved stone milepost on a stacked base | Junctions and intermediate distances |
| Jōyatō (常夜灯) | Stone lantern that is a real light | Bridgeheads and checkpoints; junctions once the road has any |
| Sekisho (関所) | Timber checkpoint gate | City entrances, a major bridgehead, the mountain checkpoint |
| Torii (鳥居) | Entrance to a shrine | Only on the approach to a shrine, facing it |

No prop carries readable text until someone who reads Japanese has checked it.

## Biome references

Named places set direction only; no assets or photographs are copied.

| Biome | References | Features to reach |
| --- | --- | --- |
| Rocky coast | Jōgasaki, Matsushima, Big Sur, Humboldt | Layered sea stacks, foam lines, dark wet rock, stunted pines |
| Dense forest | Yakushima, Hoh | Several strata, mossy roots, nurse logs, light shafts, valley mist |
| Snowy mountains | Dolomites, Kamikōchi | Sharp spires, wind-packed ledges, scree aprons |
| Vertical city | Hongyadong, Jiufen, Himeji's stone walls | Timber storeys on cliffs, curved battered bases, stepped alleys |
| Floating islands | Zhangjiajie | Sandstone pillars, overhanging plants, cloud around the bases |
| Battlefields and roads | Sekigahara, Scottish Highlands | Framed sightlines, earthworks, muddy ruts, overcast light. Not a biome yet |

Colour stays within the range that the M7 material validator accepts: linear
albedo 0.025–0.85 for non-metals and roughness 0.04–0.99. Leaves may go below that,
because their colour includes the shade inside the crown.
