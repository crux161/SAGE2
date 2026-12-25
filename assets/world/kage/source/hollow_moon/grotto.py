"""The grotto of painting 4: a red pavilion on piles in a cave lake, under colossal timbers, with the stream and its two falls.

World axes: the camera stands over the origin 3.3 m above the water (z = 0) and looks along +y. The joinery comes from
pavilions.py in its own axes, turned so that x runs along U. Rock, water and shore are given in pixels of the painting
and put back into space by `spot`, so silhouettes match by construction. The light is the painter's: each group of
surfaces has its own lamp, and distance dissolves into a painted field of green air (`field`).
"""
import inspect
import math

import bpy
import numpy as np
from mathutils import Matrix, Vector

import land
import pavilions as pav
import plan
from kit import COLL, Geo, Nodes, bezier, collection, extrude, fbm, material, mesh_from, object_from, put, scatter, smooth, sweep
from land import Rock, along, broken, inside, matte, rock_object
from paint import crease, edges, grey, scan
from sdf import cached

F = np.float32
CX, HORIZON, FOCAL, EYE = 1152.0, 1120.0, 1492.0, 3.3
YAW = math.atan2(0.685, 0.729)                           # the timbers and the pavilion run this way
U, V = np.array([0.729, 0.685]), np.array([-0.685, 0.729])
CORNER = np.array([-5.9, 24.4])                          # front corner pile of the pavilion
FRAME = np.array([-18.8, 41.0])                          # t = 0 on the line of the giant columns
DECK = 3.0


def spot(px, py, y):
    """Point seen at a pixel of the painting, y metres into the picture."""
    px, py, y = np.broadcast_arrays(np.asarray(px, float), np.asarray(py, float), np.asarray(y, float))
    return np.stack([(px - CX) * y / FOCAL, y, EYE + (HORIZON - py) * y / FOCAL], -1)


def level(px, py, z=0.0):
    """Point seen at a pixel, on the horizontal plane z."""
    return spot(px, py, FOCAL * (EYE - z) / (np.asarray(py, float) - HORIZON))


# ---- Pavilion --------------------------------------------------------------------------------------------------------
RED = dict(post="grotto.red_z", beam="grotto.red_y", beam_x="grotto.red_x", plaster="grotto.plaster", tile="grotto.tile", ridge="grotto.ridge",
           horn="grotto.horn", end="grotto.tile_end", void="void", slat="grotto.slat", block="grotto.block", metal="grotto.gold", metal_dull="grotto.plaque",
           carve="grotto.red_z", floor="grotto.dull", dull="grotto.dull", band="grotto.horn")


def pavilion():
    a = pav.anchor("grotto pavilion", (*CORNER, DECK), YAW)
    ties, foot = (-1.1, -2.1), -DECK - 0.8
    pav.hall("grotto pavilion", [0, 2.35, 4.7, 9.2, 11.3, 13.4], [0, 2.25, 4.5, 8.0], (1.2, 1.2, 12.2, 6.8), RED, a, foot, porch=(2, 3, 2.9), rows=6, ends=3,
             spike=((2.55, 1.5), (3.8, 1.75), (5.0, 1.15), (7.8, 1.5), (9.35, 1.1)), crown=(6.15, 2.2), tall=(2.8, 1.9), gable=1.3, ties=ties, crest=0.30)
    pav.gallery("grotto left gallery", -21.25, -0.55, 4.6, 7.3, [-21.25, -18.6, -15.95, -13.3, -10.65, -8.0, -5.35, -2.7, -0.55], RED, a, foot, ties)
    pav.gallery("grotto right gallery", 13.95, 37.4, 2.5, 5.4, [13.95, 19.0, 22.5, 25.9, 29.4, 32.9, 36.9], RED, a, foot, ties)
    return a


# ---- Giant frame -----------------------------------------------------------------------------------------------------
COLUMNS = (-27.0, -1.0, 25.0, 59.0)                      # t of the centres; the bays are unequal, as painted
THICK = 4.2


def frame_at(t, v=0.0, z=0.0):
    return (*(FRAME + U * t + V * v), z)


def mirrored(path, axis=11.5):
    p = np.array(path, float)
    p[:, 0] = 2 * axis - p[:, 0]
    return p


def band(g, path, w, thick, mat, xf):
    """Flat band of width w along a path in the (t, z) plane."""
    p = np.asarray(path, float)
    q = bezier(p, 7) if len(p) > 2 else np.linspace(p[0], p[1], 3)
    sweep(g, np.c_[q[:, 0], np.zeros(len(q)), q[:, 1]], thick, w, mat, 12, 5.0, up=(0, 1, 0), smooth_shade=False)
    if xf is not None:
        m = np.array(xf)
        g.v[-1] = g.v[-1] @ m[:3, :3].T + m[:3, 3]


def fretwork(g, t0, t1):
    """Pierced panel of FRETWORK p4 between two columns, stretched to the bay and mirrored about its ladder."""
    f = plan.FRETWORK[next(k for k in plan.FRETWORK if k.startswith("p4"))]
    lo, hi = t0 + THICK / 2, t1 - THICK / 2
    k = (hi - lo) / 21.0                                 # the traced panel runs from t 1.0 to 22.0
    xf = Matrix.Translation((lo - 1.0 * k, 0, 0)) @ Matrix.Diagonal((k, 1, 1, 1))
    thick = 0.70
    for i, (name, path) in enumerate(f.items()):
        if name in ("lower_edge", "upper_edge", "ladder_L", "ladder_R", "rung1", "rung2", "rung3", "rung4"):
            continue
        for q in (path, mirrored(path)):
            band(g, q, 0.36, thick - 0.012 * (i % 9), "grotto.fret", xf)
    for z0, z1 in ((27.35, 27.35), (26.6, 26.6), (25.95, 25.95), (25.2, 25.2)):
        band(g, [(10.3, z0), (12.7, z1)], 0.26, thick * 0.55, "grotto.fret", xf)
    for t in (11.0, 12.0):
        band(g, [(t, 28.2), (t, 23.6)], 0.26, thick * 0.6, "grotto.fret", xf)
    low = [(1.0, 21.8), (3.4, 21.8), (4.0, 22.2), (4.9, 23.35), (5.6, 23.5)]
    top, foot = [(1.0, 28.35), (22.0, 28.35)], low + [tuple(q) for q in mirrored(low)[::-1]]
    sweep(g, np.array([xf @ Vector((t, 0, z)) for t, z in foot]), 1.0, 0.62, "grotto.fret", 12, 6.0, up=(0, 1, 0), smooth_shade=False)
    sweep(g, np.array([xf @ Vector((t, 0, z)) for t, z in top]), 1.0, 0.70, "grotto.fret", 12, 6.0, up=(0, 1, 0), smooth_shade=False)
    for t, s in ((lo, 1), (hi, -1)):                     # jamb against the column, and the stepped end below the panel
        g.box((min(t, t + s * 0.62), -0.5, 21.5), (max(t, t + s * 0.62), 0.5, 28.6), "grotto.fret")
        step = [(0, 21.6), (1.7, 21.6), (1.7, 21.2), (1.35, 21.2), (1.35, 20.75), (1.0, 20.65), (0.95, 20.2), (0.62, 20.1), (0.55, 19.6), (0.3, 19.5), (0.28, 19.0), (0, 18.9)]
        extrude(g, [(t + s * a, z) for a, z in step], 0.62, "grotto.fret", None, 0.04)


def timber(g, a, b, wide, high, mat):
    pav.strip(g, [a, b], wide, high, mat, 0.10)


# Soffit of the arch braces as (metres towards the viewer from the column's axis, z); each arch is drawn differently.
ARCHES = {-1.0: [(2.6, 20.6), (3.0, 21.6), (4.2, 23.3), (6.4, 25.4), (9.4, 27.1), (13.6, 28.6), (19, 29.6), (26, 30.0)],
          25.0: [(2.8, 22.4), (3.6, 24.4), (5.0, 26.9), (7.0, 29.2), (10.0, 31.3), (13.7, 32.8), (18.5, 33.7), (23, 33.4), (28, 32.2), (33, 29.8)]}


def timbers():
    g = Geo()
    h = THICK / 2
    for t, top in zip(COLUMNS, (75, 75, 75, 36.4)):
        pav.block(g, (t, 0, -2), (THICK, THICK, top + 2), "grotto.timber_z", 0, 0.12)
    for a, b, top in zip(COLUMNS, COLUMNS[1:], (31.9, 31.8, 34.0)):
        timber(g, (a + h - 0.05, 0, (28.7 + top) / 2), (b - h + 0.05, 0, (28.7 + top) / 2), 3.0, top - 28.7, "grotto.timber_x")
        timber(g, (a + h - 0.05, 0, 28.55), (b - h + 0.05, 0, 28.55), 2.5, 0.5, "grotto.under")
    for t, soffit in ARCHES.items():
        q = bezier(soffit, 8)
        d = np.gradient(q, axis=0)
        d /= np.linalg.norm(d, axis=1, keepdims=True)
        mid = q + np.c_[-d[:, 1], d[:, 0]] * 1.6
        sweep(g, np.c_[np.full(len(mid), t), -mid[:, 0], mid[:, 1]], 3.7, 3.2, "grotto.arch", 24, 14.0, up=(0, 0.01, 1), smooth_shade=False)
        g.at[-1][:, 1] = np.repeat(np.r_[0, np.cumsum(np.linalg.norm(np.diff(mid, axis=0), axis=1))], 24)     # metres along the arch, for the grain
        z = soffit[0][1]
        pav.block(g, (t, -h - 0.45, z - 1.1), (4.0, 1.7, 1.25), "grotto.under", 0, 0.12)
    o = put(g, "grotto timbers")
    f = Geo()
    for a, b in zip(COLUMNS, COLUMNS[1:]):
        fretwork(f, a, b)
    p = put(f, "grotto fretwork")
    s = Geo()
    a = np.linspace(-math.pi / 2, math.pi / 2, 33)
    s.lathe([(2.0 * math.cos(q), 2.0 * math.sin(q)) for q in a], "grotto.ball", 64, Matrix.Translation((COLUMNS[-1], 0, 37.8)))
    m = Matrix.Translation((*FRAME, 0)) @ Matrix.Rotation(YAW, 4, "Z")
    objs = [o, p, put(s, "grotto stone ball")]
    for q in objs:
        q.matrix_world = m
    return objs


# ---- Rock ------------------------------------------------------------------------------------------------------------
STREAM = np.array([(2092, 962, 26), (2030, 976, 30), (1960, 990, 32), (1920, 1005, 32), (1935, 1024, 31), (1990, 1040, 28), (2050, 1060, 32), (2064, 1080, 36), (2030, 1105, 24), (1960, 1122, 21), (1890, 1138, 20),
                   (1830, 1152, 24), (1795, 1163, 32)], float)      # middle and half width (across, along the canvas), pixels


