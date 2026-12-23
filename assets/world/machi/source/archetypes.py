"""Generate the 12 Meiro Vertical City archetypes (LOD0-LOD3 + COL_ Jolt hulls) and 8 Sculta props.

Run from the repository root:
    python3 -B assets/world/machi/source/archetypes.py [archetype_name ...]

Every building follows the Production Brief:
- Base / Middle / Roof modular tier hierarchy
- 2.0 m metric footprint increments, 3.2 m story height, pivot at bottom-front-left (0,0,0)
- 4.0-6.0 m deep battered ishigaki skirts below Z=0 on all hillside/slope/landmark structures
- Shared 2K Trim Sheets at 10.24 px/cm (4 weathering variants: charred, bleached, plaster, repaired)
- RGB Vertex Color Weathering Mask in _WEATHER (R=Wetness, G=Moss, B=Efflorescence, A=Contact)
- Non-cozy practical lights (cold jade/phosphor, sickly sodium vapor, dim tallow behind soot/mica)
- Zero Torii gates
"""

from math import cos, pi, sin
from pathlib import Path
import json
import sys

SRC = Path(__file__).resolve().parent
KIT = SRC.parent
sys.path.insert(0, str(SRC))
from kit import ArchetypeMesh, STORY


def build_civic_archive_keep(m: ArchetypeMesh):
    """1. Hero Landmark (12x12 m, 22.4 m tall + 6.0 m multi-tiered ishigaki cliff skirt)."""
    # ---- BASE: Multi-tiered battered ishigaki cliff foundation (Z = -6.0..+3.2 m) ----
    m.set_tier("Base")
    m.ishigaki_skirt(0.0, 0.0, 12.0, 12.0, -6.0, 0.0, batter=0.95, bulge=0.14, seed=101)
    m.ishigaki_skirt(0.6, 0.6, 11.4, 11.4, 0.0, 3.2, batter=0.55, bulge=0.08, seed=102)
    # Recessed grated archive undercroft vaults glowing cold jade/phosphor in the cliff skirt
    m.add_sculta("vent_grate", (3.2, -0.82, -3.2), yaw_deg=0.0, scale=1.15, min_lod=1, wet=0.45)
    m.add_sculta("vent_grate", (8.8, -0.82, -3.2), yaw_deg=0.0, scale=1.15, min_lod=1, wet=0.45)
    # Monolithic stone stair abutment rising from cliff skirt to support the approach kaidan
    m.ishigaki_skirt(4.6, -2.2, 7.4, 0.4, -6.0, 0.0, batter=0.45, bulge=0.0, seed=103, add_col=False)
    # Approach kaidan flight climbing into the main archive portal at Z=1.6..3.2
    if m.lod == 0:
        m.add_sculta("kaidan_worn", (6.0, -2.2, 0.0), yaw_deg=0.0, scale=1.0, min_lod=0, wet=0.30)
        m.add_sculta("kaidan_worn", (6.0, 0.2, 1.6), yaw_deg=0.0, scale=1.0, min_lod=0, wet=0.25)
    elif m.lod <= 2:
        # Clean stepped stair proxy for mid/far LODs
        for s in range(4):
            m.box("stone", 4.8, -2.2 + s * 1.2, -0.4 + s * 0.8, 7.2, -1.0 + s * 1.2, 0.8 + s * 0.8, wet=0.35)
    # Heavy portal frame on upper stone terrace
    if m.lod <= 1:
        m.box("beam", 4.6, 0.45, 3.2, 7.4, 1.15, 5.8, wet=0.25)
        m.box("iron", 5.0, 0.52, 3.2, 7.0, 0.85, 5.4, wet=0.40)

    # ---- MIDDLE: 3 stepped archive stories (Z = 3.2..12.8 m) ----
    m.set_tier("Middle")
    # Tier 1 (Z = 3.2..6.4 m, 10x10 m)
    m.timber_frame_story(
        1.0, 1.0, 11.0, 11.0, 3.2, STORY, wall_band="plaster", posts_x=5, posts_y=5,
        windows_front=[(2.5, 0.75, 1.2, 1.25, True), (9.5, 0.75, 1.2, 1.25, True)],
        windows_side=[(3.5, 0.75, 1.2, 1.25, False, 1.0), (8.5, 0.75, 1.2, 1.25, True, 1.0),
                      (3.5, 0.75, 1.2, 1.25, True, 11.0), (8.5, 0.75, 1.2, 1.25, False, 11.0)],
        emitter="lantern_jade",
    )
    m.hisashi_awning(0.3, 11.7, 1.0, 6.35, depth=0.95, drop=0.36)
    # Tier 2 (Z = 6.4..9.6 m, 8x8 m) with cantilevered gallery walkway
    m.timber_frame_story(
        2.0, 2.0, 10.0, 10.0, 6.4, STORY, wall_band="plaster", posts_x=4, posts_y=4,
        windows_front=[(3.6, 0.70, 1.1, 1.30, False), (6.0, 0.85, 1.1, 1.35, True), (8.4, 0.70, 1.1, 1.30, False)],
        windows_side=[(4.5, 0.70, 1.1, 1.25, True, 2.0), (7.5, 0.70, 1.1, 1.25, False, 2.0),
                      (4.5, 0.70, 1.1, 1.25, False, 10.0), (7.5, 0.70, 1.1, 1.25, True, 10.0)],
        emitter="lantern_jade",
    )
    m.balcony_walkway(2.0, 10.0, 2.0, 6.45, depth=1.05, brackets=True)
    m.hisashi_awning(1.3, 10.7, 2.0, 9.55, depth=0.95, drop=0.38)
    # Tier 3 (Z = 9.6..12.8 m, 6x6 m)
    m.timber_frame_story(
        3.0, 3.0, 9.0, 9.0, 9.6, STORY, wall_band="siding", posts_x=3, posts_y=3,
        windows_front=[(4.6, 0.70, 1.1, 1.30, True), (7.4, 0.70, 1.1, 1.30, True)],
        windows_side=[(6.0, 0.80, 1.1, 1.30, True, 3.0), (6.0, 0.80, 1.1, 1.30, True, 9.0)],
        emitter="lantern_tallow",
    )
    m.hisashi_awning(2.3, 9.7, 3.0, 12.75, depth=0.90, drop=0.36)
    m.drain_stack(1.05, 1.0, 0.0, 6.4)
    m.drain_stack(10.95, 1.0, 0.0, 6.4)

    # ---- ROOF: Tall Watchtower Lantern Keep + Sweeping Irimoya Kawara Crown (Z = 12.8..22.4 m) ----
    m.set_tier("Roof")
    # Skirt roof bridging Tier 3 -> Watchtower Cupola
    m.kawara_gable_roof(2.8, 2.8, 9.2, 9.2, 12.6, 1.6, eave_x=0.95, eave_y=0.95, hip=True, onigawara=False, add_col=False)
    # Watchtower belfry / archive beacon chamber (Z = 14.0..18.4 m, 4.4x4.4 m)
    m.timber_frame_story(
        3.8, 3.8, 8.2, 8.2, 14.0, 4.4, wall_band="siding", posts_x=3, posts_y=3,
        windows_front=[(6.0, 2.2, 1.4, 1.9, True)],
        windows_side=[(6.0, 2.2, 1.4, 1.9, True, 3.8), (6.0, 2.2, 1.4, 1.9, True, 8.2)],
        emitter="lantern_jade",
    )
    m.balcony_walkway(3.8, 8.2, 3.8, 14.1, depth=0.85, brackets=True)
    # Crown irimoya hip-gable roof rising to 22.4 m
    m.kawara_gable_roof(3.6, 3.6, 8.4, 8.4, 18.4, 3.6, eave_x=1.25, eave_y=1.25, hip=True, onigawara=True)


