"""Generate the 8 player-scale Modular Citadel Kit Modules (LOD0-LOD3 + Jolt COL_) & 6 Sculta props.

Run from the repository root:
    python3 -B assets/world/citadel/source/modules.py
"""

import json
from pathlib import Path
import sys

SRC = Path(__file__).resolve().parent
KIT = SRC.parent
sys.path.insert(0, str(SRC))
from kit import CitadelMesh


def build_curtain_wall(m: CitadelMesh):
    """1. Monumental Battered Citadel Curtain Wall Bay (32x12x24 m + -8 m coastal stone skirt)."""
    m.set_tier("Base")
    m.battered_block(0.0, 0.0, 32.0, 12.0, -8.0, 2.0, mat="citadel_cliff", batter=0.09,
                     window_rows=0, frieze_h=0.0, stone_skirt_h=10.0, col_label="Skirt")
    m.set_tier("Middle")
    m.battered_block(0.0, 0.4, 32.0, 11.6, 2.0, 24.0, mat="citadel_white", batter=0.075,
                     window_rows=4, frieze_h=2.1, stone_skirt_h=1.2, window_tile_m=5.33, col_label="Wall")
    # Flanking stepped buttress piers & upper wall walk parapet
    m.set_tier("Roof")
    if m.lod <= 1:
        for bx in (0.0, 15.2, 30.4):
            m.box("stone", bx, -0.25, -8.0, bx + 1.6, 1.4, 10.0, mat="citadel_cliff")
        # Parapet merlon wall along top terrace
        m.box("frieze", 1.65, 2.05, 24.0, 30.35, 2.65, 25.3, mat="citadel_white")
        # Subtle lantern sconces along upper gallery
        for lx in (8.0, 24.0):
            m.box("beam", lx - 0.3, 1.75, 24.1, lx + 0.3, 2.05, 25.1, mat="accent_lantern")


def build_corner_bastion(m: CitadelMesh):
    """2. Massive Corner Bastion Pavilion (24x24x32 m + -8 m skirt — NW/NE/SW/SE anchors)."""
    m.set_tier("Base")
    m.battered_block(0.0, 0.0, 24.0, 24.0, -8.0, 4.0, mat="citadel_cliff", batter=0.09,
                     window_rows=0, frieze_h=0.0, stone_skirt_h=12.0, col_label="Skirt")
    m.set_tier("Middle")
    m.battered_block(0.8, 0.8, 23.2, 23.2, 4.0, 22.0, mat="citadel_white", batter=0.075,
                     window_rows=3, frieze_h=2.0, stone_skirt_h=0.0, window_tile_m=5.6, col_label="LowerTower")
    # Recessed Crimson Upper Sanctuary Story (Z=22..29 m)
    m.battered_block(4.5, 4.5, 19.5, 19.5, 22.0, 29.0, mat="citadel_crimson", batter=0.06,
                     window_rows=2, frieze_h=1.5, stone_skirt_h=0.0, window_tile_m=4.8, col_label="UpperHall")
    m.set_tier("Roof")
    m.pavilion_roof(4.8, 4.8, 19.2, 19.2, 29.0, 4.6, mat="citadel_white", eave=1.8, add_col=True)
    m.add_sculta("citadel_finial", (12.0, 12.0, 33.8), scale=0.85, min_lod=1)


