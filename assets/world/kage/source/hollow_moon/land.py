"""The floating island: hull and rim, western dry garden, eastern water and beach, northern mountains, great wall, forest.

The plan is held in rasters (heights and zones, half a metre a cell) computed from the traced outlines. Rock is a signed
distance field cut into planes: convex wedges for the great masses, then `chips`, which breaks a surface into tilted flat
faces of a given size. ground(x, y) gives the finished ground height to the other modules.

Painting 2 shows the same island narrower and drooping at the sides, and it alone shows the underside: underside() builds
that view and hull() the island of painting 3.
"""
import inspect
import math
from concurrent.futures import ThreadPoolExecutor

import bpy
import numpy as np
import openvdb as vdb

import plan
from kit import COLL, Geo, Matrix, Nodes, Vector, bezier, collection, extrude, fbm, material, mesh_from, noise, object_from, offset_poly, plain, put, scatter, smooth
from paint import crease, grey, scan
from sdf import cached

F = np.float32
L = {k: np.array(v, float)[:, :2] for k, v in plan.LAYOUT.items() if isinstance(v, list) and isinstance(v[0], list) and len(v[0]) in (3, 4) and not isinstance(v[0][0], str)}
WATER = -1.0                                             # lake level

# ---- Plan ---------------------------------------------------------------------------------------------------------
NORTH_RIM = [(-296, 240), (-292, 290), (-272, 345), (-222, 400), (-150, 452), (0, 470), (145, 464), (240, 436), (300, 360), (316, 270), (306, 190), (276, 130)]
RIM = np.concatenate([L["rim_west"], NORTH_RIM, L["rim_east"][::-1]])
TERRACE = np.concatenate([L["terrace_parapet_W"], L["terrace_parapet_E"][::-1]])
COURT = np.array(plan.COURT)


def lift(points, z, traced=1.0):
    """Move traced points to another height along the line of sight of painting 3, so that they stay in place there."""
    p, k = np.asarray(points, float), (130 - z) / (130 - traced)
    return np.c_[p[:, 0] * k, (p[:, 1] + 295.7) * k - 295.7]


BASTION_Z = 3.0
BASTION = lift([(-237, 124), (-210.9, 121.5), (-213.3, 150.6), (-222.6, 195.1), (-230.1, 248.1), (-256, 250), (-290.3, 200.9), (-282.7, 149.6)], BASTION_Z + 1)
STAIR = np.array([(-211.0, 169.0), (-197.5, 151.0)])     # head and foot of the bastion stair
GARDEN = np.concatenate([[(-60.6, -83.1)], L["W1_outer"][2:], L["W2_outer_mid"][::-1], L["W3_outer_north"][:3], [(-236, 117)], BASTION[[7, 6, 5]],
                         [(-256, 252), (-107.8, 252), (-107.8, 40.5), (-60.6, 40.5)]])
PATH = np.concatenate([L["path_left_edge"], [(-67.5, -12.0), (-60.5, -12.0), (-60.5, 5.0)], L["path_right_edge"][:4][::-1]])
MID = np.concatenate([[(-148.5, -45.7), (-151.5, -13.7), (-179.4, -13.7), (-190.9, 3.1), (-188.5, 12.2), (-197.4, 13.5), (-211.4, 36.4), (-207, 41)], L["canyon_edge_mid"]])
NPLATE = np.concatenate([[(-171.7, 126.5), (-175.6, 144.7), (-167.5, 66.2), (-122.2, 6.7), (-121.7, 10.6)], L["canyon_edge_N"][[6, 5, 4, 3, 2]], [(-147.5, 124)]])
CANYON = np.array([(-147.5, 122.5), (-138.5, 103.5), (-133.4, 82.3), (-136.4, 54.3), (-139.1, 37.9), (-131.9, 22.9), (-121.7, 10.6), (-119, 6), (-120, 23), (-125.5, 122.5)])
WALK = np.array([(-125.7, 120.5), (-120.2, 21.9), (-78, 21.4), (-77.2, 3.5), (-60, 5), (-60, -12), (-76.9, -10.6), (-76.4, -29), (-109, -28.3), (-109, -33.2), (-76.2, -33.6), (-75.6, -84),
                 (-60, -84), (-60, 41), (-107, 41), (-107, 253), (-186, 253), (-176, 150), (-171, 127.5), (-155.2, 127.5), (-146.5, 122.5), (-126, 122.5)])
PITS = [np.array([(-121.2, 22.9), (-79.1, 22.4), (-78.2, 3.5), (-119, 5.6)]), L["W7_pit"][:4]]
TIGER, TORTOISE, DRAGON = (plan.BEASTS[k]["at"] for k in ("tiger", "tortoise", "dragon"))
PLACE = (1.4, 20.4, 0.4)                                 # ground under tiger, tortoise and dragon, 3.6 m below the plinth tops
BED = 0.3                                                # paving stones stand this much above the rock they lie on
LAKE = bezier(np.concatenate([L["lake_shore_ccw"], L["lake_shore_ccw"][:1]]), 6)[:-1]
BEACH = np.concatenate([bezier(L["beach_outer"], 6), [(150, 62), (120, 30), (110, -20)]])
RIVER = bezier(np.array(plan.LAYOUT["river_centre_xyz_width"]), 14)
RIVER[:, 3] = np.maximum(RIVER[:, 3], 14.0) + 15 * smooth(296, 330, RIVER[:, 1])     # a flat view: the high reach must be broad to show
AXIS = np.array([0.0, 60.0])                             # plan point over the lowest tip
DROP = 27 / 190 ** 2                                     # sag of the rim in painting 2, z = -DROP x^2


def inside(x, y, poly):
    """Signed distance to a closed outline, positive inside."""
    x, y = np.asarray(x, F), np.asarray(y, F)
    d, odd = np.full(x.shape, 1e9, F), np.zeros(x.shape, bool)
    for (ax, ay), (bx, by) in zip(poly, np.roll(poly, -1, 0)):
        ex, ey, px, py = F(bx - ax), F(by - ay), x - F(ax), y - F(ay)
        t = np.clip((px * ex + py * ey) / F(ex * ex + ey * ey + 1e-9), 0, 1)
        d = np.minimum(d, (px - t * ex) ** 2 + (py - t * ey) ** 2)
        if by != ay:
            odd ^= ((ay > y) != (by > y)) & (px < (y - F(ay)) * F((bx - ax) / (by - ay)))
    return np.where(odd, 1, -1) * np.sqrt(d)


def along(x, y, line):
    """Distance to a polyline and the values of its further columns at the nearest point."""
    best, out = np.full(x.shape, 1e9, F), [np.zeros(x.shape, F) for _ in range(line.shape[1] - 2)]
    for a, b in zip(line, line[1:]):
        e = b[:2] - a[:2]
        t = np.clip(((x - F(a[0])) * F(e[0]) + (y - F(a[1])) * F(e[1])) / F(e @ e + 1e-9), 0, 1)
        d = (x - F(a[0]) - t * F(e[0])) ** 2 + (y - F(a[1]) - t * F(e[1])) ** 2
        near = d < best
        best[near] = d[near]
        for k, q in enumerate(out):
            q[near] = (a[k + 2] + t[near] * (b[k + 2] - a[k + 2]))
    return [np.sqrt(best)] + out


def blend(a, b, t):
    return a + (b - a) * t


def slabs(x, y, sx, sy, seed):
    """Random number of the broken stone plate a point lies on: cells stretched along x, with straight borders."""
    x, y = x + 0.35 * y, y + 1.2 * noise(x / 9, y / 9, seed + 7)
    u, v = x / sx, y / sy
    iu, iv, best, who = np.floor(u), np.floor(v), np.full(x.shape, 9.0), np.zeros(x.shape)
    import core
    for i in (-1, 0, 1):
        for j in (-1, 0, 1):
            h = [core._hash(iu + i, iv + j, seed + s) for s in (0, 1, 2)]
            d = (iu + i + h[0] - u) ** 2 + (iv + j + h[1] - v) ** 2
            who = np.where(d < best, h[2], who)
            best = np.minimum(best, d)
    return who


# ---- Rasters ------------------------------------------------------------------------------------------------------
CELL, X0, Y0, NX, NY = 0.5, -330.0, -160.0, 1330, 1290
DRAWN = ("h", "slope", "rim", "garden", "g", "gslope", "soil", "sand", "marsh", "river", "wild", "calm", "gtop", "built", "crown", "court", "htop")


def reach(x, y):
    """The river at points: distance to its middle, water level, width. Where it crosses the high bank the sheet of water
    leans with the bank, so that it shows from afar."""
    d, z, w, cy = along(x, y, np.c_[RIVER, RIVER[:, 1]])
    return d, z + 0.26 * smooth(292, 325, cy) * np.clip(y - cy, -20, 20), w


def path_z(y):
    return -2.0 * smooth(20, 70, y) * smooth(240, 165, y)


def _draw():
    """All plan rasters: ground height without fine relief, steepness, zones."""
    x, y = np.meshgrid(X0 + CELL * np.arange(NX, dtype=F), Y0 + CELL * np.arange(NY, dtype=F))
    wob = [(2.6 * fbm(x / 21, y / 21, 3, s)).astype(F) for s in (3, 4)]
    rim, garden = inside(x + wob[0], y + wob[1], RIM), inside(x, y, GARDEN)
    court = np.maximum(inside(x, y, COURT), inside(x, y, TERRACE))
    lake, sandy = inside(x, y, LAKE), inside(x, y, BEACH)
    roll = fbm(x / 26, y / 26, 4, 11)
    # Forest bank rising to the great wall, falling again towards the rim.
    bank = 58.5 * np.clip((y - 255) / 164, 0, 1) * smooth(4, 42, rim) * smooth(300, 262, x)
    wild = smooth(238, 262, y)
    h = 0.1 + bank + roll * (0.35 + 1.9 * wild) - 2.6 * smooth(9, 0, rim)
    # East: marsh, lake, beach, river.
    marsh = smooth(56, 62, x) * smooth(-38, -46, y) * smooth(4, 13, rim) * smooth(0, -3, np.maximum(lake, sandy)) * smooth(0, -2, court)
    h = blend(h, -1.9 + 0.75 * noise(x / 9, y / 7, 15) + 0.9 * smooth(24, 9, rim), marsh)
    shore = np.where(sandy > -2, -1 + 2.3 * (1 - np.exp(np.minimum(lake, 0) / 9)), np.minimum(h, -1 - lake * 0.45))
    on = np.where(sandy > -2, smooth(-2, 1, sandy), smooth(-7, -2, lake))
    h = np.where(lake > 0, -1 - 3.6 * (1 - np.exp(-lake / 9)), blend(h, np.minimum(shore, h + 9), on))
    sand = smooth(-1.6, 0.6, sandy + 1.6 * noise(x / 4, y / 4, 17)) * smooth(14, 9, lake)
    rd, rz, rw = reach(x, y)
    rd = rd + 1.1 * noise(x / 6, y / 6, 19)
    river = rd - rw / 2 - 1.8
    h = blend(h, rz + 0.75, smooth(15, 3, river) * (lake < 0))
    h = np.minimum(h, np.where(river < 4, blend(h, rz - 1.5, smooth(0.6, -2.4, river)), h))
    # West: ochre shelf outside the walls, dropping under the walls in the south.
    south = smooth(-26, -52, y)
    shelf = -3.4 - 9.0 * south - 2.2 * smooth(60, 120, y) + 2.4 * (slabs(x, y, 17, 9, 21) - 0.5) + 0.8 * (slabs(x, y, 6, 3.4, 22) - 0.5)
    west = smooth(262, 250, y) * ((x < -60) | (y < -84) & (x < 61.5))
    h = blend(h, shelf, west)
    r, t = np.hypot(x - DRAGON[0], y - DRAGON[1]), np.arctan2(y - DRAGON[1], x - DRAGON[0])
    h = np.maximum(h, PLACE[2] - 7 * smooth(5.0, 9.0, r + 0.8 * noise(t * 2, r / 9, 23)))
    r = np.hypot(x - TORTOISE[0], y - TORTOISE[1])
    h = blend(h, PLACE[1] - BED, smooth(26, 12, r))
    h = np.where(court > 0.4, -1.6, h)
    # The garden has its own finer mesh; the hull passes well below it.
    g = _garden_height(x, y, garden)
    h = blend(h, -13.0, smooth(0.6, 1.6, garden))
    soil = np.clip(wild + smooth(60, 66, x) * (court < 0), 0, 1) * (1 - sand) * (1 - np.clip(west, 0, 1))
    steep = lambda q: np.hypot(*np.gradient(q, CELL))
    # Level floors of the garden, where the rock has no relief.
    calm = np.maximum(np.maximum(inside(x, y, PATH), inside(x, y, WALK)), 14.5 - np.hypot(x - TIGER[0], y - TIGER[1]))
    calm = np.minimum(calm, -np.max([inside(x, y, p) for p in PITS], 0))
    # How high the heads of the buttresses may rise: above the ground only outside the walls, and well below the stair.
    free = smooth(1, -1, garden) * smooth(-24, -40, y) * smooth(0, -2, inside(x, y, TERRACE)) * smooth(62, 58, x)
    return [q.astype(F) for q in (h, steep(h), rim, garden, g, steep(g), soil, sand, marsh, river, wild, smooth(-0.4, 0.6, calm), _highest(g, 5), np.maximum(court, garden), np.where((np.abs(x) < 10) & (y < -112), np.minimum(h - 0.8, -16), h - 0.8 + 8.5 * free), court, _highest(h, 5))]


def _highest(q, k):
    """Largest value within k cells: the level that broken edges must not rise above."""
    for axis in (0, 1):
        q = np.max([np.roll(q, i, axis) for i in range(-k, k + 1)], 0)
    return q