def build_water_tower_cistern(m: ArchetypeMesh):
    """2. Civic & Utility (8x8 m, 12.8 m tall + 5.0 m battered ishigaki pump-house skirt)."""
    # ---- BASE: Heavy battered stone pump house & cistern vault (Z = -5.0..+3.2 m) ----
    m.set_tier("Base")
    m.ishigaki_skirt(0.0, 0.0, 8.0, 8.0, -5.0, 3.2, batter=0.65, bulge=0.10, seed=201)
    m.add_sculta("vent_grate", (4.0, -0.58, 0.25), yaw_deg=0.0, scale=1.1, min_lod=1, wet=0.55)
    # Wet oil-sheen runoff channels flanking the pump house base
    m.box("drain", -0.2, -0.85, -0.05, 8.2, -0.35, 0.14, wet=0.95)
    if m.lod <= 1:
        # Heavy riveted iron intake & overflow pipes
        m.box("iron", 1.3, -0.42, 0.0, 1.68, 0.05, 6.8, wet=0.75)
        m.box("iron", 6.32, -0.42, 0.0, 6.70, 0.05, 6.8, wet=0.75)

    # ---- MIDDLE: Braced timber trestle + iron-hooped elevated cistern tank (Z = 3.2..9.8 m) ----
    m.set_tier("Middle")
    # 4 corner heavy yakisugi legs + intermediate bracing (Z = 3.2..6.4 m)
    for px in (0.9, 7.1):
        for py in (0.9, 7.1):
            m.box("beam", px - 0.22, py - 0.22, 3.2, px + 0.22, py + 0.22, 9.8, wet=0.35)
    # Trestle deck platform at Z = 6.2 m
    m.box("siding", 0.3, 0.3, 6.0, 7.7, 7.7, 6.32, wet=0.45)
    m.add_col_box("Trestle", 0.3, 0.3, 3.2, 7.7, 7.7, 9.8)
    # Cross-bracing struts
    if m.lod <= 1:
        for z_g in (4.6, 5.9):
            m.box("beam", 0.7, 0.7, z_g, 7.3, 1.05, z_g + 0.24, wet=0.38)
            m.box("beam", 0.7, 6.95, z_g, 7.3, 7.3, z_g + 0.24, wet=0.38)
            m.box("beam", 0.7, 0.7, z_g, 1.05, 7.3, z_g + 0.24, wet=0.38)
            m.box("beam", 6.95, 0.7, z_g, 7.3, 7.3, z_g + 0.24, wet=0.38)
    # 12-sided (LOD0-1) / 8-sided (LOD2-3) elevated stave cistern drum (Z = 6.3..9.6 m, r = 2.65 m)
    segs = 12 if m.lod <= 1 else 8
    r_tank = 2.65
    cx, cy = 4.0, 4.0
    ring_bot = [(cx + r_tank * cos(2 * pi * i / segs), cy + r_tank * sin(2 * pi * i / segs), 6.32) for i in range(segs)]
    ring_top = [(cx + r_tank * cos(2 * pi * i / segs), cy + r_tank * sin(2 * pi * i / segs), 9.65) for i in range(segs)]
    m.prism("siding", [ring_bot, ring_top], wet=0.52, efflor=0.35)
    # Rusted iron tension hoops wrapping the cistern drum
    if m.lod <= 1:
        for zh in (6.65, 7.35, 8.05, 8.75, 9.35):
            rh = r_tank + 0.06
            rb = [(cx + rh * cos(2 * pi * i / segs), cy + rh * sin(2 * pi * i / segs), zh) for i in range(segs)]
            rt = [(cx + rh * cos(2 * pi * i / segs), cy + rh * sin(2 * pi * i / segs), zh + 0.11) for i in range(segs)]
            m.prism("iron", [rb, rt], wet=0.50)
    # Elevated aqueduct intake trough entering from rear (+Y)
    m.box("drain", 3.45, 6.4, 8.6, 4.55, 9.2, 9.15, wet=0.95)
    m.balcony_walkway(0.6, 7.4, 0.6, 6.35, depth=0.95, brackets=True)
    # Sickly sodium maintenance lamp mounted under trestle
    if m.lod <= 1:
        m.box("iron", 3.82, 0.62, 5.35, 4.18, 0.98, 5.75, mat_override="lantern_sodium")

    # ---- ROOF: Pump-head kawara canopy (Z = 9.8..12.8 m) ----
    m.set_tier("Roof")
    m.kawara_gable_roof(0.6, 0.6, 7.4, 7.4, 9.8, 2.7, eave_x=0.85, eave_y=0.85, hip=True, onigawara=True)


