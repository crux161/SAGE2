"""The citadel's walls, roofs and courts, after the owner's plan (three rings, 17 parts) and pen elevation.

The massing is a list of overlapping battered blocks, tallest right of centre. Blocks know their own
solids, so windows, dots and roof clutter only appear where no other building stands.
"""
import math

import numpy as np

import core
from core import Geo, fbm, rect
from arch_parts import (Block, Kit, crane, gallery, hall, hip_roof, inside, ragged, ring, scaffold, stair)

SPIRE_Z = 82.0                    # clear 26 x 26 m terrace round core.SPIRE for the twin-spired tower
FORE_Z = core.COURT_Z             # south forecourt
TERRACE_Z = 132.0                 # the long horizontal terrace behind the front blocks
COURTS = dict(sw=(-94, -78, -26, -36, 84.0), se=(48, -76, 100, -32, 88.0), ne=(48, 50, 100, 94, 92.0), nw=(-96, 50, -20, 94, 90.0))
GARDENS = [(-88.0, -71.0, -52.0, -45.0, 84.0), (-84.0, 60.0, -48.0, 84.0, 90.0)]
ROOF_SPOTS, FLAG_POINTS = [], []
HALLS = [(135, -123, 32, 28), (127.5, 127.5, 38, 38), (-129.5, 124.5, 44, 36), (-137, -137, 24, 18), (12, -54, 54, 30), (-77, 27, 34, 26),
         (15, 79, 42, 21), (94, 12, 17, 42), (19, 8, 39, 41), (-75, 0, 7, 6), (-46, 20, 7, 6), (30, 38, 7, 6), (73, 26, 7, 6)]   # x, y, width, depth


def _on_ground(name, poly, top, lift=4.0, deep=12, **kw):
    """Block standing on the rock: stone up to `lift` above the highest ground, footings `deep` below the lowest."""
    p = np.asarray(rect(*poly) if np.ndim(poly) == 1 else poly, float)
    s = np.linspace(0, 1, 12)[:, None]
    edge = np.concatenate([p[i - 1] + (p[i] - p[i - 1]) * s for i in range(len(p))])
    h = core.ground(edge[:, 0], edge[:, 1])
    return Block(name, p, float(np.clip(h.max(), 40, 56)) + lift, top, base=float(max(h.min(), -14)) - deep, **kw)


