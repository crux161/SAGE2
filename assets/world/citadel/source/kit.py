"""Modular Z-up architectural engine for Meiro Citadel ("Grand Living Citadel").

Supports:
- 4 shared 2K Trim Sheet Masters (citadel_white, citadel_crimson, citadel_cliff, citadel_damaged)
  mapped cleanly at 10.24 px/cm (2.0 m tile) + subtle biome accents (ocean, waterfall, forest, snow, lantern).
- Monumental battered Potala-style terraced walls (inward slope 6-9 deg), oxblood penma friezes,
  sweeping curved bronze/gold & dark-slate kawara roofs, lattice truss bridges, and Sculta hero GLBs.
- COLOR_0 linear AO/tint + _WEATHER RGB mask (R=Wetness, G=Moss, B=Efflorescence/Decay, A=Contact).
- Clean LOD0-LOD3 generation & watertight Jolt COL_ convex/box collision hulls.
"""

import json
import math
from math import cos, pi, sin
from pathlib import Path
import struct
import sys

KIT = Path(__file__).resolve().parents[1]
ROOT = KIT.parents[2]
SCULTA_DIR = ROOT / "build/citadel/sculta"
sys.path.insert(0, str(ROOT / "tools"))
from bake_world_props import cross, dot, read_glb, sub, unit

TILE_M = 2.0  # 2048 px / 2.0 m = 10.24 px/cm

# Band definitions in glTF V (0=top, 1=bottom) with 4 px safety inset:
#   V_bl 0.0000..0.2500 -> stone   -> V_gltf 0.752..0.998
#   V_bl 0.2500..0.5000 -> plaster -> V_gltf 0.502..0.748
#   V_bl 0.5000..0.6875 -> windows -> V_gltf 0.3145..0.498
#   V_bl 0.6875..0.8125 -> frieze  -> V_gltf 0.1895..0.3105
#   V_bl 0.8125..0.9375 -> roof    -> V_gltf 0.0645..0.1855
#   V_bl 0.9375..1.0000 -> beam    -> V_gltf 0.002..0.0605
BANDS = {
    "stone":   (0.752,  0.998,  0.500),
    "plaster": (0.502,  0.748,  0.500),
    "windows": (0.3145, 0.498,  0.375),
    "frieze":  (0.1895, 0.3105, 0.250),
    "roof":    (0.0645, 0.1855, 0.250),
    "beam":    (0.002,  0.0605, 0.125),
}

# Special accent PBR materials for the Full Island Master & Ceremonial Details
ACCENTS = {
    "accent_ocean": {
        "base": [0.032, 0.14, 0.20, 1.0],
        "metallic": 0.04,
        "roughness": 0.14,
    },
    "accent_waterfall": {
        "base": [0.58, 0.74, 0.78, 1.0],
        "metallic": 0.0,
        "roughness": 0.22,
        "emissive": [0.14, 0.24, 0.28],
    },
    "accent_forest": {
        "base": [0.065, 0.145, 0.070, 1.0],
        "metallic": 0.0,
        "roughness": 0.86,
    },
    "accent_plains": {
        "base": [0.16, 0.22, 0.11, 1.0],
        "metallic": 0.0,
        "roughness": 0.88,
    },
    "accent_snow": {
        "base": [0.74, 0.77, 0.80, 1.0],
        "metallic": 0.0,
        "roughness": 0.62,
    },
    "accent_gold": {
        "base": [0.76, 0.56, 0.20, 1.0],
        "metallic": 0.86,
        "roughness": 0.30,
    },
    "accent_bronze": {
        "base": [0.22, 0.18, 0.14, 1.0],
        "metallic": 0.78,
        "roughness": 0.42,
    },
    "accent_banner": {
        "base": [0.46, 0.075, 0.065, 1.0],
        "metallic": 0.0,
        "roughness": 0.82,
    },
    "accent_lantern": {
        "base": [0.42, 0.58, 0.52, 1.0],
        "metallic": 0.0,
        "roughness": 0.36,
        "emissive": [0.36, 0.72, 0.58],
    },
}