def build_covered_market_hall(m: ArchetypeMesh):
    """3. Civic & Utility (12x8 m, 6.4 m tall + 2.0 m stone plinth/drain skirt)."""
    # ---- BASE: Raised stone-flagged plaza plinth with perimeter drainage gutters ----
    m.set_tier("Base")
    m.ishigaki_skirt(0.0, 0.0, 12.0, 8.0, -2.0, 0.40, batter=0.28, bulge=0.0, seed=301)
    # Perimeter dark oil-sheen drainage channels along front & back eaves drip-line
    m.box("drain", -0.1, -0.35, 0.12, 12.1, -0.02, 0.36, wet=0.95)
    m.box("drain", -0.1, 8.02, 0.12, 12.1, 8.35, 0.36, wet=0.95)
    # Interior stone/timber market stall counters (open-sided hall)
    if m.lod <= 1:
        for sx in (1.4, 6.6):
            m.box("stone", sx, 2.2, 0.40, sx + 4.0, 3.4, 1.25, wet=0.42)
            m.box("siding", sx - 0.08, 2.12, 1.25, sx + 4.08, 3.48, 1.38, wet=0.45)
            m.box("stone", sx, 4.8, 0.40, sx + 4.0, 6.0, 1.25, wet=0.42)
            m.box("siding", sx - 0.08, 4.72, 1.25, sx + 4.08, 6.08, 1.38, wet=0.45)

    # ---- MIDDLE: Open-sided timber truss structure (Z = 0.4..3.8 m) ----
    m.set_tier("Middle")
    m.add_col_box("Posts_Front", 0.2, 0.2, 0.4, 11.8, 0.8, 3.8)
    m.add_col_box("Posts_Back", 0.2, 7.2, 0.4, 11.8, 7.8, 3.8)
    post_xs = (0.5, 4.17, 7.83, 11.5)
    post_ys = (0.5, 7.5)
    for px in post_xs:
        for py in post_ys:
            # Stone plinth shoe + heavy salt-bleached post + iron strap collar
            m.box("stone", px - 0.28, py - 0.28, 0.40, px + 0.28, py + 0.28, 0.72, wet=0.48)
            m.box("beam", px - 0.18, py - 0.18, 0.72, px + 0.18, py + 0.18, 3.85, wet=0.22)
            if m.lod == 0:
                m.box("iron", px - 0.21, py - 0.21, 0.72, px + 0.21, py + 0.21, 0.96, wet=0.40)
                m.box("iron", px - 0.21, py - 0.21, 3.48, px + 0.21, py + 0.21, 3.74, wet=0.35)
    # Longitudinal eave plates & transverse king-post tie beams
    m.box("beam", 0.2, 0.34, 3.55, 11.8, 0.66, 3.90, wet=0.24)
    m.box("beam", 0.2, 7.34, 3.55, 11.8, 7.66, 3.90, wet=0.24)
    for px in post_xs:
        m.box("beam", px - 0.15, 0.34, 3.55, px + 0.15, 7.66, 3.88, wet=0.22)
        if m.lod <= 1:
            # King post + hanging cold-sodium market lantern beneath center of truss
            m.box("beam", px - 0.12, 3.88, 3.88, px + 0.12, 4.12, 5.20)
            m.box("iron", px - 0.18, 3.82, 2.75, px + 0.18, 4.18, 3.25, mat_override="lantern_sodium")
    # Short weathered timber knee walls at gable ends for wind shelter
    if m.lod <= 2:
        m.box("siding", 0.35, 1.5, 0.40, 0.65, 6.5, 1.95, wet=0.35)
        m.box("siding", 11.35, 1.5, 0.40, 11.65, 6.5, 1.95, wet=0.35)

    # ---- ROOF: Deep-eaved kawara gable roof with raised clerestory monitor vent ----
    m.set_tier("Roof")
    m.kawara_gable_roof(0.2, 0.2, 11.8, 7.8, 3.80, 2.10, eave_x=0.85, eave_y=1.10, hip=False, onigawara=True)
    # Raised clerestory smoke/rain vent monitor along central ridge
    if m.lod <= 2:
        m.box("koshi", 2.2, 3.35, 5.45, 9.8, 4.65, 6.05, ao=0.78)
        m.kawara_gable_roof(2.2, 3.35, 9.8, 4.65, 6.02, 0.58, eave_x=0.35, eave_y=0.40, onigawara=False, add_col=False)


def build_cliffside_hoist_depot(m: ArchetypeMesh):
    """4. Civic & Utility (10x8 m, 12.8 m tall + 6.0 m ishigaki cliff skirt + twin Sculta cranes)."""
    # ---- BASE: Heavy ishigaki cliff skirt + wide arched transit loading bay ----
    m.set_tier("Base")
    m.ishigaki_skirt(0.0, 0.0, 10.0, 8.0, -6.0, 0.0, batter=0.72, bulge=0.11, seed=401)
    m.add_sculta("vent_grate", (5.0, -0.68, -3.4), yaw_deg=0.0, scale=1.2, min_lod=1, wet=0.50)
    # Ground floor transit bay (Z = 0.0..3.6 m): 3 thick stone piers framing TWO 3.4 m transit arches
    m.box("stone", 0.0, 0.0, 0.0, 1.1, 8.0, 3.6, subdiv_z=True, wet=0.38)
    m.box("stone", 4.45, 0.0, 0.0, 5.55, 8.0, 3.6, subdiv_z=True, wet=0.38)
    m.box("stone", 8.9, 0.0, 0.0, 10.0, 8.0, 3.6, subdiv_z=True, wet=0.38)
    m.box("stone", 0.0, 6.8, 0.0, 10.0, 8.0, 3.6, subdiv_z=True, wet=0.38)  # Back stone retaining wall
    # Heavy beam lintels across both transit bays
    m.box("beam", 0.0, -0.10, 3.05, 10.0, 1.2, 3.62, wet=0.30)
    m.add_col_box("GroundBay", 0.0, 0.0, 0.0, 10.0, 8.0, 3.6)
    # Recessed sickly sodium loading bay interior lamps + drainage trough across bay threshold
    m.box("drain", 0.0, -0.30, -0.04, 10.0, 0.02, 0.12, wet=0.95)
    if m.lod <= 1:
        m.box("iron", 2.55, 1.1, 2.55, 3.05, 1.45, 2.95, mat_override="lantern_sodium")
        m.box("iron", 6.95, 1.1, 2.55, 7.45, 1.45, 2.95, mat_override="lantern_sodium")
        # Heavy stone wheel-guard bollards at pier toes
        for bx in (1.15, 4.40, 5.60, 8.85):
            m.box("stone", bx - 0.18, -0.25, 0.0, bx + 0.18, 0.18, 0.85, wet=0.55)

    # ---- MIDDLE: 2 cargo-loft stories + catwalk + twin Sculta hoist cranes ----
    m.set_tier("Middle")
    m.timber_frame_story(
        0.0, 0.0, 10.0, 8.0, 3.6, 3.0, wall_band="siding", posts_x=5, posts_y=4,
        windows_front=[(2.8, 1.7, 0.35, 2.1, False), (7.2, 1.7, 0.35, 2.1, False)],
        windows_side=[(3.5, 1.1, 1.1, 1.1, True, 0.0), (5.5, 1.1, 1.1, 1.1, False, 10.0)],
        emitter="lantern_sodium",
    )
    m.timber_frame_story(
        0.0, 0.0, 10.0, 8.0, 6.6, 3.0, wall_band="siding", posts_x=5, posts_y=4,
        windows_front=[(2.8, 1.8, 0.25, 2.2, True), (7.2, 1.8, 0.25, 2.2, True)],
        emitter="lantern_sodium",
    )
    m.balcony_walkway(0.0, 10.0, 0.0, 3.65, depth=1.25, brackets=True)
    # Twin Sculta heavy timber-and-iron cliffside hoist cranes projecting over the drop!
    m.add_sculta("hoist_crane", (2.8, -0.35, 6.65), yaw_deg=0.0, scale=1.0, min_lod=1, wet=0.35)
    m.add_sculta("hoist_crane", (7.2, -0.35, 6.65), yaw_deg=0.0, scale=1.0, min_lod=1, wet=0.35)
    m.drain_stack(0.15, 0.0, 0.0, 9.6)
    m.drain_stack(9.85, 0.0, 0.0, 9.6)

    # ---- ROOF: Heavy asymmetrical industrial kawara roof sheltering the hoist jibs ----
    m.set_tier("Roof")
    m.kawara_gable_roof(0.0, 0.0, 10.0, 8.0, 9.6, 3.0, eave_x=0.75, eave_y=1.35, hip=False, onigawara=True)


