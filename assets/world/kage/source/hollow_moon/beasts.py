"""The five divine beasts as monumental statues on their plinths, and the two sculptures of the painted halls."""
import inspect
import math
from functools import partial

import openvdb as vdb

import paint
import plan
from kit import *
from sdf import Clay, cached, cells, fbm3, noise3, smin

F = np.float32


def scan(name, skip="~"):
    """All vertices and triangles of a licensed scan, in its own units."""
    old = set(bpy.data.objects)
    path = str(LIBRARY / "beasts" / name)
    if name.endswith(".obj"):
        bpy.ops.wm.obj_import(filepath=path, forward_axis="Y", up_axis="Z")
    else:
        bpy.ops.import_scene.gltf(filepath=path)
    bpy.context.view_layer.update()
    new = [o for o in bpy.data.objects if o not in old]
    points, tris, n = [], [], 0
    for o in new:
        if o.type != "MESH" or skip in o.name:
            continue
        me = o.data
        v = np.empty(len(me.vertices) * 3, np.float32)
        me.vertices.foreach_get("co", v)
        me.calc_loop_triangles()
        t = np.empty(len(me.loop_triangles) * 3, np.int32)
        me.loop_triangles.foreach_get("vertices", t)
        m = np.array(o.matrix_world)
        points.append(v.reshape(-1, 3) @ m[:3, :3].T + m[:3, 3])
        tris.append(t.reshape(-1, 3) + n)
        n += len(points[-1])
    for block in {o.data for o in new if o.type == "MESH"}:
        bpy.data.meshes.remove(block)
    for o in [o for o in bpy.data.objects if o not in old]:
        bpy.data.objects.remove(o)
    return np.concatenate(points), np.concatenate(tris)


class Cast:
    """A scan poured into a distance field, to be blended, cut, mirrored and carved like any other clay shape."""

    def __init__(self, points, tris, voxel, band=6):
        points = np.asarray(points, float)
        self.lo, self.hi = points.min(0) - 2 * voxel, points.max(0) + 2 * voxel
        grid = vdb.FloatGrid.createLevelSetFromPolygons((points - self.lo) / voxel, triangles=tris.astype(np.uint32),
                                                        transform=vdb.createLinearTransform(1.0), halfWidth=float(band))
        n = np.ceil((self.hi - self.lo) / voxel).astype(int) + 2
        self.d = np.empty(n, np.float32)
        grid.copyToArray(self.d)
        self.d *= voxel
        self.voxel, self.far = voxel, band * voxel

    def __call__(self, x, y, z):
        q = [(v - F(o)) / F(self.voxel) for v, o in zip((x, y, z), self.lo)]
        inside = np.all([(v >= 0) & (v < s - 1) for v, s in zip(q, self.d.shape)], 0)
        out = np.full(x.shape, F(self.far))
        q = [v[inside] for v in q]
        i = [v.astype(np.int32) for v in q]
        f = [v - w for v, w in zip(q, i)]
        s = self.d.shape
        k, flat = (i[0] * s[1] + i[1]) * s[2] + i[2], self.d.ravel()
        a = [flat[k + o] * (1 - f[2]) + flat[k + o + 1] * f[2] for o in (0, s[2], s[1] * s[2], (s[1] + 1) * s[2])]
        out[inside] = (a[0] * (1 - f[1]) + a[1] * f[1]) * (1 - f[0]) + (a[2] * (1 - f[1]) + a[3] * f[1]) * f[0]
        return out


def relief(points, faces, passes=(6, 60)):
    """How far each point stands above (+) or below (-) its smoothed neighbourhood, in units of the typical value:
    a fine and a broad map. They drive the rubbed ridges and black hollows of every statue."""
    e = np.concatenate([faces[:, [i, (i + 1) % faces.shape[1]]] for i in range(faces.shape[1])])
    a, b = e[:, 0], e[:, 1]
    n = len(points)
    count = np.bincount(a, minlength=n) + np.bincount(b, minlength=n) + 1e-9
    c = [points[faces[:, i]] for i in range(3)]
    face = np.cross(c[1] - c[0], c[2] - c[0])
    normal = np.stack([sum(np.bincount(faces[:, i], face[:, k], n) for i in range(faces.shape[1])) for k in range(3)], 1)
    normal /= np.linalg.norm(normal, axis=1, keepdims=True) + 1e-12
    q, out = points.copy(), []
    for step in range(max(passes)):
        q = np.stack([(np.bincount(a, q[b, k], n) + np.bincount(b, q[a, k], n)) / count for k in range(3)], 1)
        if step + 1 in passes:
            d = ((points - q) * normal).sum(1)
            out.append(np.clip(d / (np.abs(d).mean() * 2.5 + 1e-9), -1, 1))
    return out


def finish(points, faces, soften=0.6):
    """The largest connected piece, one gentle smoothing pass against voxel steps, then the relief maps."""
    root = np.arange(len(points))
    while True:                                                # every point adopts the lowest number it is joined to
        low = root[faces].min(1)
        new = root.copy()
        for i in range(faces.shape[1]):
            np.minimum.at(new, faces[:, i], low)
        new = new[new]
        if np.array_equal(new, root):
            break
        root = new
    keep = root == np.bincount(root).argmax()
    faces = (np.cumsum(keep) - 1)[faces[keep[faces[:, 0]]]].astype(np.int32)
    points = points[keep]
    e = np.concatenate([faces[:, [i, (i + 1) % faces.shape[1]]] for i in range(faces.shape[1])])
    n = len(points)
    count = np.bincount(e[:, 0], minlength=n) + np.bincount(e[:, 1], minlength=n) + 1e-9
    mean = np.stack([(np.bincount(e[:, 0], points[e[:, 1], k], n) + np.bincount(e[:, 1], points[e[:, 0], k], n)) / count for k in range(3)], 1)
    points = points + (mean - points) * soften
    return (points, faces, *relief(points, faces))


def scales(u, v):
    """Overlapping rounded scales, 0..1 high: u counts scales across, v counts rows towards the free edge."""
    best = np.zeros(u.shape, F)
    todo = np.ones(u.shape, bool)
    row = np.floor(v)
    for j in (row - 1, row):                                   # the row nearer the head lies on top
        du = u + F(0.5) * (j % 2)
        du = du - np.floor(du) - F(0.5)
        edge = F(1.62) - F(2.2) * du * du - (v - j)            # rows from here to the scale's rounded free edge
        on = todo & (edge > 0)
        h = F(0.30) + F(0.62) * (v - j) / F(1.62) + F(0.12) * (1 - np.abs(du) * 4).clip(0, 1)
        best[on] = (h * np.minimum(edge / F(0.16), 1) ** F(0.5))[on]
        todo &= ~on
    return best


def plates(x, y, z, size, seed, tilt=0.45):
    """Irregular rounded scales 0..1 high, each lapping the one below: Worley cells, higher towards their lower edge."""
    p = [q / F(s) for q, s in zip((x, y, z), np.broadcast_to(size, 3))]
    at = [np.floor(q).astype(np.int64) for q in p]
    d1, d2, low = np.full(x.shape, F(9)), np.full(x.shape, F(9)), np.zeros(x.shape, F)
    for i in (-1, 0, 1):
        for j in (-1, 0, 1):
            for k in (-1, 0, 1):
                a, b, c = at[0] + i, at[1] + j, at[2] + k
                e = [q + F(0.5) + F(0.72) * (core._hash(a + c * 7919, b, seed + s).astype(F) - F(0.5)) - v for q, v, s in zip((a, b, c), p, (0, 101, 202))]
                d = e[0] ** 2 + e[1] ** 2 + e[2] ** 2
                near = d < d1
                d2 = np.where(near, d1, np.minimum(d2, d))
                d1, low = np.where(near, d, d1), np.where(near, e[2], low)
    gap = np.sqrt(d2) - np.sqrt(d1)
    return smooth(0.0, 0.15, gap) ** F(0.6) * np.sqrt((1 - F(1.9) * d1).clip(0, 1)) * (F(1 - tilt) + F(tilt) * (low + F(0.6)).clip(0, 1))


def horn(clay, path, radius, k=0.0, mirror=True, flat=None, n=8):
    """Curved, tapering spike through a few points; radius per point."""
    p = bezier(path, n)
    r = np.interp(np.linspace(0, 1, len(p)), np.linspace(0, 1, len(path)), radius)
    clay.limb(p, np.maximum(r, 0.012), k, mirror, flat)


class Blade:
    """Flat, sharp-edged plate drawn in the x-z plane between an outer and an inner edge (both from tip to root), raised
    to a crisp ridge: `rise` is the slope of the two facets, `cap` the greatest half thickness, y0(x, z) its middle."""

    def __init__(self, outer, inner, rise=(0.45, 0.8), cap=1.0, y0=lambda x, z: 0 * x, round=False, soft=0.06):
        self.edges = [np.asarray(e, float) for e in (outer, inner)]
        self.loop = np.concatenate([self.edges[0], self.edges[1][::-1]])
        self.rise, self.cap, self.y0, self.round, self.soft = rise, cap, y0, round, soft

    @staticmethod
    def away(p, x, z, closed=False):
        q = np.roll(p, -1, 0) if closed else p[1:]
        best = np.full(x.shape, F(1e9))
        for a, b in zip(p, q):
            e = b - a
            h = np.clip(((x - F(a[0])) * F(e[0]) + (z - F(a[1])) * F(e[1])) / F(max(e @ e, 1e-9)), 0, 1)
            best = np.minimum(best, (x - F(a[0]) - h * F(e[0])) ** 2 + (z - F(a[1]) - h * F(e[1])) ** 2)
        return np.sqrt(best)

    def plan(self, x, z):
        """Distances to the outer and inner edge, distance to the rim (negative outside) and half thickness."""
        a, b = (self.away(e, x, z) for e in self.edges)
        inside = np.zeros(x.shape, bool)
        for p, q in zip(self.loop, np.roll(self.loop, -1, 0)):
            if p[1] != q[1]:
                inside ^= ((p[1] > z) != (q[1] > z)) & (x < F((q[0] - p[0]) / (q[1] - p[1])) * (z - F(p[1])) + F(p[0]))
        d = np.where(inside, F(1), F(-1)) * self.away(self.loop, x, z, True)
        if self.round:
            q = (d / F(self.cap)).clip(0, 1)
            h = F(self.cap) * np.sqrt(q * (2 - q))
        else:
            h = np.minimum(smin(F(self.rise[0]) * a, F(self.rise[1]) * b, self.soft), F(self.cap)).clip(0)
        return a, b, d, np.where(inside, h + F(0.035), 0)

    def __call__(self, x, y, z):
        solid = x.ndim == 3
        u, v = (x[:, 0], z[:, 0]) if solid else (x, z)
        _, _, d, h = self.plan(u, v)
        mid = self.y0(u, v)
        if solid:
            d, h, mid = d[:, None], h[:, None], mid[:, None]
        off = y - mid
        over = np.abs(off) - h
        steep = 1.0 if self.round else 1 / math.hypot(1, max(self.rise))
        return np.where(d > 0, np.maximum(over * F(steep), -d), np.sqrt(np.minimum(d, 0) ** 2 + np.maximum(over, 0) ** 2)).astype(F)

    def front(self, x, z):
        """y of the front face over points of the drawing."""
        x, z = np.atleast_1d(np.asarray(x, F)), np.atleast_1d(np.asarray(z, F))
        return self.y0(x, z) - self.plan(x, z)[3]

    def add(self, clay, k=0.0, mirror=False):
        p, w = self.loop, self.cap + 0.1
        grid = np.meshgrid(*(np.linspace(p[:, i].min(), p[:, i].max(), 9) for i in (0, 1)))
        mid = self.y0(*(g.astype(F) for g in grid))
        clay.shape(self, (p[:, 0].min(), mid.min() - w, p[:, 1].min()), (p[:, 0].max(), mid.max() + w, p[:, 1].max()), k, mirror)
        return self


# ---- Vermilion Bird ---------------------------------------------------------------------------------------
def drawn(points):
    """Pixels of the enlarged detail of painting 3 -> metres over the plinth (x, z); see SPEC 5.2."""
    p = np.asarray(points, float)
    return np.c_[(p[:, 0] - 442) / 34.7, (862 - p[:, 1]) / 34.6]


