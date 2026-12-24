# Iso · 磯 · The dragon coast

![The sea gate at dusk, rendered in Blender](previews/vista.jpg)

A broken volcanic shore with pale headlands and wind-trained black pine.
The 24 model pairs stand alone. The still combines their exports with a sea,
foam, haze, lighting and a small mixed wood for scale. Keep each glTF beside
its matching binary and the shared `maps/` directory.

## Reading the shore

- **From the water.** `dragon_gate` opens to the seabed, `twin_windows` keeps
  a central pier, and `oculus` retains a lower sill. Look through them along
  source +Y. The three passages cut all the way through. `smuggler_cove`
  has a recessed back. Keep the two silhouettes distinct.
- **From the cliff.** The tuff shoulders take grass on gentle slopes. Tilted
  bedding, joints, salt-darkened toes and the broken column field carry the
  shape below the waterline. For the large pieces put mean sea level at Z = 0.
  The table includes the buried depth. The crown of the big gate rises 25.85 m
  above that plane.
- **From the strand.** Set the two basins into a rock shelf, with their own
  still water at local Z = 0.287 m. Hide the `pool_water` node for an empty
  pool. The wet edge follows the lip. Pebbles, shell colonies and soft-bodied
  animals are also available at close range. The separate shingle patch and
  plants use the origin as bed or root level.
- **On the windward edge.** The flag pine bends toward +X. Keep the exposed
  side bare. The taller black pine has a rising leader and asymmetric pads.
  Preserve the two-sided needle cutouts at alpha 0.39. The four sprays on
  [the atlas](maps/shoots.png) are drawn by [needles.py](source/needles.py).

The tables give full mesh bounds in source axes. Each reduced mesh shares
the same origin. Select its triangle count to open the file.

## Dragon holes and headlands

![Dragon holes and headlands](previews/rock.jpg)

| Asset | Width × depth × height (m) | Triangles | LOD1 |
| --- | ---: | ---: | ---: |
| [dragon_gate](dragon_gate.gltf) | 46.64 × 16.77 × 30.88 | 52,000 | [8,666](dragon_gate_lod1.gltf) |
| [twin_windows](twin_windows.gltf) | 35.93 × 12.65 × 18.20 | 40,114 | [6,684](twin_windows_lod1.gltf) |
| [oculus](oculus.gltf) | 21.76 × 9.42 × 28.48 | 30,456 | [5,076](oculus_lod1.gltf) |
| [smuggler_cove](smuggler_cove.gltf) | 36.72 × 19.94 × 23.18 | 52,000 | [8,666](smuggler_cove_lod1.gltf) |
| [razor](razor.gltf) | 20.28 × 11.32 × 34.80 | 36,400 | [6,066](razor_lod1.gltf) |
| [sentinel](sentinel.gltf) | 22.03 × 13.66 × 27.87 | 48,284 | [8,046](sentinel_lod1.gltf) |
| [pine_table](pine_table.gltf) | 23.35 × 14.74 × 14.64 | 50,514 | [8,418](pine_table_lod1.gltf) |
| [dipping_bluff](dipping_bluff.gltf) | 40.26 × 18.33 × 24.73 | 52,000 | [8,666](dipping_bluff_lod1.gltf) |
| [colonnade](colonnade.gltf) | 25.68 × 8.89 × 16.84 | 15,072 | [3,120](colonnade_lod1.gltf) |
| [tilted_ribs](tilted_ribs.gltf) | 5.80 × 3.73 × 1.78 | 11,520 | [2,880](tilted_ribs_lod1.gltf) |
| [backbone](backbone.gltf) | 24.80 × 7.06 × 7.61 | 24,514 | [4,084](backbone_lod1.gltf) |
| [storm_blocks](storm_blocks.gltf) | 4.51 × 2.72 × 2.16 | 7,680 | [1,920](storm_blocks_lod1.gltf) |

## Shallows and salt wind

![Shallows and salt wind](previews/littoral.jpg)

| Asset | Width × depth × height (m) | Triangles | LOD1 |
| --- | ---: | ---: | ---: |
| [round_pool](round_pool.gltf) | 4.46 × 4.09 × 1.39 | 87,132 | [15,418](round_pool_lod1.gltf) |
| [rift_pool](rift_pool.gltf) | 8.01 × 2.52 × 1.40 | 87,132 | [15,418](rift_pool_lod1.gltf) |
| [shingle](shingle.gltf) | 2.65 × 1.46 × 0.18 | 33,920 | [8,480](shingle_lod1.gltf) |
| [mussels](mussels.gltf) | 0.43 × 0.51 × 0.09 | 15,092 | [4,116](mussels_lod1.gltf) |
| [anemone](anemone.gltf) | 0.32 × 0.30 × 0.19 | 8,412 | [1,110](anemone_lod1.gltf) |
| [ochre_star](ochre_star.gltf) | 0.38 × 0.29 × 0.04 | 2,100 | [360](ochre_star_lod1.gltf) |
| [wrack](wrack.gltf) | 1.19 × 1.38 × 0.16 | 1,672 | [608](wrack_lod1.gltf) |
| [dune_grass](dune_grass.gltf) | 1.22 × 0.97 × 0.78 | 5,221 | [1,109](dune_grass_lod1.gltf) |
| [black_pine](black_pine.gltf) | 6.69 × 5.79 × 7.04 | 20,038 | [4,655](black_pine_lod1.gltf) |
| [flag_pine](flag_pine.gltf) | 6.00 × 4.06 × 4.23 | 20,038 | [4,655](flag_pine_lod1.gltf) |
| [bindweed](bindweed.gltf) | 1.29 × 1.24 × 0.15 | 4,224 | [2,704](bindweed_lod1.gltf) |
| [seaside_daisy](seaside_daisy.gltf) | 0.64 × 0.61 × 0.29 | 14,712 | [1,766](seaside_daisy_lod1.gltf) |