def build_machiya_shopfront(m: ArchetypeMesh):
    """5. Commercial & Industrial (4x8 m, 6.4 m tall — seamless 4.0 m side-by-side X-snap)."""
    # ---- BASE: Low stone curb + recessed koshi commercial storefront ----
    m.set_tier("Base")
    m.ishigaki_skirt(0.0, 0.0, 4.0, 8.0, -1.2, 0.24, batter=0.0, bulge=0.0, open_sides=("front", "back"), seed=501)
    m.box("drain", 0.0, -0.32, -0.02, 4.0, -0.02, 0.14, wet=0.95)
    m.timber_frame_story(
        0.0, 0.0, 4.0, 8.0, 0.24, 2.96, wall_band="siding", posts_x=3, posts_y=4,
        front_koshi=True, emitter="lantern_sodium",
    )

    # ---- MIDDLE: 2nd-story living quarters in damp plaster + mushiko-mado window ----
    m.set_tier("Middle")
    m.timber_frame_story(
        0.0, 0.0, 4.0, 8.0, 3.2, 2.1, wall_band="plaster", posts_x=3, posts_y=4,
        windows_front=[(2.0, 1.9, 0.55, 1.05, True)],
        emitter="lantern_tallow",
    )
    m.drain_stack(0.14, 0.0, 0.0, 5.3)

    # ---- ROOF: Street-parallel kawara gable with FLUSH X=0 / X=4.0 edges for seamless row snap! ----
    m.set_tier("Roof")
    m.kawara_gable_roof(0.0, 0.0, 4.0, 8.0, 5.25, 1.15, eave_x=0.0, eave_y=0.78, ridge_axis="x", onigawara=False)


def build_warehouse_granary(m: ArchetypeMesh):
    """6. Commercial & Industrial (8x6 m, 9.6 m tall + 4.0 m stone plinth skirt — Kura)."""
    # ---- BASE: Heavy battered ishigaki plinth + iron-plated cargo vault doors ----
    m.set_tier("Base")
    m.ishigaki_skirt(0.0, 0.0, 8.0, 6.0, -4.0, 0.80, batter=0.48, bulge=0.06, seed=601)
    # Heavy dressed stone surround framing recessed riveted iron vault double doors
    m.box("stone", 2.45, -0.30, 0.80, 2.82, 0.15, 3.45, wet=0.35)
    m.box("stone", 5.18, -0.30, 0.80, 5.55, 0.15, 3.45, wet=0.35)
    m.box("stone", 2.40, -0.34, 3.18, 5.60, 0.18, 3.55, wet=0.35)
    m.box("iron", 2.80, -0.18, 0.82, 5.20, 0.08, 3.18, wet=0.45)
    if m.lod == 0:
        # Heavy forged iron strap hinges + vertical center seam & locking bar across cargo doors
        m.box("beam", 3.96, -0.22, 0.82, 4.04, -0.16, 3.18, wet=0.45)
        for hz in (1.35, 2.05, 2.75):
            m.box("iron", 2.76, -0.23, hz, 5.24, -0.16, hz + 0.12, wet=0.45)
        m.box("stone", 2.4, -0.78, 0.0, 5.6, -0.15, 0.82, wet=0.48)  # Loading stoop

    # ---- MIDDLE: Thick monumental fireproof damp-plaster Kura walls (Z = 0.8..6.8 m) ----
    m.set_tier("Middle")
    m.timber_frame_story(
        0.0, 0.0, 8.0, 6.0, 0.8, 3.0, wall_band="plaster", posts_x=2, posts_y=2,
        windows_side=[(3.0, 0.78, 1.6, 0.82, False, 0.0), (3.0, 0.78, 1.6, 0.82, False, 8.0)],
        emitter="lantern_tallow",
    )
    m.timber_frame_story(
        0.0, 0.0, 8.0, 6.0, 3.8, 3.0, wall_band="plaster", posts_x=2, posts_y=2,
        windows_front=[(1.8, 0.72, 1.25, 0.85, False), (4.0, 0.72, 1.25, 0.85, True), (6.2, 0.72, 1.25, 0.85, False)],
        windows_side=[(3.0, 0.78, 1.25, 0.85, True, 0.0), (3.0, 0.78, 1.25, 0.85, False, 8.0)],
        emitter="lantern_tallow",
    )
    # Thick plastered fire-break udatsu corner pilasters (leaving side windows unobstructed!)
    if m.lod <= 1:
        for uy in (-0.12, 5.68):
            m.box("plaster", -0.16, uy, 0.80, 0.12, uy + 0.44, 6.95, efflor=0.35, wet=0.25)
            m.box("plaster", 7.88, uy, 0.80, 8.16, uy + 0.44, 6.95, efflor=0.35, wet=0.25)

    # ---- ROOF: Massive deep-eaved kawara gable roof with onigawara caps ----
    m.set_tier("Roof")
    m.kawara_gable_roof(0.0, 0.0, 8.0, 6.0, 6.8, 2.5, eave_x=0.85, eave_y=0.95, hip=False, onigawara=True)


def build_narrow_row_house(m: ArchetypeMesh):
    """7. Residential Flat-Lot (4x6 m, 6.4 m tall — seamless 4.0 m side-by-side snapping)."""
    # ---- BASE: Clean 4.0 m wide ground bay + stone drip apron + privacy koshi ----
    m.set_tier("Base")
    m.ishigaki_skirt(0.0, 0.0, 4.0, 6.0, -1.2, 0.22, batter=0.0, bulge=0.0, open_sides=("front", "back"), seed=701)
    m.box("drain", 0.0, -0.26, -0.02, 4.0, -0.02, 0.12, wet=0.92)
    m.timber_frame_story(
        0.0, 0.0, 4.0, 6.0, 0.22, 2.98, wall_band="siding", posts_x=3, posts_y=3,
        windows_front=[(1.25, 1.25, 0.65, 1.65, False), (3.05, 0.95, 0.15, 2.15, True)],
        emitter="lantern_tallow",
    )
    m.hisashi_awning(0.0, 4.0, 0.0, 2.90, depth=0.65, drop=0.24)

    # ---- MIDDLE: 2nd story in salt-bleached weathered siding ----
    m.set_tier("Middle")
    m.timber_frame_story(
        0.0, 0.0, 4.0, 6.0, 3.2, 2.05, wall_band="siding", posts_x=3, posts_y=3,
        windows_front=[(2.0, 1.75, 0.55, 1.05, True)],
        emitter="lantern_tallow",
    )
    m.drain_stack(3.86, 0.0, 0.0, 5.25)

    # ---- ROOF: Flush party-wall X=0..4.0 kawara gable roof for zero-gap row snapping! ----
    m.set_tier("Roof")
    m.kawara_gable_roof(0.0, 0.0, 4.0, 6.0, 5.20, 1.20, eave_x=0.0, eave_y=0.65, ridge_axis="x", onigawara=False)


