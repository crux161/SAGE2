# Mori · Meiro wet forest

Twenty independent models, each with a matching lower-detail mesh. Open a `.gltf`
beside its `.bin` with `maps/` intact. The full and `_lod1` files share a pivot.
The studio plates frame each object separately. Heights exclude the buried portion.

[Canopy](previews/canopy.jpg) · [Understory](previews/understory.jpg) · [Deadwood and stone](previews/deadwood.jpg)

## Canopy and secondary trees

![Seven live tree forms and a standing snag](previews/canopy.jpg)

The cedar sequence moves from low living branches to a clear lower bole and then a
heavy fluted base with a second leader. Zelkova forks into a vase. Trident maple
branches closer to the ground and leans into openings. Ages describe growth forms,
without assigning years. The snag has a torn top and shelf fungi on the surviving bark.

| Model | Height (m) | Max horizontal span (m) | Triangles | LOD1 |
| --- | ---: | ---: | ---: | ---: |
| [sugi_young](sugi_young.gltf) | 2.51 | 1.94 | 10,139 | [3,020](sugi_young_lod1.gltf) |
| [sugi_canopy](sugi_canopy.gltf) | 17.37 | 8.70 | 67,728 | [12,045](sugi_canopy_lod1.gltf) |
| [sugi_veteran](sugi_veteran.gltf) | 24.63 | 14.51 | 68,334 | [12,862](sugi_veteran_lod1.gltf) |
| [snag](snag.gltf) | 4.90 | 5.18 | 11,079 | [2,445](snag_lod1.gltf) |
| [keyaki_sapling](keyaki_sapling.gltf) | 5.13 | 4.26 | 14,252 | [2,898](keyaki_sapling_lod1.gltf) |
| [keyaki_vase](keyaki_vase.gltf) | 13.37 | 12.69 | 48,266 | [6,183](keyaki_vase_lod1.gltf) |
| [kaede_coppice](kaede_coppice.gltf) | 2.98 | 2.94 | 14,252 | [2,898](kaede_coppice_lod1.gltf) |
| [kaede_lean](kaede_lean.gltf) | 6.34 | 6.72 | 48,266 | [6,183](kaede_lean_lod1.gltf) |

## Understory and litter

![Evergreen shrub, sword fern, sedge, flowering sorrel, fungi and litter](previews/understory.jpg)

The shrub carries terminal rosettes. Sword fern mixes green upright fronds with
collapsed brown ones. Sorrel has notched leaflets and pale flowers. The sedge,
amber fungi and fallen leaves are generic forest forms. The litter pivot sits at
the centre of the patch.

| Model | Height (m) | Max horizontal span (m) | Triangles | LOD1 |
| --- | ---: | ---: | ---: | ---: |
| [rhododendron](rhododendron.gltf) | 0.79 | 1.62 | 24,855 | [4,110](rhododendron_lod1.gltf) |
| [sword_fern](sword_fern.gltf) | 0.67 | 1.62 | 20,938 | [2,698](sword_fern_lod1.gltf) |
| [sedge](sedge.gltf) | 0.46 | 1.25 | 5,624 | [495](sedge_lod1.gltf) |
| [sorrel](sorrel.gltf) | 0.19 | 0.67 | 4,248 | [1,068](sorrel_lod1.gltf) |
| [litter](litter.gltf) | 0.05 | 1.73 | 4,056 | [537](litter_lod1.gltf) |
| [amber_caps](amber_caps.gltf) | 0.16 | 0.28 | 10,036 | [2,548](amber_caps_lod1.gltf) |

## Deadwood and moss

![Two fallen logs, a hollow cedar stump and three rock forms](previews/deadwood.jpg)

The longer log carries three cedar seedlings. Both logs run along source X with
their origins beneath the middle of the bole. The windthrow has a surviving fork.
The hollow stump has an open rim, dark interior and exposed roots. Rock surfaces
continue below grade. Recess the lower skirt into the soil.

| Model | Height (m) | Max horizontal span (m) | Triangles | LOD1 |
| --- | ---: | ---: | ---: | ---: |
| [nurse_log](nurse_log.gltf) | 2.02 | 6.09 | 14,834 | [1,981](nurse_log_lod1.gltf) |
| [split_log](split_log.gltf) | 0.90 | 3.66 | 14,181 | [1,977](split_log_lod1.gltf) |
| [hollow_stump](hollow_stump.gltf) | 2.58 | 5.54 | 18,035 | [3,809](hollow_stump_lod1.gltf) |
| [erratic](erratic.gltf) | 2.02 | 3.64 | 8,130 | [418](erratic_lod1.gltf) |
| [shelf](shelf.gltf) | 0.82 | 4.39 | 14,834 | [836](shelf_lod1.gltf) |
| [scree](scree.gltf) | 0.48 | 1.82 | 26,088 | [2,508](scree_lod1.gltf) |

