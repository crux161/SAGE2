# Kaidō · Meiro roads and terraces

![Blender studies of the checkpoint, road markers, fern and masonry modules](previews/kaido.jpg)

Open one `.gltf` with its matching `.bin` and the shared `maps/` directory. These are
standalone art assets. The panels above use independent framing. Dimensions below are
in metres. Source and Blender axes are Z up. glTF maps source XYZ to (X, Z, −Y).

| Asset | Placement in source coordinates | Triangles | LOD1 |
| --- | --- | ---: | ---: |
| [Sekisho](sekisho.gltf) | Approach from −X. Threshold centred at grade, posts 5.8 apart. Wings span 16.71, ridge height 6.07. | 31,560 | — |
| [Ichirizuka](ichirizuka.gltf) | One enoki per mound. Place facing pairs on opposing verges. Soil skirt diameter 9.1, crown height 9.16. | 139,989 | [23,882](ichirizuka_lod1.gltf) |
| [Dōhyō](dohyo.gltf) | Junction stone, 1.90 high. Incisions face −Y and +X. Faces below the arrows are reserved for reviewed place names. | 500 | — |
| [Jōyatō](joyato.gltf) | Bridgehead or approach. Foot 1.24 square. Luminous screen centre 1.48 above grade, bud at 2.46. | 5,280 | — |
| [Yabusotetsu](yabusotetsu.gltf) | Single Japanese holly fern, root at origin. Fronds span 1.54, height 0.50. | 3,960 | — |
| [Ishigaki A](ishigaki_a.gltf) | Dry retaining wall, 6 × 4. Toe at origin, face toward −Y. | 4,604 | [912](ishigaki_a_lod1.gltf) |
| [Ishigaki B](ishigaki_b.gltf) | Second bond pattern with six fern crowns in damp joints and at grade. Same sockets as A. | 28,364 | [912](ishigaki_b_lod1.gltf) |
| [Ishigaki corner](ishigaki_corner.gltf) | Outside corner at origin. Both arms extend 4 along the positive axes. | 3,068 | [624](ishigaki_corner_lod1.gltf) |
| [Kaidan](kaidan.gltf) | Twelve risers, 2 clear between drains, 3.12 overall. Next origin at (0, 2.6, 2). | 6,540 | [1,236](kaidan_lod1.gltf) |

## Assembly and finish

- Reserve the checkpoint for a controlled entrance. The open leaves, raised straps and rings
  are static. The lantern uses an emissive paper material. It contains no light source.
- Butt straights on a 6 m pitch along +X. At a corner use (4, 0, 0) for the first run.
  For the other run place the straight at (0, 10, 0) with −90° yaw. Its far end meets (0, 4, 0).
  Bury the rear fill and the bottom course. The face recedes 1.4 m by the 4 m crown.
  The 37.6° lane climbs beside a terrace in two flights. Bed the underside in the slope.
- Choose the full asset or its separate `_lod1` file at the same pivot. Distant masonry
  retains the bond and omits small bevels and plants. The distant mound retains the
  main forks, with fewer, larger leaves. The hero tree is intended for a landmark.
- `COLOR_0` carries linear surface tint, wear and contact shading. `_WEATHER` is a
  normalized byte quartet in contact, moss, moisture, wind-weight order. Contact
  falls off over 0.41 m. The masks are authoring data. There is no wind rig or
  dynamic weather setup. Keep double-sided foliage enabled.
- Meshes are grouped by surface. UVs tile in metres. Timber follows the longest
  axis of each connected solid. Stone and ceramic share a scan with different
  tint, normal amplitude and roughness. UVs overlap by design.

## References and rights

Geometry and recipes were authored for Meiro. The historic references informed
proportions and use. The checkpoint takes its scale and return roofs from the
[Hakone Kyoto gate](https://www.hakonesekisyo.jp/db/hs_disp_fr_sp.html?hdid=data_02_04)
and uses Meiro's dark clay tile finish. The [road marker collection](https://jpsearch.go.jp/en/gallery/ndl-8odgxQlNM0IqYz)
informed the paired mounds and junction stone. The wall combines the
[Himeji fan profile](https://www.mlit.go.jp/tagengo-db/en/R1-00674.html) with
[alternating corner stones and packing](https://www.mlit.go.jp/tagengo-db/common/001556302.pdf).
Plant references cover [hackberry leaf form](https://landscapeplants.oregonstate.edu/plants/celtis-sinensis)
and [holly fern pinnae and habitat](https://nathistoc.bio.uci.edu/Plants%20of%20Upper%20Newport%20Bay%20%28Robert%20De%20Ruff%29/Dryopteridaceae/Cyrtomium%20falcatum.htm).

The only external assets are unmodified [Poly Haven CC0](https://polyhaven.com/license)
1K JPEGs. Each set includes diffuse colour, OpenGL normal and packed ambient
occlusion / roughness / metallic channels. [SHA-256 inventory](maps/SHA256SUMS).

| Map set | Artist | Use |
| --- | --- | --- |
| [Rock Surface](https://polyhaven.com/a/rock_surface) | Amal Kumar | Masonry, cut stone, tile |
| [Rough Wood](https://polyhaven.com/a/rough_wood) | Rob Tuytel | Joinery, lattice and fencing |
| [Japanese Hackberry Bark](https://polyhaven.com/a/japanese_hackberry_bark) | Charlotte Baglioni | Trunk, roots and branches |
| [Leafy Grass](https://polyhaven.com/a/leafy_grass) | Charlotte Baglioni | Mound |

## Editing

From the repository root, using Sculta 0.4.7 on PATH and Python 3, rebuild the
glTF files from the three Sculta designs and seeded masonry and plant recipes.
The builder reuses the repository's GLB reader and grain calculation. All source
scenes stay below `source/` so the normal world prop bake ignores them.

```sh
python3 -B assets/world/kaido/source/craft.py
blender -b --factory-startup --python-exit-code 1 -P assets/world/kaido/source/studio.py
```

The optional Blender step (reviewed with 5.3.1) imports the exports, saves packed
editable `.blend` files before adding the studio floor and lights, and renders the
individual PNGs in `build/kaido/`. Append `-- joyato sekisho_back` for selected views.
Save manual edits elsewhere before regenerating. Runtime placement, collision and
distance transitions remain outside this kit.