def blocks():
    """The massing. Numbers are footprint x0, y0, x1, y1 and top height; comments give the plan's zones."""
    G, B, out = _on_ground, Block, []
    add = out.append
    # --- Outer ring, south-west: waterfall front, bastion (02) and the wing that carries the twin spires (03)
    add(G("low_front", (-80, -153, -31, -122), 74, 5, rows=2, band=2.6, bay=3.7, double=True))
    add(G("low_front_b", (-37, -147, -22, -124), 66, 3, rows=1, band=1.8, bay=3.4))
    add(G("sw_bastion", (-159, -158, -104, -112), 69, 5, rows=2, band=2.4, bay=4.2))
    add(G("sw_step", (-112, -150, -76, -110), 63, 3, rows=1, band=1.8))
    add(G("spire_wing", (-161, -116, -94, -64), SPIRE_Z + .1, 6, rows=3, band=3.2, double=True))
    add(G("west_a", (-158, -70, -102, -22), 90, 5, rows=3, band=2.8, bay=3.8))
    add(G("west_b", (-164, -28, -100, 27), 98, 7, rows=4, band=3.4, bay=4.3, double=True))
    add(G("west_bt", (-168, -4, -152, 10), 86, 4, rows=1, band=2.0, style="slit"))
    add(G("west_c", (-158, 22, -101, 92), 91, 5, rows=3, band=2.8, bay=4.0))
    # --- North side: bastions 04 and 01, wing 06/07
    add(G("nw_bastion", (-163, 86, -96, 163), 97, 6, rows=3, band=3.2, double=True, corner=None))
    add(G("north_a", (-100, 101, -38, 159), 99, 5, rows=3, band=2.8))
    add(G("north_b", (-44, 96, 36, 165), 109, 7, rows=4, band=3.6, double=True, bay=4.4))
    add(G("north_bt", (-12, 154, 6, 170), 94, 4, rows=2, band=2.2, style="slit"))
    add(G("north_c", (30, 101, 96, 158), 101, 5, rows=3, band=2.8, bay=3.8))
    add(G("ne_bastion", (92, 92, 163, 163), 99, 6, rows=3, band=3.2, double=True, corner=None))
    # --- East side: 09 over the sea gate, stub beside the breach, south-east bastion 08
    add(G("east_a", (101, -100, 160, -58), 90, 5, rows=3, band=2.8, bay=3.9))
    add(Block("east_gate", (99, -62, 163, -16), 50, 98, base=45, rows=4, band=3.4, bay=4.2, double=True, skip=()))
    add(G("east_b", (101, -20, 159, 24), 91, 5, rows=3, band=2.8, bay=4.1))
    add(G("se_bastion", (99, -161, 163, -96), 79, 5, rows=2, band=3.0, double=True, corner=None))
    # --- South front of the middle ring (10-12): the tall overlapping row in the sketch
    add(G("front_0", (-100, -106, -56, -74), 91, 4, rows=3, band=2.6))
    add(G("front_1", (-62, -108, -22, -72), 98, 4, rows=3, band=3.0, bay=3.6))
    add(G("front_2", (-28, -113, 34, -74), 105, 5, rows=3, band=3.8, bay=4.5, double=True, medals=6.5))
    add(G("front_3", (29, -108, 86, -72), 101, 4, rows=4, band=3.2, bay=3.6))
    zig = [(80, -106), (88, -114), (95, -107), (102, -113.5), (108, -106), (108, -74), (80, -74)]
    add(G("front_4", zig, 102.5, 4, rows=4, band=3.2, bay=3.4))
    # --- Courts of the middle ring (solid ground at four levels)
    for k, (x0, y0, x1, y1, z) in COURTS.items():
        add(B(f"court_{k}", (x0 - 5, y0 - 4, x1 + 5, y1 + 5), 45, z, "ashlar", .0, 40, 0, 0, roof="flags", clutter=1, corner=None, parapet=False))
    # --- Halls on the axes
    add(B("south_base", (-24, -78, 48, -30), 84, 105.5, "lime", .08, 70, 2.4, 2, corner=None, clutter=0, roof="flags"))
    add(B("west_base", (-99, 2, -54, 52), 84, 108, "lime", .09, 70, 2.6, 3, corner=None, clutter=0, roof="flags"))
    # --- The climbing steps left of the crown
    add(B("step_a", (-100, -38, -55, 8), 82, 149, "lime", .10, 60, 4.0, 4, 3.6, double=True))
    add(B("step_b", (-64, -34, -26, 28), 82, 164, "lime", .10, 60, 4.2, 4, 3.7, double=True, medals=5.5))
    # --- The great terrace: one unbroken horizontal, with arms for the north and east halls
    podium = [(-42, -36), (72, -36), (72, -30), (110, -30), (110, 50), (74, 50), (74, 60), (48, 60), (48, 100), (-18, 100), (-18, 60), (-42, 60)]
    add(B("podium", podium, 82, TERRACE_Z, "lime", .10, 60, 2.2, 2, 4.6, "slit", roof="flags", corner=None))
    # A cascade of small houses climbs the blank face of the terrace: the way up to the crown.
    for i, (x0, y0, x1, y1, t) in enumerate(((88, -64, 105, -45, 98), (75, -60, 92, -40, 106.5), (63, -55, 80, -34, 115), (51, -50, 68, -32, 123.5))):
        add(B(f"cascade_{i}", (x0, y0, x1, y1), 87, t, "saffron" if i == 2 else "lime", .07, 80, 1.7, 2, 3.3, seed=20 + i, clutter=0))
    add(B("butt_e", (102, 14, 118, 30), 88, 124, "lime", .13, 80, 2.0, 2, 3.4, "slit", corner=None))
    add(B("butt_e2", (102, -22, 114, -10), 88, 116, "lime", .13, 80, 1.8, 1, 3.4, "slit", corner=None))
    add(B("butt_n", (-24, 92, -8, 106), 92, 121, "lime", .12, 80, 2.0, 2, 3.4, "slit", corner=None))
    add(B("butt_w", (-48, 34, -36, 54), 88, 123, "lime", .11, 80, 2.0, 2, 3.4, "slit", corner=None))
    # --- The crown: red palace between white shoulders
    add(B("crown_l", (-33, -18, 0, 42), TERRACE_Z, 172, "lime", .10, TERRACE_Z - 2, 4.2, 4, 3.8, double=True, dry=5))
    add(B("crown", (-9, -23, 46, 48), TERRACE_Z, 180, "oxblood", .10, TERRACE_Z - 2, 5.2, 6, 4.6, "palace", double=True, medals=5.0, corner="banner", dry=5))
    add(B("crown_r", (40, -17, 67, 44), TERRACE_Z, 177, "lime", .10, TERRACE_Z - 2, 4.4, 4, 3.7, double=True, medals=5.5, dry=5))
    add(B("crown_e", (60, -11, 84, 36), TERRACE_Z, 172, "lime", .11, TERRACE_Z - 2, 4.0, 4, 3.8, double=True, dry=5))
    add(B("crown_n", (4, 38, 34, 58), TERRACE_Z, 160, "saffron", .09, TERRACE_Z - 2, 3.4, 3, 4.2, "palace", medals=5.0, corner="banner", dry=5))
    # --- Upper storeys that keep the outer ring from running level
    add(B("up_west", (-141, -20, -111, 14), 97.9, 109, "lime", .07, 96, 2.4, 2, 3.7, double=True, dry=99))
    add(B("up_north", (-90, 109, -57, 148), 98.9, 113, "lime", .07, 97, 2.6, 2, 3.8, dry=99))
    add(B("up_north_b", (-6, 112, 25, 146), 108.9, 118, "saffron", .06, 107, 2.2, 1, 4.0, dry=99, medals=5, corner="banner"))
    add(B("up_east", (109, -93, 137, -64), 89.9, 102, "lime", .07, 88, 2.4, 2, 3.6, dry=99))
    # --- Penthouses that break the flat tops
    add(B("pent_a", (-88, -26, -70, -8), 148.9, 155, "lime", .05, 147, 1.4, 1, 3.4, corner=None, dry=99))
    add(B("pent_b", (-54, -8, -38, 14), 163.9, 171, "saffron", .05, 162, 1.6, 1, 3.6, corner="banner", medals=4, dry=99))
    add(B("pent_c", (-26, 8, -12, 28), 171.9, 177.5, "lime", .05, 170, 1.3, 1, 3.4, corner=None, dry=99))
    add(B("pent_r", (48, 10, 60, 32), 176.9, 183, "saffron", .05, 175, 1.5, 1, 3.6, corner="banner", dry=99))
    # --- Lodges leaning on the feet of the big walls, for scale
    lodges = [(-171, -57, -156, -44, 62, 58), (-172, -78, -158, -66, 57, 40), (-174, 40, -156, 58, 70, 71), (-172, 56, -157, 74, 63, 72),
              (-60, 158, -44, 172, 73, 73), (44, 156, 62, 171, 72, 74), (60, 155, 72, 168, 66, 75), (-120, -170, -104, -157, 54, 76),
              (110, -172, 126, -158, 58, 77), (124, -169, 138, -157, 53, 78), (86, 157, 100, 170, 78, 80),
              (14.5, -152, 29, -141, 53.5, 81), (29, -150, 38, -141, 51.5, 82)]
    for i, (x0, y0, x1, y1, t, sd) in enumerate(lodges):
        add(G(f"lodge_{i}", (x0, y0, x1, y1), t, 1.5 if y0 != -152 and y0 != -150 else -1.0, deep=24 if i == 0 else 12, rows=2 if t > 60 else 1, band=1.5, bay=3.3, mat="saffron" if i in (4, 9) else "lime", batter=.07, seed=sd, corner="drum" if x1 - x0 > 15 else None))
    return out