def slope(py):
    """Depth of the rocky slope that carries the stream, by pixel row."""
    return np.interp(py, (700, 880, 965, 1010, 1075, 1165, 1250, 1330), (60, 49.5, 47, 44.5, 41.5, 38.6, 37.6, 37.0))


def canvas(x, y, z):
    y = np.maximum(y, F(4))
    return F(CX) + F(FOCAL) * x / y, F(HORIZON) - F(FOCAL) * (z - F(EYE)) / y, y / F(FOCAL)


def mass(rock, outline, front, deep=14.0, swell=4.0, tilt=(0.0, 0.0), extra=None):
    """Rock whose silhouette in the picture is `outline` (pixels). front: depth of its face, a number or f(px, py);
    tilt changes it per pixel right and down of the middle; the face rounds back over `swell` metres at the rim."""
    p = np.asarray(outline, float)
    mid = p.mean(0)
    base = front if callable(front) else lambda u, v: F(front) + F(tilt[0]) * (u - F(mid[0])) + F(tilt[1]) * (v - F(mid[1]))

    def f(x, y, z):
        u, v, m = canvas(x, y, z)
        s = inside(u, v, p) * m
        q = 1 - np.clip(s / F(swell), 0, 1)
        face = base(u, v) + F(swell) * (1 - np.sqrt(np.clip(1 - q * q, 0, 1)))
        if extra is not None:
            face = face + extra(u, v)
        return np.maximum(np.maximum(-s, (face - y) * F(0.75)), y - face - F(deep))
    u, v = np.meshgrid(np.linspace(p[:, 0].min(), p[:, 0].max(), 9), np.linspace(p[:, 1].min(), p[:, 1].max(), 9))
    d = np.asarray(base(u.astype(F), v.astype(F)), float)
    lo, hi = d.min() - 1.5, d.max() + deep + swell
    q = np.concatenate([spot(p[:, 0], p[:, 1], y) for y in (lo, hi)])
    rock.add(f, np.r_[q[:, 0].min(), lo, q[:, 2].min()] - 0.5, np.r_[q[:, 0].max(), hi, q[:, 2].max()] + 0.5)


def boulder(rock, px, py, rx, ry, y, seed, depth=0.9, tilt=0.0):
    """Round-headed block with half sizes rx, ry in pixels round (px, py), cut by a few flat planes."""
    rng = np.random.default_rng(seed)
    c, m = spot(px, py, y), y / FOCAL
    r = np.array([rx * m, (rx + ry) / 2 * m * depth, ry * m])
    a = rng.normal(size=(14, 3))
    a = a / np.linalg.norm(a, axis=1, keepdims=True)
    cut = rng.uniform(0.58, 0.88, 14)
    ct, st = F(math.cos(tilt)), F(math.sin(tilt))

    def f(x, y, z):
        u, v, w = x - F(c[0]), (y - F(c[1])) / F(r[1]), z - F(c[2])
        u, w = (u * ct + w * st) / F(r[0]), (w * ct - u * st) / F(r[2])
        d = np.sqrt(u * u + v * v + w * w) - F(1)
        for n, k in zip(a, cut):
            d = np.maximum(d, u * F(n[0]) + v * F(n[1]) + w * F(n[2]) - F(k))
        return d * F(r.min() * 0.9)
    rock.add(f, c - r.max() * 1.05, c + r.max() * 1.05)


def pile(rock, outline, n, size, depth, seed, flat=0.75):
    """Fill an outline with overlapping boulders, the larger ones low; size = half widths in pixels at top and bottom."""
    rng, p = np.random.default_rng(seed), np.asarray(outline, float)
    lo, hi = p.min(0), p.max(0)
    done = []
    for _ in range(n * 60):
        q = rng.uniform(lo, hi)
        t = (q[1] - lo[1]) / (hi[1] - lo[1])
        r = (size[0] + (size[1] - size[0]) * t) * rng.uniform(0.75, 1.25)
        if inside(q[0], q[1], p) < r * 0.55 or any(math.hypot(q[0] - a, (q[1] - b) * 1.25) < (r + c) * 0.62 for a, b, c in done):
            continue
        done.append((*q, r))
        boulder(rock, *q, r, r * flat, depth(*q) if callable(depth) else depth, seed * 100 + len(done), 0.95, rng.uniform(-0.35, 0.35))
        if len(done) == n:
            break


def relief(k, seed, bold, tall=1.4):
    def f(x, y, z):
        d, tone, hollow = broken(x, y, z, k, seed, tall)
        return d * F(bold), tone, hollow
    return f


# Outlines, pixels of the painting.
OVERHANG = [(1700, -160), (1735, 45), (1790, 85), (1812, 130), (1825, 170), (1850, 205), (1885, 228), (1915, 222), (1945, 232), (1968, 250), (1980, 290), (1995, 325), (2010, 370), (2040, 405), (2065, 428),
            (2110, 442), (2140, 402), (2165, 402), (2190, 430), (2200, 465), (2213, 500), (2215, 550), (2200, 595), (2190, 640), (2150, 662), (2128, 700), (2134, 800), (2138, 1000), (2500, 1020), (2500, -160)]
SHOULDER = [(1955, 748), (1990, 722), (2000, 690), (2020, 672), (2055, 660), (2095, 668), (2150, 676), (2160, 990), (1890, 990), (1900, 820)]
PEAK = [(1740, 1040), (1745, 950), (1770, 880), (1798, 820), (1830, 750), (1838, 715), (1870, 692), (1905, 685), (1932, 712), (1957, 748), (1985, 830), (1985, 990), (1850, 1040)]
SLOPE = [(1610, 1258), (1625, 1225), (1655, 1196), (1690, 1145), (1712, 1108), (1748, 1092), (1792, 1078), (1802, 1040), (1818, 1008), (1862, 994), (1900, 980), (1960, 962), (2060, 952), (2130, 950), (2200, 908), (2290, 880), (2480, 830),
         (2480, 1420), (2200, 1360), (2060, 1275), (1960, 1262), (1880, 1262), (1830, 1252), (1700, 1256)]
SPUR = [(1900, 720), (1930, 640), (1948, 565), (1955, 500), (1975, 460), (2005, 440), (2010, 385), (2035, 395), (2050, 450), (2062, 500), (2048, 560), (2010, 620), (1995, 680), (1990, 760), (1900, 780)]
STACK = [(1655, 1010), (1660, 560), (1690, 527), (1722, 530), (1738, 560), (1758, 600), (1786, 650), (1800, 700), (1822, 750), (1845, 820), (1850, 1010)]
FOOT = [(1420, 1215), (1440, 1010), (1470, 960), (1530, 925), (1590, 905), (1625, 930), (1660, 895), (1735, 880), (1765, 930), (1800, 1000), (1830, 1215)]
BEHIND = [(1000, 1215), (1000, 905), (1130, 900), (1218, 905), (1240, 870), (1275, 860), (1318, 868), (1342, 838), (1385, 815), (1400, 792), (1425, 786), (1442, 806), (1460, 770), (1472, 722), (1500, 703), (1535, 735), (1560, 900), (1600, 1050), (1600, 1215)]
LEFT = [(-260, 1215), (-260, 700), (-60, 690), (50, 685), (95, 700), (118, 742), (145, 742), (175, 715), (232, 713), (252, 747), (285, 790), (305, 830), (340, 860), (440, 830), (520, 812), (545, 813), (565, 848), (590, 840), (625, 872), (700, 905),
        (1010, 930), (1010, 1215)]
CLIFF = [(-300, 760), (-300, -160), (340, -160), (345, 380), (322, 470), (290, 500), (262, 562), (225, 580), (207, 640), (196, 720), (120, 760)]
CEILING = [(560, -160), (560, 230), (700, 262), (745, 235), (775, 186), (820, 148), (872, 132), (916, 150), (946, 198), (966, 240), (996, 250), (1018, 296), (1040, 420), (1220, 420), (1330, 240), (1760, 30), (1760, -160)]
BOWL = [(1240, 700), (1240, 420), (1480, 330), (1505, 180), (1545, 175), (1558, 205), (1590, 260), (1620, 290), (1680, 300), (1725, 312), (1770, 298), (1840, 285), (1880, 300), (1960, 420), (1990, 700)]
RIDGE = [(1770, 720), (1782, 560), (1795, 470), (1830, 380), (1842, 300), (1875, 245), (1910, 220), (1938, 228), (1960, 300), (1985, 420), (2010, 720)]
LEDGE = [(1740, 760), (1735, 650), (1760, 612), (1790, 640), (1840, 640), (1865, 650), (1900, 630), (1935, 640), (1950, 760)]
VEILED = [[(470, 700), (500, 480), (560, 500), (592, 560), (640, 610), (668, 700), (700, 722), (735, 640), (700, 540), (690, 440), (800, 420), (1000, 440), (985, 560), (900, 600), (905, 700), (850, 760), (640, 770)],
          [(1215, 780), (1215, 560), (1330, 560), (1365, 690), (1400, 745), (1420, 780), (1430, 740), (1470, 640), (1500, 560), (1660, 560), (1660, 780), (1460, 800), (1330, 850)]]


def channel(u, v):
    """The stream lies in a groove between two raised lips."""
    d, half = along(u, v * F(1.6), np.concatenate([STREAM, [(1780, 1195, 50), (1764, 1262, 62)]]) * (1, 1.6, 1))
    return np.where(d < 900, F(0.75) * smooth(1.25, 0.8, d / half) - F(0.55) * np.exp(-((d / half - F(1.6)) / F(0.32)) ** 2), 0).astype(F)


def near_rock(voxel):
    r = Rock(relief(3.1, 11, 1.05, 1.5), 1.25)
    mass(r, OVERHANG, 47.0, 16, 5.0, (-0.030, -0.004))
    mass(r, SHOULDER, 49.0, 10, 3.0)
    mass(r, PEAK, 44.5, 9, 4.0, (0.0, -0.008))
    pile(r, PEAK, 9, (46, 82), 43.8, 21, 1.25)
    pile(r, SHOULDER, 7, (40, 62), 48.8, 22, 1.3)
    return r