def phoenix_mesh(voxel):
    """The lyre of claws of painting 3, 23.8 m high, feet at 0, facing -y: every outline traced from the painting. Long
    ridged blades flow into one black body; raised ribs, breast and beak carry the crimson, which the third map marks."""
    line = lambda p, n=9: bezier(drawn(p), n)
    cup = lambda x, z: F(-0.3) - F(2.0) * smooth(3.0, 10.0, np.abs(x)) + 0 * z
    sway = lambda x, z: cup(x, z) + F(1.1) * smooth(9, 15, z) - F(1.9) * smooth(15, 24, z)       # tall feathers bow back, tips return
    main = Blade(line([(326, 38), (319, 80), (316, 120), (303, 180), (278, 232), (247, 285), (232, 330), (224, 390), (224, 440), (232, 500), (252, 560), (290, 615), (345, 670), (420, 730)]),
                 line([(330, 36), (346, 90), (352, 140), (347, 200), (330, 265), (310, 315), (292, 360), (284, 410), (285, 460), (297, 510), (318, 548), (350, 580), (382, 594), (425, 650)]), (0.60, 0.90), 1.45, sway, soft=0.30)
    two = Blade(line([(224, 228), (205, 265), (194, 310), (189, 360), (190, 410), (197, 460), (212, 510), (240, 560), (285, 640)]),
                line([(226, 230), (226, 280), (224, 330), (223, 380), (227, 430), (238, 490), (275, 555), (330, 640)]), (0.85, 0.75), 0.95, lambda x, z: sway(x, z) - F(0.35), soft=0.15)
    three = Blade(line([(142, 354), (131, 385), (132, 420), (138, 460), (155, 510), (178, 552), (215, 610), (275, 670)]),
                  line([(146, 356), (158, 405), (180, 445), (198, 478), (224, 510), (270, 560), (330, 640)]), (0.80, 0.60), 1.15, lambda x, z: cup(x, z) - F(0.6) * smooth(8, 14.5, z), soft=0.20)
    four = Blade(line([(105, 497), (110, 520), (122, 555), (140, 595), (165, 632), (190, 662), (240, 700), (300, 725)]),
                 line([(109, 498), (128, 530), (150, 555), (175, 575), (205, 588), (250, 612), (320, 660)]), (0.70, 0.75), 1.25, lambda x, z: cup(x, z) - F(0.7) * smooth(6.5, 10.6, z), soft=0.20)
    half = np.concatenate([drawn([(442, 640), (400, 636), (350, 626), (290, 622), (240, 622), (200, 630)]), line([(186, 660), (205, 682), (245, 706), (300, 735), (345, 766), (370, 805), (388, 866)])])
    bowl = Blade(half, half * (-1, 1), cap=1.40, y0=cup, round=True)
    neck = Blade(drawn([(408, 500), (402, 540), (380, 600), (392, 680), (420, 740)]), drawn([(478, 490), (487, 540), (508, 600), (492, 680), (464, 740)]), cap=0.95, y0=lambda x, z: 0 * x - F(0.45), round=True)
    breast = Blade(drawn([(436, 546), (425, 570), (417, 600), (403, 640), (418, 682), (437, 720)]), drawn([(436, 546), (444, 570), (453, 600), (467, 640), (455, 682), (437, 720)]), (0.95, 0.95), 1.1, lambda x, z: 0 * x - F(1.45))
    lower = Blade(drawn([(412, 762), (440, 822)]), drawn([(412, 762), (440, 754), (463, 760), (440, 822)]), (0.7, 0.7), 0.6, lambda x, z: 0 * x - F(1.58))
    skull = Blade(np.concatenate([line([(455, 336), (448, 378), (436, 425), (415, 460), (398, 480), (387, 494)], 6), drawn([(389, 502), (398, 510), (408, 522), (412, 545), (436, 566)])]),
                  np.concatenate([line([(457, 336), (462, 380), (466, 420), (470, 455)], 6), drawn([(478, 480), (482, 510), (474, 545), (436, 566)])]), (0.80, 0.80), 1.10, lambda x, z: F(-0.95) + F(0.02) * z, soft=0.05)
    crest = Blade(drawn([(438, 552), (432, 505), (445, 430), (456, 336)]), drawn([(438, 552), (450, 505), (456, 430), (456, 336)]), (1.2, 1.2), 0.5, lambda x, z: F(-1.80) + F(0.03) * (z - 9))
    c, ribs = Clay(), Clay()
    bowl.add(c)
    neck.add(c, 0.9)
    main.add(c, 0.7, True)
    for b in (two, three, four):
        b.add(c, 0.35, True)
    for path, r in ((((247, 540), (250, 580), (262, 616), (308, 648), (348, 664), (385, 690)), (.04, .11, .14, .12, .09, .03)), (((310, 572), (338, 612), (366, 645)), (.04, .09, .03)), (((205, 500), (238, 522), (268, 545)), (.04, .08, .03))):       # raised ribs of the shoulders
        p = drawn(path).astype(F)
        for back in (1, -1):
            q = [(x, y, z) for (x, z), y in zip(p, cup(p[:, 0], p[:, 1]) - back * np.max([b.plan(p[:, 0], p[:, 1])[3] for b in (bowl, main, two, three)], 0))]
            for pen in (c, ribs):
                horn(pen, q, r, 0.10)
    lower.add(c, 0.03)
    skull.add(c, 0.15)
    crest.add(c, 0.05)
    breast.add(c, 0.02)
    eye = drawn([(408, 494), (432, 480)])
    for side in (-1, 1):                                                         # slit eyes under a heavy brow, on both cheeks
        y = lambda p: float(skull.front(*p)[0]) if side < 0 else 2 * float(skull.y0(np.float32(p[0]), np.float32(p[1]))) - float(skull.front(*p)[0])
        c.cut.limb([(eye[0][0], y(eye[0]), eye[0][1]), (eye[1][0], y(eye[1]), eye[1][1])], [0.07, 0.16], 0.03)
    points, faces, fine, broad = finish(*c.mesh(voxel), 0.5)
    # crimson runs down the outer half of each feather and narrows towards the root, where all is black
    x, y, z = points.T.astype(F)
    ax, red, best = -np.abs(x), np.zeros(len(x), F), np.full(len(x), F(9))
    band = lambda a, i, share: smooth(share + F(0.10), share - F(0.10), a / (a + i + F(1e-6)))
    rim = lambda q, w: smooth(w, 0.3 * w, q)
    for b, twin, paint_ in ((bowl, 0, lambda a, i, d: 0.8 * rim(d, 0.20) * smooth(6.6, 7.6, z) * (np.abs(x) < 4)),
                            (neck, 0, lambda a, i, d: rim(d, 0.22) * smooth(6.5, 7.5, z)),
                            (main, 1, lambda a, i, d: np.maximum(band(a, i, np.interp(z, [6.5, 8.5, 12, 15, 18, 21, 24], [0.0, 0.20, 0.30, 0.62, 0.82, 0.92, 1.1]).astype(F)), 0.9 * rim(i, 0.16) * smooth(7, 8, z))),
                            (two, 1, lambda a, i, d: np.maximum(band(a, i, np.interp(z, [9.5, 12, 15, 18.4], [0.0, 0.45, 0.70, 1.2]).astype(F)), 0.6 * rim(i, 0.12))),
                            (three, 1, lambda a, i, d: np.maximum(band(a, i, np.interp(z, [8, 10, 12.5, 14.7], [0.0, 0.18, 0.55, 1.2]).astype(F)), 0.8 * rim(i, 0.18))),
                            (four, 1, lambda a, i, d: np.maximum(band(i, a, np.interp(z, [7.7, 8.2, 9.5, 10.6], [0.0, 0.30, 0.50, 1.2]).astype(F)), 0.6 * rim(a, 0.12) * smooth(6, 7, z))),
                            (breast, 0, lambda a, i, d: 1 + 0 * a), (lower, 0, lambda a, i, d: 0.75 + 0 * a),
                            (skull, 0, lambda a, i, d: np.maximum(smooth(0.03, -0.05, a - i), rim(i, 0.2))), (crest, 0, lambda a, i, d: 1 + 0 * a)):
        u = ax if twin else x
        on = np.abs(b(u, y, z))
        take = on < best - 0.004
        a, i, d, _ = b.plan(u, z)
        red = np.where(take, paint_(a, i, d), red)
        best = np.where(take, on, best)
    red = np.maximum(red, smooth(0.10, 0.03, ribs.field(x, y, z, 0.05, points.min(0), points.max(0))) * smooth(0.02, 0.10, np.abs(bowl(x, y, z))))
    return points, faces, fine, broad, np.clip(red, 0, 1)


# ---- Azure Dragon -----------------------------------------------------------------------------------------
PEARL = (1.05, -8.42, 9.42), 1.02                                # over the scan's own, dented one
SLOPE, CLIMB = math.radians(27), math.radians(19)              # of the scan as posed for sculpting, and of its crag


def dragon_scan():
    """The Thunk3D dragon in metres: climbing, head towards -y, the ridge under it through the origin."""
    p, t = scan("dragon_thunk_pearl.glb")
    n = Vector((0.638, 0.346, 0.688)).normalized()             # its roof bar's upper face lies at -374.5 along this normal
    turn = n.rotation_difference(Vector((math.sin(SLOPE), 0, math.cos(SLOPE)))).to_matrix()
    p = p + np.array(n) * 374.5
    p = (p - (p.mean(0) - np.array(n) * (p.mean(0) @ np.array(n)))) * 0.14
    return p @ np.array(Matrix.Rotation(math.pi / 2, 3, "Z") @ turn).T, t


def dragon_mesh(voxel):
    """17 m from the crag's foot to the antlers. The scan's stumps of horn grow into swept antlers; whiskers and mane
    locks are added. Third map: gilding; fourth: the pearl."""
    p, t = dragon_scan()
    body = Cast(p, t, max(voxel, 0.03), 6)
    c, gold = Clay(), Clay()
    c.shape(lambda x, y, z: np.maximum(body(x, y, z), F(0.05) - (z * F(math.cos(SLOPE)) + y * F(math.sin(SLOPE)))), body.lo, body.hi)
    for s in (-1, 1):
        at = lambda *q: [(1.12 + s * a, b, h) for a, b, h in q]
        for path, r in ((at((0.55, 0.35, 10.2), (0.72, 1.0, 10.95), (1.15, 2.2, 11.75), (1.55, 3.5, 12.05), (1.55, 4.7, 12.55), (1.25, 5.6, 13.5)), (.30, .24, .20, .17, .12, .03)),
                        (at((0.98, 1.75, 11.5), (1.25, 2.0, 12.2), (1.25, 2.5, 13.1)), (.17, .14, .03)),
                        (at((1.52, 3.3, 12.0), (1.95, 3.8, 12.5), (2.1, 4.5, 13.2)), (.16, .12, .03)),
                        (at((0.75, 1.1, 11.0), (1.25, 1.2, 11.15), (1.75, 1.6, 11.6)), (.15, .11, .03)),
                        (at((0.95, 0.6, 9.7), (1.5, 1.6, 9.8), (1.75, 2.8, 10.3), (1.6, 3.7, 11.2)), (.28, .26, .17, .03)),     # mane locks
                        (at((1.0, 0.9, 9.1), (1.5, 2.0, 8.9), (1.7, 3.1, 9.3), (1.6, 4.0, 10.1)), (.28, .25, .16, .03)),
                        (at((0.8, 1.2, 8.6), (1.2, 2.2, 8.1), (1.3, 3.3, 8.4), (1.2, 4.1, 9.1)), (.26, .22, .14, .03)),
                        (at((0.45, -2.35, 11.2), (0.95, -2.9, 10.9), (1.6, -3.2, 10.0), (1.9, -2.7, 8.8), (2.35, -2.3, 8.0), (2.9, -2.9, 7.6)), (.12, .13, .11, .09, .07, .03))):
            for pen in (c, gold):
                horn(pen, path, r, 0.10, False, n=10)
    horn(c, [(1.1, 1.0, 10.3), (1.1, 2.0, 10.7), (1.1, 3.0, 10.7), (1.1, 3.9, 11.1)], (.30, .28, .18, .03), 0.12, False)
    c.ball(*PEARL)
    points, faces, fine, broad = finish(*c.mesh(voxel), 0.3)
    x, y, z = points.T.astype(F)
    near = gold.field(x, y, z, 0.05, points.min(0), points.max(0))
    tint = smooth(0.10, 0.0, near)
    pearl = smooth(0.03, 0.01, np.abs(np.linalg.norm(points - PEARL[0], axis=1) - PEARL[1]))
    level = z * math.cos(SLOPE) + y * math.sin(SLOPE)
    crest = smooth(0.25, 0.8, broad) * smooth(3.0, 4.5, level)                    # spines, brows, jaw and claws rubbed to the gold
    hand = smooth(1.9, 1.5, np.linalg.norm(points - (1.05, -8.0, 9.2), axis=1))
    fan = smooth(8.6, 10.5, y) * smooth(0.0, 0.5, broad)
    return points, faces, fine, broad, np.maximum.reduce([tint, 0.8 * crest, hand, fan]) * (1 - pearl), pearl


# ---- Black Tortoise and its snake -------------------------------------------------------------------------
def bake(clay, voxel, xf):
    """A sculpted part turned into a Cast after moving it by a matrix."""
    p, q = clay.mesh(voxel)
    return Cast(p @ np.array(xf)[:3, :3].T + np.array(xf)[:3, 3], np.concatenate([q[:, [0, 1, 2]], q[:, [0, 2, 3]]]), voxel, 8)


def looking(at, to, roll=0.0):
    """Matrix that puts a head modelled facing -y at a point, looking to another."""
    q = (Vector(to) - Vector(at)).to_track_quat("-Y", "Z").to_matrix().to_4x4()
    return Matrix.Translation(at) @ q @ Matrix.Rotation(roll, 4, "Y")


def tortoise_head():
    """Hooked beak, heavy brows, spikes swept back from the cheeks; origin in the skull."""
    c = Clay()
    c.ball((0, 0, 0), (1.12, 1.45, 0.92))
    c.ball((0, -0.75, 0.10), (0.92, 1.25, 0.62), 0.3)
    c.limb([(0, -1.0, 0.28), (0, -1.85, 0.16), (0, -2.30, -0.22), (0, -2.42, -0.72)], [0.66, 0.46, 0.26, 0.04], 0.25)
    c.cut.limb([(0, -2.6, -0.62), (0, -1.6, -0.50), (0, -0.2, -0.42)], [0.23, 0.17, 0.03], 0.04, flat=((1, 0, 0), 0.10))
    c.limb([(0, 0.0, -0.70), (0, -1.0, -0.93), (0, -1.85, -1.00)], [0.60, 0.44, 0.17], 0.08)
    c.cut.ball((0.92, -1.00, 0.28), (0.32, 0.40, 0.30), 0.10, True)
    c.ball((0.76, -0.98, 0.28), 0.29, mirror=True)
    c.limb([(0.18, -1.72, 0.62), (0.66, -1.30, 0.72), (1.02, -0.75, 0.74), (1.14, 0.10, 0.66)], [0.10, 0.17, 0.19, 0.08], 0.08, True)
    c.limb([(0, -1.6, 0.68), (0, -0.6, 0.98), (0, 0.6, 0.98)], [0.10, 0.17, 0.12], 0.12)
    c.cut.ball((0.16, -2.12, 0.24), 0.08, 0.04, True)                             # nostrils
    for path, r in (([(0.88, 0.0, 0.62), (1.35, 0.8, 1.05), (1.55, 1.7, 1.75)], (.30, .22, .03)),
                    ([(1.0, 0.1, 0.15), (1.55, 0.9, 0.25), (1.85, 1.75, 0.65)], (.30, .22, .03)),
                    ([(0.92, 0.1, -0.35), (1.40, 0.8, -0.55), (1.62, 1.5, -0.40)], (.26, .18, .03))):
        horn(c, path, r, 0.12)
    horn(c, [(0, 0.5, 0.85), (0, 1.2, 1.25), (0, 1.9, 2.0)], (.34, .24, .03), 0.12, False, ((1, 0, 0), 0.6))

    def scutes(x, y, z):
        d1, d2, _ = cells(np.abs(x) * 2.1, y * 2.1, z * 2.1, 4, 0.7)
        return F(0.05) * smooth(0.02, 0.16, d2 - d1) * smooth(-1.5, -1.0, y) * smooth(0.40, 0.55, np.sqrt((np.abs(x) - F(0.8)) ** 2 + (y + F(0.98)) ** 2 + (z - F(0.28)) ** 2))
    return c.detail(scutes, 0.06)


def snake_head():
    """Viper with open jaws, fangs, forked tongue and a swept crest; origin at the jaw joint."""
    c = Clay()
    c.ball((0, -0.25, 0.28), (0.92, 1.20, 0.52))
    c.ball((0, -1.25, 0.24), (0.56, 0.95, 0.36), 0.35)
    c.ball((0, 0.75, 0.0), (0.80, 0.95, 0.78), 0.4)
    c.cut.limb([(0, -2.3, -0.22), (0, -0.6, -0.16)], [0.30, 0.10], 0.06, flat=((1, 0, 0), 0.2))
    c.limb([(0, 0.35, -0.30), (0, -0.7, -0.66), (0, -1.70, -0.98)], [0.52, 0.40, 0.20], 0.12, flat=((0, 0.3, 1), 0.6))
    c.cut.limb([(0, -0.4, -0.38), (0, -1.60, -0.80)], [0.26, 0.14], 0.05)
    c.cut.ball((0.76, -0.86, 0.38), (0.22, 0.28, 0.20), 0.08, True)
    c.ball((0.66, -0.84, 0.38), 0.20, mirror=True)
    c.limb([(0.16, -1.80, 0.50), (0.46, -1.25, 0.60), (0.74, -0.70, 0.66), (0.92, 0.10, 0.56)], [0.06, 0.12, 0.15, 0.06], 0.06, True)
    horn(c, [(0.27, -1.78, 0.06), (0.27, -1.86, -0.24), (0.25, -1.70, -0.62)], (.11, .08, .02), 0.04)
    horn(c, [(0.17, -1.56, -0.86), (0.18, -1.60, -0.60)], (.08, .02), 0.03)
    horn(c, [(0, 0.1, -0.30), (0, -1.4, -0.48), (0, -2.2, -0.62), (0, -2.7, -0.52)], (.13, .10, .08, .06), 0.05, False)
    horn(c, [(0, -2.62, -0.55), (0.12, -2.95, -0.40), (0.30, -3.25, -0.42)], (.06, .05, .02), 0.03)
    for path, r in (([(0.60, 0.0, 0.62), (0.95, 0.75, 1.00), (1.10, 1.55, 1.75)], (.24, .17, .03)), ([(0.82, 0.2, 0.15), (1.25, 0.9, 0.35), (1.45, 1.65, 0.85)], (.24, .17, .03)),
                    ([(0.70, 0.3, -0.35), (1.02, 1.0, -0.42), (1.16, 1.65, -0.15)], (.20, .14, .03))):
        horn(c, path, r, 0.10)
    horn(c, [(0, -0.2, 0.70), (0, 0.6, 1.20), (0, 1.5, 2.05)], (.26, .20, .03), 0.12, False, ((1, 0, 0), 0.6))

    def scutes(x, y, z):
        d1, d2, _ = cells(np.abs(x) * 3.4, y * 3.0, z * 3.4, 7, 0.6)
        return F(0.030) * smooth(0.02, 0.16, d2 - d1) * smooth(-0.1, 0.1, z)
    return c.detail(scutes, 0.04)


HEADS = dict(tortoise=((0.4, -8.7, 8.9), (-5.0, -7.8, 12.0)), snake=((-5.9, -5.7, 13.2), (0.0, -9.0, 9.6)))     # where, looking at
SHELL = np.array((0, 1.1, 4.2)), np.array((4.9, 6.1, 5.0))                            # centre and half axes of the dome