def _garden_height(x, y, garden):
    big, small = slabs(x, y, 21, 8, 31), slabs(x, y, 6.5, 3.2, 32)
    bed = 1.3 * (big - 0.5) + 0.3 * (small - 0.5)
    wob = 1.5 * noise(x / 5.5, y / 5.5, 33) + 1.2 * (slabs(x, y, 5, 4, 34) - 0.5)          # the plates' edges are broken
    cut = lambda poly, a=-0.6, b=0.6: smooth(a, b, inside(x, y, poly) + wob)
    clean = lambda poly: smooth(-0.3, 0.3, inside(x, y, poly))
    path = inside(x, y, PATH)
    low = -5.6 + bed + 1.6 * smooth(30, 60, y)
    floor = path_z(y) - 0.5 - 3.6 * smooth(-1, -26, path) + 0.8 * bed
    g = blend(low, floor, smooth(-24, -4, y) * smooth(-105, -125, x))
    g = blend(g, blend(1.5, -4.2, smooth(-16, -42, y)) - 0.9 * smooth(3, 22, inside(x, y, MID)) + 0.9 * bed, cut(MID))
    g = blend(g, blend(-0.5, -4.4, smooth(92, 114, y)) + path_z(y) * smooth(-30, 0, path) + 0.55 * bed, cut(NPLATE))
    g = blend(g, -10.4 + bed, cut(CANYON) * smooth(-0.6, 0.6, inside(x, y, CANYON) + wob))
    g = blend(g, 0.0, clean(WALK))
    for pit in PITS:
        g = blend(g, -3.8 + bed, clean(pit))
    g = blend(g, path_z(y) - BED, smooth(-1.2, 0.2, path))
    r = np.hypot(x - TIGER[0], y - TIGER[1])
    g = blend(g, PLACE[0] - BED, smooth(15.5, 13.5, r + 0.6 * noise(x / 3, y / 3, 35)))
    # The bastion and the rubble below its stair.
    up = clean(BASTION)
    d = np.array(STAIR[1] - STAIR[0])
    q = np.clip(((x - STAIR[0][0]) * d[0] + (y - STAIR[0][1]) * d[1]) / (d @ d), 0, 1)
    g = blend(g, BASTION_Z + 0.25 * bed, up)
    off = np.abs((x - STAIR[0][0]) * d[1] - (y - STAIR[0][1]) * d[0]) / np.hypot(*d)
    on = (off < 5) & (q > 0) & (q < 1)
    return np.where(on, BASTION_Z + (-2.0 - BASTION_Z) * q - 0.8, g)


def bilinear(m, u, v):
    """Table m at column u, row v."""
    u, v = np.clip(u, 0, m.shape[1] - 1.01), np.clip(v, 0, m.shape[0] - 1.01)
    i, j = u.astype(np.int32), v.astype(np.int32)
    a, b = (u - i).astype(F), (v - j).astype(F)
    return (m[j, i] * (1 - a) + m[j, i + 1] * a) * (1 - b) + (m[j + 1, i] * (1 - a) + m[j + 1, i + 1] * a) * b


_maps = {}


def sheet(name, x, y):
    """Raster value at points (bilinear)."""
    if not _maps:
        _maps.update(zip(DRAWN, cached("land_maps", _draw, *map(inspect.getsource, (reach, _draw, _garden_height, _highest, path_z, slabs, along, inside)), plan.LAYOUT,
                                  str((RIM, RIVER[:, 3].min(), GARDEN, MID, NPLATE, CANYON, WALK, PLACE, BED, BASTION, STAIR)))))
    return bilinear(_maps[name], (np.asarray(x, F) - X0) / CELL, (np.asarray(y, F) - Y0) / CELL)


def ground(x, y):
    """Height of the ground, 0 where precinct.py lays its paving. Good to about 0.2 m on soil and paths, less on broken rock;
    under the paving stones of land.py it is the bed, BED below their tops."""
    x, y = np.asarray(x, float), np.asarray(y, float)
    h = np.where(sheet("garden", x, y) > 0.8, sheet("g", x, y), sheet("h", x, y))
    return np.where(np.maximum(inside(x, y, COURT), inside(x, y, TERRACE)) > 0, 0.0, h)


# ---- Rock ---------------------------------------------------------------------------------------------------------
_table = np.random.default_rng(8).random((8192, 7)).astype(F)


def chips(x, y, z, size, seed, hollow=True, turn=0.5):
    """Broken faces: (height, random number per face). `size` metres in x, y, z.

    Every cell carries a tilted, slightly curved plane; the lowest one shows. The result is flat scoops with sharp arrises
    between them, as when a flake is struck off. hollow=False shows the highest: blocks with sharp grooves between them.
    """
    c, s = F(math.cos(turn)), F(math.sin(turn))
    p = [(x * c + y * s) / F(size[0]) + F(seed), (y * c - x * s) / F(size[1]), z / F(size[2]) + F(0.13) * x / F(size[0])]
    cell = [np.floor(q) for q in p]
    f = [q - i for q, i in zip(p, cell)]
    ix, iy, iz = (q.astype(np.int32) for q in cell)
    best, who = np.full(x.shape, 99, F), np.zeros(x.shape, F)
    k = F(1 if hollow else -1)
    for i in (-1, 0, 1):
        for j in (-1, 0, 1):
            for m in (-1, 0, 1):
                t = _table[((ix + i) * 73856093 ^ (iy + j) * 19349663 ^ (iz + m) * 83492791 ^ seed * 7919) & 8191]
                r = [f[0] - i - t[..., 0], f[1] - j - t[..., 1], f[2] - m - t[..., 2]]
                v = k * (t[..., 3] - F(0.5)) * F(0.40) + sum((t[..., 4 + a] - F(0.5)) * r[a] for a in range(3)) * F(1.7) + sum(q * q for q in r) * F(0.34)
                near = v < best
                best = np.where(near, v, best)
                who = np.where(near, t[..., 3], who)
    return k * (best + F(0.12)), who


class Rock:
    """Convex wedges and height fields joined into one solid, then broken by `relief` near the surface."""

    def __init__(self, relief, reach):
        self.shapes, self.relief, self.reach = [], relief, reach

    def add(self, f, lo, hi, op="add"):
        self.shapes.append((f, np.asarray(lo, float), np.asarray(hi, float), op))

    def wedge(self, centre, foot, r, top, seed, sides=7, neck=0.5, dome=0.35, tip=1.5, squash=1.0, limit=None, within=None):
        """Many-sided block about the line from `centre` (x, y at height `top`) to `foot` (x, y, z).

        neck: share of the height, from the foot, over which it widens from `tip` to r (0 = straight sides).
        dome: height of the rounded head as a share of r. limit(x, y) cuts it off above, within(x, y) < 0 at the side.
        """
        rng = np.random.default_rng(seed)
        cx, cy = centre[:2]
        fx, fy, fz = foot
        tall, zk = top - fz, fz + neck * (top - fz)
        planes = []
        for ring, n in (("side", sides), ("point", sides), ("head", 5), ("crown", 4)):
            for a in (np.arange(n) + rng.uniform(-0.32, 0.32, n) + rng.random()) * 2 * math.pi / n:
                out = np.array([math.cos(a), math.sin(a) / squash])
                if ring == "side":
                    q, at = (*out, 0.05), (r * rng.uniform(0.84, 1.08), zk)
                elif ring == "point":
                    if neck <= 0:
                        continue
                    slope = (r - tip) / (zk - fz) * rng.uniform(0.8, 1.25)
                    q, at = (*out, -slope), (tip * rng.uniform(0.7, 1.3), fz)
                else:
                    slope, reach = (0.65, 0.82) if ring == "head" else (2.1, 0.40)
                    q, at = (*out, slope * rng.uniform(0.8, 1.3)), (r * reach, top - dome * r * (0.85 if ring == "head" else 0.25) * rng.uniform(0.8, 1.2))
                k = np.linalg.norm(q)
                planes.append((q[0] / k, q[1] / k, q[2] / k, at[0] / k * 1.0 + at[1] * q[2] / k))
        planes = np.array(planes, F)

        def f(x, y, z):
            t = (F(top) - z) / F(tall)
            u, v = x - F(cx) - t * F(fx - cx), y - F(cy) - t * F(fy - cy)
            d = np.full(x.shape, -1e9, F)
            for a, b, c, e in planes:
                np.maximum(d, a * u + b * v + c * z - e, out=d)
            d = np.maximum(d, np.maximum(z - F(top), F(fz) - z))
            if within is not None:
                d = np.maximum(d, -within(x, y))
            return d if limit is None else np.maximum(d, z - limit(x, y))
        lo, hi = np.minimum((cx, cy, fz), (fx, fy, fz)), np.maximum((cx, cy, top), (fx, fy, top))
        m = 1.5 * r / min(squash, 1)
        self.add(f, lo - (m, m, 0), hi + (m, m, 0))

    def tor(self, at, r, top, foot, base, seed, sides=8, dome=0.9, squash=1.0):
        """Upright block with a round head: half width r under the head, `base` at height foot."""
        rng = np.random.default_rng(seed)
        cx, cy = at
        shoulder = top - dome * r
        lean = (base - r) / max(shoulder - foot, 1)
        planes = []
        for n, slope, reach, z in ((sides, lean, 1.0, shoulder), (6, 0.8, 0.90, shoulder + 0.25 * dome * r), (5, 2.4, 0.55, top - 0.18 * dome * r)):
            for a in (np.arange(n) + rng.uniform(-0.3, 0.3, n) + rng.random()) * 2 * math.pi / n:
                q = np.array([math.cos(a), math.sin(a) / squash, slope * rng.uniform(0.7, 1.35)])
                k = np.linalg.norm(q)
                planes.append((*(q / k), (r * reach * rng.uniform(0.86, 1.08) + q[2] * z) / k))
        planes = np.array(planes, F)

        def f(x, y, z):
            u, v = x - F(cx), y - F(cy)
            d = np.maximum(z - F(top), F(foot) - z)
            for a, b, c, e in planes:
                np.maximum(d, a * u + b * v + c * z - e, out=d)
            return d
        m = 1.5 * max(base, r) / min(squash, 1)
        self.add(f, (cx - m, cy - m, foot), (cx + m, cy + m, top))

    def field(self, x, y, z, lo, hi, pad):
        d = np.full(x.shape, F(60))
        for f, a, b, op in self.shapes:
            if op == "add" and (np.any(a - pad > hi) or np.any(b + pad < lo)):
                continue
            d = np.minimum(d, f(x, y, z)) if op == "add" else np.maximum(d, f(x, y, z))
        return d

    def mesh(self, voxel, tile=48, workers=6):
        """(points, quads). Tiles that the surface cannot reach are skipped after a look at 4 x 4 x 4 samples."""
        solid = [s for s in self.shapes if s[3] == "add"]
        lo = np.min([s[1] for s in solid], 0) - self.reach - 3 * voxel
        n = np.ceil((np.max([s[2] for s in solid], 0) + self.reach + 3 * voxel - lo) / voxel).astype(int) + 1
        grid, wide = vdb.FloatGrid(3 * voxel), F(3 * voxel)

        def job(at):
            a, b = lo + np.array(at) * voxel, lo + (np.array(at) + tile) * voxel
            pad, gap = self.reach + 4 * voxel, tile / 3 * voxel
            axes = lambda m: np.meshgrid(*[F(q) + np.linspace(0, tile, m, dtype=F) * F(voxel) for q in a], indexing="ij")
            d = self.field(*axes(4), a, b, pad + gap)
            if np.abs(d).min() > gap * 1.25 + self.reach:
                return at, d.flat[0] < 0
            x, y, z = np.meshgrid(*[F(q) + np.arange(tile, dtype=F) * F(voxel) for q in a], indexing="ij")
            d = self.field(x, y, z, a, b, pad)
            near = np.abs(d) < self.reach + 3 * voxel
            if near.any():
                d[near] -= self.relief(x[near], y[near], z[near])[0]
            return at, np.clip(d, -wide, wide)
        spots = [(i, j, k) for i in range(0, n[0], tile) for j in range(0, n[1], tile) for k in range(0, n[2], tile)]
        with ThreadPoolExecutor(workers) as pool:
            for at, d in pool.map(job, spots, chunksize=8):
                if isinstance(d, np.ndarray):
                    if d.min() < wide:
                        grid.copyFromArray(np.ascontiguousarray(d), ijk=tuple(map(int, at)), tolerance=0.0)
                elif d:
                    grid.fill(tuple(map(int, at)), tuple(int(q + tile - 1) for q in at), -3 * voxel, False)
        p, q = grid.convertToQuads(0.0)
        return np.asarray(p, float) * voxel + lo, np.asarray(q).astype(np.int32)

    def probe(self, p, n, reach, tile=36.0, workers=6):
        """Distances of the rough solid at points p, moved by each of `reach` along n: an array (len(reach), points)."""
        cell = np.floor(p / F(tile)).astype(np.int64) @ (1, 4096, 4096 ** 2)
        out, idx = np.zeros((len(reach), len(p)), F), np.argsort(cell)

        def job(g):
            for k, s in enumerate(reach):
                q = p[g] + n[g] * F(s)
                out[k, g] = self.field(*q.T, q.min(0), q.max(0), 40)
        with ThreadPoolExecutor(workers) as pool:
            list(pool.map(job, np.split(idx, np.flatnonzero(np.diff(cell[idx])) + 1)))
        return out

    def gaps(self, p, t, reach=(5, 13, 28)):
        """0 on open faces .. 1 deep between the masses: how much nearer the rock is, some way out from a face, than it
        would be before a free wall. This is what the painter draws black."""
        a, b, c = p[t].astype(F).transpose(1, 0, 2)
        n = np.cross(b - a, c - a)
        n /= np.linalg.norm(n, axis=1, keepdims=True) + F(1e-9)
        d = self.probe((a + b + c) / 3, n, (0, *reach))
        return np.clip(1 - (d[1:] - d[0]) / np.array(reach, F)[:, None], 0, 1).mean(0)

    def behind(self, count, p, t):
        """Metres by which a face lies outside the first `count` shapes: the core seen between its buttresses."""
        front = Rock(None, 0)
        front.shapes = self.shapes[:count]
        c = p[t].mean(1).astype(F)
        return front.probe(c, c, (0,))[0]

    def bake(self, voxel, keep=0.12):
        """(points, triangles, then per face: tone, hollow, gap). Edge collapse down to the share `keep` of the faces is
        the chisel: it leaves flat planes that meet in sharp arrises along the creases of the relief."""
        p, q = self.mesh(voxel)
        p, t = without_crumbs(*chisel(p, q, keep))
        c = p[t].mean(1).astype(F)
        out = [self.relief(*c[i:i + 400000].T) for i in range(0, len(c), 400000)]
        tone, hollow = (np.concatenate([o[k] for o in out]).astype(F) for k in (1, 2))
        near = neighbours(p, t)
        return p.astype(F), t, tone[voted(near, np.round(tone * 20))], hollow[voted(near, np.round(hollow * 4))], self.gaps(p, t)


