# Meiro Citadel Island — World Scale & 18-Zone Master Blueprint

**Status:** Ratified Master Blueprint (2026-12-23)
**Companion Assets:** [`assets/world/citadel/`](../assets/world/citadel/README.md) · [`assets/world/machi/`](../assets/world/machi/README.md) · [`assets/world/kaido/`](../assets/world/kaido/README.md) · [`assets/world/mori/`](../assets/world/mori/README.md) · [`assets/world/iso/`](../assets/world/iso/README.md)
**Direction:** [`notes/thoughts.md`](../notes/thoughts.md) · [`docs/ROADMAP.md`](ROADMAP.md) · [`docs/OPEN_WORLD_LOOK.md`](OPEN_WORLD_LOOK.md)

---

## 1. World Scale & Macro Geography

Meiro's entire sprawling open world fits cohesively within one colossal, vertical coastal island dominated by a living three-ring concentric architectural megastructure, surrounded by rocky headlands, outlying sea-stack islets, a mainland strait to the northwest, and floating karst islands suspended in the upper atmosphere.

To keep human traversal dramatic while fitting cleanly inside SAGE2's **M8 64-bit World Partition** (`14,336 × 8,192 m` world canvas, `64 KiB` Cluster-DAG streaming pages):

| Geographic Element | Playable World Scale (M8 Target) | Master Showcase Kit Scale (1:4 Compression) | Elevation Range (`Z`) |
| --- | --- | --- | --- |
| **Total Island + Straits Archipelago** | `6,400 × 5,600 m` (~35.8 km²) | `1,600 × 1,400 m` | `−120 m` (seafloor) to `+1,450 m` |
| **Main Island Mass** | `3,800 × 3,400 m` | `950 × 850 m` | `0 m` (tide) to `+620 m` (snow spine) |
| **Citadel Megastructure Footprint** | `1,280 × 1,280 m` (3 concentric rings) | `320 × 320 m` | `+12 m` (harbor toe) to `+268 m` (crown summit) |
| **Northern Plains & Mainland Bridge** | `1,100 m` wide peninsula + `420 m` strait span | `275 m` peninsula + `105 m` bridge | `+4 m` to `+45 m` |
| **Southern Harbor Basin** | `320 × 220 m` fortified quay + grand stair | `80 × 55 m` quay + grand stair | `0 m` to `+36 m` |
| **Underground Ocean Cavern (East)** | `600 m` subterranean tidal sea beneath East/Central rings | `150 m` vaulted sea portal + cavern | `−32 m` to `+28 m` |
| **Eastern Lattice Truss Bridge & SE Islet** | `480 m` steel/timber truss span to `720 m` rocky islet | `120 m` truss span to `180 m` islet | `+14 m` deck; `+85 m` islet crown |
| **Snowy Mountain Spine (N / NE Backdrop)** | `1,800 m` alpine ridge rising behind upper citadel | `450 m` sharp alpine peaks | `+280 m` to `+720 m` |
| **Floating Islands Canopy** | 5–7 karst islands orbiting above the citadel & straits | 4 karst sky-islands | `+380 m` to `+950 m` |

> **Scale Discipline:** All **modular player-scale kit pieces** in `assets/world/citadel/` are authored at **1:1 metric player scale** (matching `Kaidō`, `Mori`, `Iso`, and `Machi` — `3.2 m` story height, `2.0 m` footprint grid, locked `10.24 px/cm` trim-sheet texel density). The **Full Island Master (`meiro_citadel_island`)** uses exact `1:4` macro compression so the entire archipelago, all 18 megastructure zones, Harbor, Plains, Underground Ocean portal, Truss Bridge, Waterfall, Snowy Peaks, and Floating Islands can be inspected and validated in a single viewport and cooked as a World Partition HLOD master.

---

## 2. Visual Direction — "Grand Living Citadel"

Grounded in `notes/thoughts.md` §2 (*"Relying on material quality rather than ruined or destroyed buildings/infrastructure. Hints of asian architectural influence, more geometric layouts, stronger vertical silhouettes"*):