def slope_rock(voxel):
    r = Rock(relief(1.9, 31, 0.85, 0.8), 0.75)
    mass(r, SLOPE, lambda u, v: slope(v).astype(F), 9, 1.6, extra=channel)
    for i, (px, py, rx, ry) in enumerate([(1740, 1112, 52, 26), (1688, 1174, 42, 30), (1655, 1222, 40, 26), (1850, 1030, 60, 22), (1905, 1075, 52, 26), (1965, 1078, 50, 22), (1845, 1100, 50, 20), (1880, 1195, 46, 40),
                                          (1860, 1235, 34, 26), (1932, 1160, 30, 16), (1990, 1148, 46, 18), (1950, 1210, 40, 42), (2010, 1215, 42, 36), (2080, 1130, 52, 20), (2070, 1210, 42, 28), (2140, 1160, 52, 40), (2200, 1100, 60, 30),
                                          (2230, 1190, 70, 50), (2030, 1000, 50, 14), (2100, 1010, 55, 20), (2170, 1030, 60, 28), (2240, 1000, 70, 30), (2130, 975, 60, 16), (2260, 930, 80, 26), (2290, 1100, 70, 60), (1800, 1250, 30, 10),
                                          (2130, 1062, 40, 16), (2010, 1180, 34, 18), (2060, 1250, 50, 18), (2150, 1250, 60, 30)]):
        boulder(r, px, py, rx, ry, float(slope(py)) + 0.2, 500 + i, 0.75, (0.25 if px < 1800 else -0.12))
    return r


def middle_rock(voxel):
    r = Rock(relief(3.2, 41, 0.95, 1.3), 1.15)
    mass(r, STACK, 72.0, 12, 5.0, (0.0, -0.012))
    pile(r, STACK, 34, (24, 46), lambda u, v: 70.5 - 0.012 * (v - 780), 42, 0.8)
    mass(r, FOOT, 55.0, 10, 4.0, (-0.012, -0.006))
    pile(r, FOOT, 16, (38, 60), lambda u, v: 53.6 - 0.012 * (u - 1620), 43, 0.95)
    mass(r, SPUR, 66.0, 10, 5.0)
    pile(r, SPUR, 9, (30, 52), 64.8, 46, 1.5)
    boulder(r, 1650, 828, 62, 52, 62.0, 44)
    boulder(r, 1610, 890, 56, 48, 60.0, 45)
    return r


def left_rock(voxel):
    r = Rock(relief(5.0, 51, 1.0, 1.6), 1.9)
    mass(r, LEFT, 60.0, 12, 6.0)
    pile(r, LEFT[:19] + [(420, 1215)], 24, (40, 85), 58.0, 52, 1.05)
    mass(r, BEHIND, 63.0, 12, 6.0)
    pile(r, BEHIND, 14, (45, 95), 60.5, 53, 1.3)
    return r


def far_rock(voxel):
    r = Rock(relief(7.0, 61, 1.1, 2.4), 2.9)
    mass(r, CLIFF, 72.0, 20, 9.0)
    mass(r, CEILING, 74.0, 20, 9.0)
    return r


def deep_rock(voxel):
    r = Rock(relief(8.5, 71, 1.15, 0.42), 3.4)            # flat, wide blocks: ledges round the opening
    mass(r, BOWL, 116.0, 16, 12.0, (0.0, -0.034))
    mass(r, RIDGE, 102.0, 14, 9.0, (0.0, -0.02))
    mass(r, LEDGE, 92.0, 10, 5.0)
    return r


def veil_rock(voxel):
    r = Rock(relief(8.0, 81, 0.8, 3.2), 2.3)
    for q in VEILED:
        mass(r, q, 112.0, 14, 9.0)
    return r


ROCKS = (("near", near_rock, 0.13, 0.13), ("slope", slope_rock, 0.10, 0.16), ("middle", middle_rock, 0.16, 0.16), ("left", left_rock, 0.21, 0.16),
         ("far", far_rock, 0.32, 0.18), ("deep", deep_rock, 0.42, 0.20), ("veil", veil_rock, 0.50, 0.20))


def rocks(draft):
    out = {}
    shared = [inspect.getsource(f) for f in (land.Rock, land.chisel, land.without_crumbs, land.chips, broken, inside, along, mass, boulder, pile, relief, canvas, spot, channel, slope)] + [str(STREAM)]
    outlines = str([OVERHANG, SHOULDER, PEAK, SLOPE, SPUR, STACK, FOOT, BEHIND, LEFT, CLIFF, CEILING, BOWL, RIDGE, LEDGE, VEILED])
    for name, make, voxel, keep in ROCKS:
        v = voxel * (2.0 if draft else 1.0)
        out[name] = rock_object(f"grotto {name} rock", cached(f"grotto_{name}", lambda: make(v).bake(v, keep), v, keep, inspect.getsource(make), outlines, *shared), f"grotto.rock_{name}")
    return out


# ---- Shore and water -------------------------------------------------------------------------------------------------
# Edge of the water in pixels, from the left bank along the sand to the foot of the lower fall.
SHORE = np.array([(-260, 1300), (-60, 1322), (60, 1345), (170, 1372), (262, 1400), (350, 1412), (384, 1428), (372, 1444), (320, 1460), (293, 1482), (322, 1504), (430, 1524), (580, 1550), (790, 1563),
                  (974, 1566), (1150, 1558), (1350, 1540), (1540, 1525), (1665, 1506), (1722, 1492), (1735, 1476), (1700, 1462), (1662, 1452), (1690, 1441), (1775, 1426), (1905, 1400), (2030, 1375), (2095, 1353),
                  (2107, 1336), (2075, 1312), (1985, 1288), (1905, 1268), (1870, 1262)], float)
STANDS = [(232, 1428), (436, 1540), (973, 1606), (1561, 1571), (1903, 1462), (1981, 1276), (2116, 1309)]     # feet of the seven candles


def lake_line():
    p = bezier(level(SHORE[:, 0], SHORE[:, 1])[:, :2], 6)
    return np.concatenate([p, [(24, 60), (24, 130), (-120, 130), (-120, 22)]])


def ground_height(x, y, lake=None):
    """Sand, a hand's breadth over the water, rising into the planted banks at both sides."""
    s = -inside(x, y, lake_line() if lake is None else lake)
    bank = smooth(0, 1, (-x * 0.9 - 6.2 + 0.10 * y) / 7) + smooth(0, 1, (x - 5.0 - 0.58 * y) / 6)
    soft = 0.035 * fbm(x * 0.6, y * 0.6, 4, 3) + 0.012 * fbm(x * 3, y * 3, 3, 9)
    return np.where(s < 0, np.maximum(s * 0.35, -1.5), 0.09 * (1 - np.exp(-np.maximum(s, 0) / 0.5)) + soft * smooth(0, 1.0, s) + 0.9 * bank * smooth(0.3, 4, s)), s


def sheet(name, x, y, z, mat, **attrs):
    ny, nx = x.shape
    i = np.arange(nx * ny).reshape(ny, nx)
    q = np.stack([i[:-1, :-1], i[:-1, 1:], i[1:, 1:], i[1:, :-1]], -1).reshape(-1, 4)
    return object_from(mesh_from(name, np.stack([x, y, z], -1).reshape(-1, 3), q, mat, attrs={k: v.ravel() for k, v in attrs.items()}))


def shore_and_water(draft):
    lake = lake_line()
    step = 0.10 if draft else 0.05
    v = np.geomspace(5.5, 48, int(420 * 0.1 / step))
    a = np.linspace(-1.0, 1.0, int(560 * 0.1 / step))
    x, y = a[None] * v[:, None] * 1.0, np.repeat(v[:, None], len(a), 1)
    z, s = ground_height(x, y, lake)
    sand = sheet("grotto sand", x, y, z, "grotto.sand", wet=s)
    a, v = np.linspace(-1.25, 1.25, 420), np.geomspace(8, 125, 380)
    x, y = a[None] * v[:, None], np.repeat(v[:, None], len(a), 1)
    water = sheet("grotto water", x, y, np.zeros_like(x), "grotto.water", shore=inside(x, y, lake))
    # Where a pile stands in the water a pale, broken ring runs round it.
    g, rng = Geo(), np.random.default_rng(4)
    here = lambda t, v: CORNER + U * t + V * v
    feet = [here(t, v) for t in (0, 2.35, 4.7, 9.2, 11.3, 13.4) for v in (0, 2.25, 4.5, 8.0)] + [here(t, -2.9) for t in (4.7, 9.2)]
    feet += [here(t, v) for t in (-13.3, -10.65, -8.0, -5.35, -2.7) for v in (4.6, 7.3)] + [here(t, v) for t in (19.0, 22.5, 25.9, 29.4, 32.9) for v in (2.5, 5.4)]
    for p in feet:
        for r, w in ((0.36, 0.05), (0.52, 0.030), (0.66, 0.018)):
            b, e = rng.uniform(0, 6.28), rng.uniform(3.2, 5.9)
            t = np.linspace(b, b + e, 40)
            rr = r * (1 + 0.05 * np.sin(3 * t + b))
            half = w / 2 * np.sin(np.linspace(0.05, math.pi - 0.05, 40)) ** 0.5
            ring = np.stack([np.c_[p[0] + (rr + k * half) * np.cos(t) * 1.15, p[1] + (rr + k * half) * np.sin(t), np.full(40, 0.012)] for k in (1, -1)])
            g.grid(ring, "grotto.ring")
    return sand, water, put(g, "grotto rings")