def chisel(p, q, keep):
    me = bpy.data.meshes.new("chisel")
    me.from_pydata(p.tolist(), [], q.tolist())
    o = bpy.data.objects.new("chisel", me)
    bpy.context.scene.collection.objects.link(o)
    m = o.modifiers.new("chisel", "DECIMATE")
    m.ratio, m.use_collapse_triangulate = keep, True
    out = o.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
    v, t = np.empty(len(out.vertices) * 3, F), np.empty(len(out.loops), np.int32)
    out.vertices.foreach_get("co", v)
    out.loops.foreach_get("vertex_index", t)
    bpy.data.objects.remove(o)
    bpy.data.meshes.remove(me)
    return v.reshape(-1, 3), t.reshape(-1, 3)


def neighbours(p, t):
    """The three triangles that share an edge with each one (itself where there is none)."""
    e = np.sort(np.concatenate([t[:, [0, 1]], t[:, [1, 2]], t[:, [2, 0]]]), 1).astype(np.int64)
    key = e[:, 0] * len(p) + e[:, 1]
    order, out = np.argsort(key), np.tile(np.arange(len(t)), 3)
    k = np.flatnonzero(np.diff(key[order]) == 0)
    a, b = order[k], order[k + 1]
    out[a], out[b] = b % len(t), a % len(t)
    return out.reshape(3, -1)


def voted(near, label, rounds=4):
    """Index of the triangle whose value each one takes: a triangle gives in when two neighbours agree against it. This
    straightens the saw-toothed borders of the flat tones."""
    who = np.arange(len(label))
    for _ in range(rounds):
        a, b, c = (label[who[q]] for q in near)
        who = np.where((a == b) | (a == c), who[near[0]], np.where(b == c, who[near[1]], who))
    return who


def without_crumbs(p, t, share=0.002):
    """Drop the loose bits that the relief cuts off a mass: pieces with less than this share of all faces."""
    piece = np.arange(len(p))
    while True:                                          # every point takes the lowest number among its neighbours
        low, new = piece[t].min(1), piece.copy()
        for k in range(3):
            np.minimum.at(new, t[:, k], low)
        new = new[new]
        if np.array_equal(new, piece):
            break
        piece = new
    faces = piece[t[:, 0]]
    t = t[np.bincount(faces, minlength=len(p))[faces] >= share * len(t)]
    used, index = np.unique(t, return_inverse=True)
    return p[used], index.reshape(-1, 3).astype(np.int32)


def broken(x, y, z, k, seed, tall=1.9):
    """Rock face at one scale k (metres across the main blocks): relief, tone per face, and 0..1 in the grooves."""
    a, wa = chips(x, y, z, (k, k, k * tall), seed, False)
    b, wb = chips(x, y, z, (k * 0.46, k * 0.46, k * 0.85 * tall / 1.9), seed + 1, True, 1.1)
    c, wc = chips(x, y, z, (k * 0.19, k * 0.19, k * 0.34), seed + 2, True, 0.2)
    d = F(0.36 * k) * a + F(0.17 * k) * b + F(0.055 * k) * c
    return d, wa * F(0.45) + wb * F(0.38) + wc * F(0.17), np.clip(F(0.42) - a * F(1.1) - b * F(0.5), 0, 1)


# ---- Hull ---------------------------------------------------------------------------------------------------------
# Painting 2. Lower outline of the island as (x, z) at the depths of SPEC 4 (304 m at the sides, 345 m in the middle).
OUTLINE = np.array([(-198, 40), (-198, -17), (-191, -27), (-180, -42), (-176, -43), (-170, -54), (-166, -51), (-155, -74), (-152, -64), (-150, -66), (-149, -60), (-143, -60), (-138, -71), (-129, -88), (-121, -94), (-114, -105), (-107, -100),
                    (-105, -91), (-97, -88), (-93, -96), (-82, -106), (-75, -122), (-61, -137), (-54, -129), (-46, -117), (-38, -126), (-33, -138), (-24, -146), (-20, -145), (-9, -155), (2, -166), (14, -156), (33, -137), (48, -119), (55, -114),
                    (57, -123), (63, -128), (67, -138), (74, -130), (83, -116), (96, -103), (107, -94), (113, -101), (121, -112), (127, -103), (132, -88), (138, -78), (145, -75), (150, -66), (155, -58), (160, -56), (163, -63), (166, -53),
                    (175, -39), (185, -27), (190, -21), (198, -14), (198, 40)], float)
# Its buttresses, read off at the pixel: head u, v, tip u, v, half width in metres, how far the tip lies behind the lip.
FRONT = [(150, 1035, 200, 1100, 9, 4), (230, 1055, 284, 1230, 11, 8), (320, 1030, 374, 1325, 13, 12), (420, 1020, 470, 1190, 11, 6), (520, 1000, 588, 1275, 13, 10), (655, 980, 738, 1395, 23, 16), (820, 990, 813, 1342, 14, 12),
         (950, 965, 972, 1368, 15, 14), (1130, 945, 1133, 1440, 23, 14), (1238, 965, 1212, 1312, 12, 12), (1355, 960, 1332, 1350, 18, 14), (1470, 965, 1475, 1165, 12, 8), (1590, 970, 1560, 1286, 17, 12), (1715, 980, 1700, 1290, 15, 12),
         (1812, 1015, 1790, 1255, 13, 10), (1905, 1035, 1880, 1332, 13, 12), (2005, 1055, 1984, 1265, 11, 8), (2075, 1065, 2050, 1215, 9, 5), (2120, 1065, 2100, 1130, 7, 3),
         (450, 1100, 600, 1462, 19, 34), (330, 1090, 430, 1245, 9, 26), (720, 1230, 870, 1600, 25, 62), (900, 1250, 890, 1520, 15, 50), (985, 1290, 990, 1545, 16, 58), (1030, 1300, 1056, 1634, 18, 74), (1125, 1300, 1163, 1712, 32, 84), (1290, 1280, 1262, 1590, 20, 66),
         (1400, 1270, 1375, 1520, 18, 54), (1510, 1230, 1470, 1605, 23, 62), (1650, 1240, 1590, 1490, 18, 48), (1860, 1050, 1752, 1502, 17, 34), (1590, 1230, 1540, 1420, 12, 40), (560, 1200, 660, 1420, 13, 40), (1300, 1100, 1290, 1400, 11, 26), (1040, 1100, 1045, 1420, 10, 28)]


def lip(x, y):
    """Ground of the front view and the distance from its rim: lumps before the gate, sagging to both sides."""
    rim = sheet("rim", x / np.where(x > 0, F(0.857), F(0.895)), y)
    lump = fbm(x / 13, y / 13, 3, 41)
    return (-1.6 + 3.4 * lump * smooth(26, 8, rim) - 5.5 * smooth(8, 22, rim) - 1.5 * smooth(5, 0, rim) - DROP * x * x - 3.0 * smooth(66, 48, np.abs(x))).astype(F), rim


def underside(voxel):
    """The island as painting 2 shows it: buttresses hang from the lip in three tiers before a dark core, and the whole is
    cut to the painted outline, along the sight lines of that picture."""
    far = np.interp(np.abs(OUTLINE[:, 0]), (40, 100), (345, 304))
    outline = np.c_[OUTLINE[:, 0], OUTLINE[:, 1] + 9] / far[:, None]
    step, u0, v0 = 0.002, -0.70, -0.55
    cone = inside(*np.meshgrid(u0 + step * np.arange(700), v0 + step * np.arange(350)), outline)
    xs = np.arange(-220.0, 220.0)
    ys = np.arange(-140.0, 60.0, 0.5)
    gx, gy = np.meshgrid(xs, ys)
    brink = ys[np.argmax(lip(gx.astype(F), gy.astype(F))[1] > 0, axis=0)]         # where the rim lies, from the south
    brink = np.convolve(np.pad(brink, 4, "edge"), np.ones(9) / 9, "valid")
    edge = lambda x: np.interp(x, xs, brink).astype(F)

    def core(x, y, z):
        h, rim = lip(x, y)
        fall = np.maximum(h - F(3) - z, 0)
        back = F(4) + np.minimum(np.minimum(fall * 2, 13) + F(0.9) * np.maximum(fall - 7, 0), np.maximum(F(45) - edge(x), 8))
        return np.maximum(np.maximum((z - h) / F(1.15), F(0.8) * (edge(x) + back - y)), np.maximum(-rim, y - F(70)))

    def shape(x, y, z):
        depth = y + F(295)
        return -depth * bilinear(cone, (x / depth - F(u0)) / F(step), ((z + F(9)) / depth - F(v0)) / F(step))

    def relief(x, y, z):
        d, tone, hollow = broken(x, y, z, 9.0, 5, 3.0)
        return d * (1 - F(0.6) * smooth(3.0, 0.5, lip(x, y)[0] - z)), tone, hollow

    def place(u, v, behind):
        """World point at a pixel of painting 2, `behind` metres north of the lip."""
        d = 200.0
        for _ in range(12):
            d = 0.5 * d + 0.5 * (float(edge((u - 1153.7) / 1575 * d)) + 295 + behind)
        return (u - 1153.7) / 1575 * d, d - 295, -9 - (v - 1000) / 1575 * d
    rock = Rock(relief, 3.4)
    limit = lambda x, y: lip(x, y)[0] + F(3.0) * smooth(14, 5, lip(x, y)[1])
    for k, (hu, hv, tu, tv, w, behind) in enumerate(FRONT):
        first = hv < 1095
        head, tip = place(hu, hv, 0.75 * w if first else 0.6 * behind), place(tu, tv, behind)
        top = float(lip(*np.array(head[:2], F))[0]) + 1.0 + 4.5 * np.random.default_rng(k).random() if first else head[2]
        rock.wedge(head, (tip[0], tip[1], tip[2] - 1.5), 0.82 * w, top, 140 + k, neck=0.62, tip=0.8, limit=limit, squash=0.85)
    lo, hi = (-215, -150, -190), (215, 90, 6)
    rock.add(core, lo, hi)
    rock.add(shape, lo, hi, "keep")
    p, t, tone, hollow, gap = rock.bake(voxel, 0.26)
    x, y, z = p[t].mean(1).T                             # what hangs behind the first tier lies in its dark, less so low down
    return p, t, tone, hollow, gap + 0.32 * smooth(18, 46, y - edge(x)) * smooth(-160, -90, z) + 0.3 * smooth(0.5, 5, rock.behind(len(rock.shapes) - 2, p, t)) * smooth(3, 9, lip(x, y)[0] - z)


# Painting 3: the lower outline and the buttresses in the same way (pixels of 2688 x 1512; the last two run out of the frame).
CLIFF = np.array([(-400, -900), (-400, 800), (150, 800), (168, 915), (185, 1010), (252, 1110), (312, 1205), (342, 1240), (378, 1205), (395, 1160), (440, 1262), (465, 1290), (490, 1350), (538, 1412), (604, 1458), (672, 1405), (714, 1388), (760, 1460), (830, 1560),
                  (980, 1720), (1340, 1900), (1700, 1690), (1916, 1512), (1955, 1462), (1990, 1430), (2058, 1494), (2168, 1394), (2210, 1294), (2258, 1240), (2293, 1308), (2352, 1245), (2368, 1210), (2412, 1152), (2444, 1160), (2486, 1076), (2520, 958), (2536, 870), (3100, 700), (3100, -900)], float)
EDGE = [(205, 960, 215, 1100, 12, 4), (262, 1000, 265, 1140, 11, 5), (322, 1015, 342, 1228, 13, 7), (440, 1130, 478, 1330, 13, 8), (540, 1130, 575, 1370, 10, 9), (585, 1140, 604, 1452, 13, 10), (645, 1150, 632, 1415, 10, 10),
        (748, 1235, 845, 1590, 13, 12), (900, 1315, 1010, 1640, 13, 12), (1112, 1390, 1180, 1700, 13, 12), (1230, 1470, 1270, 1790, 13, 12), (1343, 1500, 1350, 1840, 14, 14),
        (1460, 1470, 1430, 1790, 13, 12), (1580, 1400, 1530, 1700, 13, 12), (1690, 1340, 1650, 1640, 13, 12), (1790, 1270, 1755, 1560, 12, 12), (1860, 1250, 1845, 1520, 9, 14), (1925, 1235, 1950, 1455, 12, 14), (2010, 1210, 2055, 1488, 14, 12),
        (2110, 1190, 2140, 1420, 12, 12), (2190, 1160, 2196, 1330, 10, 10), (2285, 1110, 2292, 1300, 12, 8), (2365, 1060, 2375, 1215, 10, 8), (2425, 1010, 2436, 1158, 11, 7), (2480, 960, 2482, 1082, 10, 6), (2515, 890, 2512, 1000, 11, 5),
        (250, 700, 270, 830, 13, 5), (262, 790, 290, 905, 11, 5), (330, 640, 340, 760, 13, 6)]
# Lower edge of the core: x, z as painting 2 shows it, brought into the plan of painting 3 by hull().
KEEL = np.array([(-198, -20), (-191, -27), (-149, -60), (-106, -91), (-46, -117), (-12, -150), (2, -165), (16, -152), (50, -116), (107, -94), (150, -66), (190, -21), (198, -14)], float)
RIDGE = 330.0                                            # distance of the mass's lowest line from the eye of painting 2


def tips():
    """Head and point of all buttresses: (x, y), (x, y, z), half width."""
    out = []
    for u, _, tu, tv, w, behind in EDGE:
        a, b = ((q - 1343.8) / 1640 for q in (u, tu))
        ray = np.arange(150.0, 480.0, 0.5)
        first = lambda s, more: ray[np.argmax(inside(s * ray, ray - 295.7, RIM) > more)]
        far, near = first(a, 0.45 * w), first(b, behind)     # both on the ray through their pixel, some way inside the rim
        out.append(((a * far, far - 295.7), (b * near, near - 295.7, 130 - (tv - 166) / 1640 * near), w))
    rng = np.random.default_rng(4)                       # nothing shows the rest: carry the same rhythm round and inwards
    for n, rho, z in ((15, 0.86, -52), (11, 0.62, -84), (6, 0.34, -118), (-9, 0.50, -92), (-5, 0.25, -128), (1, 0.02, -164)):
        for a in (np.arange(abs(n)) + rng.uniform(0.25, 0.75, abs(n))) * math.pi / n:
            way, lim, w = np.array([math.cos(a), math.sin(a)]), reach_to_rim(np.array([a]))[0], rng.uniform(16, 26)
            out.append((AXIS + way * min((rho + 0.12) * lim, lim - 0.55 * w), (*(AXIS + rho * lim * way), z * rng.uniform(0.85, 1.0)), w))
    return out