def build_dense_tenement_block(m: ArchetypeMesh):
    """8. Residential Flat-Lot (8x6 m, 12.8 m tall — 4 stories, exterior walkways & clotheslines)."""
    # ---- BASE: Damp stone base + central recessed 2.0 m alley passage ----
    m.set_tier("Base")
    m.ishigaki_skirt(0.0, 0.0, 8.0, 6.0, -1.6, 0.25, batter=0.0, bulge=0.0, open_sides=("front", "back"), seed=801)
    # Left & right ground tenement wings flanking central recessed alley passage (X=3.0..5.0)
    m.timber_frame_story(
        0.0, 0.0, 3.0, 6.0, 0.25, 2.95, wall_band="stone", posts_x=2, posts_y=3,
        windows_front=[(1.5, 1.35, 0.75, 1.35, True)], emitter="lantern_tallow",
    )
    m.timber_frame_story(
        5.0, 0.0, 8.0, 6.0, 0.25, 2.95, wall_band="stone", posts_x=2, posts_y=3,
        windows_front=[(6.5, 1.35, 0.75, 1.35, False)], emitter="lantern_tallow",
    )
    # Alleyway ceiling slab & cold jade alley lantern
    m.box("beam", 3.0, 0.0, 2.85, 5.0, 6.0, 3.20, wet=0.45)
    m.box("drain", 3.6, -0.1, 0.12, 4.4, 6.0, 0.26, wet=0.95)
    if m.lod <= 1:
        m.box("iron", 3.85, 0.45, 2.38, 4.15, 0.75, 2.82, mat_override="lantern_jade")

    # ---- MIDDLE: 3 stacked residential stories + cantilevered exterior walkways & clotheslines ----
    m.set_tier("Middle")
    for fl, z0, wb, emit, cloth in (
        (1, 3.2, "siding", "lantern_tallow", True),
        (2, 6.4, "plaster", "lantern_jade", True),
        (3, 9.6, "siding", "lantern_tallow", False),
    ):
        h = 3.2 if fl < 3 else 1.75
        m.timber_frame_story(
            0.0, 0.0, 8.0, 6.0, z0, h, wall_band=wb, posts_x=5, posts_y=3,
            windows_front=[(1.5, 1.15, 0.55, min(1.35, h - 0.8), fl % 2 == 1),
                           (4.0, 1.15, 0.55, min(1.35, h - 0.8), fl == 2),
                           (6.5, 1.15, 0.55, min(1.35, h - 0.8), fl != 2)],
            emitter=emit,
        )
        if fl in (1, 2):
            m.balcony_walkway(0.0, 8.0, 0.0, z0 + 0.05, depth=1.05, brackets=True, clothesline=cloth)
    m.drain_stack(0.16, 0.0, 0.0, 11.3)
    m.drain_stack(7.84, 0.0, 0.0, 11.3)

    # ---- ROOF: Flush X-snap tenement kawara roof + rooftop vent monitor ----
    m.set_tier("Roof")
    m.kawara_gable_roof(0.0, 0.0, 8.0, 6.0, 11.30, 1.45, eave_x=0.0, eave_y=0.72, ridge_axis="x", onigawara=False)
    if m.lod <= 1:
        m.box("siding", 2.6, 2.2, 12.1, 5.4, 3.8, 13.0, wet=0.40)
        m.kawara_gable_roof(2.6, 2.2, 5.4, 3.8, 12.95, 0.45, eave_x=0.25, eave_y=0.25, onigawara=False, add_col=False)


