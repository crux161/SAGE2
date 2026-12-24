"""Island, islets, mainland and sea bed, traced from the hand-drawn plan.

Two bakes are cached in build/citadel/cinema, keyed by a hash of this file's shaping code:
  * height grids (island 1 m, mainland 8 m with stream-power erosion); height(x, y) only interpolates them,
  * the island's skin, meshed from a 3D field so that cliffs get beds, joints, overhangs and a real sea cave.
"""
import hashlib
import inspect
import os
import re
from concurrent.futures import ThreadPoolExecutor

import numpy as np

import core
from core import fbm, noise, ridged, smooth

# ---- Outlines, in pixels of the plan photograph ------------------------------------------------------------------
_PLAN = dict(
    main="""760,176 700,184 672,212 680,246 722,256 757,264 764,286 738,302 690,315 655,340 640,380 632,430 638,480
        620,540 590,590 570,625 580,656 612,667 648,664 668,678 670,704 650,740 630,775 607,800 612,820 642,830
        668,834 655,850 600,860 542,868 525,890 536,922 536,960 524,1000 522,1042 536,1084 565,1097 596,1086
        616,1056 642,1018 678,986 696,956 740,948 768,934 800,946 834,934 850,926 880,912 936,914 950,944 985,966 1030,956 1058,922
        1066,884 1062,850 1090,846 1124,858 1165,846 1196,822 1214,792 1240,752 1232,722 1204,712 1160,722 1112,734 1082,738
        1078,712 1080,688 1096,664 1132,650 1180,656 1212,672 1246,686 1262,692 1270,682 1262,668 1300,650 1325,610 1310,565 1270,550 1230,510 1170,495 1130,480 1085,482 1056,472
        1020,445 995,400 1002,340 985,300 942,290 912,320 880,335 842,326 818,300 832,280 880,266 902,246 880,220 832,205 806,184""",
    north_west="""400,380 440,362 490,352 520,370 550,410 568,440 542,490 510,520 470,548 430,550 410,520 420,470 405,420""",
    north="""1085,190 1130,170 1190,170 1230,195 1238,225 1215,265 1170,295 1120,318 1060,318 1045,290 1055,240 1080,215""",
    east="""1362,490 1400,470 1430,445 1470,440 1505,455 1520,510 1545,560 1560,615 1530,625 1480,610 1430,605 1400,570 1385,530""",
    south_east="""1266,748 1320,770 1375,810 1388,880 1375,940 1320,985 1250,975 1180,955 1145,930 1152,900 1176,862 1212,826 1242,776""")


def _outline(name):
    """Plan pixels to metres, corners rounded twice (Chaikin)."""
    p = np.array([[float(q) for q in s.split(",")] for s in _PLAN[name].split()])
    p = np.c_[(p[:, 0] - 880) * 0.865, (660 - p[:, 1]) * 0.865]
    for _ in range(2):
        q = np.roll(p, -1, 0)
        p = np.stack([0.75 * p + 0.25 * q, 0.25 * p + 0.75 * q], 1).reshape(-1, 2)
    return p


def _inland(poly, x, y):
    """Signed distance to a closed outline, positive inside."""
    d2, inside = np.full(x.shape, 1e12), np.zeros(x.shape, bool)
    for a, b in zip(poly, np.roll(poly, -1, 0)):
        e = b - a
        t = np.clip(((x - a[0]) * e[0] + (y - a[1]) * e[1]) / (e @ e + 1e-9), 0, 1)
        d2 = np.minimum(d2, (x - a[0] - t * e[0]) ** 2 + (y - a[1] - t * e[1]) ** 2)
        if a[1] != b[1]:
            inside ^= ((a[1] > y) != (b[1] > y)) & (x < (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]) + a[0])
    return np.sqrt(d2) * np.where(inside, 1, -1)


class Grid:
    """Regular height samples with bilinear lookup; `outside` beyond the edges."""

    def __init__(self, x0, y0, step, a, outside=-30.0):
        self.x0, self.y0, self.step, self.a, self.outside = float(x0), float(y0), float(step), a, outside

    def __call__(self, x, y):
        u, v = (x - self.x0) / self.step, (y - self.y0) / self.step
        r, c = self.a.shape
        ok = (u >= 0) & (v >= 0) & (u <= c - 1.001) & (v <= r - 1.001)
        u, v = np.clip(u, 0, c - 1.001), np.clip(v, 0, r - 1.001)
        i, j = u.astype(np.int64), v.astype(np.int64)
        fu, fv = u - i, v - j
        k = j * c + i
        q = self.a.ravel()
        h = (q[k] * (1 - fu) + q[k + 1] * fu) * (1 - fv) + (q[k + c] * (1 - fu) + q[k + c + 1] * fu) * fv
        return np.where(ok, h, self.outside)


def _line(x, y, pts):
    """Distance to a polyline and the value (third column) carried along it."""
    best, val = np.full(np.shape(x), 1e9), np.zeros(np.shape(x))
    for a, b in zip(pts[:-1], pts[1:]):
        ex, ey = b[0] - a[0], b[1] - a[1]
        t = np.clip(((x - a[0]) * ex + (y - a[1]) * ey) / (ex * ex + ey * ey + 1e-9), 0, 1)
        d = np.hypot(x - a[0] - t * ex, y - a[1] - t * ey)
        val = np.where(d < best, a[2] + (b[2] - a[2]) * t, val)
        best = np.minimum(best, d)
    return best, val


def _curve(pts, n=12):
    """Catmull-Rom through the points, so paths wander instead of turning corners."""
    p = np.asarray(pts, float)
    q = np.concatenate([[2 * p[0] - p[1]], p, [2 * p[-1] - p[-2]]])
    t = np.linspace(0, 1, n, endpoint=False)[:, None]
    out = [0.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t ** 2 + (3 * b - a - 3 * c + d) * t ** 3)
           for a, b, c, d in zip(q[:-3], q[1:-2], q[2:-1], q[3:])]
    return np.concatenate(out + [p[-1:]])


# Paths, as x, y, z: the third number only matters for the stair, whose foot must meet the rock.
ROAD = _curve([(-2, 166), (-34, 181), (-70, 186), (-84, 198), (-40, 206), (-14, 216), (-44, 236), (-70, 262), (-78, 300), (-104, 336), (-100, 378), (-82, 408), (-80, 428)])
LANES = [_curve([(-44, 236), (-10, 250), (30, 262), (66, 246), (92, 214)]), _curve([(-58, 246), (-104, 232), (-150, 226), (-176, 196)]),
         _curve([(-104, 336), (-124, 356), (-134, 372)]), _curve([(170, 118), (196, 128), (236, 116), (286, 100), (316, 62), (318, 34)])]
STAIR = [core.STAIR["top"], core.STAIR["landing"], core.STAIR["foot"], (30, -222, 4)]
FALL_X, FALL_Y = core.FALL["lip"][:2]
# Gentle shores (x, y, radius): everything else breaks off as a cliff.
BEACHES = [(258, 2, 70), (300, -14, 60), (212, 10, 44), (30, 296, 62), (-206, 0, 40), (-330, -300, 46), (400, -118, 50), (190, 300, 34), (-286, 205, 36),
           (60, 330, 40), (-236, 40, 30)]


def _shape(x, y):
    """Height of everything but the mainland, before the erosion pass."""
    wx = x + 13 * fbm(x / 74, y / 74, 3, 1) + 7 * fbm(x / 23, y / 23, 3, 2) + 2.2 * noise(x / 7, y / 7, 5)
    wy = y + 13 * fbm(x / 74 + 40, y / 74, 3, 3) + 7 * fbm(x / 23, y / 23 + 9, 3, 4) + 2.2 * noise(x / 7, y / 7, 6)
    gx, gy = np.meshgrid(np.arange(-520, 700, 4.0), np.arange(-460, 560, 4.0))
    blob = lambda cx, cy, rx, ry, rot=0: np.clip(core._blob(wx, wy, cx, cy, rx, ry, rot), 0, 1)
    dome = lambda *a: 1 - (1 - blob(*a)) ** 2
    square = np.maximum(np.abs(x), np.abs(y)) - 160
    # Inland relief of each land mass; the coast profile below decides how it meets the sea.
    roll = 4.5 * fbm(x / 85, y / 85, 4, 21)
    tops = dict(
        main=np.maximum.reduce([15 + roll + 5 * blob(-90, 368, 90, 50), 43 + 10 * smooth(-90, 60, y) - np.clip(square, 0, 400) * (0.36 + 0.26 * smooth(90, 170, y)),
                                46 * dome(262, 96, 118, 82, -10), 34 * dome(214, -112, 96, 66), 42 * dome(-256, -250, 74, 110, 14),
                                30 * dome(-292, -210, 60, 60), 27 * dome(-146, -200, 62, 38), 38 * dome(112, -226, 70, 54)]),
        # A tilted table: high western scarp, long slope to the east.
        north_west=np.clip(30 - 0.42 * (x + 346) + 0.16 * (y - 182), 5, 62) + roll,
        # Twin tops with a saddle, as the plan's contours show.
        north=np.maximum(12 + 40 * dome(238, 372, 64, 48, 25), 10 + 24 * dome(184, 326, 44, 34)) + roll,
        # One long karst spine.
        east=10 + 58 * dome(500, 118, 96, 40, -58) ** 1.4 + roll,
        south_east=np.maximum(20 + 32 * dome(356, -190, 88, 72, 20), 16 + 26 * dome(320, -236, 60, 40)) + roll)
    soft = np.zeros(x.shape)
    for bx, by, r in BEACHES:
        soft = np.maximum(soft, smooth(r * 1.25, r * 0.55, np.hypot(wx - bx, wy - by)))
    crag = 1 - soft
    width = 9 + 11 * smooth(-0.4, 0.5, noise(x / 46, y / 46, 31))
    h, shore = np.full(x.shape, -30.0), np.full(x.shape, -400.0)
    for name, e in tops.items():
        d = Grid(-520, -460, 4.0, _inland(_outline(name), gx, gy), -400.0)(wx, wy)
        e = e + 7 * (ridged(x / 38, y / 38, 4, 12) - 0.45) * smooth(6, 40, d) * smooth(18, 34, e)
        cliff = np.where(d > 0, e * (1 - (1 - np.clip(d / (width * np.clip(e / 26, 0.6, 1.6)), 0, 1)) ** 2.2), np.maximum(d * 0.9 - 1, -26))
        strand = np.where(d > 0, np.minimum(0.075 * d, 2.6) + (e - 2) * smooth(24, 105, d), np.maximum(d * 0.06, -26 + 0 * d))
        k = strand + (cliff - strand) * crag
        h, shore = np.maximum(h, k), np.maximum(shore, d)
    return h, shore