def scutes(x, y):
    """Plates of the shell in plan: distance to the nearest seam, and the share of the way from seam to middle."""
    sites = [(0, q) for q in (-3.7, -1.5, 0.9, 3.3, 5.5)] + [(e * 2.75, q) for e in (-1, 1) for q in (-2.7, -0.3, 2.1, 4.5)]
    sites += [(e * 5.0 * math.cos(a), 1.1 + 6.2 * math.sin(a)) for e in (-1, 1) for a in np.radians(np.arange(-82, 90, 16.4))]
    d = np.stack([(x - F(a)) ** 2 + (y - F(b)) ** 2 for a, b in sites])
    k = np.argsort(d, 0)[:2]
    d1, d2 = (np.take_along_axis(d, k[i:i + 1], 0)[0] for i in (0, 1))
    s = np.array(sites, F)
    apart = np.linalg.norm(s[k[0]] - s[k[1]], axis=-1)
    seam = (d2 - d1) / (2 * apart)
    return seam, seam / (seam + np.sqrt(d1) + F(1e-6))


def tortoise_body(voxel):
    """Domed shell with stepped, bossed scutes over a flared rim, on four pillars of legs; the neck turns to the snake."""
    c, (at, half) = Clay(), SHELL
    dome = lambda x, y, z: (np.sqrt(((x - F(at[0])) / F(half[0])) ** 2 + ((y - F(at[1])) / F(half[1])) ** 2 + ((z - F(at[2])) / F(half[2])) ** 2) - 1) * F(4.4)
    c.shape(lambda x, y, z: np.maximum(dome(x, y, z), F(3.85) - z), at - half, at + half)
    ring = [(5.05 * math.cos(a), 1.1 + 6.25 * math.sin(a), 3.95 + 0.25 * math.cos(2 * a)) for a in np.linspace(0, math.tau, 49)]
    c.limb(ring, 0.42, 0.35, flat=((0, 0, 1), 0.75))                                # flared rim
    c.ball((0, 0.9, 3.7), (4.35, 5.4, 1.45), 0.2)                                  # plastron
    for x, y, u, v in ((3.9, -3.9, 2.9, -2.4), (3.8, 5.3, 2.8, 4.2)):
        c.limb([(u, v, 3.7), (x, y, 2.5), (x + 0.05, y - 0.1, 0.75)], [1.45, 1.12, 1.02], 0.4, True)
        c.ball((x + 0.05, y - 0.25, 0.35), (1.25, 1.30, 0.55), 0.3, True)
        for k in (-1.5, -0.5, 0.5, 1.5):
            a = math.radians(26 * k + (8 if y < 0 else 12))
            q = lambda r, z: (x + 0.05 + r * math.sin(a), y - 0.25 - r * math.cos(a), z)
            c.limb([q(0.7, 0.55), q(1.25, 0.50), q(1.45, 0.32)], [0.36, 0.38, 0.28], 0.08, True)
            horn(c, [q(1.42, 0.52), q(1.72, 0.44), q(2.0, 0.03)], [.24, .22, .03], 0.04)
    c.limb([(0, 6.3, 3.6), (0.3, 7.6, 2.6), (1.1, 8.3, 1.3), (2.2, 8.2, 0.55)], [0.8, 0.6, 0.38, 0.05], 0.3)      # tail
    c.limb([(0, -2.6, 4.0), (0, -4.6, 4.5)], [2.1, 1.75], 0.4)
    neck = neck_line()
    c.limb(neck, np.interp(np.linspace(0, 1, len(neck)), [0, 0.35, 0.8, 1], [1.75, 1.55, 1.18, 1.05]), 0.5)

    def skin(x, y, z):
        e = np.sqrt((x / F(5.45)) ** 2 + ((y - F(1.1)) / F(6.65)) ** 2)             # 1 at the rim's outer edge
        shell = smooth(3.75, 3.95, z) * (e < 1.02) * smooth(0.55, 0.35, dome(x, y, z))
        seam, share = scutes(x, y)
        steps = share * F(5.0)                                                      # growth rings, cut in five steps
        steps = (np.floor(steps) + smooth(0.68, 1.0, steps - np.floor(steps))) / F(5.0)
        plate = F(-0.22) * smooth(0.14, 0.03, seam) + F(0.36) * steps + F(0.16) * smooth(0.80, 1.0, share) + F(0.02) * noise3(x * 3, y * 3, z * 3, 5)
        d, run, side, front = along(neck[::4], x, y, z)
        far = np.sqrt((x - F(HEADS["tortoise"][0][0])) ** 2 + (y - F(HEADS["tortoise"][0][1])) ** 2 + (z - F(HEADS["tortoise"][0][2])) ** 2)
        bib = (d < 2.3) * smooth(1.2, 1.9, run) * smooth(1.45, 1.9, far) * (y < -4.4)
        throat = smooth(0.15, 0.32, front)                                          # broad plates down the throat, scales behind
        q = run / F(0.62)
        q = q - np.floor(q)
        hide = throat * F(0.15) * (1 - (F(2) * q - 1) ** 6) + (1 - throat) * F(0.12) * scales(side * F(24 / math.tau), run / F(-0.44))
        legs = F(0.13) * plates(np.abs(x), y, z, (0.66, 0.66, 0.52), 11) * smooth(0.7, 1.1, z) * (z < 4.3)
        return (plate * shell + (1 - shell) * np.where(bib > 0, hide * bib, legs * (1 - (d < 1.9) * (y < -4.4)))).astype(F)
    c.detail(skin, 0.62)
    return c


def neck_line():
    return bezier([(0.0, -3.6, 4.4), (0.5, -6.0, 4.7), (1.5, -8.0, 5.7), (2.1, -8.9, 7.1), (1.6, -8.8, 8.4), HEADS["tortoise"][0]], 8)


def along(path, x, y, z):
    """For points near a polyline: distance, length run, angle round it from its back, and how squarely they face forward."""
    d, run, s = np.full(x.shape, F(9e9)), np.zeros(x.shape, F), 0.0
    off = [np.zeros(x.shape, F) for _ in range(3)]
    tan = [np.zeros(x.shape, F) for _ in range(3)]
    for a, b in zip(path, path[1:]):
        e = b - a
        size = np.linalg.norm(e)
        h = np.clip(((x - F(a[0])) * F(e[0]) + (y - F(a[1])) * F(e[1]) + (z - F(a[2])) * F(e[2])) / F(e @ e), 0, 1)
        o = [p - F(a[i]) - h * F(e[i]) for i, p in enumerate((x, y, z))]
        q = o[0] ** 2 + o[1] ** 2 + o[2] ** 2
        on = q < d
        d, run = np.where(on, q, d), np.where(on, F(s) + h * F(size), run)
        off, tan = [np.where(on, p, q_) for p, q_ in zip(o, off)], [np.where(on, F(e[i] / size), tan[i]) for i in range(3)]
        s += size
    d = np.sqrt(d)
    ahead = (F(-0.55), F(-0.80), F(-0.25))                                          # the throat is turned to the visitor
    dot = sum(ahead[i] * tan[i] for i in range(3))
    ahead = [ahead[i] - dot * tan[i] for i in range(3)]
    size = np.sqrt(sum(q ** 2 for q in ahead)) + F(1e-6)
    ahead = [q / size for q in ahead]
    cross = [tan[1] * ahead[2] - tan[2] * ahead[1], tan[2] * ahead[0] - tan[0] * ahead[2], tan[0] * ahead[1] - tan[1] * ahead[0]]
    f, g = (sum(off[i] * v[i] for i in range(3)) / (d + F(1e-6)) for v in (ahead, cross))
    return d, run, np.arctan2(g, -f), f - F(0.45)


def tortoise_mesh(voxel):
    """Third map: the eyes."""
    c, (at, to) = tortoise_body(voxel), HEADS["tortoise"]
    xf = looking(at, to) @ Matrix.Scale(1.42, 4)
    head = bake(tortoise_head(), 0.03, xf)
    c.shape(head, head.lo, head.hi, 0.22)
    points, faces, fine, broad = finish(*c.mesh(voxel), 0.3)
    eyes = np.array([xf @ Vector((s * 0.76, -0.98, 0.28)) for s in (-1, 1)])
    return points, faces, fine, broad, np.maximum.reduce([smooth(0.45, 0.42, np.linalg.norm(points - e, axis=1)) for e in eyes])


def coil(body):
    """Centre line, radius and belly direction of the snake: from the tail low on the flank, two and a half times round the
    shell and under the belly between the legs, then up beside the shell to strike at the tortoise's head."""
    line = bezier(np.array([(930, 6.6, .10), (900, 6.0, .22), (855, 5.3, .40), (810, 4.5, .55), (765, 3.8, .66), (720, 3.3, .74), (675, 2.9, .80), (630, 2.5, .84), (585, 2.2, .88),
                            (540, 1.8, .90), (495, 1.0, .92), (450, -.1, .92), (405, -1.2, .92), (360, -1.7, .92), (315, -1.5, .92), (270, -.9, .92), (235, -.7, .92), (205, -.7, .92)]), 6)
    path, belly = [], []
    for a, y, r in line:
        d = np.array([math.cos(math.radians(a)), 0, math.sin(math.radians(a))])
        s = np.arange(9.0, 0.5, -0.04)
        q = (np.array([0.0, y, 4.2]) + s[:, None] * d).astype(F)
        hit = s[np.argmax(body(q[:, 0], q[:, 1], q[:, 2]) < 0)]
        path.append(np.array([0.0, y, 4.2]) + d * (hit + 0.92 * r))
        belly.append(-d)
    path = np.array(path)
    for _ in range(6):                                                           # a taut body bridges small hollows
        path[1:-1] = 0.5 * path[1:-1] + 0.25 * (path[2:] + path[:-2])
    at, to = (np.array(q) for q in HEADS["snake"])
    aim = (to - at) / np.linalg.norm(to - at)
    neck = np.array([(-6.9, -0.5, 5.6), (-7.5, 0.2, 7.8), (-7.6, 0.4, 10.0), (-7.0, -0.4, 12.2), (-6.7, -2.0, 13.8), (-6.5, -3.6, 14.1), at - 0.9 * aim, at])
    path = np.concatenate([path[:-2], neck])
    belly = np.concatenate([np.array(belly)[:-2], [(1, -.2, 0), (.9, -.4, 0), (.8, -.6, 0), (.6, -.8, -.2), (.3, -.7, -.7), (.2, -.2, -1), (.1, -.1, -1), (.1, -.1, -1)]])
    r = np.concatenate([line[:-2, 2], (.92, .90, .87, .84, .82, .80, .78, .74)])
    k = np.r_[0, np.cumsum(np.linalg.norm(np.diff(path, axis=0), axis=1))]
    s = np.arange(0, k[-1], 0.045)
    curve = np.stack([np.interp(s, k, path[:, i]) for i in range(3)], 1)
    w = np.hanning(41) / np.hanning(41).sum()                                    # rounds the polyline's corners
    soft = np.stack([np.convolve(np.pad(curve[:, i], 20, "edge"), w, "valid") for i in range(3)], 1)
    return soft, np.interp(s, k, r), np.stack([np.interp(s, k, belly[:, i]) for i in range(3)], 1), s


def snake_mesh(voxel):
    """Scaled body swept along the coil, 0.045 m a ring, with broad belly plates, and the sculpted head on its end."""
    p, q = tortoise_body(voxel).mesh(0.09)
    curve, r, belly, s = coil(Cast(p, np.concatenate([q[:, [0, 1, 2]], q[:, [0, 2, 3]]]), 0.09, 8))
    m = 150
    ahead = np.gradient(curve, axis=0)
    ahead /= np.linalg.norm(ahead, axis=1, keepdims=True)
    down = belly - (belly * ahead).sum(1, keepdims=True) * ahead
    down /= np.linalg.norm(down, axis=1, keepdims=True)
    side = np.cross(ahead, down)
    a = np.linspace(-math.pi, math.pi, m, endpoint=False)                        # 0 is the spine
    u = np.meshgrid(a, s, indexing="xy")[0]
    rr = r[:, None]
    row = np.cumsum(0.045 / (0.42 * np.maximum(r, 0.2) / 0.92))[:, None] * np.ones(m)
    skin = scales((u * 18 / math.tau).astype(F), (-row).astype(F)) * 0.085
    q = row * 0.9 - np.floor(row * 0.9)
    plate = 0.10 * np.minimum((1 - q) / 0.15, 1) ** 0.5 * (0.55 + 0.45 * q)
    under = smooth(2.35, 2.45, np.abs(u))
    rise = (skin * (1 - under) + plate * under) * np.minimum(rr / 0.7, 1) + 0.10 * rr * smooth(0.5, 0.0, np.abs(u))
    k = rr * (1 - 0.09 * under) + rise
    points = curve[:, None] + (-np.cos(u) * k)[..., None] * down[:, None] + (np.sin(u) * k)[..., None] * side[:, None]
    n = len(s)
    i, j = np.meshgrid(np.arange(n - 1), np.arange(m), indexing="ij")
    f = np.stack([i * m + j, i * m + (j + 1) % m, (i + 1) * m + (j + 1) % m, (i + 1) * m + j], -1).reshape(-1, 4)
    points = points.reshape(-1, 3)
    fine, broad = relief(points, f, (3, 24))
    at, to = HEADS["snake"]
    hp, hf, h1, h2 = finish(*snake_head().mesh(max(voxel * 0.8, 0.02)), 0.3)
    eye = np.maximum(*(smooth(0.23, 0.21, np.linalg.norm(hp - (e * 0.66, -0.84, 0.38), axis=1)) for e in (-1, 1)))
    xf = np.array(looking(at, to) @ Matrix.Scale(1.12, 4))
    hp = hp @ xf[:3, :3].T + xf[:3, 3]
    return np.concatenate([points, hp]), np.concatenate([f[:, ::-1], hf + len(points)]), np.r_[fine, h1], np.r_[broad, h2], np.r_[np.zeros(len(points)), eye]


# ---- White Tiger -------------------------------------------------------------------------------------------
def soften(cast, r):
    """Blur a cast by r voxels: takes the modeller's rake marks out of a scan."""
    d = cast.d.copy()
    for _ in range(2):
        for axis in range(3):
            q = np.cumsum(np.concatenate([np.repeat(np.take(d, [0], axis), r + 1, axis), d, np.repeat(np.take(d, [-1], axis), r, axis)], axis), axis, dtype=np.float64)
            n = q.shape[axis]
            d = ((np.take(q, range(2 * r + 1, n), axis) - np.take(q, range(0, n - 2 * r - 1), axis)) / (2 * r + 1)).astype(F)
    cast.d = d
    return cast


FACE = (np.array((-0.55, -4.1, 12.9)), np.array((1.2, -6.1, 12.1)))                  # middle of the tiger's head, and its nose