def build_courtyard_house(m: ArchetypeMesh):
    """9. Residential Flat-Lot (10x10 m, 6.4 m tall — walled compound with inner alley gate)."""
    # ---- BASE: Perimeter damp-plaster compound wall + courtyard paving + alley gate ----
    m.set_tier("Base")
    m.ishigaki_skirt(0.0, 0.0, 10.0, 10.0, -1.6, 0.20, batter=0.22, bulge=0.0, seed=901)
    # Central stone drainage basin inside courtyard
    m.box("drain", 2.2, 2.2, 0.14, 3.8, 3.8, 0.24, wet=0.95)
    # Front compound wall with recessed 2.2 m inner alley gate (X = 1.8..4.0)
    m.box("plaster", 0.0, 0.0, 0.20, 1.8, 0.45, 2.65, subdiv_z=True, efflor=0.30)
    m.box("plaster", 4.0, 0.0, 0.20, 10.0, 0.45, 2.65, subdiv_z=True, efflor=0.30)
    # Left & back perimeter wall segments
    m.box("plaster", 0.0, 0.45, 0.20, 0.45, 5.6, 2.65, subdiv_z=True, efflor=0.30)
    # Wall tiled coping caps
    m.kawara_gable_roof(0.0, 0.0, 1.8, 0.45, 2.65, 0.35, eave_x=0.05, eave_y=0.20, onigawara=False, add_col=False)
    m.kawara_gable_roof(4.0, 0.0, 10.0, 0.45, 2.65, 0.35, eave_x=0.05, eave_y=0.20, onigawara=False, add_col=False)
    m.kawara_gable_roof(0.0, 0.45, 0.45, 5.6, 2.65, 0.35, eave_x=0.20, eave_y=0.05, ridge_axis="y", onigawara=False, add_col=False)
    # Nagayamon inner alley timber gate frame & overhanging gate roof
    m.box("beam", 1.72, -0.05, 0.20, 2.02, 0.55, 3.05, wet=0.30)
    m.box("beam", 3.78, -0.05, 0.20, 4.08, 0.55, 3.05, wet=0.30)
    m.box("beam", 1.65, -0.08, 2.75, 4.15, 0.58, 3.10, wet=0.25)
    m.kawara_gable_roof(1.70, -0.10, 4.10, 0.65, 3.10, 0.65, eave_x=0.35, eave_y=0.45, onigawara=True, add_col=False)
    if m.lod <= 1:
        m.box("iron", 1.50, -0.22, 2.15, 1.78, -0.02, 2.58, mat_override="lantern_jade")
    m.add_col_box("FrontWall", 0.0, 0.0, 0.2, 10.0, 0.5, 2.8)
    m.add_col_box("LeftWall", 0.0, 0.0, 0.2, 0.5, 5.6, 2.8)

    # ---- MIDDLE: L-shaped 2-story residential wings wrapping the courtyard ----
    m.set_tier("Middle")
    # Main rear wing (X = 0..10, Y = 5.6..10.0, Z = 0.2..5.2 m)
    m.timber_frame_story(
        0.0, 5.6, 10.0, 10.0, 0.2, 2.8, wall_band="siding", posts_x=5, posts_y=3,
        windows_front=[(2.2, 1.6, 0.35, 1.9, False), (5.0, 1.8, 0.35, 1.9, True), (7.8, 1.4, 0.35, 1.9, False)],
        emitter="lantern_tallow",
    )
    m.timber_frame_story(
        0.0, 5.6, 10.0, 10.0, 3.0, 2.2, wall_band="plaster", posts_x=5, posts_y=3,
        windows_front=[(2.5, 1.3, 0.55, 1.05, False), (5.5, 1.5, 0.55, 1.05, True), (8.2, 1.2, 0.55, 1.05, False)],
        emitter="lantern_tallow",
    )
    # Engawa covered veranda along rear wing facing courtyard
    m.box("siding", 0.4, 4.65, 0.20, 6.0, 5.6, 0.55, wet=0.42)
    m.hisashi_awning(0.4, 6.2, 5.6, 2.95, depth=1.05, drop=0.35)
    # Right wing (X = 6.0..10.0, Y = 0.45..5.6, Z = 0.2..5.0 m)
    m.timber_frame_story(
        6.0, 0.45, 10.0, 5.6, 0.2, 2.8, wall_band="plaster", posts_x=2, posts_y=3,
        windows_side=[(3.0, 1.5, 0.45, 1.75, True, 6.0)], emitter="lantern_tallow",
    )
    m.timber_frame_story(
        6.0, 0.45, 10.0, 5.6, 3.0, 2.0, wall_band="siding", posts_x=2, posts_y=3,
        windows_side=[(3.0, 1.3, 0.45, 1.05, False, 6.0)], emitter="lantern_tallow",
    )

    # ---- ROOF: Connected L-shaped kawara roofs ----
    m.set_tier("Roof")
    m.kawara_gable_roof(0.0, 5.6, 10.0, 10.0, 5.2, 1.45, eave_x=0.65, eave_y=0.72, hip=True, onigawara=True)
    m.kawara_gable_roof(6.0, 0.45, 10.0, 5.8, 5.0, 1.25, eave_x=0.60, eave_y=0.55, ridge_axis="y", onigawara=True)


def build_vertical_slope_house(m: ArchetypeMesh):
    """10. Residential Slope-Adapted (6x6 m, 9.6 m tall + 6.0 m deep ishigaki skirt + cantilever 3rd floor)."""
    # ---- BASE: 6.0 m deep battered ishigaki basement skirt (Z = -6.0..0.0 m) with cellar & vent ----
    m.set_tier("Base")
    m.ishigaki_skirt(0.0, 0.0, 6.0, 6.0, -6.0, 0.0, batter=0.68, bulge=0.11, seed=1001)
    # Recessed cellar timber door in upper basement skirt + glowing phosphor undercroft vent grate!
    if m.lod <= 1:
        m.box("beam", 1.15, -0.32, -2.35, 2.45, 0.18, -0.15, wet=0.55)
        m.box("siding", 1.32, -0.22, -2.30, 2.28, 0.14, -0.25, wet=0.62)
        m.box("iron", 1.30, -0.25, -1.80, 2.30, -0.18, -1.70, wet=0.50)
        m.box("iron", 1.30, -0.25, -0.80, 2.30, -0.18, -0.70, wet=0.50)
    m.add_sculta("vent_grate", (4.35, -0.62, -2.85), yaw_deg=0.0, scale=0.92, min_lod=1, wet=0.55)

    # ---- MIDDLE: Main living story (Z=0..3.2) + cantilevered 3rd story (Z=3.2..6.4, overhang -0.85 m) ----
    m.set_tier("Middle")
    m.timber_frame_story(
        0.0, 0.0, 6.0, 6.0, 0.0, STORY, wall_band="siding", posts_x=4, posts_y=4,
        windows_front=[(1.8, 1.35, 0.85, 1.35, True), (4.4, 1.15, 0.85, 1.35, False)],
        windows_side=[(3.0, 1.20, 0.85, 1.30, False, 0.0), (3.0, 1.20, 0.85, 1.30, True, 6.0)],
        emitter="lantern_tallow",
    )
    # Cantilevered upper story overhanging +0.85 m toward -Y on 4 Sculta warped timber brackets!
    for bx in (0.45, 2.15, 3.85, 5.55):
        m.add_sculta("bracket_beam", (bx, 0.0, 2.72), yaw_deg=0.0, scale=(0.95, 0.85, 0.95), min_lod=1, wet=0.35)
    m.timber_frame_story(
        0.0, -0.85, 6.0, 6.0, 3.2, STORY, wall_band="plaster", posts_x=4, posts_y=4,
        windows_front=[(1.8, 1.45, 0.75, 1.40, False), (4.2, 1.45, 0.75, 1.40, True)],
        windows_side=[(2.6, 1.15, 0.80, 1.25, True, 0.0), (2.6, 1.15, 0.80, 1.25, False, 6.0)],
        emitter="lantern_jade",
    )
    # Narrow overhanging balcony cantilevered ahead of 3rd story
    m.balcony_walkway(0.2, 5.8, -0.85, 3.25, depth=0.82, brackets=True)
    m.drain_stack(0.15, 0.0, -3.5, 6.4)

    # ---- ROOF: Steep kawara hip-gable roof (Z = 6.4..9.6 m) ----
    m.set_tier("Roof")
    m.kawara_gable_roof(0.0, -0.85, 6.0, 6.0, 6.4, 2.8, eave_x=0.72, eave_y=0.85, hip=True, onigawara=True)


