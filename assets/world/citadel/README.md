# Citadel · Meiro island megastructure

Three-ring concentric island megastructure kit (**8 player-scale modular pieces** with **LOD0–LOD3** & watertight **Jolt `COL_` hulls**, **6 strict-manifold Sculta hero sculpts**, **4 shared 2K Trim Sheet Masters**) plus the **Full 18-Zone Island Master (`meiro_citadel_island`)** embodying the entire open world of [`notes/thoughts.md`](../../../notes/thoughts.md) within one cohesive coastal island.

**Master Scale & Zoning Spec:** [`docs/MEIRO_CITADEL_BLUEPRINT.md`](../../../docs/MEIRO_CITADEL_BLUEPRINT.md)

[Island Master & Vulkan 1.3](previews/island_master.jpg) · [8 Modular Kit Pieces](previews/modules.jpg) · [Sculta Hero Sculpts](previews/sculta_hero.jpg)

![Meiro Citadel Island hero elevation, top-down 18-zone map, eastern underground ocean & Zone 05 breach, and SAGE·Lab Vulkan 1.3 capture](previews/island_master.jpg)

## Grand Living Citadel direction

- **17 of 18 Zones Pristine & Maintained:** Luminous mineral-white *shikkui* lime plaster (`citadel_white`), deep oxblood *penma* friezes with brushed-gold medallions, dark slate *kawara* roofs, and a monumental Royal Crimson Red Palace crowned with an antique brushed-gold *irimoya* summit pavilion (`citadel_crimson`).
- **Sole Damaged Area (Zone 05 — ENE Breach):** Strictly one localized wing exhibits structural collapse (`citadel_damaged` + `breach_rubble_core` + civic shoring scaffolding) while the rest of the island megastructure stands alive and intact.
- **Seamless Cohesion with Existing Kits:** Lower cliff walls and harbor piers transition into damp coastal basalt (`citadel_cliff`, wet joint `roughness 0.18–0.30`) matching [Kaidō](../kaido/README.md), [Mori](../mori/README.md), [Iso](../iso/README.md), and [Machi](../machi/README.md).

## Full Island Master (`meiro_citadel_island`)

Macro 1:4 showcase assembly (`1,600 × 1,400 m` archipelago; `320 × 320 m` 3-ring megastructure) implementing every geographic & architectural landmark from the hand-drawn map and elevation sketch:

| Asset | LOD0 | LOD1 | LOD2 | LOD3 (Horizon HLOD) |
| --- | ---: | ---: | ---: | ---: |
| [meiro_citadel_island](meiro_citadel_island.gltf) | 32,422 | [24,232](meiro_citadel_island_lod1.gltf) | [4,652](meiro_citadel_island_lod2.gltf) | [2,120](meiro_citadel_island_lod3.gltf) |

- **North:** Rolling **Plains** peninsula + **North Causeway Bridge** connecting to the NW Mainland coast.
- **South:** Fortified **Harbor** basin (`Zone 18`), zig-zagging **Grand Staircase** flanked by **Two Colossal Sculta Guardian Sentinel Statues**, **Cliffside Waterfall** plunging into the harbor cove, sailboat, and SE **Promontory Overlook** with vertical crimson banner mast.
- **West:** Monumental battered curtain wall (`Zone 03`) anchored by the iconic **Twin-Spired Watchtower** and terraced wet cedar forests (`Mori`).
- **East:** Vaulted **Underground Ocean** sea-cavern portal cutting under `Zone 06`, **Eastern Lattice Truss Bridge** spanning the open channel to the SE rocky islet, and **Zone 05** (sole breached wing).
- **Sky & Horizon:** Jagged **Snowy Mountain Spine** rising behind the NE/N rim, **4 outlying rocky sea-stack islets**, and **clustered Zhangjiajie Floating Karst Islands** hovering overhead.

## Player-scale modular kit (8 modules)

![8 player-scale modular megastructure pieces](previews/modules.jpg)

All 8 player-scale modules snap to the `2.0 m` metric grid with deep cliff skirts (`−6 m` to `−8 m`), locked `10.24 px/cm` trim-sheet UVs (`2048 px = 2.0 m`), `COLOR_0` + `_WEATHER` RGB masks, **LOD0–LOD3**, and clean watertight Jolt `COL_` hulls:

| # | Module | Footprint (m) | Skirt `Z` | LOD0 | LOD1 | LOD2 | LOD3 | Jolt `COL_` |
| -: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 01 | [citadel_curtain_wall](citadel_curtain_wall.gltf) | 32 × 12 × 24 | −8.0 | 188 | [188](citadel_curtain_wall_lod1.gltf) | [104](citadel_curtain_wall_lod2.gltf) | [40](citadel_curtain_wall_lod3.gltf) | [2 hulls](citadel_curtain_wall_col.gltf) |
| 02 | [citadel_corner_bastion](citadel_corner_bastion.gltf) | 24 × 24 × 32 | −8.0 | 1,090 | [1,090](citadel_corner_bastion_lod1.gltf) | [162](citadel_corner_bastion_lod2.gltf) | [82](citadel_corner_bastion_lod3.gltf) | [4 hulls](citadel_corner_bastion_col.gltf) |
| 03 | [citadel_twin_spire_tower](citadel_twin_spire_tower.gltf) | 16 × 16 × 38 | −8.0 | 2,484 | [2,484](citadel_twin_spire_tower_lod1.gltf) | [150](citadel_twin_spire_tower_lod2.gltf) | [86](citadel_twin_spire_tower_lod3.gltf) | [3 hulls](citadel_twin_spire_tower_col.gltf) |
| 04 | [citadel_crown_palace](citadel_crown_palace.gltf) | 32 × 32 × 48 | −6.0 | 4,666 | [4,666](citadel_crown_palace_lod1.gltf) | [226](citadel_crown_palace_lod2.gltf) | [98](citadel_crown_palace_lod3.gltf) | [4 hulls](citadel_crown_palace_col.gltf) |
| 05 | [citadel_grand_stair](citadel_grand_stair.gltf) | 16 × 40 × 18 | −6.0 | 2,308 | [2,308](citadel_grand_stair_lod1.gltf) | [280](citadel_grand_stair_lod2.gltf) | [280](citadel_grand_stair_lod3.gltf) | [3 hulls](citadel_grand_stair_col.gltf) |
| 06 | [citadel_harbor_gate](citadel_harbor_gate.gltf) | 32 × 18 × 22 | −6.0 | 842 | [842](citadel_harbor_gate_lod1.gltf) | [238](citadel_harbor_gate_lod2.gltf) | [126](citadel_harbor_gate_lod3.gltf) | [7 hulls](citadel_harbor_gate_col.gltf) |
| 07 | [citadel_underground_portal](citadel_underground_portal.gltf) | 28 × 20 × 26 | −6.0 | 974 | [974](citadel_underground_portal_lod1.gltf) | [90](citadel_underground_portal_lod2.gltf) | [58](citadel_underground_portal_lod3.gltf) | [4 hulls](citadel_underground_portal_col.gltf) |
| 08 | [citadel_damaged_wing](citadel_damaged_wing.gltf) | 28 × 14 × 22 | −8.0 | 748 | [748](citadel_damaged_wing_lod1.gltf) | [108](citadel_damaged_wing_lod2.gltf) | [44](citadel_damaged_wing_lod3.gltf) | [3 hulls](citadel_damaged_wing_col.gltf) |

## Sculta strict-manifold hero sculpts

![6 Sculta hero architectural sculpts](previews/sculta_hero.jpg)

Verified strict-manifold (`WT=ok NM=0 B=0`) with `sculta 0.4.7`: [guardian_sentinel](guardian_sentinel.gltf) (642 tris), [twin_spire_crown](twin_spire_crown.gltf) (2,376 tris), [citadel_finial](citadel_finial.gltf) (872 tris), [sea_cavern_arch](sea_cavern_arch.gltf) (668 tris), [prayer_banner_mast](prayer_banner_mast.gltf) (268 tris), and [breach_rubble_core](breach_rubble_core.gltf) (556 tris).

## Cinematic scene

[`source/cinema/`](source/cinema/README.md) builds a separate film-scale version of the island, at true scale, for a shot
that circles it. It does not change or replace the game-ready pieces above.

## Verification & rebuild

- **Live `SAGE·Lab` Vulkan 1.3 Validation (Apple M4 Pro, MoltenVK 1.3.357):** `check_import_bundles.py` passed (`41` nodes, `29` meshes, `11` materials, `12` 2K textures, **0 validation errors, 0 validation warnings**, `6.57 s`).
- **Map Checksums:** Verified 12/12 in [`maps/SHA256SUMS`](maps/SHA256SUMS).

```sh
# 1. Evaluate strict-manifold Sculta hero sculpts
mkdir -p build/citadel/sculta
for f in assets/world/citadel/source/sculta/*.sculta; do
  sculta eval --scene --strict --out "build/citadel/sculta/$(basename "$f" .sculta).glb" "$f"
done

# 2. Bake 4 shared 2K Citadel Trim Sheet Masters
/Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup --python-exit-code 1 \
  -P assets/world/citadel/source/trims.py

# 3. Build 8 player-scale modules (LOD0-LOD3 + COL_) & Full 18-Zone Island Master
python3 -B assets/world/citadel/source/modules.py
python3 -B assets/world/citadel/source/island_master.py

# 4. Render Blender studies, vistas & packed .blend files
/Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup --python-exit-code 1 \
  -P assets/world/citadel/source/studio.py

# 5. Verify Vulkan 1.3 in SAGE·Lab & compose editorial plates
python3 -B assets/world/citadel/source/sagelab_bundle.py
VK_DRIVER_FILES=.cache/vulkan/MoltenVK/MoltenVK/dynamic/dylib/macOS/MoltenVK_icd.json \
  SAGE2_IMPORT_STRESS=0 python3 tools/check_import_bundles.py \
  --program build/m03/editor/sagelab/sagelab.app/Contents/MacOS/sagelab \
  --bundle-root build/citadel/sagelab_bundle --output build/citadel/sagelab_verify
uv run --offline --with pillow==13.0.0 python assets/world/citadel/source/plates.py
```
