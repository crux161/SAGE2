"""Assemble the Full Meiro Citadel Island Master (LOD0-LOD3) matching the 18-Zone Master Blueprint.

Faithfully implements the user's hand-drawn top-down island map, elevation sketch, and Potala-scale
Grand Living Citadel vision at 1:4 macro showcase compression (1,600 x 1,400 m archipelago;
320 x 320 m three-ring concentric megastructure):
- All 18 concentric zones (17 pristine living zones + Zone 05 sole damaged/breached ENE wing)
- West Curtain Twin-Spired Watchtower (exact signature silhouette from elevation sketch)
- Southern Harbor basin, zig-zagging Grand Staircase flanked by TWO Colossal Sculta Guardian Statues
- Cliffside Waterfall plunging beside the Grand Stair into the harbor cove + sailboat
- Eastern "Underground Ocean" vaulted sea-cavern portal + Lattice Truss Bridge to SE Islet
- Northern Plains peninsula + Causeway Bridge connecting to the NW Mainland coast
- 4 Outlying Rocky Sea-Stack Islets (NW, NE, Far-East, SW)
- Towering Snowy Mountain Spine rising behind the NE/N citadel rim
- Multi-stratum Dense Forest groves (western cliffs, waterfall ravine, Zone 13 monastery court)
- 4 Zhangjiajie-style Floating Karst Islands suspended overhead
- Foreground SE Promontory Overlook with Ceremonial Banner Mast

Run from the repository root:
    python3 -B assets/world/citadel/source/island_master.py
"""

import math
from math import cos, exp, pi, sin, sqrt
from pathlib import Path
from random import Random
import sys

SRC = Path(__file__).resolve().parent
KIT = SRC.parent
sys.path.insert(0, str(SRC))
from kit import CitadelMesh, clamp


def gaussian(x, y, cx, cy, rx, ry, h, rot_deg=0.0):
    rad = math.radians(rot_deg)
    dx, dy = x - cx, y - cy
    ux = dx * cos(rad) + dy * sin(rad)
    uy = -dx * sin(rad) + dy * cos(rad)
    d2 = (ux / rx) ** 2 + (uy / ry) ** 2
    return h * exp(-d2)


