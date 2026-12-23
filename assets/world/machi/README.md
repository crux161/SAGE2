# Machi · Meiro vertical city

Initial **12-archetype Vertical Slice** (with paired **LOD0–LOD3**, watertight **Jolt `COL_` collision hulls**, **8 strict-manifold Sculta hero wear pieces**, and **4 shared 2K Trim Sheet Masters**) for Meiro's terraced coastal/hillside city in `SAGE2` / `SAGE·Lab`.

[Landmark, Civic & Commercial](previews/civic_commercial.jpg) · [Residential Flat-Lot & Slope](previews/residential.jpg) · [Sculta Hero Kit](previews/sculta_trims.jpg) · [Acceptance Sign-Off](previews/acceptance.jpg)

![Look-dev dread test, 35 deg slope test, row snap test, LOD0-LOD3 progression, and SAGE·Lab Vulkan 1.3 capture](previews/acceptance.jpg)

## Visual direction & cohesion

Grounded in authentic East Asian coastal and hillside urbanism (Hongyadong, Jiufen, Himeji *ishigaki* foundations) and visually unified with [Kaidō](../kaido/README.md), [Mori](../mori/README.md), and [Iso](../iso/README.md) per [notes/thoughts.md](../../../notes/thoughts.md):

- **Zero Torii road markers** — civic wayfinding uses eroded *Dōhyō* steles and weathered stone *Jōyatō* lanterns.
- **No cozy cabin wood or amber hearth glow** — timber is blackened *yakisugi* char or waterlogged salt-bleached driftwood grey; practical lights emit cold jade/phosphor, sickly sodium vapor, or dim tallow behind soot-streaked iron grates/mica.
- **Subterranean pressure & coastal damp** — *ishigaki* retaining walls feature battered *sangi-zumi* corners, subtle 2–3° outward earth-pressure bulging, weeping wet stone joints (`roughness 0.15–0.30`), chalky mineral efflorescence, rusted iron weeping streaks, concave worn stair treads, and dark oil-sheen drainage channels.

## Vertical slice roster (12 archetypes)

All footprints snap to **2.0 m** increments with **3.2 m** standard story height, Z-up source / Y-up glTF export (`(X, Z, −Y)`), and bottom-front-left `(0, 0, 0)` pivots at `Z = 0`. Every archetype is structured into **Base / Middle / Roof** modular glTF tier nodes and shares **1 Trim Sheet Master** + at most **1 practical emitter material**.

### Landmark, civic infrastructure & commercial

![Landmark, civic infrastructure and commercial archetypes](previews/civic_commercial.jpg)

| # | Archetype | Category | Footprint (m) | Skirt `Z` (m) | Material Variant | LOD0 | LOD1 | LOD2 | LOD3 | Jolt `COL_` |
| -: | --- | --- | --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 01 | [civic_archive_keep](civic_archive_keep.gltf) | Hero Landmark | 12 × 12 × 22.4 | −6.0 | `trim_plaster` | 17,814 | [3,906](civic_archive_keep_lod1.gltf) | [476](civic_archive_keep_lod2.gltf) | [140](civic_archive_keep_lod3.gltf) | [7 hulls](civic_archive_keep_col.gltf) |
| 02 | [water_tower_cistern](water_tower_cistern.gltf) | Civic & Utility | 8 × 8 × 12.8 | −5.0 | `trim_charred` | 6,484 | [1,316](water_tower_cistern_lod1.gltf) | [300](water_tower_cistern_lod2.gltf) | [152](water_tower_cistern_lod3.gltf) | [3 hulls](water_tower_cistern_col.gltf) |
| 03 | [covered_market_hall](covered_market_hall.gltf) | Civic & Utility | 12 × 8 × 6.4 | −2.0 | `trim_bleached` | 4,120 | [712](covered_market_hall_lod1.gltf) | [420](covered_market_hall_lod2.gltf) | [334](covered_market_hall_lod3.gltf) | [4 hulls](covered_market_hall_col.gltf) |
| 04 | [cliffside_hoist_depot](cliffside_hoist_depot.gltf) | Civic & Utility | 10 × 8 × 12.8 | −6.0 | `trim_repaired` | 9,570 | [3,046](cliffside_hoist_depot_lod1.gltf) | [314](cliffside_hoist_depot_lod2.gltf) | [142](cliffside_hoist_depot_lod3.gltf) | [5 hulls](cliffside_hoist_depot_col.gltf) |
| 05 | [machiya_shopfront](machiya_shopfront.gltf) | Commercial | 4 × 8 × 6.4 | −1.2 | `trim_charred` | 1,364 | [790](machiya_shopfront_lod1.gltf) | [98](machiya_shopfront_lod2.gltf) | [82](machiya_shopfront_lod3.gltf) | [4 hulls](machiya_shopfront_col.gltf) |
| 06 | [warehouse_granary](warehouse_granary.gltf) | Industrial | 8 × 6 × 9.6 | −4.0 | `trim_plaster` | 3,858 | [986](warehouse_granary_lod1.gltf) | [134](warehouse_granary_lod2.gltf) | [118](warehouse_granary_lod3.gltf) | [4 hulls](warehouse_granary_col.gltf) |

