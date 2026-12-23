"""Modular Z-up architectural kit engine for Meiro Machi (Vertical City).

Features:
- Metric grid: 2.0 m footprints, 3.2 m standard story height, bottom-front-left pivot (0,0,0).
- Locked 10.24 px/cm trim-sheet UV mapping (2048 px = 2.0 m tile) across 4 shared neighborhood
  weathering material instances: trim_charred, trim_bleached, trim_plaster, trim_repaired.
- RGB Vertex Color Weathering Mask in _WEATHER (R=Wetness/Seepage, G=Moss/Lichen,
  B=Efflorescence/Decay, A=Ground Contact 0..50cm) + linear AO/tint in COLOR_0.
- Seamless ingestion of strict-manifold Sculta hero GLBs (onigawara, vent_grate, bracket_beam,
  hoist_crane, joyato_dread, dohyo_eroded, kaidan_worn, ishigaki_bulge).
- Base / Middle / Roof modular tier grouping, LOD0-LOD3 generation, and watertight COL_ Jolt
  convex/box collision hulls.
"""

import json
import math
from math import cos, pi, sin
from pathlib import Path
from random import Random
import struct
import sys

KIT = Path(__file__).resolve().parents[1]
ROOT = KIT.parents[2]
SCULTA_DIR = ROOT / "build/machi/sculta"
sys.path.insert(0, str(ROOT / "tools"))
from bake_world_props import cross, dot, read_glb, sub, unit

STORY = 3.2  # Standard story height (metres)
GRID = 2.0   # Metric footprint increment (metres)
TILE_M = 2.0  # 2048 px / 2.0 m = 1024 px/m = 10.24 px/cm locked texel density!

# Trim sheet band definitions in glTF V coordinates (V=0 top of JPEG, V=1 bottom of JPEG).
# Each tuple: (v_top, v_bottom, band_height_m) with 4-pixel safety inset to prevent mip bleed.
BANDS = {
    "stone":      (0.752,  0.998,  0.500),
    "plaster":    (0.5645, 0.748,  0.375),
    "siding":     (0.377,  0.5605, 0.375),
    "tile":       (0.1895, 0.373,  0.375),
    "beam":       (0.127,  0.1855, 0.125),
    "koshi":      (0.0645, 0.123,  0.125),
    "iron":       (0.033,  0.060,  0.0625),
    "drain":      (0.002,  0.029,  0.0625),
}

# Map Sculta material tags -> (trim band or special emitter material)
SCULTA_MAT_TO_BAND = {
    "stone": "stone",
    "fieldstone": "stone",
    "hearting": "stone",
    "efflorescence": "plaster",
    "tile": "tile",
    "timber_char": "beam",
    "timber": "beam",
    "iron": "iron",
    "lantern_jade": "EMIT_JADE",
    "lantern_sodium": "EMIT_SODIUM",
    "lantern_tallow": "EMIT_TALLOW",
}

# Non-cozy practical light emitters ("Lovecraft x Big Trouble" cold jade / sickly sodium / dim tallow)
EMITTERS = {
    "lantern_jade": {
        "base": [0.16, 0.44, 0.38, 1.0],
        "emissive": [0.22, 0.85, 0.66],
        "roughness": 0.35,
    },
    "lantern_sodium": {
        "base": [0.42, 0.36, 0.16, 1.0],
        "emissive": [0.84, 0.66, 0.22],
        "roughness": 0.42,
    },
    "lantern_tallow": {
        "base": [0.34, 0.32, 0.24, 1.0],
        "emissive": [0.56, 0.52, 0.38],
        "roughness": 0.48,
    },
}

XYZ = ((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0))


def byte(x: float) -> int:
    return max(0, min(255, round(255.0 * x)))


def clamp(x: float, lo: float = 0.0, hi: float = 1.0) -> float:
    return lo if x < lo else (hi if x > hi else x)


def yup(p):
    return (p[0], p[2], -p[1])


def zup(p):
    return (p[0], -p[2], p[1])


