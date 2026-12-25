# Kage · 影 · Court of the Hollow Moon

[Explore the floating court and six interiors](previews/moon/index.html) · [Blender scene guide](source/moon/README.md)

![A dark audience hall and bell tower beyond the lanterns](previews/vista.jpg)

Twenty independent palace, street and spring-house assets for Meiro. Each has
a full mesh and a reduced mesh. The [master checklist](CHECKLIST.md) tracks
the pieces, the reference studies and the next planting work.

The whole castle, floating with the moon, is a separate [film model](source/hollow_moon/README.md) for stills. It is not
part of this kit.

## The silhouette

![Audience hall from below and pavilion from the side at full detail and LOD1](previews/roof.jpg)

From left to right, the hall's projecting brackets, the water pavilion and its
LOD1. Read the roof from the middle out. A low line hangs between the corners,
tile rolls fan out over the rafters, then a narrow blade bends up. Its last
two cross sections share the same horizontal centre so the tip rises
vertically. Keep the bright edge fine against a dark sky. The full-size roofs
and the lantern hood use [the same roof profile](source/frame.py).

The local `reference/castle/` studies guided the blades, tall diminishing
tiers, open undercroft, brass curls and deep shadows. The
[Palace Museum building catalogue](https://www.dpm.org.cn/explore/buildings/p/6.html)
informed the use of linked courts and distinct ceremonial and residential
buildings. The layout, proportions, hollow moon device and fittings are
original. The street and water pieces bring Japanese vernacular details
into this fictional precinct.

## Assembly notes

- **Axis.** Approach the gate from source −Y. Its passage clears 4.2 m at
  grade. Allow space for the projecting roofs beyond each footprint. Set
  the broad hall at the end of the approach with the bell tower behind.
  Keep the axis empty except for the runner and low lights. The moon screen
  and empty dais are independent interior pieces. The buildings are exterior
  shells with dark door recesses. The gate, gallery, upper watch platform
  and pavilion have open spans.
- **Edges.** Use a 2 m planning grid. Both walls and the gallery repeat at
  6 m along X. Their roof ends overlap slightly. Put the gallery rail on
  the outside (+Y). The pavilion deck is 3.22 m above its local origin.
  Its piers continue down to −1.36 m. Allow for ground and water fitting.
- **Lane.** Paving occupies 4 × 4 m. Align the 4 m long 側溝 modules at Z = 0
  with the top of the paving and recess the bed 0.49 m. Swap the open
  channel for the crossing beside doors. Its slotted covers share the
  `fieldstone` node. Set the 4 m bowed inuyarai against the wall with
  its foot projecting toward the street.
- **Spring precinct.** The [Harie spring-house study](https://www.np.emb-japan.go.jp/jrc/videotopics2015b.html)
  informed the separate water uses. The kabata takes a high bamboo inlet on
  the left and steps down through three basins. The spill lips open toward
  +X. The independent 4 m rill has its water at +0.482 m and needs a raised
  support or slope to feed the inlet. Keep the spring network separate from
  street runoff. Hide the `spring` group to remove the static water.
- **Planting.** Use [ProcThreeTree](../../../reference/ProcThreeTree/README.md)
  specimens and [Citadel's Miyawaki model](../citadel/source/cinema/miyawaki.py).
  The [shared growth study](../iso/source/grove.py) starts with three holes
  per square metre, a damp margin and a sheltered bank. It uses Citadel's
  species, light competition and yearly mortality. [East](outer_bank.csv)
  retains 18 of 144 candidates after 36 steps and [west](west_bank.csv)
  retains 32 of 165 after 31. The schedules use the still's coordinates.
  The trees remain separate from the architecture.

Tables show full bounds including overhangs, steps and below-grade work.
The last column links to the reduced model at the same pivot.

## Halls and towers

![Halls and towers](previews/silhouette.jpg)

| Asset | Width × depth × height (m) | Triangles | LOD1 |
| --- | ---: | ---: | ---: |
| [audience_hall](audience_hall.gltf) | 29.72 × 20.14 × 18.64 | 145,244 | [13,348](audience_hall_lod1.gltf) |
| [bell_tower](bell_tower.gltf) | 15.39 × 15.39 × 39.91 | 165,556 | [17,092](bell_tower_lod1.gltf) |
| [moon_gate](moon_gate.gltf) | 21.86 × 12.66 × 15.09 | 110,060 | [9,868](moon_gate_lod1.gltf) |
| [watch_corner](watch_corner.gltf) | 11.59 × 11.59 × 15.08 | 44,668 | [5,188](watch_corner_lod1.gltf) |
| [inner_residence](inner_residence.gltf) | 19.53 × 11.73 × 8.63 | 57,552 | [6,108](inner_residence_lod1.gltf) |
| [water_pavilion](water_pavilion.gltf) | 14.15 × 12.19 × 14.12 | 43,364 | [4,504](water_pavilion_lod1.gltf) |
| [archive](archive.gltf) | 11.59 × 14.29 × 12.12 | 43,000 | [4,064](archive_lod1.gltf) |
| [gallery](gallery.gltf) | 6.04 × 4.99 × 4.85 | 7,740 | [860](gallery_lod1.gltf) |

## Thresholds and street life

![Thresholds and street life](previews/details.jpg)

| Asset | Width × depth × height (m) | Triangles | LOD1 |
| --- | ---: | ---: | ---: |
| [moon_screen](moon_screen.gltf) | 6.73 × 0.84 × 5.14 | 5,564 | [1,412](moon_screen_lod1.gltf) |
| [empty_dais](empty_dais.gltf) | 6.00 × 11.02 × 5.60 | 1,168 | [516](empty_dais_lod1.gltf) |
| [bracket_set](bracket_set.gltf) | 2.91 × 2.61 × 1.97 | 500 | [84](bracket_set_lod1.gltf) |
| [court_lantern](court_lantern.gltf) | 0.89 × 0.89 × 1.77 | 23,108 | [1,452](court_lantern_lod1.gltf) |
| [earthen_wall](earthen_wall.gltf) | 6.04 × 1.77 × 3.87 | 5,612 | [268](earthen_wall_lod1.gltf) |
| [plaster_wall](plaster_wall.gltf) | 6.04 × 1.77 × 3.87 | 5,248 | [316](plaster_wall_lod1.gltf) |
| [inuyarai](inuyarai.gltf) | 4.00 × 0.61 × 0.96 | 15,924 | [756](inuyarai_lod1.gltf) |
| [kabata](kabata.gltf) | 7.48 × 5.66 × 5.26 | 21,468 | [2,424](kabata_lod1.gltf) |
| [court_paving](court_paving.gltf) | 3.99 × 3.99 × 0.19 | 588 | [252](court_paving_lod1.gltf) |
| [sokko_open](sokko_open.gltf) | 4.00 × 0.80 × 0.49 | 236 | [108](sokko_open_lod1.gltf) |
| [sokko_crossing](sokko_crossing.gltf) | 4.00 × 0.80 × 0.49 | 1,228 | [588](sokko_crossing_lod1.gltf) |
| [spring_rill](spring_rill.gltf) | 4.00 × 0.55 × 0.59 | 128 | [72](spring_rill_lod1.gltf) |

## Authoring

Keep each glTF with its matching binary and `maps/`. Metres, Z up in source
and Blender, Y up in glTF. Material groups carry linear `COLOR_0` tint and
Kaidō's normalized `_WEATHER` bytes for contact, growth, moisture and wind.
The timber assembly includes bearing blocks, crossed arms and pegged
members. Joint details serve the visual model. Structural engineering,
traversal, collision, illumination, drainage and in-game placement remain
outside this art pass.

From this folder, with Python 3 and Blender 5.3 on the path, run

```sh
python3 source/craft_court.py
shasum -a 256 -c maps/SHA256SUMS
blender -b --factory-startup --python-exit-code 1 -P source/studio.py
blender -b --factory-startup --python-exit-code 1 -P source/profile.py
blender -b --factory-startup --python-exit-code 1 -P source/vista.py -- --final
```

For one pair, pass a base name such as `moon_gate` to the first command.
The authoring script reuses [Kaidō's writer](../kaido/source/craft.py).
Studio imports the actual glTFs, packs the textures and saves clean mesh
files in `build/kage/` before adding lights and cameras. Profile renders
the joinery and both pavilion silhouettes. Vista arranges the pieces for
one still. Moon, atmosphere, processional carpet, lights, water and land
are studio dressing. For the background woods use the local packs from
[Citadel](../citadel/source/cinema/README.md). Missing packs leave the
corresponding trees out of the render.

All 40 exports passed glTF validation. Reopening every packed Blender file
confirmed the mesh triangle count, colour attribute, weather attribute and
packed images. The two LODs are separate files for later selection.

## Surface sources

Original geometry. The shared 1K JPG diffuse, OpenGL normal and packed
occlusion/roughness/metalness maps are [Poly Haven CC0](https://polyhaven.com/license).
[Rock Surface](https://polyhaven.com/a/rock_surface) by Amal Kumar supplies
masonry and tile. [Rough Wood](https://polyhaven.com/a/rough_wood) and
[White Plaster 02](https://polyhaven.com/a/white_plaster_02) by Rob Tuytel
supply the frame, bamboo, plaster and earth. [Map checksums](maps/SHA256SUMS).
