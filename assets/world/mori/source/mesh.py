"""Metre-scale Z-up surfaces. Use Kaidō's glTF layout and coordinate conversion."""

import sys
from math import cos, dist, sin, tau
from pathlib import Path

KIT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(KIT.parents[2] / "tools"))
sys.path.insert(0, str(KIT.parent / "kaido/source"))
from bake_world_props import cross, sub, unit
from craft import Model, byte, yup

UP = (0, 0, 1)
X = (1, 0, 0)
WHITE = (1, 1, 1)
BARK = ("sugi", "keyaki", "kaede")
SCANS = dict(zip(BARK, ("japanese_cedar_bark", "japanese_zelkova_bark", "trident_maple_bark")))
SCANS["stone"] = "mossy_rock"


def add(a, b, k=1):
    return a[0] + k * b[0], a[1] + k * b[1], a[2] + k * b[2]


def mul(a, k):
    return a[0] * k, a[1] * k, a[2] * k


def lerp(a, b, t):
    return add(a, sub(b, a), t)


def along(path, t):
    f = t * (len(path) - 1)
    k = min(int(f), len(path) - 2)
    return lerp(path[k], path[k + 1], f - k)


def ray(a, z=0):
    return cos(a), sin(a), z


def side(d):
    return unit(cross(UP if abs(d[2]) < 0.95 else X, d))


class Forest(Model):
    def material(self, name, texture):
        pbr = {"metallicFactor": 0, "roughnessFactor": 0.88}
        mat = {"name": name, "pbrMetallicRoughness": pbr}
        if name in SCANS:
            slug = SCANS[name]
            pbr.update(
                baseColorTexture=texture(slug, "diff"),
                metallicRoughnessTexture=texture(slug, "arm"),
                roughnessFactor=1,
            )
            mat.update(
                occlusionTexture=dict(**texture(slug, "arm"), strength=0.48),
                normalTexture=dict(**texture(slug, "nor_gl"), scale=0.82),
            )
        elif name == "moss":
            pbr.update(
                baseColorTexture=texture("Moss002_1K-JPG_Color.jpg"),
                metallicRoughnessTexture=texture("Moss002_1K-JPG_Roughness.jpg"),
                roughnessFactor=1,
            )
            mat["normalTexture"] = dict(**texture("Moss002_1K-JPG_NormalGL.jpg"), scale=0.71)
        elif name == "spray":
            mat.update(alphaMode="MASK", alphaCutoff=0.39, doubleSided=True)
            pbr.update(baseColorTexture=texture("shoots.png"), roughnessFactor=0.64)
        elif name in ("leaf", "litter", "tuft"):
            mat["doubleSided"] = True
            pbr["roughnessFactor"] = 0.62 if name == "leaf" else 0.87
        return mat, "baseColorTexture" in pbr

    def vert(self, mat, p, n, color=WHITE, wind=0, moss=0, uv=None, tangent=None, hand=-1):
        table = self.groups.setdefault(mat, ({}, []))[0]
        frame = ()
        if mat == "spray":
            frame = uv
        elif uv is not None:
            t = unit(cross(n, cross(tangent, n))) or side(n)
            frame = (*yup(t), hand, *uv)
        contact = max(0, min(1, 1 - p[2] / 0.41))
        shade = 1 - 0.32 * contact
        key = (
            *yup(p),
            *yup(n),
            *frame,
            *(byte(c * shade) for c in color),
            255,
            byte(contact),
            byte(moss),
            byte(0.12 + 0.62 * contact + 0.31 * moss),
            byte(wind),
        )
        return table.setdefault(key, len(table))

    def poly(self, mat, ids):
        faces = self.groups[mat][1]
        for i in range(2, len(ids)):
            faces.extend((ids[0], ids[i - 1], ids[i]))

    def face(self, mat, points, tint, wind=0, moss=0, colors=None, normals=None):
        n = unit(cross(sub(points[1], points[0]), sub(points[2], points[0])))
        if n:
            self.poly(
                mat,
                [
                    self.vert(mat, p, normals[i] if normals else n, colors[i] if colors else tint, wind, moss)
                    for i, p in enumerate(points)
                ],
            )


def tube(mesh, mat, path, radii, sides, *, wind=0, tint=WHITE, flare=0, cap=True):
    """Transport a radial frame along the stem. Keep bark V along the cambium."""
    prev = None
    length = 0
    axis = None
    textured = mat in SCANS or mat == "moss"
    repeats = max(1, round(radii[0] * tau / (1.2 if mat == "sugi" else 1.7)))
    for j, (p, r) in enumerate(zip(path, radii, strict=True)):
        f = j / (len(path) - 1)
        d = unit(sub(path[min(j + 1, len(path) - 1)], path[max(j - 1, 0)]))
        axis = side(d) if axis is None else unit(cross(d, cross(axis, d)))
        lateral = cross(d, axis)
        if j:
            length += dist(p, path[j - 1])
        ring, xyz = [], []
        for i in range(sides + 1):
            a = tau * (i % sides) / sides
            n = add(mul(axis, cos(a)), lateral, sin(a))
            groove = sin(7 * a + f * 2) + 0.55 * cos(5 * a + f)
            foot = flare * (1 - f) ** 6
            radius = r * (1 + (0.032 + 0.12 * foot) * groove)
            q = add(p, n, radius)
            xyz.append(q)
            uv = (repeats * i / sides, -length / (2 if mat == "sugi" else 1.8)) if textured else None
            moss = min(1, foot * 0.7 + 0.06) if mat != "moss" else 1
            color = mul(tint, 0.92 + 0.07 * groove)
            if flare:
                color = lerp(color, (0.39, 0.68, 0.27), min(0.84, moss))
            ring.append(mesh.vert(mat, q, n, color, wind * (0.6 + 0.4 * f), moss, uv, cross(d, n)))
        if prev:
            for i in range(sides):
                mesh.poly(mat, [prev[i], prev[i + 1], ring[i + 1], ring[i]])
        prev = ring
    if cap:
        for i in range(sides):
            mesh.face("heartwood", [path[-1], xyz[i], xyz[i + 1]], (0.24, 0.122, 0.065), wind)


def cushion(mesh, center, size, seed, tint=(0.67, 0.73, 0.61)):
    """Irregular overlapping moss hummocks, sunken into the support surface."""
    count = 6 if mesh.far else 10
    prev = None
    for j, (s, h) in enumerate(((0.61, -1.1), (1, -0.11), (0.68, 0.71))):
        row = []
        for i in range(count):
            a = tau * i / count
            q = s * (1 + 0.13 * sin(3 * a + seed) + 0.11 * cos(4 * a + seed))
            x, y = size[0] * q * cos(a), size[1] * q * sin(a)
            p = add(center, (x, y, size[2] * (h + 0.085 * sin(5 * a + seed))))
            n = unit((s * cos(a), s * sin(a), (-0.74, 0.13, 1.32)[j]))
            row.append(
                mesh.vert(
                    "moss",
                    p,
                    n,
                    mul(tint, 0.64 + 0.17 * j),
                    moss=1,
                    uv=(p[0] * 1.62, -p[1] * 1.62),
                    tangent=X,
                )
            )
        if prev:
            for i in range(count):
                mesh.poly("moss", [prev[i - 1], prev[i], row[i], row[i - 1]])
        prev = row
    p = add(center, UP, size[2])
    top = mesh.vert("moss", p, UP, tint, moss=1, uv=(p[0] * 1.62, -p[1] * 1.62), tangent=X)
    for i in range(count):
        mesh.poly("moss", [prev[i - 1], prev[i], top])