- **Mostly Pristine, Living Architecture:** 17 of the 18 megastructure zones are actively inhabited, maintained, and structurally sound. **Exactly ONE zone (Zone 05 — East-Northeast Breach Wing)** exhibits structural ruin and battle/subsidence damage (collapsed upper parapet, fractured white plaster exposing raw megalithic core masonry, splintered roof trusses, and talus scree cascading toward the eastern sea-cliff).
- **Palette Cohesion Across All Meiro Kits:**
  - **Outer & Middle Ramparts (`citadel_white`):** Crisp, luminous mineral-white *shikkui* lime plaster (`linear albedo 0.62–0.76`) topped by deep **oxblood / Tibetan crimson *penma* frieze bands** (`linear albedo 0.24, 0.045, 0.042`), rhythmically pierced by dense horizontal arrays of narrow vertical dark-shuttered slit windows.
  - **Upper Inner Palace (`citadel_crimson`):** Monumental deep **crimson/oxblood plastered upper palace** crowned with dark-bronze & muted brushed-gold *irimoya* curved East Asian eaves and finials.
  - **Coastal Grounding & Lower Town Integration (`citadel_cliff` + `machi` / `kaido`):** The bottom `4–12 m` where the megastructure meets sea-cliffs, tide spray, and dense forest terraces transitions seamlessly into dark damp coastal basalt/granite *ishigaki* masonry (`roughness 0.18–0.32` in wet crevices), letting `Machi`'s dense timber/plaster tenements, `Kaidō`'s *ishigaki* / *kaidan* / *Jōyatō* road kits, `Mori`'s multi-stratum wet forest, and `Iso`'s sea stacks lock directly into the island's lower terraces with zero stylistic seam.
  - **Single Damaged Sector (`citadel_damaged`):** Restricted strictly to **Zone 05** — soot-streaked broken plaster, exposed fractured basalt blocks, rusted iron tie rods, and mossy collapse scree.

---

## 3. The 18-Zone Concentric Master Map

Derived directly from the hand-drawn top-down island map (North at top, South Harbor at bottom, East Underground Ocean & Truss Bridge at right, NW Mainland Causeway at top-left):

```
                       [NW MAINLAND]
                             ║  (North Causeway Bridge)
                       [NORTHERN PLAINS / BATTLEFIELD]
                                   │
          ┌─────────┬──────────────┴──────────────┬─────────┐
          │ Z04 NW  │      Z07 North Curtain      │ Z01 NE  │
          │ Bastion │     (Alpine Terraces)       │ Bastion │
          ├─────────┼──────┬──────────────┬───────┼─────────┤
          │         │ Z13  │ Z14 N.Court  │ Z05*  │         │
          │  Z03    │ West │   (Mori)     │ BREACH│  Z06    │
          │  West   │ Inner├──────┬───────┼───────┤  East   │  ◄── [UNDERGROUND OCEAN]
          │ Curtain │ Wing │ Z16  │ Z17   │ Z15   │ Curtain │       (Sea Cavern Portal)
          │ (Twin-  ├──────┤Inner │CROWN  │ East  │         │
          │  Spire) │ Z12  │ Ring │PALACE │ Cloist│         │       ╲╲╲ Lattice Truss Bridge
          │         │ SW   ├──────┴───────┴───────┤         │        ╲╲╲   ┌───────────┐
          ├─────────┼──────┤  Z11 South Inner     ├─────────┤         ╲╲╲──│ SE Islet  │
          │ Z02 SW  │  Z08 │   Cloister & Stairs  │ Z09 SE  │              └───────────┘
          │ Bastion │South │      Z10 Gate        │ Bastion │
          └─────────┴──────┴──────────┬───────────┴─────────┘
                                      │ (Grand Stair + Guardian Statues + Waterfall)
                                  [Z18 HARBOR]
```