def reach_to_rim(angle):
    """Distance from AXIS to the rim in a direction."""
    a = np.linspace(-math.pi, math.pi, 721)
    r = np.linspace(20, 460, 441)
    x, y = AXIS[0] + r[None] * np.cos(a)[:, None], AXIS[1] + r[None] * np.sin(a)[:, None]
    q = r[np.argmin(inside(x, y, RIM) > 0, axis=1)]
    q = np.convolve(np.r_[q[-13:-1], q, q[1:13]], np.ones(25) / 25, "valid")
    return np.interp(angle, a, q)


def hull(voxel):
    """The whole island below the garden walls."""
    a = np.linspace(-math.pi, math.pi, 1441)
    table = reach_to_rim(a)
    far = np.interp(np.abs(KEEL[:, 0]), (40, 100), (345, 304))
    ku, kv = KEEL[:, 0] / far, (KEEL[:, 1] + 9) / far     # as slopes seen from the eye

    def body(x, y, z):
        h, rim, tilt = sheet("h", x, y), sheet("rim", x, y), np.sqrt(1 + np.minimum(sheet("slope", x, y), 6) ** 2)
        u = x * np.where(x > 0, F(0.857), F(0.895))
        # Every sight line of painting 2 ends on the painted lower edge: the mass is a cone seen from its own eye point.
        depth = np.minimum(y + F(295), F(RIDGE))
        behind = np.clip((y - F(35)) / F(420), 0, 1)
        keel = np.interp(u / depth, ku, kv).astype(F) * depth * (1 - F(0.95) * (1 - depth / F(RIDGE))) * (1 - F(0.72) * behind ** F(1.5)) - F(9) + F(DROP) * u * u
        keel = keel * blend(0.66, 1.0, smooth(215, 330, depth))                    # single teeth show at the edge
        # The core lies back below the lip, so that the buttresses stand out before it with dark gaps and sky between them.
        under = F(0.35) * np.clip(h - F(5) - z, 0, 28) + F(1.6) * np.maximum(h - F(33) - z, 0)
        loose = smooth(-30, -45, y) * smooth(80, 62, x)
        back = (15 - 7 * loose) * smooth(5 - 5 * loose, 15 - 6 * loose, h - z)
        base = np.maximum(-sheet("built", x, y) - 2.5, F(-34) - z)                   # solid rock under all walls
        return np.maximum(np.maximum((z - h) / tilt, (keel - z) * F(0.72)), np.minimum(under + back - rim, base))

    step = 4.0                                           # pixels a cell
    cone = inside(*np.meshgrid(-200 + step * np.arange(775), 700 + step * np.arange(301)), CLIFF)

    def shape(x, y, z):
        """Nothing hangs below the painted edge as seen from the eye of painting 3."""
        depth = np.maximum(y + F(295.7), 60)
        u, v = F(1343.8) + F(1640) * x / depth, F(166) + F(1640) * (F(130) - z) / depth
        cut = np.minimum(-bilinear(cone, (u + 200) / F(step), (v - 700) / F(step)) * depth / F(1640), F(-20) - z)       # the walls keep their footing
        return np.where(y < 160, cut, F(-60))

    def edge(x, y):
        """Buttresses stop a little outside the traced rim."""
        return sheet("rim", x, y) + 2 + 7 * smooth(-50, -62, y) * smooth(70, 60, x)

    def relief(x, y, z):
        d, tone, hollow = broken(x, y, z, 9.0, 5, 3.0)
        h = sheet("h", x, y)
        soft = 1 - 0.95 * smooth(3.5, 1.0, h - z) * np.clip(sheet("soil", x, y) + sheet("sand", x, y) + (sheet("garden", x, y) > 0), 0, 1)
        soft = soft * smooth(1.0, -0.5, sheet("court", x, y))
        soft = soft * (1 - smooth(1.5, 4.0, sheet("slope", x, y)) * smooth(4.0, 0.5, sheet("htop", x, y) - z))         # no spikes on a sheer edge
        return d * np.minimum(soft, 1 - 0.45 * smooth(2.5, 0.6, h - z)), tone, hollow
    rock = Rock(relief, 3.4)
    for k, (head, foot, w) in enumerate(tips()):
        rho = np.hypot(*(np.array(head) - AXIS)) / np.interp(math.atan2(head[1] - AXIS[1], head[0]), a, table)
        top = float(sheet("h", *head)) + 5.5 * np.random.default_rng(k).random() if rho > 0.75 else -8 - 60 * (1 - rho)
        rock.wedge(head, (foot[0], foot[1], foot[2] - 2), w, top, 100 + k, neck=0.85, tip=0.6, limit=lambda x, y: sheet("crown", x, y), within=edge)
    lo, hi = (-315, -146, -170), (330, 480, 64)
    rock.add(body, lo, hi)
    rock.add(shape, lo, hi, "keep")
    p, t, tone, hollow, gap = rock.bake(voxel, 0.26)
    x, y, z = p[t].mean(1).T
    return p, t, tone, hollow, gap + 0.45 * smooth(0.5, 5, rock.behind(len(rock.shapes) - 2, p, t)) * smooth(3, 9, sheet("h", x, y) - z) * smooth(140, 80, y)


SCULPT = (Rock, chisel, neighbours, voted, without_crumbs, chips, broken, inside, sheet, bilinear, _draw)


def source(*more):
    return [inspect.getsource(f) for f in SCULPT + more] + [str(RIM)]


def rock_object(name, baked, mats, **zones):
    """Object from Rock.bake; zones are further values per point."""
    p, t, *faces = baked
    me = mesh_from(name, p, t, mats, True, attrs=zones)
    me.set_sharp_from_angle(angle=math.radians(24))          # neighbours that lie nearly in one plane read as one facet
    for key, value in zip(("tone", "hollow", "gap"), faces):
        me.attributes.new(key, "FLOAT", "FACE").data.foreach_set("value", value)
    return object_from(me)


# ---- Western garden -----------------------------------------------------------------------------------------------
def garden(voxel):
    """Strata plates, canyon and the level beds of paths and courts inside the retaining walls."""
    def relief(x, y, z):
        d, tone, hollow = broken(x, y, z, 6.5, 40, 1.5)
        wall = smooth(0.5, 1.5, sheet("gslope", x, y)).astype(F)
        d = np.minimum(d, F(0.25)) * smooth(-0.6, 1.8, sheet("gtop", x, y) - z) + np.maximum(d - F(0.25), 0) * smooth(1.0, 3.0, sheet("gtop", x, y) - z)
        return d * (F(0.16) + F(0.84) * wall) * (1 - sheet("calm", x, y)) * smooth(1.5, 4.5, sheet("garden", x, y)), tone, hollow * wall

    def body(x, y, z):
        h = sheet("g", x, y)
        tilt = np.sqrt(1 + np.minimum(sheet("gslope", x, y), 5) ** 2)
        return np.maximum(np.maximum((z - h) / tilt, F(-23) - z), -sheet("garden", x, y))
    rock = Rock(relief, 1.8)
    rock.add(body, (*GARDEN.min(0), -23), (*GARDEN.max(0), 4))
    return rock.bake(voxel, 0.22)


# Tors as painted: centre x, half width of the head, height of its top, half width low down (pixels of painting 3), y of
# the block and the pixel row at which it has that lower width.
WEST = [(900, 40, 82, 72, 338, 300), (812, 27, 162, 40, 330, 330), (1003, 27, 163, 52, 326, 330), (846, 19, 238, 26, 306, 380), (905, 22, 255, 40, 302, 400), (970, 13, 266, 24, 300, 400),
        (768, 20, 272, 34, 318, 400), (938, 24, 130, 50, 342, 330), (660, 36, 256, 58, 312, 400), (618, 16, 292, 30, 304, 400), (585, 15, 372, 27, 290, 470), (727, 24, 330, 40, 306, 430),
        (690, 18, 322, 34, 296, 440), (565, 12, 425, 22, 278, 490), (820, 22, 330, 40, 296, 440), (1035, 18, 262, 40, 322, 370), (640, 14, 350, 28, 288, 460), (870, 16, 345, 34, 288, 440)]
EAST = [(1812, 34, 165, 66, 398, 330), (1768, 32, 122, 60, 392, 330), (1862, 34, 120, 62, 384, 330), (1722, 24, 168, 42, 392, 330), (1682, 18, 184, 30, 394, 280), (1928, 30, 196, 48, 376, 340), (1895, 22, 252, 48, 356, 380),
        (2003, 28, 274, 52, 366, 400), (1660, 24, 262, 42, 398, 350), (1597, 22, 282, 38, 400, 350), (1825, 14, 326, 26, 350, 390), (1850, 26, 215, 40, 364, 340), (1950, 22, 320, 46, 352, 400),
        (1540, 24, 318, 46, 402, 370), (1470, 24, 326, 50, 404, 370), (1822, 10, 196, 24, 366, 300), (1700, 22, 285, 46, 392, 380), (1640, 26, 296, 46, 394, 385), (1585, 24, 304, 44, 394, 390), (1530, 24, 312, 44, 394, 390), (1610, 18, 340, 36, 378, 405), (1555, 18, 348, 36, 380, 405),
        (1492, 18, 342, 34, 384, 400), (1450, 16, 336, 30, 398, 385), (1790, 14, 376, 28, 344, 410), (1840, 18, 385, 34, 338, 425), (1895, 18, 392, 36, 334, 430), (1950, 16, 398, 32, 332, 435), (1712, 20, 300, 36, 396, 350), (1812, 18, 352, 30, 350, 392)]
SOUTH = [(2168, 36, 303, 68, 236, 520), (2108, 26, 345, 42, 228, 480), (2226, 26, 395, 40, 232, 560), (2195, 28, 380, 52, 222, 540), (2062, 16, 440, 36, 222, 520), (2325, 32, 521, 56, 152, 720), (2272, 20, 552, 36, 150, 680),
         (2295, 24, 590, 46, 140, 720), (2360, 14, 610, 24, 148, 740)]
TAN = [(2150, 12, 512, 40, 212, 580), (2122, 14, 545, 34, 206, 585), (2085, 10, 562, 26, 206, 585), (2182, 10, 540, 34, 210, 585)]
CRAGS = [(452, 9, 470, 38, 208, 600), (508, 9, 446, 38, 216, 560), (430, 8, 512, 30, 200, 610), (468, 8, 555, 32, 196, 620), (410, 8, 562, 30, 190, 640), (490, 8, 560, 36, 194, 620),
         (534, 8, 495, 34, 214, 570), (548, 8, 530, 36, 206, 580), (380, 8, 605, 30, 180, 650), (425, 8, 610, 28, 176, 655), (478, 8, 605, 30, 182, 650), (348, 6, 615, 26, 180, 645), (505, 7, 590, 34, 192, 630),
         (851, 8, 540, 34, 214, 600), (832, 8, 572, 30, 204, 610), (868, 7, 555, 30, 212, 595), (895, 8, 566, 34, 210, 600), (815, 6, 592, 25, 200, 618)]
LOW = [(745, 4, 893, 48, -21, 948), (828, 6, 880, 51, -18, 948), (770, 4, 915, 36, -24, 950), (735, 3, 848, 33, 14, 870), (785, 4, 846, 39, 15, 872), (845, 4, 844, 36, 15, 872), (885, 3, 846, 27, 14, 868), (700, 3, 856, 30, 14, 872),
       (762, 4, 1010, 45, -46, 1070), (800, 3, 1020, 30, -50, 1070), (352, 5, 770, 44, 40, 850)]


DOMES = [(905, 24, 430, 42, 281, 490), (1008, 22, 428, 38, 283, 490), (960, 16, 452, 30, 279, 495), (865, 12, 470, 22, 277, 500), (1065, 18, 420, 34, 300, 480)]     # mossy heads in the wood


def cluster(tors, k, seed, tall=3.2, dome=1.25, bold=1.0):
    """Tors from the lists above, joined and broken; bold scales the depth of the fractures."""
    def relief(x, y, z):
        d, tone, hollow = broken(x, y, z, k, seed, tall)
        return d * F(bold), tone, hollow
    rock = Rock(relief, 0.36 * k * bold)
    for i, (u, r, v, base, y, low) in enumerate(tors):
        m = (y + 295.7) / 1640                          # metres a pixel at that distance
        x, top, z = (u - 1343.8) * m, 130 - (v - 166) * m, 130 - (low - 166) * m
        foot = min(z, float(ground(x, y))) - 0.8 * k
        rock.tor((x, y), r * m, top, foot, (r + (base - r) * (top - foot) / (top - z)) * m, seed + i, dome=dome)
    return rock


def rocks(voxel, name, tors, k, seed, **more):
    keep = more.pop("keep", 0.16)
    return cached(f"land_{name}", lambda: cluster(tors, k, seed, **more).bake(voxel, keep), voxel, tors, k, seed, more, keep,
                  *map(inspect.getsource, (Rock, chisel, neighbours, voted, chips, broken, cluster)))


# ---- Masonry ------------------------------------------------------------------------------------------------------
def mitred(line, closed=False):
    """Points and the sideways vector at each, long enough that both neighbouring runs keep their width."""
    p = np.asarray(line, float)
    e = np.roll(p, -1, 0) - p
    e /= np.linalg.norm(e, axis=1, keepdims=True)
    a, b = np.roll(e, 1, 0), e
    if not closed:
        a[0], b[-1] = b[0], a[-1]
    t = a + b
    t /= np.linalg.norm(t, axis=1, keepdims=True)
    n = np.c_[t[:, 1], -t[:, 0]]
    return p, n / np.maximum((n * np.c_[b[:, 1], -b[:, 0]]).sum(1), 0.35)[:, None]