def _level(h, x, y, cx, cy, z, r0, r1):
    return h + (z - h) * smooth(r1, r0, np.hypot(x - cx, y - cy))


def _built(h, x, y):
    """The parts people and the river have cut into the rock. Applied before and after erosion."""
    r = np.maximum(np.abs(x), np.abs(y))
    # South crag: a buttressed face from the court down to the harbour, set back where the river falls.
    gully = np.exp(-((x - FALL_X + 2) / 15) ** 2)
    foot = -197 - 7 * noise(x / 34, 0.3, 41) - 4 * noise(x / 12, 0.7, 42) + 20 * gully - 6 * np.exp(-((x + 50) / 9) ** 2)
    top = 44 + 10 * smooth(-90, 60, y)
    lean = np.clip((y - foot) / (-163.5 - foot), 0, 1)
    south = smooth(-176, -150, x) * smooth(178, 140, x)
    quay = 2.4 + 24 * smooth(66, 104, x) * smooth(-262, -236, y) + 16 * smooth(-92, -124, x)
    face = quay + (44 - quay) * (0.55 * lean + 0.45 * smooth(0.1, 0.8, lean))
    h = np.where((y < -150) & (y > foot - 1), h + (np.maximum(face, np.minimum(h, 40) * (1 - gully)) - h) * south, h)
    # Shelf under the quay and the open harbour in front of it.
    shelf = smooth(66, 50, np.abs(x + 2)) * smooth(-232, -222, y) * smooth(-196, -204, y)
    h = h + (2.4 - h) * shelf
    basin = smooth(1.22, 0.92, np.hypot((x + 6) / 66, (y + 268) / 44) + 0.08 * noise(x / 15, y / 15, 45))
    h = h + (np.minimum(h, -9) - h) * basin
    # Inlet from the harbour to the pool under the fall.
    d, w = _line(x + 3 * noise(x / 9, y / 9, 46), y, [(-78, -184, 10), (-74, -204, 11), (-58, -232, 17), (-30, -256, 24)])
    h = h + (np.minimum(h, -5) - h) * smooth(w + 5, w - 3, d)
    # Lagoon in front of the sea gate, kept wide and deep enough for a boat.
    d = np.abs(y + 36 - 0.02 * (x - 168) + 5 * noise(x / 30, 1.5, 47)) - 14 - 0.10 * np.clip(x - 168, 0, 200)
    h = h + (np.minimum(h, -4 - 0.03 * np.clip(x - 168, 0, 200)) - h) * smooth(9, -3, d) * smooth(160, 170, x) * smooth(420, 330, x)
    # A sand spit curls into it from the north shore.
    d, w = _line(x + 2 * noise(x / 12, y / 12, 51), y, [(214, 10, 15), (236, -4, 13), (258, -14, 11), (277, -17, 5)])
    h = np.maximum(h, np.where(d < 60, 2.5 - 0.17 * np.maximum(d + 9 - w, 0) + 0.35 * noise(x / 14, y / 14, 52), -30))
    # Channel that cuts off the south-east islet under the truss.
    (ax, ay, az), (bx, by, bz) = core.TRUSS
    cx, cy, n = (ax + bx) / 2, (ay + by) / 2, np.hypot(bx - ax, by - ay)
    ux, uy = (bx - ax) / n, (by - ay) / n
    s, t = (x - cx) * ux + (y - cy) * uy, (x - cx) * uy - (y - cy) * ux
    s = s + 3.5 * noise(t / 21, 0.2, 48) - 26 * (t / 90) ** 2 * smooth(12, 60, np.abs(t))
    bank = smooth(19, 30, np.abs(s))
    h = h + (np.minimum(h, -8 + 34 * bank) - h) * smooth(130, 90, np.abs(t)) * smooth(38, 30, np.abs(s))
    for q in core.TRUSS:
        h = _level(h, x, y, q[0], q[1], q[2] - 0.8, 8, 22) if n else h
    h = h + (np.minimum(h, -8) - h) * smooth(21, 17, np.abs(s)) * smooth(130, 90, np.abs(t))
    for rx, ry, rr in ((321, -76, 26), (222, -218, 24)):
        h = h + (np.minimum(h, -8) - h) * smooth(rr + 7, rr, np.hypot(x - rx, y - ry))
    # Overlook terrace, bridge heads.
    h = _level(h, x, y, core.OVERLOOK[0], core.OVERLOOK[1], core.OVERLOOK[2] - 1.0, 19, 29)
    h = _level(h, x, y, *core.NORTH_BRIDGE[0], 14.0, 9, 26)
    # The stair rests on the rock: ground stays just under its flights.
    d, z = _line(x, y, STAIR)
    h = h + (np.clip(h, z - 6.5, z - 2.6) - h) * smooth(17, 9, d)
    # The table the citadel stands on: level court in the south, rising northwards.
    edge = 163.5 + (3 + 4 * noise(x / 26, y / 26, 49)) * np.where(y < -150, 0.4, 1)
    gate = smooth(29, 23, np.abs(y - core.SEA_GATE[1])) * (x > 100)
    pad = smooth(edge + np.where((x > 140) & (np.abs(y + 36) < 60), 9, 17), edge, r)
    h = h + (np.where(h > top, h, top) - h) * pad
    h = np.where(r < 163, top, h)
    # The masonry arch of the sea gate stands free in the tide, so the cliff stops at the wall line there.
    h = h + (np.minimum(h, -5.5) - h) * gate * smooth(161.5, 164.0, x) * smooth(205, 190, x)
    # Shoulders of rock either side of the river's lip.
    lip = np.exp(-((y + 161) / 7) ** 2) * smooth(17, 9, np.abs(x - FALL_X)) * smooth(-158.5, -161, y)
    return h + (3.4 - 3.0 * smooth(7.5, 5.0, np.abs(x - FALL_X - 0.6 * noise(y / 3, 1.1, 50)))) * lip


def _erode(h, step, rounds, k, m=0.45, uplift=0.0, talus=1.1, fixed=None, dt=1.0, creep=0.0):
    """Stream-power erosion solved implicitly down the drainage tree (Braun & Willett), one tree level at a time.

    `talus` caps the slope between a cell and its receiver, which gives the straight rock slopes of real ranges.
    """
    r, c = h.shape
    n = r * c
    idx = np.arange(n).reshape(r, c)
    # Samples sit off their grid points, so neither valleys nor scree slopes line up with the eight directions.
    jolt = np.random.default_rng(7)
    ox, oy = jolt.uniform(-0.55, 0.55, (2, r, c))
    moves = [(j, i, step * np.maximum(np.hypot(i + np.roll(ox, (-j, -i), (0, 1)) - ox, j + np.roll(oy, (-j, -i), (0, 1)) - oy), 0.35))
             for j in (-1, 0, 1) for i in (-1, 0, 1) if i or j]
    talus = np.broadcast_to(talus, h.shape).ravel()
    up = np.broadcast_to(uplift, h.shape)
    fixed = np.zeros(h.shape, bool) if fixed is None else fixed.copy()
    fixed[0], fixed[-1], fixed[:, 0], fixed[:, -1] = True, True, True, True
    for _ in range(rounds):
        steep, rec, dist = np.zeros(h.shape), idx.copy(), np.full(h.shape, step)
        for j, i, L in moves:
            s = (h - np.roll(h, (-j, -i), (0, 1))) / L * jolt.uniform(0.8, 1.0, h.shape)
            better = s > steep
            steep = np.where(better, s, steep)
            rec = np.where(better, np.roll(idx, (-j, -i), (0, 1)), rec)
            dist = np.where(better, L, dist)
        rec = np.where(fixed, idx, rec).ravel()
        dist = dist.ravel()
        # Depth of every cell in the tree by pointer doubling.
        depth, ptr = (rec != idx.ravel()).astype(np.int32), rec.copy()
        while True:
            more = depth[ptr]
            if not more.any():
                break
            depth, ptr = depth + more, ptr[ptr]
        order = np.argsort(depth, kind="stable")
        cut = np.searchsorted(depth[order], np.arange(1, depth.max() + 2))
        levels = [order[a:b] for a, b in zip(cut[:-1], cut[1:])]
        area = np.full(n, step * step)
        for q in reversed(levels):
            np.add.at(area, rec[q], area[q])
        z = (h + up * dt * ~fixed).ravel()
        f = k * area ** m * dt / dist
        for q in levels:
            zr = z[rec[q]]
            z[q] = np.minimum((z[q] + f[q] * zr) / (1 + f[q]), zr + talus[q] * dist[q])
        z = z.reshape(r, c)
        if creep:
            z = np.where(fixed, z, z + creep * (np.roll(z, 1, 0) + np.roll(z, -1, 0) + np.roll(z, 1, 1) + np.roll(z, -1, 1) - 4 * z))
        h = z
    # Read the result back at the true grid points.
    gx, gy = np.meshgrid(np.arange(c, dtype=float), np.arange(r, dtype=float))
    back = Grid(0, 0, 1, h)(np.clip(gx - ox, 0, c - 1.01), np.clip(gy - oy, 0, r - 1.01))
    h = np.where(fixed, h, back)
    return h, area.reshape(r, c)