def forecourt(g, kit):
    """South forecourt with the gate at the stair head, stair block on the left, diagonal ramp on the right."""
    z = FORE_Z
    floor = [(-36, -155), (100, -155), (100, -100), (-80, -100), (-80, -124), (-36, -124)]
    core.battered(g, core.offset_poly(floor, -.15 * 34), z - 34, z, "plinth", .15, None, .2, 3.0)
    g.add([(x, y, z) for x, y in floor], [tuple(range(6))], "flags")
    for x0, x1 in ((-22, -13), (9.5, 99)):                                      # parapet, open where the stair arrives
        g.box((x0, -155, z - .3), (x1, -154.2, z + 1.1), "white_trim")
        g.box((x0 - .1, -155.15, z + 1.1), (x1 + .1, -154.05, z + 1.28), "slate")
    # Left: broad steps climbing west between the low front and the tall row, to a landing portal.
    stair(g, (-26, -115, z), (-68, -115, 67), 9.5, "ashlar", "white", 14)
    g.box((-86, -121, 40), (-68, -109, 67), "ashlar")
    kit.put("portal", (-84.9, -115, 67), math.pi / 2)
    # Right: the triangular ramp-stair, every tread running back from the diagonal.
    x0, x1, yb, n = 40.0, 97.0, -106.0, 120
    xs, hs = np.linspace(x0, x1, n + 1), np.linspace(z, 69, n + 1)
    front = lambda x: yb - 4 - (x - x0) / (x1 - x0) * 40
    v, f = [], []
    for i in range(n):
        a, b, h0, h1 = xs[i], xs[i + 1], hs[i], hs[i + 1]
        k = len(v)
        v += [(a, front(a), h0), (a, yb + 3, h0), (a, yb + 3, h1), (a, front(a), h1), (b, front(b), h1), (b, yb + 3, h1)]
        f += [(k + 1, k, k + 3, k + 2), (k + 3, k + 4, k + 5, k + 2)]
    g.add(v, f, "ashlar")
    m = np.array([(x, front(x) - .5) for x in xs])
    low = np.stack([np.c_[m - (0, .6), hs * 0 + z - 6], np.c_[m, hs + 1.0]])
    g.grid(low, "white", False, np.stack([hs - z + 7, hs * 0]), np.stack([hs * 0, hs - z + 7]))
    for o0, o1, h0, h1, mt in ((-.15, .75, 1.0, 1.2, "slate"), (.55, .56, -.2, 1.0, "white")):
        a, b = np.c_[m + (0, o0), hs], np.c_[m + (0, o1), hs]
        g.grid(np.stack([a + (0, 0, h1), b + (0, 0, h1)]), mt, False)
        g.grid(np.stack([a + (0, 0, h0), a + (0, 0, h1)]), mt, False)
        g.grid(np.stack([b + (0, 0, h1), b + (0, 0, h0)]), mt, False)
    g.box((97, -150.5, z - 6), (106, -103, 69), "ashlar")
    g.box((97, -151, z - 6), (106, -150.4, 70.0), "lime")
    g.box((96.9, -151.15, 70.0), (106, -150.25, 70.2), "slate")
    kit.put("portal", (102.4, -124, 69), -math.pi / 2)
    w = core.Wall((40, -110.5), (97, -150.5), (40, -110.5), (97, -150.5), z, z + 20)
    for u in (30, 37, 44, 51, 58):                                                # storerooms under the ramp
        kit.on("door", w, u, z + .2, .55, .95)
    for u in (41, 48, 55, 62):
        kit.on("slit", w, u, z + 7.5, .6)
    # Gate: two battered piers, a deep lintel, a columned upper room under a curved roof.
    for s in (-1, 1):
        x = sorted((s * 3.9, s * 13.5))
        core.battered(g, rect(x[0], -152, x[1], -138), z - 2, 60, "lime", .07, "flags", .05)
        ring(g, rect(x[0] + 1, -151, x[1] - 1, -139), .55, .6, 57.6, 59.6, "penma", foot=.1)
        ring(g, rect(x[0] + 1, -151, x[1] - 1, -139), .95, .6, 59.6, 59.85, "slate")
        ring(g, rect(x[0] + 1, -151, x[1] - 1, -139), .65, .6, 57.35, 57.6, "white_trim")
        kit.put("std", (s * 8.7, -151.5, 53.2), 0)
    g.box((-4.4, -150.6, 54.2), (4.4, -139.4, 55.4), "timber_red")
    g.box((-4.4, -150.9, 55.4), (4.4, -139.1, 55.8), "gilt")
    g.box((-4.4, -150.4, 55.8), (4.4, -139.6, 60), "oxblood")
    for x in (-2.6, 0, 2.6):
        kit.put("medal", (x, -150.45, 57.6), 0, .85)
    for s in (-1, 1):                                                              # leaves standing open
        g.box((s * 3.7 - .15, -146.5, z), (s * 3.7 + .15, -143, 54), "timber_red")
    top = hall(g, kit, 0, -145, 20, 9.5, 60.1, 3.4, 4.6, "glaze", "white", over=2.4, step=3.3, lift=1.5)
    FLAG_POINTS.append((0.0, -145.0, top))
    ROOF_SPOTS.extend([(-10.0, -133.0, z), (19.0, -131.0, z), (48.0, -138.0, z), (0.0, -118.0, z), (62.0, -146.0, z), (-76.0, -115.0, 67.0)])
    gallery(g, kit, (-25, -116), (-7, -116), z, 1)
    gallery(g, kit, (12, -116), (30, -116), z, 1)
    # North gate, where the road from the plains arrives.
    kit.put("portal", (-3, 171.4, 54.0), math.pi, 1.5)
    # Processional way from the gate to the great doors, and two incense ovens beside it.
    for k, yy in enumerate(np.arange(-153.5, -122, 1.55)):
        for j, xx in enumerate((-2.6, 0, 2.6)):
            g.box((xx - 1.26, yy + .05 * j, z - .3), (xx + 1.26, yy + 1.5 + .05 * j, z + .05 + .015 * ((k * 3 + j) % 4)), "ashlar")
    for xx in (-4.1, 3.9):
        g.box((xx, -153.5, z - .3), (xx + .22, -122, z + .09), "white_trim")
    kit.put("oven", (-9, -128, z), .1)
    kit.put("oven", (13, -127, z), -.15)
    for x in np.arange(-19, 36, 5.5):                                                  # a bench along the gallery foot
        if abs(x - 2) > 9:
            g.box((x - 2.2, -121.2, z), (x + 2.2, -120.4, z + .5), "ashlar")
    # Great doors of the front row.
    kit.put("portal", (2, -114.1, z + 1.6), 0, 1.7)
    stair(g, (2, -121.5, z), (2, -116.2, z + .6), 13, "ashlar", "ashlar", 3, .2, .1)