def build_twin_spire_tower(m: CitadelMesh):
    """3. Iconic Twin-Spired Watchtower (16x16x38 m + -8 m skirt — exact signature silhouette from sketch 3!)."""
    m.set_tier("Base")
    m.battered_block(0.0, 0.0, 16.0, 16.0, -8.0, 4.0, mat="citadel_cliff", batter=0.09,
                     window_rows=0, frieze_h=0.0, stone_skirt_h=12.0, col_label="Skirt")
    m.set_tier("Middle")
    # Towering mineral-white battered shaft pierced by dense vertical slit windows
    m.battered_block(0.8, 0.8, 15.2, 15.2, 4.0, 24.5, mat="citadel_white", batter=0.08,
                     window_rows=4, frieze_h=2.2, stone_skirt_h=0.0, window_tile_m=4.6, col_label="Shaft")
    m.set_tier("Roof")
    # Sculta sweeping upturned pavilion roof pierced by twin soaring 10 m horn spires!
    if m.lod <= 1:
        m.add_sculta("twin_spire_crown", (8.0, 8.0, 24.5), yaw_deg=0.0, scale=1.22, min_lod=1)
    else:
        # Clean LOD2-3 silhouette proxy preserving the iconic twin spires!
        m.pavilion_roof(3.0, 3.0, 13.0, 13.0, 27.5, 3.2, mat="citadel_crimson", eave=1.8)
        for sx in (5.2, 10.8):
            m.box("beam", sx - 0.55, 7.45, 28.0, sx + 0.55, 8.55, 40.5, mat="accent_bronze")
    m.add_col_box("Crown", 2.0, 2.0, 24.5, 14.0, 14.0, 40.0)


def build_crown_palace(m: CitadelMesh):
    """4. Central Red Crown Palace (Zone 17 Heart Keep — 32x32x48 m + -6 m podium)."""
    m.set_tier("Base")
    m.battered_block(0.0, 0.0, 32.0, 32.0, -6.0, 10.0, mat="citadel_white", batter=0.08,
                     window_rows=2, frieze_h=2.0, stone_skirt_h=6.0, window_tile_m=5.8, col_label="Podium")
    m.set_tier("Middle")
    # Monumental Royal Crimson Upper Palace rising above white ramparts!
    m.battered_block(3.5, 3.5, 28.5, 28.5, 10.0, 28.0, mat="citadel_crimson", batter=0.075,
                     window_rows=4, frieze_h=2.4, stone_skirt_h=0.0, window_tile_m=5.2, col_label="RedPalace")
    # High White Inner Sanctum Crown (matches Image 1 Potala summit!)
    m.battered_block(8.5, 8.5, 23.5, 23.5, 28.0, 38.0, mat="citadel_white", batter=0.065,
                     window_rows=2, frieze_h=1.8, stone_skirt_h=0.0, window_tile_m=4.6, col_label="Sanctum")
    # Sweeping gilded bronze-gold summit pavilion & flanking gilded corner stupas
    m.set_tier("Roof")
    m.pavilion_roof(8.8, 8.8, 23.2, 23.2, 38.0, 6.2, mat="accent_gold", eave=2.4, add_col=True)
    m.add_sculta("citadel_finial", (16.0, 16.0, 44.4), scale=1.25, min_lod=1)
    if m.lod <= 1:
        for cx in (5.6, 26.4):
            for cy in (5.6, 26.4):
                m.add_sculta("citadel_finial", (cx, cy, 28.0), scale=0.65, min_lod=1)
        # Warm-cool ceremonial sanctuary lantern bands
        m.box("beam", 13.0, 8.8, 31.5, 19.0, 9.4, 34.0, mat="accent_lantern")