def rampart(g, line, top, foot, closed=False, width=2.0):
    """Rendered retaining wall with a pale coping that stands a hand proud of it on both sides."""
    p, n = mitred(line, closed)
    m, w, c = len(p), width / 2 - 0.16, width / 2
    runs = [((-w, foot), (-w, top - 0.55)), ((w, top - 0.55), (w, foot))]
    cope = [(-w, top - 0.55), (-c, top - 0.55), (-c, top - 0.09), (-c + 0.09, top), (c - 0.09, top), (c, top - 0.09), (c, top - 0.55), (w, top - 0.55)]
    at = lambda i, q: (*(p[i % m] + n[i % m] * q[0]), q[1])
    spans = range(m if closed else m - 1)
    for i in spans:
        for a, b in runs:
            g.add([at(i, a), at(i + 1, a), at(i + 1, b), at(i, b)], [(3, 2, 1, 0)], "land.render", below=[top - q[1] for q in (a, a, b, b)])
        for a, b in zip(cope, cope[1:]):
            g.add([at(i, a), at(i + 1, a), at(i + 1, b), at(i, b)], [(3, 2, 1, 0)], "coping")
    if not closed:
        for i, turn in ((0, 1), (m - 1, -1)):
            g.add([at(i, q) for q in [(-w, foot)] + cope + [(w, foot)]], [tuple(range(10))[::turn]], "land.render", below=[top - foot] + [0.3] * 8 + [top - foot])


def halves(poly, at, normal):
    """Both parts of a convex outline cut by a line."""
    d = (poly - at) @ normal
    parts = [], []
    for a, b, p, q in zip(poly, np.roll(poly, -1, 0), d, np.roll(d, -1)):
        parts[int(p < 0)].append(a)
        if p * q < 0:
            cut = a + (b - a) * p / (p - q)
            parts[0].append(cut)
            parts[1].append(cut)
    return [np.array(q) for q in parts]


def area(p):
    return 0.5 * abs(np.sum(p[:, 0] * np.roll(p[:, 1], -1) - np.roll(p[:, 0], -1) * p[:, 1]))


def flags(g, outline, height, rng, size=(8, 22), way=None, gap=0.045):
    """Crazy paving: the outline is split again and again, along or across the way it runs, never quite true; every piece
    is one bevelled stone."""
    todo = [np.asarray(outline, float)]
    way = todo[0][1] - todo[0][0] if way is None else np.asarray(way, float)
    way = way / np.hypot(*way)
    while todo:
        p = todo.pop()
        if area(p) > rng.uniform(*size):
            spans = [np.ptp(p @ d) for d in (way, (-way[1], way[0]))]
            t = rng.normal(0, 0.07) + (0 if spans[0] > 1.15 * spans[1] else math.pi / 2)
            n = np.array([way[0] * math.cos(t) - way[1] * math.sin(t), way[0] * math.sin(t) + way[1] * math.cos(t)])
            todo += [q for q in halves(p, p.mean(0) + n * rng.uniform(-0.17, 0.17) * max(spans), n) if len(q) > 2]
            continue
        e = np.roll(p, -1, 0) - p
        p = p[np.hypot(*e.T) > 0.15]
        if len(p) < 3 or area(p) < 0.4:
            continue
        p = p if np.sum(p[:, 0] * np.roll(p[:, 1], -1) - np.roll(p[:, 0], -1) * p[:, 1]) > 0 else p[::-1]
        rows = [offset_poly(p, gap), offset_poly(p, gap), offset_poly(p, gap + 0.05)]
        up, k = rng.uniform(-0.025, 0.03), len(p)
        v = np.concatenate([np.c_[q, height(q[:, 0], q[:, 1]) + up + dz] for q, dz in zip(rows, (-0.6, -0.05, 0.0))])
        f = [(r * k + i, r * k + (i + 1) % k, (r + 1) * k + (i + 1) % k, (r + 1) * k + i) for r in range(2) for i in range(k)]
        g.add(v, f + [tuple(range(2 * k, 3 * k))], "land.flag", below=rng.random())


LEFT, RIGHT = L["path_left_edge"], L["path_right_edge"]


def paving(g):
    rng = np.random.default_rng(6)
    on_path = lambda x, y: path_z(y)
    for q in ([LEFT[0], LEFT[1], RIGHT[1], RIGHT[0]], [LEFT[1], LEFT[2], RIGHT[2], RIGHT[1]], [LEFT[2], LEFT[3], RIGHT[3], RIGHT[2]],
              [LEFT[3], (-62, -11.6), (-62, 4.9), RIGHT[3]], [(-197.8, 147.4), (-185.4, 139.0), (-184.4, 151), (-192.5, 155.0)]):
        flags(g, q, on_path, rng)
    flags(g, [(-133, 124.5), (-111, 124.5), (-110, 150), (-135, 150)], lambda x, y: 0 * x + 0.04, rng)
    ring = lambda c, r, n=40: np.c_[c[0] + r * np.cos(np.arange(n) * 2 * math.pi / n), c[1] + r * np.sin(np.arange(n) * 2 * math.pi / n)]
    flags(g, ring(TIGER, 14.0), lambda x, y: 0 * x + PLACE[0], rng, (5, 14), (1, 0.4))
    flags(g, ring(TORTOISE, 12.5), lambda x, y: 0 * x + PLACE[1], rng, (5, 14), (1, 0.4))


def masonry(g):
    """Retaining walls W1 to W8 of the specification, the bastion and its stair."""
    west2 = np.concatenate([L["W2_outer_mid"], [(-192.6, 5.6)]])
    rampart(g, L["W1_outer"], 1.0, -19, width=2.4)
    rampart(g, west2, 1.0, -19, width=2.4)
    rampart(g, L["W3_outer_north"][:4], 1.0, -19, width=2.4)
    up = BASTION_Z + 1
    rampart(g, BASTION[[6, 7, 0, 1, 2]], up, -18, width=2.4)
    rampart(g, BASTION[[3, 4]], up, -8, width=2.4)
    rampart(g, L["W5_small"], 1.0, -9)
    rampart(g, L["W6_long"], 1.0, -12)
    rampart(g, L["W7_pit"][:4], 1.0, -7, True)
    rampart(g, L["W8_lower"], 1.0, -12)
    head, foot = STAIR
    d = (foot - head) / np.hypot(*(foot - head))
    yaw = math.atan2(d[1], d[0])
    frame = Matrix.Translation((*head, 0)) @ Matrix.Rotation(yaw, 4, "Z")
    run, n, low = float(np.hypot(*(foot - head))), 14, -2.0
    for i in range(n):
        z = BASTION_Z - (BASTION_Z - low) * (i + 1) / n
        g.box((run * i / n - 0.05, -3.5, z - 1.6), (run * (i + 1) / n, 3.5, z), "coping", frame)
    for s in (-1, 1):                                    # a square pier on both sides of the head, a sloping cheek below it
        top = BASTION_Z + 2.0
        g.box((-3.6, s * 5.5 - 2.0, -6), (0.8, s * 5.5 + 2.0, top - 0.6), "land.render", frame, 0.10)
        g.box((-3.85, s * 5.5 - 2.25, top - 0.6), (1.05, s * 5.5 + 2.25, top), "coping", frame, 0.08)
        side = [(-0.5, -5.5), (-0.5, BASTION_Z + 0.8), (run + 0.4, low + 0.7), (run + 0.4, -5.5)]
        g.add([(x, s * 4.0 + t, z) for t in (-0.5, 0.5) for x, z in side], [(0, 1, 2, 3), (7, 6, 5, 4), (4, 5, 1, 0), (5, 6, 2, 1), (6, 7, 3, 2)], "coping", xf=frame)


# ---- Water --------------------------------------------------------------------------------------------------------
def lattice(x, y, keep):
    """Points and quads of a grid, only the cells of which `keep` holds at every corner."""
    n, m = x.shape
    i = np.arange(n * m).reshape(n, m)
    q = np.stack([i[:-1, :-1], i[:-1, 1:], i[1:, 1:], i[1:, :-1]], -1).reshape(-1, 4)
    q = q[keep.ravel()[q].all(1)]
    used, inv = np.unique(q, return_inverse=True)
    return used, inv.reshape(-1, 4)


def lake():
    x, y = np.meshgrid(np.arange(56, 214, 0.8), np.arange(-104, 82, 0.8))
    depth, shore = WATER - sheet("h", x, y), inside(x, y, LAKE)
    out = np.maximum(inside(x, y, COURT), inside(x, y, TERRACE))
    keep = (depth > -1.6) & (out < 1) & (sheet("rim", x, y) > 7) & ((shore > -7) | (sheet("marsh", x, y) > 0.02))
    used, q = lattice(x, y, keep)
    pick = lambda a: np.asarray(a, float).ravel()[used]
    churn = np.exp(-(((x - 143) / 17) ** 2 + ((y - 58) / 12) ** 2))
    object_from(mesh_from("land.lake", np.c_[pick(x), pick(y), np.full(len(used), WATER)], q, "land.lake",
                          attrs=dict(depth=pick(depth), shore=pick(shore), east=pick(smooth(-1, 9, inside(x, y, BEACH) + 14)), churn=pick(churn))))


def stream():
    """The river's surface, `run` metres downstream and `side` -1..1 across, for the flow lines."""
    line = RIVER[::2, :3]
    x, y = np.meshgrid(np.arange(100, 244, 0.7), np.arange(58, 384, 0.7))
    keep = sheet("river", x, y) < 1.2
    used, q = lattice(x, y, keep)
    x, y = x.ravel()[used].astype(F), y.ravel()[used].astype(F)
    d, z, w = reach(x, y)
    z = np.minimum(z, blend(WATER + 0.06, 60, smooth(97, 175, y)))
    e = np.diff(line, axis=0)
    long = np.hypot(e[:, 0], e[:, 1])
    down = np.concatenate([[0], np.cumsum(np.linalg.norm(e, axis=1))])
    best, run, side = np.full(len(x), 1e9), np.zeros(len(x)), np.zeros(len(x))
    for a, b, m, s0, s1 in zip(line, e, long, down, down[1:]):
        t = np.clip(((x - a[0]) * b[0] + (y - a[1]) * b[1]) / m ** 2, 0, 1)
        r = np.hypot(x - a[0] - t * b[0], y - a[1] - t * b[1])
        near = r < best
        best = np.where(near, r, best)
        run, side = np.where(near, s0 + t * (s1 - s0), run), np.where(near, np.sign((x - a[0]) * b[1] - (y - a[1]) * b[0]) * r, side)
    object_from(mesh_from("land.river", np.c_[x, y, z], q, "land.river", attrs=dict(run=run, side=side / (w / 2 + 1.8))))


FALL = [(190, 357, 114.6), (183, 351.5, 114.8), (176, 348, 113.2), (171, 346, 107), (168, 344.6, 94), (165, 343.4, 73), (162.5, 342.2, 46)]