def build_stepped_duplex(m: ArchetypeMesh):
    """11. Residential Slope-Adapted (8x8 m, 9.6 m tall + 6.0 m stepped skirt straddling a kaidan alley)."""
    # ---- BASE: Split-level deep ishigaki skirts flanking a stepped Sculta kaidan alley ----
    m.set_tier("Base")
    # Lower-left wing skirt (Z = -6.0..0.0 m)
    m.ishigaki_skirt(0.0, 0.0, 3.0, 6.4, -6.0, 0.0, batter=0.55, bulge=0.08, seed=1101)
    # Upper-right wing skirt stepping up +1.6 m (Z = -6.0..+1.6 m)
    m.ishigaki_skirt(5.0, 1.6, 8.0, 8.0, -6.0, 1.6, batter=0.58, bulge=0.09, seed=1102)
    # Central stepped kaidan alley climbing between the duplex halves (2 flights -> +3.2 m climb!)
    if m.lod == 0:
        m.add_sculta("kaidan_worn", (4.0, 0.2, 0.0), yaw_deg=0.0, scale=(0.82, 1.0, 1.0), min_lod=0, wet=0.45)
        m.add_sculta("kaidan_worn", (4.0, 2.6, 1.6), yaw_deg=0.0, scale=(0.82, 1.0, 1.0), min_lod=0, wet=0.40)
    elif m.lod <= 2:
        for s in range(4):
            m.box("stone", 2.95, 0.2 + s * 1.2, -0.3 + s * 0.8, 5.05, 1.4 + s * 1.2, 0.8 + s * 0.8, wet=0.42)
    # Sloped stone retaining bed under the kaidan alley down to Z = -6.0 m so zero floating corners!
    m.ishigaki_skirt(2.8, 0.2, 5.2, 8.0, -6.0, 0.0, batter=0.40, bulge=0.0, open_sides=("front", "back"), seed=1103)
    m.add_sculta("vent_grate", (1.5, -0.56, -2.6), yaw_deg=0.0, scale=0.85, min_lod=1, wet=0.50)

    # ---- MIDDLE: Interlocked lower unit + upper unit + covered sky-bridge across alley ----
    m.set_tier("Middle")
    # Lower unit (X = 0..3.0, Y = 0..6.4, Z = 0.0..5.4 m)
    m.timber_frame_story(
        0.0, 0.0, 3.0, 6.4, 0.0, 2.8, wall_band="siding", posts_x=2, posts_y=4,
        windows_front=[(1.5, 1.35, 0.75, 1.30, True)], emitter="lantern_tallow",
    )
    m.timber_frame_story(
        0.0, 0.0, 3.0, 6.4, 2.8, 2.6, wall_band="plaster", posts_x=2, posts_y=4,
        windows_front=[(1.5, 1.40, 0.65, 1.25, False)], emitter="lantern_tallow",
    )
    # Upper unit stepped +1.6 m higher (X = 5.0..8.0, Y = 1.6..8.0, Z = 1.6..7.2 m)
    m.timber_frame_story(
        5.0, 1.6, 8.0, 8.0, 1.6, 2.8, wall_band="siding", posts_x=2, posts_y=4,
        windows_front=[(6.5, 1.35, 0.75, 1.30, False)], emitter="lantern_tallow",
    )
    m.timber_frame_story(
        5.0, 1.6, 8.0, 8.0, 4.4, 2.8, wall_band="plaster", posts_x=2, posts_y=4,
        windows_front=[(6.5, 1.40, 0.65, 1.25, True)], emitter="lantern_jade",
    )
    # Covered timber sky-bridge connecting both units over the kaidan alley (Z = 4.2..6.5 m)
    m.box("siding", 2.9, 3.2, 4.2, 5.1, 6.2, 6.5, subdiv_z=True, wet=0.35)
    m.add_col_box("Bridge", 2.9, 3.2, 4.2, 5.1, 6.2, 6.5)
    if m.lod <= 1:
        m.box("iron", 3.85, 3.35, 3.72, 4.15, 3.65, 4.16, mat_override="lantern_sodium")

    # ---- ROOF: Cascading twin stepped kawara gable roofs echoing the slope ----
    m.set_tier("Roof")
    m.kawara_gable_roof(0.0, 0.0, 3.0, 6.4, 5.4, 1.35, eave_x=0.55, eave_y=0.65, ridge_axis="y", onigawara=True)
    m.kawara_gable_roof(5.0, 1.6, 8.0, 8.0, 7.2, 1.65, eave_x=0.55, eave_y=0.65, ridge_axis="y", onigawara=True)
    m.kawara_gable_roof(2.9, 3.2, 5.1, 6.2, 6.5, 0.75, eave_x=0.20, eave_y=0.45, ridge_axis="x", onigawara=False, add_col=False)


def build_cliff_stilt_house(m: ArchetypeMesh):
    """12. Residential Slope-Adapted (6x6 m, 9.6 m tall + 6.0 m ishigaki anchor & Hongyadong stilts)."""
    # ---- BASE: Rear 6.0 m ishigaki cliff anchor + cantilevered charred timber stilt bracing ----
    m.set_tier("Base")
    # Rear half solidly anchored into battered ishigaki cliff masonry (Y = 2.6..6.0 m, Z = -6.0..0.0 m)
    m.ishigaki_skirt(0.0, 2.6, 6.0, 6.0, -6.0, 0.0, batter=0.60, bulge=0.09, seed=1201)
    m.add_sculta("vent_grate", (3.0, 2.25, -2.5), yaw_deg=0.0, scale=0.95, min_lod=1, wet=0.55)
    # Front half supported by Hongyadong-style heavy cross-braced yakisugi timber stilts down to Z = -6.0 m!
    stilt_xs = (0.35, 3.0, 5.65)
    stilt_ys = (0.35, 2.15)
    for sx in stilt_xs:
        for sy in stilt_ys:
            m.box("beam", sx - 0.17, sy - 0.17, -6.0, sx + 0.17, sy + 0.17, 0.0, wet=0.55)
            # Stone footing block at deep cliff toe + rusted iron bolt collar
            m.box("stone", sx - 0.28, sy - 0.28, -6.0, sx + 0.28, sy + 0.28, -5.3, wet=0.65)
            if m.lod == 0:
                for zb in (-4.8, -2.8, -0.8):
                    m.box("iron", sx - 0.20, sy - 0.20, zb, sx + 0.20, sy + 0.20, zb + 0.22, wet=0.50)
    # Horizontal timber ledger ties & cross-bracing across the stilt undercarriage
    for zl in (-4.6, -2.4, -0.35):
        m.box("beam", 0.15, 0.22, zl, 5.85, 0.48, zl + 0.24, wet=0.45)
        for sx in stilt_xs:
            m.box("beam", sx - 0.13, 0.25, zl, sx + 0.13, 2.85, zl + 0.24, wet=0.45)
    # Diagonal cliff-thrust knee braces bolted from ishigaki wall out to front stilts!
    if m.lod <= 1:
        for sx in stilt_xs:
            for z_top in (-0.35, -2.4):
                # Diagonal strut from rear wall (Y=2.6, Z=z_top-1.9) up to front stilt (Y=0.35, Z=z_top)
                p0 = (sx - 0.10, 2.65, z_top - 1.95)
                p1 = (sx + 0.10, 2.65, z_top - 1.95)
                p2 = (sx + 0.10, 0.35, z_top)
                p3 = (sx - 0.10, 0.35, z_top)
                # Build thick slanted beam prism
                r0 = [(sx - 0.10, 2.65, z_top - 2.05), (sx + 0.10, 2.65, z_top - 2.05),
                      (sx + 0.10, 2.65, z_top - 1.82), (sx - 0.10, 2.65, z_top - 1.82)]
                r1 = [(sx - 0.10, 0.35, z_top - 0.15), (sx + 0.10, 0.35, z_top - 0.15),
                      (sx + 0.10, 0.35, z_top + 0.08), (sx - 0.10, 0.35, z_top + 0.08)]
                m.prism("beam", [r0, r1], wet=0.48)
    m.add_col_box("StiltFrame", 0.0, 0.0, -6.0, 6.0, 2.6, 0.0)

    # ---- MIDDLE: Two stacked cliff-clinging timber living stories + gallery ----
    m.set_tier("Middle")
    m.timber_frame_story(
        0.0, 0.0, 6.0, 6.0, 0.0, STORY, wall_band="siding", posts_x=4, posts_y=4,
        windows_front=[(1.7, 1.35, 0.75, 1.40, True), (4.3, 1.35, 0.75, 1.40, False)],
        windows_side=[(3.0, 1.25, 0.80, 1.30, False, 0.0), (3.0, 1.25, 0.80, 1.30, True, 6.0)],
        emitter="lantern_jade",
    )
    m.timber_frame_story(
        0.0, 0.0, 6.0, 6.0, 3.2, STORY, wall_band="plaster", posts_x=4, posts_y=4,
        windows_front=[(1.7, 1.45, 0.75, 1.40, False), (4.3, 1.45, 0.75, 1.40, True)],
        emitter="lantern_tallow",
    )
    m.balcony_walkway(0.0, 6.0, 0.0, 3.25, depth=1.05, brackets=True)
    m.drain_stack(5.85, 0.0, -5.5, 6.4)

    # ---- ROOF: Deep-eaved storm-braced kawara hip-gable roof ----
    m.set_tier("Roof")
    m.kawara_gable_roof(0.0, 0.0, 6.0, 6.0, 6.4, 2.8, eave_x=0.78, eave_y=0.90, hip=True, onigawara=True)