def build_grand_stair(m: CitadelMesh):
    """5. Monumental Zig-Zag Harbor Staircase + Two Colossal Sculta Guardian Statues (16x40x18 m)."""
    m.set_tier("Base")
    # Massive battered stone terrace ramp climbing from Z=0 (Y=0) to Z=16 m (Y=40 m)
    steps = 16 if m.lod <= 1 else 6
    dy = 40.0 / steps
    dz = 16.0 / steps
    for i in range(steps):
        y0 = i * dy
        z1 = (i + 1) * dz
        # Deep cliff-anchor skirt under every flight down to Z=-6 m
        m.box("stone", 3.5, y0, -6.0, 12.5, y0 + dy + 0.05, z1, mat="citadel_cliff")
        # Stepped flanking white-plaster parapet balustrades with oxblood coping
        m.box("plaster", 2.4, y0, z1 - 1.2, 3.6, y0 + dy + 0.05, z1 + 1.35, mat="citadel_white")
        m.box("plaster", 12.4, y0, z1 - 1.2, 13.6, y0 + dy + 0.05, z1 + 1.35, mat="citadel_white")
        if m.lod <= 1:
            m.box("frieze", 2.35, y0, z1 + 1.35, 3.65, y0 + dy + 0.05, z1 + 1.75, mat="citadel_white")
            m.box("frieze", 12.35, y0, z1 + 1.35, 13.65, y0 + dy + 0.05, z1 + 1.75, mat="citadel_white")
    m.add_col_box("StairRamp", 2.4, 0.0, -6.0, 13.6, 40.0, 16.0)

    # Colossal Flanking Guardian Sentinel Plinths & Sculpted Statues (mid-climb Y=16 m, Z=6.4 m!)
    m.set_tier("Middle")
    for sx in (1.2, 14.8):
        m.battered_block(sx - 2.6, 13.4, sx + 2.6, 18.6, -6.0, 8.2, mat="citadel_cliff", batter=0.06,
                         window_rows=0, frieze_h=0.6, stone_skirt_h=13.6, col_label=f"Plinth_{int(sx)}")
        m.add_sculta("guardian_sentinel", (sx, 16.0, 8.2), yaw_deg=0.0, scale=1.35, min_lod=1)
        if m.lod >= 2:
            m.box("stone", sx - 1.4, 14.6, 8.2, sx + 1.4, 17.4, 19.5, mat="citadel_cliff")


def build_harbor_gate(m: CitadelMesh):
    """6. Southern Fortified Harbor Quay, Seawall Arches & Ceremonial Banner Overlook (32x18x22 m)."""
    m.set_tier("Base")
    # Heavy granite harbor seawall quay extending deep below tide line (Z=-6..+4 m)
    m.battered_block(0.0, 0.0, 32.0, 18.0, -6.0, 4.0, mat="citadel_cliff", batter=0.06,
                     window_rows=0, frieze_h=0.0, stone_skirt_h=10.0, col_label="Quay")
    # Twin projecting mooring piers (front -Y harbor basin!)
    for px in (0.0, 26.0):
        m.box("stone", px, -10.0, -6.0, px + 6.0, 0.2, 2.2, mat="citadel_cliff")
        m.add_col_box(f"Pier_{int(px)}", px, -10.0, -6.0, px + 6.0, 0.0, 2.2)

    m.set_tier("Middle")
    # Twin battered gatehouse towers framing an 8.0 m central harbor entrance threshold
    m.battered_block(0.0, 2.0, 12.0, 18.0, 4.0, 19.0, mat="citadel_white", batter=0.075,
                     window_rows=3, frieze_h=1.8, stone_skirt_h=0.0, col_label="GateL")
    m.battered_block(20.0, 2.0, 32.0, 18.0, 4.0, 19.0, mat="citadel_white", batter=0.075,
                     window_rows=3, frieze_h=1.8, stone_skirt_h=0.0, col_label="GateR")
    # Overhead gate bridge linking towers above harbor arch
    m.battered_block(11.0, 3.0, 21.0, 17.0, 12.0, 20.5, mat="citadel_crimson", batter=0.05,
                     window_rows=1, frieze_h=1.6, stone_skirt_h=0.0, col_label="GateBridge")
    m.set_tier("Roof")
    m.pavilion_roof(11.2, 3.2, 20.8, 16.8, 20.5, 3.4, mat="citadel_white", eave=1.5, add_col=True)
    # Ceremonial banner masts on the two harbor pier heads!
    m.add_sculta("prayer_banner_mast", (3.0, -8.5, 2.2), yaw_deg=18.0, scale=1.0, min_lod=1)
    m.add_sculta("prayer_banner_mast", (29.0, -8.5, 2.2), yaw_deg=-18.0, scale=1.0, min_lod=1)