def _bake_island():
    x, y = np.meshgrid(np.arange(-500, 681, 2.0), np.arange(-440, 541, 2.0))
    h, shore = _shape(x, y)
    h = _built(h, x, y)
    # Rain cuts gullies through the cliff tops; the sea and the citadel's table stay put.
    keep = (h < -1.5) | (np.maximum(np.abs(x), np.abs(y)) < 164)
    e, area = _erode(h + 0.6 * noise(x / 5, y / 5, 61), 2.0, 14, 0.020, 0.5, 0.0, 2.6, keep)
    e = np.where(keep, h, h + (e - h) * smooth(1, 8, h))
    fine = np.arange(-500, 680.5, 1.0), np.arange(-440, 540.5, 1.0)
    X, Y = np.meshgrid(*fine)
    H = Grid(-500, -440, 2.0, e)(np.clip(X, -500, 677.9), np.clip(Y, -440, 537.9))
    out = np.maximum(np.abs(X), np.abs(Y)) > 164
    H = H + out * smooth(1, 6, H) * (1.1 * fbm(X / 13, Y / 13, 4, 62))
    H = _built(H, X, Y)
    # Tread of the paths: a little sunk and level across.
    for p in [ROAD] + LANES:
        d, z = _line(X, Y, np.c_[p, Grid(-500, -440, 1.0, H)(p[:, 0], p[:, 1])])
        H = H + (z - 0.15 - H) * smooth(6.5, 1.8, d) * out
    return H.astype(np.float32), Grid(-500, -440, 2.0, shore)(X, Y).astype(np.float32)


MX, MY, MS = -3800.0, -700.0, 8.0                # mainland grid origin and step


def _strait(x, y):
    """Metres inland from the mainland shore (negative over water)."""
    s = (y - 468) - 0.60 * np.clip(x + 205, -560, 0) - 0.30 * np.clip(x + 765, -5000, 0)
    s = s - 0.10 * np.clip(x + 205, 0, 200) - 1.9 * np.clip(x - 90, 0, 3000)
    s = s + 46 * fbm(x / 260, y / 260, 4, 71) + 12 * fbm(x / 60, y / 60, 3, 72)
    head = smooth(90, 20, np.hypot(x + 74, y - 520))
    return np.where(head > 0, np.maximum(s, s + (30 - s) * head), s)


def _bake_mainland():
    def lay(step):
        x, y = np.meshgrid(np.arange(MX, 900, step), np.arange(MY, 3700, step))
        s = _strait(x, y)
        r = np.hypot(x, y)
        # Uplift: a massif to the north-west with a few dominant summits, foothills towards the strait.
        far = smooth(500, 1750, s) * smooth(860, 1750, r)
        big = 0.42 + 0.58 * np.clip(0.5 + 0.9 * fbm(x / 900 + 2.2, y / 900, 3, 73), 0, 1)
        for px, py, pr, pw in ((-1180, 1720, 520, 0.75), (-1950, 1050, 560, 0.65), (-260, 2150, 480, 0.45), (-2600, 260, 560, 0.35), (-1700, 2300, 600, 0.5)):
            big = big + pw * np.exp(-((x - px) ** 2 + (y - py) ** 2) / pr ** 2)
        u = 0.03 * smooth(0, 60, s) + 0.10 * smooth(160, 700, s) * smooth(680, 1050, r) + far * big
        u = u * smooth(700, 100, x) * smooth(3650, 2900, y) * smooth(-3780, -3200, x)
        return x, y, s, u
    h = None
    for step, rounds in ((32.0, 220), (16.0, 90), (8.0, 40)):
        x, y, s, u = lay(step)
        if h is None:
            h = u * 300 + 14 * fbm(x / 160, y / 160, 5, 74) + 14
        else:
            h = Grid(MX, MY, prev, h)(np.clip(x, MX, MX + prev * (h.shape[1] - 1.01)), np.clip(y, MY, MY + prev * (h.shape[0] - 1.01)))
            h = h + step * 0.35 * noise(x / step / 2.3, y / step / 2.3, int(step)) * smooth(20, 200, h)
        h = np.where(s < 0, 0.0, np.maximum(h, 0.4))
        hard = 0.62 + 0.75 * smooth(-0.25, 0.35, fbm(x / 420, y / 420, 4, 75)) * smooth(120, 420, h)
        h, area = _erode(h, step, rounds, 0.17, 0.45, u * 6.5, hard, s < 0, creep=0.03)
        prev = step
    x, y, s, u = lay(MS)
    print("LAND mainland summit", round(float(h.max())), flush=True)
    h = h * (840 / h.max())
    # A last bend of the whole sheet takes away any straight valley that is left.
    h = Grid(MX, MY, MS, h)(np.clip(x + 60 * fbm(x / 330, y / 330, 3, 80), MX, 890), np.clip(y + 60 * fbm(x / 330 + 9, y / 330, 3, 81), MY, 3680))
    # Crags and benches on the high slopes, below the resolution of the erosion.
    g = np.hypot(*np.gradient(h, MS))
    h = h + smooth(0.5, 1.1, g) * (9 * (ridged(x / 70, y / 70, 4, 76) - 0.4) + 5 * noise(x / 19, y / 19, 77))
    shore = np.where(s < 0, np.maximum(-1 + 0.35 * s, -30), 1.2 * smooth(0, 8, s) + 11 * smooth(10, 130, s))
    h = np.where(s < 0, shore, shore + h * smooth(0, 120, s))
    # The orbit camera passes over this shore: hold it low.
    r = np.hypot(x, y)
    h = np.minimum(h, 22 + 26 * smooth(560, 760, r) + 900 * smooth(760, 1500, r) ** 1.4 + 6 * fbm(x / 60, y / 60, 3, 78))
    h = h + (14 - h) * smooth(95, 10, np.hypot(x - core.NORTH_BRIDGE[1][0], 1.5 * (y - core.NORTH_BRIDGE[1][1] - 6)) + 16 * fbm(x / 40, y / 40, 3, 79))
    return h.astype(np.float32), np.log10(area).astype(np.float32)


_SHAPING = [_outline, _inland, _line, _curve, _shape, _level, _built, _erode, _bake_island, _strait, _bake_mainland]
_bank = {}


def _cached(kind, make, code):
    """Load a bake from disk or make it once; the key covers the code that shapes it."""
    if kind in _bank:
        return _bank[kind]
    head = inspect.getsource(inspect.getmodule(_shape)).split("def _inland")[0] + repr((ROAD, LANES, STAIR, BEACHES, STACKS, core.TRUSS, core.FALL, core.OVERLOOK))
    text = re.sub(r"\s+|#.*", "", head + "".join(inspect.getsource(f) for f in code))
    path = core.OUT / f"terrain_{kind}_{hashlib.md5(text.encode()).hexdigest()[:10]}.npz"
    if path.exists():
        with np.load(path) as z:
            _bank[kind] = [z[k] for k in z.files]
    else:
        _bank[kind] = list(make())
        core.OUT.mkdir(parents=True, exist_ok=True)
        tmp = path.with_name(f"{path.stem}.{os.getpid()}.npz")
        np.savez(tmp, *_bank[kind])
        os.replace(tmp, path)
    return _bank[kind]


def island():
    a = _cached("island", _bake_island, _SHAPING[:9])
    return Grid(-500, -440, 1.0, a[0]), Grid(-500, -440, 1.0, a[1], -400.0)


def mainland():
    a = _cached("mainland", _bake_mainland, _SHAPING[7:8] + _SHAPING[9:])
    return Grid(MX, MY, MS, a[0]), Grid(MX, MY, MS, a[1], 0.0)


def height(x, y):
    x, y = np.broadcast_arrays(np.asarray(x, float), np.asarray(y, float))
    return np.maximum(island()[0](x, y), mainland()[0](x, y))


def normal_z(x, y, e=1.5):
    gx = (height(x + e, y) - height(x - e, y)) / (2 * e)
    gy = (height(x, y + e) - height(x, y - e)) / (2 * e)
    return 1 / np.sqrt(1 + gx * gx + gy * gy)