SCULTA_MAP = {
    "stone":         ("citadel_cliff",   "stone"),
    "plaster":       ("citadel_white",   "plaster"),
    "crimson":       ("citadel_crimson", "plaster"),
    "damaged_stone": ("citadel_damaged", "stone"),
    "gold":          ("accent_gold",     None),
    "bronze":        ("accent_bronze",   None),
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


class CitadelMesh:
    """Modular tier-aware glTF 2.0 builder for Meiro Citadel & Island Master."""

    def __init__(self, name: str, default_mat: str = "citadel_white", lod: int = 0, uv_scale: float = 1.0):
        self.name = name
        self.default_mat = default_mat
        self.lod = lod
        self.uv_scale = uv_scale  # 1.0 for 1:1 player scale; 0.25 for 1:4 Island Master macro scale
        self.groups = {}
        self.colliders = []
        self._tier = "Base"

    def set_tier(self, tier: str) -> None:
        self._tier = tier

    def add_col_box(self, label: str, x0: float, y0: float, z0: float, x1: float, y1: float, z1: float) -> None:
        if self.lod != 0:
            return
        xa, xb = (x0, x1) if x0 <= x1 else (x1, x0)
        ya, yb = (y0, y1) if y0 <= y1 else (y1, y0)
        za, zb = (z0, z1) if z0 <= z1 else (z1, z0)
        if xb - xa < 0.05 or yb - ya < 0.05 or zb - za < 0.05:
            return
        self.colliders.append((f"COL_{self.name}_{label}", (xa, ya, za), (xb, yb, zb)))

    def face(self, band: str, pts, *, mat: str = None, tint=(1.0, 1.0, 1.0), normals=None,
             u_axis=None, v_axis=None, u_tile: float = None, wet: float = 0.0, moss: float = 0.0,
             efflor: float = 0.0, ao: float = 1.0):
        if len(pts) < 3:
            return
        fan = [cross(sub(pts[i], pts[0]), sub(pts[i + 1], pts[0])) for i in range(1, len(pts) - 1)]
        fn = unit(tuple(map(sum, zip(*fan))))
        if not fn:
            return

        mat_name = mat or self.default_mat
        is_accent = mat_name in ACCENTS
        table, indices = self.groups.setdefault((self._tier, mat_name), ({}, []))

        if not is_accent:
            v_top, v_bot, band_h = BANDS[band]
            tile_m = (u_tile if u_tile is not None else TILE_M) * self.uv_scale
            if u_axis is None or v_axis is None:
                d = max(range(3), key=lambda k: abs(fn[k]))
                if d == 2:
                    ua, va = XYZ[0], XYZ[1]
                elif d == 1:
                    ua, va = XYZ[0], XYZ[2]
                else:
                    ua, va = XYZ[1], XYZ[2]
            else:
                ua, va = unit(u_axis) or XYZ[0], unit(v_axis) or XYZ[2]
            vs = [dot(p, va) for p in pts]
            v_min, v_max = min(vs), max(vs)
            v_span = max(v_max - v_min, 1e-4)

        ids = []
        for i, p in enumerate(pts):
            x, y, z = p
            n = (unit(normals[i]) if normals else None) or fn
            contact = clamp(1.0 - max(0.0, z) / (0.50 * self.uv_scale)) if z >= -0.5 else 0.75
            r_w = clamp(wet + 0.55 * contact + (0.20 if band == "stone" else 0.0))
            g_m = clamp(moss + (0.35 * clamp((n[2] - 0.4) * 2.0) if band == "stone" else 0.0))
            b_e = clamp(efflor + (0.28 * contact if band in ("stone", "plaster") else 0.0))

            if is_accent:
                col = tuple(byte(clamp(c * ao)) for c in tint)
                key = (*yup(p), *yup(n), *col, 255, byte(r_w), byte(g_m), byte(b_e), byte(contact))
            else:
                tu = dot(p, ua) / max(tile_m, 1e-4)
                frac = clamp((dot(p, va) - v_min) / v_span)
                tv = v_bot - frac * (v_bot - v_top)
                tang = unit(sub(ua, tuple(c * dot(ua, n) for c in n))) or unit(cross(n, va)) or XYZ[0]
                hand = 1.0 if dot(cross(n, tang), va) < 0 else -1.0
                shade = ao * (1.0 - 0.14 * contact) * (1.0 - 0.08 * r_w)
                col = tuple(byte(clamp(c * shade, 0.16, 1.0)) for c in tint)
                key = (*yup(p), *yup(n), *yup(tang), hand, tu, tv,
                       *col, 255, byte(r_w), byte(g_m), byte(b_e), byte(contact))
            ids.append(table.setdefault(key, len(table)))

        for i in range(2, len(ids)):
            indices.extend((ids[0], ids[i - 1], ids[i]))

    def box(self, band: str, x0: float, y0: float, z0: float, x1: float, y1: float, z1: float, **kw):
        xa, xb = (x0, x1) if x0 <= x1 else (x1, x0)
        ya, yb = (y0, y1) if y0 <= y1 else (y1, y0)
        za, zb = (z0, z1) if z0 <= z1 else (z1, z0)
        self.face(band, [(xa, ya, za), (xb, ya, za), (xb, ya, zb), (xa, ya, zb)], **kw)
        self.face(band, [(xb, yb, za), (xa, yb, za), (xa, yb, zb), (xb, yb, zb)], **kw)
        self.face(band, [(xa, yb, za), (xa, ya, za), (xa, ya, zb), (xa, yb, zb)], **kw)
        self.face(band, [(xb, ya, za), (xb, yb, za), (xb, yb, zb), (xb, ya, zb)], **kw)
        self.face(band, [(xa, ya, zb), (xb, ya, zb), (xb, yb, zb), (xa, yb, zb)], **kw)
        self.face(band, [(xa, yb, za), (xb, yb, za), (xb, ya, za), (xa, ya, za)], **kw)

    def battered_block(self, x0: float, y0: float, x1: float, y1: float, z0: float, z1: float,
                       *, mat: str = "citadel_white", batter: float = 0.075, window_rows: int = 3,
                       frieze_h: float = 1.6, stone_skirt_h: float = 0.0, window_tile_m: float = 5.5,
                       add_col: bool = True, col_label: str = "Block"):
        """Monumental inward-battered Potala-style architectural mass with horizontal window courses,
        oxblood penma cornice frieze, stone plinth skirt, and flat paved terrace roof!
        """
        h = z1 - z0
        if h <= 0.1:
            return
        if add_col:
            self.add_col_box(col_label, x0, y0, z0, x1, y1, z1)

        # Build Z bands from bottom to top: [stone_skirt] -> alternating [plaster, windows] -> [frieze]
        slices = []
        z_cur = z0
        if stone_skirt_h > 0.05:
            z_sk = min(z1 - frieze_h, z0 + stone_skirt_h)
            slices.append((z_cur, z_sk, "stone", mat, None))
            z_cur = z_sk

        z_frieze = max(z_cur, z1 - frieze_h)
        body_h = z_frieze - z_cur
        if body_h > 0.2:
            if window_rows <= 0 or self.lod >= 3:
                slices.append((z_cur, z_frieze, "plaster", mat, None))
            else:
                # Divide vertical wall cleanly into lower solid dado + N horizontal Potala window bands
                dado = body_h * 0.20
                slices.append((z_cur, z_cur + dado, "plaster", mat, None))
                rem = body_h - dado
                step = rem / window_rows
                for r in range(window_rows):
                    za = z_cur + dado + r * step
                    zb = za + step * 0.62
                    zc = za + step
                    slices.append((za, zb, "windows", mat, window_tile_m))
                    if zc - zb > 0.05:
                        slices.append((zb, zc, "plaster", mat, None))
        if z1 - z_frieze > 0.05:
            slices.append((z_frieze, z1, "frieze", mat, 6.0))

        def ring_at(z):
            inset = batter * (z - z0)
            # Clamp inset so top never folds inside out
            mx = 0.42 * min(x1 - x0, y1 - y0)
            ins = min(inset, mx)
            return [
                (x0 + ins, y0 + ins, z),
                (x1 - ins, y0 + ins, z),
                (x1 - ins, y1 - ins, z),
                (x0 + ins, y1 - ins, z),
            ]

        for za, zb, band, mname, ut in slices:
            lo = ring_at(za)
            hi = ring_at(zb)
            for i in range(4):
                p0, p1 = lo[i], lo[(i + 1) % 4]
                p2, p3 = hi[(i + 1) % 4], hi[i]
                ua = sub(p1, p0)
                va = sub(p3, p0)
                self.face(band, [p0, p1, p2, p3], mat=mname, u_axis=ua, v_axis=va, u_tile=ut,
                          wet=0.25 if band == "stone" else 0.05)

        # Flat parapet coping & terrace deck at z1
        top_r = ring_at(z1)
        self.face("stone", top_r, mat=mat, ao=0.88)
        bot_r = ring_at(z0)
        self.face("stone", bot_r[::-1], mat=mat, ao=0.65)

        # Subtle projecting eave cornice lip above oxblood penma frieze (LOD0-1)
        if self.lod <= 1 and frieze_h > 0.2:
            lip = 0.28 * self.uv_scale
            t_in = min(batter * h, 0.42 * min(x1 - x0, y1 - y0))
            self.box("beam", x0 + t_in - lip, y0 + t_in - lip, z1 - 0.16 * self.uv_scale,
                     x1 - t_in + lip, y1 - t_in + lip, z1 + 0.12 * self.uv_scale, mat=mat, ao=0.84)

    def pavilion_roof(self, x0: float, y0: float, x1: float, y1: float, z_eave: float, ridge_h: float,
                      *, mat: str = "citadel_crimson", eave: float = 1.4, add_col: bool = False):
        """Sweeping curved East Asian hip-gable pavilion crown roof (dark slate or gilded bronze-gold)."""
        rx0, rx1 = x0 - eave, x1 + eave
        ry0, ry1 = y0 - eave, y1 + eave
        cx, cy = 0.5 * (rx0 + rx1), 0.5 * (ry0 + ry1)
        hwx, hwy = 0.5 * (rx1 - rx0), 0.5 * (ry1 - ry0)
        if add_col:
            self.add_col_box("Roof", rx0, ry0, z_eave, rx1, ry1, z_eave + ridge_h)

        steps = 3 if self.lod <= 1 else 1
        th = 0.25 * self.uv_scale
        ridge_len = max(0.0, hwx - hwy * 0.72)

        def loop_at(t):
            # Concave sweeping East Asian sori profile
            z = z_eave + ridge_h * (t ** 1.38)
            dx = hwx * (1.0 - t) + ridge_len * t
            dy = hwy * (1.0 - t) + 0.18 * self.uv_scale * t
            # Slight upturned corner flare at eave
            return [(cx - dx, cy - dy, z), (cx + dx, cy - dy, z),
                    (cx + dx, cy + dy, z), (cx - dx, cy + dy, z)]

        for s in range(steps):
            r0 = loop_at(s / steps)
            r1 = loop_at((s + 1) / steps)
            for i in range(4):
                p0, p1 = r0[i], r0[(i + 1) % 4]
                p2, p3 = r1[(i + 1) % 4], r1[i]
                self.face("roof", [p0, p1, p2, p3], mat=mat, u_axis=sub(p1, p0), v_axis=sub(p3, p0),
                          u_tile=3.0, wet=0.18)
                # Underside soffit
                q0, q1, q2, q3 = [(p[0], p[1], p[2] - th) for p in (p0, p1, p2, p3)]
                self.face("beam", [q1, q0, q3, q2], mat=mat, ao=0.68)
        top_r = loop_at(1.0)
        self.face("roof", top_r, mat=mat)
        # Crown ridge beam
        self.box("roof", cx - ridge_len - 0.35 * self.uv_scale, cy - 0.28 * self.uv_scale,
                 z_eave + ridge_h - 0.05 * self.uv_scale,
                 cx + ridge_len + 0.35 * self.uv_scale, cy + 0.28 * self.uv_scale,
                 z_eave + ridge_h + 0.45 * self.uv_scale, mat=mat)

    def add_sculta(self, sculta_name: str, pos=(0.0, 0.0, 0.0), yaw_deg: float = 0.0,
                   scale=1.0, *, min_lod: int = 1, mat_override: str = None):
        if self.lod > min_lod:
            return
        glb_path = SCULTA_DIR / f"{sculta_name}.glb"
        if not glb_path.exists():
            raise FileNotFoundError(f"Missing Sculta GLB: {glb_path}")
        rad = math.radians(yaw_deg)
        ca, sa = cos(rad), sin(rad)
        sx, sy, sz = (scale, scale, scale) if isinstance(scale, (int, float)) else scale
        tx, ty, tz = pos

        def xp(p):
            x, y, z = zup(p)
            x, y, z = x * sx, y * sy, z * sz
            return (x * ca - y * sa + tx, x * sa + y * ca + ty, z + tz)

        def xn(n):
            x, y, z = zup(n)
            x, y, z = x / sx, y / sy, z / sz
            return unit((x * ca - y * sa, x * sa + y * ca, z)) or (0.0, 0.0, 1.0)

        for mat, verts, norms, tris in read_glb(glb_path):
            mname, band = SCULTA_MAP.get(mat, ("citadel_cliff", "stone"))
            if mat_override:
                mname = mat_override
            for tri in tris:
                self.face(band or "stone", [xp(verts[i]) for i in tri], mat=mname,
                          normals=[xn(norms[i]) for i in tri], u_tile=2.5)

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
                return mat_idx_map[mat_name], mat_name not in ACCENTS
            if mat_name in ACCENTS:
                ac = ACCENTS[mat_name]
                surface = {
                    "name": mat_name,
                    "pbrMetallicRoughness": {
                        "baseColorFactor": ac["base"],
                        "metallicFactor": ac["metallic"],
                        "roughnessFactor": ac["roughness"],
                    },
                }
                if "emissive" in ac:
                    surface["emissiveFactor"] = ac["emissive"]
                textured = False
            else:
                surface = {
                    "name": mat_name,
                    "pbrMetallicRoughness": {
                        "baseColorTexture": get_texture(f"{mat_name}_diff_2k.jpg"),
                        "metallicRoughnessTexture": get_texture(f"{mat_name}_arm_2k.jpg"),
                        "metallicFactor": 1.0,
                        "roughnessFactor": 1.0,
                    },
                    "occlusionTexture": {**get_texture(f"{mat_name}_arm_2k.jpg"), "strength": 0.62},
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
            views.append({"buffer": 0, "byteLength": len(payload), "byteOffset": len(data),
                          "target": target, **kwargs})
            data.extend(payload)
            return len(views) - 1

        def add_acc(bv: int, count: int, kind: str, offset: int = 0, component: int = 5126, **kwargs):
            accessors.append({"bufferView": bv, "byteOffset": offset, "componentType": component,
                              "type": kind, "count": count, **kwargs})
            return len(accessors) - 1

        tier_children = {}
        for (tier, mat_name), (verts, idx) in self.groups.items():
            if not idx:
                continue
            mat_i, textured = get_material(mat_name)
            n = len(verts)
            if strip_vertex_colors:
                vfmt = struct.Struct("<12f" if textured else "<6f")
                packed = b"".join(vfmt.pack(*v[:12 if textured else 6]) for v in verts)
            else:
                vfmt = struct.Struct("<12f8B" if textured else "<6f8B")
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
            prim = {"attributes": attr, "indices": add_acc(ib, len(idx), "SCALAR", component=comp),
                    "material": mat_i}
            mesh_i = len(meshes)
            meshes.append({"name": f"{self.name}_{tier}_{mat_name}", "primitives": [prim]})
            node_i = len(nodes)
            nodes.append({"name": f"{self.name}.{tier}.{mat_name}", "mesh": mesh_i})
            tier_children.setdefault(tier, []).append(node_i)

        root_nodes = []
        for tier, kids in tier_children.items():
            ni = len(nodes)
            nodes.append({"name": f"{self.name}.{tier}", "children": kids})
            root_nodes.append(ni)

        if include_colliders and self.colliders:
            root_nodes.extend(self._append_collider_nodes(data, views, accessors, nodes, meshes))

        return data, views, accessors, materials, textures, images, nodes, meshes, root_nodes

    def _append_collider_nodes(self, data, views, accessors, nodes, meshes):
        col_nodes = []
        box_tris = [(0, 2, 1), (0, 3, 2), (4, 5, 6), (4, 6, 7), (0, 1, 5), (0, 5, 4),
                    (2, 3, 7), (2, 7, 6), (3, 0, 4), (3, 4, 7), (1, 2, 6), (1, 6, 5)]
        for col_name, (x0, y0, z0), (x1, y1, z1) in self.colliders:
            cy = [yup(c) for c in [(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
                                   (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]]
            pad = (-len(data)) % 4
            if pad:
                data.extend(bytes(pad))
            vbuf = b"".join(struct.pack("<3f", *c) for c in cy)
            bv = len(views)
            views.append({"buffer": 0, "byteLength": len(vbuf), "byteOffset": len(data),
                          "target": 34962, "byteStride": 12})
            data.extend(vbuf)
            pos_acc = len(accessors)
            accessors.append({"bufferView": bv, "byteOffset": 0, "componentType": 5126, "type": "VEC3",
                              "count": 8, "min": [min(c[k] for c in cy) for k in range(3)],
                              "max": [max(c[k] for c in cy) for k in range(3)]})
            ibuf = struct.pack("<36H", *[i for t in box_tris for i in t])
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
            "asset": {"version": "2.0", "generator": "Meiro Citadel Architectural Kit"},
            "scene": 0,
            "scenes": [{"name": stem, "nodes": root_nodes}],
            "nodes": nodes, "meshes": meshes, "materials": materials,
            "accessors": accessors, "bufferViews": views,
            "buffers": [{"uri": binary, "byteLength": len(data)}],
        }
        if images:
            doc["images"] = images
            doc["textures"] = textures
        (folder / binary).write_bytes(data)
        (folder / (stem + ".gltf")).write_text(json.dumps(doc, indent=2) + "\n")
        return sum(len(idx) // 3 for _, idx in self.groups.values())

    def write_colliders(self, folder: Path = KIT):
        if not self.colliders:
            return 0
        data = bytearray()
        views, accessors, nodes, meshes = [], [], [], []
        col_nodes = self._append_collider_nodes(data, views, accessors, nodes, meshes)
        stem = self.name + "_col"
        binary = stem + ".bin"
        doc = {
            "asset": {"version": "2.0", "generator": "Meiro Citadel Jolt Collision Hulls"},
            "scene": 0, "scenes": [{"name": stem, "nodes": col_nodes}],
            "nodes": nodes, "meshes": meshes, "accessors": accessors, "bufferViews": views,
            "buffers": [{"uri": binary, "byteLength": len(data)}],
        }
        (folder / binary).write_bytes(data)
        (folder / (stem + ".gltf")).write_text(json.dumps(doc, indent=2) + "\n")
        return len(self.colliders)