## Authoring

- The source and Blender files use metres and Z up. glTF uses metres and Y up.
  All pivots sit at nominal grade. Root systems, stones and litter need local
  terrain fitting when placed.
- Preserve `COLOR_0` for linear tint. The four normalized bytes of `_WEATHER`
  encode contact, moss, moisture and wind weight, in that order. Contact falls
  off over 41 cm. These are static authoring masks.
- Twig geometry uses bent, two-sided cutouts from the original eight-tile
  [shoot atlas](maps/shoots.png). Preserve the alpha mask and 0.39 cutoff.
  The distant canopies use fewer, larger shoots. Moss includes raised surfaces,
  cushions and fine tips. Small plants use individual blades and leaflets.
- These are standalone art assets. Distance selection, wind deformation,
  collision, placement and game performance have not been evaluated here.

### Rebuild from the repository root

The committed atlas suffices for a geometry rebuild. To redraw its leaves and
needles, run the optional first command. The mesh builder uses Python 3.10+,
the Kaidō glTF writer and the repository's vector helpers. It accepts a list of
base names such as `sugi_veteran nurse_log` to rebuild selected pairs.

```sh
uv run --with pillow==13.0.0 python assets/world/mori/source/sprays.py
python3 -B assets/world/mori/source/grow.py
blender -b --factory-startup --python-exit-code 1 -P assets/world/mori/source/studio.py
```

Blender 5.3.1 was used for review. The last command saves packed, editable
`.blend` files in `build/mori/` before adding the studio floor, camera and lights
for the PNGs. Append `-- sugi_young sugi_young_lod1` to select individual views.
Save hand edits elsewhere before rebuilding.

## References and provenance

The regeneration on deadwood draws from [Yakushima](https://www.env.go.jp/nature/isan/worldheritage/english/yakushima/tree.html)
and the layered understory from the [Hoh rain forest](https://home.nps.gov/olym/planyourvisit/hoh-rain-forest-area-brochure.htm).
The collection combines two regional references for Meiro. Plant forms were
studied against [Japanese cedar](https://landscapeplants.oregonstate.edu/plants/cryptomeria-japonica),
[Japanese zelkova](https://landscapeplants.oregonstate.edu/plants/zelkova-serrata),
[trident maple](https://plantdatabase.uconn.edu/detail.php?pid=28),
[Yakushima rhododendron](https://landscapeplants.oregonstate.edu/plants/rhododendron-yakushimanum),
[western sword fern](https://landscapeplants.oregonstate.edu/plants/polystichum-munitum)
and [redwood sorrel](https://landscapeplants.oregonstate.edu/plants/oxalis-oregana).

All meshes and the shoot atlas were authored for Meiro. The only external art
is the following set of unmodified CC0 JPEG maps. [Checksums](maps/SHA256SUMS)
are relative to this directory.

| Source | Credit | Maps |
| --- | --- | --- |
| [Japanese Cedar Bark](https://polyhaven.com/a/japanese_cedar_bark) | Charlotte Baglioni | Diffuse, OpenGL normal, ARM |
| [Japanese Zelkova Bark](https://polyhaven.com/a/japanese_zelkova_bark) | Charlotte Baglioni | Diffuse, OpenGL normal, ARM |
| [Trident Maple Bark](https://polyhaven.com/a/trident_maple_bark) | Charlotte Baglioni | Diffuse, OpenGL normal, ARM |
| [Mossy Rock](https://polyhaven.com/a/mossy_rock) | Rob Tuytel | Diffuse, OpenGL normal, ARM |
| [Moss 002](https://ambientcg.com/view?id=Moss002) | ambientCG | Color, OpenGL normal, grayscale roughness |

[Poly Haven license](https://polyhaven.com/license) · [ambientCG license](https://docs.ambientcg.com/license/).
ARM packs ambient occlusion, roughness and metallic into RGB. Shrub stems share
the maple scan. The upper bark of the logs shares the cedar scan.