| Zone | Name | Ring / Location | Condition | Biome & Kit Integration |
| --- | --- | --- | --- | --- |
| **Z01** | Northeast Corner Bastion | Outer Ring (NE) | Maintained (reinforced near Z05) | Alpine snow-dusted eaves; backs onto snowy mountain ridge |
| **Z02** | Southwest Corner Bastion | Outer Ring (SW) | Pristine | Coastal overlook above rocky SW sea-stack islet; cliff waterfall plunge |
| **Z03** | West Curtain & **Twin-Spire Watchtower** | Outer Ring (W) | Pristine | Iconic upturned pavilion crowned with twin soaring vertical horn spires; dense forest flanks (`Mori`) |
| **Z04** | Northwest Corner Bastion | Outer Ring (NW) | Pristine | Overlooks Northern Plains & NW mainland strait bridge |
| **Z05*** | **East-Northeast Breached Wing** | Middle/Outer Seam (ENE) | **DAMAGED / RUINED (Sole Ruin Area)** | Collapsed roof vault, fractured plaster & exposed stone core, rubble scree spill toward eastern cliffs; sealed off by civic scaffolding |
| **Z06** | East Curtain & Sea-Vault Wall | Outer Ring (E) | Pristine (wet salt-weathered base) | Bridges directly over the vaulted **Underground Ocean** sea-cavern portal & anchors the **Eastern Lattice Truss Bridge** |
| **Z07** | North Curtain & Alpine Terraces | Outer Ring (N) | Pristine | Connects citadel down to the rolling **Northern Plains** (Sekigahara-inspired open road & battlefield approaches) |
| **Z08** | South Rampart & Waterfall Terrace | Outer Ring (S-SW) | Pristine | Steep battered terraces descending beside the cliffside waterfall; nests `Machi` cliff-stilt & vertical slope houses |
| **Z09** | Southeast Corner Bastion | Outer Ring (SE) | Pristine | Anchors the harbor breakwater & guards the eastern channel bridgehead |
| **Z10** | South Main Gatehouse & Forecourt | Outer/Middle South Axis | Pristine | Monumental entry threshold atop the **Grand Staircase** flanked by **Two Colossal Guardian Sentinel Statues** |
| **Z11** | South Inner Cloister & Market Steps | Middle Ring (S) | Pristine | Stepped civic plazas integrating `Machi` Covered Market Hall, `Machiya` shopfronts, and `Kaidō` *kaidan* lanes |
| **Z12** | Southwest Archive & Scriptorium Court | Middle Ring (SW) | Pristine | Terraced administrative halls & `Machi` Civic Archive / Granary annexes |
| **Z13** | West Inner Monastery & Cedar Grove | Middle Ring (W) | Pristine | Sheltered terraced wet-forest sanctuary populated with `Mori` *sugi* veterans, ferns & moss stone |
| **Z14** | North Inner Sanctuary & Snow Garden | Middle Ring (N) | Pristine | High-elevation wind-swept courtyard beneath the snowy mountain spine |
| **Z15** | East Cloister & Aqueduct Cisterns | Middle Ring (E) | Pristine (repaired bulkheads facing Z05) | Houses hydraulic cisterns (`Machi` Water Tower) feeding cliffside waterfalls & subterranean drainage to the Underground Ocean |
| **Z16** | Inner Citadel Ring & Processional Gallery | Inner Ring (Surrounding Z17) | Pristine | Elevated battered crimson-and-white perimeter galleries linking all four cardinal axes |
| **Z17** | **Central Crown Palace (Red Keep)** | Heart / Summit Axis | Pristine | Towering stepped oxblood-crimson inner palace crowned by a golden/bronze *irimoya* summit pavilion — the island's 10 km navigation beacon |
| **Z18** | **Southern Fortified Harbor & Breakwater** | South Foot (Sea Level) | Pristine | Stone quays, dry-dock piers, sea-wall arches, foreground promontory overlook with vertical banner mast, and harbor approach for vessels |

---

## 4. Biome Cohesion (`notes/thoughts.md` Checklist)

Every open-world ecosystem in [`notes/thoughts.md`](../notes/thoughts.md) lives on or immediately around this single island:

1. **Rocky Coastlines (`Iso`):** Jagged layered sea-stacks, 4+ satellite islets, tidepools, harbor reefs, and wet basalt cliff bases ringing the entire island perimeter.
2. **Dense Forests (`Mori`):** Multi-stratum wet cedar/zelkova/maple groves carpeting the western & southern cliff slopes, cascading around the waterfall ravine, and filling Zone 13's sheltered monastery terraces.
3. **Snowy Mountain Ranges:** Sharp alpine peaks rising immediately behind the north/northeast rim of the citadel (Zones 01, 07, 14), feeding glacial meltwater into Zone 15's aqueducts and the southern cliffside waterfall.
4. **Massive Vertical City (`Citadel` + `Machi`):** The 18-zone concentric megastructure itself, with `Machi`'s dense terraced housing, markets, stilt houses, and stepped alleys filling the Harbor quarter, lower rampart skirts, and inner cloisters.
5. **Battlefields & Open Roads (`Kaidō`):** The sweeping **Northern Plains** peninsula (`Plains` on map) stretching between the North Curtain (Z07) and the NW mainland bridge — framed sightlines, *Ichirizuka* mounds, *Dōhyō* steles, and *Sekisho* bridgehead checkpoint.
6. **Underground Ocean:** Vaulted tidal sea-cavern entering under Zone 06 on the eastern flank, expanding beneath the citadel's deep masonry foundations (future M9 3-tier volumetric water showcase).
7. **Floating Islands Above:** Karst sandstone sky-islands suspended high above the alpine ridge and straits, wrapped in volumetric height fog and cloud layers (M8 3D World Partition volumetric cells).

---

## 5. SAGE2 M6 / M8 Streaming & Memory Budget

- **Cluster-DAG Virtualized Geometry (M6):** Every modular Citadel piece and the Island Master ships **LOD0–LOD3** so `cluster_dag` cooks deterministic `64 KiB` streaming pages with pinned Root HLODs (LOD3 silhouette < 2,500 tris for the entire island horizon proxy).
- **Draw-Call Discipline:** The entire 18-zone megastructure renders with **4 shared 2K Trim Sheet Masters** (`citadel_white`, `citadel_crimson`, `citadel_cliff`, `citadel_damaged`) + emissive lantern/water accents = **6–8 materials total**.
- **3D World Partition (M8):** Terrain heightfield owns the island footprint, plains, coast, and alpine spine; 3D volumetric partition cells own the **Underground Ocean** cavern overhang, the **Citadel** multi-tier interior decks, and the **Floating Islands** overhead.
- **Jolt Physics (`COL_`):** Every modular citadel piece exports clean, watertight convex/box `COL_` hulls — never raw sculpted meshes.