### Residential — flat-lot & slope-adapted

![Flat-lot and slope-adapted residential archetypes](previews/residential.jpg)

| # | Archetype | Category | Footprint (m) | Skirt `Z` (m) | Material Variant | LOD0 | LOD1 | LOD2 | LOD3 | Jolt `COL_` |
| -: | --- | --- | --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 07 | [narrow_row_house](narrow_row_house.gltf) | Flat-Lot Residential | 4 × 6 × 6.4 | −1.2 | `trim_bleached` | 1,436 | [844](narrow_row_house_lod1.gltf) | [98](narrow_row_house_lod2.gltf) | [82](narrow_row_house_lod3.gltf) | [4 hulls](narrow_row_house_col.gltf) |
| 08 | [dense_tenement_block](dense_tenement_block.gltf) | Flat-Lot Residential | 8 × 6 × 12.8 | −1.6 | `trim_repaired` | 8,652 | [2,596](dense_tenement_block_lod1.gltf) | [410](dense_tenement_block_lod2.gltf) | [130](dense_tenement_block_lod3.gltf) | [7 hulls](dense_tenement_block_col.gltf) |
| 09 | [courtyard_house](courtyard_house.gltf) | Flat-Lot Residential | 10 × 10 × 6.4 | −1.6 | `trim_plaster` | 8,856 | [2,100](courtyard_house_lod1.gltf) | [354](courtyard_house_lod2.gltf) | [338](courtyard_house_lod3.gltf) | [9 hulls](courtyard_house_col.gltf) |
| 10 | [vertical_slope_house](vertical_slope_house.gltf) | Slope-Adapted (15–35°) | 6 × 6 × 9.6 | −6.0 | `trim_charred` | 7,952 | [3,328](vertical_slope_house_lod1.gltf) | [200](vertical_slope_house_lod2.gltf) | [64](vertical_slope_house_lod3.gltf) | [4 hulls](vertical_slope_house_col.gltf) |
| 11 | [stepped_duplex](stepped_duplex.gltf) | Slope-Adapted (15–35°) | 8 × 8 × 9.6 | −6.0 | `trim_bleached` | 11,802 | [2,298](stepped_duplex_lod1.gltf) | [278](stepped_duplex_lod2.gltf) | [182](stepped_duplex_lod3.gltf) | [10 hulls](stepped_duplex_col.gltf) |
| 12 | [cliff_stilt_house](cliff_stilt_house.gltf) | Slope-Adapted (15–35°) | 6 × 6 × 9.6 | −6.0 | `trim_charred` | 6,992 | [2,128](cliff_stilt_house_lod1.gltf) | [488](cliff_stilt_house_lod2.gltf) | [352](cliff_stilt_house_lod3.gltf) | [5 hulls](cliff_stilt_house_col.gltf) |

## Sculta hero wear pieces

![Sculta hero sculpted city pieces](previews/sculta_trims.jpg)

Authored in `source/sculta/*.sculta` and verified strict-manifold (`WT=ok NM=0 B=0`) with `sculta 0.4.7`:

| Hero Module | Triangles | Role |
| --- | ---: | --- |
| [ishigaki_bulge](ishigaki_bulge.gltf) | 1,308 | 4 × 4 m battered retaining panel with 2.5° outward earth-pressure bulge, iron weep spouts & mineral crust |
| [onigawara](onigawara.gltf) | 800 | Carved ridge-end tile cap with chipped wave crest & mon boss |
| [joyato_dread](joyato_dread.gltf) | 4,340 | Eroded coastal stone lantern with iron cage & cold jade/phosphor screen |
| [dohyo_eroded](dohyo_eroded.gltf) | 540 | Tilted (1.8°) chipped stone wayfinding stele with iron waist clamp & blank inscription faces |
| [kaidan_worn](kaidan_worn.gltf) | 2,676 | 2.0 m clear stone stair flight (1.6 m rise) with carved concave foot-wear troughs & iron drain grates |
| [bracket_beam](bracket_beam.gltf) | 360 | Warped structural cantilever beam + knee brace + bolted rusted iron straps |
| [vent_grate](vent_grate.gltf) | 568 | Dressed stone undercroft cellar grate with iron bars & recessed phosphor glow |
| [hoist_crane](hoist_crane.gltf) | 492 | Heavy timber cliffside jib crane with pulley sheave, winch drum & hook block |

## Technical specification compliance