# Complete 12-Archetype Vertical Slice Roster (matching Production Brief Section 4 1:1!)
ROSTER = [
    ("civic_archive_keep",   "trim_plaster",  "Hero Landmark",              (12, 12, 22.4), -6.0, build_civic_archive_keep),
    ("water_tower_cistern",  "trim_charred",  "Civic & Utility",            (8, 8, 12.8),   -5.0, build_water_tower_cistern),
    ("covered_market_hall",  "trim_bleached", "Civic & Utility",            (12, 8, 6.4),   -2.0, build_covered_market_hall),
    ("cliffside_hoist_depot","trim_repaired", "Civic & Utility",            (10, 8, 12.8),  -6.0, build_cliffside_hoist_depot),
    ("machiya_shopfront",    "trim_charred",  "Commercial & Industrial",    (4, 8, 6.4),    -1.2, build_machiya_shopfront),
    ("warehouse_granary",    "trim_plaster",  "Commercial & Industrial",    (8, 6, 9.6),    -4.0, build_warehouse_granary),
    ("narrow_row_house",     "trim_bleached", "Residential — Flat-Lot",     (4, 6, 6.4),    -1.2, build_narrow_row_house),
    ("dense_tenement_block", "trim_repaired", "Residential — Flat-Lot",     (8, 6, 12.8),   -1.6, build_dense_tenement_block),
    ("courtyard_house",      "trim_plaster",  "Residential — Flat-Lot",     (10, 10, 6.4),  -1.6, build_courtyard_house),
    ("vertical_slope_house", "trim_charred",  "Residential — Slope-Adapted",(6, 6, 9.6),    -6.0, build_vertical_slope_house),
    ("stepped_duplex",       "trim_bleached", "Residential — Slope-Adapted",(8, 8, 9.6),    -6.0, build_stepped_duplex),
    ("cliff_stilt_house",    "trim_charred",  "Residential — Slope-Adapted",(6, 6, 9.6),    -6.0, build_cliff_stilt_house),
]

SCULTA_PROPS = [
    ("ishigaki_bulge", "trim_charred"),
    ("onigawara",      "trim_charred"),
    ("joyato_dread",   "trim_bleached"),
    ("dohyo_eroded",   "trim_bleached"),
    ("kaidan_worn",    "trim_charred"),
    ("bracket_beam",   "trim_charred"),
    ("vent_grate",     "trim_plaster"),
    ("hoist_crane",    "trim_repaired"),
]


def export_sculta_props(selected=None):
    stats = {}
    for name, variant in SCULTA_PROPS:
        if selected and name not in selected:
            continue
        m = ArchetypeMesh(name, variant=variant, lod=0)
        m.set_tier("Hero")
        m.add_sculta(name, (0.0, 0.0, 0.0), yaw_deg=0.0, scale=1.0, min_lod=0, wet=0.25)
        tris = m.write(KIT)
        stats[name] = {"tris": tris, "variant": variant}
        print(f"  prop {name:20s}  {tris:6d} tris  ({variant})")
    return stats


def main():
    selected = set(sys.argv[1:]) if len(sys.argv) > 1 else None
    manifest = {"archetypes": {}, "props": {}}

    for name, variant, category, dims, skirt_z, builder in ROSTER:
        if selected and name not in selected:
            continue
        lods = {}
        col_count = 0
        for lod in (0, 1, 2, 3):
            m = ArchetypeMesh(name, variant=variant, lod=lod)
            builder(m)
            suffix = "" if lod == 0 else f"_lod{lod}"
            tris = m.write(KIT, suffix=suffix)
            lods[f"lod{lod}"] = tris
            if lod == 0:
                col_count = m.write_colliders(KIT)
        manifest["archetypes"][name] = {
            "category": category,
            "variant": variant,
            "footprint_m": list(dims),
            "skirt_z_m": skirt_z,
            "lods": lods,
            "colliders": col_count,
        }
        print(
            f"{name:24s} [{variant:13s}] "
            f"LOD0={lods['lod0']:5d}  LOD1={lods['lod1']:5d}  LOD2={lods['lod2']:4d}  LOD3={lods['lod3']:4d}  "
            f"COL={col_count}"
        )

    manifest["props"] = export_sculta_props(selected)
    out_meta = KIT.parents[2] / "build/machi/manifest.json"
    out_meta.parent.mkdir(parents=True, exist_ok=True)
    out_meta.write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Wrote build manifest -> {out_meta}")


if __name__ == "__main__":
    main()