def island_height(x: float, y: float) -> float:
    """Analytical heightfield matching the user's hand-drawn top-down contour map (Image 2)."""
    h = -22.0  # Deep ocean seafloor baseline

    # 1. Main Citadel Island core plateau (supports the 320x320 m 3-ring concentric megastructure!)
    h += gaussian(x, y, 0.0, 12.0, 210.0, 188.0, 74.0)
    # Stepped inner mountain rise beneath the middle & crown rings (higher toward N/NE!)
    h += gaussian(x, y, 10.0, 48.0, 120.0, 110.0, 58.0)

    # 2. Northern Plains Peninsula ("Plains" label on top-down map) leading to NW Mainland Bridge
    h += gaussian(x, y, -42.0, 238.0, 96.0, 108.0, 42.0, rot_deg=12.0)
    h += gaussian(x, y, -42.0, 345.0, 62.0, 58.0, 34.0)

    # 3. NW Mainland Coastline sweeping across top-left of map (clean strait separating from Plains!)
    coast_line = (y - 405.0) - 0.54 * (x + 250.0) + 30.0 * sin(x * 0.014) + 16.0 * cos(x * 0.029)
    if coast_line > -85.0:
        t = clamp((coast_line + 85.0) / 145.0)
        h = max(h, -16.0 + 98.0 * (t ** 1.35) + 14.0 * sin(x * 0.018) * cos(y * 0.016))

    # 4. Towering Snowy Mountain Spine rising cleanly BEHIND the N/NE citadel rim (Image 1!)
    mtn = (
        gaussian(x, y, 138.0, 278.0, 105.0, 88.0, 228.0, rot_deg=-22.0)
        + gaussian(x, y, 245.0, 242.0, 88.0, 76.0, 196.0, rot_deg=-15.0)
        + gaussian(x, y, 42.0, 290.0, 76.0, 68.0, 162.0, rot_deg=14.0)
    )
    if mtn > 12.0:
        # Sharp Dolomite/Kamikochi alpine ridges ONLY on the actual mountain mass (never open ocean!)
        ridge = abs(sin(x * 0.036 + y * 0.024)) * abs(cos(x * 0.026 - y * 0.031))
        h += mtn + 36.0 * ridge * clamp((mtn - 12.0) / 80.0)

    # 5. Eastern coastal lobe north of the Underground Ocean bay & SEPARATE SE Bridged Rocky Islet!
    h += gaussian(x, y, 215.0, 85.0, 74.0, 56.0, 56.0, rot_deg=-10.0)    # East headland north of bay
    # Carve a wide, crisp ocean strait & Underground Ocean tidal bay between East Curtain & SE Islet!
    h -= gaussian(x, y, 198.0, -42.0, 64.0, 62.0, 66.0, rot_deg=-12.0)
    # SE Bridged Rocky Islet sitting cleanly across the strait (spanned by Eastern Lattice Truss Bridge!)
    h += gaussian(x, y, 292.0, -125.0, 84.0, 74.0, 72.0, rot_deg=18.0)

    # 6. Southern Harbor Basin & Rocky Headlands (Image 2 "Harbor")
    h += gaussian(x, y, -230.0, -245.0, 72.0, 80.0, 56.0, rot_deg=20.0)  # SW Rocky Headland Islet
    h += gaussian(x, y, -92.0, -212.0, 32.0, 28.0, 32.0)                 # Small SW Harbor Stack
    h += gaussian(x, y, 82.0, -206.0, 38.0, 34.0, 38.0)                  # SE Promontory Overlook Stack!
    # Carve navigable harbor cove right below (0, -195)
    h -= gaussian(x, y, 0.0, -205.0, 52.0, 40.0, 42.0)

    # 7. Three Outer Satellite Islets standing cleanly offshore in open sea (exact Image 2 map positions!)
    h += gaussian(x, y, -328.0, 152.0, 54.0, 64.0, 54.0, rot_deg=-15.0)  # NW Satellite Islet
    h += gaussian(x, y, 168.0, 435.0, 62.0, 50.0, 54.0, rot_deg=24.0)    # NE Satellite Islet
    h += gaussian(x, y, 428.0, 122.0, 66.0, 54.0, 58.0, rot_deg=-20.0)   # Far-East Satellite Islet

    # Organic coastal strata & crag modulation strictly on emergent land
    if h > -2.0:
        crag = (
            4.8 * sin(x * 0.045 + y * 0.032) * cos(x * 0.028 - y * 0.041)
            + 2.4 * sin(x * 0.11 - y * 0.08)
        )
        h += crag * clamp((h + 2.0) / 30.0)
    return h


def build_terrain_and_ocean(m: CitadelMesh):
    """Build smooth-shaded coastal archipelago heightfield, snow spine, plains, forest slopes, and ocean."""
    m.set_tier("Terrain")
    nx, ny = {0: (128, 112), 1: (84, 72), 2: (44, 40), 3: (24, 20)}[m.lod]
    x0, x1 = -620.0, 560.0
    y0, y1 = -380.0, 580.0
    dx = (x1 - x0) / nx
    dy = (y1 - y0) / ny

    pts = []
    nrms = []
    for j in range(ny + 1):
        wy = y0 + dy * j
        row_p, row_n = [], []
        for i in range(nx + 1):
            wx = x0 + dx * i
            hz = island_height(wx, wy)
            row_p.append((wx, wy, hz))
            # Smooth analytical central-difference vertex normal (eliminates blocky quad faceting!)
            gx = (island_height(wx + 2.5, wy) - island_height(wx - 2.5, wy)) / 5.0
            gy = (island_height(wx, wy + 2.5) - island_height(wx, wy - 2.5)) / 5.0
            inv = 1.0 / sqrt(gx * gx + gy * gy + 1.0)
            row_n.append((-gx * inv, -gy * inv, inv))
        pts.append(row_p)
        nrms.append(row_n)

    for j in range(ny):
        for i in range(nx):
            p00, p10 = pts[j][i], pts[j][i + 1]
            p11, p01 = pts[j + 1][i + 1], pts[j + 1][i]
            zc = 0.25 * (p00[2] + p10[2] + p11[2] + p01[2])
            if zc < -4.5:
                continue
            xc = 0.25 * (p00[0] + p10[0] + p11[0] + p01[0])
            yc = 0.25 * (p00[1] + p10[1] + p11[1] + p01[1])
            q_nrms = [nrms[j][i], nrms[j][i + 1], nrms[j + 1][i + 1], nrms[j + 1][i]]
            nz = 0.25 * sum(n[2] for n in q_nrms)

            if zc > 118.0 and (nz > 0.44 or zc > 158.0):
                mat_name, band = "accent_snow", "stone"
            elif yc > 165.0 and -160.0 < xc < 55.0 and 5.0 < zc < 46.0 and nz > 0.72:
                mat_name, band = "accent_plains", "stone"
            elif zc > 8.0 and nz > 0.60 and (xc < 115.0 or yc < 135.0):
                mat_name, band = "accent_forest", "stone"
            else:
                mat_name, band = "citadel_cliff", "stone"

            m.face(band, [p00, p10, p11, p01], mat=mat_name, normals=q_nrms, u_tile=14.0,
                   wet=0.75 if zc < 6.0 else 0.12, moss=0.25 if (12.0 < zc < 65.0 and nz > 0.55) else 0.0)

    # Expansive ocean surface plane at Z = 0.0
    m.set_tier("Ocean")
    m.face("stone", [(-950.0, -700.0, 0.0), (880.0, -700.0, 0.0),
                     (880.0, 820.0, 0.0), (-950.0, 820.0, 0.0)], mat="accent_ocean")