# ---- Falling and running water ---------------------------------------------------------------------------------------
def ribbon(name, left, right, mat, depth, cols=17, **attrs):
    """Sheet between two edges given in pixels, `depth` per row; run (metres), side (-1..1) and t (0..1) for the shader."""
    l, r = np.asarray(left, float), np.asarray(right, float)
    c = np.linspace(0, 1, cols)
    q = l[:, None] * (1 - c[None, :, None]) + r[:, None] * c[None, :, None]
    y = np.broadcast_to(np.asarray(depth, float).reshape(len(l), -1), q.shape[:2])
    p = spot(q[..., 0], q[..., 1], y)
    run = np.r_[0, np.cumsum(np.linalg.norm(np.diff(p[:, cols // 2], axis=0), axis=1))]
    ones = np.ones(q.shape[:2])
    return sheet(name, p[..., 0], p[..., 1], p[..., 2], mat, run=run[:, None] * ones, side=(c * 2 - 1) * ones, t=np.linspace(0, 1, len(l))[:, None] * ones,
                 **{k: v * ones for k, v in attrs.items()})


def stream():
    line = bezier(STREAM * (1, 1.6, 1), 14)
    t = np.gradient(line[:, :2], axis=0)
    t /= np.linalg.norm(t, axis=1, keepdims=True)
    n = np.c_[t[:, 1], -t[:, 0]] * line[:, 2:] * 1.08
    a, b = (line[:, :2] + n) / (1, 1.6), (line[:, :2] - n) / (1, 1.6)
    c = np.linspace(0, 1, 17)
    y = slope(a[:, None, 1] * (1 - c) + b[:, None, 1] * c) + 0.30
    objs = [ribbon("grotto stream", a, b, "grotto.stream", y)]
    k = np.linspace(0, 1, 40)
    fall = k ** 1.7
    for i in range(3):                                   # lower fall: three sheets, one before the other
        l = np.c_[1748 - 38 * k ** 0.7 - 3 * i, 1160 + 92 * fall]
        r = np.c_[1833 - 16 * k ** 0.8 + 3 * i, 1168 + 85 * fall]
        ripple = 0.10 * np.sin(np.linspace(0, 19 + 6 * i, 17) + i)[None] * k[:, None]
        objs.append(ribbon(f"grotto lower fall {i}", l, r, "grotto.fall", (38.45 - 1.15 * k ** 0.5 - 0.15 * i)[:, None] + ripple, layer=float(i)))
    k = np.linspace(0, 1, 60)
    fall = k ** 1.35
    for i in range(3):
        l = np.c_[2076 - 24 * k ** 0.6 - 2 * i, 694 + 272 * fall]
        r = np.c_[2127 - 9 * k ** 0.6 + 2 * i, 688 + 278 * fall]
        ripple = 0.14 * np.sin(np.linspace(0, 15 + 7 * i, 17) + 2 * i)[None] * np.minimum(k * 3, 1)[:, None]
        objs.append(ribbon(f"grotto upper fall {i}", l, r, "grotto.fall", (46.8 - 0.25 * i + 2.0 * np.exp(-k * 22))[:, None] + ripple, layer=float(i)))
    for o in objs:
        o.visible_shadow = False
    return objs


def spray():
    """Vapour round the feet of both falls; drops thrown up by the lower one."""
    rng, g = np.random.default_rng(6), Geo()
    a = np.linspace(-math.pi / 2, math.pi / 2, 13)
    ball = [(math.cos(q), math.sin(q)) for q in a]
    puffs = [(2085 + rng.normal(0, 26), 948 + rng.normal(0, 12), rng.uniform(16, 40), 45.6, 0.62) for _ in range(22)]
    puffs += [(2000 + rng.normal(0, 40), 925 + rng.normal(0, 24), rng.uniform(35, 80), 45.8, 0.34) for _ in range(12)]
    puffs += [(2160 + rng.normal(0, 24), 920 + rng.normal(0, 24), rng.uniform(26, 50), 45.8, 0.30) for _ in range(7)]
    puffs += [(1770 + rng.normal(0, 34), 1247 + rng.normal(0, 4), rng.uniform(9, 20), 36.9, 1.0) for _ in range(20)]
    dense = []
    for px, py, r, y, k in puffs:
        m = r * y / FOCAL
        before_ = g.n
        g.lathe(ball, "grotto.spray", 18, Matrix.Translation(spot(px, py, y)) @ Matrix.Diagonal((m, m, m * 0.75, 1)))
        dense += [k] * (g.n - before_)
    o = put(g, "grotto spray")
    o.data.attributes.new("dense", "FLOAT", "POINT").data.foreach_set("value", dense)
    n = 520
    px, up = 1765 + rng.normal(0, 40, n), np.abs(rng.gamma(1.3, 8, n))
    drop = Geo()
    drop.lathe([(0.0, -1), (0.8, -0.5), (0.8, 0.5), (0, 1)], "grotto.foam", 6)
    d = scatter("grotto drops", drop.mesh("grotto.drop"), spot(px, 1251 - up * np.exp(-((px - 1765) / 60) ** 2), 37.0 - rng.uniform(0, 0.8, n)), 0, rng.uniform(0.008, 0.034, n), coll=COLL)
    for q in (o, d):
        q.visible_shadow = q.visible_diffuse = False


# Beams of green light: top and foot (pixels), half widths there, strength, depth.
SHAFTS = [((1650, 190), (1250, 760), 46, 95, 0.55, 88), ((1560, 230), (1080, 800), 34, 80, 0.50, 87), ((1450, 170), (760, 900), 52, 120, 0.65, 86), ((1290, 180), (640, 860), 30, 60, 0.45, 85), ((1700, 260), (1420, 700), 30, 62, 0.5, 60),
          ((1010, 260), (520, 850), 30, 85, 0.40, 84), ((1760, 230), (1580, 640), 26, 60, 0.35, 89)]


def shafts():
    for i, (a, b, wa, wb, k, y) in enumerate(SHAFTS):
        a, b = np.array(a, float), np.array(b, float)
        d = (b - a) / np.linalg.norm(b - a)
        n = np.array([-d[1], d[0]])
        t = np.linspace(0, 1, 9)[:, None]
        w = wa + (wb - wa) * t
        o = ribbon(f"grotto shaft {i}", a + (b - a) * t - n * w, a + (b - a) * t + n * w, "grotto.shaft", np.full(9, float(y)), 9, k=k)
        o.visible_shadow = o.visible_diffuse = o.visible_glossy = False


# ---- Plants ----------------------------------------------------------------------------------------------------------
def leaf(g, foot, way, length, width, droop, mat, seed=0.0):
    """Ovate leaf, folded along its midrib, arching over from `foot` in the direction (x, y, z) `way`."""
    t = np.linspace(0, 1, 9)
    d = np.asarray(way, float) / np.linalg.norm(way)
    side = np.cross(d, (0, 0, 1.0))
    side /= np.linalg.norm(side) + 1e-9
    mid = np.asarray(foot, float) + d * (t * length)[:, None] - np.array([0, 0, 1.0]) * (droop * length * t ** 2)[:, None]
    w = width * np.sin(math.pi * t ** 0.75) ** 0.8 / 2
    s = np.linspace(-1, 1, 5)
    wave = 0.05 * width * np.sin(9 * t + seed)[:, None] * np.abs(s)
    p = mid[:, None] + side * (w[:, None] * s)[..., None] + np.array([0, 0, 1.0]) * (0.28 * w[:, None] * np.abs(s) + wave)[..., None]
    g.grid(p, mat)


def blade(g, foot, way, length, width, droop, mat):
    """Grass blade: a folded strip that bends over and ends in a point."""
    t = np.linspace(0, 1, 8)
    d = np.asarray(way, float) / np.linalg.norm(way)
    side = np.cross(d, (0, 0, 1.0))
    side /= np.linalg.norm(side) + 1e-9
    mid = np.asarray(foot, float) + d * (t * length)[:, None] - np.array([0, 0, 1.0]) * (droop * length * t ** 2.4)[:, None]
    w = width / 2 * (1 - t ** 3)
    g.grid(np.stack([mid - side * w[:, None], mid - np.array([0, 0, 0.25]) * w[:, None], mid + side * w[:, None]], 1), mat)


def aim(a, rise):
    return math.cos(a) * math.cos(rise), math.sin(a) * math.cos(rise), math.sin(rise)


def tuft(seed, n, length, width, mat, spread=0.12, low=0.75, droop=0.35):
    rng, g = np.random.default_rng(seed), Geo()
    for _ in range(n):
        a = rng.uniform(0, 6.28)
        blade(g, (*(rng.normal(0, spread, 2)), -0.03), aim(a, rng.uniform(low, 1.45)), length * rng.uniform(0.5, 1.1), width * rng.uniform(0.7, 1.2), droop * rng.uniform(0.3, 1.6), mat)
    return g.mesh(f"grotto.tuft.{seed}")


def broadleaf(seed, n, size, mat):
    """Rosette of broad leaves on bent stalks."""
    rng, g = np.random.default_rng(seed), Geo()
    for i in range(n):
        a, rise, r = i * 2.4 + rng.uniform(-0.3, 0.3), rng.uniform(0.55, 1.25), size * rng.uniform(0.5, 1.0)
        d = np.array(aim(a, rise))
        path = bezier([(0, 0, 0), d * r * 0.5 + (0, 0, 0.05), d * r + (0, 0, 0.04)], 4)
        g.tube(path, 0.007, "grotto.stem", 5)
        leaf(g, path[-1], aim(a, rise * 0.45 - 0.1), size * rng.uniform(0.5, 0.85), size * rng.uniform(0.26, 0.40), rng.uniform(0.25, 0.7), mat, i)
    return g.mesh(f"grotto.broadleaf.{seed}")


def shrub(seed, tall, mat, bloom=0):
    """Upright twigs with small leaves in pairs; bloom adds a few pale flowers."""
    rng, g = np.random.default_rng(seed), Geo()
    for _ in range(7):
        a, lean, h = rng.uniform(0, 6.28), rng.uniform(0.05, 0.6), tall * rng.uniform(0.6, 1.0)
        tip = np.array([math.cos(a) * lean * h, math.sin(a) * lean * h, h])
        path = bezier([(0, 0, 0), tip * (0.35, 0.35, 0.55), tip], 5)
        g.tube(path, np.linspace(0.008, 0.003, len(path)), "grotto.stem", 5)
        for j in range(3, len(path)):
            for e in (0, math.pi):
                b = j * 1.9 + e + rng.uniform(-0.4, 0.4)
                leaf(g, path[j], aim(b, rng.uniform(0.1, 0.8)), rng.uniform(0.11, 0.19), rng.uniform(0.06, 0.10), rng.uniform(0.1, 0.6), mat, j)
        if bloom and rng.random() < 0.7:
            for q in range(5):
                leaf(g, path[-1], aim(q * 1.257, 0.5), 0.045, 0.035, 0.2, "grotto.bloom")
    return g.mesh(f"grotto.shrub.{seed}")


def plume(seed, tall):
    """Reed with a brown feathered head."""
    rng, g = np.random.default_rng(seed), Geo()
    a = rng.uniform(0, 6.28)
    lean = np.array([math.cos(a), math.sin(a), 0]) * tall * 0.16
    path = bezier([(0, 0, 0), lean * 0.25 + (0, 0, tall * 0.5), lean + (0, 0, tall)], 10)
    g.tube(path, np.linspace(0.008, 0.004, len(path)), "grotto.reed", 6)
    head = bezier(path[-7:], 4)
    g.tube(head, np.interp(np.linspace(0, 1, len(head)), (0, 0.12, 0.45, 1), (0.007, 0.026, 0.030, 0.002)), "grotto.seed", 8)
    for i in range(170):
        t = rng.uniform(0, 1) ** 1.2
        p = head[int(t * (len(head) - 1))]
        blade(g, p, aim(rng.uniform(0, 6.28), rng.uniform(0.95, 1.3)), 0.12 * (1.15 - t), 0.018, 0.0, "grotto.seed")
    for i in range(6):
        blade(g, path[2 + i], aim(a + i * 2.5, rng.uniform(0.8, 1.2)), tall * rng.uniform(0.35, 0.55), 0.022, 0.5, "grotto.reed")
    return g.mesh(f"grotto.plume.{seed}")


# Planted ground, pixels: dark thicket in both corners, tufts at its edge, dry grass on the right bank.
THICKET = [[(-500, 1430), (60, 1450), (170, 1480), (220, 1560), (340, 1660), (470, 1700), (560, 1710), (700, 1735), (900, 1765), (1010, 1830), (1010, 1960), (-500, 1960)],
           [(1500, 1960), (1560, 1810), (1660, 1740), (1780, 1690), (1880, 1640), (1980, 1580), (2110, 1530), (2300, 1450), (2800, 1350), (2800, 1960)]]
FRINGE = [[(-500, 1330), (30, 1340), (170, 1390), (205, 1450), (250, 1530), (400, 1650), (640, 1700), (1060, 1760), (1060, 1850), (-500, 1850)], [(1370, 1810), (1450, 1730), (1640, 1650), (1830, 1575), (1930, 1500), (2110, 1450), (2300, 1380), (2700, 1300), (2700, 1850), (1370, 1850)]]
MEADOW = [[(2030, 1262), (2100, 1235), (2300, 1200), (2900, 1200), (2900, 1400), (2340, 1372), (2230, 1312), (2090, 1282)], [(-500, 1290), (20, 1310), (150, 1365), (195, 1420), (200, 1480), (60, 1480), (-500, 1470)]]
PLUMES = [(205, 1575, 0.95), (242, 1590, 1.0), (296, 1625, 0.72), (468, 1720, 0.95), (545, 1730, 0.85), (596, 1730, 0.80), (45, 1450, 1.1), (92, 1440, 1.0), (2052, 1650, 1.25), (2098, 1640, 1.12), (1822, 1700, 1.05), (1852, 1700, 1.0), (1758, 1710, 0.75), (1712, 1720, 0.70), (2210, 1520, 1.0)]


def grove(rng, poly, step):
    """Random spots in a pixel outline, evenly dense on the ground."""
    p = np.array(poly, float)
    q = level(p[:, 0], p[:, 1])
    lo, hi = np.maximum(q.min(0), (-14, 6.3, 0)), np.minimum(q.max(0), (40, 60, 0))
    n = int((hi[0] - lo[0]) * (hi[1] - lo[1]) / step ** 2)
    x, y = rng.uniform(lo[0], hi[0], n), rng.uniform(lo[1], hi[1], n)
    ok = inside(x, y, q[:, :2]) > 0
    x, y = x[ok], y[ok]
    return np.c_[x, y, ground_height(x, y)[0] - 0.02]


def plants():
    rng, objs = np.random.default_rng(12), []
    blue = [tuft(s, 30, 0.85, 0.042, "grotto.leaf_blue", low=0.6, droop=0.5) for s in (1, 2, 3)]
    grass = [tuft(s, 60, 0.34, 0.010, "grotto.grass", 0.10) for s in (4, 5, 6)]
    dry = [tuft(s, 70, 0.75, 0.018, "grotto.dry", 0.22) for s in (7, 8, 9)]
    broad = [broadleaf(s, 9, 0.42, "grotto.leaf_green") for s in (1, 2, 3)]
    shrubs = [shrub(1, 0.62, "grotto.leaf_dusk"), shrub(2, 0.5, "grotto.leaf_dusk", 1), shrub(3, 0.7, "grotto.leaf_wine")]
    heads = [plume(s, 1.5) for s in (1, 2, 3)]

    def lay(name, kinds, p, lo, hi):
        n = len(p)
        objs.append(scatter(f"grotto {name}", kinds, p, rng.uniform(0, 6.28, n), rng.uniform(lo, hi, n), rng.integers(0, len(kinds), n), coll=COLL))
    for i in (0, 1):
        lay(f"blue grass {i}", blue, grove(rng, THICKET[i], 0.44), 0.6, 1.2)
        lay(f"broad leaves {i}", broad, grove(rng, THICKET[i], (0.70, 0.46)[i]), 0.6, (1.0, 1.15)[i])
        lay(f"shrubs {i}", shrubs, grove(rng, THICKET[i], 1.05), 0.7, 1.25)
        lay(f"fringe {i}", grass, grove(rng, FRINGE[i], 0.26), 0.5, 1.2)
        lay(f"meadow {i}", dry, grove(rng, MEADOW[i], (1.1, 0.55)[i]), 0.7, 1.4)
        lay(f"meadow floor {i}", grass, grove(rng, MEADOW[i], 0.42), 0.8, 1.8)
    p = level([q[0] for q in PLUMES], [q[1] for q in PLUMES])
    p[:, 2] = ground_height(p[:, 0], p[:, 1])[0]
    objs.append(scatter("grotto plumes", heads, p, rng.uniform(0, 6.28, len(p)), [q[2] for q in PLUMES], np.arange(len(p)) % 3, coll=COLL))
    return objs


# ---- Candles ---------------------------------------------------------------------------------------------------------
def candle_stand():
    """The stand of SPEC 6.5: turned foot and shaft, cage of flat ribs, dish, candle with runs of wax."""
    g, m = Geo(), "grotto.stand"
    g.lathe([(0, 0), (0.19, 0), (0.19, 0.022), (0.178, 0.036), (0.12, 0.060), (0.06, 0.085), (0.04, 0.105), (0.036, 0.13), (0.033, 0.55), (0.045, 0.575), (0.05, 0.60), (0.04, 0.63), (0.02, 0.645), (0, 0.65)], m, 32)
    rib = bezier([(0.030, 0.63), (0.088, 0.66), (0.143, 0.73), (0.150, 0.79), (0.108, 0.86), (0.052, 0.905), (0.036, 0.93)], 6)
    for k in range(8):
        a = k * math.pi / 4 + 0.2
        sweep(g, np.c_[rib[:, 0] * math.cos(a), rib[:, 0] * math.sin(a), rib[:, 1]], 0.030, 0.024, m, 8, 3.0)
    g.lathe([(0.0, 0.88), (0.03, 0.88), (0.048, 0.905), (0.04, 0.93), (0.085, 0.975), (0.125, 1.02), (0.125, 1.036), (0.112, 1.038), (0.07, 1.018), (0, 1.014)], m, 32)
    g.lathe([(0.033, 1.014), (0.031, 1.05), (0.030, 1.235), (0.033, 1.25), (0.030, 1.262), (0.016, 1.255), (0, 1.252)], "grotto.wax", 24)
    for b, d in ((0.6, 0.09), (2.4, 0.06), (4.1, 0.12)):
        z = np.linspace(1.258, 1.258 - d, 8)
        g.tube(np.c_[np.full(8, 0.031 * math.cos(b)), np.full(8, 0.031 * math.sin(b)), z], np.r_[np.full(6, 0.0055), 0.008, 0.002], "grotto.wax", 7)
    g.tube([(0, 0, 1.25), (0.002, 0, 1.285)], 0.0025, "void", 5)
    f = Geo()
    f.lathe([(0, 1.268), (0.018, 1.278), (0.030, 1.305), (0.034, 1.33), (0.029, 1.365), (0.019, 1.41), (0.009, 1.455), (0.003, 1.49), (0, 1.505)], "grotto.flame", 18)
    h = Geo()
    h.lathe([(0.21 * math.cos(t), 1.38 + 0.25 * math.sin(t)) for t in np.linspace(-math.pi / 2, math.pi / 2, 17)], "grotto.halo", 28)
    return g.mesh("grotto.stand"), f.mesh("grotto.flame"), h.mesh("grotto.halo")


def candles():
    p = level([q[0] for q in STANDS], [q[1] for q in STANDS])
    p[:, 2] = np.maximum(ground_height(p[:, 0], p[:, 1])[0], 0) - 0.005
    stand, flame, halo = candle_stand()
    objs = [scatter("grotto stands", stand, p, np.arange(7) * 1.3, coll=COLL)]
    for name, me in (("grotto flames", flame), ("grotto halos", halo)):
        o = scatter(name, me, p, coll=COLL)
        o.visible_shadow = o.visible_diffuse = False
    for i, q in enumerate(p):
        lamp(f"grotto candle {i}", "POINT", 9.0, (1.0, 0.60, 0.20), q + (0, 0, 1.40), size=0.04)
    return objs


# ---- Light -----------------------------------------------------------------------------------------------------------
def lamp(name, kind, power, colour, at=(0, 0, 0), towards=(0, 0, 1), size=0.05, only=None):
    """Lamp at `at`; a SUN shines from the direction `towards`. `only` limits what it lights and what shades it."""
    d = bpy.data.lights.new(name, kind)
    d.energy, d.color = power, colour
    if kind == "SUN":
        d.angle = size
    else:
        d.shadow_soft_size = size
    o = bpy.data.objects.new(name, d)
    o.location = at
    if kind == "SUN":
        o.rotation_euler = Vector(towards).to_track_quat("Z", "Y").to_euler()
    collection(COLL).objects.link(o)
    if only:
        c = bpy.data.collections.new(f"{name} only")
        for q in only:
            c.objects.link(q)
        o.light_linking.receiver_collection = o.light_linking.blocker_collection = c
    return o


def backdrop():
    """Sheet of green air behind everything."""
    y = 150.0
    q = spot([-700, 3000, 3000, -700], [1420, 1420, -500, -500], y)
    o = object_from(mesh_from("grotto air", q, [(0, 1, 2, 3)], "grotto.air", False))
    o.visible_shadow = o.visible_diffuse = False
    return o


def before(name, view, scene):
    if view.get("light") != "grotto":
        return
    scene.view_settings.view_transform, scene.view_settings.look = "Standard", "None"
    scene.cycles.max_bounces, scene.cycles.diffuse_bounces = 5, 2


def build(draft=False, view=None):
    if not bpy.context.scene.world:
        w = bpy.context.scene.world = bpy.data.worlds.new("grotto")
        w.use_nodes = True
        w.node_tree.nodes["Background"].inputs[0].default_value = (0.10, 0.20, 0.30, 1)
        w.node_tree.nodes["Background"].inputs[1].default_value = 0.06
    a = pavilion()
    stone = rocks(draft)
    backdrop()
    red = [o for o in a.children]
    frame = timbers()
    sand, water, rings = shore_and_water(draft)
    stream()
    spray()
    shafts()
    green = plants()
    lamp("grotto stands", "SUN", 2.6, (1.0, 0.85, 0.6), towards=(0.6, -0.5, 0.6), size=0.2, only=candles())
    lamp("grotto leaves", "SUN", 3.0, (0.62, 0.90, 1.0), towards=(-0.35, 0.35, 0.86), size=0.2, only=green)
    lamp("grotto key", "SUN", 1.6, (1.0, 0.82, 0.66), towards=(0.30, -0.85, 0.42), size=0.12, only=red)
    lamp("grotto frame", "SUN", 1.7, (1.0, 0.80, 0.70), towards=(0.88, -0.44, -0.20), size=0.2, only=frame)
    lamp("grotto violet", "SUN", 2.2, (0.62, 0.70, 1.0), towards=(-0.55, -0.35, 0.76), size=0.1, only=[stone[k] for k in ("near", "slope", "middle", "left", "far")])
    lamp("grotto green", "SUN", 2.6, (0.40, 1.0, 0.78), towards=(-0.05, 0.25, 0.95), size=0.1, only=[stone["deep"], stone["veil"]])
    lamp("grotto rim", "SUN", 3.4, (0.42, 0.95, 0.90), towards=(-0.90, 0.06, 0.36), size=0.1, only=[stone[k] for k in ("middle", "left", "far")])
    lamp("grotto edge", "SUN", 1.3, (0.42, 0.80, 1.0), towards=(-0.95, 0.20, 0.30), size=0.1, only=[stone["near"]])
    lamp("grotto shore", "SUN", 2.6, (0.90, 0.95, 1.0), towards=(0.2, -0.3, 0.9), size=0.3, only=[sand, rings])


# ---- Materials -------------------------------------------------------------------------------------------------------
def own(name):
    """Nodes whose position is the object's own, so that grain follows timbers that stand askew."""
    n = Nodes(name)
    n.pos = n.new("ShaderNodeTexCoord").outputs["Object"]
    return n


def wood(name, lit, deep, axis=2, rough=0.5, grain=6.0, hollow=0.35, arris=0.0, streak=0.05, fade=None, cracks=0.0, soft=0.10):
    """Painted timber: long brush streaks along `axis`, black in the joints, and light on the chamfers of squared pieces (`arris`).
    fade: heights between which it sinks into the dark of the vault."""
    n = matte(own(name))
    s, at = [grain] * 3, None
    if axis is None:                                     # bent timber: `above` holds the way along it
        q, at = n.new("ShaderNodeSeparateXYZ"), n.new("ShaderNodeCombineXYZ")
        n.put(q.inputs[0], n.pos)
        n.put(at.inputs[0], q.outputs["X"])
        n.put(at.inputs[1], n.attr("above"))
        axis = 1
    s[axis] = grain * streak
    q = n.math("ADD", n.math("MULTIPLY", n.noise(1.0, 5, 0.62, n.scaled(*s, at and at.outputs[0])), 0.7), n.math("MULTIPLY", n.noise(grain * 0.08, 3), 0.3))
    c = n.mix(n.ramp(q, 0.5 - soft, 0.5 + soft), deep, lit)
    if soft < 0.1:                                       # old and patchy: broad worn areas
        c = n.mix(n.ramp(n.noise(0.22, 5, 0.65, warp=0.5), 0.42, 0.62, 0.0, 0.75), c, deep)
    if fade:
        s = n.new("ShaderNodeSeparateXYZ")
        n.put(s.inputs[0], n.new("ShaderNodeNewGeometry").outputs["Position"])
        c = n.mix(n.ramp(n.math("ADD", s.outputs["Z"], n.math("MULTIPLY", q, 8.0)), *fade, 0.0, 0.92), c, (0.004, 0.003, 0.004))
    if cracks:
        v = n.new("ShaderNodeTexVoronoi", feature="DISTANCE_TO_EDGE")
        n.put(v.inputs["Vector"], n.scaled(*(cracks * (0.35 if i == axis else 1.0) for i in range(3)), at and at.outputs[0]))
        c = n.mix(n.math("MULTIPLY", n.ramp(n.math("ADD", v.outputs["Distance"], n.math("MULTIPLY", q, 0.02)), 0.010, 0.018, 1.0, 0.0), n.ramp(n.noise(0.13, 2), 0.50, 0.56)), c, tuple(v * 0.12 for v in deep))
    c = n.mix(n.ramp(crease(n, hollow), 0.25, 0.85, 0.9, 0.0), c, tuple(v * 0.10 for v in deep))
    if arris:
        k = n.new("ShaderNodeSeparateXYZ")
        n.put(k.inputs[0], n.new("ShaderNodeTexCoord").outputs["Normal"])
        flat = n.math("MAXIMUM", n.math("ABSOLUTE", k.outputs[0]), n.math("MAXIMUM", n.math("ABSOLUTE", k.outputs[1]), n.math("ABSOLUTE", k.outputs[2])))
        c = n.mix(n.math("MULTIPLY", n.math("LESS_THAN", flat, 0.9), arris), c, tuple(min(v * 1.8 + 0.02, 0.9) for v in lit))
    n.bsdf.inputs["Specular IOR Level"].default_value = 0.03
    return n.done(c, rough, n.bump(q, 0.004))


def brushed(name, light, dark, scale=1.1, rough=0.8, hollow=0.3, stretch=(1, 1, 1), bump=0.01, wear=0.3, metal=0.0):
    n = matte(own(name))
    q = n.noise(1.0, 5, 0.6, n.scaled(*(scale * v for v in stretch)), warp=0.6)
    c = n.mix(n.ramp(q, 0.40, 0.60), dark, light)
    c = n.mix(n.ramp(crease(n, hollow), 0.25, 0.85, 0.9, 0.0), c, tuple(v * 0.08 for v in dark))
    c = n.mix(n.math("MULTIPLY", edges(n), wear), c, tuple(min(v * 1.7 + 0.01, 0.9) for v in light))
    return n.done(c, rough, n.bump(q, bump), metal)


def shade(n, shader):
    n.t.links.new(shader, n.t.nodes["Material Output"].inputs["Surface"])
    n.mat.cycles.emission_sampling = "NONE"
    return n.mat


def facing(n):
    d, g = n.new("ShaderNodeVectorMath", operation="DOT_PRODUCT"), n.new("ShaderNodeNewGeometry")
    n.put(d.inputs[0], g.outputs["Normal"])
    n.put(d.inputs[1], g.outputs["Incoming"])
    return n.math("ABSOLUTE", d.outputs["Value"])


GLOWS = [((1720, 150), (280, 190), (0.330, 0.700, 0.550)), ((1650, 330), (420, 330), (0.032, 0.150, 0.118)), ((870, 230), (190, 150), (0.140, 0.440, 0.330)), ((800, 560), (420, 260), (0.024, 0.190, 0.155)),
         ((600, 760), (160, 170), (0.030, 0.170, 0.135)), ((270, 700), (150, 200), (0.016, 0.120, 0.098)), ((1330, 760), (230, 180), (0.022, 0.160, 0.140)), ((1850, 610), (210, 120), (0.085, 0.230, 0.215)), ((2190, 540), (120, 170), (0.036, 0.125, 0.085))]


def pixel(n):
    """Place on the painting's canvas of a world position."""
    m, s = n.math, n.new("ShaderNodeSeparateXYZ")
    n.put(s.inputs[0], n.pos)
    return (m("ADD", CX, m("DIVIDE", m("MULTIPLY", s.outputs["X"], FOCAL), s.outputs["Y"])),
            m("SUBTRACT", HORIZON, m("DIVIDE", m("MULTIPLY", m("SUBTRACT", s.outputs["Z"], EYE), FOCAL), s.outputs["Y"])))


def field(n):
    """The painted air: green light by its place on the canvas, in soft slanting strokes. Shown as it is."""
    m = n.math
    u, v = pixel(n)
    at = n.new("ShaderNodeCombineXYZ")
    n.put(at.inputs[0], m("ADD", m("MULTIPLY", u, 0.0075), m("MULTIPLY", v, 0.0050)))     # strokes fall to the left
    n.put(at.inputs[1], m("SUBTRACT", m("MULTIPLY", v, 0.0022), m("MULTIPLY", u, 0.0016)))
    brush = n.noise(1.0, 5, 0.55, at.outputs[0], 0.5)
    u, v = m("ADD", u, m("MULTIPLY", m("SUBTRACT", brush, 0.5), 160.0)), m("ADD", v, m("MULTIPLY", m("SUBTRACT", brush, 0.5), 120.0))
    c = (0.006, 0.022, 0.030)
    for (a, b), (ru, rv), colour in GLOWS:
        p, q = m("DIVIDE", m("SUBTRACT", u, float(a)), float(ru)), m("DIVIDE", m("SUBTRACT", v, float(b)), float(rv))
        g = m("EXPONENT", m("MULTIPLY", m("ADD", m("MULTIPLY", p, p), m("MULTIPLY", q, q)), -1.0))
        c = n.mix(g, c, colour, "ADD")
    return n.mix(1.0, c, n.mix(n.ramp(brush, 0.36, 0.64), (0.72, 0.72, 0.76), (1.12, 1.12, 1.10)), "MULTIPLY")


def rock(name, dark, mid, high, haze=0.0, sun=(-0.52, -0.42, 0.74), grain=4.0, rim=0.10, glint=None, gloom=()):
    """Three gouache values, chosen for each facet by how it lies to `sun`, black in the cracks, a light line on the arrises.
    Half of the colour is shown as it is, the rest needs light. haze: share of the painted air before it; glint: colour of
    the uppermost planes; gloom: dark places on the canvas as (centre, radii, depth)."""
    n = matte(Nodes(name))
    m = n.math
    d = n.new("ShaderNodeVectorMath", operation="DOT_PRODUCT")
    n.put(d.inputs[0], n.new("ShaderNodeNewGeometry").outputs["True Normal"])
    d.inputs[1].default_value = Vector(sun).normalized()
    photo, _, tall = scan(n, "dark_rock", grain)
    run = n.noise(1.0, 5, 0.6, n.scaled(2.4 / grain, 2.4 / grain, 0.9 / grain), 0.6)
    value = m("ADD", m("MULTIPLY", d.outputs["Value"], 0.42), m("ADD", m("MULTIPLY", m("SUBTRACT", n.attr("tone"), 0.5), 0.42), m("ADD", m("MULTIPLY", m("SUBTRACT", run, 0.5), 0.55), m("MULTIPLY", m("SUBTRACT", grey(n, photo), 0.3), 0.30))))
    c = n.mix(n.ramp(value, 0.28, 0.32), n.mix(n.ramp(value, 0.06, 0.11), dark, mid), high)
    if glint:
        c = n.mix(n.ramp(value, 0.41, 0.45), c, glint)
    c = n.mix(m("MULTIPLY", edges(n), rim), c, tuple(v * 1.25 for v in glint or high))
    shut = m("MAXIMUM", n.ramp(n.attr("hollow"), 0.40, 0.72, 0.0, 0.9), n.ramp(crease(n, grain * 0.5), 0.20, 0.70, 0.92, 0.0))
    c = n.mix(shut, c, tuple(v * 0.18 for v in dark))
    u, v = pixel(n)
    for (a, b), (ru, rv), deep in gloom:
        q = m("ADD", m("POWER", m("DIVIDE", m("SUBTRACT", u, float(a)), float(ru)), 2.0), m("POWER", m("DIVIDE", m("SUBTRACT", v, float(b)), float(rv)), 2.0))
        c = n.mix(n.ramp(q, 0.15, 1.0, deep, 0.0), c, (0.0012, 0.0016, 0.0030))
    n.put(n.bsdf.inputs["Emission Color"], c)
    n.bsdf.inputs["Emission Strength"].default_value = 0.5
    n.mat.cycles.emission_sampling = "NONE"
    n.done(c, 0.95, n.bump(m("ADD", grey(n, tall), m("MULTIPLY", run, 0.4)), grain * 0.02))
    if not haze:
        return n.mat
    e, k = n.new("ShaderNodeEmission"), n.new("ShaderNodeMixShader")
    n.put(e.inputs[0], field(n))
    k.inputs[0].default_value = haze
    n.t.links.new(n.bsdf.outputs[0], k.inputs[1])
    n.t.links.new(e.outputs[0], k.inputs[2])
    return shade(n, k.outputs[0])


def flow(n, along_, across, length, width, detail=5):
    q = n.new("ShaderNodeCombineXYZ")
    n.put(q.inputs[0], n.math("MULTIPLY", along_, 1 / length))
    n.put(q.inputs[1], n.math("MULTIPLY", across, 1 / width))
    return n.noise(1.0, detail, 0.55, q.outputs[0], 0.35)


def glass(n, colour, alpha, power=1.0):
    """Self-lit colour over what lies behind, by `alpha`."""
    e, k = n.new("ShaderNodeEmission"), n.new("ShaderNodeMixShader")
    n.put(e.inputs[0], colour)
    e.inputs[1].default_value = power
    n.put(k.inputs[0], alpha)
    n.t.links.new(n.new("ShaderNodeBsdfTransparent").outputs[0], k.inputs[1])
    n.t.links.new(e.outputs[0], k.inputs[2])
    return shade(n, k.outputs[0])


def _stream():
    n = Nodes("grotto.stream")
    m = n.math
    run, side = n.attr("run"), n.attr("side")
    broad, fine = flow(n, run, side, 3.5, 0.50), flow(n, run, side, 2.2, 0.10, 3)
    c = n.mix(n.ramp(broad, 0.36, 0.64), (0.020, 0.085, 0.100), (0.095, 0.270, 0.280))
    c = n.mix(n.ramp(m("ABSOLUTE", side), 0.70, 1.0, 0.0, 0.75), c, (0.014, 0.050, 0.065))
    white = m("MULTIPLY", n.ramp(fine, 0.55, 0.63), n.ramp(broad, 0.46, 0.60))
    c = n.mix(m("MULTIPLY", white, 0.8), c, (0.48, 0.74, 0.72))
    return glass(n, c, 1.0)


def _fall():
    n = Nodes("grotto.fall")
    m = n.math
    run, side, layer, t = (n.attr(k) for k in ("run", "side", "layer", "t"))
    at = m("ADD", side, m("MULTIPLY", layer, 3.7))
    strand, fine = flow(n, run, at, 9.0, 0.32), flow(n, run, at, 4.0, 0.075, 4)
    q = m("ADD", m("MULTIPLY", strand, 0.55), m("MULTIPLY", fine, 0.45))
    c = n.mix(n.ramp(q, 0.40, 0.66), (0.036, 0.115, 0.138), (0.310, 0.540, 0.545))
    c = n.mix(n.ramp(t, 0.0, 0.10, 0.75, 0.0), c, (0.55, 0.80, 0.78))
    c = n.mix(n.ramp(t, 0.80, 1.0, 0.0, 0.6), c, (0.48, 0.68, 0.67))
    a = m("MULTIPLY", n.ramp(m("ADD", q, m("MULTIPLY", layer, -0.03)), 0.36, 0.50, 0.25, 1.0), n.ramp(m("ADD", m("ABSOLUTE", side), m("MULTIPLY", fine, 0.35)), 0.88, 1.18, 1.0, 0.0))
    return glass(n, c, a)


def _spray():
    n = Nodes("grotto.spray")
    f = facing(n)
    cloud = n.ramp(n.noise(0.9, 7, 0.62, warp=0.8), 0.36, 0.66)
    return glass(n, (0.42, 0.66, 0.64), n.math("MULTIPLY", n.math("MULTIPLY", n.ramp(f, 0.25, 1.0), cloud), n.math("MULTIPLY", n.attr("dense"), 0.36)))


def _shaft():
    n = Nodes("grotto.shaft")
    m = n.math
    u, t = m("ABSOLUTE", n.attr("side")), n.attr("t")
    a = m("MULTIPLY", n.ramp(u, 0.15, 1.0, 1.0, 0.0), m("MULTIPLY", n.ramp(t, 0.0, 0.18), n.ramp(t, 0.35, 1.0, 1.0, 0.0)))
    e, k = n.new("ShaderNodeEmission"), n.new("ShaderNodeAddShader")
    e.inputs[0].default_value = (0.16, 0.42, 0.34, 1)
    n.put(e.inputs[1], m("MULTIPLY", m("MULTIPLY", a, n.attr("k")), 0.42))
    n.t.links.new(n.new("ShaderNodeBsdfTransparent").outputs[0], k.inputs[0])
    n.t.links.new(e.outputs[0], k.inputs[1])
    return shade(n, k.outputs[0])


def foliage(name, light, dark):
    """Leaf in two gouache tones that change from plant to plant; both faces alike."""
    n = matte(Nodes(name))
    q = n.math("ADD", n.math("MULTIPLY", n.random(), 0.5), n.math("MULTIPLY", n.noise(5.0, 3), 0.5))
    n.bsdf.inputs["Transmission Weight"].default_value = 0.0
    return n.done(n.mix(n.ramp(q, 0.30, 0.65), dark, light), 0.6)


def _air():
    n = Nodes("grotto.air")
    e = n.new("ShaderNodeEmission")
    n.put(e.inputs[0], field(n))
    return shade(n, e.outputs[0])


def _halo():
    """Light in the air round a flame: strongest in the middle of the ball, nothing at its rim."""
    n = Nodes("grotto.halo")
    f = facing(n)
    r = n.math("SQRT", n.math("SUBTRACT", 1.0, n.math("MULTIPLY", f, f), clamp=True))
    e, a = n.new("ShaderNodeEmission"), n.new("ShaderNodeAddShader")
    e.inputs[0].default_value = (1.0, 0.62, 0.16, 1)
    n.put(e.inputs[1], n.math("MULTIPLY", n.math("POWER", n.math("SUBTRACT", 1.0, r, clamp=True), 2.2), 0.34))
    n.t.links.new(n.new("ShaderNodeBsdfTransparent").outputs[0], a.inputs[0])
    n.t.links.new(e.outputs[0], a.inputs[1])
    return shade(n, a.outputs[0])


def _wax():
    """Wax lit through from the flame above it."""
    n = matte(own("grotto.wax"))
    c = n.mix(n.ramp(n.height(), 1.02, 1.26), (0.46, 0.38, 0.24), (0.86, 0.68, 0.36))
    n.put(n.bsdf.inputs["Emission Color"], c)
    n.bsdf.inputs["Emission Strength"].default_value = 0.55
    return n.done(c, 0.5)


def _flame():
    n = Nodes("grotto.flame")
    e = n.new("ShaderNodeEmission")
    n.put(e.inputs[0], n.mix(n.ramp(facing(n), 0.25, 0.85), (1.0, 0.33, 0.03), (1.0, 0.82, 0.28)))
    e.inputs[1].default_value = 1.2
    return shade(n, e.outputs[0])


def _water():
    """Brown-olive water: a faint broken mirror, pale lines along the shore, gold glitter down one line of sight."""
    n = Nodes("grotto.water")
    m = n.math
    s = n.new("ShaderNodeSeparateXYZ")
    n.put(s.inputs[0], n.pos)
    x, y, shore = s.outputs["X"], s.outputs["Y"], n.attr("shore")
    far = m("DIVIDE", x, y)
    row = m("DIVIDE", 1.0, y)                             # even in the picture, so that strokes keep their size on the canvas
    canvas = n.new("ShaderNodeCombineXYZ")
    n.put(canvas.inputs[0], m("MULTIPLY", far, 9.0))
    n.put(canvas.inputs[1], m("MULTIPLY", row, 420.0))
    stroke = n.noise(1.0, 4, 0.55, canvas.outputs[0], 0.3)
    wash = n.noise(0.10, 4, 0.55, n.scaled(1, 0.6, 1), 0.6)
    lit = m("MULTIPLY", n.ramp(m("ABSOLUTE", m("SUBTRACT", far, 0.12)), 0.0, 0.38, 1.0, 0.0), n.ramp(y, 12.0, 22.0, 0.7, 1.0))
    c = n.mix(m("ADD", m("MULTIPLY", lit, 0.75), m("MULTIPLY", wash, 0.35), clamp=True), (0.011, 0.012, 0.0095), (0.058, 0.040, 0.015))
    c = n.mix(n.ramp(y, 34, 60, 0.0, 0.8), c, (0.012, 0.016, 0.016))
    c = n.mix(n.ramp(shore, 0.0, 0.5, 0.55, 0.0), c, (0.16, 0.13, 0.08))
    wander = m("ADD", shore, m("MULTIPLY", n.noise(0.5, 3, 0.5), 0.8))
    lines = 0.0
    for at, width in ((0.75, 0.020), (1.02, 0.014), (1.5, 0.012)):
        lines = m("MAXIMUM", lines, n.ramp(m("ABSOLUTE", m("SUBTRACT", wander, at)), width, width * 2.2, 1.0, 0.0))
    c = n.mix(m("MULTIPLY", lines, n.ramp(n.noise(0.45, 3), 0.46, 0.54, 0.0, 0.5)), c, (0.25, 0.27, 0.23))
    churn = m("EXPONENT", m("MULTIPLY", m("ADD", m("POWER", m("DIVIDE", m("SUBTRACT", x, 14.6), 5.0), 2.0), m("POWER", m("DIVIDE", m("SUBTRACT", y, 35.6), 4.6), 2.0)), -1.0))
    curl = n.new("ShaderNodeCombineXYZ")
    n.put(curl.inputs[0], m("MULTIPLY", far, 16.0))
    n.put(curl.inputs[1], m("MULTIPLY", row, 1300.0))
    c = n.mix(m("MULTIPLY", churn, 0.55), c, (0.030, 0.075, 0.080))
    c = n.mix(n.ramp(m("ADD", n.noise(1.0, 3, 0.5, curl.outputs[0], 0.4), m("MULTIPLY", churn, 0.28)), 0.74, 0.79), c, (0.24, 0.42, 0.42))
    d, g, k = n.new("ShaderNodeEmission"), n.new("ShaderNodeBsdfGlossy"), n.new("ShaderNodeMixShader")
    band = n.ramp(m("ABSOLUTE", m("SUBTRACT", far, 0.119)), 0.012, 0.062, 1.0, 0.0)
    span = m("MULTIPLY", n.ramp(y, 13.4, 15.5), n.ramp(y, 24.0, 31.0, 1.0, 0.0))
    dash = n.new("ShaderNodeCombineXYZ")
    n.put(dash.inputs[0], m("MULTIPLY", far, 26.0))
    n.put(dash.inputs[1], m("MULTIPLY", row, 1500.0))
    spark = m("GREATER_THAN", n.noise(1.0, 2, 0.5, dash.outputs[0]), n.ramp(m("MULTIPLY", band, span), 0.0, 1.0, 0.80, 0.580))
    c = n.mix(m("MULTIPLY", m("MULTIPLY", band, span), 0.25), c, (0.30, 0.15, 0.03))
    c = n.mix(spark, c, (0.92, 0.55, 0.12))
    n.put(d.inputs[0], c)
    g.inputs["Color"].default_value = (0.58, 0.68, 0.66, 1)
    g.inputs["Roughness"].default_value = 0.05
    n.put(g.inputs["Normal"], n.bump(m("ADD", stroke, m("MULTIPLY", n.noise(1.6, 3, 0.5, n.scaled(0.5, 1.6, 1)), 0.5)), 0.06))
    n.put(k.inputs[0], n.math("MULTIPLY", n.ramp(spark, 0, 1, 1, 0), 0.32))
    n.t.links.new(d.outputs[0], k.inputs[1])
    n.t.links.new(g.outputs[0], k.inputs[2])
    return shade(n, k.outputs[0])


def _sand():
    n = matte(Nodes("grotto.sand"))
    wash, fine = n.noise(0.55, 5, 0.6, n.scaled(0.6, 1.8, 1), 0.7), n.noise(26.0, 3, 0.6)
    c = n.mix(n.ramp(wash, 0.40, 0.60), (0.46, 0.44, 0.42), (0.68, 0.65, 0.55))
    c = n.mix(n.ramp(n.noise(7.0, 2, 0.5), 0.70, 0.73, 0.0, 0.7), c, (0.16, 0.13, 0.10))
    c = n.mix(n.ramp(n.attr("wet"), 0.02, 0.22, 0.8, 0.0), c, (0.20, 0.17, 0.12))
    return n.done(c, 0.95, n.bump(n.math("ADD", wash, n.math("MULTIPLY", fine, 0.12)), 0.04))


def _fret():
    """Black-brown faces, rose where a band shows its thickness."""
    n = matte(own("grotto.fret"))
    s = n.new("ShaderNodeSeparateXYZ")
    n.put(s.inputs[0], n.new("ShaderNodeTexCoord").outputs["Normal"])
    flat = n.ramp(n.math("ABSOLUTE", s.outputs["Y"]), 0.55, 0.85)
    n.bsdf.inputs["Specular IOR Level"].default_value = 0.0
    q = n.noise(1.2, 4, 0.6)
    c = n.mix(flat, n.mix(q, (0.26, 0.120, 0.095), (0.42, 0.22, 0.175)), n.mix(q, (0.007, 0.0045, 0.004), (0.017, 0.009, 0.0075)))
    return n.done(c, 0.7)


RECIPES = {
    "red_z": lambda: wood("grotto.red_z", (0.350, 0.078, 0.052), (0.150, 0.028, 0.019)),
    "red_x": lambda: wood("grotto.red_x", (0.350, 0.078, 0.052), (0.150, 0.028, 0.019), 0, arris=0.5),
    "red_y": lambda: wood("grotto.red_y", (0.350, 0.078, 0.052), (0.150, 0.028, 0.019), 1, arris=0.5),
    "dull": lambda: wood("grotto.dull", (0.060, 0.014, 0.011), (0.026, 0.008, 0.007)),
    "plaster": lambda: brushed("grotto.plaster", (0.33, 0.27, 0.19), (0.19, 0.155, 0.115), 1.6, 0.9, 0.4, bump=0.004, wear=0.0),
    "plaque": lambda: brushed("grotto.plaque", (0.115, 0.070, 0.028), (0.060, 0.038, 0.016), 3.0, 0.6, 0.12),
    "tile": lambda: brushed("grotto.tile", (0.084, 0.066, 0.039), (0.022, 0.024, 0.022), 1.0, 0.62, 0.16, (3.4, 0.35, 0.35), 0.006, 0.6),
    "tile_end": lambda: brushed("grotto.tile_end", (0.26, 0.265, 0.225), (0.070, 0.075, 0.066), 5.0, 0.6, 0.10),
    "ridge": lambda: brushed("grotto.ridge", (0.072, 0.065, 0.042), (0.022, 0.022, 0.018), 1.6, 0.6, 0.2),
    "horn": lambda: brushed("grotto.horn", (0.085, 0.077, 0.050), (0.020, 0.020, 0.016), 2.6, 0.55, 0.2, (1, 1, 0.5), wear=0.2),
    "slat": lambda: brushed("grotto.slat", (0.090, 0.105, 0.115), (0.035, 0.042, 0.052), 4.0, 0.7, 0.05),
    "block": lambda: brushed("grotto.block", (0.36, 0.28, 0.19), (0.20, 0.155, 0.11), 5.0, 0.8, 0.05),
    "gold": lambda: brushed("grotto.gold", (0.46, 0.31, 0.095), (0.13, 0.085, 0.028), 3.0, 0.4, 0.15),
    "timber_z": lambda: wood("grotto.timber_z", (0.210, 0.052, 0.036), (0.050, 0.014, 0.011), 2, 0.7, 4.0, 1.6, 0.6, 0.06, (22, 46), 0.30, 0.05),
    "timber_x": lambda: wood("grotto.timber_x", (0.075, 0.021, 0.015), (0.018, 0.007, 0.006), 0, 0.7, 4.0, 1.6, 0.6, 0.06, None, 0.30, 0.05),
    "arch": lambda: wood("grotto.arch", (0.230, 0.056, 0.038), (0.066, 0.017, 0.013), None, 0.7, 4.0, 1.6, 0.0, 0.025, (17, 35), 0.35, 0.05),
    "under": lambda: wood("grotto.under", (0.060, 0.038, 0.058), (0.026, 0.018, 0.028), 0, 0.7, 2.2, 1.0, 0.4),
    "ball": lambda: brushed("grotto.ball", (0.20, 0.165, 0.085), (0.055, 0.050, 0.030), 0.9, 0.9, 0.6, bump=0.12),
    "stand": lambda: brushed("grotto.stand", (0.30, 0.205, 0.090), (0.080, 0.058, 0.030), 5.0, 0.36, 0.05, bump=0.001, wear=0.6, metal=0.9),
    "wax": _wax,
    "ring": lambda: brushed("grotto.ring", (0.20, 0.25, 0.25), (0.10, 0.13, 0.13), 2.0, 0.9, 0.01, wear=0),
    "rock_near": lambda: rock("grotto.rock_near", (0.0045, 0.0055, 0.014), (0.017, 0.023, 0.052), (0.058, 0.070, 0.165), glint=(0.120, 0.150, 0.330),
                              gloom=[((2260, 120), (420, 330), 0.93), ((2330, 560), (190, 420), 0.80), ((1930, 60), (240, 170), 0.75), ((1960, 900), (70, 110), 0.7)]),
    "rock_slope": lambda: rock("grotto.rock_slope", (0.0055, 0.0075, 0.020), (0.022, 0.030, 0.068), (0.072, 0.090, 0.200), grain=3.0, glint=(0.150, 0.185, 0.370),
                               gloom=[((2330, 1180), (260, 260), 0.75), ((2330, 1000), (150, 120), 0.5)]),
    "rock_middle": lambda: rock("grotto.rock_middle", (0.006, 0.010, 0.024), (0.020, 0.036, 0.075), (0.064, 0.118, 0.165), 0.10, glint=(0.120, 0.240, 0.265)),
    "rock_left": lambda: rock("grotto.rock_left", (0.007, 0.012, 0.032), (0.022, 0.036, 0.088), (0.055, 0.082, 0.175), 0.08, grain=6.0, gloom=[((60, 1050), (420, 230), 0.45)]),
    "rock_far": lambda: rock("grotto.rock_far", (0.003, 0.0055, 0.013), (0.0095, 0.019, 0.042), (0.034, 0.062, 0.110), 0.04, grain=8.0, glint=(0.055, 0.135, 0.170),
                             gloom=[((40, 330), (260, 260), 0.7), ((1150, 120), (330, 230), 0.7), ((640, 40), (150, 130), 0.6)]),
    "rock_deep": lambda: rock("grotto.rock_deep", (0.004, 0.034, 0.036), (0.013, 0.074, 0.068), (0.045, 0.205, 0.165), 0.32, (-0.1, 0.05, 0.98), 11.0, 0.15, (0.300, 0.700, 0.520),
                              gloom=[((1470, 330), (130, 190), 0.65), ((1760, 520), (200, 110), 0.45)]),
    "rock_veil": lambda: rock("grotto.rock_veil", (0.004, 0.030, 0.034), (0.010, 0.060, 0.060), (0.024, 0.120, 0.105), 0.55, (-0.1, 0.05, 0.98), 11.0),
    "leaf_blue": lambda: foliage("grotto.leaf_blue", (0.040, 0.070, 0.060), (0.007, 0.018, 0.021)),
    "leaf_green": lambda: foliage("grotto.leaf_green", (0.034, 0.060, 0.044), (0.009, 0.020, 0.018)),
    "leaf_dusk": lambda: foliage("grotto.leaf_dusk", (0.040, 0.052, 0.078), (0.012, 0.016, 0.028)),
    "leaf_wine": lambda: foliage("grotto.leaf_wine", (0.070, 0.040, 0.046), (0.022, 0.013, 0.018)),
    "grass": lambda: foliage("grotto.grass", (0.090, 0.095, 0.050), (0.026, 0.036, 0.026)),
    "dry": lambda: foliage("grotto.dry", (0.190, 0.185, 0.125), (0.060, 0.080, 0.065)),
    "reed": lambda: foliage("grotto.reed", (0.062, 0.070, 0.048), (0.022, 0.032, 0.028)),
    "seed": lambda: foliage("grotto.seed", (0.300, 0.165, 0.080), (0.130, 0.068, 0.036)),
    "stem": lambda: foliage("grotto.stem", (0.030, 0.036, 0.026), (0.012, 0.016, 0.013)),
    "bloom": lambda: foliage("grotto.bloom", (0.45, 0.42, 0.48), (0.30, 0.27, 0.34)),
    "stream": _stream, "fall": _fall, "spray": _spray, "shaft": _shaft, "foam": lambda: glass(Nodes("grotto.foam"), (0.62, 0.84, 0.82), 1.0),
    "air": _air, "flame": _flame, "halo": _halo, "water": _water, "sand": _sand, "fret": _fret,
}
for _k, _make in RECIPES.items():
    material(f"grotto.{_k}")(_make)