def stripes(p):
    """Black inlay of the tiger, 0..1 at points: bands across trunk, limbs and tail that taper from the back, forked by
    noise."""
    x, y, z = p.T.astype(F)
    wob = fbm3(x * 0.55, y * 0.55, z * 0.55, 3, 41)
    ink, near = np.zeros(len(p), F), np.full(len(p), F(9e9))
    # start, end, radius, spacing, blackest direction, share of black there, share opposite
    for a, b, r, step, back, most, least in (
            ((-0.7, -1.4, 9.8), (-0.5, 4.2, 3.6), 2.6, 1.02, (0, 0.75, 0.66), 0.50, 0.02),
            ((-2.4, -1.6, 7.6), (-2.2, -1.5, 0.9), 1.0, 0.86, (-1, 0.3, 0), 0.50, 0.12),
            ((0.6, -1.7, 7.6), (0.4, -1.8, 0.9), 1.0, 0.86, (1, 0.3, 0), 0.50, 0.12),
            ((1.6, 3.6, 5.2), (1.9, 2.4, 0.6), 1.2, 0.90, (1, 0.2, 0.3), 0.52, 0.10),
            ((-2.4, 3.6, 5.2), (-2.4, 2.4, 0.6), 1.2, 0.90, (-1, 0.2, 0.3), 0.52, 0.10),
            ((-0.5, 5.6, 0.7), (3.4, 4.2, 0.6), 0.5, 0.95, (0, 0, 1), 0.58, 0.46),
            ((3.4, 4.2, 0.6), (3.3, 0.6, 0.7), 0.5, 0.95, (0, 0, 1), 0.58, 0.46),
            ((3.3, 0.6, 0.7), (1.6, -2.0, 3.2), 0.5, 0.95, (0, 0, 1), 0.62, 0.50),
            ((-0.8, -2.2, 11.4), (-0.7, -0.8, 9.6), 2.0, 0.92, (0, 0.7, 0.7), 0.46, 0.05)):
        a, b, back = (np.array(q, float) for q in (a, b, back))
        e = b - a
        size = np.linalg.norm(e)
        e /= size
        back = back - (back @ e) * e
        back /= np.linalg.norm(back)
        q = p - a
        t = q @ e
        away = q - np.clip(t, 0, size)[:, None] * e
        d = np.linalg.norm(away, axis=1)
        lean = (away @ back) / (d + 1e-6)                                         # 1 on the back, -1 on the belly
        s = t / step + 0.55 * wob + 0.28 * (1 - lean)
        k = np.floor(s)
        share = least + (most - least) * smooth(-0.75, 0.85, lean + 0.55 * noise(k * 7.3, np.sign(away @ np.cross(e, back)) * 3.1, 5))
        band = np.abs(s - k - 0.5) * 2
        q_ = smooth(0.08, -0.16, band - share * (1 + 0.5 * wob))
        on = d - r < near
        ink, near = np.where(on, q_, ink), np.where(on, d - r, near)
    return ink


def tiger_head():
    """Snarling guardian's head, facing -y, origin in the skull, about 4 m across its ruff. Returns clay, the parts to be
    inlaid black, and the left eye."""
    c, black = Clay(), Clay()
    across = lambda *half: [*half, *((-x, y, z) for x, y, z in half[-2::-1])]
    c.ball((0, 0.15, 0.25), (1.55, 1.60, 1.22))
    c.ball((0.95, -0.40, -0.30), (0.68, 0.90, 0.72), 0.35, True)
    c.ball((0, -1.25, -0.30), (0.92, 1.05, 0.58), 0.25)                            # muzzle and whisker pads
    c.ball((0.42, -1.80, -0.42), (0.54, 0.52, 0.40), 0.14, True)
    c.limb([(0, -0.85, 0.85), (0, -1.60, 0.42), (0, -2.10, 0.06)], [0.44, 0.33, 0.27], 0.20)
    c.limb(across((0.34, -2.18, -0.06), (0.24, -2.34, 0.06), (0, -2.40, 0.10)), [0.08, 0.15, 0.17, 0.15, 0.08], 0.06)
    c.cut.ball((0.20, -2.48, -0.08), (0.12, 0.22, 0.08), 0.04, True)
    c.limb([(0, -2.34, -0.05), (0, -2.22, -0.42)], [0.07, 0.05], 0.05)
    c.limb(across((0.88, -0.75, -1.10), (0.66, -1.50, -1.48), (0, -1.86, -1.60)), [0.30, 0.27, 0.27, 0.27, 0.30], 0.12)      # jaw
    c.ball((0, -1.05, -1.45), (0.70, 0.95, 0.32), 0.2)
    c.cut.ball((0, -1.55, -1.02), (0.70, 1.25, 0.30), 0.05)
    c.cut.limb([(0.50, -1.65, -0.95), (0.86, -1.15, -0.92), (1.05, -0.80, -0.70)], [0.20, 0.13, 0.04], 0.05, True)
    c.limb([(0, -0.70, -1.28), (0, -1.45, -1.18), (0, -1.86, -1.30)], [0.34, 0.32, 0.20], 0.05, flat=((0, 0, 1), 0.5))
    for x, y, r in ((0.50, -1.98, .15), (0.29, -2.10, .075), (0.10, -2.14, .07)):      # teeth
        long = 0.62 if x > 0.4 else 0.20
        horn(c, [(x, y, -0.62), (x * 1.02, y - 0.05, -0.72 - long * 0.5), (x * 0.96, y + 0.04, -0.74 - long)], [r, r * 0.85, .015], 0.03)
        horn(c, [(x * 0.82, y + 0.10, -1.42), (x * 0.82, y + 0.05, -1.40 + long * 0.45), (x * 0.80, y + 0.10, -1.36 + long * 0.85)], [r * 0.85, r * 0.7, .015], 0.03)
    c.cut.ball((0.70, -1.42, 0.50), (0.44, 0.42, 0.25), 0.10, True)
    eye = (0.68, -1.14, 0.48)
    c.ball(eye, 0.27, 0.0, True)
    c.limb([(0.22, -1.42, 0.86), (0.62, -1.42, 1.12), (1.12, -1.05, 1.28), (1.50, -0.60, 1.45)], [0.12, 0.20, 0.19, 0.08], 0.15, True)
    for path, r in ((((0.18, -1.52, 0.62), (0.55, -1.56, 0.86), (1.02, -1.30, 1.00), (1.60, -0.72, 1.20)), (.08, .15, .14, .03)),       # brows flaming back
                    (((0.40, -1.52, 0.30), (0.78, -1.38, 0.20), (1.18, -0.98, 0.42)), (.04, .08, .04))):
        horn(c, path, r, 0.08)
        horn(black, path, np.array(r) + 0.02)
    for x, z in ((0.26, 0.42), (0.32, 0.24)):                                      # snarl
        c.limb([(x, -1.86 + 0.2 * z, z), (x + 0.22, -1.68, z - 0.04), (x + 0.42, -1.40, z - 0.16)], [0.03, 0.075, 0.03], 0.06, True)
    lean = Matrix.Rotation(math.radians(28), 3, "Y")                               # ears
    c.ball((1.18, 0.25, 1.36), (0.40, 0.27, 0.55), 0.15, True, lean)
    c.cut.ball((1.20, -0.02, 1.42), (0.25, 0.20, 0.36), 0.05, True, lean)
    black.ball((1.20, -0.02, 1.42), (0.28, 0.24, 0.39), mirror=True, turn=lean)
    rng = np.random.default_rng(11)
    for ring, (y, r0, long) in enumerate(((-0.85, 1.12, 0.85), (-0.30, 1.30, 1.10), (0.25, 1.40, 1.25), (0.80, 1.35, 1.30))):      # ruff of flames, every second one black
        for i, a in enumerate(np.arange(-84 + 7 * (ring % 2) + (8 if ring == 0 else 0), 10 if ring == 0 else 42, 14.0)):
            u, w, s = math.cos(math.radians(a)), math.sin(math.radians(a)), long * rng.uniform(0.85, 1.12)
            path = [(r0 * u, y, 0.05 + 1.05 * r0 * w), ((r0 + 0.45 * s) * u, y + 0.10, (r0 + 0.50 * s) * w - 0.05), ((r0 + 0.95 * s) * u, y + 0.35, (r0 + 0.90 * s) * w + 0.16)]
            horn(c, path, [.24, .19, .02], 0.08, flat=((0, 1, 0), 0.7))
            if (i + ring) % 2:
                horn(black, path[1:], [.24, .03], flat=((0, 1, 0), 0.7))
    for x in (0.0, 0.26, 0.50):                                                     # tuft of the chin
        horn(c, [(x, -1.55, -1.60), (x * 1.1, -1.62, -1.92), (x * 0.8, -1.35, -2.32 + 0.5 * x)], [.17, .13, .02], 0.08, x > 0)
    return c, black, eye


def tiger_mesh(voxel):
    """Seated, watchful, its head turned to the visitor. The body is the Thunk3D tiger smoothed to a stone-carver's planes, with a
    fuller chest cut into locks and the kirin's flame blades; the head is new. Third map: gold eyes; fourth: black inlay, sunk 3 cm."""
    p, t = scan("tiger_golden.glb")
    p = (p - (p.min(0) + p.max(0)) / 2) @ np.array(Matrix.Rotation(math.radians(-52), 3, "Z")).T * (-0.0535, 0.0535, 0.0535)
    p[:, 2] -= p[:, 2].min() + 0.06
    body = soften(Cast(p, t[:, ::-1], max(voxel, 0.035), 8), 2 if voxel > 0.05 else 3)
    c, tips = Clay(), Clay()
    c.shape(lambda x, y, z: np.maximum(body(x, y, z), -z), body.lo, body.hi)
    at = FACE[0]
    c.cut.ball(at + (0.2, -0.3, 0.3), 2.65, 0.2)                                   # off with the scan's mild face
    c.limb([(-0.55, -3.5, 12.6), (-0.70, -2.3, 11.0), (-0.85, -1.6, 9.2), (-0.90, -1.7, 7.8)], [1.55, 1.75, 1.90, 1.55], 0.6)
    xf = looking(*FACE) @ Matrix.Scale(1.08, 4)
    head, black, eye = tiger_head()
    head, black = (bake(k, 0.035, xf) for k in (head, black))
    c.shape(head, head.lo, head.hi, 0.25)
    for s in (-1, 1):
        w = -1.75 + s * 1.85                                                       # shoulder flames, as on the kirin
        for path, r in (([(w - s * 0.5, -1.0, 7.9), (w + s * 0.50, -0.3, 8.9), (w + s * 0.95, 0.4, 10.0), (w + s * 0.85, 0.8, 11.2), (w + s * 1.35, 0.9, 12.7)], (.60, .52, .40, .24, .03)),
                        ([(w - s * 0.5, -0.9, 6.8), (w + s * 0.65, -0.2, 7.5), (w + s * 1.30, 0.3, 8.3), (w + s * 1.40, 0.6, 9.2), (w + s * 1.95, 0.6, 10.4)], (.55, .45, .34, .20, .03))):
            horn(c, path, r, 0.30, False, ((1, -s, 0), 0.45), 24)
            horn(tips, path[3:], np.array(r[3:]) + 0.06, 0, False, ((1, -s, 0), 0.6))

    def locks(x, y, z):                                                            # fur of throat and breast, combed down and inwards
        off = np.sqrt((x - F(at[0])) ** 2 + (y - F(at[1])) ** 2 + (z - F(at[2])) ** 2)
        side = np.abs(x + F(0.75))
        where = smooth(-1.2, -2.2, y) * smooth(5.8, 7.4, z) * smooth(2.1, 1.3, side) * smooth(2.5, 2.9, off)
        comb = [np.abs(noise3((side + F(0.22) * z) * k, y * k * F(0.6), z * k * F(0.22), 40 + i)) for i, k in enumerate((3.6, 7.5))]
        return where * (F(0.13) * (F(0.4) - np.sqrt(comb[0])) + F(0.05) * (F(0.4) - np.sqrt(comb[1])))
    c.detail(locks, 0.16)
    points, faces, fine, broad = finish(*c.mesh(voxel), 0.4)
    x, y, z = points.T.astype(F)
    away = np.min([np.linalg.norm(points - np.array(xf @ Vector((s * eye[0], *eye[1:]))), axis=1) for s in (-1, 1)], 0)
    pupil = np.min([np.linalg.norm(points - np.array(xf @ Vector((s * (eye[0] - 0.03), eye[1] - 0.27, eye[2]))), axis=1) for s in (-1, 1)], 0)
    eyes = smooth(0.315, 0.300, away) * smooth(0.085, 0.10, pupil)
    near = np.linalg.norm(points - at, axis=1)
    ink = stripes(points) * smooth(2.2, 2.7, near)
    ink = np.maximum(ink, smooth(0.04, 0.0, tips.field(x, y, z, 0.05, points.min(0), points.max(0)) + 0.10 * np.abs(noise3(x * 2, y * 2, z * 0.7, 8))))
    u, v, w = (np.c_[points, np.ones(len(points))] @ np.array(xf.inverted())[:3].T).T.astype(F)     # across, -v ahead, up
    u = np.abs(u)
    bars = np.abs((w - 0.30 * u - 1.02) / 0.27 - np.round((w - 0.30 * u - 1.02) / 0.27)) * 2           # the king's sign on its brow
    brow = smooth(0.10, -0.12, bars - 0.55 * smooth(0.62, 0.15, u)) * smooth(0.86, 0.92, w - 0.30 * u)
    brow = np.maximum(brow, smooth(0.075, 0.05, u) * smooth(0.85, 0.95, w)) * smooth(0.5, 0.2, v) * smooth(2.7, 2.4, near)
    ray = np.hypot(u - 0.30, w - 0.15) + 0.10 * fbm3(u * 2, v * 2, w * 2, 2, 5)
    cheek = np.abs(ray / 0.30 - np.round(ray / 0.30)) * 2
    cheek = smooth(0.10, -0.14, cheek - 0.52 * smooth(0.80, 1.25, ray)) * smooth(0.95, 1.10, ray) * smooth(0.72, 0.95, u) * smooth(0.45, 0.25, w) * smooth(0.4, 0.0, v) * smooth(2.7, 2.4, near)
    ink = np.maximum.reduce([ink, brow, cheek, smooth(0.03, -0.01, black(x, y, z)), smooth(0.36, 0.33, away)])
    return points - normals(points, faces) * (0.03 * ink)[:, None], faces, fine, broad, eyes, ink * (1 - eyes)


# ---- The idol of painting 5 -------------------------------------------------------------------------------
def traced(points):
    """Pixels of the enlarged detail of painting 5 -> metres from the idol's feet (x, z); see SPEC 5.3."""
    p = np.asarray(points, float)
    return np.c_[(p[:, 0] - 606) / 144.6, (1020 - p[:, 1]) / 144.0]


def normals(points, faces):
    v = points[faces[:, 2]] - points[faces[:, 0]], points[faces[:, -1]] - points[faces[:, 1]]
    n = np.cross(*v)
    n = np.stack([sum(np.bincount(faces[:, i], n[:, k], len(points)) for i in range(faces.shape[1])) for k in range(3)], 1)
    return n / (np.linalg.norm(n, axis=1, keepdims=True) + 1e-12)


def _along(points, a, b):
    """Distance from points to the segment a-b."""
    a, e = np.array(a), np.array(b) - np.array(a)
    return np.linalg.norm(points - a - np.clip((points - a) @ e / (e @ e), 0, 1)[:, None] * e, axis=1)