def sea_gate(g, kit):
    """The east wall strides over the tidal cove: a masonry arch 26 m wide and 17 m high lines the cave mouth
    (the rock and the cave belong to terrain.py), with a hoist stage over the water above it."""
    y0, y1, yc, z1, half = -70.0, -13.0, core.SEA_GATE[1], 47.0, 13.0
    X = lambda z: 166.6 + .15 * (z1 - z)                                              # battered face
    ys = np.concatenate([np.linspace(y0, yc - half, 14)[:-1], [yc - half - .001], yc - half * np.cos(np.linspace(0, math.pi, 41)),
                         [yc + half + .001], np.linspace(yc + half, y1, 14)[1:]])
    crown = 6 + 11.0 * np.clip(1 - np.abs((ys - yc) / half) ** 2.3, 0, 1) ** .5
    arch = np.where(np.abs(ys - yc) <= half, crown, -14.0)
    z = arch + (z1 - arch) * np.linspace(0, 1, 30)[:, None]
    Y = np.broadcast_to(ys, z.shape)
    g.grid(np.stack([X(z) + .3 * fbm(Y / 4, z / 4, 3, 4), Y, z], -1), "plinth", True)
    back = 160.0
    g.grid(np.stack([z * 0 + back, Y, z], -1)[:, ::-1], "plinth", True)
    k = np.abs(ys - yc) <= half
    ry, rz = np.r_[yc - half, ys[k], yc + half], np.r_[-14, arch[k], -14]
    g.grid(np.stack([np.c_[X(rz) + .1, ry, rz], np.c_[rz * 0 + back, ry, rz]]), "ashlar", False)
    for i, a in enumerate(np.linspace(-math.pi / 2, math.pi / 2, 31)):                  # voussoirs, alternately long
        y, h = yc + half * math.sin(a), 6 + 11 * max(math.cos(a), 0) ** .87
        m = core.Matrix.Translation((X(h) - .2, y, h)) @ core.Matrix.Rotation(-a, 4, "X")
        g.box((-1.0, -.69, -.05), (.9 if i != 15 else 1.4, .69, 2.9 if i == 15 else 2.3 - .5 * (i % 2)), "ashlar", m)
    for sg in (-1, 1):                                                                 # quoined jambs down into the tide
        for j, h in enumerate(np.arange(-10, 6, 1.6)):
            w = 2.4 if j % 2 else 1.6
            a, b = sorted((yc + sg * (half - .06), yc + sg * (half + w)))
            g.box((X(h) - 1.2, a, h), (X(h) + .75, b, h + 1.52), "ashlar")
    g.box((160, y0, z1 - .1), (X(z1) + .5, y1, z1 + .3), "coping")
    ledge = X(z1) + .5
    for h in (24.0, 36.5):                                                              # string courses and drain slots
        g.box((X(h) - 1, y0, h), (X(h) + .55, y1, h + .55), "ashlar")
    for yy in np.arange(y0 + 5, y1 - 2, 5.7):
        g.box((X(31) - 1, yy - .3, 30), (X(31) + .32, yy + .3, 31.5), "void")
    for c in (yc - 21.5, yc + 21.5):                                                     # piers taking the arch's thrust
        core.battered(g, rect(158, c - 3.6, X(-14) + 3.2, c + 3.6), -14, 41, "plinth", .10, "coping", .25, 2)
    for y, sd in ((y0, 0), (y1, 1)):                                                     # returns to the neighbours
        q = [(X(-14), y, -14), (X(z1), y, z1), (150, y, z1), (150, y, -14)]
        g.add(q, [(0, 3, 2, 1) if sd else (0, 1, 2, 3)], "plinth")
    # Loading stage: an open lean-to on raking struts, goods winched straight up from the boats below.
    y, z, x0, x1 = yc, 51.0, 162.0, 175.5
    for yy in np.linspace(y - 9, y + 9, 5):
        g.box((x0, yy - .22, z - .5), (x1, yy + .22, z - .1), "timber")
        g.tube([(ledge - 1.5, yy, z - 9), (x1 - 1, yy, z - .4)], .24, "timber", 6)
        g.tube([(ledge - 1.0, yy, z - 5), (x1 - 4, yy, z - .4)], .18, "timber", 6)
        g.box((x0 + 5.05, yy - .15, z), (x0 + 5.35, yy + .15, z + 4.0), "timber_red")
    for i, xx in enumerate(np.arange(x0, x1, .42)):
        g.box((xx, y - 10.2 - .2 * (i % 3), z - .1), (xx + .38, y + 10.1 + .2 * (i % 2), z + .02), "timber_pale")
    for h in (.45, 1.0):
        g.box((x1 - .5, y - 10, z + h), (x1 - .4, y + 10, z + h + .1), "timber")
    for yy in np.linspace(y - 10, y + 10, 9):
        g.box((x1 - .52, yy - .07, z), (x1 - .38, yy + .07, z + 1.1), "timber")
    lid = np.array([[(x, yy, z + 4.0 + (x0 + 6.4 - x) * .28) for yy in np.linspace(y - 11, y + 11, 24)] for x in (x0 + 6.4, x0 - 1)])
    g.grid(lid, "slate", False)
    g.grid(lid[:, ::-1] - (0, 0, .18), "timber", False)
    crane(g, 171.5, y + 5, z, .0, 7.5, 9, 48, 2.2, "goods")
    crane(g, 171.5, y - 5, z, .1, 6.5, 8, 26, 2.2, "goods")
    for i in range(7):
        kit.put("jars", (165.5 + (i % 2) * 1.3, y - 8 + i * 2.5, z + .05), i * 1.3, .9)