## Planting plan

Use [ProcThreeTree](../../../reference/ProcThreeTree/README.md) for mixed woods
and [Citadel's Miyawaki model](../citadel/source/cinema/miyawaki.py) for stand
composition. In [grove.py](source/grove.py) the headland gets three candidates
per square metre. Ray casts reject bare air, steep faces and low ground.
A seaward salt gradient and increasing soil depth inland feed the same
`wood()` competition loop as Citadel. After 32 simulation steps the
[headland schedule](headland.csv) contains 28 survivors, including black pine,
camellia, camphor and blue oak. The species mix is an art study. Heights are
model predictions. The CSV uses the Blender still's coordinates and lists
only the simulated stand. Individual exposed pines and foreground flowers
are art-directed specimens.

Keep this distinction in the next pass. Compare the old pine leader with
ProcThreeTree's `src/pine.js`, the root collar against `src/root-site.js` and
reduced shoot coverage against `src/foliage-mips.js`. Use the
[palace checklist](../kage/CHECKLIST.md) for the transition to tended gardens.
Preserve open rock around the windows. Large trees belong on soil pockets.

## Sources and surface data

The [Jōgasaki Coast study](https://izugeopark.org/wp/wp-content/uploads/2017/12/ito_n_jogasaki_une_90_80.pdf)
and [sea arch lifecycle](https://home.nps.gov/havo/learn/nature/sea-arches.htm)
informed the rock profiles. [Tide pools](https://oceanservice.noaa.gov/facts/tide-pool.html),
[Pacific sea stars](https://www.nps.gov/redw/learn/nature/seastars.htm)
and [Japanese black pine](https://arboretum.harvard.edu/plant-bios/japanese-black-pine/)
informed the close pieces. This fictional coast mixes Pacific references.

All model geometry and needle art in the exports come from the recipes.
The three 1K JPGs per surface are diffuse, OpenGL normal and packed
occlusion/roughness/metalness from [Poly Haven, CC0](https://polyhaven.com/license).
See [SHA256SUMS](maps/SHA256SUMS).

- Dimitrios Savva · [Rock Face 04](https://polyhaven.com/a/rock_face_04),
  [Seaside Rock](https://polyhaven.com/a/seaside_rock), [Pine Bark](https://polyhaven.com/a/pine_bark)
- Amal Kumar · [Marble Cliff 06](https://polyhaven.com/a/marble_cliff_06)
- Charlotte Baglioni · [Grass Ground](https://polyhaven.com/a/grass_ground)
- Optional studio sky · [Qwantani Dusk 2 PureSky](https://polyhaven.com/a/qwantani_dusk_2_puresky)
  in `resources/qwantani_dusk_2_puresky_4k.hdr`. The still falls back to a solid sky.

## Rebuild and inspect

Run in this folder with Python 3.12 and Blender 5.3. The generator shares
[Mori's mesh tools](../mori/source/mesh.py) and [Kaidō's glTF writer](../kaido/source/craft.py).
Z is up in the source and Blender, Y in glTF. Preserve linear `COLOR_0`
and the four normalized `_WEATHER` channels for contact, growth, moisture
and wind. The models contain no animation.

```sh
python3.12 -m venv ../../../build/iso/env
PY=../../../build/iso/env/bin/python
"$PY" -m pip install -r source/requirements.txt
"$PY" source/needles.py
"$PY" source/carve.py
shasum -a 256 -c maps/SHA256SUMS
blender -b --factory-startup --python-exit-code 1 -P source/studio.py
blender -b --factory-startup --python-exit-code 1 -P source/vista.py -- --final
```

Pass base names to `carve.py` for a partial rebuild. Studio saves packed
meshes and portraits under `build/iso/`. For mixed stands in both stills,
use [Citadel's local tree packs](../citadel/source/cinema/README.md).
Without them the growth study still runs, leaving unavailable instances out
of the still and their pack fields empty in the build CSV.

Both levels passed glTF validation and packed Blender reimport for all 24 pairs.
The 30 rock and pool exports have closed, consistently wound stone skins after
welding coincident positions across material seams. Along +Y the gate clears
(X,Z) = (0,8), the twins clear (−8,4) and (5,3), and the eye clears (−2,11).
The cave blocks (−2,3). These are mesh sightlines. Collision, tides, placement,
streaming and in-game performance remain outside the asset study.