def idol_mesh(voxel):
    """Black bird-warrior crouching on its block, 5.4 m from feet to crest, feet at 0, facing -y; outlines traced from the
    painting. Third map: the red light caught by lower edges; fourth: the eyes."""
    line = lambda p, n=8: bezier(traced(p), n)
    blade = lambda o, i, rise, cap, y0: Blade(line(o), line(i), rise, cap, y0)
    cup = lambda y, bow=0.0: (lambda x, z: F(y) - F(0.42) * smooth(1.1, 2.7, np.abs(x)) + F(bow) * smooth(3.6, 0.4, z))
    c = Clay()
    # trunk
    c.limb([(0, 0.10, 0.75), (0, -0.02, 1.5), (0, -0.08, 2.35), (0, -0.05, 3.0), (0, 0.02, 3.45)], [0.26, 0.36, 0.56, 0.64, 0.42], 0.2)
    c.ball((0.42, -0.22, 2.80), (0.40, 0.36, 0.42), 0.2, True)
    c.ball((0.50, -0.02, 2.38), (0.36, 0.34, 0.60), 0.2, True)
    c.limb([(0, 0.0, 3.3), (0.04, -0.16, 3.65), (0.10, -0.30, 3.95)], [0.40, 0.33, 0.30], 0.15)
    c.limb([(0.34, 0.10, 0.75), (0.75, -0.35, 1.35), (1.05, -0.62, 1.72)], [0.33, 0.38, 0.30], 0.12, True)          # thighs
    c.limb([(1.10, -0.70, 1.78), (1.06, -0.60, 1.25), (0.90, -0.46, 0.72), (0.82, -0.52, 0.28)], [0.28, 0.29, 0.20, 0.13], 0.10, True)
    c.limb([(1.08, -0.86, 1.80), (1.14, -0.84, 1.45), (1.08, -0.72, 1.05)], [0.10, 0.12, 0.03], 0.05, True)           # knee guard
    for x, w in ((0.62, 0.90), (0.88, 1.0), (1.14, 1.0), (1.38, 0.85)):                                              # toes over the edge
        horn(c, [(0.80, -0.52, 0.22), (x * 0.6 + 0.32, -0.74, 0.20 * w), (x, -0.95, 0.17 * w), (x, -1.05, 0.06)], (.12, .10, .10, .08), 0.06)
        horn(c, [(x, -1.00, 0.14), (x, -1.14, 0.02), (x * 0.99, -1.13, -0.20), (x * 0.98, -1.03, -0.42 * w)], (.085, .075, .05, .012), 0.02)
    horn(c, [(0.76, -0.45, 0.25), (0.70, -0.20, 0.10), (0.68, -0.05, 0.10)], (.10, .08, .02), 0.05)
    # wings: arm up to the hooked wrist, leading edge, then five primaries a side, each behind the last
    arm = lambda pts, y: [(q[0], v, q[1]) for q, v in zip(traced(pts), y)]
    c.limb(bezier(arm([(540, 520), (470, 492), (412, 428), (384, 350), (380, 285), (396, 252), (425, 236)], (0.05, 0.12, 0.10, 0.02, -0.06, -0.12, -0.18)), 6), np.interp(np.linspace(0, 1, 37), [0, .3, .6, .8, 1], [.20, .12, .10, .09, .015]), 0.10, True)
    c.limb(bezier(arm([(384, 290), (330, 312), (275, 370), (232, 450), (202, 550), (182, 640), (172, 722)], (-0.06, -0.12, -0.20, -0.27, -0.32, -0.34, -0.34)), 6), np.interp(np.linspace(0, 1, 37), [0, .3, .7, 1], [.09, .08, .055, .012]), 0.06, True)
    wing = [blade([(172, 724), (180, 640), (202, 550), (232, 450), (275, 370), (335, 308)], [(174, 722), (205, 650), (236, 560), (285, 460), (345, 375), (392, 320)], (0.30, 0.34), 0.11, cup(0.12)),
            blade([(328, 966), (268, 850), (222, 740), (212, 640), (236, 530), (290, 410), (340, 330), (378, 292)], [(329, 962), (298, 850), (276, 740), (272, 640), (300, 520), (348, 410), (384, 350), (400, 318)], (0.42, 0.34), 0.12, cup(0.20, 0.05)),
            blade([(347, 882), (300, 790), (270, 700), (268, 600), (290, 500), (332, 410), (366, 350), (388, 318)], [(348, 878), (332, 790), (318, 700), (322, 600), (345, 510), (376, 430), (402, 384), (412, 350)], (0.45, 0.34), 0.11, cup(0.30, 0.05)),
            blade([(362, 786), (326, 700), (312, 610), (325, 520), (358, 430), (384, 360)], [(363, 782), (355, 700), (350, 610), (372, 520), (402, 450), (414, 400)], (0.45, 0.34), 0.10, cup(0.40)),
            blade([(412, 716), (378, 650), (362, 580), (375, 510), (410, 440)], [(413, 712), (406, 640), (402, 580), (430, 520), (470, 490)], (0.45, 0.34), 0.09, cup(0.42))]
    covert = blade([(388, 300), (335, 306), (278, 368), (238, 440), (216, 540), (240, 590)], [(388, 300), (398, 372), (425, 440), (470, 492), (430, 520), (372, 530), (300, 565), (240, 590)], (0.42, 0.25), 0.10, cup(0.36))
    web = [blade([(412, 236), (352, 262), (310, 315), (262, 380), (236, 430)], [(412, 238), (376, 300), (362, 372), (305, 388), (240, 432)], (0.55, 0.9), 0.17, cup(-0.02)),
           blade([(366, 320), (376, 390), (408, 448), (455, 480), (525, 506)], [(338, 372), (352, 425), (376, 472), (415, 512), (525, 550)], (0.9, 0.6), 0.19, cup(-0.04)),
           blade([(262, 392), (232, 500), (240, 620), (290, 720), (350, 745)], [(300, 390), (352, 430), (420, 520), (480, 580), (430, 690), (350, 745)], (0.3, 0.3), 0.04, cup(0.50))]     # the dark behind the feathers
    # secondary vanes laid along the primaries break them into planes
    wing += [blade([(250, 770), (222, 690), (232, 590), (278, 470), (340, 365), (384, 318)], [(252, 766), (252, 690), (270, 590), (322, 470), (366, 382), (386, 320)], (0.6, 0.5), 0.07, cup(0.06)),
             blade([(292, 720), (276, 640), (296, 540), (340, 440), (392, 362)], [(294, 716), (306, 640), (330, 540), (374, 446), (394, 364)], (0.6, 0.5), 0.07, cup(0.15)),
             blade([(330, 660), (322, 590), (342, 520), (380, 445), (412, 402)], [(332, 656), (350, 590), (372, 520), (404, 458), (414, 404)], (0.6, 0.5), 0.07, cup(0.26))]
    ruff = [blade([(362, 522), (400, 552), (470, 556), (520, 560)], [(362, 522), (420, 526), (480, 532), (525, 540)], (0.7, 0.55), 0.09, cup(-0.02)),
            blade([(369, 590), (410, 594), (460, 584), (515, 590)], [(369, 589), (415, 572), (460, 562), (510, 562)], (0.7, 0.55), 0.09, cup(0.0)),
            blade([(394, 632), (440, 632), (470, 612), (520, 615)], [(393, 630), (430, 608), (470, 590), (515, 590)], (0.7, 0.55), 0.09, cup(0.03)),
            blade([(430, 676), (462, 655), (490, 636), (525, 640)], [(428, 673), (446, 636), (480, 614), (518, 612)], (0.7, 0.55), 0.09, cup(0.06))]
    tail = [blade([(247, 1092), (262, 1040), (330, 962), (430, 872)], [(249, 1092), (312, 1005), (372, 950), (450, 905)], (0.4, 0.5), 0.09, lambda x, z: 0 * x + F(0.34)),
            blade([(290, 1094), (322, 1030), (372, 965), (440, 910)], [(292, 1094), (348, 1030), (400, 975), (460, 935)], (0.4, 0.5), 0.09, lambda x, z: 0 * x + F(0.26)),
            blade([(336, 1092), (358, 1030), (398, 975), (450, 935)], [(338, 1092), (384, 1030), (425, 985), (470, 955)], (0.4, 0.5), 0.09, lambda x, z: 0 * x + F(0.18))]
    ribs = [blade(o, i, (0.7, 0.7), 0.09, lambda x, z, y=y: F(y) + F(0.9) * smooth(0.45, 1.1, np.abs(x))) for o, i, y in (
        ([(462, 622), (474, 672), (512, 714)], [(464, 621), (500, 660), (513, 712)], -0.36), ([(474, 690), (488, 732), (514, 768)], [(476, 689), (506, 728), (515, 766)], -0.34),
        ([(496, 752), (512, 792), (540, 822)], [(498, 751), (526, 786), (541, 820)], -0.30), ([(516, 806), (532, 842), (562, 872)], [(518, 805), (546, 838), (563, 870)], -0.26))]
    apron = [blade([(u, 800), (u - w, 880), (u + lean * 0.6 - w, 960), (u + lean, tip)], [(u, 800), (u + w, 880), (u + lean * 0.6 + w, 960), (u + lean, tip)], (0.7, 0.7), 0.10, lambda x, z, y=y: F(y) + F(0.05) * z)
             for u, lean, tip, w, y in ((606, 0, 1030, 24, -0.36), (570, -12, 1010, 22, -0.31), (536, -26, 1022, 22, -0.24), (504, -34, 990, 20, -0.15))]
    c.ball((0, 0.08, 0.62), (0.72, 0.30, 0.80), 0.1)
    # five chevron plates down the breast, each lapping the next
    front = lambda z: np.interp(z, [1.0, 1.5, 2.1, 2.7, 3.1, 3.5], [-0.30, -0.36, -0.52, -0.62, -0.60, -0.44]).astype(F)
    lap = lambda tip, by: (lambda x, z: front(z) + F(0.40) * np.abs(x) ** F(1.25) - F(by) + F(0.16) * (z - F(tip)))
    chest = [Blade(o, i, (1.0, 0.5), 0.10, lap(o[2][1], by)) for o, i, by in (
        ([(-0.36, 1.68), (-0.20, 1.40), (0, 1.14), (0.20, 1.40), (0.36, 1.68)], [(-0.36, 1.68), (0, 1.62), (0.36, 1.68)], 0.05),
        ([(-0.42, 1.98), (-0.22, 1.72), (0, 1.47), (0.22, 1.72), (0.42, 1.98)], [(-0.42, 1.98), (0, 1.90), (0.42, 1.98)], 0.07),
        ([(-0.50, 2.34), (-0.26, 2.04), (0, 1.78), (0.26, 2.04), (0.50, 2.34)], [(-0.50, 2.34), (0, 2.25), (0.50, 2.34)], 0.10),
        ([(-0.76, 2.92), (-0.72, 2.62), (0, 2.12), (0.72, 2.62), (0.76, 2.92)], [(-0.76, 2.92), (0, 2.70), (0.76, 2.92)], 0.17),
        ([(-0.50, 3.62), (-0.74, 3.20), (0, 2.52), (0.74, 3.20), (0.50, 3.62)], [(-0.50, 3.62), (-0.42, 3.36), (0, 2.96), (0.42, 3.36), (0.50, 3.62)], 0.24))]
    # head: bent on the breast and turned a little to its left; plumes traced against the halo
    face = Matrix.Translation((0.14, -0.44, 3.80)) @ Matrix.Rotation(math.radians(4), 4, "Z") @ Matrix.Rotation(math.radians(27), 4, "X")
    on = lambda *q: [tuple(face @ Vector(v)) for v in q]
    turn = np.array(face)[:3, :3]
    c.ball(on((0, 0, 0.04))[0], (0.33, 0.42, 0.34), 0.10, turn=turn)
    c.limb(on((0, -0.30, 0.02), (0, -0.58, -0.04), (0, -0.84, -0.28), (0, -0.92, -0.74)), [0.19, 0.125, 0.075, 0.006], 0.05)
    c.limb(on((0, -0.34, 0.16), (0, -0.62, 0.10), (0, -0.90, -0.22), (0, -0.95, -0.66)), [0.05, 0.05, 0.030, 0.006], 0.02)
    c.cut.limb(on((0.17, -0.28, -0.08), (0.12, -0.62, -0.19), (0.03, -0.86, -0.52)), [0.030, 0.022, 0.008], 0.02)     # line of the closed beak
    c.cut.limb(on((-0.17, -0.28, -0.08), (-0.12, -0.62, -0.19), (-0.03, -0.86, -0.52)), [0.030, 0.022, 0.008], 0.02)
    eyes = [on((s * 0.10, -0.42, 0.030), (s * 0.24, -0.31, 0.085)) for s in (-1, 1)]
    glint = Clay()                                                              # cheeks and beak hold the fire
    glint.limb(on((0.05, -0.78, -0.26), (0.02, -0.92, -0.70)), [0.045, 0.02])
    for s in (-1, 1):
        horn(glint, on((s * 0.10, -0.44, -0.08), (s * 0.26, -0.30, -0.05), (s * 0.35, -0.12, 0.07)), (.02, .035, .02), 0, False)
        c.cut.limb(on((s * 0.07, -0.46, 0.03), (s * 0.25, -0.33, 0.10)), [0.045, 0.060], 0.03)
        c.limb(on((s * 0.10, -0.40, 0.05), (s * 0.23, -0.30, 0.085)), [0.040, 0.046])
        for path, r in (([(s * 0.03, -0.55, 0.09), (s * 0.12, -0.49, 0.13), (s * 0.29, -0.38, 0.25), (s * 0.48, -0.12, 0.50)], (.04, .065, .07, .012)),
                        ([(s * 0.04, -0.44, 0.24), (s * 0.14, -0.39, 0.32), (s * 0.30, -0.22, 0.52)], (.03, .05, .012)),
                        ([(s * 0.12, -0.42, -0.07), (s * 0.28, -0.28, -0.04), (s * 0.36, -0.08, 0.10)], (.025, .04, .012))):
            horn(c, on(*path), r, 0.03, False)
    flat = lambda y, lean=0.0: (lambda x, z: F(y) + F(lean) * (z - F(4.2)) + F(0.35) * np.abs(x - F(0.1)))
    plume = [blade([(615, 236), (598, 275), (586, 312), (589, 350), (604, 400)], [(616, 236), (629, 285), (643, 330), (640, 365), (626, 400)], (0.55, 0.55), 0.12, flat(-0.28, 0.12)),
             blade([(633, 344), (613, 372), (602, 402), (610, 432), (630, 456)], [(634, 344), (654, 382), (661, 410), (650, 438), (631, 456)], (0.75, 0.75), 0.14, flat(-0.70, 0.30)),
             blade([(574, 287), (562, 330), (566, 358), (590, 405)], [(575, 287), (576, 332), (592, 352), (612, 392)], (0.7, 0.7), 0.08, flat(-0.38, 0.12)),
             blade([(527, 325), (525, 356), (540, 392), (578, 432)], [(528, 325), (546, 362), (576, 388), (600, 410)], (0.7, 0.7), 0.08, flat(-0.44, 0.0)),
             blade([(518, 404), (530, 436), (560, 462), (590, 470)], [(519, 404), (548, 421), (575, 432), (600, 440)], (0.7, 0.7), 0.07, flat(-0.48)),
             blade([(655, 287), (673, 326), (669, 352), (645, 405)], [(654, 287), (656, 326), (646, 358), (628, 392)], (0.7, 0.7), 0.08, flat(-0.38, 0.12)),
             blade([(693, 316), (690, 352), (672, 398), (645, 425)], [(692, 316), (675, 354), (656, 388), (636, 408)], (0.7, 0.7), 0.08, flat(-0.42, 0.05)),
             blade([(703, 347), (702, 376), (684, 412), (650, 440)], [(702, 347), (686, 384), (668, 402), (642, 422)], (0.7, 0.7), 0.07, flat(-0.48)),
             blade([(702, 408), (694, 432), (674, 450), (646, 462)], [(701, 408), (680, 418), (664, 428), (640, 442)], (0.7, 0.7), 0.07, flat(-0.52))]
    c.limb([(0, 0.15, 0.80), (0.9, 0.26, 0.95), (1.35, 0.30, 0.72)], [0.34, 0.20, 0.10], 0.1, True)                      # root of the tail fan
    covert.add(c, 0.03, True)
    for b in web + wing + ruff + tail + ribs + apron:
        b.add(c, 0.012, True)
    for b in chest + plume:
        b.add(c, 0.012)

    def chisel(x, y, z):                                                          # long lens-shaped cuts along limbs and flanks
        limbs = smooth(0.30, 0.45, z) * smooth(2.05, 1.8, z) * smooth(1.45, 1.3, np.abs(x)) * (1 - smooth(0.45, 0.38, np.abs(x)) * smooth(-0.15, -0.25, y) * smooth(1.0, 1.1, z))
        q = [np.abs(noise3(np.abs(x) * k + F(0.5) * z, y * k, z * k * 0.38, 60 + i)) for i, k in enumerate((3.6, 6.5))]
        limbs = np.maximum(limbs, F(0.5) * smooth(2.9, 3.3, z) * smooth(0.55, 0.75, np.abs(x)))
        return limbs * (F(0.055) * (F(0.5) - np.sqrt(q[0])) + F(0.018) * (F(0.5) - np.sqrt(q[1])))
    c.detail(chisel, 0.05)
    points, faces, fine, broad = finish(*c.mesh(voxel), 0.65)
    n = normals(points, faces)
    x, y, z = points.T.astype(F)
    out = n[:, 0] * np.sign(x)                                                    # lower outer planes of legs and breast catch the fire
    low = smooth(0.35, 0.75, 0.55 * out - 0.65 * n[:, 2]) * smooth(0.05, 0.35, fbm3(x * 1.6, y * 1.6, z * 0.9, 3, 31)) * smooth(0.6, 0.35, np.abs(z - 1.1) - 0.5) * smooth(0.62, 0.90, np.abs(x)) * (np.abs(x) < 1.6)
    rim, torn = np.zeros(len(x), F), fbm3(x * 3.1, y * 3.1, z * 2.0, 3, 77)            # the painter's strokes break off
    for b, twin in [(b, True) for b in wing[:5] + ruff + tail + ribs] + [(b, False) for b in chest + plume[2:]]:
        u = -np.abs(x) if twin else x
        a, i, d, h = b.plan(u, z)
        lit = smooth(0.052, 0.022, a - 0.06 * torn) * smooth(-0.32, -0.12, torn) * (d > -0.01) * (np.abs(y - b.y0(u, z)) < h + 0.05)
        rim = np.maximum(rim, lit * (smooth(3.1, 2.1, z) if b in wing[:5] else 1 if not b in plume else 0.8))
    claw = (z < 0.12) & (y < -0.9)
    rim = np.where(claw, 0.9 * smooth(0.45, 0.85, -n[:, 0]), rim)
    bite = smooth(0.05, 0.02, web[1].plan(-np.abs(x), z)[1]) * smooth(2.9, 3.2, z) * (np.abs(y - web[1].y0(-np.abs(x), z)) < 0.25) * smooth(-0.2, 0.1, torn)      # the arm's lower edge
    rim = np.maximum.reduce([rim, bite, smooth(0.02, 0.0, glint.field(x, y, z, 0.05, points.min(0), points.max(0)))])
    tint = np.maximum(rim, 0.9 * low) * smooth(0.5, 0.1, n[:, 1])
    eye = np.max([smooth(0.034, 0.026, _along(points, a, b)) for a, b in eyes], 0)
    return points, faces, fine, broad, tint * (1 - eye), eye