def fall():
    """Three curtains, one before the other, torn into strands by the shader."""
    path = bezier(FALL, 16)
    down = np.concatenate([[0], np.cumsum(np.linalg.norm(np.diff(path, axis=0), axis=1))])
    c = np.linspace(-1, 1, 33)
    for k in range(3):
        wide = np.interp(down, (0, 25, down[-1]), (3.0, 4.0, 6.4)) * (1 + 0.16 * k)
        across = np.array([0.35, 1.0]) / 1.06
        fold = 0.55 * np.sin(c[None] * (5 + 2 * k) + 0.03 * down[:, None] + k) * np.minimum(down[:, None] / 30, 1)
        p = np.empty((len(path), 33, 3))
        turn = smooth(0, 26, down)[:, None]             # the sheet lies across the stream above and faces the painter below
        ax, ay = blend(across[0], 1.0, turn), blend(-across[1], 0.12, turn)
        p[..., 0] = path[:, None, 0] + ax * c[None] * wide[:, None]
        p[..., 1] = path[:, None, 1] + ay * c[None] * wide[:, None] - fold - 0.8 * k * np.minimum(down[:, None] / 40, 1)
        p[..., 2] = path[:, None, 2] + 0.12 * k
        i = np.arange(len(path) * 33).reshape(-1, 33)
        q = np.stack([i[:-1, :-1], i[:-1, 1:], i[1:, 1:], i[1:, :-1]], -1).reshape(-1, 4)
        object_from(mesh_from(f"land.fall.{k}", p.reshape(-1, 3), q, "land.fall",
                              attrs=dict(run=np.repeat(down, 33), side=np.tile(c, len(path)), layer=np.full(p.size // 3, k))))
        bpy.data.objects[f"land.fall.{k}"].visible_glossy = False                # painted lakes do not mirror it
    rng = np.random.default_rng(3)
    g = Geo()
    ball = [(math.sqrt(max(1 - q * q, 0)), q) for q in np.linspace(-1, 1, 17)]
    for _ in range(34):
        r = rng.uniform(5, 13)
        at = np.array([161, 338, 45]) + rng.normal(0, 1, 3) * (6.0, 2.5, 0) + (0, 0, min(abs(rng.normal(0, 7)), 16))
        g.lathe(ball, "land.spray", 24, Matrix.Translation(at) @ Matrix.Diagonal((r, r * 0.8, r * 0.75, 1)))
    o = put(g, "land.spray")
    o.visible_shadow = o.visible_glossy = False


def stones(name, points, sizes, seed, mat):
    """Lay angular blocks: points (n, 3), sizes = half widths in metres. Six kinds, sunk a little."""
    def kind(k):
        rock = Rock(lambda x, y, z: broken(x, y, z, 1.1, 50 + k, 1.2), 0.3)
        rock.tor((0, 0), 0.62, 0.85, -0.5, 0.95, 60 + k, 7, 0.7, 0.8)
        return rock.bake(0.05, 0.10)
    kinds = [rock_object(f"{name}.{k}", cached(f"land_stone{k}", lambda: kind(k), k, *map(inspect.getsource, (stones, Rock, chisel, neighbours, voted, chips, broken))), mat) for k in range(6)]
    meshes = [o.data for o in kinds]
    for o in kinds:
        bpy.data.objects.remove(o)
    rng, p = np.random.default_rng(seed), np.asarray(points, float)
    n = len(p)
    scatter(name, meshes, p, rng.uniform(0, 6.28, n), np.asarray(sizes, float)[:, None] * rng.uniform(0.75, 1.3, (n, 3)), rng.integers(0, 6, n), rng.normal(0, 0.18, n), rng.normal(0, 0.18, n), COLL)


def glade(x, y):
    """0 in the clearings between the eyes that stand on the ground and the statue they look at, 1 elsewhere."""
    free = 1.0
    for view, beast in (("black_tortoise", "tortoise"), ("azure_dragon", "dragon")):
        a, b = (np.array(q[:2]) for q in (plan.VIEWS[view]["eye"], plan.BEASTS[beast]["at"]))
        e = b - a
        t = np.clip(((x - a[0]) * e[0] + (y - a[1]) * e[1]) / (e @ e), -0.3, 1)
        off = np.hypot(x - a[0] - t * e[0], y - a[1] - t * e[1])
        free = free * smooth(11, 16, off + 2.0 * noise(x / 6, y / 6, 91)) * smooth(9, 16, np.hypot(x - a[0], y - a[1]))
    return free


def banks():
    """Rubble in a low band along both sides of the river, blocks at its mouth and in the forest."""
    rng = np.random.default_rng(12)
    x, y = rng.uniform(100, 244, 60000), rng.uniform(62, 384, 60000)
    off = sheet("river", x, y)
    ok = (off > 0.6) & (off < 5.5) & (rng.random(len(x)) < 0.42 * np.exp(-np.maximum(off - 1.5, 0) / 1.6))
    x, y = x[ok], y[ok]
    size = rng.choice([0.5, 0.8, 1.2, 1.9], len(x), p=[0.40, 0.36, 0.19, 0.05])
    stones("land.banks", np.c_[x, y, ground(x, y) + 0.1 * size], size, 4, "land.pebble")
    mouth = np.array([(167, 72, 2.6), (171, 76, 2.0), (174, 70, 2.4), (165, 66, 1.8), (178, 73, 1.7), (161, 73, 1.5), (170, 65, 1.6), (118, 58, 2.6), (123, 62, 2.0), (113, 50, 3.0), (109, 44, 2.8), (106, 47, 2.4), (112, 55, 2.4),
                      (116, 64, 2.1), (128, 65, 1.7), (110, 60, 2.6)])
    n = 190                                              # single violet blocks lying in the forest
    x, y = rng.uniform(-200, 230, n), 252 + 150 * rng.random(n) ** 0.7
    ok = (sheet("rim", x, y) > 12) & (sheet("river", x, y) > 5) & (np.hypot(x - TORTOISE[0], y - TORTOISE[1]) > 17) & (glade(x, y) > 0.95)
    x, y = x[ok], y[ok]
    stones("land.blocks", np.r_[np.c_[mouth[:, :2], np.full(len(mouth), -0.8)], np.c_[x, y, ground(x, y)]], np.r_[mouth[:, 2], rng.choice([1.5, 2.5, 4.0, 6.5], len(x), p=[0.35, 0.3, 0.2, 0.15])], 6, "land.violet")


# ---- Great wall ---------------------------------------------------------------------------------------------------
def great_wall():
    g = Geo()
    y0, foot, top = 419.0, 48.0, 109.6
    x0, x1 = -150.0, 176.0
    # Lower face in slightly shifted panels, a projecting band with loops, rounded merlons.
    g.box((x0, y0, foot), (x1, y0 + 16, 98.6), "land.rampart")
    g.box((x0, y0 - 1.6, 97.4), (x1, y0 + 17.6, 98.6), "land.rampart")
    g.box((x0, y0 - 1.1, 98.6), (x1, y0 + 17, 107.2), "land.rampart")
    g.box((x0, y0 - 1.7, 107.2), (x1, y0 + 17.6, 108.0), "land.rampart")
    for i, x in enumerate(np.arange(x0 + 2, x1, 5.0)):
        g.box((x - 0.75, y0 - 1.16, 102.4), (x + 0.75, y0 - 0.9, 104.6), "void")
    round_top = [(-1.15, 0), (1.15, 0), (1.15, 1.2), (0.8, 1.9), (0, 2.25), (-0.8, 1.9), (-1.15, 1.2)]
    for x in np.arange(x0 + 1, x1, 4.6):
        extrude(g, round_top, 1.5, "land.rampart", Matrix.Translation((x, y0 - 0.7, 107.9)))
    for x in (-57.0, 53.0):
        tower(g, x, y0 + 8)
    o = put(g, "land.great_wall")
    o.modifiers.new("bevel", "BEVEL").width = 0.18


def tower(g, x, y):
    """Battered gate tower: three square windows, a gallery slab and a hipped roof with two end horns."""
    at = Matrix.Translation((x, y, 0))
    g.add([(-24, -21, 48), (24, -21, 48), (24, 21, 48), (-24, 21, 48), (-12.5, -12, 111.5), (12.5, -12, 111.5), (12.5, 12, 111.5), (-12.5, 12, 111.5)],
          [(4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)], "land.rampart", xf=at)
    for q in (-6, 0, 6):
        g.box((q - 1.1, -13.4, 102.4), (q + 1.1, -12.5, 105.0), "void", at)
    g.box((-14.2, -13.7, 111.0), (14.2, 13.7, 112.4), "land.rampart", at)
    g.box((-11.5, -11, 112.4), (11.5, 11, 116), "land.rampart", at)
    # Roof: concave from eave to ridge, corners lifted.
    k, rows = 40, 9
    pts = np.empty((rows, 4 * k, 3))
    u = np.linspace(-1, 1, k, endpoint=False)
    ring = np.concatenate([np.c_[u, -np.ones(k)], np.c_[np.ones(k), u], np.c_[-u, np.ones(k)], np.c_[-np.ones(k), -u]])
    for j, t in enumerate(np.linspace(0, 1, rows)):
        sag = 1 - (1 - t) ** 1.7
        hx, hy = blend(17.5, 9.0, t), blend(16.0, 0.4, t)
        lift = 2.0 * (np.abs(ring).min(1) ** 6) * (1 - t) ** 2
        pts[j] = np.c_[ring[:, 0] * hx, ring[:, 1] * hy, 115.2 + 9.6 * (0.35 * t + 0.65 * (1 - (1 - t ** 1.5) * 1.0)) + lift]
    f = [(j * 4 * k + i, j * 4 * k + (i + 1) % (4 * k), (j + 1) * 4 * k + (i + 1) % (4 * k), (j + 1) * 4 * k + i) for j in range(rows - 1) for i in range(4 * k)]
    g.add(pts.reshape(-1, 3), f, "tile_dark", True, xf=at)
    g.add(np.c_[pts[0][:, :2] * 0.985, pts[0][:, 2] - 0.7], [tuple(range(4 * k))[::-1]], "tile_dark", xf=at)
    g.box((-9.6, -0.8, 124.2), (9.6, 0.8, 126.0), "tile_dark", at)
    for s in (-1, 1):
        g.tube([(x + s * 9, y, 125.4), (x + s * 10.6, y, 126.6), (x + s * 11.2, y, 129.0)], [0.8, 0.6, 0.1], "tile_dark", 8)


# ---- Plants -------------------------------------------------------------------------------------------------------
def dark_tree(name, tint, slim=1.0):
    """A grown tree with its colours pulled down to the painting's night greens, optionally drawn in to a spire."""
    import trees
    key = f"land.{name}.{slim}"
    if key in bpy.data.meshes:
        return bpy.data.meshes[key]
    me = trees.tree(name).copy()
    me.name = key
    if slim != 1.0:
        me.transform(Matrix.Diagonal((slim, slim, 1, 1)))
    for i, old in enumerate(me.materials):
        title = f"land.{old.name}.{tint}"
        mat = bpy.data.materials.get(title)
        if not mat:
            mat = old.copy()
            mat.name = title
            t = mat.node_tree
            for link in [q for q in t.links if q.to_socket.name in ("Base Color", "Color") and q.to_node.type in ("BSDF_PRINCIPLED", "BSDF_TRANSLUCENT")]:
                m = t.nodes.new("ShaderNodeMix")
                m.data_type, m.blend_type = "RGBA", "MULTIPLY"
                m.inputs["Factor"].default_value = 1.0
                m.inputs[7].default_value = (*tint, 1)
                src, dst = link.from_socket, link.to_socket
                t.links.new(src, m.inputs[6])
                t.links.new(m.outputs[2], dst)
            for q in t.nodes:
                if q.type == "BSDF_PRINCIPLED":
                    q.inputs["Specular IOR Level"].default_value = 0.08
        me.materials[i] = mat
    return me


SPIRE, LEAF, SHRUB = (0.30, 0.55, 1.05), (0.36, 0.78, 2.9), (0.52, 1.05, 3.6)


def grass(x, y):
    """1 on the strips of dry grass that lie along the river and in clearings north of the lake."""
    along_river = smooth(20, 12, sheet("river", x, y) + 7 * noise(x / 11, y / 11, 78)) * (sheet("river", x, y) > 0.5)
    return np.maximum(along_river, smooth(0.13, 0.20, fbm(x / 22, y / 22, 3, 77))) * smooth(66, 78, y) * smooth(-40, 60, x)


def spread(rng, n, box, gap, allow):
    """Up to n points in box = (x0, y0, x1, y1), at least gap(x, y) apart, where allow(x, y) >= a random number."""
    x, y = rng.uniform(box[0], box[2], n), rng.uniform(box[1], box[3], n)
    ok = allow(x, y) >= rng.random(n)
    x, y = x[ok], y[ok]
    g = np.broadcast_to(gap(x, y), x.shape)
    cell, taken, out = float(np.max(g)) if len(x) else 1.0, {}, []
    for k, (a, b) in enumerate(zip(x, y)):
        i, j = int(a // cell), int(b // cell)
        if all((a - x[q]) ** 2 + (b - y[q]) ** 2 > (0.5 * (g[k] + g[q])) ** 2 for u in (i - 1, i, i + 1) for v in (j - 1, j, j + 1) for q in taken.get((u, v), ())):
            taken.setdefault((i, j), []).append(k)
            out.append(k)
    return x[out], y[out]


def forest(draft):
    rng = np.random.default_rng(21)
    away = lambda x, y, r=15: smooth(r, r + 4, np.hypot(x - TORTOISE[0], y - TORTOISE[1]))
    wet = lambda x, y, d=4: (sheet("river", x, y) > d) & (sheet("rim", x, y) > 4)
    out = lambda x, y: np.maximum(inside(x, y, COURT), y < 253) < 0.5

    def wood(x, y):
        """In groups with mountain and undergrowth between them; thick at the wall's foot, thin by the river."""
        d = np.maximum(smooth(-0.10, 0.10, fbm(x / 17, y / 17, 3, 61)), smooth(368, 392, y))
        return d * (y > 255) * (y < 414) * away(x, y) * wet(x, y, 6) * glade(x, y) * smooth(0, -24, x - blend(104, 60, smooth(330, 370, y)))
    spires = [dark_tree("cedar_a", SPIRE, 0.42), dark_tree("cedar_b", SPIRE, 0.50), dark_tree("hinoki_a", SPIRE, 0.52)]
    tall = np.array([28.3, 21.1, 18.8])
    x, y = spread(rng, 9000, (-275, 255, 170, 414), lambda x, y: 6.0 + 0 * x, wood)
    extra = np.array([(150, 268), (156, 272), (161, 270), (118, 285), (124, 290), (131, 288), (170, 262), (-232, 262), (-226, 266), (-240, 268), (-205, 262)])
    x, y = np.r_[x, extra[:, 0]], np.r_[y, extra[:, 1]]
    n = len(x)
    pick = rng.integers(0, 3, n)
    front_row = smooth(330, 285, y) * smooth(-60, -110, x)                       # painted twice as tall before the western mountains
    size = rng.uniform(11, 25, n) * (1 + 0.55 * front_row) / tall[pick]
    scatter("land.spires", spires, np.c_[x, y, ground(x, y) - 0.6], rng.uniform(0, 6.28, n), np.c_[size * rng.uniform(0.85, 1.2, n), size * rng.uniform(0.85, 1.2, n), size], pick, rng.normal(0, 0.02, n), rng.normal(0, 0.02, n), COLL)
    # Round canopies and undergrowth.
    crowns = [dark_tree("evoak_c", LEAF), dark_tree("blueoak_b", LEAF), dark_tree("evoak_b", LEAF), dark_tree("blackpine_a", LEAF), dark_tree("blackpine_b", LEAF)]

    def under(x, y):
        """Round clumps with lawns and open ground between them."""
        east = smooth(62, 70, x) * out(x, y)
        bank = smooth(110, 104, y) * smooth(95, 90, x)   # the strip behind the north pavilion's bridge stays low
        group = smooth(-0.12, 0.06, fbm(x / 15, y / 15, 3, 63) + 0.25 * smooth(20, 8, sheet("rim", x, y)))
        d = np.where(y > 255, 0.62, east * group * smooth(1.2, 0.2, sheet("sand", x, y) * 4) * (1 - sheet("marsh", x, y)))
        return d * wet(x, y, 5) * away(x, y) * (1 - 0.8 * (x > 90) * smooth(30, 18, sheet("river", x, y)) * smooth(262, 275, y)) * glade(x, y) * (1 - 0.95 * grass(x, y)) * (1 - bank) * (inside(x, y, LAKE) < -3) * (sheet("sand", x, y) < 0.05)
    x, y = spread(rng, 14000, (-275, -110, 300, 414), lambda x, y: np.where(y > 255, 6.5, 6.0), under)
    n = len(x)
    rim = sheet("rim", x, y)
    pine = rng.random(n) < np.where((x > 60) & (y < 250) & (y > 70), 0.30, 0.06)
    pick = np.where(pine, rng.integers(3, 5, n), rng.integers(0, 3, n))
    size = rng.uniform(0.35, 0.62, n) * np.where(pine, 1.35, 1.0) * np.where(y < 255, 1.6, 1.0)
    scatter("land.crowns", crowns, np.c_[x, y, ground(x, y) - np.where(pine, 0.3, 1.6)], rng.uniform(0, 6.28, n), np.c_[size * 1.08, size * 1.08, size], pick, rng.normal(0, 0.05, n), rng.normal(0, 0.05, n), COLL)
    # Low bushes: everywhere on soil, thick along the eastern rim, over which they hang.
    bushes = [dark_tree("blackpine_c", SHRUB), dark_tree("evoak_b", SHRUB), dark_tree("evoak_c", SHRUB)]

    def low(x, y):
        edge = smooth(9, 4, sheet("rim", x, y)) * (x > 58)
        d = 0.55 - 0.5 * grass(x, y) + edge
        return d * (1 - 0.96 * sheet("marsh", x, y) * (1 - edge)) * smooth(0.4, 0.8, sheet("soil", x, y)) * (sheet("river", x, y) > 2.5) * (sheet("sand", x, y) < 0.05) * away(x, y, 13) * glade(x, y) * (inside(x, y, LAKE) < -1) * ((ground(x, y) > WATER - 0.1) | (sheet("rim", x, y) < 9)) * (sheet("rim", x, y) > 0.8)
    x, y = spread(rng, 12000, (-275, 252, 300, 380), lambda x, y: 3.0 + 0 * x, low)
    q = spread(rng, 30000 if not draft else 9000, (58, -112, 300, 252), lambda x, y: 2.5 + 0 * x, low)
    x, y = np.r_[x, q[0]], np.r_[y, q[1]]
    n = len(x)
    pick = rng.integers(0, 3, n)
    size = rng.uniform(2.6, 6.0, n) * (1 + 0.35 * smooth(16, 6, sheet("rim", x, y))) / np.array([5.8, 11.9, 14.0])[pick]
    scatter("land.bushes", bushes, np.c_[x, y, ground(x, y) - 0.3], rng.uniform(0, 6.28, n), np.c_[size * np.where(pick > 0, 1.45, 1.2), size * np.where(pick > 0, 1.45, 1.2), size], pick, 0, 0, COLL)
    reeds(rng)


def clump(seed, blades=46, heads=2):
    """Reeds: arching blades in a fan and a few ochre seed heads, about 7 m tall as painted."""
    rng, g = np.random.default_rng(seed), Geo()
    for i in range(blades + heads):
        a, r = rng.uniform(0, 6.28), abs(rng.normal(0, 0.7))
        head = i >= blades
        lean = rng.uniform(0.05, 0.22) if head else rng.uniform(0.12, 0.75)
        tall = rng.uniform(6.2, 8.2) if head else rng.uniform(3.6, 6.8)
        t = np.linspace(0, 1, 7)[:, None]
        d = np.array([math.cos(a), math.sin(a), 0])
        path = d * r + d * lean * tall * t ** 2 * 0.9 + np.array([0, 0, 1]) * tall * (t - 0.42 * lean * t ** 3)
        side = np.array([-d[1], d[0], 0])
        w = 0.05 if head else 0.17 * (1 - t ** 2.5) + 0.006
        v = np.concatenate([path - side * w, path + side * w + d * 0.01])
        g.add(v, [(j, 7 + j, 8 + j, j + 1) for j in range(6)], "land.reed", True)
        if head:
            g.tube(path[-3:] + [[0, 0, 0.5]], [0.05, 0.13, 0.04], "land.seed", 5)
    return g.mesh(f"land.reed.{seed}")


def reeds(rng):
    kinds = [clump(s) for s in (1, 2, 3)]

    def wet(x, y):
        m = sheet("marsh", x, y) * (sheet("rim", x, y) > 5) * (inside(x, y, LAKE) < 4)
        edge = smooth(5, 1, np.abs(sheet("river", x, y) - 1.5)) * 0.04 + 0.22 * smooth(3, 0, np.abs(inside(x, y, BEACH) + 1.5)) * (inside(x, y, LAKE) < -3)
        return np.clip(0.9 * m * smooth(0.02, 0.12, fbm(x / 10, y / 10, 3, 55)) + edge, 0, 1) * glade(x, y)
    x, y = spread(rng, 9000, (58, -112, 215, 130), lambda x, y: 3.6 + 0 * x, wet)
    n = len(x)
    scatter("land.reeds", kinds, np.c_[x, y, np.maximum(ground(x, y), WATER - 0.5) - 0.1], rng.uniform(0, 6.28, n), rng.uniform(0.7, 1.45, n), rng.integers(0, 3, n), 0, 0, COLL)


def before(name, view, scene):
    """The great wall keeps the moon off the tortoise, which stands at its foot; for that one frame its shadow is lifted.
    By day the eastern cliffs, which the sun does not reach, answer the bright sky as painted."""
    rock = bpy.data.materials.get("land.rock")
    if rock:
        rock.node_tree.nodes["skylight"].outputs[0].default_value = 0.26 if view["light"] == "day" else 0.0
    wall = bpy.data.objects.get("land.great_wall")
    if wall:
        wall.visible_shadow = name != "black_tortoise"


# ---- Build --------------------------------------------------------------------------------------------------------
def rock_light(o):
    """Painting 2 draws the planes under the island that no moonlight reaches: warm grey where they face the viewer, slate
    blue where they turn right. Two weak lamps linked to the rock alone do that. (The island's rock must not be linked:
    palace.day_key unlinks the sun from everything that another lamp is linked to.)"""
    only = bpy.data.collections.new("land.rock light")
    only.objects.link(o)
    for name, colour, power, towards in (("land.warm", (0.92, 0.93, 1.0), 0.55, (-0.55, -0.80, 0.12)), ("land.cool", (0.72, 1.0, 1.0), 0.50, (0.93, -0.30, 0.05))):
        d = bpy.data.lights.new(name, "SUN")
        d.energy, d.color, d.angle = power, colour, 0.15
        lamp = bpy.data.objects.new(name, d)
        lamp.rotation_euler = Vector(towards).to_track_quat("Z", "Y").to_euler()
        collection(COLL).objects.link(lamp)
        lamp.light_linking.receiver_collection = only


def build(draft=False, view=None):
    front = plan.front(view)
    if front:
        v = 1.6 if draft else 0.7
        rock_light(rock_object("land.hull", cached("land_underside", lambda: underside(v), v, FRONT, str(OUTLINE), *source(underside, lip)), "land.rock"))
        return
    v = 1.8 if draft else 1.0
    b = cached("land_hull", lambda: hull(v), v, EDGE, str(KEEL), str(CLIFF), *source(hull, tips, reach_to_rim))
    x, y = b[0][:, 0], b[0][:, 1]
    rock_object("land.hull", b, "land.rock", soil=sheet("soil", x, y), sand=sheet("sand", x, y) * smooth(-7, -4, b[0][:, 2]), grass=grass(x, y))
    v = 1.0 if draft else 0.5
    rock_object("land.garden", cached("land_garden", lambda: garden(v), v, *source(garden, _garden_height)), "land.strata")
    v = 2.0 if draft else 1.1
    for name, tors, k, seed in (("west", WEST, 17.0, 200), ("east", EAST, 16.0, 300), ("south", SOUTH, 14.0, 400)):
        rock_object(f"land.{name}", rocks(v, name, tors, k, seed, bold=1.3, keep=0.14), "land.violet")
    rock_object("land.domes", rocks(v * 0.7, "domes", DOMES, 6.0, 800, tall=1.0, dome=0.8), "land.moss")
    v = 0.8 if draft else 0.4
    rock_object("land.crags", rocks(v, "crags", CRAGS, 7.0, 500, tall=2.8, bold=1.5, dome=1.6, keep=0.3), "land.tan")
    rock_object("land.low", rocks(v, "low", LOW, 4.5, 600, tall=1.0, bold=1.3), "land.tan")
    rock_object("land.tan", rocks(v * 2, "tan", TAN, 8.0, 700), "land.umber")
    g = Geo()
    masonry(g)
    paving(g)
    put(g, "land.masonry")
    lake()
    stream()
    fall()
    banks()
    great_wall()
    forest(draft)


@material("land.rock")
def _rock():
    """Cliffs: brown planes to the south-west, slate and violet ones to the east, with black fractures. Zones on top
    (soil, sand) come as attributes. A photographed rock face gives the grain, the facets give the drawing."""
    n = matte(Nodes("land.rock"))
    m = n.math
    tone, hollow = n.attr("tone"), n.attr("hollow")
    sep, at = n.new("ShaderNodeSeparateXYZ"), n.new("ShaderNodeSeparateXYZ")
    n.put(sep.inputs[0], n.new("ShaderNodeNewGeometry").outputs["Normal"])
    n.put(at.inputs[0], n.pos)
    nx, nz, x = sep.outputs["X"], sep.outputs["Z"], at.outputs["X"]
    photo, _, tall = scan(n, "dark_rock", 9.0)
    grain = grey(n, photo)
    streak = n.noise(1.0, 5, 0.6, n.scaled(0.30, 0.30, 0.06))
    # Which stone: by the way a plane faces and by the side of the island.
    cool = m("ADD", m("MULTIPLY", nx, 0.75), m("ADD", m("MULTIPLY", x, 0.0017), m("MULTIPLY", m("SUBTRACT", tone, 0.5), 0.25)))
    cool = n.ramp(cool, -0.02, 0.28)
    # Three values with short passages between them, as laid on with a flat brush; planes turned west are the light ones.
    value = m("ADD", m("ADD", m("MULTIPLY", tone, 0.74), m("MULTIPLY", nx, -0.10)), m("ADD", m("MULTIPLY", streak, 0.24), m("MULTIPLY", grain, 0.24)))
    value = m("SUBTRACT", value, m("MULTIPLY", n.attr("gap"), 0.30))
    mid, high = n.ramp(value, 0.36, 0.44), n.ramp(value, 0.54, 0.62)
    warm = n.mix(high, n.mix(mid, (0.026, 0.023, 0.024), (0.140, 0.112, 0.082)), (0.430, 0.360, 0.240))
    slate = n.mix(high, n.mix(mid, (0.014, 0.018, 0.032), (0.078, 0.100, 0.175)), (0.215, 0.255, 0.430))
    slate = n.mix(n.ramp(x, 60.0, 130.0), slate, n.mix(1.0, slate, (1.7, 2.1, 2.2), "MULTIPLY"))       # no sun reaches these faces
    c = n.mix(cool, warm, slate)
    shelf = m("MULTIPLY", n.ramp(nz, 0.55, 0.90, 0.0, 0.85), n.ramp(at.outputs["Y"], -70.0, -25.0, 0.25, 1.0))
    c = n.mix(shelf, c, n.mix(cool, (0.420, 0.370, 0.260), (0.15, 0.15, 0.17)))
    c = n.mix(n.ramp(hollow, 0.42, 0.72, 0.0, 0.92), c, (0.006, 0.006, 0.009))
    c = n.mix(n.ramp(n.attr("gap"), 0.24, 0.50, 0.0, 0.97), c, (0.004, 0.004, 0.007))
    # What lies on top in the east: dark undergrowth with strips of dry grass, and the white sand.
    wild, sand = n.noise(0.25, 5, 0.6, warp=0.5), n.attr("sand")
    earth = n.mix(n.ramp(wild, 0.35, 0.65), (0.006, 0.018, 0.021), (0.016, 0.036, 0.034))
    earth = n.mix(n.ramp(m("ADD", n.attr("grass"), m("MULTIPLY", m("SUBTRACT", wild, 0.5), 0.8)), 0.42, 0.60), earth, n.mix(n.ramp(wild, 0.42, 0.62), (0.075, 0.072, 0.030), (0.165, 0.150, 0.066)))
    c = n.mix(n.math("MULTIPLY", n.attr("soil"), n.ramp(nz, 0.35, 0.6)), c, earth)
    beach = n.mix(n.ramp(n.noise(0.10, 4, 0.55, n.scaled(1, 1, 1), 1.0), 0.40, 0.62), (0.770, 0.745, 0.625), (0.840, 0.825, 0.710))
    c = n.mix(sand, c, beach)
    h = m("MULTIPLY", m("ADD", grey(n, tall), m("MULTIPLY", streak, 0.6)), n.ramp(sand, 0.0, 1.0, 1.0, 0.08))
    n.put(n.bsdf.inputs["Emission Color"], c)
    east = m("MULTIPLY", n.ramp(x, 30.0, 110.0), n.ramp(m("SUBTRACT", nx, m("MULTIPLY", sep.outputs["Y"], 0.45)), 0.0, 1.0))
    n.put(n.bsdf.inputs["Emission Strength"], m("MULTIPLY", m("MULTIPLY", east, m("SUBTRACT", 1.0, sand)), n.new("ShaderNodeValue", name="skylight").outputs[0]))
    return n.done(c, 0.88, n.bump(h, 0.35))


def matte(n):
    n.bsdf.inputs["Specular IOR Level"].default_value = 0.12
    return n


def faceted(n, dark, mid, high, black, streak=(0.3, 0.3, 0.06)):
    """Three painted values chosen by the tone of a facet, black in the grooves. Returns colour and a height for bump."""
    m = n.math
    tone, hollow = n.attr("tone"), n.attr("hollow")
    photo, _, tall = scan(n, "dark_rock", 9.0)
    run = n.noise(1.0, 5, 0.6, n.scaled(*streak))
    face = n.new("ShaderNodeSeparateXYZ")
    n.put(face.inputs[0], n.new("ShaderNodeNewGeometry").outputs["Normal"])
    turned = m("MULTIPLY", face.outputs["X"], -0.11)       # planes turned west are light, those turned east dark
    value = m("ADD", m("ADD", m("MULTIPLY", tone, 0.74), turned), m("ADD", m("MULTIPLY", run, 0.24), m("MULTIPLY", grey(n, photo), 0.24)))
    c = n.mix(n.ramp(value, 0.58, 0.70), n.mix(n.ramp(value, 0.36, 0.46), dark, mid), high)
    c = n.mix(n.ramp(hollow, 0.42, 0.76, 0.0, 0.92), c, black)
    c = n.mix(n.ramp(n.attr("gap"), 0.26, 0.54, 0.0, 0.92), c, black)
    return c, m("ADD", grey(n, tall), m("MULTIPLY", run, 0.6))


@material("land.violet")
def _violet():
    n = matte(Nodes("land.violet"))
    c, h = faceted(n, (0.018, 0.033, 0.110), (0.062, 0.098, 0.300), (0.150, 0.205, 0.520), (0.003, 0.006, 0.018))
    # Some planes are weathered to a warm grey.
    at = n.new("ShaderNodeSeparateXYZ")
    n.put(at.inputs[0], n.pos)
    bare = n.math("ADD", n.noise(0.040, 4, 0.6), n.ramp(at.outputs["X"], 60.0, 160.0, 0.0, 0.07))        # more of them by the fall
    c = n.mix(n.ramp(bare, 0.57, 0.62, 0.0, 0.62), c, n.mix(1.0, c, n.mix(n.attr("tone"), (1.6, 1.25, 0.45), (2.6, 1.9, 0.70)), "MULTIPLY"))
    return n.done(c, 0.86, n.bump(h, 0.35))


@material("land.pebble")
def _pebble():
    n = matte(Nodes("land.pebble"))
    c, h = faceted(n, (0.050, 0.052, 0.080), (0.140, 0.140, 0.185), (0.300, 0.290, 0.330), (0.008, 0.009, 0.014))
    return n.done(c, 0.86, n.bump(h, 0.06))


@material("land.moss")
def _moss():
    n = matte(Nodes("land.moss"))
    c, h = faceted(n, (0.026, 0.045, 0.055), (0.070, 0.112, 0.120), (0.170, 0.235, 0.235), (0.006, 0.010, 0.012))
    return n.done(c, 0.9, n.bump(h, 0.3))


@material("land.tan")
def _tan():
    n = matte(Nodes("land.tan"))
    c, h = faceted(n, (0.095, 0.082, 0.066), (0.330, 0.275, 0.190), (0.640, 0.560, 0.365), (0.022, 0.018, 0.017), (0.7, 0.7, 0.10))
    return n.done(c, 0.88, n.bump(h, 0.14))


@material("land.umber")
def _umber():
    n = matte(Nodes("land.umber"))
    c, h = faceted(n, (0.050, 0.048, 0.055), (0.165, 0.145, 0.125), (0.340, 0.300, 0.235), (0.012, 0.012, 0.016))
    return n.done(c, 0.88, n.bump(h, 0.2))


@material("land.strata")
def _strata():
    """Cracked plates: mauve and olive washes with dry strokes on top, brown broken faces at the ledges."""
    n = matte(Nodes("land.strata"))
    m = n.math
    side, h = faceted(n, (0.062, 0.048, 0.042), (0.165, 0.130, 0.098), (0.340, 0.280, 0.200), (0.022, 0.018, 0.018))
    sep = n.new("ShaderNodeSeparateXYZ")
    n.put(sep.inputs[0], n.new("ShaderNodeNewGeometry").outputs["Normal"])
    wash, patch = n.noise(0.022, 4, 0.55, warp=0.6), n.noise(0.9, 5, 0.6, n.scaled(0.06, 0.20, 0.2), 0.8)
    top = n.mix(n.ramp(wash, 0.40, 0.60), (0.440, 0.375, 0.325), (0.460, 0.425, 0.280))
    top = n.mix(n.ramp(patch, 0.54, 0.62, 0.0, 0.65), top, (0.580, 0.530, 0.385))
    top = n.mix(n.ramp(patch, 0.34, 0.41, 0.6, 0.0), top, (0.270, 0.225, 0.200))
    top = n.mix(n.ramp(n.noise(1.7, 5, 0.65), 0.3, 0.7, 0.28, 0.0), top, (0.16, 0.13, 0.12))
    top = n.mix(n.ramp(crease(n, 2.0), 0.35, 0.9, 0.8, 0.0), top, (0.07, 0.058, 0.055))
    c = n.mix(n.ramp(sep.outputs["Z"], 0.70, 0.88), side, top)
    close, _, dents = scan(n, "rock_boulder_dry", 3.5)
    near = n.ramp(n.new("ShaderNodeCameraData").outputs["View Distance"], 60.0, 160.0, 0.55, 0.0)      # its repeat shows from afar
    c = n.mix(near, c, n.mix(1.0, c, n.mix(n.ramp(grey(n, close), 0.10, 0.50), (0.45, 0.43, 0.42), (1.35, 1.32, 1.25)), "MULTIPLY"))
    return n.done(c, 0.92, n.bump(m("MULTIPLY", grey(n, dents), m("MULTIPLY", near, 1.8)), 0.22, under=n.bump(m("ADD", h, n.noise(1.1, 6, 0.6)), 0.12)))


@material("land.render")
def _render():
    """Grey rendered masonry: broad cool washes, a few long damp runs under the coping, rust, faint courses."""
    n = matte(Nodes("land.render"))
    m = n.math
    below, wash = n.attr("below"), n.noise(0.10, 5, 0.6, warp=0.6)
    runs = n.noise(1.0, 4, 0.6, n.scaled(0.55, 0.55, 0.035))
    c = n.mix(n.ramp(wash, 0.38, 0.62), (0.420, 0.440, 0.425), (0.290, 0.320, 0.330))
    drip = m("MULTIPLY", n.ramp(runs, 0.52, 0.66), n.ramp(below, 1.0, 14.0, 1.0, 0.25))
    c = n.mix(m("MULTIPLY", drip, 0.60), c, (0.150, 0.145, 0.130))
    c = n.mix(m("MULTIPLY", n.ramp(n.noise(0.17, 3, 0.5, n.scaled(1, 1, 0.5)), 0.60, 0.70), n.ramp(runs, 0.40, 0.55)), c, (0.270, 0.190, 0.120))
    c = n.mix(n.ramp(crease(n, 1.5), 0.3, 0.9, 0.85, 0.0), c, (0.045, 0.045, 0.048))
    return n.done(c, 0.88, n.bump(m("ADD", wash, m("MULTIPLY", n.noise(1.6, 5, 0.6), 0.3)), 0.06))


@material("land.flag")
def _flag():
    n = Nodes("land.flag")
    q, fine = n.noise(0.35, 5, 0.6), n.noise(3.0, 5, 0.65)
    c = n.mix(n.attr("below"), (0.640, 0.600, 0.490), (0.760, 0.730, 0.620))
    c = n.mix(n.ramp(q, 0.52, 0.72, 0.0, 0.5), c, (0.420, 0.385, 0.330))
    c = n.mix(n.ramp(fine, 0.55, 0.8, 0.0, 0.35), c, (0.30, 0.27, 0.23))
    c = n.mix(n.ramp(crease(n, 0.25), 0.4, 0.95, 0.9, 0.0), c, (0.06, 0.05, 0.05))
    return n.done(c, 0.86, n.bump(n.math("ADD", q, n.math("MULTIPLY", fine, 0.4)), 0.05))


@material("land.lake")
def _lake():
    """Dark olive-teal water, clearer over the sand, with broken pale ripples that follow the beach."""
    n = Nodes("land.lake")
    m = n.math
    depth, shore, east = n.attr("depth"), n.attr("shore"), n.attr("east")
    d = m("ADD", shore, m("MULTIPLY", n.noise(0.12, 4, 0.6), 5.0))
    sep = n.new("ShaderNodeSeparateXYZ")
    n.put(sep.inputs[0], n.pos)
    c = n.mix(m("MAXIMUM", n.ramp(d, 10.0, 46.0), n.ramp(sep.outputs["X"], 92.0, 150.0, 1.0, 0.0)), (0.048, 0.110, 0.078), (0.006, 0.024, 0.040))
    c = n.mix(m("MULTIPLY", n.ramp(d, 1.5, 11.0, 1.0, 0.0), east), c, (0.260, 0.360, 0.225))
    c = n.mix(m("MULTIPLY", n.ramp(shore, -0.4, 2.0, 1.0, 0.0), east), c, (0.600, 0.640, 0.510))
    wander = m("ADD", shore, m("MULTIPLY", n.noise(0.06, 2, 0.5), 4.0))
    lines = 0.0
    for at, width in ((5.6, 0.34), (7.6, 0.22), (10.0, 0.22)):          # one behind the other, as they run up the sand
        off = m("ABSOLUTE", m("SUBTRACT", wander, at + 0.5))
        lines = m("MAXIMUM", lines, n.ramp(off, width * 0.3, width, 1.0, 0.0))
    broken_up = n.ramp(n.noise(0.09, 5, 0.65), 0.42, 0.50)
    foam = m("MULTIPLY", m("MULTIPLY", lines, broken_up), m("MULTIPLY", m("MULTIPLY", east, n.ramp(sep.outputs["X"], 118.0, 150.0)), 0.75))
    white = m("MULTIPLY", n.ramp(m("ADD", n.noise(0.55, 6, 0.66, warp=1.2), m("MULTIPLY", n.attr("churn"), 0.20)), 0.66, 0.74), n.ramp(n.attr("churn"), 0.15, 0.6))
    c = n.mix(m("MULTIPLY", m("MAXIMUM", foam, white), 0.55), c, (0.62, 0.80, 0.74))
    wave = m("ADD", n.noise(0.8, 3, 0.5, n.scaled(0.6, 1.6, 1.0)), m("MULTIPLY", n.noise(2.6, 3, 0.5), 0.35))
    n.bsdf.inputs["Specular IOR Level"].default_value = 0.16
    return n.done(c, 0.07, n.bump(wave, 0.045))


def flow(n, along, across, length, width, detail=5):
    """Noise drawn out along the current."""
    q = n.new("ShaderNodeCombineXYZ")
    n.put(q.inputs[0], n.math("MULTIPLY", along, 1 / length))
    n.put(q.inputs[1], n.math("MULTIPLY", across, 1 / width))
    return n.noise(1.0, detail, 0.55, q.outputs[0], 0.35)


@material("land.river")
def _river():
    n = Nodes("land.river")
    m = n.math
    run, side = n.attr("run"), n.attr("side")
    broad, fine = flow(n, run, side, 26, 0.45), flow(n, run, side, 13, 0.085, 3)
    c = n.mix(n.ramp(broad, 0.36, 0.64), (0.055, 0.300, 0.285), (0.115, 0.480, 0.440))
    c = n.mix(n.ramp(m("ABSOLUTE", side), 0.72, 1.0, 0.0, 0.55), c, (0.030, 0.110, 0.115))
    line = m("MULTIPLY", n.ramp(m("ABSOLUTE", m("SUBTRACT", fine, 0.5)), 0.006, 0.022, 1.0, 0.0), n.ramp(broad, 0.45, 0.60))
    c = n.mix(m("MULTIPLY", line, 0.85), c, (0.60, 0.85, 0.79))
    return n.done(c, 0.16, n.bump(m("ADD", broad, m("MULTIPLY", fine, 0.6)), 0.10))


def veil(n, colour, alpha, power):
    """Self-lit, see-through shader for falling water and spray."""
    glow, clear, both = n.new("ShaderNodeEmission"), n.new("ShaderNodeBsdfTransparent"), n.new("ShaderNodeMixShader")
    n.put(glow.inputs[0], colour)
    glow.inputs[1].default_value = power
    soft, body = n.new("ShaderNodeBsdfDiffuse"), n.new("ShaderNodeAddShader")
    n.put(soft.inputs[0], colour)
    n.t.links.new(glow.outputs[0], body.inputs[0])
    n.t.links.new(soft.outputs[0], body.inputs[1])
    n.put(both.inputs[0], alpha)
    n.t.links.new(clear.outputs[0], both.inputs[1])
    n.t.links.new(body.outputs[0], both.inputs[2])
    out = next(q for q in n.t.nodes if q.type == "OUTPUT_MATERIAL")
    n.t.links.new(both.outputs[0], out.inputs[0])
    return n.mat


@material("land.fall")
def _fall():
    n = Nodes("land.fall")
    m = n.math
    run, side, layer = n.attr("run"), n.attr("side"), n.attr("layer")
    at = m("ADD", side, m("MULTIPLY", layer, 3.7))
    strand, fine = flow(n, run, at, 55, 0.30), flow(n, run, at, 22, 0.07, 4)
    q = m("ADD", m("MULTIPLY", strand, 0.6), m("MULTIPLY", fine, 0.4))
    c = n.mix(n.ramp(q, 0.40, 0.62), (0.060, 0.270, 0.245), (0.620, 0.860, 0.800))
    a = m("MULTIPLY", n.ramp(m("ADD", q, m("MULTIPLY", layer, -0.03)), 0.34, 0.50), n.ramp(m("ABSOLUTE", side), 0.70, 1.0, 1.0, 0.0))
    return veil(n, c, a, 0.50)


@material("land.spray")
def _spray():
    n = Nodes("land.spray")
    facing = n.new("ShaderNodeLayerWeight")
    a = n.math("POWER", n.ramp(facing.outputs["Facing"], 0.0, 0.85, 1.0, 0.0), 1.6)
    cloud = n.ramp(n.noise(0.20, 8, 0.62, n.scaled(1.0, 1.0, 0.55), 1.0), 0.26, 0.78)
    a = n.math("MULTIPLY", n.math("MULTIPLY", a, a), n.math("MULTIPLY", cloud, 0.22))
    return veil(n, (0.78, 0.96, 0.90), a, 0.62)


@material("land.rampart")
def _rampart():
    """Colossal dark olive-umber wall: courses barely seen, long stains."""
    n = matte(Nodes("land.rampart"))
    runs, wash = n.noise(1.0, 5, 0.6, n.scaled(0.16, 0.16, 0.012)), n.noise(0.045, 5, 0.6)
    c = n.mix(n.ramp(runs, 0.38, 0.64), (0.098, 0.122, 0.082), (0.190, 0.222, 0.145))
    c = n.mix(n.ramp(wash, 0.50, 0.70, 0.0, 0.5), c, (0.170, 0.120, 0.060))
    c = n.mix(n.ramp(crease(n, 3.0), 0.3, 0.9, 0.85, 0.0), c, (0.010, 0.012, 0.012))
    course = n.new("ShaderNodeTexWave", wave_type="BANDS", bands_direction="Z")
    course.inputs["Scale"].default_value = 0.12
    course.inputs["Distortion"].default_value = 0.6
    return n.done(c, 0.9, n.bump(n.math("ADD", course.outputs["Fac"], runs), 0.12))


@material("land.reed")
def _reed():
    n = Nodes("land.reed")
    c = n.mix(n.random(), (0.022, 0.070, 0.080), (0.060, 0.150, 0.140))
    return n.done(c, 0.6)


@material("land.seed")
def _seed():
    return plain("land.seed", (0.32, 0.28, 0.08), (0.20, 0.17, 0.06), 0.8)