def build_underground_portal(m: CitadelMesh):
    """7. Eastern Underground Ocean Sea-Cavern Portal + Lattice Truss Bridge Span (28x20x26 m)."""
    m.set_tier("Base")
    # Flanking sea-cliff abutments framing the 18 m wide vaulted tidal cavern mouth!
    m.battered_block(0.0, 0.0, 6.0, 20.0, -6.0, 16.0, mat="citadel_cliff", batter=0.07,
                     window_rows=0, frieze_h=0.0, stone_skirt_h=22.0, col_label="AbutL")
    m.battered_block(22.0, 0.0, 28.0, 20.0, -6.0, 16.0, mat="citadel_cliff", batter=0.07,
                     window_rows=0, frieze_h=0.0, stone_skirt_h=22.0, col_label="AbutR")
    # Sculta monumental vaulted sea-cavern portal arch facing -Y (seaward)!
    m.add_sculta("sea_cavern_arch", (14.0, 3.2, -1.0), yaw_deg=-90.0, scale=1.0, min_lod=1)
    # Dark tidal water surface running straight into the cavern under the citadel!
    m.face("stone", [(5.5, -4.0, 0.0), (22.5, -4.0, 0.0), (22.5, 20.0, 0.0), (5.5, 20.0, 0.0)],
           mat="accent_ocean")
    # Subtle cold phosphor marine light deep inside the subterranean sea tunnel
    if m.lod <= 1:
        m.box("beam", 10.0, 17.5, 1.5, 18.0, 18.5, 5.5, mat="accent_lantern")

    m.set_tier("Middle")
    # Massive white-plaster East Curtain wall spanning unbroken above the Underground Ocean arch!
    m.battered_block(0.0, 1.0, 28.0, 19.0, 14.0, 26.0, mat="citadel_white", batter=0.07,
                     window_rows=2, frieze_h=2.0, stone_skirt_h=0.0, window_tile_m=5.5, col_label="UpperWall")

    # Modular Lattice Truss Bridge Deck projecting forward toward the SE rocky islet!
    m.set_tier("Roof")
    m.box("beam", 22.0, -18.0, 6.0, 27.6, 1.0, 7.0, mat="citadel_cliff")
    m.add_col_box("TrussBridge", 22.0, -18.0, 6.0, 27.6, 1.0, 10.5)
    if m.lod <= 1:
        for tx in (22.2, 27.4):
            m.box("beam", tx - 0.18, -18.0, 10.2, tx + 0.18, 1.0, 10.6, mat="accent_bronze")
            for k in range(7):
                ty = -18.0 + k * 3.0
                m.box("beam", tx - 0.15, ty, 6.8, tx + 0.15, ty + 0.30, 10.4, mat="accent_bronze")


def build_damaged_wing(m: CitadelMesh):
    """8. Zone 05 — SOLE Ruined / Breached Megastructure Sector (28x14x22 m + -8 m skirt)."""
    m.set_tier("Base")
    m.battered_block(0.0, 0.0, 28.0, 14.0, -8.0, 2.0, mat="citadel_cliff", batter=0.09,
                     window_rows=0, frieze_h=0.0, stone_skirt_h=10.0, col_label="Skirt")
    m.set_tier("Middle")
    # Intact western flank transitioning sharply into fractured damaged masonry!
    m.battered_block(0.0, 0.5, 11.0, 13.5, 2.0, 22.0, mat="citadel_damaged", batter=0.075,
                     window_rows=3, frieze_h=2.0, stone_skirt_h=0.0, col_label="WestIntact")
    # Lower surviving core beneath the shattered breach gap (X = 11..28, Z = 2..12 m)
    m.battered_block(10.5, 0.5, 28.0, 13.5, 2.0, 11.5, mat="citadel_damaged", batter=0.075,
                     window_rows=1, frieze_h=0.0, stone_skirt_h=0.0, col_label="BreachBase")
    # Sculta fractured megalithic breach wall, collapsed rubble & splintered rafters!
    m.set_tier("Roof")
    m.add_sculta("breach_rubble_core", (19.5, 2.6, 11.0), yaw_deg=0.0, scale=(2.1, 1.8, 1.8), min_lod=1)
    # Civic timber shoring scaffolding bracing the breach edge (showing active containment by the living city!)
    if m.lod <= 1:
        for sx in (11.6, 14.8, 18.0):
            m.box("beam", sx - 0.14, -0.8, 2.0, sx + 0.14, -0.5, 14.5, mat="accent_bronze")
        for sz in (5.0, 9.0, 13.0):
            m.box("beam", 11.2, -0.9, sz, 18.6, 0.6, sz + 0.25, mat="accent_bronze")