# ---- The skin: a solid field meshed with OpenVDB ------------------------------------------------------------------
def noise3(x, y, z, seed=0):
    """Smooth value noise in space, -1..1 (single precision, for millions of samples)."""
    ix, iy, iz = np.floor(x), np.floor(y), np.floor(z)
    fx, fy, fz = (np.float32(1) * (q * q * (3 - 2 * q)) for q in (x - ix, y - iy, z - iz))
    ix, iy, iz = (q.astype(np.int64) for q in (ix, iy, iz))
    c = lambda i, j, k: core._hash(ix + i + (iz + k) * 7919, iy + j, seed)
    lo = (c(0, 0, 0) * (1 - fx) + c(1, 0, 0) * fx) * (1 - fy) + (c(0, 1, 0) * (1 - fx) + c(1, 1, 0) * fx) * fy
    hi = (c(0, 0, 1) * (1 - fx) + c(1, 0, 1) * fx) * (1 - fy) + (c(0, 1, 1) * (1 - fx) + c(1, 1, 1) * fx) * fy
    return (lo + (hi - lo) * fz) * 2 - 1


def _joints(x, y, z, size, seed):
    """Blocks between joint planes: one random setting per block, and the distance to its nearest joint (0..0.5)."""
    k = np.floor(z)
    u, v = x / size + core._hash(k, k * 0, seed), y / size + core._hash(k, k * 0 + 5, seed)
    i, j = np.floor(u), np.floor(v)
    fu, fv = u - i, v - j
    return core._hash(i + 131 * k, j, seed + 1) * 2 - 1, np.minimum(np.minimum(fu, 1 - fu), np.minimum(fv, 1 - fv))


def bed(x, y, z):
    """Stratigraphic height: the beds dip about ten degrees to the south-east and roll a little."""
    return z + 0.13 * x - 0.10 * y + 2.6 * noise(x / 58, y / 58, 91)


def _relief(x, y, z, bold):
    """Metres of rock added (or taken) along the face at points of the skin. `bold` is 0 on soil, 1 on cliffs."""
    b = bed(x, y, z)
    thick = b / 6.2 + 0.35 * noise(b / 11, 0.5, 92)
    k, f = np.floor(thick), thick % 1
    layer = lambda q: core._hash(q, q * 0, 93) * 2 - 1
    ledge = layer(k) + (layer(k + 1) - layer(k)) * smooth(0.80, 1.0, f)
    thin = b / 1.9
    small = core._hash(np.floor(thin), k * 0, 94) * 2 - 1
    a, s = np.cos(0.5), np.sin(0.5)
    xr, yr = x * a + y * s, -x * s * 0.86 + y * a + 0.25 * x
    xr, yr = xr + 3.4 * noise3(x / 17, y / 17, z / 26, 95), yr + 3.4 * noise3(x / 17 + 7, y / 17, z / 26, 96)
    mass = smooth(-0.35, 0.45, noise3(x / 31, y / 31, z / 24, 88))          # massive stone here, broken stone there
    big, crack = _joints(xr, yr, thick, 7.5, 97)
    bit, chip = _joints(xr, yr, b / 2.4 + 0.3, 2.7, 98)
    spur = 1 - np.abs(noise3(x / 19, y / 19, z / 70, 99)) * 2.4
    r = (2.4 - 1.0 * mass) * ledge + 0.55 * small + 2.6 * np.clip(spur, -1, 1) + (1.9 - 0.8 * mass) * big + 0.75 * bit + 0.5 * noise3(x / 8, y / 8, z / 11, 87)
    r = r - (0.9 + 1.2 * (1 - mass)) * smooth(0.11, 0.0, crack) - 0.35 * smooth(0.10, 0.0, chip)
    r = r - 1.7 * np.exp(-((z - 1.2) / 1.5) ** 2)                       # the notch the waves cut
    return bold * r + 0.30 * (0.25 + bold) * noise3(x / 2.3, y / 2.3, z / 2.3, 90)


# The sea cave: centre line runs west from the gate, floor climbs to a little beach at the back.
CAVE_W, CAVE_E = 108.0, 170.0


def cave_floor(x, y):
    f = -4.6 + 6.8 * smooth(137, 117, x) + 5.6 * smooth(2, 11, y + 39.5 - 0.10 * (168 - x)) + 4.4 * smooth(-5, -12, y + 39.5)
    return f + 0.9 * noise(x / 4.6, y / 4.6, 111) + 0.35 * noise(x / 1.7, y / 1.7, 112)


def _cave(x, y, z):
    """Metres inside the cave's empty space (negative in rock)."""
    t = np.clip((172 - x) / 60, -0.2, 1.1)
    yc = -39 + 5.0 * smooth(0.45, 1.0, t) + 0.8 * np.sin(x / 7)
    w = 12.6 + 4.0 * smooth(0.22, 0.10, t) - 2.6 * smooth(0.55, 1.0, t)
    top = 15.4 + 4.5 * smooth(0.22, 0.10, t) - 4.6 * smooth(0.45, 1.0, t) + 1.2 * noise(x / 9, y / 9, 113)
    q = (np.abs((y - yc) / w) ** 2.3 + np.abs(np.maximum(z, 0) / top) ** 2.3) ** (1 / 2.3)
    d = (1 - q) * np.minimum(w, top) * 0.9
    d = np.minimum(d, (x - CAVE_W - 0.3 * np.abs(y - yc)) * 0.8)
    d = d + 1.4 * noise3(x / 6.5, y / 6.5, z / 5.0, 114) + 0.5 * noise3(x / 2.4, y / 2.4, z / 2.4, 115) - 0.55 * _relief(x, y, z * 1.0, 1.0)
    return np.minimum(d, z - cave_floor(x, y))


def _solid(x, y, z, H, tilt, bold, cave):
    """Signed distance to the skin, positive in the air, in metres, clipped to +-3."""
    d = (z - H) * tilt
    out = np.clip(d, -3, 3)
    near = np.abs(d) < 8.5 * np.clip(bold, 0.12, 1)
    if near.any():
        out[near] = np.clip(d[near] - _relief(x[near], y[near], z[near], bold[near]), -3, 3)
    if cave:
        m = (z < 24) & (x > CAVE_W - 6) & (x < CAVE_E) & (np.abs(y + 38) < 26)
        out[m] = np.maximum(out[m], np.clip(_cave(x[m], y[m], z[m]), -3, 3))
    return out


def _mesh_box(x0, x1, y0, y1, v, floor=-4.0, cave=False):
    """Mesh the field in a box at voxel size v. Returns points and triangles."""
    import openvdb as vdb
    top = island()[0]
    grid = vdb.FloatGrid(3.0)
    tile = 48
    nx, ny = int(round((x1 - x0) / v)), int(round((y1 - y0) / v))
    jobs = [(i, j) for i in range(0, nx, tile) for j in range(0, ny, tile)]

    def work(job):
        i, j = job
        xs, ys = x0 + v * np.arange(i, min(i + tile, nx)), y0 + v * np.arange(j, min(j + tile, ny))
        X, Y = np.meshgrid(xs, ys, indexing="ij")
        H = top(X, Y)
        if H.max() < floor - 6:
            return None
        e = 2.2
        slope = np.hypot(top(X + e, Y) - top(X - e, Y), top(X, Y + e) - top(X, Y - e)) / (2 * e)
        bold = smooth(0.42, 1.0, slope + 0.12 * noise(X / 6, Y / 6, 89)) * smooth(-6, -1, H)
        # No nose of rock pokes through the masonry of the overlook.
        bold = bold * np.where(Y < -222, smooth(28, 36, np.hypot(X - core.OVERLOOK[0], Y - core.OVERLOOK[1])), 1)
        bold = bold * smooth(161.5, 166, np.maximum(np.abs(X), np.abs(Y)))        # nothing may lift the walls' footing
        tilt = 1 / np.sqrt(1 + np.minimum(slope, 3.2) ** 2)
        lo = max(H.min() - 14, floor - 2) if not (cave and x0 + v * i > 90) else floor - 2
        zs = np.arange(np.floor(lo / v), np.ceil((H.max() + 10) / v) + 1)
        full = lambda a: np.broadcast_to(a[..., None], a.shape + (len(zs),))
        Z = np.broadcast_to(zs * v, X.shape + (len(zs),))
        f = _solid(full(X), full(Y), Z, full(H), full(tilt), full(bold), cave)
        return (i, j, int(zs[0])), np.ascontiguousarray(f, np.float32)
    with ThreadPoolExecutor(8) as pool:
        for q in pool.map(work, jobs):
            if q:
                grid.copyFromArray(q[1], q[0], 0.0)
    p, t, q = grid.convertToPolygons(0.0, 0.0)
    p = p * v + np.array([x0, y0, 0.0])
    q = q.astype(np.int64)
    tri = np.concatenate([t.astype(np.int64).reshape(-1, 3), q[:, [0, 1, 2]], q[:, [0, 2, 3]]])
    return p, tri


HERO = [(-164.0, 164.0, -262.0, -150.0, 0.62, False), (92.0, 236.0, -100.0, 26.0, 0.62, True)]