def breach(g, kit, rng):
    """Zone 05: the only ruin. The wing has slid outwards; masons are already rebuilding it."""
    y0, y1 = 22.0, 94.0

    def height(u):                                                                      # u runs south to north on the outer face
        return float(np.interp(u, [0, 5, 11, 18, 26, 36, 45, 54, 62, 72], [90, 87, 79, 66, 59, 57, 63, 74, 88, 92]))
    ragged(g, (158, y0), (158, y1), 44, height, 3.4, .11, "white", 0.6, 1)
    ragged(g, (103, 40), (157, 40), 50, lambda u: float(np.interp(u, [0, 22, 38, 54], [91, 88, 76, 63])), 2.2, .02, "white", 1.0, 2)
    ragged(g, (157, 74), (103, 74), 50, lambda u: float(np.interp(u, [0, 14, 30, 54], [64, 80, 89, 92])), 2.2, .02, "white", 1.0, 3)
    ragged(g, (108, y0), (108, y1), 50, lambda u: 90 - 7 * math.exp(-((u - 36) / 10) ** 2), 2.0, .02, "white", 1.0, 4)
    g.box((103, y0, 40), (155, y1, 58), "ruin")
    for z, reach in ((66.0, 34), (74.0, 27), (82.0, 19)):                                 # torn floors with their joists
        for y in np.arange(42, 73, 1.5):
            e = 108 + reach + rng.uniform(-6, 4) - 9 * math.exp(-((y - 58) / 7) ** 2)
            g.box((107, y - .16, z - .4), (e, y + .16, z), "timber")
            if rng.random() < .8:
                g.box((107, y - .75, z), (e - rng.uniform(.5, 3), y + .75, z + .18), "earth_roof")
    for i in range(16):                                                                    # fallen roof timbers
        a = np.array([rng.uniform(132, 156), rng.uniform(42, 72), rng.uniform(58, 62)])
        d = rng.normal(0, 1, 3) * (1, 1, .45)
        g.tube([a, a + d / np.linalg.norm(d) * rng.uniform(5, 10)], .2, "timber", 5)
    # Rubble: a fan through the gap and down the slope outside.
    n = 7500
    x = 146 + rng.gamma(2.2, 10.5, n)
    y = 58 + rng.normal(0, 1, n) * (7 + .22 * (x - 146))
    keep = x < 226
    x, y = x[keep], y[keep]
    gz = np.maximum(core.ground(x, y), np.where(x < 157, 58, -5))
    pile = np.clip(11 - .27 * np.abs(x - 157), 0, None) * np.exp(-((y - 58) / 12) ** 2)
    size = rng.gamma(1.6, .36, len(x)) + .22
    for i in range(len(x)):
        kit.put(f"stone{rng.choice(4, p=(.4, .38, .07, .15))}", (x[i], y[i], gz[i] + pile[i] * rng.uniform(.55, 1.0) + .1), rng.uniform(0, 6.3), min(size[i], 2.6), rng.uniform(-.6, .6), rng.uniform(-.6, .6))
    u, v = np.meshgrid(np.linspace(140, 200, 41), np.linspace(34, 82, 33))                 # earth under the stones
    e = np.maximum(core.ground(u, v), np.where(u < 157, 57.5, -9)) + np.clip(11 - .27 * np.abs(u - 157), 0, None) * np.exp(-((v - 58) / 12) ** 2) * .85 - 1.0 * smooth_edge(u, v)
    g.grid(np.stack([u, v, e + .5 * fbm(u / 3, v / 3, 3, 8)], -1), "ruin")
    # New work: pale ashlar courses rising from the south side, scaffolds, hoists.
    ragged(g, (159.6, 34), (159.6, 52), 44, lambda u: 72 - .55 * u, 2.6, .11, "ashlar", 0.6, 9)
    scaffold(g, (161.2, 26), (161.2, 52), 50, 16, 2.0, 2.2, 2.6, 1)
    scaffold(g, (161.2, 66), (161.2, 86), 50, 17, 2.0, 2.2, 2.5, 2)
    scaffold(g, (126, 43.2), (150, 43.2), 58, 9, 2.0, 2.2, 2.4, 3)
    crane(g, 150, 30, 91, -.2, 9, 14, 16)
    crane(g, 146, 86, 92, -.5, 9, 13, 24)
    crane(g, 136, 58, 58, .6, 12, 8, 7)