def build_concentric_megastructure(m: CitadelMesh):
    """Build ALL 18 Zones of the Three-Ring Concentric Megastructure (17 pristine + Zone 05 sole ruin!)."""
    # ---- RING 1: OUTER CURTAIN WALLS & 4 CORNER BASTIONS (Z01, Z02, Z03, Z04, Z06, Z07, Z08, Z09, Z10) ----
    m.set_tier("OuterRing")

    # 4 Monumental Corner Bastions (Z04 NW, Z01 NE, Z02 SW, Z09 SE)
    corners = [
        ("Z04_NW", -165.0,  105.0, -110.0,  160.0, 12.0, 82.0, "citadel_white", True),
        ("Z01_NE",  110.0,  105.0,  165.0,  160.0, 18.0, 88.0, "citadel_white", True),
        ("Z02_SW", -165.0, -155.0, -110.0, -100.0,  6.0, 74.0, "citadel_white", True),
        ("Z09_SE",  110.0, -155.0,  165.0, -100.0,  6.0, 76.0, "citadel_white", True),
    ]
    for label, x0, y0, x1, y1, zb, zt, mat, has_roof in corners:
        m.battered_block(x0, y0, x1, y1, zb - 18.0, zt, mat=mat, batter=0.075,
                         window_rows=4, frieze_h=4.2, stone_skirt_h=24.0, window_tile_m=16.0, add_col=False)
        # Upper bastion crimson pavilion & sweeping roof
        cx, cy = 0.5 * (x0 + x1), 0.5 * (y0 + y1)
        m.battered_block(cx - 17.0, cy - 17.0, cx + 17.0, cy + 17.0, zt, zt + 14.0,
                         mat="citadel_crimson", batter=0.06, window_rows=1, frieze_h=2.8, window_tile_m=14.0, add_col=False)
        if has_roof:
            m.pavilion_roof(cx - 16.0, cy - 16.0, cx + 16.0, cy + 16.0, zt + 14.0, 10.5,
                            mat="citadel_white", eave=4.2)
            m.add_sculta("citadel_finial", (cx, cy, zt + 24.8), scale=2.2, min_lod=1)

    # Z07 North Curtain (linking Z04 NW -> Z01 NE above the Northern Plains)
    m.battered_block(-114.0, 118.0, 114.0, 158.0, 6.0, 80.0, mat="citadel_white", batter=0.072,
                     window_rows=4, frieze_h=4.0, stone_skirt_h=22.0, window_tile_m=17.0, add_col=False)
    # Z03 West Curtain (linking Z02 SW -> Z04 NW)
    m.battered_block(-162.0, -104.0, -118.0, 109.0, 4.0, 74.0, mat="citadel_white", batter=0.072,
                     window_rows=4, frieze_h=4.0, stone_skirt_h=20.0, window_tile_m=17.0, add_col=False)
    # Iconic TWIN-SPIRED WATCHTOWER perched proudly on the West/SW shoulder (exact match to Sketch 3!)
    m.battered_block(-166.0, -96.0, -118.0, -48.0, 8.0, 96.0, mat="citadel_white", batter=0.078,
                     window_rows=5, frieze_h=4.4, stone_skirt_h=18.0, window_tile_m=14.0, add_col=False)
    if m.lod <= 1:
        m.add_sculta("twin_spire_crown", (-142.0, -72.0, 96.0), yaw_deg=0.0, scale=4.2, min_lod=1)
    else:
        m.pavilion_roof(-158.0, -88.0, -126.0, -56.0, 106.0, 10.0, mat="citadel_crimson", eave=5.0)
        for sx in (-151.0, -133.0):
            m.box("beam", sx - 2.2, -74.0, 108.0, sx + 2.2, -70.0, 152.0, mat="accent_bronze")

    # Z08 South Rampart & Z10 South Main Gatehouse (linking Z02 SW -> Z09 SE above Harbor)
    m.battered_block(-114.0, -152.0, -24.0, -112.0, 2.0, 72.0, mat="citadel_white", batter=0.075,
                     window_rows=4, frieze_h=4.0, stone_skirt_h=22.0, window_tile_m=16.0, add_col=False)
    m.battered_block(24.0, -152.0, 114.0, -112.0, 2.0, 72.0, mat="citadel_white", batter=0.075,
                     window_rows=4, frieze_h=4.0, stone_skirt_h=22.0, window_tile_m=16.0, add_col=False)
    # Z10 Monumental South Main Gatehouse astride the Grand Stair axis (X = -26..+26)
    m.battered_block(-28.0, -156.0, 28.0, -108.0, 44.0, 86.0, mat="citadel_white", batter=0.07,
                     window_rows=2, frieze_h=4.0, stone_skirt_h=0.0, window_tile_m=15.0, add_col=False)
    m.battered_block(-28.0, -156.0, -10.0, -108.0, 4.0, 46.0, mat="citadel_cliff", batter=0.08,
                     window_rows=0, frieze_h=0.0, stone_skirt_h=42.0, add_col=False)
    m.battered_block(10.0, -156.0, 28.0, -108.0, 4.0, 46.0, mat="citadel_cliff", batter=0.08,
                     window_rows=0, frieze_h=0.0, stone_skirt_h=42.0, add_col=False)
    m.pavilion_roof(-20.0, -148.0, 20.0, -116.0, 86.0, 12.0, mat="citadel_crimson", eave=4.5)
    m.add_sculta("citadel_finial", (0.0, -132.0, 98.5), scale=2.4, min_lod=1)

    # Z06 East Curtain bridging over the UNDERGROUND OCEAN sea-cavern portal!
    m.battered_block(118.0, -104.0, 162.0, -42.0, 2.0, 74.0, mat="citadel_white", batter=0.072,
                     window_rows=4, frieze_h=4.0, stone_skirt_h=22.0, window_tile_m=17.0, add_col=False)
    m.battered_block(118.0, 16.0, 162.0, 109.0, 6.0, 76.0, mat="citadel_white", batter=0.072,
                     window_rows=4, frieze_h=4.0, stone_skirt_h=22.0, window_tile_m=17.0, add_col=False)
    # Upper wall bridging unbroken over the Underground Ocean portal (Y = -44..+18, Z = 32..76 m)
    m.battered_block(118.0, -46.0, 162.0, 20.0, 32.0, 75.0, mat="citadel_white", batter=0.07,
                     window_rows=2, frieze_h=4.0, stone_skirt_h=0.0, window_tile_m=16.0, add_col=False)
    # Sculta monumental vaulted Sea-Cavern Portal facing East (+X) right at water level!
    m.add_sculta("sea_cavern_arch", (156.0, -13.0, -1.0), yaw_deg=0.0, scale=2.5, min_lod=1)

    # ---- RING 2: MIDDLE TERRACED CLOISTERS (Z11, Z12, Z13, Z14, Z15 + Z05* SOLE DAMAGED WING!) ----
    m.set_tier("MiddleRing")
    # Z11 South Inner Cloister & Market Terraces (stepped forward terraces climbing toward Crown!)
    m.battered_block(-98.0, -104.0, 98.0, -64.0, 42.0, 96.0, mat="citadel_white", batter=0.072,
                     window_rows=3, frieze_h=3.8, stone_skirt_h=0.0, window_tile_m=16.0, add_col=False)
    # Z12 SW Scriptorium & Z13 West Monastery Wing
    m.battered_block(-112.0, -68.0, -68.0, 102.0, 46.0, 104.0, mat="citadel_white", batter=0.072,
                     window_rows=3, frieze_h=3.8, stone_skirt_h=0.0, window_tile_m=16.0, add_col=False)
    # Z14 North Inner Sanctuary & Snow Garden Terrace
    m.battered_block(-98.0, 68.0, 48.0, 114.0, 52.0, 112.0, mat="citadel_white", batter=0.07,
                     window_rows=3, frieze_h=3.8, stone_skirt_h=0.0, window_tile_m=16.0, add_col=False)
    # Z15 East Cloister & Aqueduct Cisterns (pristine southern half of east middle ring)
    m.battered_block(68.0, -68.0, 112.0, 36.0, 46.0, 102.0, mat="citadel_white", batter=0.072,
                     window_rows=3, frieze_h=3.8, stone_skirt_h=0.0, window_tile_m=16.0, add_col=False)

    # *** ZONE 05 — THE SOLE DAMAGED / BREACHED WING (ENE Inner/Outer Seam: X=52..114, Y=38..108) ***
    m.set_tier("Zone05_Damaged")
    # Lower surviving fractured masonry core (stops abruptly at Z=78 instead of Z=108!)
    m.battered_block(52.0, 38.0, 114.0, 108.0, 44.0, 76.0, mat="citadel_damaged", batter=0.08,
                     window_rows=2, frieze_h=0.0, stone_skirt_h=12.0, window_tile_m=16.0, add_col=False)
    # Sculta shattered megalithic breach walls & rubble scree cascading outward!
    m.add_sculta("breach_rubble_core", (84.0, 72.0, 74.0), yaw_deg=45.0, scale=6.2, min_lod=1)
    m.add_sculta("breach_rubble_core", (96.0, 54.0, 74.0), yaw_deg=-25.0, scale=4.8, min_lod=1)

    # ---- RING 3: INNER CITADEL (Z16) & CENTRAL RED CROWN PALACE (Z17 — SUMMIT KEEP!) ----
    m.set_tier("CrownPalace")
    # Z16 Stepped Inner Citadel Platform wrapping the summit (Z = 82..126 m)
    m.battered_block(-68.0, -56.0, 68.0, 64.0, 74.0, 126.0, mat="citadel_white", batter=0.075,
                     window_rows=3, frieze_h=4.2, stone_skirt_h=0.0, window_tile_m=15.0, add_col=False)
    # Secondary Crimson flanking terraces on shoulders of the Red Palace (matches Image 1!)
    m.battered_block(-62.0, -18.0, -28.0, 44.0, 124.0, 146.0, mat="citadel_crimson", batter=0.068,
                     window_rows=2, frieze_h=3.2, stone_skirt_h=0.0, window_tile_m=13.0, add_col=False)
    m.battered_block(28.0, -18.0, 62.0, 44.0, 124.0, 144.0, mat="citadel_crimson", batter=0.068,
                     window_rows=2, frieze_h=3.2, stone_skirt_h=0.0, window_tile_m=13.0, add_col=False)
    # Z17 CENTRAL RED CROWN PALACE (monumental crimson keep rising to Z = 166 m!)
    m.battered_block(-42.0, -34.0, 42.0, 46.0, 122.0, 166.0, mat="citadel_crimson", batter=0.075,
                     window_rows=4, frieze_h=4.5, stone_skirt_h=0.0, window_tile_m=13.5, add_col=False)
    # Luminous High White Sanctum Keep above the Red Palace (Z = 166..184 m — exact Potala crown!)
    m.battered_block(-24.0, -16.0, 24.0, 28.0, 164.0, 184.0, mat="citadel_white", batter=0.065,
                     window_rows=2, frieze_h=3.4, stone_skirt_h=0.0, window_tile_m=12.0, add_col=False)
    # Gleaming Antique Brushed-Gold Summit Pavilion Roof (Z = 184..204 m — exact Potala golden crown!)
    m.pavilion_roof(-23.0, -15.0, 23.0, 27.0, 184.0, 17.5, mat="accent_gold", eave=6.5)
    m.add_sculta("citadel_finial", (0.0, 6.0, 202.0), scale=3.6, min_lod=1)
    # Flanking gilded domes / pavilions on the East/West inner palace shoulders (Image 1!)
    for sx, sy, sz in ((-46.0, 14.0, 146.0), (46.0, 14.0, 144.0)):
        m.pavilion_roof(sx - 12.0, sy - 12.0, sx + 12.0, sy + 12.0, sz, 9.0, mat="accent_gold", eave=3.2)
        m.add_sculta("citadel_finial", (sx, sy, sz + 9.4), scale=2.0, min_lod=1)