- **Texel Density & Shared Trim Sheets (`maps/`):** Four 2048 × 2048 PBR Trim Sheet Masters (`trim_charred`, `trim_bleached`, `trim_plaster`, `trim_repaired` — Diffuse, OpenGL Normal, ARM; [SHA-256 checksums](maps/SHA256SUMS)) mapped at **10.24 px/cm** (`2048 px = 2.0 m` tile). Grounded in unmodified repository CC0 Poly Haven scans (`rock_surface`, `rough_wood`, `rock_face_04`, `seaside_rock`) with baked heightfield normals, wet seepage (`roughness 0.15–0.30`), chalky efflorescence, and M7-safe linear albedos (`0.032–0.78`).
- **Vertex Color Channels:** `COLOR_0` carries linear contact/eave AO & tint for standard glTF viewers; `_WEATHER` (renamed `WeatherMask_RGB` and wired into Principled BSDF in packed `.blend` files) encodes **R = Wetness / Seepage**, **G = Moss / Lichen** (upward ledges & north bases only), **B = Efflorescence / Decay**, and **A = Ground Contact** (0–50 cm clean skirt transition for `SAGE2`'s terrain-contact blending shader).
- **Deep Skirt Rule:** All hillside/slope archetypes (`vertical_slope_house`, `stepped_duplex`, `cliff_stilt_house`, `civic_archive_keep`, `cliffside_hoist_depot`) carry **5.0–6.0 m** battered *ishigaki* stone skirts (or Hongyadong cross-braced cliff stilts) below `Z = 0`, verified on an exact **35° incline** (`6 m × tan(35°) = 4.20 m < 6.0 m`) with zero floating corners.
- **Jolt Physics Collision (`*_col.gltf`):** Clean, watertight convex/box collision hulls using the `COL_` Saltimbocca naming convention — zero raw sculpted collision geometry.

## Acceptance sign-off evidence

1. **Look-Dev Dread Test:** Verified under 20° overcast/twilight lighting with volumetric fog and cold jade/sodium/tallow practicals (`previews/acceptance.jpg` panel 01).
2. **35° Slope Deep-Skirt Test:** Verified zero floating corners across all slope-adapted archetypes on an exact 35° ramp (`previews/acceptance.jpg` panel 03).
3. **Seamless Row-House & Retaining-Wall Snap Test:** Verified zero-gap 4 m / 8 m flush snapping across `narrow_row_house`, `machiya_shopfront`, `dense_tenement_block`, and `ishigaki_bulge` (`previews/acceptance.jpg` panel 04).
4. **LOD0–LOD3 & Vulkan 1.3 Validation in `SAGE·Lab`:** Verified monotonic LOD0–LOD3 + Jolt `COL_` hulls (`previews/acceptance.jpg` panel 05) and live `SAGE·Lab` C11/MoltenVK import & render (`previews/acceptance.jpg` panel 02) across all 12 archetypes (**145 nodes, 80 meshes, 7 materials, 12 2K textures, 0 Vulkan validation errors, 0 Vulkan validation warnings** on Apple M4 Pro, Vulkan 1.3.357).

## Rebuild commands

From the repository root (tested with `sculta 0.4.7`, `Blender 5.3.1`, Python 3.15, and `SAGE·Lab` M8):

```sh
# 1. Evaluate all 8 strict-manifold Sculta hero modules
mkdir -p build/machi/sculta
for f in assets/world/machi/source/sculta/*.sculta; do
  sculta eval --scene --strict --out "build/machi/sculta/$(basename "$f" .sculta).glb" "$f"
done

# 2. Bake 4 shared 2K Trim Sheet Masters (10.24 px/cm)
/Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup --python-exit-code 1 \
  -P assets/world/machi/source/trims.py

# 3. Generate all 12 archetypes (LOD0-LOD3 + COL_ Jolt hulls) & 8 standalone hero props
python3 -B assets/world/machi/source/archetypes.py

# 4. Package editable .blend files & render portraits + acceptance tests
/Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup --python-exit-code 1 \
  -P assets/world/machi/source/studio.py

# 5. Export SAGE·Lab Look-Dev bundle & verify Vulkan 1.3 validation (0 errors / 0 warnings)
python3 -B assets/world/machi/source/sagelab_bundle.py
VK_DRIVER_FILES=.cache/vulkan/MoltenVK/MoltenVK/dynamic/dylib/macOS/MoltenVK_icd.json \
  SAGE2_IMPORT_STRESS=0 python3 tools/check_import_bundles.py \
  --program build/m03/editor/sagelab/sagelab.app/Contents/MacOS/sagelab \
  --bundle-root build/machi/sagelab_bundle --output build/machi/sagelab_verify

# 6. Compose editorial preview plates
uv run --offline --with pillow==13.0.0 python assets/world/machi/source/plates.py
```