def smooth_edge(u, v):
    """1 on the rim of the rubble sheet, so it dives under the surrounding ground."""
    return 6 * (1 - np.clip(np.minimum(np.minimum(u - 140, 200 - u) / 8, np.minimum(v - 34, 82 - v) / 7), 0, 1))


def courts(g, kit):
    """Galleries, stairs and retaining steps inside the four corner courts."""
    x0, y0, x1, y1, z = COURTS["sw"]
    gallery(g, kit, (x0 + 8, y1 - 2), (x1 - 5, y1 - 2), z, 2)                        # below the climbing steps
    stair(g, (-46, -75, z), (-30, -75, 91.5), 5, "ashlar", "white", 8)
    g.box((-30.2, -78.5, z - 2), (-24, -71.5, 91.5), "ashlar")
    x0, y0, x1, y1, z = COURTS["se"]
    gallery(g, kit, (x1 - 2, y0 + 3), (x0 + 5, y0 + 3), z, 1)
    gallery(g, kit, (x1 + 1, y1 - 5), (x1 + 1, y0 + 6), z, 1)
    for xa, xb, y, za, zb in ((101, 90.5, -51, 98, 106.6), (88, 78.5, -47, 106.5, 115.1), (76, 66.5, -43, 115, 123.6), (59, 59, -46, 123.5, 132.2)):
        if xa == xb:
            stair(g, (xa, -44.5, za), (xb, -32, zb), 3, "ashlar", "white_trim", 9.5, .2)
        else:
            stair(g, (xa, y, za), (xb, y, zb), 2.8, "ashlar", "white_trim", 9.5, .2)
    x0, y0, x1, y1, z = COURTS["ne"]
    gallery(g, kit, (x0 + 5, y1 + 1), (x1 - 2, y1 + 1), z, 2)
    x0, y0, x1, y1, z = COURTS["nw"]
    gallery(g, kit, (x0 + 2, y1 + 2), (x1 - 2, y1 + 2), z, 2)
    gallery(g, kit, (x0 + 1, y0 + 6), (x0 + 1, y1 - 2), z, 1)
    stair(g, (-50, 53.5, z), (-50, 47, z + .4), 5, "ashlar", "white", 2)
    for gx0, gy0, gx1, gy1, gz in GARDENS:                                            # stone kerbs round the planting
        ring(g, rect(gx0, gy0, gx1, gy1), .7, 0, gz - .4, gz + .55, "ashlar")
        ring(g, rect(gx0, gy0, gx1, gy1), .8, .1, gz + .55, gz + .68, "coping")
    for x, y, zz, w in ((-37, -58, 84.0, 7), (74, -58, 88.0, 8), (76, 74, 92.0, 7)):       # wells and lanterns in the paving
        g.box((x - w / 2, y - w / 2, zz - .5), (x + w / 2, y + w / 2, zz + .5), "ashlar", taper=.4)
        kit.put("lantern" if w == 8 else "drum", (x, y, zz + .5), 0, 1.0 if w == 8 else 1.6)