# ---- Plinths ----------------------------------------------------------------------------------------------
def columns(x, y, size, seed):
    """Voronoi columns over plan: for each of nine nearby sites its x, y, a random number and the distance to its wall."""
    ix, iy = (np.floor(q / F(size)).astype(np.int64) for q in (x, y))
    hash_ = lambda a, b, s: core._hash(a, b, seed + s).astype(F)
    site = [((ix + i + F(0.5) + F(0.8) * (hash_(ix + i, iy + j, 1) - F(0.5))) * F(size), (iy + j + F(0.5) + F(0.8) * (hash_(ix + i, iy + j, 2) - F(0.5))) * F(size), hash_(ix + i, iy + j, 3))
            for i in (-1, 0, 1) for j in (-1, 0, 1)]
    out = []
    for a in site:
        wall = np.full(x.shape, F(-9e9))
        for b in site:
            if b is not a:
                ex, ey = b[0] - a[0], b[1] - a[1]
                wall = np.maximum(wall, ((x - (a[0] + b[0]) / 2) * ex + (y - (a[1] + b[1]) / 2) * ey) / np.sqrt(ex * ex + ey * ey + F(1e-9)))
        out.append((*a, wall))
    return out


def crag_mesh(voxel):
    """Basalt columns under the climbing dragon: their tops follow its slope, broken off in steps towards the plinth's rim."""
    c = Clay()

    def rock(x, y, z):
        best = None
        u, v = x[:, :, 0], y[:, :, 0]
        for sx, sy, r, wall in columns(u + F(0.10) * v, v, 1.12, 5):
            out = np.maximum(np.abs(sx - F(0.5) + F(0.12) * sy) - F(1.2), 0) + np.maximum(np.abs(sy - F(1.8)) - F(5.6), 0) * F(1.3)
            slope = np.where(out > 0, -sy, -v) * F(math.tan(CLIMB))                  # tilted under the feet, broken off outside
            tilt = (F(0.5) - r) * F(0.5) * (u - sx) + (F(3.7) * r % 1 - F(0.5)) * F(0.7) * (v - sy)
            top = np.where((np.abs(sx - F(0.5)) > F(3.35)) | (np.abs(sy - F(1.6)) > F(6.5)), F(-9), slope + F(0.12) + (F(0.4) * r + tilt) * (out > 0) - out * (F(0.4) + F(1.9) * r))
            lean = (z - top[:, :, None]) * F(0.035)                                   # columns narrow a little upwards
            d = -smin(-(z - top[:, :, None]) * F(0.9), -(wall[:, :, None] + F(0.025) + np.maximum(lean, -0.2) + F(0.07)), 0.05)
            best = d if best is None else np.minimum(best, d)
        return best
    c.shape(rock, (-4.4, -6.8, -4.0), (5.2, 9.6, 4.2))

    def chips(x, y, z):                                                               # flat scars, cross joints and grain
        d1, d2, who = cells(x * 1.5, y * 1.5, z * 1.1, 21)
        joint = z * F(0.8) + F(0.35) * noise3(x * 0.8, y * 0.8, z * 0.1, 4)
        return F(0.10) * (who - F(0.5)) * smooth(0, 0.12, d2 - d1) - F(0.06) * smooth(0.05, 0.015, np.abs(joint - np.round(joint))) + F(0.035) * fbm3(x * 3.0, y * 3.0, z * 1.2, 3, 3)
    c.detail(chips, 0.12)
    return finish(*c.mesh(voxel), 0.3)


def slab(G, w, d, z0, z1, mat, cut=0.06, w1=None, d1=None):
    """Dressed block centred on the plinth's axis, with every arris cut; w1, d1: size at the top when it is battered."""
    rows = []
    for z, k, t in ((z0, cut, 0), (z0 + cut, 0, 0), (z1 - cut, 0, 1), (z1, cut, 1)):
        a, b = (w1 if t and w1 else w) / 2 - k, (d1 if t and d1 else d) / 2 - k
        q = cut * 1.5
        rows.append([(a, -b + q, z), (a, b - q, z), (a - q, b, z), (-a + q, b, z), (-a, b - q, z), (-a, -b + q, z), (-a + q, -b, z), (a - q, -b, z)])
    f = [(r * 8 + i, r * 8 + (i + 1) % 8, (r + 1) * 8 + (i + 1) % 8, (r + 1) * 8 + i) for r in range(3) for i in range(8)]
    G.add([p for r in rows for p in r], f + [tuple(range(8))[::-1], tuple(range(24, 32))], mat)


def meander(G, w, d, z, high, mat, proud=0.05, wide=0.13):
    """Key-fret frieze in relief round a w x d block, `high` tall, centred on height z."""
    for yaw, run, off in ((0, w, d), (90, d, w), (180, w, d), (270, d, w)):
        xf = Matrix.Rotation(math.radians(yaw), 4, "Z")
        n = max(int(round((run - 0.8) / (high * 1.5))), 1)
        step = (run - 0.8) / n
        bar = lambda x0, z0, x1, z1: G.box((min(x0, x1) - wide / 2, -off / 2 - proud, z + min(z0, z1) - wide / 2), (max(x0, x1) + wide / 2, -off / 2 + 0.1, z + max(z0, z1) + wide / 2), mat, xf=xf)
        for i in range(n):
            x, s, h = -run / 2 + 0.4 + i * step, step - wide * 1.6, high / 2
            for a, b in zip([(0, -h), (0, h), (s, h), (s, -h * 0.35), (s * 0.42, -h * 0.35)], [(0, h), (s, h), (s, -h * 0.35), (s * 0.42, -h * 0.35), (s * 0.42, h * 0.30)]):
                bar(x + a[0], a[1], x + b[0], b[1])
        for e in (-1, 1):
            G.box((-run / 2 + 0.25, -off / 2 - proud, z + e * (high / 2 + wide * 1.9) - wide / 2), (run / 2 - 0.25, -off / 2 + 0.1, z + e * (high / 2 + wide * 1.9) + wide / 2), mat, xf=xf)


def border(G, w, d, z, wide, mat):
    """Flat inlaid band round the top of a block, w x d outside."""
    for x0, y0, x1, y1 in ((-w / 2, -d / 2, w / 2, -d / 2 + wide), (-w / 2, d / 2 - wide, w / 2, d / 2), (-w / 2, -d / 2 + wide, -w / 2 + wide, d / 2 - wide), (w / 2 - wide, -d / 2 + wide, w / 2, d / 2 - wide)):
        G.box((x0, y0, z - 0.1), (x1, y1, z + 0.02), mat)


def plinth(name, w, d, stone, inlay, xf, trim=None, step=5.0):
    """Stepped plinth in the family of the phoenix altar, its top at 0 and its foot well below the ground at -3.6."""
    G, trim = Geo(), trim or stone
    slab(G, w + step, d + step, -9.0, -2.9, stone, 0.10)
    slab(G, w + step - 1.2, d + step - 1.2, -2.95, -2.35, stone, 0.08)
    border(G, w + step - 1.6, d + step - 1.6, -2.35, 0.55 * step / 5, inlay)
    slab(G, w + 1.4, d + 1.4, -2.4, -2.0, trim, 0.08)
    slab(G, w + 0.8, d + 0.8, -2.05, -0.55, stone, 0.05, w + 0.3, d + 0.3)
    meander(G, w + 0.55, d + 0.55, -1.28, 0.72, inlay, 0.12)
    slab(G, w + 0.9, d + 0.9, -0.6, -0.35, trim, 0.06)
    slab(G, w + 1.5, d + 1.5, -0.38, 0.0, stone, 0.08)
    border(G, w + 0.7, d + 0.7, 0.0, 0.40, inlay)
    o = G.obj(name, COLL)
    o.matrix_world = xf
    return o


# ---- Kirin -------------------------------------------------------------------------------------------------
GATE_KIRIN = dict(y=67.63, z=4.98, scale=1.077)               # where painting 6 has it stand: its middle, its soles, its size


def seen(*points):
    """Points measured in painting 6 (x and height in kirin metres, as they appear at its middle) with a chosen depth
    y -> where they must lie to appear there from the hall: what stands nearer looks taller and wider. The tracing's
    18.78 pixels a metre are 18.52 at the camera's focal length."""
    g, out = GATE_KIRIN, []
    for x, y, z in points:
        k, x, z = 1 + g["scale"] * y / g["y"], x * 1.014, z * 1.014
        out.append((x * k, y, ((g["z"] + g["scale"] * (z + 0.17) - 1.5) * k + 1.5 - g["z"]) / g["scale"]))
    return out