ROSTER = [
    ("citadel_curtain_wall",       "citadel_white",   "32 × 12 × 24 m", -8.0, build_curtain_wall),
    ("citadel_corner_bastion",     "citadel_white",   "24 × 24 × 32 m", -8.0, build_corner_bastion),
    ("citadel_twin_spire_tower",   "citadel_white",   "16 × 16 × 38 m", -8.0, build_twin_spire_tower),
    ("citadel_crown_palace",       "citadel_crimson", "32 × 32 × 48 m", -6.0, build_crown_palace),
    ("citadel_grand_stair",        "citadel_cliff",   "16 × 40 × 18 m", -6.0, build_grand_stair),
    ("citadel_harbor_gate",        "citadel_white",   "32 × 18 × 22 m", -6.0, build_harbor_gate),
    ("citadel_underground_portal", "citadel_white",   "28 × 20 × 26 m", -6.0, build_underground_portal),
    ("citadel_damaged_wing",       "citadel_damaged", "28 × 14 × 22 m", -8.0, build_damaged_wing),
]

SCULTA_PROPS = [
    ("guardian_sentinel",  "citadel_cliff"),
    ("twin_spire_crown",   "citadel_crimson"),
    ("citadel_finial",     "citadel_crimson"),
    ("sea_cavern_arch",    "citadel_cliff"),
    ("prayer_banner_mast", "citadel_white"),
    ("breach_rubble_core", "citadel_damaged"),
]


def main():
    selected = set(sys.argv[1:]) if len(sys.argv[1:]) else None
    manifest = {"modules": {}, "props": {}}
    for name, mat, dims, skirt_z, builder in ROSTER:
        if selected and name not in selected:
            continue
        lods = {}
        col_n = 0
        for lod in (0, 1, 2, 3):
            m = CitadelMesh(name, default_mat=mat, lod=lod, uv_scale=1.0)
            builder(m)
            suf = "" if lod == 0 else f"_lod{lod}"
            lods[f"lod{lod}"] = m.write(KIT, suffix=suf)
            if lod == 0:
                col_n = m.write_colliders(KIT)
        manifest["modules"][name] = {"dims": dims, "skirt_z": skirt_z, "lods": lods, "colliders": col_n}
        print(f"{name:28s} LOD0={lods['lod0']:5d} LOD1={lods['lod1']:5d} LOD2={lods['lod2']:4d} LOD3={lods['lod3']:4d} COL={col_n}")

    for name, mat in SCULTA_PROPS:
        if selected and name not in selected:
            continue
        m = CitadelMesh(name, default_mat=mat, lod=0, uv_scale=1.0)
        m.set_tier("Hero")
        m.add_sculta(name, (0.0, 0.0, 0.0), scale=1.0, min_lod=0)
        tris = m.write(KIT)
        manifest["props"][name] = {"tris": tris}
        print(f"  prop {name:24s} {tris:5d} tris")

    out = KIT.parents[2] / "build/citadel/modules_manifest.json"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(manifest, indent=2) + "\n")


if __name__ == "__main__":
    main()