def roofs(g, kit):
    """Hipped halls: slate and green glaze on the outer ring, gilt kept for the crown."""
    tops = [
        hall(g, kit, 135, -123, 32, 28, 79, 4.6, 7.4, "slate", "white", lift=1.8, step=3.8),                    # SE bastion
        hall(g, kit, 127.5, 127.5, 38, 38, 99, 6.0, 10.5, "slate", "white", lift=2.0, step=3.8),                   # NE
        hall(g, kit, -129.5, 124.5, 44, 36, 97, 6.0, 10.0, "slate", "white", lift=2.0, step=3.8),                   # NW
        hall(g, kit, -137, -137, 24, 18, 69, 3.6, 5.6, "slate", "white", lift=1.4, step=3.2),                          # SW, under the spires
        hall(g, kit, 12, -54, 54, 30, 105.4, 4.8, 8.2, "glaze", "white", lift=1.7, step=3.6),                             # south axis
        hall(g, kit, -77, 27, 34, 26, 107.9, 4.6, 7.6, "glaze", "ochre", lift=1.6, step=3.4),                              # west axis
        hall(g, kit, 15, 79, 42, 21, TERRACE_Z - .1, 5.0, 7.2, "glaze", "ochre", lift=1.6, step=3.5),                         # north axis
        hall(g, kit, 94, 12, 42, 17, TERRACE_Z - .1, 4.6, 6.4, "glaze", "ochre", math.pi / 2, lift=1.5, step=3.5, over=2.2),     # east axis
    ]
    for (x, y), t in zip(((135, -123), (127.5, 127.5), (-129.5, 124.5), (-137, -137), (12, -54), (-77, 27), (15, 79), (94, 12)), tops):
        FLAG_POINTS.append((float(x), float(y), float(t)))
    # Summit pavilion: two tiers under gently curved gilt roofs, on its own white-and-crimson dais.
    x, y, z = 19.0, 11.0, 179.9
    core.battered(g, rect(x - 19, y - 16, x + 19, y + 16), z, z + 2.4, "white_bright", .1, "flags", 0)
    ring(g, rect(x - 18.7, y - 15.7, x + 18.7, y + 15.7), .3, .5, z + 2.0, z + 3.3, "white_trim", "slate")
    stair(g, (x, y - 21, z), (x, y - 15.8, z + 2.4), 5.5, "ashlar", "white_trim", 1, .2, .8)
    hall(g, kit, x, y, 27, 21, z + 2.4, 4.8, 5.2, "gilt", "crimson", over=3.4, step=3.1, lift=2.1, stop=6.8, rib=.55)
    top = hall(g, kit, x, y, 17.5, 12.5, z + 11.5, 3.2, 5.0, "gilt", "crimson", over=3.2, step=2.9, lift=2.1, rib=.5, finial=1.4, plinth=.6)
    FLAG_POINTS.append((x, y, top + 2))
    # Small gilt kiosks answer it on the shoulders.
    for x, y, z, s in ((-75, 0, 148.9, 1), (-46, 20, 163.9, 1), (30, 38, 179.9, 1), (73, 26, 171.9, 1)):
        FLAG_POINTS.append((float(x), float(y), hall(g, kit, x, y, 6.6, 5.4, z, 2.8, 2.8, "gilt", "crimson", over=1.5, step=2.2, lift=.9, rib=.42, finial=.6, plinth=.4)))