def kirin_mesh(voxel):
    """Seated kirin, 14.2 m to the antler tips, soles at 0, facing -y: sculpted whole, every outline read off painting 6.
    Third map: the eyes."""
    c, bare, s = Clay(), Clay(), seen                         # bare: horns, blades and claws, which carry no scales
    # trunk, neck, haunches
    c.limb([(0, -0.7, 5.3), (0, 0.8, 4.4), (0, 2.1, 2.8), (0, 2.4, 1.2)], [1.45, 1.55, 1.60, 1.40], 0.3)
    c.ball((0, -1.30, 4.55), (1.40, 1.25, 1.75), 0.5)
    c.limb([(0, -0.7, 5.6), (0, -1.0, 6.9), (0, -1.3, 8.2)], [1.34, 0.80, 0.80], 0.5)
    c.ball((1.32, -1.15, 4.55), (0.76, 1.15, 1.55), 0.35, True)                    # shoulder
    c.limb(s((1.40, -1.35, 3.6), (1.36, -1.60, 2.5), (1.20, -1.85, 1.45), (1.18, -1.95, 0.75)), [0.66, 0.50, 0.34, 0.36], 0.30, True)
    c.ball((1.42, -0.75, 3.1), (0.45, 0.55, 0.50), 0.25, True)                    # elbow
    c.ball((1.38, -2.25, 0.30), (0.66, 0.75, 0.34), 0.22, True)
    for x, y in ((0.72, -2.90), (1.22, -3.18), (1.74, -3.10), (2.20, -2.75)):       # heavy toes, blunt nails
        c.limb([(1.36 + 0.55 * (x - 1.36), -2.20, 0.40), (x, y + 0.32, 0.46), (x, y, 0.24)], [0.22, 0.26, 0.20], 0.06, True)
        horn(c, [(x, y + 0.14, 0.46), (x, y - 0.14, 0.40), (x, y - 0.32, 0.03)], [.13, .16, .06], 0.03)
    c.limb([(1.55, 2.0, 1.7), (2.0, 0.9, 2.1), (2.32, 0.05, 2.62)], [1.15, 0.80, 0.30], 0.25, True)      # thigh up to the knee
    for pen in (c, bare):
        pen.limb([(2.42, -0.10, 2.92), (2.28, 0.0, 2.25), (2.06, 0.05, 1.35), (1.90, -0.25, 0.45)], [0.17, 0.38, 0.33, 0.28], 0.15, True)
    for x in (1.62, 2.02, 2.38):
        c.limb([(1.95, -0.3, 0.34), (x, -0.80, 0.34), (x, -1.02, 0.18)], [0.22, 0.20, 0.16], 0.07, True)
        horn(c, [(x, -0.92, 0.34), (x, -1.18, 0.26), (x, -1.32, 0.02)], [.12, .12, .03], 0.03)
    # tail: flames up the back
    for x, r in ((0.0, 1.0), (0.45, 0.88), (-0.45, 0.88), (0.95, 0.68), (-0.95, 0.68)):
        for pen in (c, bare):
            horn(pen, [(x * 0.3, 2.9, 1.0), (x * 0.9, 3.85, 1.6), (x * 1.3, 3.95, 2.8), (x * 1.3, 3.65, 4.0 * r + 0.3), (x * 1.9, 4.15, 5.6 * r + 0.6)], [.42 * r, .50 * r, .46 * r, .30 * r, .02], 0.12, False, ((1, 0, 0), 0.7))
    # skull and mask: a lion's muzzle under a man's scowl
    c.ball((0, -1.50, 8.75), (0.98, 1.10, 1.10), 0.3)
    c.ball(s((0, -2.2, 9.65))[0], (0.60, 0.62, 0.50), 0.25)
    across = lambda *half: s(*half, *((-x, y, z) for x, y, z in half[-2::-1]))        # one bar from cheek to cheek
    c.limb(s((0, -2.45, 9.25), (0, -2.85, 8.80), (0, -3.20, 8.42)), [0.20, 0.13, 0.20], 0.22)              # bridge of the nose
    c.ball(s((0.72, -2.10, 8.25))[0], (0.38, 0.62, 0.50), 0.25, True)               # cheekbone
    c.ball(s((0, -2.45, 7.85))[0], (0.62, 0.80, 0.38), 0.20)                        # muzzle
    c.limb(across((0.42, -2.98, 7.95), (0.45, -3.04, 8.08), (0.28, -3.28, 8.22), (0, -3.36, 8.27)), [0.05, 0.10, 0.155, 0.175, 0.155, 0.10, 0.05], 0.05)      # broad pad of the nose
    c.cut.ball(s((0.23, -3.36, 8.02))[0], (0.165, 0.34, 0.095), 0.03, True)
    c.limb(s((0, -3.40, 8.18), (0, -3.28, 7.94)), [0.10, 0.07], 0.08)
    c.limb(across((0.62, -2.62, 7.66), (0.40, -3.02, 7.76), (0.18, -3.16, 7.80), (0, -3.14, 7.74)), [0.07, 0.115, 0.12, 0.08, 0.12, 0.115, 0.07], 0.07)       # upper lip
    c.limb(across((0.66, -2.25, 7.40), (0.48, -2.74, 7.22), (0.26, -2.96, 7.14), (0, -3.02, 7.14)), [0.08, 0.095, 0.10, 0.095, 0.10, 0.095, 0.08], 0.06)      # lower lip
    c.ball(s((0, -2.25, 7.05))[0], (0.52, 0.72, 0.24), 0.12)
    c.cut.ball(s((0, -2.75, 7.44))[0], (0.54, 0.95, 0.155), 0.03)
    horn(c, s((0.38, -2.90, 7.66), (0.38, -2.93, 7.54), (0.37, -2.88, 7.36)), [.06, .05, .012], 0.02)
    for at, q in (((0.60, -2.90, 8.88), (0.46, 0.50, 0.22)), ((0.40, -2.90, 8.70), (0.22, 0.36, 0.20))):       # deep black sockets
        c.cut.ball(s(at)[0], q, 0.10, True)
    eye = s((0.60, -2.40, 8.87))[0]
    c.ball(eye, 0.21, 0.0, True)
    for pen in (c, bare):
        pen.limb(bezier(s((0.13, -2.74, 9.10), (0.40, -2.76, 9.28), (0.70, -2.60, 9.47), (1.02, -2.25, 9.60)), 5), np.interp(np.linspace(0, 1, 16), [0, .35, .7, 1], [0.08, 0.19, 0.20, 0.05]), 0.10, True)       # scowling brows
    c.limb(s((0.36, -2.60, 8.70), (0.62, -2.52, 8.63), (0.88, -2.25, 8.78)), [0.06, 0.07, 0.05], 0.08, True)
    for x, z, y, u, w in ((0.72, 8.42, -2.62, 0.95, 8.02), (0.88, 8.50, -2.45, 1.16, 8.18), (0.66, 8.12, -2.72, 0.84, 7.70), (0.86, 8.12, -2.45, 1.10, 7.78), (0.80, 7.80, -2.45, 0.98, 7.40), (0.98, 8.75, -2.25, 1.25, 8.50), (0.70, 7.88, -2.62, 0.82, 7.50), (1.00, 8.35, -2.25, 1.28, 8.05), (0.95, 7.95, -2.25, 1.18, 7.60), (0.78, 8.28, -2.60, 0.98, 7.90)):       # shaggy cheeks
        horn(c, s((x, y + 0.10, z), ((x + u) / 2 + 0.05, y - 0.02, (z + w) / 2), (u, y + 0.22, w)), [.05, .055, .012], 0.10)
    horn(c, s((0, -2.10, 9.75), (0, -2.05, 10.25), (0, -1.90, 10.92)), [.44, .27, .02], 0.12, False, ((0, 1, 0), 0.7))       # crown
    horn(c, s((0.24, -2.15, 9.85), (0.34, -2.05, 10.10), (0.44, -1.90, 10.42)), [.15, .11, .02], 0.05)
    # antlers
    for path, r, k in ((((0.66, -1.75, 9.75), (0.78, -1.65, 10.35), (1.02, -1.45, 11.0), (1.25, -1.30, 11.6), (1.34, -1.25, 12.05), (1.62, -1.20, 12.7), (1.83, -1.20, 13.4), (1.80, -1.30, 14.18)),
                        (.30, .24, .195, .19, .15, .12, .10, .05), 0.15),
                       (((1.20, -1.30, 11.40), (1.62, -1.45, 11.70), (2.02, -1.55, 12.30), (2.30, -1.60, 13.06)), (.17, .14, .105, .03), 0.10),
                       (((1.31, -1.28, 11.90), (1.14, -1.45, 12.35), (1.05, -1.55, 12.86)), (.14, .115, .05), 0.08),
                       # horned mane: four great spikes a side
                       (((0.80, -1.75, 9.70), (1.30, -1.60, 10.05), (1.78, -1.45, 10.35), (2.27, -1.35, 10.90)), (.30, .24, .17, .02), 0.10),
                       (((1.05, -1.75, 9.90), (1.36, -1.80, 10.15), (1.62, -1.75, 10.52)), (.18, .13, .02), 0.10),
                       (((0.95, -1.60, 9.00), (1.42, -1.50, 9.12), (1.80, -1.40, 9.35), (2.06, -1.35, 9.70)), (.27, .19, .14, .02), 0.10),
                       (((0.95, -1.70, 8.62), (1.35, -1.65, 8.60), (1.66, -1.60, 8.66), (1.88, -1.58, 8.86)), (.20, .13, .09, .02), 0.10)):
        for pen in (c, bare):
            horn(pen, s(*path), r, k)
    # and shags between them, down to the shoulders
    rng = np.random.default_rng(6)
    for ring, y in enumerate((-2.15, -1.75, -1.2, -0.6, 0.0)):
        for a in np.arange(-66, 78 if ring < 4 else 95, 11.0) + 5 * (ring % 2):
            a = math.radians(a + rng.uniform(-4, 4))
            u, w, long = math.cos(a), math.sin(a), rng.uniform(0.75, 1.15) * (0.80 if ring < 2 else 1.0)
            r0 = (0.72, 0.85, 0.92, 0.95, 0.90)[ring]
            horn(c, [(r0 * u, y, 8.45 + r0 * w), ((r0 + 0.38 * long) * u, y + 0.10, 8.42 + (r0 + 0.38 * long) * w - 0.05), ((r0 + 0.70 * long) * u, y + 0.35, 8.52 + (r0 + 0.70 * long) * w + 0.06)],
                 [.12, .09, .012], 0.05, flat=((0, 1, 0), 0.8))
    for y, z in ((0.35, 8.0), (0.65, 7.2), (1.20, 6.3), (2.05, 5.3), (2.95, 4.2)):              # and down the spine
        for x, q in ((0.0, 1.0), (0.42, 0.7)):
            for pen in (c, bare):
                horn(pen, [(x, y - 0.35, z - 0.12 * (x > 0)), (x * 1.2, y + 0.25 * q, z + 0.10), (x * 1.4, y + 0.55 * q, z + 0.85 * q)], [.26 * q, .20 * q, .02], 0.10, x > 0)
    # beard: strands in the shadow of the jaw, gathered into three tongues
    for x, tip, long in ((0.0, 0.0, 0.82), (0.09, 0.03, 0.68), (0.20, 0.07, 0.76), (0.30, 0.30, 0.55), (0.40, 0.36, 0.85), (0.50, 0.42, 0.60), (0.60, 0.62, 0.42), (0.68, 0.68, 0.62)):
        y = -2.70 + 0.85 * x * x
        horn(c, s((x, y + 0.10, 7.10), ((x + tip) / 2 + 0.03, y + 0.05, 7.05 - long * 0.5), (tip, y + 0.26, 7.02 - long)), [.075, .065, .012], 0.06, x > 0)
    # flame blades of the shoulders
    for path, r in ((((1.55, -0.5, 5.4), (1.85, -0.2, 6.2), (2.08, 0.0, 7.0), (2.18, 0.1, 7.8), (2.30, 0.15, 8.62)), (.42, .36, .27, .17, .02)),
                    (((1.72, -0.5, 6.0), (1.86, -0.45, 6.7), (2.02, -0.35, 7.25)), (.24, .17, .02)),
                    (((1.70, -0.6, 4.7), (2.08, -0.45, 5.15), (2.38, -0.30, 5.75), (2.50, -0.25, 6.2), (2.58, -0.22, 6.72)), (.36, .30, .22, .14, .02))):
        for pen in (c, bare):
            horn(pen, s(*path), r, 0.18, flat=((1, -1, 0), 0.50))

    def skin(x, y, z):
        plain = smooth(0.0, 0.15, bare.field(x, y, z, 0.2, *(np.array([f(q) for q in (x, y, z)]) for f in (np.min, np.max))))
        ax, h = np.abs(x), z - F(0.09) * y * (z / 9 + F(0.2))
        paw = smooth(0.55, 0.95, z)
        leg = smooth(3.6, 2.9, z) * smooth(-0.4, -0.8, y)
        out = F(0.115) * plates(ax, y, z, 0.50, 3) * (1 - leg) * (1 - smooth(1.1, 0.9, ax) * smooth(2.7, 2.4, z)) + F(0.075) * plates(ax, y, z, (0.40, 0.40, 0.30), 5) * leg * smooth(0.9, 1.5, z)
        q = z * F(8.5) + F(1.6) * noise3(ax * 2.5, y * 2.5, z * 1.5, 8)              # folds round the wrists
        out += F(0.020) * (1 - np.abs(q - np.round(q)) * 2) * leg * smooth(1.6, 0.9, z)
        out = out * paw * smooth(7.6, 7.0, z + F(1.1) * smooth(-1.2, -1.7, y)) * plain
        wide = np.interp(h, [2.6, 3.2, 4.0, 5.6, 6.6], [0.55, 0.85, 1.00, 0.98, 0.70]).astype(F)
        vee = z - F(0.72) * ax + F(0.12) * ax * ax
        q = (F(6.72) - vee) / F(0.66)                                             # broad, soft, overlapping belly plates
        t = q - np.floor(q)
        plate = F(0.17) * np.sin(F(math.pi) * t ** F(1.35)).clip(0) ** F(0.45) + F(0.03) * (1 - ax / F(0.14)).clip(0, 1)
        chest = smooth(-1.2, -1.6, y) * smooth(2.5, 2.8, z) * smooth(5.62, 5.50, vee) * smooth(wide + F(0.03), wide - F(0.10), ax)
        out = out + (plate - out) * chest
        mask = smooth(1.05, 0.85, np.hypot(ax, (h - F(8.8)) * F(0.62))) * smooth(-1.7, -2.0, y)      # the face itself stays smooth
        fur = smooth(7.1, 7.6, z) * smooth(11.2, 10.6, z) * plain * (1 - mask)      # combed hair
        out += fur * F(0.050) * (F(0.45) - np.sqrt(np.abs(noise3(ax * 6 - z * 2, y * 4, z * 3.0 + ax * 2, 31))))
        part = ax / (F(0.10) + F(0.42) * (h - F(8.75)).clip(0.05)) * F(3.2) + F(0.35) * noise3(ax * 3, y * 2, z * 3, 12)     # hair parted upwards from the brow
        hair = smooth(-1.6, -1.9, y) * smooth(9.02, 9.15, h - F(0.35) * ax) * smooth(10.3, 9.9, h) * plain
        out += hair * F(0.075) * (1 - 2 * np.abs(part - np.floor(part) - F(0.5)))
        return out.astype(F)
    c.detail(skin, 0.24)
    points, faces, fine, broad = finish(*c.mesh(voxel), 0.5)
    away = np.linalg.norm(np.c_[np.abs(points[:, 0]), points[:, 1:]] - eye - (0, -0.20, -0.02), axis=1)
    return points, faces, fine, broad, smooth(0.12, 0.10, away)


def source(f, seen=None):
    """Source text of a function with every function, class and constant of this file it leans on: the key of its cache."""
    seen = {} if seen is None else seen
    codes = [f.__code__] if inspect.isfunction(f) else [m.__code__ for m in vars(f).values() if inspect.isfunction(m)]
    seen[f.__name__] = inspect.getsource(f)
    while codes:
        code = codes.pop()
        codes += [k for k in code.co_consts if inspect.iscode(k)]
        for name in code.co_names:
            g = globals().get(name)
            if name not in seen and (inspect.isfunction(g) or inspect.isclass(g)) and g.__module__ in (__name__, Clay.__module__):
                source(g, seen)
            elif name not in seen and name.isupper() and isinstance(g, (int, float, tuple, dict)):
                seen[name] = repr(g)
    return "".join(v for _, v in sorted(seen.items()))


def statue(name, make, voxel, mat, xf=None):
    """Cached mesh of a statue at a voxel size, with its relief maps as attributes."""
    what = (make.func, make.args) if isinstance(make, partial) else (make, ())
    a = cached(name, lambda: make(voxel), voxel, source(what[0]), *what[1])
    me = mesh_from(name, a[0], a[1], mat, attrs=dict(zip(("fine", "broad", "tint", "tone"), a[2:])))
    return object_from(me, name, xf=xf)


def bronze(name, ridge, body, hollow, patina, rough=0.36, rub=1.0, metal=0.92, gilt=None, glow=None):
    """Old cast bronze: dull body, black hollows with a bloom of patina, edges rubbed bright by hands and weather.
    `gilt` colours what the map `tint` marks, `glow` lights what `tone` marks."""
    n = Nodes(name)
    fine, broad = n.attr("fine"), n.attr("broad")
    drift, grain = n.noise(0.55, 5, 0.62, warp=0.8), n.noise(7.0, 5, 0.7)
    height = n.math("ADD", n.math("MULTIPLY", broad, 0.62), n.math("ADD", n.math("MULTIPLY", fine, 0.38), n.math("MULTIPLY", n.math("SUBTRACT", grain, 0.5), 0.5)))
    c = n.mix(n.ramp(height, -0.55, 0.05), hollow, n.mix(n.ramp(drift, 0.35, 0.68), body, tuple(q * 0.62 for q in body)))
    c = n.mix(n.math("MULTIPLY", n.ramp(n.math("ADD", drift, n.math("MULTIPLY", grain, 0.5)), 0.72, 0.95), 0.55), c, patina)
    c = n.mix(n.ramp(height, 0.18, 0.75, 0.0, rub), c, ridge)
    if gilt:
        leaf = n.mix(n.ramp(height, -0.6, 0.3), tuple(q * 0.12 for q in gilt), n.mix(n.ramp(grain, 0.35, 0.7), gilt, tuple(q * 0.62 for q in gilt)))
        c = n.mix(n.ramp(n.math("ADD", n.attr("tint"), n.math("MULTIPLY", n.math("SUBTRACT", drift, 0.5), 0.5)), 0.30, 0.62), c, leaf)
    r = n.math("ADD", n.ramp(height, -0.5, 0.7, rough + 0.26, rough - 0.08), n.math("MULTIPLY", n.math("SUBTRACT", grain, 0.5), 0.22))
    if glow:                                                                      # a milky ball, brighter towards its rim
        face = n.new("ShaderNodeLayerWeight")
        face.inputs["Blend"].default_value = 0.35
        milk = n.mix(n.ramp(n.math("ADD", n.math("MULTIPLY", n.noise(0.9, 4, 0.55, warp=1.5), 0.6), n.math("MULTIPLY", face.outputs["Facing"], 0.55)), 0.25, 0.95), tuple(q * 0.30 for q in glow[0]), (0.72, 0.97, 0.94))
        c = n.mix(n.attr("tone"), c, milk)
        n.put(n.bsdf.inputs["Emission Color"], milk)
        n.put(n.bsdf.inputs["Emission Strength"], n.math("MULTIPLY", n.attr("tone"), glow[1]))
    return n.done(c, r, n.bump(n.math("ADD", grain, n.math("MULTIPLY", n.noise(26.0, 3, 0.6), 0.4)), 0.012), n.ramp(height, -0.6, 0.0, 0.35, metal))


material("beasts.kirin")(lambda: bronze("beasts.kirin", (0.62, 0.58, 0.50), (0.085, 0.092, 0.098), (0.004, 0.005, 0.006), (0.035, 0.060, 0.056), 0.40, metal=0.80, gilt=(0.90, 0.80, 0.55)))
material("beasts.kirin_olive")(lambda: bronze("beasts.kirin_olive", (0.66, 0.68, 0.42), (0.215, 0.245, 0.150), (0.004, 0.007, 0.006), (0.095, 0.160, 0.130), 0.52, metal=0.45, gilt=(0.88, 0.88, 0.66)))


@material("beasts.lacquer")
def _lacquer():
    """Deep polished lacquer, crimson over black: `tint` says where the crimson lies, ridges are rubbed paler."""
    n = Nodes("beasts.lacquer")
    red, fine, broad = n.attr("tint"), n.attr("fine"), n.attr("broad")
    drift, brush = n.noise(0.45, 4, 0.6, warp=0.6), n.noise(1.0, 5, 0.65, n.scaled(3.0, 3.0, 0.7))
    crimson = n.mix(n.ramp(drift, 0.32, 0.70), (0.50, 0.024, 0.032), (0.25, 0.009, 0.016))
    black = n.mix(n.ramp(brush, 0.35, 0.75), (0.006, 0.005, 0.007), (0.022, 0.011, 0.016))
    c = n.mix(n.ramp(n.math("ADD", red, n.math("MULTIPLY", n.math("SUBTRACT", brush, 0.5), 0.35)), 0.22, 0.72), black, crimson)
    c = n.mix(n.math("MULTIPLY", n.ramp(broad, -0.1, -0.8), 0.85), c, (0.010, 0.003, 0.004))
    c = n.mix(n.math("MULTIPLY", n.ramp(fine, 0.35, 0.95), n.ramp(red, 0.1, 0.6, 0.35, 0.75)), c, (0.95, 0.16, 0.17))
    n.bsdf.inputs["Coat Weight"].default_value = 0.35
    n.bsdf.inputs["Coat Roughness"].default_value = 0.10
    return n.done(c, n.math("ADD", 0.30, n.math("MULTIPLY", brush, 0.16)), n.bump(brush, 0.006))