def _keep(p, tri, test):
    """Drop triangles whose centre fails the test, then unused points."""
    c = p[tri].mean(1)
    tri = tri[test(c[:, 0], c[:, 1], c[:, 2])]
    used, inv = np.unique(tri, return_inverse=True)
    return p[used], inv.reshape(-1, 3)


def _whole(p, tri, least=400):
    """Drop loose crumbs that the relief has cut free of the island."""
    label = np.arange(len(p))
    while True:
        low = label[tri].min(1)
        new = label.copy()
        np.minimum.at(new, tri.ravel(), np.repeat(low, 3))
        new = new[new]
        if (new == label).all():
            break
        label = new
    keep = np.bincount(label[tri[:, 0]], minlength=len(p))[label[tri[:, 0]]] > least
    used, inv = np.unique(tri[keep], return_inverse=True)
    return p[used], inv.reshape(-1, 3)


def _bake_skin():
    inside = lambda b, x, y, m: (x > b[0] + m) & (x < b[1] - m) & (y > b[2] + m) & (y < b[3] - m)
    court = lambda x, y: np.maximum(np.abs(x), np.abs(y))
    p, t = _mesh_box(-500.0, 640.0, -440.0, 540.0, 1.35)
    parts = [_keep(p, t, lambda x, y, z: (z > -3.4) & (court(x, y) > 153) & ~np.any([inside(b, x, y, 2.0) for b in HERO], 0))]
    for b in HERO:
        p, t = _mesh_box(*b[:5], cave=b[5])
        parts.append(_keep(p, t, lambda x, y, z: (z > -5.2 if b[5] else z > -3.4) & inside(b, x, y, 0.6) & ((court(x, y) > 153) | (z < 34))))
    out = []
    for p, t in parts:
        p, t = _whole(p, t)
        out += [p.astype(np.float32), t.astype(np.int32), _cavity(p, t).astype(np.float32)]
    print("LAND skin triangles", sum(len(q) for q in out[1::3]), flush=True)
    return out


def _cavity(p, t):
    """How deep each point sits between its neighbours, metres: open edges negative, cracks positive. Fine plus broad."""
    n = np.zeros(p.shape)
    f = np.cross(p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]]).astype(float)
    for k in range(3):
        for a in range(3):
            n[:, a] += np.bincount(t[:, k], f[:, a], len(p))
    n /= np.linalg.norm(n, axis=1, keepdims=True) + 1e-9
    n = n if np.median(n[:, 2]) > 0 else -n
    e = np.concatenate([t[:, [0, 1]], t[:, [1, 2]], t[:, [2, 0]]])
    share = np.bincount(e[:, 0], minlength=len(p)) + 1e-9
    mean = lambda q: np.stack([np.bincount(e[:, 0], q[e[:, 1], a], len(p)) / share for a in range(3)], 1)
    q, out = p.astype(float), 0.0
    for step in range(9):
        q = mean(q)
        if step in (0, 2, 8):
            out = out + np.einsum("ij,ij->i", q - p, n)
    return out


_SKINNING = [noise3, _joints, bed, _relief, cave_floor, _cave, _solid, _mesh_box, _keep, _whole, _cavity, _bake_skin]


def skin():
    """The meshed rock: [(points, triangles), ...] for the island, the south crag and the sea gate."""
    a = _cached("skin", _bake_skin, _SHAPING[:9] + _SKINNING)
    return list(zip(a[::3], a[1::3]))


def cavities():
    skin()
    return _bank["skin"][2::3]