def build_harbor_stairs_bridges_and_landmarks(m: CitadelMesh):
    """Build Z18 Harbor, Grand Stair + Two Guardian Statues, Waterfall, Bridges, Sailboat & Forest/Sky-Islands."""
    m.set_tier("HarborAndStairs")

    # 1. Z18 Southern Fortified Harbor Basin & Stone Breakwater Quays (Image 2 "Harbor")
    m.battered_block(-38.0, -196.0, 38.0, -172.0, -8.0, 6.5, mat="citadel_cliff", batter=0.06,
                     window_rows=0, frieze_h=0.0, stone_skirt_h=14.5, add_col=False)
    # Twin harbor breakwater arms enclosing the southern dock basin
    m.box("stone", -42.0, -228.0, -8.0, -26.0, -194.0, 5.5, mat="citadel_cliff")
    m.box("stone",  26.0, -228.0, -8.0,  42.0, -194.0, 5.5, mat="citadel_cliff")
    m.box("stone", -42.0, -234.0, -8.0, -10.0, -222.0, 4.8, mat="citadel_cliff")
    m.box("stone",  10.0, -234.0, -8.0,  42.0, -222.0, 4.8, mat="citadel_cliff")

    # 2. Monumental Zig-Zagging Grand Staircase (Harbor Z=6 -> South Gate Z=46) + TWO COLOSSAL GUARDIANS!
    flights = 18 if m.lod <= 1 else 6
    y_start, y_end = -190.0, -148.0
    z_start, z_end = 6.0, 46.0
    for i in range(flights):
        t0, t1 = i / flights, (i + 1) / flights
        ya = y_start + (y_end - y_start) * t0
        yb = y_start + (y_end - y_start) * t1 + 0.5
        za = z_start + (z_end - z_start) * t0
        zb = z_start + (z_end - z_start) * t1
        # Slight zig-zag curve matching Image 1 & Image 3!
        xo = -8.0 * sin(pi * t0)
        m.box("stone", xo - 9.0, ya, -6.0, xo + 9.0, yb, zb, mat="citadel_cliff")
        m.box("plaster", xo - 10.6, ya, za - 2.0, xo - 8.8, yb, zb + 2.6, mat="citadel_white")
        m.box("plaster", xo + 8.8, ya, za - 2.0, xo + 10.6, yb, zb + 2.6, mat="citadel_white")
    # TWO COLOSSAL SCULTA GUARDIAN SENTINEL STATUES flanking the Grand Staircase (Image 3!)
    for sx in (-19.5, 11.5):
        m.battered_block(sx - 6.0, -176.0, sx + 6.0, -164.0, -4.0, 26.0, mat="citadel_cliff", batter=0.06,
                         window_rows=0, frieze_h=1.2, stone_skirt_h=28.8, add_col=False)
        m.add_sculta("guardian_sentinel", (sx, -170.0, 26.0), yaw_deg=0.0, scale=3.1, min_lod=1)

    # 3. Cliffside Waterfall plunging right beside the Grand Stair into the cove (Image 3!)
    m.set_tier("Waterfalls")
    wf_steps = 8 if m.lod <= 1 else 3
    for s in range(wf_steps):
        t0, t1 = s / wf_steps, (s + 1) / wf_steps
        z0 = 56.0 * (1.0 - t0)
        z1 = 56.0 * (1.0 - t1)
        y0 = -146.0 - 26.0 * (t0 ** 1.25)
        y1 = -146.0 - 26.0 * (t1 ** 1.25)
        w0 = 6.5 + 4.5 * t0
        w1 = 6.5 + 4.5 * t1
        m.face("stone", [(-68.0 - w0, y0, z0), (-68.0 + w0, y0, z0),
                         (-68.0 + w1, y1, z1), (-68.0 - w1, y1, z1)], mat="accent_waterfall")
    # Secondary eastern waterfall spilling below Zone 15 cisterns into the sea
    m.face("stone", [(148.0, -108.0, 52.0), (156.0, -108.0, 52.0),
                     (166.0, -124.0, 0.0), (154.0, -124.0, 0.0)], mat="accent_waterfall")

    # 4. Eastern Lattice Truss Bridge spanning across open strait from East Curtain -> SE Bridged Islet (Image 2!)
    m.set_tier("Bridges")
    bx0, by0 = 152.0, -108.0
    bx1, by1 = 278.0, -92.0
    dx, dy = bx1 - bx0, by1 - by0
    blen = sqrt(dx * dx + dy * dy)
    ux, uy = dx / blen, dy / blen
    nx, ny = -uy, ux
    bw = 9.0
    bz = 18.0
    # Bridge roadway deck + flanking lattice truss bays
    p00 = (bx0 - nx * bw, by0 - ny * bw, bz)
    p10 = (bx0 + nx * bw, by0 + ny * bw, bz)
    p11 = (bx1 + nx * bw, by1 + ny * bw, bz)
    p01 = (bx1 - nx * bw, by1 - ny * bw, bz)
    m.face("stone", [p00, p10, p11, p01], mat="citadel_cliff")
    # Stone bridge piers planted into the channel seafloor
    for frac in (0.25, 0.50, 0.75):
        px, py = bx0 + dx * frac, by0 + dy * frac
        m.box("stone", px - 4.5, py - 4.5, -14.0, px + 4.5, py + 4.5, bz, mat="citadel_cliff")
    if m.lod <= 1:
        bays = 10
        for side in (-1.0, 1.0):
            # Top & bottom bronze truss chords
            q0 = (bx0 + side * nx * bw, by0 + side * ny * bw, bz + 9.5)
            q1 = (bx1 + side * nx * bw, by1 + side * ny * bw, bz + 9.5)
            for k in range(bays):
                ta, tb = k / bays, (k + 1) / bays
                ax, ay = bx0 + dx * ta + side * nx * bw, by0 + dy * ta + side * ny * bw
                bx_k, by_k = bx0 + dx * tb + side * nx * bw, by0 + dy * tb + side * ny * bw
                # Vertical post + X diagonal lattice bars!
                m.box("beam", ax - 0.8, ay - 0.8, bz, ax + 0.8, ay + 0.8, bz + 9.8, mat="accent_bronze")
                m.face("beam", [(ax, ay, bz), (ax, ay, bz + 1.4), (bx_k, by_k, bz + 9.8), (bx_k, by_k, bz + 8.4)],
                       mat="accent_bronze")
                m.face("beam", [(ax, ay, bz + 8.4), (ax, ay, bz + 9.8), (bx_k, by_k, bz + 1.4), (bx_k, by_k, bz)],
                       mat="accent_bronze")

    # 5. Northern Causeway Bridge linking Northern Plains peninsula -> NW Mainland coast (Image 2!)
    m.box("stone", -52.0, 365.0, -8.0, -32.0, 448.0, 16.0, mat="citadel_cliff")
    m.box("plaster", -53.5, 365.0, 16.0, -51.5, 448.0, 19.2, mat="citadel_white")
    m.box("plaster", -32.5, 365.0, 16.0, -30.5, 448.0, 19.2, mat="citadel_white")

    # 6. Foreground SE Promontory Overlook Terrace + Ceremonial Banner Mast (Images 1 & 3!)
    m.battered_block(58.0, -225.0, 102.0, -186.0, -4.0, 22.0, mat="citadel_white", batter=0.07,
                     window_rows=0, frieze_h=2.4, stone_skirt_h=12.0, add_col=False)
    m.add_sculta("prayer_banner_mast", (78.0, -212.0, 22.0), yaw_deg=-24.0, scale=2.6, min_lod=1)
    # Harbor sailboat gliding past the waterfall cove (Image 1 & Image 3!)
    if m.lod <= 1:
        sx, sy = -102.0, -238.0
        m.box("beam", sx - 8.0, sy - 2.6, -0.5, sx + 8.0, sy + 2.6, 2.4, mat="accent_bronze")
        m.box("beam", sx - 0.4, sy - 0.4, 2.4, sx + 0.4, sy + 0.4, 18.0, mat="accent_bronze")
        m.face("plaster", [(sx, sy, 4.0), (sx + 10.5, sy + 1.5, 5.5), (sx + 0.5, sy, 17.5)], mat="citadel_white")
        m.face("plaster", [(sx + 0.5, sy, 17.5), (sx + 10.5, sy + 1.5, 5.5), (sx, sy, 4.0)], mat="citadel_white")

    # 7. Dense Mori Forest Canopy Clusters (around waterfall ravine, western cliffs & Zone 13 court!)
    if m.lod <= 1:
        m.set_tier("ForestCanopy")
        rng = Random(4207)
        groves = [
            (-185.0, -85.0, 42.0, 22),   # West cliff cedar grove
            (-175.0, 35.0, 46.0, 22),    # NW terraced forest
            (-85.0, -155.0, 32.0, 16),   # Waterfall ravine grove
            (85.0, -165.0, 30.0, 14),    # SE harbor cliff trees
            (-88.0, 15.0, 20.0, 10),     # Zone 13 sheltered inner monastery cedar grove!
        ]
        for gx, gy, rad, count in groves:
            for _ in range(count):
                a = rng.uniform(0, 2 * pi)
                r = rad * sqrt(rng.random())
                tx, ty = gx + r * cos(a), gy + r * sin(a)
                tz = island_height(tx, ty)
                if tz < 6.0:
                    continue
                th = rng.uniform(9.0, 19.0)
                tr = rng.uniform(3.8, 7.2)
                # Layered conical cedar crown (multi-tier Mori silhouette!)
                for tier_k in (0.35, 0.72):
                    zc = tz + th * tier_k
                    rk = tr * (1.2 - 0.55 * tier_k)
                    base_ring = [(tx + rk * cos(2 * pi * k / 6), ty + rk * sin(2 * pi * k / 6), zc) for k in range(6)]
                    apex = (tx, ty, zc + th * 0.48)
                    for k in range(6):
                        m.face("stone", [base_ring[k], base_ring[(k + 1) % 6], apex],
                               mat="accent_forest", tint=(rng.uniform(0.75, 1.15), rng.uniform(0.85, 1.15), 0.85))

    # 8. Four Zhangjiajie-style Floating Karst Sky-Islands (clustered jagged karst pillars, NOT smooth cones!)
    m.set_tier("FloatingIslands")
    rng_sky = Random(8801)
    sky_clusters = [
        (-285.0,  210.0, 212.0, 1.0),
        ( 335.0,  125.0, 236.0, 1.15),
        ( -55.0,  340.0, 265.0, 0.90),
    ]
    for cx, cy, cz, sc in sky_clusters:
        # Each floating island is an organic cluster of 5-7 staggered sheer vertical sandstone karst pillars!
        n_pil = 6 if m.lod <= 1 else 3
        for p_i in range(n_pil):
            ang = 2 * pi * p_i / max(1, n_pil - 1) if p_i > 0 else 0.0
            dist = (0.0 if p_i == 0 else rng_sky.uniform(14.0, 32.0)) * sc
            px = cx + dist * cos(ang)
            py = cy + dist * sin(ang) * 0.78
            pr = (rng_sky.uniform(18.0, 26.0) if p_i == 0 else rng_sky.uniform(9.0, 16.0)) * sc
            ph = (rng_sky.uniform(46.0, 64.0) if p_i == 0 else rng_sky.uniform(28.0, 48.0)) * sc
            pz = cz + (4.0 if p_i == 0 else rng_sky.uniform(-10.0, 6.0)) * sc
            segs = 7 if m.lod <= 1 else 5
            # Asymmetric serrated karst outline
            radii = [pr * rng_sky.uniform(0.76, 1.24) for _ in range(segs)]
            top_r = [(px + radii[k] * cos(2 * pi * k / segs), py + radii[k] * sin(2 * pi * k / segs), pz) for k in range(segs)]
            mid_r = [(px + radii[k] * 0.84 * cos(2 * pi * k / segs), py + radii[k] * 0.84 * sin(2 * pi * k / segs), pz - ph * 0.55) for k in range(segs)]
            low_r = [(px + radii[k] * 0.34 * cos(2 * pi * k / segs), py + radii[k] * 0.34 * sin(2 * pi * k / segs), pz - ph * 0.88) for k in range(segs)]
            tip = (px + rng_sky.uniform(-3, 3), py + rng_sky.uniform(-3, 3), pz - ph)
            m.face("stone", top_r, mat="accent_forest")
            for k in range(segs):
                kn = (k + 1) % segs
                m.face("stone", [mid_r[k], mid_r[kn], top_r[kn], top_r[k]], mat="citadel_cliff", u_tile=14.0)
                m.face("stone", [low_r[k], low_r[kn], mid_r[kn], mid_r[k]], mat="citadel_cliff", u_tile=14.0)
                m.face("stone", [tip, low_r[kn], low_r[k]], mat="citadel_cliff", u_tile=14.0)


def main():
    lods = {}
    for lod in (0, 1, 2, 3):
        m = CitadelMesh("meiro_citadel_island", default_mat="citadel_white", lod=lod, uv_scale=1.0)
        build_terrain_and_ocean(m)
        build_concentric_megastructure(m)
        build_harbor_stairs_bridges_and_landmarks(m)
        suf = "" if lod == 0 else f"_lod{lod}"
        lods[f"lod{lod}"] = m.write(KIT, suffix=suf)
    print(f"meiro_citadel_island  LOD0={lods['lod0']:5d}  LOD1={lods['lod1']:5d}  LOD2={lods['lod2']:4d}  LOD3={lods['lod3']:4d}")


if __name__ == "__main__":
    main()