material("beasts.azure")(lambda: bronze("beasts.azure", (0.34, 0.60, 0.62), (0.034, 0.190, 0.240), (0.003, 0.014, 0.024), (0.12, 0.44, 0.42), 0.38,
                                                gilt=(0.86, 0.56, 0.17), glow=((0.50, 0.86, 0.90), 2.0)))
material("beasts.slate")(lambda: paint.stone("beasts.slate", (0.036, 0.060, 0.086), (0.014, 0.026, 0.040), (0.002, 0.003, 0.005), 0.7, 0.50, 0.02, 2.2))
material("beasts.jade")(lambda: paint.stone("beasts.jade", (0.020, 0.30, 0.31), (0.010, 0.16, 0.20), (0.003, 0.03, 0.04), 0.6, 0.30, 0.008, 0.5))
material("beasts.basalt")(lambda: paint.stone("beasts.basalt", (0.060, 0.068, 0.085), (0.022, 0.025, 0.034), (0.003, 0.003, 0.004), 0.5, 0.55, 0.05, 0.8))
material("beasts.tortoise")(lambda: bronze("beasts.tortoise", (0.17, 0.185, 0.21), (0.030, 0.034, 0.042), (0.002, 0.002, 0.003), (0.026, 0.050, 0.050), 0.36, 0.75, 0.25, gilt=(0.95, 0.52, 0.10)))
material("beasts.snake")(lambda: bronze("beasts.snake", (0.66, 0.50, 0.26), (0.110, 0.085, 0.045), (0.006, 0.006, 0.005), (0.050, 0.110, 0.090), 0.34, 1.0, 0.95, gilt=(1.0, 0.70, 0.16)))


@material("beasts.marble")
def _marble():
    """White stone, weathered grey in the hollows; `tone` is inlaid black stone, `tint` gold leaf."""
    n = Nodes("beasts.marble")
    fine, broad = n.attr("fine"), n.attr("broad")
    drift, grain = n.noise(0.5, 6, 0.62, warp=1.2), n.noise(5.0, 5, 0.7)
    height = n.math("ADD", n.math("MULTIPLY", broad, 0.65), n.math("ADD", n.math("MULTIPLY", fine, 0.35), n.math("MULTIPLY", n.math("SUBTRACT", grain, 0.5), 0.3)))
    c = n.mix(n.ramp(drift, 0.32, 0.70), (0.72, 0.73, 0.70), (0.50, 0.54, 0.55))
    c = n.mix(n.ramp(height, -0.75, 0.0, 0.88, 0.0), c, (0.075, 0.085, 0.095))
    ink = n.ramp(n.attr("tone"), 0.35, 0.65)
    c = n.mix(ink, c, n.mix(n.ramp(height, 0.2, 0.9), (0.010, 0.011, 0.014), (0.07, 0.075, 0.085)))
    gold = n.ramp(n.attr("tint"), 0.35, 0.65)
    c = n.mix(gold, c, n.mix(n.ramp(height, -0.6, 0.2), (0.12, 0.07, 0.018), (0.88, 0.58, 0.17)))
    r = n.mix(ink, (0.55, 0.55, 0.55), (0.22, 0.22, 0.22))
    r = n.math("ADD", paint.grey(n, r), n.math("MULTIPLY", n.math("SUBTRACT", grain, 0.5), 0.2))
    return n.done(c, r, n.bump(n.math("ADD", grain, drift), 0.012), n.math("MULTIPLY", gold, 0.95))


@material("beasts.obsidian")
def _obsidian():
    """Black stone with a cold bloom on upper planes; `tint` marks edges that hold the fire's red light, `tone` the eyes."""
    n = Nodes("beasts.obsidian")
    fine, broad, red = n.attr("fine"), n.attr("broad"), n.attr("tint")
    drift, brush = n.noise(1.6, 5, 0.6, warp=0.8), n.noise(1.0, 5, 0.7, n.scaled(9, 9, 3.0))
    height = n.math("ADD", n.math("MULTIPLY", broad, 0.65), n.math("ADD", n.math("MULTIPLY", fine, 0.35), n.math("MULTIPLY", n.math("SUBTRACT", brush, 0.5), 0.6)))
    stroke = n.math("ADD", n.math("MULTIPLY", n.noise(1.0, 3, 0.5, n.scaled(4.5, 4.5, 1.5), 0.6), 0.75), n.math("MULTIPLY", brush, 0.25))
    c = n.mix(n.math("MULTIPLY", n.ramp(stroke, 0.49, 0.55), n.ramp(broad, -0.35, 0.15)), (0.0022, 0.003, 0.0045), n.mix(n.ramp(drift, 0.35, 0.68), (0.011, 0.020, 0.030), (0.026, 0.047, 0.070)))
    c = n.mix(n.ramp(height, -0.6, 0.0), (0.003, 0.003, 0.004), c)
    c = n.mix(n.math("MULTIPLY", n.ramp(height, 0.38, 0.95), n.ramp(n.up(), -0.3, 0.6)), c, (0.20, 0.30, 0.42))
    ember = n.ramp(n.math("ADD", red, n.math("MULTIPLY", n.math("SUBTRACT", brush, 0.5), 0.9)), 0.42, 0.72)
    c = n.mix(ember, c, (0.42, 0.070, 0.046))
    c = n.mix(n.attr("tone"), c, (0.9, 0.12, 0.04))
    n.put(n.bsdf.inputs["Emission Color"], n.mix(n.attr("tone"), (0.62, 0.075, 0.045), (0.95, 0.085, 0.03)))
    n.put(n.bsdf.inputs["Emission Strength"], n.math("ADD", n.math("MULTIPLY", ember, 0.13), n.math("MULTIPLY", n.attr("tone"), 0.9)))
    return n.done(c, n.math("ADD", 0.34, n.math("MULTIPLY", brush, 0.2)), n.bump(brush, 0.006), 0.0)


def place(name):
    b = plan.BEASTS[name]
    return Matrix.Translation(b["at"]) @ Matrix.Rotation(math.radians(b["face"]), 4, "Z")


def lamp(name, at, power, colour, size):
    o = bpy.data.objects.new(name, bpy.data.lights.new(name, "POINT"))
    o.data.energy, o.data.color, o.data.shadow_soft_size, o.location = power, colour, size, at
    collection(COLL).objects.link(o)


def spot(names, at, power, colour, size):
    """A film light on one beast alone: only the named objects receive it or shade it, so the garden round it stays dark."""
    o = bpy.data.objects.new("beast light", bpy.data.lights.new("beast light", "AREA"))
    o.data.shape, o.data.size, o.data.energy, o.data.color = "DISK", size, power, colour
    group = bpy.data.collections.new("lit " + names[0])
    for name in names:
        group.objects.link(bpy.data.objects[name])
    middle = bpy.data.objects[names[0]].matrix_world @ Vector((0, 0, 8.0))
    o.matrix_world = Matrix.Translation(at) @ (Vector(at) - middle).to_track_quat("Z", "Y").to_matrix().to_4x4()
    o.light_linking.receiver_collection = o.light_linking.blocker_collection = group
    o.visible_camera = o.visible_glossy = False
    collection(COLL).objects.link(o)


def build(draft=False, view=None):
    xf = place("phoenix")
    statue("phoenix", phoenix_mesh, 0.09 if draft else 0.035, "beasts.lacquer", xf)
    east = place("dragon") @ Matrix.Rotation(math.radians(20), 4, "Z")                # faces due east
    crag = east @ Matrix.Translation((-0.5, -1.6, 2.95))
    climb = crag @ Matrix.Rotation(SLOPE - CLIMB, 4, "X")
    statue("dragon", dragon_mesh, 0.09 if draft else 0.032, "beasts.azure", climb)
    lamp("pearl", climb @ Vector((1.05, -8.75, 9.6)), 900, (0.62, 0.92, 1.0), 0.8)
    statue("crag", crag_mesh, 0.14 if draft else 0.06, "beasts.basalt", crag)
    plinth("dragon plinth", 8.4, 14.6, "black_stone", "beasts.jade", east, "slate_blue", 3.2)
    west = place("tiger")
    statue("tiger", tiger_mesh, 0.09 if draft else 0.035, "beasts.marble", west @ Matrix.Rotation(math.radians(-12), 4, "Z"))
    plinth("tiger plinth", 10.0, 14.5, "pale_stone", "black_stone", west, "coping")
    north = place("tortoise")
    statue("tortoise", tortoise_mesh, 0.10 if draft else 0.04, "beasts.tortoise", north)
    statue("snake", snake_mesh, 0.04 if draft else 0.025, "beasts.snake", north)
    plinth("tortoise plinth", 14.0, 18.5, "black_stone", "bronze_dark", north, "slate_blue")
    statue("kirin", kirin_mesh, 0.06 if draft else 0.022, "beasts.kirin", place("kirin"))
    if view and plan.VIEWS[view]["light"] == "dusk":                             # the moon stands behind most of them
        spot(("tortoise", "snake"), (32, 296, 54), 26000, (0.72, 0.88, 1.0), 6)
        spot(("snake",), (-20, 330, 40), 16000, (0.45, 0.80, 0.85), 8)
        spot(("phoenix",), (-34, -140, 30), 26000, (1.0, 0.88, 0.80), 6)
        spot(("kirin",), (-22, -36, 34), 22000, (0.75, 0.88, 1.0), 6)


def idol(draft=False, view=None):
    """The seated phoenix of painting 5 on its block, in the phoenix hall's coordinates."""
    at = Matrix.Translation((4.5, 15.75, 2.50)) @ Matrix.Rotation(math.radians(-3), 4, "Z")
    statue("idol", idol_mesh, 0.022 if draft else 0.010, "beasts.obsidian", at)


# Frieze of painting 6: each creature is a list of (points in the x-z plane, radii), about 1 m long.
FRIEZE = dict(
    hound=(([(-0.26, 0.02), (-0.10, 0.09), (0.08, 0.03), (0.24, 0.10), (0.33, 0.19)], (.07, .10, .085, .085, .06)), ([(0.32, 0.20), (0.42, 0.18), (0.50, 0.13)], (.075, .055, .025)),
           ([(0.32, 0.24), (0.24, 0.32), (0.10, 0.34)], (.03, .025, .008)), ([(-0.28, 0.05), (-0.42, 0.16), (-0.38, 0.30), (-0.50, 0.36)], (.05, .04, .035, .008)),
           ([(0.20, 0.02), (0.34, -0.10), (0.50, -0.08)], (.055, .04, .02)), ([(0.12, 0.0), (0.16, -0.16), (0.28, -0.24)], (.05, .035, .018)),
           ([(-0.18, 0.0), (-0.32, -0.10), (-0.46, -0.22)], (.07, .045, .02)), ([(-0.12, 0.0), (-0.16, -0.18), (-0.30, -0.27)], (.06, .04, .018))),
    dragon=(([(-0.50, -0.20), (-0.36, 0.02), (-0.20, 0.14), (-0.06, -0.02), (0.06, -0.18), (0.22, -0.10), (0.26, 0.10), (0.36, 0.22)], (.012, .035, .055, .065, .07, .065, .055, .05)),
            ([(0.36, 0.22), (0.45, 0.22), (0.53, 0.16)], (.07, .05, .02)), ([(0.36, 0.27), (0.27, 0.36), (0.16, 0.34)], (.03, .02, .008)), ([(0.36, 0.16), (0.44, 0.08), (0.52, 0.06)], (.03, .02, .008)),
            ([(0.20, -0.10), (0.34, -0.16), (0.44, -0.26)], (.045, .03, .01)), ([(0.04, -0.16), (-0.08, -0.24), (-0.20, -0.22)], (.045, .03, .01)), ([(-0.20, 0.14), (-0.12, 0.28), (0.0, 0.30)], (.04, .03, .008)),
            ([(-0.34, 0.02), (-0.30, -0.14), (-0.20, -0.24)], (.035, .025, .008))),
    crane=(([(-0.22, -0.06), (-0.04, 0.0), (0.12, 0.04)], (.04, .085, .06)), ([(0.12, 0.05), (0.26, 0.04), (0.34, 0.14), (0.44, 0.16), (0.56, 0.12)], (.05, .03, .028, .035, .008)),
           ([(0.04, 0.03), (-0.04, 0.22), (-0.22, 0.34)], (.07, .06, .01)), ([(-0.02, 0.02), (-0.14, 0.18), (-0.34, 0.24)], (.06, .05, .01)), ([(0.06, -0.02), (0.10, -0.18), (0.02, -0.32)], (.06, .05, .01)),
           ([(0.0, -0.03), (-0.02, -0.18), (-0.14, -0.27)], (.05, .04, .01)), ([(-0.22, -0.07), (-0.38, -0.12), (-0.52, -0.10)], (.03, .02, .012))))


def creature_mesh(name, voxel):
    """One creature of the frieze in half relief, in the x-z plane, raised towards -y."""
    c = Clay()
    for path, r in FRIEZE[name]:
        horn(c, [(x, 0, z) for x, z in path], r, 0.03, False, ((0, 1, 0), 0.55))
    return finish(*c.mesh(voxel), 0.4)


def gate_kirin(draft=False, view=None):
    """The kirin on the slate pedestal of painting 6, in the gate hall's coordinates. Its front stands at y 64. The court is
    painted to its own, higher horizon (px 1227), so the floor there has risen to z 1.28; the foot goes on below that."""
    top, depth = GATE_KIRIN["z"], 64 + 3.28
    G, stone = Geo(), "beasts.slate"
    for w, w1, z0, z1, cut in ((8.10, 8.10, -0.6, 1.70, 0.05), (7.98, 7.90, 1.69, 1.98, 0.05), (7.45, 7.40, 1.97, 2.24, 0.05), (7.25, 7.05, 2.23, 2.52, 0.07), (6.70, 5.75, 2.50, 3.86, 0.03),
                               (5.95, 5.95, 3.84, 4.02, 0.04), (6.25, 6.45, 4.01, 4.26, 0.06), (6.30, 6.30, 4.25, 4.42, 0.02), (6.62, 6.62, 4.41, 4.80, 0.06), (6.40, 6.40, 4.79, top, 0.05)):
        slab(G, w, w, z0, z1, stone, cut, w1, w1)
    lean = math.atan2(0.475, 1.36)
    kin = [statue(k, partial(creature_mesh, k), 0.012, stone) for k in FRIEZE]
    here = Matrix.Translation((0, depth, 0))
    for yaw in (0, 90, 180, 270):                                                  # sunk panel with raised frame on each battered face
        side = Matrix.Rotation(math.radians(yaw), 4, "Z") @ Matrix.Translation((0, -3.115, 3.18)) @ Matrix.Rotation(-lean, 4, "X")
        for x0, z0, x1, z1 in ((-2.32, -0.56, 2.32, -0.44), (-2.28, 0.44, 2.28, 0.56), (-2.32, -0.56, -2.20, 0.56), (2.20, -0.56, 2.32, 0.56),
                               (-3.06, -0.56, -2.52, -0.46), (2.52, -0.56, 3.06, -0.46), (-2.86, 0.46, -2.46, 0.56), (2.46, 0.46, 2.86, 0.56)):
            G.box((x0, -0.09, z0), (x1, 0.12, z1), stone, xf=side)
        for i, x in enumerate(np.linspace(-1.72, 1.72, 5)):                         # hound, dragon, crane, dragon, hound
            object_from(kin[(0, 1, 2, 1, 0)[i]].data, "frieze", xf=here @ side @ Matrix.Translation((x, -0.02, 0.0)) @ Matrix.Diagonal((-0.86 if i > 2 else 0.86, 1.2, 1.15, 1)))
        for x in (-2.66, 2.66):
            object_from(kin[1].data, "frieze", xf=here @ side @ Matrix.Translation((x, -0.02, 0.0)) @ Matrix.Rotation(math.pi / 2, 4, "Y") @ Matrix.Diagonal((0.80, 1.2, math.copysign(0.60, x), 1)))
    for o in kin:
        bpy.data.objects.remove(o)
    o = G.obj("gate pedestal", COLL)
    o.matrix_world = here
    statue("kirin", kirin_mesh, 0.06 if draft else 0.022, "beasts.kirin_olive", Matrix.Translation((0, GATE_KIRIN["y"], top)) @ Matrix.Scale(GATE_KIRIN["scale"], 4))