def skin_flipped():
    """True if the mesher winds triangles so that their cross products point into the rock."""
    p, t = skin()[ISLAND]
    q = t[:: max(len(t) // 4000, 1)]
    n = np.cross(p[q[:, 1]] - p[q[:, 0]], p[q[:, 2]] - p[q[:, 0]])
    return bool(np.median(n[:, 2]) < 0)


_bvh = {}
ISLAND, CRAG, GATE = 0, 1, 2


def rays(part):
    """BVH of one part of the skin, for planting things on cliffs and hanging them from the cave roof."""
    if part not in _bvh:
        from mathutils.bvhtree import BVHTree
        p, t = skin()[part]
        _bvh[part] = BVHTree.FromPolygons(p.tolist(), t.tolist(), all_triangles=True)
    return _bvh[part]


def hit(origin, direction, far=200.0, parts=(ISLAND, CRAG, GATE)):
    """Nearest skin along a ray: (point, normal) or None."""
    best = None
    for tree in map(rays, parts):
        q = tree.ray_cast(origin, direction, far)
        if q[0] is not None and (best is None or q[3] < best[2]):
            best = (q[0], q[1], q[3])
    return best[:2] if best else None


def scatter(name, *args, **kw):
    """core.scatter, finishing the job where Blender 5.3 no longer takes modifier inputs as mod[key]."""
    import bpy
    try:
        return core.scatter(name, *args, **kw)
    except TypeError:
        o = bpy.data.objects[name]
        mod = o.modifiers["scatter"]
        key = next(q.identifier for q in mod.node_group.interface.items_tree if q.name == "Source")
        getattr(mod.properties.inputs, key).value = bpy.data.collections[f"{name}.src"]
        return o


def _bake_waterline():
    """Metres from every point of the sea to the nearest rock at the waterline (negative on land), 1 m grid."""
    top = island()[0]
    xs, ys = np.arange(-500, 640.5, 1.0), np.arange(-440, 540.5, 1.0)
    X, Y = np.meshgrid(xs, ys)
    H, e = top(X, Y), 2.2
    slope = np.hypot(top(X + e, Y) - top(X - e, Y), top(X, Y + e) - top(X, Y - e)) / (2 * e)
    bold = smooth(0.42, 1.0, slope + 0.12 * noise(X / 6, Y / 6, 89)) * smooth(-6, -1, H)
    land = _solid(X, Y, np.full(X.shape, 0.2), H, 1 / np.sqrt(1 + np.minimum(slope, 3.2) ** 2), bold, True) < 0
    for x, y, z, r, _, _ in rocks():
        r = r * np.sqrt(max(1 - (z / (0.65 * r)) ** 2, 0)) * 0.85
        if r > 0.6:
            i, j, k = int(round(x + 500)), int(round(y + 440)), int(r) + 1
            w = slice(max(j - k, 0), j + k + 1), slice(max(i - k, 0), i + k + 1)
            land[w] |= np.hypot(X[w] - x, Y[w] - y) < r
    for name, x, y, turn, size in STACKS:
        rx, ry = {"sentinel": (9.5, 5.8), "dipping_bluff": (18, 7.5), "dragon_gate": (21, 7)}[name]
        a = np.radians(turn)
        u, v = (X - x) * np.cos(a) + (Y - y) * np.sin(a), -(X - x) * np.sin(a) + (Y - y) * np.cos(a)
        hit = np.hypot(u / rx, v / ry) < size
        if name == "dragon_gate":                              # the sea runs through under the arch
            hit &= np.abs(u - 0.75 * size) > 9.7 * size
        land |= hit

    def far(mask):                                             # distance to the mask by jump flooding
        near = np.where(mask, np.arange(mask.size).reshape(mask.shape), -1)
        c = mask.shape[1]
        d = np.where(mask, 0.0, 1e9)
        for step in (128, 64, 32, 16, 8, 4, 2, 1, 1):
            for j in (-step, 0, step):
                for i in (-step, 0, step):
                    if i or j:
                        q = np.roll(near, (j, i), (0, 1))
                        t = np.where(q < 0, 1e9, np.hypot(X - xs[q % c], Y - ys[q // c]))
                        near, d = np.where(t < d, q, near), np.minimum(t, d)
        return d
    return [np.clip(far(land) - far(~land), -200, 200).astype(np.float32)]


def waterline():
    a = _cached("waterline", _bake_waterline, _SHAPING[:9] + _SKINNING[:7] + [rocks, _bake_waterline])
    return Grid(-500, -440, 1.0, a[0], 200.0)


# ---- Building ------------------------------------------------------------------------------------------------------
def _object(name, p, faces, mat, attrs=None, corners=3):
    import bpy
    import materials
    me = bpy.data.meshes.new(name)
    me.vertices.add(len(p)); me.vertices.foreach_set("co", np.ascontiguousarray(p, np.float32).ravel())
    me.loops.add(faces.size); me.loops.foreach_set("vertex_index", faces.astype(np.int32).ravel())
    me.polygons.add(len(faces))
    me.polygons.foreach_set("loop_start", np.arange(0, faces.size, corners, dtype=np.int32))
    me.polygons.foreach_set("use_smooth", np.ones(len(faces), bool))
    for k, v in (attrs or {}).items():
        me.attributes.new(k, "FLOAT", "POINT").data.foreach_set("value", np.ascontiguousarray(v, np.float32))
    me.materials.append(materials.get(mat))
    me.update(); me.validate()
    o = bpy.data.objects.new(name, me)
    core.collection("terrain").objects.link(o)
    return o


def _quads(r, c):
    i = (np.arange(r - 1)[:, None] * c + np.arange(c - 1)[None]).ravel()
    return np.stack([i, i + 1, i + c + 1, i + c], 1)


def marks(x, y):
    """Things the ground shader needs to know: nearness to a path, share of field, sand and spray."""
    d = np.full(np.shape(x), 8.0)
    for k, p in enumerate([ROAD] + LANES):
        near = (x > p[:, 0].min() - 25) & (x < p[:, 0].max() + 25) & (y > p[:, 1].min() - 25) & (y < p[:, 1].max() + 25)
        if np.any(near):
            q = _line(x[near], y[near], np.c_[p, p[:, 0] * 0])[0] + (0.0 if k == 0 else 0.7)
            d[near] = np.minimum(d[near], q)
    n = 0.22 * fbm(x / 28, y / 28, 3, 121)
    field = smooth(0.12, 0.32, core._blob(x, y, -74, 262, 118, 46, -4) + n) + smooth(0.15, 0.4, core._blob(x, y, 52, 236, 72, 34, 10) + n) + smooth(0.2, 0.4, core._blob(x, y, -86, 366, 74, 40) + n)
    sand = np.zeros(np.shape(x))
    for bx, by, r in BEACHES:
        sand = np.maximum(sand, smooth(r * 1.4, r * 0.8, np.hypot(x - bx, y - by)))
    fall = np.exp(-(((x - FALL_X) / 17) ** 2 + ((y + 178) / 20) ** 2) ** 1.5)
    for fx, fy, r in EAST_FALLS:
        fall = np.maximum(fall, np.exp(-((x - fx) ** 2 + (y - fy) ** 2) / (r * 2.2) ** 2))
    fall = np.maximum(fall, 0.25 * ((x > 100) & (x < 172) & (np.abs(y + 38) < 24)))
    return dict(path=8 - d, field=np.clip(field, 0, 1), sand=sand, spray=fall)


EAST_FALLS = [(169.0, -4.2, 3.6), (168.0, -10.6, 2.2)]             # the thinner double fall beside the sea gate


def boulder(seed, detail=3):
    """An angular block: a ball cut by random planes, then roughened."""
    import bpy
    import bmesh
    rng = np.random.default_rng(seed)
    bm = bmesh.new()
    bmesh.ops.create_icosphere(bm, subdivisions=detail, radius=1.0)
    v = np.array([q.co[:] for q in bm.verts])
    cut = rng.normal(size=(13, 3))
    cut /= np.linalg.norm(cut, axis=1, keepdims=True)
    reach = rng.uniform(0.62, 1.0, 13)
    d = np.min(reach / np.maximum(v @ cut.T, 0.05), axis=1).clip(0.3, 1.25)
    d = d + 0.05 * noise3(*(v * 3 + seed).T, 5) + 0.025 * noise3(*(v * 8 + seed).T, 6)
    v = v * d[:, None] * np.array([1.0, rng.uniform(0.7, 0.95), rng.uniform(0.55, 0.8)])
    for q, c in zip(bm.verts, v):
        q.co = c
    me = bpy.data.meshes.new(f"boulder.{seed}")
    bm.to_mesh(me)
    bm.free()
    me.polygons.foreach_set("use_smooth", np.ones(len(me.polygons), bool))
    import materials
    me.materials.append(materials.get("rock"))
    return me


# Sea stacks and arches from the coast kit: (kit, x, y, turn in degrees, size).
STACKS = [("sentinel", 398, -66, 20, 1.15), ("sentinel", 436, -30, 140, 0.72), ("dipping_bluff", 474, -92, 35, 1.0), ("dragon_gate", 392, 196, 60, 1.25),
          ("sentinel", 352, 214, 200, 0.8), ("sentinel", -318, -96, 80, 1.3), ("sentinel", -300, -122, 250, 0.7), ("dragon_gate", -376, -190, 105, 1.15),
          ("dipping_bluff", -404, 40, 80, 0.9), ("sentinel", -190, -392, 10, 1.0), ("sentinel", -214, -414, 130, 0.55), ("dipping_bluff", 236, -330, 160, 0.75),
          ("sentinel", 140, 372, 60, 0.75), ("sentinel", 470, -300, 300, 1.05), ("sentinel", 452, -322, 30, 0.6)]


def rocks():
    """Loose rock: x, y, z, size, turn, variant. Talus under the cliffs, reefs off the points, erratics inland."""
    if "rocks" in _bank:
        return _bank["rocks"]
    rng = np.random.default_rng(31)
    g, shore = island()
    a = g.a[::2, ::2]
    high = a.copy()
    for _ in range(5):                                         # highest ground within ten metres
        high = np.maximum.reduce([high] + [np.roll(high, s, ax) for s in (1, -1) for ax in (0, 1)])
    high = Grid(g.x0, g.y0, 2.0, high)
    n = 260000
    x, y = rng.uniform(-470, 600, n), rng.uniform(-420, 440, n)
    h, d = g(x, y), shore(x, y)
    clump = 0.5 + 0.5 * fbm(x / 26, y / 26, 3, 131)
    under = smooth(9, 26, high(x, y) - h) * smooth(-7, -1, h) * smooth(13, 5, h) * clump ** 2 * 0.95
    reef = smooth(-34, -8, d) * smooth(2, -3, d) * smooth(0.55, 0.75, clump) * 0.30
    inland = 0.012 * smooth(0.6, 0.8, clump) * (h > 6) * smooth(0.75, 0.9, normal_z(x, y))
    size = 0.55 * rng.pareto(2.1, n).clip(0, 9) + rng.uniform(0.45, 0.9, n)
    size = np.where(rng.random(n) < reef / (under + reef + 1e-6), size * 1.5 + 0.8, size).clip(0.4, 6.5)
    ok = rng.random(n) < (under + reef + inland)
    ok &= np.maximum(np.abs(x), np.abs(y)) > 166
    ok &= ~((np.abs(x) < 64) & (y < -194))                     # harbour and quay
    ok &= ~((x > 160) & (x < 330) & (np.abs(y + 38) < 15))     # boats use the sea gate
    ok &= _line(x, y, STAIR)[0] > 8 + size
    ok &= np.hypot(x - core.OVERLOOK[0], y - core.OVERLOOK[1]) > 24
    for p in [ROAD] + LANES:
        ok &= _line(x, y, np.c_[p, p[:, 0] * 0])[0] > 3 + size
    x, y, h, size = (q[ok] for q in (x, y, h, size))
    # Off the reefs the blocks stand on the bed; lift the deep ones so that their backs break the surface.
    z = np.where(h < -0.4 * size, rng.uniform(-0.55, 0.05, len(x)) * size, h + 0.12 * size)
    # Wet blocks inside the cave and round the pool.
    cx, cy = rng.uniform(114, 166, 130), rng.uniform(-54, -23, 130)
    side = np.abs(cy + 39.5) > 7.5 - 6 * (cx < 124)
    cx, cy = cx[side], cy[side]
    cs = rng.uniform(0.4, 1.0, len(cx)) ** 2 * 2.3
    out = np.stack([np.r_[x, cx], np.r_[y, cy], np.r_[z, np.maximum(cave_floor(cx, cy), -0.3) + 0.1 * cs], np.r_[size, cs],
                    rng.uniform(0, 6.28, len(x) + len(cx)), rng.integers(0, 10, len(x) + len(cx))], 1)
    # A nest of boulders where each thin fall breaks out of the east cliff.
    spring = [(170.4 + 0.5 * (k == 2), y + (k - 2) * 0.50 * w, 41.6 - 5 * j + (-0.6, 0.9, 2.2, 1.0, -0.8)[k], (2.4, 1.7, 2.7, 1.8, 2.2)[k], 1.3 * k + j, (3 * k + j) % 10)
              for j, (_, y, w) in enumerate(EAST_FALLS) for k in range(5)]
    out = np.concatenate([out, np.array(spring, float)])
    _bank["rocks"] = out
    return out


def _stacks():
    """Kit rocks dressed in this island's stone, sunk a little differently each time."""
    import materials
    names = sorted({q[0] for q in STACKS})
    src = []
    for k in names:
        me = core.kit(f"iso/{k}_lod1").copy()
        me.materials.clear()
        me.materials.append(materials.get("rock"))
        me.polygons.foreach_set("material_index", np.zeros(len(me.polygons), np.int32))
        me.polygons.foreach_set("use_smooth", np.ones(len(me.polygons), bool))
        src.append(me)
    a = np.array([(x, y, -1.2 * s, np.radians(t), s, names.index(k)) for k, x, y, t, s in STACKS])
    scatter("sea_stacks", src, a[:, :3], a[:, 3], np.c_[a[:, 4], a[:, 4], a[:, 4] * 1.15], a[:, 5].astype(int), coll="terrain")


def _far_islands():
    """Faint shapes on the horizon, so that the open sea has a depth."""
    for k, (cx, cy, rx, ry, top) in enumerate([(4300, 1700, 900, 420, 120), (5200, -1000, 560, 300, 75), (-1000, -5200, 1100, 460, 140)]):
        t = np.linspace(-1.15, 1.15, 90)
        U, V = np.meshgrid(t, t)
        x, y = cx + rx * U, cy + ry * V
        b = 1 - np.hypot(U, V) + 0.22 * fbm(U * 2.2 + k, V * 2.2, 4, 140 + k)
        h = -20 + (top * (0.35 + 0.95 * ridged(U * 1.9 + 3 * k, V * 1.9, 5, 150 + k)) + 20) * smooth(-0.02, 0.75, b)
        _object(f"far_island.{k}", np.stack([x, y, h], -1).reshape(-1, 3), _quads(90, 90), "range", None, 4)


def _cave_glow():
    """Daylight thrown back into the cave by the bright lagoon, stronger than two or three bounces can carry it."""
    import bpy
    for k, (x, y, z, w, d, turn, power, color) in enumerate([(160.0, -39.0, 9.0, 20, 11, 90, 3000, (1.0, 0.93, 0.80)), (140.0, -40.0, 0.6, 16, 12, 180, 700, (0.55, 0.95, 0.95))]):
        q = bpy.data.lights.new(f"cave_glow.{k}", "AREA")
        q.shape, q.size, q.size_y, q.energy, q.color = "RECTANGLE", w, d, power, color
        o = bpy.data.objects.new(q.name, q)
        o.location = (x, y, z)
        o.rotation_euler = (np.radians(90), 0, np.radians(90)) if turn == 90 else (np.radians(180), 0, 0)
        o.visible_camera = o.visible_glossy = False
        core.collection("terrain").objects.link(o)


def build(draft=False):
    for k, (p, t) in enumerate(skin()):
        t = t[:, ::-1] if skin_flipped() else t
        _object(("island", "south_crag", "sea_gate")[k], p, t, "rock",
                dict(marks(p[:, 0].astype(float), p[:, 1].astype(float)), cavity=cavities()[k]))
    # The court under the buildings only needs a coarse sheet.
    xs = np.arange(-160, 161, 4.0)
    X, Y = np.meshgrid(xs, xs)
    _object("court", np.stack([X, Y, height(X, Y)], -1).reshape(-1, 3), _quads(len(xs), len(xs)), "rock", None, 4)
    q = rocks()
    q = q[q[:, 3] > 1.1] if draft else q
    rng = np.random.default_rng(5)
    scatter("boulders", [boulder(k) for k in range(10)], q[:, :3], q[:, 4], q[:, 3], q[:, 5].astype(int), rng.uniform(-0.5, 0.5, len(q)),
                 rng.uniform(-0.5, 0.5, len(q)), coll="terrain")
    _stacks()
    _far_islands()
    _cave_glow()
    print("LAND boulders", len(q), flush=True)
    g = mainland()
    a, flow = g[0].a[::2, ::2] if draft else g[0].a, g[1].a[::2, ::2] if draft else g[1].a
    s = MS * 2 if draft else MS
    X, Y = np.meshgrid(MX + s * np.arange(a.shape[1]), MY + s * np.arange(a.shape[0]))
    f = _quads(*a.shape)
    # Leave out the sea bed and the far side of the range, which no camera near the island can see.
    f = f[(a.ravel()[f].max(1) > -4) & (X.ravel()[f[:, 0]] > -3300) & (Y.ravel()[f[:, 0]] < 2900)]
    _object("mainland", np.stack([X, Y, a], -1).reshape(-1, 3), f, "range", {"flow": flow.ravel()}, 4)


# ---- Rock, soil, grass, sand, snow ---------------------------------------------------------------------------------
def _add(n, a, b, k=1.0):
    return n.math("MULTIPLY_ADD", b, k, a)


def _stone(n, scale=1.0, banding=1.0):
    """Bedded, jointed, lichen-spotted stone. Returns (colour, bump height, cracks)."""
    dip = n.new("ShaderNodeVectorMath", operation="DOT_PRODUCT")
    n.put(dip.inputs[0], n.pos)
    dip.inputs[1].default_value = (0.13, -0.10, 1.0)
    z = _add(n, dip.outputs["Value"], n.noise(0.03 * scale, 3), 5.0 / scale)
    beds = n.new("ShaderNodeCombineXYZ")
    n.put(beds.inputs[2], z)
    n.put(beds.inputs[0], n.math("MULTIPLY", n.noise(0.02 * scale, 2), 3.0))
    strata = n.noise(0.42 * scale, 4, 0.75, beds.outputs[0])
    blotch = n.noise(0.055 * scale, 5, 0.62, warp=0.6)
    grain = n.noise(0.9 * scale, 6, 0.68)
    c = n.mix(n.ramp(strata, 0.38, 0.60, 0.5 - 0.5 * banding, 0.5 + 0.5 * banding), (0.300, 0.246, 0.190), (0.112, 0.098, 0.088))
    c = n.mix(n.ramp(blotch, 0.42, 0.72, 0, 0.75), c, (0.325, 0.262, 0.190))
    c = n.mix(n.ramp(grain, 0.36, 0.74, 0.0, 0.55), c, (0.090, 0.082, 0.076))
    # Two sets of joints, stretched along the beds.
    cracks = None
    for s, w in ((0.13, 0.035), (0.42, 0.06)):
        v = n.new("ShaderNodeTexVoronoi", feature="DISTANCE_TO_EDGE")
        warp = n.new("ShaderNodeVectorMath", operation="ADD")
        n.put(warp.inputs[0], n.scaled(s * scale, s * scale, s * 1.5 * scale))
        t = n.new("ShaderNodeTexNoise")
        n.put(t.inputs["Vector"], n.pos)
        t.inputs["Scale"].default_value = s * 1.3 * scale
        t.inputs["Detail"].default_value = 7
        t.inputs["Roughness"].default_value = 0.62
        k = n.new("ShaderNodeVectorMath", operation="SCALE")
        n.put(k.inputs[0], t.outputs["Color"])
        k.inputs["Scale"].default_value = 2.2
        n.put(warp.inputs[1], k.outputs[0])
        n.put(v.inputs["Vector"], warp.outputs[0])
        e = n.ramp(v.outputs["Distance"], 0.0, w, 1.0, 0.0)
        cracks = e if cracks is None else n.math("MAXIMUM", cracks, n.math("MULTIPLY", e, 0.7))
    # Only some joints are open.
    cracks = n.math("MULTIPLY", cracks, n.ramp(n.noise(0.16 * scale, 5, 0.65), 0.52, 0.68))
    c = n.mix(n.math("MULTIPLY", cracks, 0.55), c, (0.030, 0.027, 0.024))
    h = _add(n, n.math("MULTIPLY", grain, 0.8), strata, 0.9 * banding)
    return c, _add(n, h, cracks, -0.35), grain


def _facets(n, scale, tilt, warp=0.8):
    """Height of a broken surface: every cell of the stone is a flat face tilted its own way."""
    v = n.new("ShaderNodeTexVoronoi", feature="F1")
    w = n.new("ShaderNodeTexNoise")
    n.put(w.inputs["Vector"], n.pos)
    w.inputs["Scale"].default_value, w.inputs["Detail"].default_value = scale * 1.5, 4
    k, p, d, c, dot = (n.new("ShaderNodeVectorMath", operation=q) for q in ("SCALE", "ADD", "SUBTRACT", "SUBTRACT", "DOT_PRODUCT"))
    n.put(k.inputs[0], w.outputs["Color"])
    k.inputs["Scale"].default_value = warp / scale
    n.put(p.inputs[0], n.pos)
    n.put(p.inputs[1], k.outputs[0])
    n.put(v.inputs["Vector"], p.outputs[0])
    v.inputs["Scale"].default_value = scale
    n.put(d.inputs[0], p.outputs[0])
    n.put(d.inputs[1], v.outputs["Position"])
    n.put(c.inputs[0], v.outputs["Color"])
    c.inputs[1].default_value = (0.5, 0.5, 0.5)
    n.put(dot.inputs[0], d.outputs[0])
    n.put(dot.inputs[1], c.outputs[0])
    return n.math("MULTIPLY", dot.outputs["Value"], tilt)


def _rock():
    import materials
    n = materials.Nodes("rock")
    c, h, grain = _stone(n)
    cavity = _add(n, n.attr("cavity"), grain, 0.12)
    c = n.mix(n.ramp(cavity, 0.10, 0.75, 0, 0.82), c, (0.034, 0.030, 0.026))
    c = n.mix(n.ramp(cavity, -0.12, -0.80, 0, 0.34), c, (0.37, 0.305, 0.230))
    up, z = n.up(), n.height()
    path, field, sand, spray = (n.attr(k) for k in ("path", "field", "sand", "spray"))
    m1, m2, m3 = n.noise(0.045, 5, 0.6), n.noise(0.33, 5, 0.66), n.noise(2.4, 4, 0.7)
    # Lichen in warm and pale spots, moss where water lingers.
    lich = n.math("MULTIPLY", n.ramp(m2, 0.60, 0.72), n.ramp(m3, 0.45, 0.62))
    c = n.mix(n.math("MULTIPLY", lich, 0.55), c, n.mix(n.ramp(m1, 0.45, 0.55), (0.36, 0.27, 0.085), (0.37, 0.37, 0.31)))
    ledge = _add(n, _add(n, up, m2, 0.55), m1, 0.35)
    moss = n.math("MULTIPLY", n.ramp(_add(n, ledge, spray, 0.55), 0.92, 1.22), n.ramp(z, 3.0, 9.0))
    c = n.mix(n.math("MULTIPLY", moss, 0.85), c, n.mix(m3, (0.050, 0.080, 0.016), (0.105, 0.125, 0.030)))
    # Soil, then grass, on whatever is flat enough; the noise keeps the border ragged.
    lie = _add(n, _add(n, up, m2, 0.30), m3, 0.10)
    soil, turf = n.ramp(lie, 0.86, 0.93), n.ramp(_add(n, lie, m1, 0.10), 0.95, 1.05)
    earth = n.mix(m3, (0.150, 0.098, 0.055), (0.235, 0.165, 0.098))
    grass = n.mix(n.ramp(m1, 0.36, 0.64), (0.050, 0.092, 0.018), (0.135, 0.155, 0.040))
    grass = n.mix(n.ramp(m2, 0.40, 0.72, 0, 0.75), grass, (0.185, 0.170, 0.062))
    grass = n.mix(n.ramp(m3, 0.35, 0.75, 0, 0.6), grass, (0.030, 0.055, 0.012))
    # Fields: strips of barley, greens, fallow and flowering buckwheat between balks.
    rot = n.new("ShaderNodeVectorRotate", rotation_type="Z_AXIS")
    n.put(rot.inputs["Vector"], n.pos)
    rot.inputs["Angle"].default_value = 0.32
    bent = n.new("ShaderNodeVectorMath", operation="ADD")
    n.put(bent.inputs[0], n.scaled(1 / 24, 1 / 46, 0, rot.outputs[0]))
    w = n.new("ShaderNodeTexNoise")
    n.put(w.inputs["Vector"], n.scaled(1, 1, 0))
    w.inputs["Scale"].default_value = 0.012
    k = n.new("ShaderNodeVectorMath", operation="SCALE")
    n.put(k.inputs[0], w.outputs["Color"])
    k.inputs["Scale"].default_value = 1.5
    n.put(bent.inputs[1], k.outputs[0])
    cells, balk = (n.new("ShaderNodeTexVoronoi", feature=q, voronoi_dimensions="2D") for q in ("F1", "DISTANCE_TO_EDGE"))
    for v in (cells, balk):
        n.put(v.inputs["Vector"], bent.outputs[0])
        v.inputs["Randomness"].default_value = 0.55
    tone = n.new("ShaderNodeSeparateColor")
    n.put(tone.inputs[0], cells.outputs["Color"])
    crop = n.new("ShaderNodeValToRGB")
    n.put(crop.inputs[0], tone.outputs[0])
    e = crop.color_ramp.elements
    crop.color_ramp.interpolation = "CONSTANT"
    for q, col in ((0.0, (0.250, 0.205, 0.070)), (0.24, (0.075, 0.125, 0.026)), (0.46, (0.205, 0.190, 0.062)), (0.62, (0.165, 0.130, 0.062)),
                   (0.76, (0.105, 0.155, 0.034)), (0.90, (0.150, 0.185, 0.070))):
        s = e.new(q) if q else e[0]
        s.color = (*col, 1)
    e.remove(e[-1])
    rows = n.new("ShaderNodeTexWave", wave_type="BANDS", bands_direction="X")
    n.put(rows.inputs["Vector"], n.scaled(1.4, 1.4, 0, rot.outputs[0]))
    rows.inputs["Distortion"].default_value = 1.2
    crops = n.mix(n.math("MULTIPLY", rows.outputs["Fac"], 0.35), crop.outputs[0], (0.055, 0.060, 0.018))
    crops = n.mix(n.ramp(balk.outputs["Distance"], 0.03, 0.075, 1, 0), crops, n.mix(m3, (0.060, 0.090, 0.022), (0.20, 0.17, 0.12)))
    grass = n.mix(n.math("MULTIPLY", field, 0.55), grass, crops)
    c = n.mix(soil, c, earth)
    c = n.mix(turf, c, grass)
    # Beaches: pale dry sand, darker where the tide leaves it, dry wrack at the top.
    beach = n.math("MULTIPLY", n.math("MULTIPLY", sand, n.ramp(_add(n, z, m2, 2.6), 3.9, 5.2, 1, 0)), n.ramp(up, 0.80, 0.90))
    pale = n.mix(m2, (0.48, 0.40, 0.285), (0.57, 0.49, 0.37))
    pale = n.mix(n.ramp(_add(n, z, m2, 0.7), 0.75, 1.25, 1, 0), pale, (0.30, 0.235, 0.150))
    c = n.mix(beach, c, pale)
    # Trodden earth on the paths.
    worn = n.ramp(_add(n, path, m3, -1.5), 4.9, 6.1)
    c = n.mix(worn, c, n.mix(m3, (0.30, 0.225, 0.145), (0.40, 0.32, 0.225)))
    # The tide line: weed-black below, bleached barnacles just above, wet sheen; and wet rock round the falls.
    tide = _add(n, z, m2, 2.2)
    rocky = n.math("SUBTRACT", 1.0, beach)
    c = n.mix(n.math("MULTIPLY", n.ramp(tide, 3.6, 4.6, 0.5, 0.0), rocky), c, (0.40, 0.375, 0.325))
    low = n.math("MULTIPLY", n.ramp(tide, 2.1, 3.1, 1, 0), rocky)
    c = n.mix(n.math("MULTIPLY", low, 0.88), c, n.mix(m3, (0.014, 0.016, 0.011), (0.040, 0.042, 0.018)))
    wet = n.math("MAXIMUM", low, n.math("MULTIPLY", n.ramp(_add(n, spray, m2, 0.35), 0.45, 0.85), n.ramp(up, 0.75, 0.9, 1, 0.2)))
    c = n.mix(n.math("MULTIPLY", wet, 0.5), c, n.mix(0.65, c, (0.010, 0.012, 0.010)))
    rough = n.math("SUBTRACT", 0.92, n.math("MULTIPLY", wet, 0.55))
    soft = n.math("MAXIMUM", n.math("MAXIMUM", turf, beach), worn)
    broken = _add(n, _facets(n, 0.26, 1.5), _facets(n, 0.85, 1.3))
    c = n.mix(n.math("MULTIPLY", n.ramp(broken, 0.05, -0.75, 0, 0.38), n.math("SUBTRACT", 1.0, n.math("MAXIMUM", turf, beach))), c, (0.045, 0.040, 0.036))
    bumps = n.bump(h, 0.40, 0.8, n.bump(broken, 1.0, 0.85))
    tuft = n.bump(_add(n, m3, m2, 0.8), 0.35, 0.7)
    mixed = n.new("ShaderNodeMix", data_type="VECTOR")
    n.put(mixed.inputs["Factor"], soft)
    n.put(mixed.inputs[4], bumps)
    n.put(mixed.inputs[5], tuft)
    return n.done(c, rough, mixed.outputs[1])


def _range():
    """The mainland: dark forest, alp meadows, scree, bare walls and snow that lies where it can."""
    import materials
    n = materials.Nodes("range")
    c, h, grain = _stone(n, 0.10, 0.30)
    c = n.mix(0.40, c, (0.225, 0.215, 0.210))
    up, z, flow = n.up(), n.height(), n.attr("flow")
    m0, m1, m2 = n.noise(0.0035, 5, 0.6), n.noise(0.016, 6, 0.65), n.noise(0.11, 5, 0.7)
    lie = _add(n, _add(n, up, m1, 0.35), m2, 0.12)
    meadow = n.mix(m1, (0.060, 0.092, 0.022), (0.165, 0.160, 0.058))
    c = n.mix(n.math("MULTIPLY", n.ramp(lie, 0.92, 1.02), n.ramp(_add(n, z, m0, 260), 420, 560, 1, 0)), c, meadow)
    woods = n.mix(n.ramp(m2, 0.35, 0.65), (0.010, 0.022, 0.009), (0.038, 0.058, 0.018))
    line = n.ramp(_add(n, _add(n, z, m0, 300), m1, 120), 380, 480, 1, 0)
    forest = n.math("MULTIPLY", n.math("MULTIPLY", n.ramp(lie, 0.80, 0.90), line), n.ramp(_add(n, _add(n, z, m0, 90), m1, 60), 95, 130))
    c = n.mix(forest, c, woods)
    # Snow: deeper with height, held by gullies (flow) and by ground that is not too steep; wind strips the crests.
    hold = _add(n, _add(n, up, m2, 0.16), n.ramp(flow, 2.4, 4.2), 0.16)
    line = _add(n, _add(n, z, m0, 230), m1, 110)
    snow = n.math("MULTIPLY", n.ramp(line, 400, 540), n.ramp(_add(n, hold, n.ramp(line, 480, 850), 0.22), 0.74, 0.85))
    c = n.mix(snow, c, n.mix(m1, (0.80, 0.85, 0.92), (0.90, 0.92, 0.95)))
    sand = n.ramp(_add(n, z, m2, 1.5), 2.2, 3.4, 1, 0)
    c = n.mix(sand, c, (0.44, 0.38, 0.28))
    b = n.bump(_add(n, h, m2, 0.5), 5.0, 0.8)
    f = n.bump(m2, 7.0, n and 1.0)
    mixed = n.new("ShaderNodeMix", data_type="VECTOR")
    n.put(mixed.inputs["Factor"], n.math("MAXIMUM", forest, n.math("MULTIPLY", snow, 0.6)))
    n.put(mixed.inputs[4], b)
    n.put(mixed.inputs[5], f)
    return n.done(c, 0.92, mixed.outputs[1])


def register():
    import materials
    materials.MAKERS.setdefault("rock", _rock)
    materials.MAKERS.setdefault("range", _range)


try:
    register()
except ImportError:            # plain Python, used for quick looks at the height field
    pass