class ArchetypeMesh:
    """Modular tier-aware glTF 2.0 builder with Trim Sheet UVs, RGB Weather Mask, and COL_ hulls."""

    def __init__(self, name: str, variant: str = "trim_charred", lod: int = 0):
        self.name = name
        self.variant = variant
        self.lod = lod
        # Keyed by (tier_name, material_name) -> (vertex_dict, index_list)
        self.groups = {}
        # Watertight Jolt convex/box collision primitives: list of (col_name, min_xyz, max_xyz)
        # or (col_name, list_of_tris_pts)
        self.colliders = []
        self._tier = "Base"

    def set_tier(self, tier: str) -> None:
        self._tier = tier

    def add_col_box(self, label: str, x0: float, y0: float, z0: float, x1: float, y1: float, z1: float) -> None:
        """Record a watertight convex box collision hull for Jolt physics."""
        if self.lod != 0:
            return
        xa, xb = (x0, x1) if x0 <= x1 else (x1, x0)
        ya, yb = (y0, y1) if y0 <= y1 else (y1, y0)
        za, zb = (z0, z1) if z0 <= z1 else (z1, z0)
        if xb - xa < 0.05 or yb - ya < 0.05 or zb - za < 0.05:
            return
        self.colliders.append((f"COL_{self.name}_{label}", (xa, ya, za), (xb, yb, zb)))

    def _weather_at(self, p, n, band: str, extra_wet: float = 0.0, extra_moss: float = 0.0,
                    extra_efflor: float = 0.0, eave_z: float = None):
        x, y, z = p
        nx, ny, nz = n
        # Ground contact cleanly over bottom 50 cm (Z in [-0.50, +0.50])
        if z < 0.0:
            contact = 1.0 if z > -0.50 else clamp(1.0 + (z + 0.50) * 0.25, 0.35, 1.0)
        else:
            contact = clamp(1.0 - z / 0.50)

        # Procedural organic variation (deterministic, position-based)
        n1 = 0.5 + 0.26 * sin(2.7 * x + 1.9 * z) + 0.24 * cos(3.1 * y - 2.3 * z + 0.8 * x)
        streak = 0.5 + 0.5 * sin(5.3 * x + 4.7 * y + 0.45 * z)

        # R: Wetness / Seepage — heavy at ground contact, under eaves, in drains, weeping stone joints
        wet = contact * 0.82 + extra_wet
        if band == "drain":
            wet = max(wet, 0.94)
        elif band == "stone":
            wet += 0.28 * streak * clamp(1.0 - max(0.0, z) / 4.5, 0.2, 1.0)
        elif band in ("siding", "plaster", "beam"):
            wet += 0.14 * streak
        if eave_z is not None and 0.0 <= (eave_z - z) <= 0.75:
            wet += 0.42 * (1.0 - (eave_z - z) / 0.75) * (0.6 + 0.4 * streak)
        wet = clamp(wet)

        # G: Moss / Lichen — upward-facing stone ledges & damp north (+Y) bases only (never green frosting!)
        moss = extra_moss
        if band in ("stone", "tile", "drain"):
            up_ledge = clamp((nz - 0.35) * 1.8) * (0.45 + 0.55 * n1)
            north_base = clamp((ny - 0.20) * 1.4) * clamp(1.0 - max(0.0, z) / 2.2) * (0.4 + 0.6 * n1)
            moss += 0.68 * up_ledge + 0.42 * north_base
            if band == "tile":
                moss *= 0.42  # Sparse lichen in damp tile troughs only
        elif band in ("beam", "siding"):
            # Subtle damp algae only right at grade contact on north side
            moss += 0.25 * contact * clamp(ny * 1.2) * n1
        moss = clamp(moss, 0.0, 0.82)

        # B: Efflorescence / Decay — chalky mineral stains on masonry/plaster, char/rot on lower timber
        eff = extra_efflor
        if band in ("stone", "plaster"):
            eff += (0.24 + 0.46 * contact) * clamp(n1 * 1.15 - 0.15)
            if z < 0.0:
                eff += 0.30 * streak  # Subterranean mineral crust on deep skirt
        elif band in ("siding", "beam", "koshi"):
            eff += 0.55 * contact * (0.5 + 0.5 * n1) + 0.18 * (1.0 - clamp(z / 8.0))
        eff = clamp(eff)

        return (wet, moss, eff, contact)

    def face(self, band: str, pts, *, tint=(1.0, 1.0, 1.0), normals=None, uv=None,
             u_axis=None, v_axis=None, u_offset: float = 0.0, mat_override: str = None,
             wet: float = 0.0, moss: float = 0.0, efflor: float = 0.0, eave_z: float = None,
             ao: float = 1.0):
        if len(pts) < 3:
            return
        # Compute robust polygon normal via fan sum
        fan = [cross(sub(pts[i], pts[0]), sub(pts[i + 1], pts[0])) for i in range(1, len(pts) - 1)]
        face_n = unit(tuple(map(sum, zip(*fan))))
        if not face_n:
            return

        is_emitter = mat_override in EMITTERS
        mat_name = mat_override if mat_override else self.variant
        table, indices = self.groups.setdefault((self._tier, mat_name), ({}, []))

        # Locked 10.24 px/cm trim-sheet UV projection
        if not is_emitter:
            v_top, v_bot, band_h = BANDS[band]
            if u_axis is None or v_axis is None:
                # Project along dominant normal axis: horizontal world axis -> U, vertical/slope -> V
                d = max(range(3), key=lambda k: abs(face_n[k]))
                if d == 2:
                    # Horizontal surface (roof/floor/ledge): X -> U, Y -> V
                    ua, va = XYZ[0], XYZ[1]
                elif d == 1:
                    # Front/back wall (facing +-Y): X -> U, Z -> V
                    ua, va = XYZ[0], XYZ[2]
                else:
                    # Side wall (facing +-X): Y -> U, Z -> V
                    ua, va = XYZ[1], XYZ[2]
            else:
                ua, va = unit(u_axis) or XYZ[0], unit(v_axis) or XYZ[2]

            # Compute local V extent of this face so it fits cleanly inside the trim band without bleeding
            vs = [dot(p, va) for p in pts]
            v_min, v_max = min(vs), max(vs)
            v_span = max(v_max - v_min, 1e-4)

        ids = []
        for i, p in enumerate(pts):
            n = (unit(normals[i]) if normals else None) or face_n
            r_w, g_m, b_e, a_c = self._weather_at(p, n, band, wet, moss, efflor, eave_z)

            if is_emitter:
                # Practical emitter: soot-darkened near frame edges
                col = tuple(byte(c * ao) for c in tint)
                key = (*yup(p), *yup(n), *col, 255, byte(r_w), byte(g_m), byte(b_e), byte(a_c))
            else:
                if uv is not None:
                    tu, tv = uv[i]
                else:
                    tu = dot(p, ua) / TILE_M + u_offset
                    # Map vertical coordinate cleanly into [v_top, v_bot] (v_bot = bottom of band)
                    if v_span <= band_h * 1.15:
                        # Exact 1:1 texel density within band!
                        frac = clamp((dot(p, va) - v_min) / max(band_h, v_span))
                    else:
                        frac = clamp((dot(p, va) - v_min) / v_span)
                    tv = v_bot - frac * (v_bot - v_top)

                # Orthogonal tangent aligned with increasing U
                tang = unit(sub(ua, tuple(x * dot(ua, n) for x in n)))
                if not tang:
                    tang = unit(cross(n, va)) or XYZ[0]
                # glTF V increases downward (along -va), so bitangent = cross(n, tang) should align with -va
                hand = 1.0 if dot(cross(n, tang), va) < 0 else -1.0

                # Subtle physically plausible linear tint/AO baked into COLOR_0
                shade = ao * (1.0 - 0.18 * a_c) * (1.0 - 0.14 * r_w)
                # Subtle moss & efflorescence visual read in linear tint
                cr = tint[0] * shade * (1.0 - 0.36 * g_m) + 0.11 * b_e * (1.0 if band in ("stone", "plaster") else -0.35)
                cg = tint[1] * shade * (1.0 - 0.12 * g_m) + 0.11 * b_e * (1.0 if band in ("stone", "plaster") else -0.35)
                cb = tint[2] * shade * (1.0 - 0.44 * g_m) + 0.10 * b_e * (1.0 if band in ("stone", "plaster") else -0.35)
                col = (byte(clamp(cr, 0.18, 1.0)), byte(clamp(cg, 0.18, 1.0)), byte(clamp(cb, 0.18, 1.0)))

                key = (
                    *yup(p), *yup(n), *yup(tang), hand, tu, tv,
                    *col, 255, byte(r_w), byte(g_m), byte(b_e), byte(a_c),
                )
            ids.append(table.setdefault(key, len(table)))

        for i in range(2, len(ids)):
            indices.extend((ids[0], ids[i - 1], ids[i]))

    def box(self, band: str, x0: float, y0: float, z0: float, x1: float, y1: float, z1: float,
            *, tint=(1.0, 1.0, 1.0), mat_override: str = None, wet: float = 0.0, moss: float = 0.0,
            efflor: float = 0.0, eave_z: float = None, ao: float = 1.0, subdiv_z: bool = False,
            skip_bottom: bool = False, skip_top: bool = False, u_offset: float = 0.0):
        """Emit an outward-facing solid box, optionally subdivided horizontally into trim courses."""
        xa, xb = (x0, x1) if x0 <= x1 else (x1, x0)
        ya, yb = (y0, y1) if y0 <= y1 else (y1, y0)
        za, zb = (z0, z1) if z0 <= z1 else (z1, z0)
        kw = dict(tint=tint, mat_override=mat_override, wet=wet, moss=moss, efflor=efflor,
                  eave_z=eave_z, ao=ao, u_offset=u_offset)

        # Build vertical Z slices so tall walls keep tight 10.24 px/cm vertical UV density
        # and clean 0..50 cm ground-contact edge loops!
        z_cuts = [za]
        if subdiv_z and self.lod <= 1 and (zb - za) > 0.65:
            # Always insert a clean contact loop at Z=0.50 m if the box crosses it!
            if za < 0.0 < zb:
                z_cuts.append(0.0)
            if za < 0.48 < zb - 0.12:
                z_cuts.append(0.48)
            step = 0.75 if self.lod == 0 else 1.50
            z_cur = z_cuts[-1] + step
            while z_cur < zb - 0.18:
                z_cuts.append(z_cur)
                z_cur += step
        z_cuts.append(zb)
        z_cuts = sorted(set(round(z, 5) for z in z_cuts))

        for k in range(len(z_cuts) - 1):
            zl, zh = z_cuts[k], z_cuts[k + 1]
            # Front (-Y)
            self.face(band, [(xa, ya, zl), (xb, ya, zl), (xb, ya, zh), (xa, ya, zh)], **kw)
            # Back (+Y)
            self.face(band, [(xb, yb, zl), (xa, yb, zl), (xa, yb, zh), (xb, yb, zh)], **kw)
            # Left (-X)
            self.face(band, [(xa, yb, zl), (xa, ya, zl), (xa, ya, zh), (xa, yb, zh)], **kw)
            # Right (+X)
            self.face(band, [(xb, ya, zl), (xb, yb, zl), (xb, yb, zh), (xb, ya, zh)], **kw)
        if not skip_top:
            self.face(band, [(xa, ya, zb), (xb, ya, zb), (xb, yb, zb), (xa, yb, zb)], **kw)
        if not skip_bottom:
            self.face(band, [(xa, yb, za), (xb, yb, za), (xb, ya, za), (xa, ya, za)], **kw)

    def prism(self, band: str, rings, *, invert: bool = False, **kw):
        """Emit a closed lofted prism from a sequence of Z-ordered vertex loops (CCW seen from +Z)."""
        def emit(pts):
            self.face(band, pts[::-1] if invert else pts, **kw)

        # Bottom cap
        emit(rings[0][::-1])
        # Side quads
        for lo, hi in zip(rings, rings[1:]):
            n = len(lo)
            for i in range(n):
                emit([lo[i], lo[(i + 1) % n], hi[(i + 1) % n], hi[i]])
        # Top cap
        emit(rings[-1])

    def add_sculta(self, sculta_name: str, pos=(0.0, 0.0, 0.0), yaw_deg: float = 0.0,
                   scale=(1.0, 1.0, 1.0), *, min_lod: int = 1, wet: float = 0.0, efflor: float = 0.0):
        """Instance a strict-manifold Sculta hero GLB into the current modular tier."""
        if self.lod > min_lod:
            return
        glb_path = SCULTA_DIR / f"{sculta_name}.glb"
        if not glb_path.exists():
            raise FileNotFoundError(f"Missing Sculta GLB: {glb_path}")
        rad = math.radians(yaw_deg)
        ca, sa = cos(rad), sin(rad)
        sx, sy, sz = (scale, scale, scale) if isinstance(scale, (int, float)) else scale
        tx, ty, tz = pos

        def xform_p(p):
            x, y, z = zup(p)
            x, y, z = x * sx, y * sy, z * sz
            return (x * ca - y * sa + tx, x * sa + y * ca + ty, z + tz)

        def xform_n(n):
            x, y, z = zup(n)
            x, y, z = x / sx, y / sy, z / sz
            return unit((x * ca - y * sa, x * sa + y * ca, z)) or (0.0, 0.0, 1.0)

        for j, (mat, verts, norms, tris) in enumerate(read_glb(glb_path)):
            mapped = SCULTA_MAT_TO_BAND.get(mat, "stone")
            is_emit = mapped.startswith("EMIT_")
            band = "stone" if is_emit else mapped
            mat_ov = {"EMIT_JADE": "lantern_jade", "EMIT_SODIUM": "lantern_sodium",
                      "EMIT_TALLOW": "lantern_tallow"}.get(mapped)
            # In LOD1, skip ultra-tiny hardware bolts/grates on distant hero pieces
            if self.lod == 1 and mat == "iron" and len(tris) > 300:
                continue
            for tri in tris:
                pts = [xform_p(verts[i]) for i in tri]
                nrms = [xform_n(norms[i]) for i in tri]
                self.face(band, pts, normals=nrms, mat_override=mat_ov,
                          wet=wet + (0.18 if band == "stone" else 0.0),
                          efflor=efflor + (0.25 if mat == "efflorescence" else 0.0),
                          u_offset=j * 0.19)

    def ishigaki_skirt(self, x0: float, y0: float, x1: float, y1: float, z_bot: float, z_top: float,
                       *, batter: float = 0.55, bulge: float = 0.08, seed: int = 101,
                       open_sides=("front", "left", "right", "back"), add_col: bool = True):
        """Battered interlocking ishigaki stone foundation skirt with subtle earth-pressure bulge.

        Extends deeply below Z=0 (4.0-6.0 m) so buildings embed on 15-35 deg slopes with ZERO
        floating corners. Uses dressed individual stone courses on LOD0-1 and clean battered prism
        on LOD2-3.
        """
        h = z_top - z_bot
        if h <= 0.1:
            return
        # Core battered hearting volume (slight Himeji curve + subtle 2.5 deg outward mid-bulge)
        steps = 6 if self.lod <= 1 else (3 if self.lod == 2 else 1)
        rings = []
        for s in range(steps + 1):
            t = s / steps
            z = z_bot + t * h
            # Himeji fan batter: wider at base (t=0), tight to building footprint at z_top (t=1)
            out = batter * ((1.0 - t) ** 1.35)
            # Subtle 2-3 deg outward earth-pressure bulge peaking around t=0.42
            b_off = bulge * sin(pi * t) ** 1.4 if bulge > 0 else 0.0
            dx_l = out + (b_off if "left" in open_sides else 0.0) if "left" in open_sides else 0.0
            dx_r = out + (b_off if "right" in open_sides else 0.0) if "right" in open_sides else 0.0
            dy_f = out + (b_off if "front" in open_sides else 0.0) if "front" in open_sides else 0.0
            dy_b = out + (b_off if "back" in open_sides else 0.0) if "back" in open_sides else 0.0
            rings.append([
                (x0 - dx_l, y0 - dy_f, z),
                (x1 + dx_r, y0 - dy_f, z),
                (x1 + dx_r, y1 + dy_b, z),
                (x0 - dx_l, y1 + dy_b, z),
            ])
        self.prism("stone", rings, wet=0.32, efflor=0.22, ao=0.86)

        if add_col:
            self.add_col_box("Skirt", x0 - batter * 0.65, y0 - batter * 0.65, z_bot,
                             x1 + batter * 0.65, y1 + batter * 0.65, z_top)

        # On LOD0, add protruding cyclopean corner quoins (sangi-zumi) & stone coping lip!
        if self.lod == 0:
            rng = Random(seed)
            n_courses = max(2, int(round(h / 0.68)))
            dh = h / n_courses
            for c in range(n_courses):
                zc0 = z_bot + c * dh
                zc1 = zc0 + dh - 0.02
                tm = (c + 0.5) / n_courses
                out = batter * ((1.0 - tm) ** 1.35) + bulge * sin(pi * tm) ** 1.4
                # Alternating long-short Himeji sangi-zumi corner blocks on front corners
                q_long = 0.82 - 0.08 * tm
                q_short = 0.44 - 0.04 * tm
                wx, wy = (q_long, q_short) if c % 2 == 0 else (q_short, q_long)
                if "front" in open_sides and "left" in open_sides:
                    self.box("stone", x0 - out - 0.05, y0 - out - 0.05, zc0,
                             x0 - out + wx, y0 - out + wy, zc1,
                             tint=(0.92, 0.94, 0.96), wet=0.28 + rng.uniform(0, 0.25),
                             efflor=0.28, u_offset=rng.uniform(0, 1))
                if "front" in open_sides and "right" in open_sides:
                    self.box("stone", x1 + out - wx, y0 - out - 0.05, zc0,
                             x1 + out + 0.05, y0 - out + wy, zc1,
                             tint=(0.90, 0.92, 0.95), wet=0.28 + rng.uniform(0, 0.25),
                             efflor=0.28, u_offset=rng.uniform(0, 1))
                # Subtle projecting weathered stone bands along front face to break silhouette
                if "front" in open_sides and (x1 - x0) >= 3.5:
                    span = (x1 - x0) - 2.0 * q_long
                    nb = max(1, int(span / 1.15))
                    bw = span / nb
                    for i in range(nb):
                        bx0 = x0 + q_long + i * bw + 0.03
                        bx1 = bx0 + bw - 0.06
                        proj = rng.uniform(0.02, 0.065)
                        self.box("stone", bx0, y0 - out - proj, zc0 + 0.01,
                                 bx1, y0 - out + 0.14, zc1 - 0.01,
                                 tint=rng.choice([(0.95, 0.97, 1.0), (0.86, 0.89, 0.92), (0.82, 0.84, 0.83)]),
                                 wet=0.24 + rng.uniform(0, 0.42), efflor=0.22 + rng.uniform(0, 0.28),
                                 u_offset=rng.uniform(0, 2))
            # Level dressed coping stones at z_top (seating sill for timber superstructure)
            self.box("stone", x0 - 0.10, y0 - 0.10, z_top - 0.20, x1 + 0.10, y1 + 0.10, z_top + 0.02,
                     wet=0.35, moss=0.25, efflor=0.20)
        elif self.lod == 1:
            self.box("stone", x0 - 0.08, y0 - 0.08, z_top - 0.18, x1 + 0.08, y1 + 0.08, z_top + 0.02,
                     wet=0.32, moss=0.20)

    def kawara_gable_roof(self, x0: float, y0: float, x1: float, y1: float, z_eave: float,
                          ridge_h: float, *, eave_x: float = 0.65, eave_y: float = 0.75,
                          ridge_axis: str = "x", onigawara: bool = True, hip: bool = False,
                          add_col: bool = True):
        """Authentic sweeping East Asian kawara clay-tile gable or irimoya hip-gable roof.

        - Supports flush party-wall ends (`eave_x=0.0`) for seamless side-by-side row snapping!
        - Includes concave roof curve (sori), exposed timber rafters (LOD0), ridge beam,
          rain gutters, and Sculta carved onigawara ridge end-caps (LOD0-1).
        """
        rx0, rx1 = x0 - eave_x, x1 + eave_x
        ry0, ry1 = y0 - eave_y, y1 + eave_y
        cx = 0.5 * (rx0 + rx1)
        cy = 0.5 * (ry0 + ry1)
        z_ridge = z_eave + ridge_h

        if add_col:
            self.add_col_box("Roof", rx0, ry0, z_eave, rx1, ry1, z_ridge)

        thick = 0.16 if self.lod <= 1 else 0.22
        curve_steps = 4 if self.lod == 0 else (2 if self.lod == 1 else 1)

        if ridge_axis == "x":
            half_span = 0.5 * (ry1 - ry0)
            hip_inset = min(0.28 * (rx1 - rx0), 1.45) if hip else 0.0
            # Emit two curved roof slopes (front -Y and back +Y)
            for side in (-1.0, 1.0):
                for s in range(curve_steps):
                    t0 = s / curve_steps
                    t1 = (s + 1) / curve_steps
                    # Subtle East Asian concave sweep (sori): steeper near ridge, flared at eave
                    z0 = z_eave + ridge_h * (t0 ** 1.32)
                    z1 = z_eave + ridge_h * (t1 ** 1.32)
                    ya = cy + side * half_span * (1.0 - t0)
                    yb = cy + side * half_span * (1.0 - t1)
                    xa0 = rx0 + hip_inset * t0
                    xb0 = rx1 - hip_inset * t0
                    xa1 = rx0 + hip_inset * t1
                    xb1 = rx1 - hip_inset * t1

                    p00 = (xa0, ya, z0 + thick)
                    p10 = (xb0, ya, z0 + thick)
                    p11 = (xb1, yb, z1 + thick)
                    p01 = (xa1, yb, z1 + thick)
                    # Top tiled surface (ensure outward normal!)
                    top_pts = [p00, p10, p11, p01] if side < 0 else [p10, p00, p01, p11]
                    slope_v = sub(p01, p00)
                    self.face("tile", top_pts, u_axis=XYZ[0], v_axis=slope_v,
                              wet=0.22 + 0.18 * (1.0 - t0), moss=0.14 * (1.0 - t0))

                    # Underside soffit (dark weathered timber)
                    q00 = (xa0, ya, z0)
                    q10 = (xb0, ya, z0)
                    q11 = (xb1, yb, z1)
                    q01 = (xa1, yb, z1)
                    bot_pts = [q10, q00, q01, q11] if side < 0 else [q00, q10, q11, q01]
                    self.face("beam", bot_pts, ao=0.68, wet=0.25)

                    # Fascia edge at eave (s == 0)
                    if s == 0:
                        f_pts = [q00, q10, p10, p00] if side < 0 else [q10, q00, p00, p10]
                        self.face("tile", f_pts, wet=0.45, ao=0.78)
                    # Side verge edges
                    if not hip:
                        self.face("beam", [q01, q00, p00, p01] if side < 0 else [q00, q01, p01, p00], ao=0.78)
                        self.face("beam", [q10, q11, p11, p10] if side < 0 else [q11, q10, p10, p11], ao=0.78)

            # Hip end slopes (if hip / irimoya) OR solid triangular gable walls
            if hip and hip_inset > 0.1:
                for gx_s, x_eave, x_top in ((-1.0, rx0, rx0 + hip_inset), (1.0, rx1, rx1 - hip_inset)):
                    pts = [(x_eave, ry0, z_eave + thick), (x_eave, ry1, z_eave + thick),
                           (x_top, cy, z_ridge + thick)]
                    if gx_s > 0:
                        pts = [(x_eave, ry1, z_eave + thick), (x_eave, ry0, z_eave + thick),
                               (x_top, cy, z_ridge + thick)]
                    self.face("tile", pts, u_axis=XYZ[1], v_axis=sub(pts[2], pts[0]), wet=0.26)
                    # Underside soffit of hip
                    bpts = [(p[0], p[1], p[2] - thick) for p in pts[::-1]]
                    self.face("beam", bpts, ao=0.65)
            else:
                # Concave-matched gable tympanum walls closing off roof loft 100% watertight!
                g_pts_l = [(x0, y0, z_eave)]
                for s in range(1, curve_steps + 1):
                    t = s / curve_steps
                    g_pts_l.append((x0, cy - (cy - y0) * (1.0 - t), z_eave + ridge_h * (t ** 1.32)))
                for s in range(curve_steps - 1, -1, -1):
                    t = s / curve_steps
                    g_pts_l.append((x0, cy + (y1 - cy) * (1.0 - t), z_eave + ridge_h * (t ** 1.32)))
                g_pts_r = [(x1, p[1], p[2]) for p in g_pts_l]
                self.face("plaster", g_pts_l[::-1], ao=0.82, eave_z=z_ridge)
                self.face("plaster", g_pts_r, ao=0.82, eave_z=z_ridge)

            # Heavy tiled ridge beam (mune)
            ridge_x0 = rx0 + hip_inset
            ridge_x1 = rx1 - hip_inset
            if ridge_x1 - ridge_x0 > 0.2:
                self.box("tile", ridge_x0 - 0.05, cy - 0.19, z_ridge + thick - 0.04,
                         ridge_x1 + 0.05, cy + 0.19, z_ridge + thick + 0.24, wet=0.28)
                if onigawara and self.lod == 0:
                    self.add_sculta("onigawara", (ridge_x0 + 0.06, cy, z_ridge + thick + 0.04),
                                    yaw_deg=-90.0, scale=0.85, min_lod=0, wet=0.25)
                    self.add_sculta("onigawara", (ridge_x1 - 0.06, cy, z_ridge + thick + 0.04),
                                    yaw_deg=90.0, scale=0.85, min_lod=0, wet=0.25)
                elif onigawara and self.lod == 1:
                    # Clean low-poly ridge end-cap silhouette proxy on LOD1
                    self.box("tile", ridge_x0 - 0.08, cy - 0.24, z_ridge + thick, ridge_x0 + 0.16, cy + 0.24, z_ridge + thick + 0.62)
                    self.box("tile", ridge_x1 - 0.16, cy - 0.24, z_ridge + thick, ridge_x1 + 0.08, cy + 0.24, z_ridge + thick + 0.62)

            # LOD0 exposed timber rafters + dark iron rain gutters under eaves
            if self.lod == 0:
                n_raf = max(3, int((rx1 - rx0) / 0.55))
                for i in range(n_raf + 1):
                    rx = rx0 + 0.08 + i * (rx1 - rx0 - 0.16) / n_raf
                    for sy in (ry0 + 0.04, ry1 - 0.04):
                        self.box("beam", rx - 0.045, min(sy, cy) if sy < cy else sy - 0.55,
                                 z_eave - 0.09, rx + 0.045, sy + 0.55 if sy < cy else sy, z_eave + 0.02,
                                 ao=0.72, wet=0.30)
                # Wet iron drainage gutters hanging beneath front & back eaves
                for gy in (ry0 - 0.05, ry1 + 0.05):
                    self.box("drain", rx0, gy - 0.06, z_eave - 0.12, rx1, gy + 0.06, z_eave - 0.02,
                             wet=0.92, ao=0.75)

        else:  # ridge_axis == "y"
            half_span = 0.5 * (rx1 - rx0)
            for side in (-1.0, 1.0):
                for s in range(curve_steps):
                    t0, t1 = s / curve_steps, (s + 1) / curve_steps
                    z0 = z_eave + ridge_h * (t0 ** 1.32)
                    z1 = z_eave + ridge_h * (t1 ** 1.32)
                    xa = cx + side * half_span * (1.0 - t0)
                    xb = cx + side * half_span * (1.0 - t1)
                    p00, p10 = (xa, ry0, z0 + thick), (xa, ry1, z0 + thick)
                    p11, p01 = (xb, ry1, z1 + thick), (xb, ry0, z1 + thick)
                    top_pts = [p10, p00, p01, p11] if side < 0 else [p00, p10, p11, p01]
                    self.face("tile", top_pts, u_axis=XYZ[1], v_axis=sub(p01, p00),
                              wet=0.22 + 0.18 * (1.0 - t0), moss=0.14 * (1.0 - t0))
                    q00, q10 = (xa, ry0, z0), (xa, ry1, z0)
                    q11, q01 = (xb, ry1, z1), (xb, ry0, z1)
                    bot_pts = [q00, q10, q11, q01] if side < 0 else [q10, q00, q01, q11]
                    self.face("beam", bot_pts, ao=0.68, wet=0.25)
                    if s == 0:
                        f_pts = [q10, q00, p00, p10] if side < 0 else [q00, q10, p10, p00]
                        self.face("tile", f_pts, wet=0.45, ao=0.78)
            for gy, flip in ((y0, False), (y1, True)):
                gpts = [(x0, gy, z_eave), (x1, gy, z_eave), (cx, gy, z_ridge)]
                self.face("plaster", gpts[::-1] if flip else gpts, ao=0.82, eave_z=z_ridge)
            self.box("tile", cx - 0.19, ry0 - 0.05, z_ridge + thick - 0.04,
                     cx + 0.19, ry1 + 0.05, z_ridge + thick + 0.24, wet=0.28)
            if onigawara and self.lod == 0:
                self.add_sculta("onigawara", (cx, ry0 + 0.06, z_ridge + thick + 0.04),
                                yaw_deg=0.0, scale=0.85, min_lod=0, wet=0.25)
                self.add_sculta("onigawara", (cx, ry1 - 0.06, z_ridge + thick + 0.04),
                                yaw_deg=180.0, scale=0.85, min_lod=0, wet=0.25)
            elif onigawara and self.lod == 1:
                self.box("tile", cx - 0.24, ry0 - 0.08, z_ridge + thick, cx + 0.24, ry0 + 0.16, z_ridge + thick + 0.62)
                self.box("tile", cx - 0.24, ry1 - 0.16, z_ridge + thick, cx + 0.24, ry1 + 0.08, z_ridge + thick + 0.62)

    def timber_frame_story(self, x0: float, y0: float, x1: float, y1: float, z0: float, h: float = STORY,
                           *, wall_band: str = "plaster", posts_x: int = 3, posts_y: int = 3,
                           front_koshi: bool = False, windows_front=(), windows_side=(),
                           emitter: str = "lantern_tallow", add_col: bool = True):
        """Reusable modular story unit (3.2 m default) with structural posts, girts, siding/plaster,
        koshi lattices, recessed shuttered openings, and iron bracket rust accents.
        """
        z1 = z0 + h
        # Main structural core wall
        self.box(wall_band, x0, y0, z0, x1, y1, z1, subdiv_z=True, eave_z=z1, efflor=0.14)
        if add_col:
            self.add_col_box(f"{self._tier}_{int(z0)}", x0, y0, z0, x1, y1, z1)

        if self.lod >= 3:
            return

        pw = 0.22 if self.lod == 0 else 0.24
        # Corner & bay structural timber posts (hashira) proud of the wall plane by 5 cm
        if self.lod <= 1:
            xs = [x0 + i * (x1 - x0) / max(1, posts_x - 1) for i in range(posts_x)]
            ys = [y0 + j * (y1 - y0) / max(1, posts_y - 1) for j in range(posts_y)]
            for x in xs:
                for y in (y0, y1):
                    self.box("beam", x - pw * 0.5, y - pw * 0.45, z0, x + pw * 0.5, y + pw * 0.45, z1,
                             wet=0.20, ao=0.90)
            for y in ys[1:-1]:
                for x in (x0, x1):
                    self.box("beam", x - pw * 0.45, y - pw * 0.5, z0, x + pw * 0.45, y + pw * 0.5, z1,
                             wet=0.20, ao=0.90)
            # Horizontal sill beam (dodai), mid-girt (nuki), and top plate (keta)
            for gz, gh in ((z0, 0.20), (z0 + h * 0.48, 0.14), (z1 - 0.22, 0.22)):
                self.box("beam", x0 - 0.08, y0 - 0.08, gz, x1 + 0.08, y0 + 0.08, gz + gh, wet=0.24)
                self.box("beam", x0 - 0.08, y1 - 0.08, gz, x1 + 0.08, y1 + 0.08, gz + gh, wet=0.24)
                self.box("beam", x0 - 0.08, y0 - 0.08, gz, x0 + 0.08, y1 + 0.08, gz + gh, wet=0.24)
                self.box("beam", x1 - 0.08, y0 - 0.08, gz, x1 + 0.08, y1 + 0.08, gz + gh, wet=0.24)

        # Ground-floor front koshi wooden lattice storefront screen
        if front_koshi and self.lod <= 1:
            self.box("koshi", x0 + 0.28, y0 - 0.09, z0 + 0.25, x1 - 0.28, y0 + 0.02, z0 + 2.25,
                     ao=0.82, wet=0.22)
            # Subtle dim practical transom strip above koshi screen
            self.box("koshi", x0 + 0.35, y0 - 0.06, z0 + 2.30, x1 - 0.35, y0 + 0.02, z0 + 2.75,
                     mat_override=emitter, ao=0.92)
            if self.lod == 0:
                # Projecting rain awning (hisashi) over storefront
                self.hisashi_awning(x0 - 0.05, x1 + 0.05, y0, z0 + 2.78, depth=0.95, drop=0.34)

        # Recessed shuttered windows / soot-streaked mica slits on front (-Y)
        for wx, ww, wz, wh, lit in windows_front:
            self.window_bay(wx, y0, z0 + wz, ww, wh, axis="front", lit=lit, emitter=emitter)
        for wy, ww, wz, wh, lit, side_x in windows_side:
            self.window_bay(side_x, wy, z0 + wz, ww, wh, axis="left" if side_x <= x0 + 0.01 else "right",
                            lit=lit, emitter=emitter)

        # LOD0 rusted iron strap brackets weeping dark stains on corners + vertical drainpipe
        if self.lod == 0:
            for cx in (x0, x1):
                self.box("iron", cx - 0.14, y0 - 0.13, z1 - 0.24, cx + 0.14, y0 + 0.13, z1 - 0.06, wet=0.35)
                self.box("iron", cx - 0.14, y0 - 0.13, z0 + 0.04, cx + 0.14, y0 + 0.13, z0 + 0.22, wet=0.55)

    def window_bay(self, cx: float, cy: float, z0: float, w: float, h: float, *, axis: str = "front",
                   lit: bool = False, emitter: str = "lantern_tallow"):
        if self.lod >= 2:
            return
        hw = 0.5 * w
        if axis == "front":
            # Frame + deep sill + lintel
            self.box("beam", cx - hw - 0.08, cy - 0.14, z0 - 0.08, cx + hw + 0.08, cy + 0.04, z0 + 0.04, wet=0.38)
            self.box("beam", cx - hw - 0.08, cy - 0.14, z0 + h - 0.02, cx + hw + 0.08, cy + 0.04, z0 + h + 0.10, wet=0.30)
            self.box("beam", cx - hw - 0.08, cy - 0.11, z0, cx - hw, cy + 0.04, z0 + h)
            self.box("beam", cx + hw, cy - 0.11, z0, cx + hw + 0.08, cy + 0.04, z0 + h)
            if lit:
                self.box("koshi", cx - hw, cy - 0.05, z0 + 0.04, cx + hw, cy + 0.01, z0 + h - 0.02,
                         mat_override=emitter, ao=0.90)
                if self.lod == 0:
                    # Soot-darkened vertical lattice bars across lit pane
                    nb = max(2, int(w / 0.24))
                    for i in range(1, nb):
                        bx = cx - hw + i * w / nb
                        self.box("iron", bx - 0.015, cy - 0.08, z0 + 0.02, bx + 0.015, cy - 0.04, z0 + h - 0.02)
            else:
                self.box("koshi", cx - hw, cy - 0.07, z0 + 0.04, cx + hw, cy + 0.01, z0 + h - 0.02, ao=0.72)
        else:
            s = -1.0 if axis == "left" else 1.0
            self.box("beam", cx + s * 0.02, cy - hw - 0.08, z0 - 0.08, cx + s * 0.14, cy + hw + 0.08, z0 + 0.04, wet=0.38)
            self.box("beam", cx + s * 0.02, cy - hw - 0.08, z0 + h - 0.02, cx + s * 0.14, cy + hw + 0.08, z0 + h + 0.10, wet=0.30)
            if lit:
                self.box("koshi", cx - 0.02, cy - hw, z0 + 0.04, cx + s * 0.06, cy + hw, z0 + h - 0.02,
                         mat_override=emitter, ao=0.90)
            else:
                self.box("koshi", cx - 0.02, cy - hw, z0 + 0.04, cx + s * 0.07, cy + hw, z0 + h - 0.02, ao=0.72)

    def hisashi_awning(self, x0: float, x1: float, y_wall: float, z_top: float,
                       depth: float = 0.85, drop: float = 0.30):
        """Sloped projecting tiled rain awning (hisashi) on front (-Y) face."""
        if self.lod >= 2:
            return
        y_out = y_wall - depth
        z_bot = z_top - drop
        th = 0.10
        self.face("tile", [(x0, y_out, z_bot + th), (x1, y_out, z_bot + th),
                           (x1, y_wall, z_top + th), (x0, y_wall, z_top + th)],
                  u_axis=XYZ[0], v_axis=(0.0, depth, drop), wet=0.34)
        self.face("beam", [(x1, y_out, z_bot), (x0, y_out, z_bot),
                           (x0, y_wall, z_top), (x1, y_wall, z_top)], ao=0.68)
        self.face("tile", [(x0, y_out, z_bot), (x1, y_out, z_bot),
                           (x1, y_out, z_bot + th), (x0, y_out, z_bot + th)], wet=0.45)
        if self.lod == 0:
            self.box("drain", x0, y_out - 0.06, z_bot - 0.06, x1, y_out, z_bot + 0.02, wet=0.92)

    def balcony_walkway(self, x0: float, x1: float, y_wall: float, z_floor: float,
                        depth: float = 1.05, *, brackets: bool = True, clothesline: bool = False):
        """Cantilevered exterior weathered timber balcony/walkway with koshi railing & iron brackets."""
        if self.lod >= 3:
            return
        y_out = y_wall - depth
        # Plank deck
        self.box("siding", x0, y_out, z_floor - 0.14, x1, y_wall, z_floor, wet=0.36, ao=0.84)
        # Railing top/bottom rails & posts
        self.box("beam", x0, y_out, z_floor + 0.96, x1, y_out + 0.10, z_floor + 1.06, wet=0.25)
        self.box("beam", x0, y_out, z_floor + 0.10, x1, y_out + 0.09, z_floor + 0.18, wet=0.40)
        n_posts = max(2, int(round((x1 - x0) / 1.5)) + 1)
        for i in range(n_posts):
            px = x0 + 0.06 + i * (x1 - x0 - 0.12) / max(1, n_posts - 1)
            self.box("beam", px - 0.055, y_out, z_floor, px + 0.055, y_out + 0.10, z_floor + 1.04)
            if brackets and self.lod == 0:
                self.add_sculta("bracket_beam", (px, y_wall, z_floor - 0.56), yaw_deg=0.0,
                                scale=(0.85, depth / 1.15, 0.85), min_lod=0, wet=0.32)
        # Vertical koshi balustrade infill
        if self.lod <= 1:
            self.box("koshi", x0 + 0.08, y_out + 0.02, z_floor + 0.18, x1 - 0.08, y_out + 0.07,
                     z_floor + 0.96, ao=0.78)
        # Side end-rails
        self.box("beam", x0, y_out, z_floor + 0.96, x0 + 0.09, y_wall, z_floor + 1.05)
        self.box("beam", x1 - 0.09, y_out, z_floor + 0.96, x1, y_wall, z_floor + 1.05)

        # Optional tenement clothesline pole + damp hanging cloth strips (LOD0)
        if clothesline and self.lod == 0 and (x1 - x0) >= 3.0:
            self.box("beam", x0 + 0.4, y_out - 0.42, z_floor + 1.95, x1 - 0.4, y_out - 0.36, z_floor + 2.01)
            for cx in (x0 + 0.55, x1 - 0.55):
                self.box("iron", cx - 0.025, y_out - 0.44, z_floor + 1.92, cx + 0.025, y_out + 0.08, z_floor + 1.98)
            # Three damp salt-stained hanging cloth banners
            for k, cw in enumerate((0.55, 0.42, 0.62)):
                px = x0 + 0.9 + k * 0.95
                if px + cw < x1 - 0.5:
                    self.box("plaster", px, y_out - 0.41, z_floor + 1.12, px + cw, y_out - 0.37,
                             z_floor + 1.95, tint=(0.62, 0.65, 0.67), wet=0.52)

    def drain_stack(self, x: float, y: float, z0: float, z1: float):
        """Vertical rusted iron rainwater downspout with wall clamps and wet basal splash."""
        if self.lod != 0:
            return
        self.box("drain", x - 0.055, y - 0.11, z0, x + 0.055, y, z1, wet=0.90)
        z = z0 + 0.4
        while z < z1 - 0.3:
            self.box("iron", x - 0.08, y - 0.13, z, x + 0.08, y + 0.02, z + 0.06, wet=0.50)
            z += 1.4

    def _build_gltf_doc(self, *, strip_vertex_colors: bool = False, include_colliders: bool = False,
                        map_prefix: str = "maps/"):
        data = bytearray()
        views, accessors, materials, textures, images, nodes, meshes = [], [], [], [], [], [], []
        mat_idx_map = {}

        def get_texture(filename: str):
            uri = f"{map_prefix}{filename}"
            for i, im in enumerate(images):
                if im["uri"] == uri:
                    return {"index": i}
            textures.append({"source": len(images)})
            images.append({"uri": uri})
            return {"index": len(images) - 1}

        def get_material(mat_name: str):
            if mat_name in mat_idx_map:
                return mat_idx_map[mat_name], mat_name not in EMITTERS
            if mat_name in EMITTERS:
                em = EMITTERS[mat_name]
                surface = {
                    "name": mat_name,
                    "pbrMetallicRoughness": {
                        "baseColorFactor": em["base"],
                        "metallicFactor": 0.0,
                        "roughnessFactor": em["roughness"],
                    },
                    "emissiveFactor": em["emissive"],
                }
                textured = False
            else:
                # Shared 2K Trim Sheet PBR Material
                surface = {
                    "name": mat_name,
                    "pbrMetallicRoughness": {
                        "baseColorTexture": get_texture(f"{mat_name}_diff_2k.jpg"),
                        "metallicRoughnessTexture": get_texture(f"{mat_name}_arm_2k.jpg"),
                        "metallicFactor": 1.0,
                        "roughnessFactor": 1.0,
                    },
                    "occlusionTexture": {**get_texture(f"{mat_name}_arm_2k.jpg"), "strength": 0.65},
                    "normalTexture": {**get_texture(f"{mat_name}_nor_gl_2k.jpg"), "scale": 1.0},
                }
                textured = True
            idx = len(materials)
            materials.append(surface)
            mat_idx_map[mat_name] = idx
            return idx, textured

        def add_view(payload: bytes, target: int, **kwargs):
            pad = (-len(data)) % 4
            if pad:
                data.extend(bytes(pad))
            views.append({
                "buffer": 0, "byteLength": len(payload), "byteOffset": len(data),
                "target": target, **kwargs,
            })
            data.extend(payload)
            return len(views) - 1

        def add_acc(bv: int, count: int, kind: str, offset: int = 0, component: int = 5126, **kwargs):
            accessors.append({
                "bufferView": bv, "byteOffset": offset, "componentType": component,
                "type": kind, "count": count, **kwargs,
            })
            return len(accessors) - 1

        # Group primitives under modular tier parent nodes (Base / Middle / Roof)
        tier_children = {}
        for (tier, mat_name), (verts, idx) in self.groups.items():
            if not idx:
                continue
            mat_i, textured = get_material(mat_name)
            n = len(verts)
            if strip_vertex_colors:
                # SAGE·Lab Look-Dev bundle mode: omit COLOR_0/_WEATHER so current ingest.cpp accepts it!
                if textured:
                    vfmt = struct.Struct("<12f")
                    packed = b"".join(vfmt.pack(*v[:12]) for v in verts)
                else:
                    vfmt = struct.Struct("<6f")
                    packed = b"".join(vfmt.pack(*v[:6]) for v in verts)
            else:
                if textured:
                    vfmt = struct.Struct("<12f8B")
                    packed = b"".join(vfmt.pack(*v) for v in verts)
                else:
                    vfmt = struct.Struct("<6f8B")
                    packed = b"".join(vfmt.pack(*v) for v in verts)

            bv = add_view(packed, 34962, byteStride=vfmt.size)
            pos_min = [min(v[k] for v in verts) for k in range(3)]
            pos_max = [max(v[k] for v in verts) for k in range(3)]
            attr = {
                "POSITION": add_acc(bv, n, "VEC3", 0, min=pos_min, max=pos_max),
                "NORMAL": add_acc(bv, n, "VEC3", 12),
            }
            if textured:
                attr["TANGENT"] = add_acc(bv, n, "VEC4", 24)
                attr["TEXCOORD_0"] = add_acc(bv, n, "VEC2", 40)
            if not strip_vertex_colors:
                attr["COLOR_0"] = add_acc(bv, n, "VEC4", vfmt.size - 8, 5121, normalized=True)
                attr["_WEATHER"] = add_acc(bv, n, "VEC4", vfmt.size - 4, 5121, normalized=True)

            code, comp = ("H", 5123) if n < 65536 else ("I", 5125)
            ib = add_view(struct.pack(f"<{len(idx)}{code}", *idx), 34963)
            prim = {
                "attributes": attr,
                "indices": add_acc(ib, len(idx), "SCALAR", component=comp),
                "material": mat_i,
            }
            mesh_i = len(meshes)
            meshes.append({"name": f"{self.name}_{tier}_{mat_name}", "primitives": [prim]})
            node_i = len(nodes)
            nodes.append({"name": f"{self.name}.{tier}.{mat_name}", "mesh": mesh_i})
            tier_children.setdefault(tier, []).append(node_i)

        root_nodes = []
        for tier in ("Base", "Middle", "Roof"):
            kids = tier_children.get(tier)
            if kids:
                ni = len(nodes)
                nodes.append({"name": f"{self.name}.{tier}", "children": kids})
                root_nodes.append(ni)
        for tier, kids in tier_children.items():
            if tier not in ("Base", "Middle", "Roof"):
                ni = len(nodes)
                nodes.append({"name": f"{self.name}.{tier}", "children": kids})
                root_nodes.append(ni)

        if include_colliders and self.colliders:
            col_nodes = self._append_collider_nodes(data, views, accessors, nodes, meshes)
            root_nodes.extend(col_nodes)

        return data, views, accessors, materials, textures, images, nodes, meshes, root_nodes

    def _append_collider_nodes(self, data, views, accessors, nodes, meshes):
        """Append watertight convex/box COL_ Jolt collision hulls."""
        col_nodes = []
        box_tris = [
            (0, 2, 1), (0, 3, 2),  # bottom
            (4, 5, 6), (4, 6, 7),  # top
            (0, 1, 5), (0, 5, 4),  # front
            (2, 3, 7), (2, 7, 6),  # back
            (3, 0, 4), (3, 4, 7),  # left
            (1, 2, 6), (1, 6, 5),  # right
        ]
        for col_name, (x0, y0, z0), (x1, y1, z1) in self.colliders:
            corners_z = [
                (x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
                (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1),
            ]
            corners_y = [yup(c) for c in corners_z]
            pad = (-len(data)) % 4
            if pad:
                data.extend(bytes(pad))
            vbuf = b"".join(struct.pack("<3f", *c) for c in corners_y)
            bv = len(views)
            views.append({"buffer": 0, "byteLength": len(vbuf), "byteOffset": len(data),
                          "target": 34962, "byteStride": 12})
            data.extend(vbuf)
            pos_min = [min(c[k] for c in corners_y) for k in range(3)]
            pos_max = [max(c[k] for c in corners_y) for k in range(3)]
            pos_acc = len(accessors)
            accessors.append({"bufferView": bv, "byteOffset": 0, "componentType": 5126,
                              "type": "VEC3", "count": 8, "min": pos_min, "max": pos_max})

            idx = [i for tri in box_tris for i in tri]
            ibuf = struct.pack("<36H", *idx)
            ibv = len(views)
            views.append({"buffer": 0, "byteLength": len(ibuf), "byteOffset": len(data), "target": 34963})
            data.extend(ibuf)
            idx_acc = len(accessors)
            accessors.append({"bufferView": ibv, "byteOffset": 0, "componentType": 5123,
                              "type": "SCALAR", "count": 36})

            mesh_i = len(meshes)
            meshes.append({"name": col_name, "primitives": [{"attributes": {"POSITION": pos_acc}, "indices": idx_acc}]})
            node_i = len(nodes)
            nodes.append({"name": col_name, "mesh": mesh_i})
            col_nodes.append(node_i)
        return col_nodes

    def write(self, folder: Path = KIT, suffix: str = ""):
        stem = self.name + suffix
        data, views, accessors, materials, textures, images, nodes, meshes, root_nodes = self._build_gltf_doc()
        binary = stem + ".bin"
        doc = {
            "asset": {"version": "2.0", "generator": "Meiro Machi Architectural Kit"},
            "scene": 0,
            "scenes": [{"name": stem, "nodes": root_nodes}],
            "nodes": nodes,
            "meshes": meshes,
            "materials": materials,
            "accessors": accessors,
            "bufferViews": views,
            "buffers": [{"uri": binary, "byteLength": len(data)}],
        }
        if images:
            doc["images"] = images
            doc["textures"] = textures
        (folder / binary).write_bytes(data)
        (folder / (stem + ".gltf")).write_text(json.dumps(doc, indent=2) + "\n")
        tris = sum(len(idx) // 3 for _, idx in self.groups.values())
        return tris

    def write_colliders(self, folder: Path = KIT):
        """Export clean watertight Jolt collision hulls as <name>_col.gltf (Saltimbocca COL_ spec)."""
        if not self.colliders:
            return 0
        data = bytearray()
        views, accessors, nodes, meshes = [], [], [], []
        col_nodes = self._append_collider_nodes(data, views, accessors, nodes, meshes)
        stem = self.name + "_col"
        binary = stem + ".bin"
        doc = {
            "asset": {"version": "2.0", "generator": "Meiro Machi Jolt Collision Hulls"},
            "scene": 0,
            "scenes": [{"name": stem, "nodes": col_nodes}],
            "nodes": nodes,
            "meshes": meshes,
            "accessors": accessors,
            "bufferViews": views,
            "buffers": [{"uri": binary, "byteLength": len(data)}],
        }
        (folder / binary).write_bytes(data)
        (folder / (stem + ".gltf")).write_text(json.dumps(doc, indent=2) + "\n")
        return len(self.colliders)