def facades(kit, by):
    """Hand-placed timber balconies and bay windows: the focal points of the big walls."""
    def stack(name, wall, z, n, kind="balcony", pitch=4.0, top_kind=None):
        w = by[name].walls[wall]
        lo, hi = w.span(z)
        for i in range(n):
            kit.on(kind, w, (lo + hi) / 2, z + i * pitch, .05)
    stack("crown", 0, 147, 6)
    stack("crown", 2, 163, 2)
    for name, wall, u, z, n, kind in (("front_2", 0, .5, 74, 6, "balcony"), ("front_3", 0, .30, 80, 2, "rabsel"), ("front_1", 0, .55, 82, 2, "rabsel"),
                                      ("step_b", 0, .5, 146, 3, "rabsel_w"), ("step_a", 0, .5, 134, 2, "rabsel"), ("step_a", 3, .5, 126, 4, "balcony_s"),
                                      ("crown_r", 0, .5, 160, 2, "rabsel_w"), ("crown_l", 3, .5, 156, 2, "rabsel_w"), ("crown_e", 1, .5, 150, 4, "balcony_s"),
                                      ("west_b", 3, .62, 78, 3, "balcony"), ("north_b", 2, .3, 86, 4, "balcony"), ("east_gate", 1, .5, 76, 4, "balcony"),
                                      ("crown_n", 2, .5, 142, 3, "balcony"), ("se_bastion", 0, .4, 68, 2, "rabsel_w"), ("spire_wing", 3, .5, 64, 3, "rabsel"),
                                      ("low_front", 0, .62, 62, 2, "rabsel"), ("nw_bastion", 3, .4, 80, 2, "rabsel_w"), ("ne_bastion", 1, .5, 78, 3, "rabsel_w"),
                                      ("ne_bastion", 2, .6, 82, 2, "rabsel"), ("podium", 0, .72, 118, 2, "rabsel_w")):
        w = by[name].walls[wall]
        lo, hi = w.span(z)
        for i in range(n):
            kit.on(kind, w, lo + (hi - lo) * u, z + i * 4.0, .05)


def clutter(g, kit, bl, rng):
    """Lived-in flat roofs: stair heads, chimneys, awnings, jars, light wells; also collects spots for people."""
    big = [b for b in bl if b.clutter]
    taken = []
    for b in big:
        lo, hi = b.lid.min(0) + 2.6, b.lid.max(0) - 2.6
        area = float(np.prod(hi - lo))
        if (hi - lo).min() < 3:
            continue
        want = [("lantern", 6.5)] * int(area > 700) + [("lantern", 6.5)] * int(area > 1700) + [("hut", 3)] * int(np.clip(area / 900, 1, 2)) + [("store", 5)] * int(area > 520) + [("pergola", 4)] * int(np.clip(area / 800, 0, 2))
        want += [("chimney", 1.4)] * min(int(area / 330), 7) + [("jars", 2.6)] * min(int(area / 260), 9) + [(f"awning{rng.choice(3, p=(.6, .28, .12))}", 3.4) for _ in range(int(area / 700))]
        want += [("spot", 1.0)] * int(np.clip(area / 260, 1, 7))
        for name, r in want:
            for _ in range(12):
                x, y = rng.uniform(lo, hi)
                if name in ("jars", "chimney") and rng.random() < .55:                       # these keep to the parapets
                    k = rng.integers(0, 4)
                    x, y = (lo[0], y) if k == 0 else (hi[0], y) if k == 1 else (x, lo[1]) if k == 2 else (x, hi[1])
                near = any((x - a) ** 2 + (y - c) ** 2 < (r + q) ** 2 and abs(z - b.floor) < 6 for a, c, z, q in taken)
                hit = any(abs(x - a) < w / 2 + 2.5 + r and abs(y - c) < d / 2 + 2.5 + r for a, c, w, d in HALLS) or max(abs(x - core.SPIRE[0]), abs(y - core.SPIRE[1])) < 13.2 + r or any(x0 - r < x < x1 + r and y0 - r < y < y1 + r for x0, y0, x1, y1, _ in GARDENS) or not inside(b.at(b.top), x, y) or any(o.holds(x + dx, y + dy, b.floor + .6, 1) for o in bl if o is not b for dx, dy in ((r, 0), (-r, 0), (0, r), (0, -r)))
                if not near and not hit:
                    taken.append((x, y, b.floor, r))
                    if name == "spot":
                        ROOF_SPOTS.append((float(x), float(y), float(b.floor)))
                    else:
                        kit.put(name, (x, y, b.floor), rng.integers(0, 4) * math.pi / 2, rng.uniform(.9, 1.12))
                    break
        if b.top > 140:
            c = b.lid[0]
            FLAG_POINTS.append((float(c[0]), float(c[1]), b.top + 3.0))


def build(draft=False):
    ROOF_SPOTS.clear()
    FLAG_POINTS.clear()
    rng = np.random.default_rng(1604)
    kit, bl = Kit(), blocks()
    by = {b.name: b for b in bl}
    g = Geo()
    for b in bl:
        b.shell(g)
    if not draft:
        for b in bl:
            b.dress(kit, bl, rng)
    facades(kit, by)
    forecourt(g, kit)
    sea_gate(g, kit)
    courts(g, kit)
    roofs(g, kit)
    breach(g, kit, rng)
    clutter(g, kit, bl, rng)
    o = g.obj("architecture")
    n = kit.flush()
    print("BUILT architecture spots", len(ROOF_SPOTS), "flags", len(FLAG_POINTS), "faces", len(o.data.polygons), "instances", n)
