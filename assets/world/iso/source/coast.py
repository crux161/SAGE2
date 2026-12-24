"""Iso surfaces and export. Source axes are Z up and distances are metres."""

import sys
from pathlib import Path

import numpy as np

KIT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(KIT.parent / "mori/source"))
from mesh import Forest, SCANS

# Share Mori's tube framing. The new material belongs to this process only.
SCANS["pine"] = "pine_bark"
STONE = {
    "tuff": "marble_cliff_06",
    "lava": "rock_face_04",
    "shingle": "seaside_rock",
    "sward": "grass_ground",
}


def norm(a):
    return a / np.maximum(np.linalg.norm(a, axis=-1, keepdims=True), 1e-18)


def sat(a):
    return np.clip(a, 0, 1)


class Coast(Forest):
    def vert(self, mat, p, n, color=(1, 1, 1), wind=0, moss=0, uv=None, tangent=None, hand=-1):
        if mat == "spray":
            # Mori's conifers occupy slots 0 and 3. Iso uses two columns.
            u, v = uv
            uv = (2 * u if u < 0.5 else 2 * u - 1, v)
        return super().vert(mat, p, n, color, wind, moss, uv, tangent, hand)

    def material(self, name, texture):
        slug = STONE.get(name.removesuffix("_wet"))
        if slug:
            wet = name.endswith("_wet")
            pbr = {
                "metallicFactor": 0,
                "roughnessFactor": 0.39 if wet else 0.94,
                "baseColorTexture": texture(slug, "diff"),
                "metallicRoughnessTexture": texture(slug, "arm"),
            }
            return {
                "name": name,
                "pbrMetallicRoughness": pbr,
                "occlusionTexture": dict(texture(slug, "arm"), strength=0.56),
                "normalTexture": dict(texture(slug, "nor_gl"), scale=0.62 if wet else 0.89),
            }, True
        if name == "pool_water":
            return {
                "name": name,
                "alphaMode": "BLEND",
                "doubleSided": True,
                "pbrMetallicRoughness": {
                    "metallicFactor": 0.06,
                    "roughnessFactor": 0.105,
                    "baseColorFactor": [0.18, 0.73, 0.81, 0.185],
                },
            }, False
        mat, textured = super().material(name, texture)
        if name in ("shell", "anemone", "wrack", "petal"):
            mat["pbrMetallicRoughness"]["roughnessFactor"] = 0.32 if name != "petal" else 0.68
            mat["doubleSided"] = True
        return mat, textured

    def stone(self, vertices, triangles, rock, *, scale=5, tide=0.82, grass=None, color=(1, 1, 1), dip=0.12):
        """Smooth weathering, split at sharp arrises and planar UV boundaries."""
        p = np.asarray(vertices, dtype=np.float64)
        tri = np.asarray(triangles, dtype=np.int32)
        a, b, c = p[tri].transpose(1, 0, 2)
        area = np.cross(b - a, c - a)
        keep = np.linalg.norm(area, axis=1) > 1e-11
        tri, fn = tri[keep], norm(area[keep])
        vn = np.zeros_like(p)
        for k in range(3):
            np.add.at(vn, tri[:, k], fn)
        vn = norm(vn)
        x, y, z = p.T
        bed = z + dip * x - 0.05 * y + 0.14 * np.sin(0.61 * x + 0.1 * y)
        bands = 0.06 * np.sin(4.6 * bed) + 0.055 * np.sin(1.6 * bed) + 0.07 * np.sin(0.49 * bed)
        if scale < 3:
            bands *= 0.35
        height = z + min(0.15, scale * 0.04) * (np.sin(1.6 * x + y) + 0.6 * np.cos(2.7 * y))
        wet = sat((tide - height) / max(0.12, min(scale * 0.13, 0.68)) + 0.5)
        algae = wet * sat(0.71 + 0.28 * np.sin(4 * x + 3 * y) + 0.23 * np.sin(2 * y - z))
        contact = sat(1 - z / 0.41)
        sward = (
            np.zeros(len(p)) if grass is None else sat((z - grass) * 1.3 + 0.25) * sat((vn[:, 2] - 0.31) * 2)
        )
        shade = 0.89 + bands + 0.054 * np.cos(0.58 * y + 0.94 * x + 0.79 * z)
        if rock == "tuff":
            shade *= 0.80 - 0.12 * (np.sin(bed * 1.17) > 0.86)
        col = shade[:, None] * np.array(color) * (1 - wet[:, None] * np.array([0.64, 0.51, 0.43]))
        col *= 1 - algae[:, None] * np.array([0.16, 0, 0.19])
        masks = np.rint(
            255 * sat(np.stack([contact, np.maximum(algae, sward), wet, np.zeros(len(p))], 1))
        ).astype(int)
        turf = (sward[tri].mean(1) > 0.49) & (fn[:, 2] > 0.57)
        parts = np.where(turf, "sward", np.where(wet[tri].mean(1) > 0.51, rock + "_wet", rock))
        # Projection in metres, with a consistent handedness on opposite faces.
        axes = np.argmax(abs(fn), axis=1)
        for name in np.unique(parts):
            table, ids = self.groups.setdefault(str(name), ({}, []))
            tint = np.outer(shade, [0.54, 0.87, 0.49]) if name == "sward" else col
            rgb = np.rint(255 * sat(tint)).astype(int)
            period = 2.2 if name == "sward" else scale
            for axis, (u, v) in enumerate(((1, 2), (0, 2), (0, 1))):
                selected = (parts == name) & (axes == axis)
                indices = tri[selected].ravel()
                if not len(indices):
                    continue
                norms = vn[indices].copy()
                face = np.repeat(fn[selected], 3, axis=0)
                hard = (norms * face).sum(1) < 0.67
                norms[hard] = face[hard]
                tangent = norm(np.cross(norms, np.eye(3)[v]))
                tangent[tangent[:, u] < 0] *= -1
                sign = np.where(np.cross(norms, tangent)[:, v] > 0, -1, 1)
                uv = p[indices][:, [u, v]] / [period, -period]

                def yup(points):
                    return points[:, [0, 2, 1]] * [1, 1, -1]

                data = np.column_stack([yup(p[indices]), yup(norms), yup(tangent), sign, uv])
                for row, idx in zip(data.tolist(), indices.tolist()):
                    key = (*row, *rgb[idx].tolist(), 255, *masks[idx].tolist())
                    ids.append(table.setdefault(key, len(table)))
