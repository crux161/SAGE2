"""Red timber pavilions on piles: the joinery (posts, rails, brackets, screens, tiled roofs) and the three lake pavilions.

The joinery works in the building's own axes, metres, z = 0 at the deck; grotto.py uses the same functions. Each side of
a building runs counter-clockwise, so outside is on the right hand of the walk. A palette maps the parts to materials.
"""
import math

import bpy
import numpy as np
from mathutils import Matrix

from kit import COLL, Geo, Nodes, bezier, collection, extrude, material, put, sweep
from paint import crease, edges, lacquer, stone

LAKE = dict(post="pavilions.red", beam="pavilions.red_y", beam_x="pavilions.red_x", plaster="plaster_white", tile="pavilions.tile_blue",
            ridge="pavilions.horn", horn="pavilions.horn", end="pavilions.horn", void="void", slat="slate_blue", block="tile_pale",
            metal="brass", carve="pavilions.red", floor="oxblood", dull="oxblood", band="pavilions.horn")


# ---- Timber --------------------------------------------------------------------------------------------------------------
def strip(g, path, w, h, mat, chamfer=None, up=(0, 0, 1)):
    """Timber of w by h (h along `up`) with chamfered arrises, straight or bent along a path."""
    p = np.asarray(path, float)
    t = np.gradient(p, axis=0)
    t /= np.linalg.norm(t, axis=1, keepdims=True)
    side = np.cross(t, np.asarray(up, float))
    side /= np.linalg.norm(side, axis=1, keepdims=True)
    over = np.cross(side, t)
    c = min(w, h) * 0.12 if chamfer is None else chamfer
    s = np.array([(w / 2 - c, -h / 2), (w / 2, -h / 2 + c), (w / 2, h / 2 - c), (w / 2 - c, h / 2),
                  (c - w / 2, h / 2), (-w / 2, h / 2 - c), (-w / 2, c - h / 2), (c - w / 2, -h / 2)])
    small = s * np.array([1 - 2 * c / w, 1 - 2 * c / h])
    first, last = p[0] + t[0] * c, p[-1] - t[-1] * c
    rows = [(p[0], 0, small), (first, 0, s)] + [(p[i], i, s) for i in range(1, len(p) - 1)] + [(last, -1, s), (p[-1], -1, small)]
    v = np.concatenate([q + side[i] * k[:, :1] + over[i] * k[:, 1:] for q, i, k in rows])
    n = len(rows)
    f = [(i * 8 + (k + 1) % 8, i * 8 + k, (i + 1) * 8 + k, (i + 1) * 8 + (k + 1) % 8) for i in range(n - 1) for k in range(8)]
    g.add(v, f + [tuple(range(8)), tuple((n - 1) * 8 + k for k in range(8))[::-1]], mat)


def block(g, at, size, mat, yaw=0.0, chamfer=None):
    """Chamfered block, `at` the middle of its foot."""
    c, s = math.cos(yaw) * size[0] / 2, math.sin(yaw) * size[0] / 2
    z = at[2] + size[2] / 2
    strip(g, [(at[0] - c, at[1] - s, z), (at[0] + c, at[1] + s, z)], size[1], size[2], mat, chamfer)


def turned(g, at, profile, mat, segs=14):
    g.lathe(profile, mat, segs, Matrix.Translation(at))


def post(g, x, y, z0, z1, r, mat, segs=18):
    turned(g, (x, y, 0), [(r * 1.0, z0), (r * 1.0, z0 + (z1 - z0) * 0.4), (r * 0.94, z1 - 0.03), (r * 0.84, z1), (0.001, z1)], mat, segs)


def frame(a, b):
    """(length, point(u, off, z)) along a side: u from a, off outwards."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    size = float(np.hypot(*(b - a)))
    d = (b - a) / size
    o = np.array([d[1], -d[0]])
    return size, lambda u, off, z: (*(a + d * u + o * off), z)


def grain(pal, a, b):
    """Beam material whose grain follows the longer world-ish axis of the piece."""
    return pal["beam_x"] if abs(b[0] - a[0]) > abs(b[1] - a[1]) else pal["beam"]


def rail(g, pts, pal, posts, height=0.72, closed=False, r=0.075):
    """Balustrade along a polyline: round top rail, two lower rails, short struts, and posts with onion knobs."""
    pts = [np.asarray(p, float) for p in pts]
    for a, b in zip(pts, pts[1:] + pts[:1] if closed else pts[1:]):
        size, at = frame(a, b)
        m = grain(pal, a, b)
        g.tube([at(0, 0, height), at(size, 0, height)], r * 0.62, m, 8)
        strip(g, [at(0, 0, height * 0.60), at(size, 0, height * 0.60)], 0.062, 0.062, m)
        strip(g, [at(0, 0, 0.10), at(size, 0, 0.10)], 0.085, 0.07, m)
        n = max(round(size / 0.52), 2)
        for i in range(1, n):
            u = size * i / n
            block(g, at(u, 0, 0.12), (0.055, 0.055, (height * 0.58 if i % 2 else height * 0.95) - 0.12), pal["post"])
    knob = [(r, 0), (r, height + 0.02), (r * 1.18, height + 0.04), (r * 1.18, height + 0.07), (r * 0.72, height + 0.095),
            (r * 1.08, height + 0.15), (r * 1.0, height + 0.19), (r * 0.5, height + 0.225), (0.001, height + 0.24)]
    for x, y in posts:
        turned(g, (x, y, 0), knob, pal["post"], 12)


def bracket(g, x, y, z, out, pal, s=1.0, corner=False):
    """Two-tier bracket set on a post head: bearing blocks and boat-shaped arms along the wall and outwards."""
    o = np.array(out, float) / np.hypot(*out)
    yaw = math.atan2(o[1], o[0])
    arm = lambda half, rise: [(-half, rise), (-half, rise * 0.45), (-half * 0.82, rise * 0.14), (-half * 0.55, 0), (half * 0.55, 0),
                              (half * 0.82, rise * 0.14), (half, rise * 0.45), (half, rise)]
    block(g, (x, y, z), (0.40 * s, 0.40 * s, 0.13 * s), pal["post"], yaw, 0.035 * s)
    turns = [yaw, yaw + math.pi / 2] + ([yaw + math.pi / 4, yaw - math.pi / 4] if corner else [])
    for tier, (half, top) in enumerate(((0.44, 0.13), (0.66, 0.34))):
        for a in turns:
            m = Matrix.Translation((x, y, z + top * s)) @ Matrix.Rotation(a, 4, "Z")
            extrude(g, np.array(arm(half, 0.13)) * s, 0.13 * s, pal["carve"], m, 0.012 * s)
            for e in (-1, 1):
                q = (x + math.cos(a) * e * (half - 0.09) * s, y + math.sin(a) * e * (half - 0.09) * s, z + (top + 0.13) * s)
                block(g, q, (0.19 * s, 0.19 * s, 0.085 * s), pal["post"], a, 0.022 * s)


SCROLL = [(0, 0), (0.62, 0), (0.64, -0.07), (0.56, -0.12), (0.47, -0.10), (0.44, -0.17), (0.36, -0.22), (0.26, -0.19), (0.22, -0.27),
          (0.13, -0.33), (0, -0.34)]


def scroll(g, x, y, z, yaw, pal, s=1.0):
    """Carved spandrel under a lintel beside a post, with two bored eyes."""
    m = Matrix.Translation((x, y, z)) @ Matrix.Rotation(yaw, 4, "Z")
    extrude(g, bezier(np.array(SCROLL + [SCROLL[0]]) * s, 3)[:-1], 0.09 * s, pal["carve"], m, 0.012 * s)
    for u, w, r in ((0.14, -0.15, 0.055), (0.34, -0.10, 0.045), (0.52, -0.06, 0.025)):
        for e in (-1, 1):
            g.lathe([(r * s, 0), (r * 0.8 * s, 0.012), (0.001, 0.013)], pal["dull"], 10,
                    m @ Matrix.Translation((u * s, e * 0.046 * s, w * s)) @ Matrix.Rotation(-e * math.pi / 2, 4, "X"))


# ---- Walls ---------------------------------------------------------------------------------------------------------------
def leaf(g, at, u0, u1, z0, z1, off, pal):
    """One screen: dark ground, upright slats, stepped pale blocks at head and foot."""
    w, m = u1 - u0, pal["dull"]
    for u in (u0 + 0.03, u1 - 0.03):
        block(g, at(u, off, z0), (0.06, 0.06, z1 - z0), m)
    for z in (z0 + 0.03, z0 + 0.42, z1 - 0.03):
        strip(g, [at(u0, off, z), at(u1, off, z)], 0.05, 0.06, m)
    n = 9
    for i in range(n):
        u = u0 + 0.07 + (w - 0.14) * (i + 0.5) / n
        lift = 0.09 * (i * 7 % 4)
        strip(g, [at(u, off - 0.01, z0 + 0.47 + lift * 0.5), at(u, off - 0.01, z1 - 0.08 - lift)], 0.026, 0.022, pal["slat"], 0.003, (1, 0.3, 0))
        if i % 2 == 0:
            for z in (z0 + 0.47 + lift * 0.5, z1 - 0.13 - lift):
                strip(g, [at(u - 0.05, off, z), at(u + 0.05, off, z)], 0.024, 0.075, pal["block"], 0.004)


def bay(g, a, b, pal, lv, open_=False, recess=0.42, ends=(False, False)):
    """Wall between two posts: screens set back, lintel, plaster panels in two rows, wall plate.
    ends: whether the wall turns a corner there, so that the screens stop at those of the next side."""
    size, at = frame(a, b)
    m = grain(pal, a, b)
    for z, h, w in ((lv["lintel"], 0.24, 0.20), (lv["mid"], 0.10, 0.16), (lv["plate"], 0.15, 0.24)):
        strip(g, [at(0, 0, z), at(size, 0, z)], w, h, m)
    lo, mid, hi = lv["lintel"] + 0.12, lv["mid"], lv["plate"] - 0.07
    g.add([at(0, -0.03, lo), at(size, -0.03, lo), at(size, -0.03, hi), at(0, -0.03, hi)], [(0, 1, 2, 3)], pal["plaster"])
    n = 1 if size < 1.6 else 2 if size < 3 else 3
    for i in range(1, n):
        block(g, at(size * i / n, 0.0, lo), (0.15, 0.13, mid - lo), pal["post"])
    for u in (0.24, size - 0.24):
        block(g, at(u, 0.0, lo), (0.05, 0.10, hi - lo), pal["dull"])
    if open_:
        return
    top = lv["lintel"] - 0.12
    lo, hi = recess * ends[0], size - recess * ends[1]
    g.add([at(lo, -recess - 0.05, 0), at(hi, -recess - 0.05, 0), at(hi, -recess - 0.05, top + 0.3), at(lo, -recess - 0.05, top + 0.3)], [(0, 1, 2, 3)], pal["void"])
    strip(g, [at(lo, -recess, 0.07), at(hi, -recess, 0.07)], 0.12, 0.14, m)
    for z, h in ((top - 0.06, 0.12), (top - 0.42, 0.07)):
        strip(g, [at(lo, -recess, z), at(hi, -recess, z)], 0.10, h, pal["dull"])
    n = max(round((hi - lo) / 1.12), 1)
    for i in range(n):
        u0, u1 = lo + (hi - lo) * i / n + 0.10, lo + (hi - lo) * (i + 1) / n - 0.10
        block(g, at(u0 - 0.10, -recess, 0), (0.15, 0.12, top), m if i else pal["dull"])
        for k in range(2):
            leaf(g, at, u0 + (u1 - u0) * k / 2, u0 + (u1 - u0) * (k + 1) / 2, 0.14, top - 0.45, -recess, pal)
        block(g, at((u0 + u1) / 2, -recess, top - 0.40), (0.05, 0.05, 0.30), pal["dull"])


CLOUD = [(-1, 0), (-0.74, 0.16), (-0.66, 0.42), (-0.36, 0.44), (-0.18, 0.74), (0.22, 0.70), (0.38, 0.42), (0.66, 0.36), (0.76, 0.14), (1, 0),
         (0.70, -0.16), (0.56, -0.42), (0.20, -0.44), (0.05, -0.66), (-0.22, -0.46), (-0.52, -0.40), (-0.66, -0.16)]


def panels(g, a, b, z0, z1, n, pal, plaque=True):
    """Upper wall: white panels in red frames, a bronze cloud on each."""
    size, at = frame(a, b)
    yaw = math.atan2(b[1] - a[1], b[0] - a[0])
    m = grain(pal, a, b)
    g.add([at(0, 0, z0), at(size, 0, z0), at(size, 0, z1), at(0, 0, z1)], [(0, 1, 2, 3)], pal["plaster"])
    for z, h in ((z0 + 0.09, 0.18), (z1 - 0.09, 0.18)):
        strip(g, [at(0, 0.02, z), at(size, 0.02, z)], 0.18, h, m)
    outline = bezier(np.array(CLOUD + [CLOUD[0]]), 4)[:-1]
    for i in range(n):
        w, u = size / n, size * (i + 0.5) / n
        if i:
            block(g, at(w * i, 0.02, z0), (0.17, 0.16, z1 - z0), pal["post"])
        if plaque:
            h = z1 - z0 - 0.36
            m2 = Matrix.Translation(at(u, 0.03, (z0 + z1) / 2)) @ Matrix.Rotation(yaw, 4, "Z")
            extrude(g, outline * (w * 0.34, h * 0.40), 0.05, pal["dull"], m2, 0.012)
            extrude(g, outline * (w * 0.31, h * 0.33), 0.09, pal["metal_dull"] if "metal_dull" in pal else pal["metal"], m2, 0.02)


# ---- Roofs ---------------------------------------------------------------------------------------------------------------
class Roof:
    """Tiled roof over an eave rectangle lx by ly with its ridge along x, and everything that hangs on it.

    ends: (left, right), each "hip" (swept corners), "gable" (open verge) or "butt" (runs into a wall).
    gable: distance from the eave to the triangular gable above a hip end; None makes a skirt or a pyramid that stops
    `run` metres in from the eaves. split = (x, run) lets a skirt climb further beyond x.
    """

    def __init__(s, lx, ly, rise, run=None, ends=("hip", "hip"), gable=None, sag=0.45, lift=0.42, reach=2.8, push=0.12,
                 pitch=0.30, split=None, curl=(1.55, 1.15)):
        s.lx, s.ly, s.rise, s.run = lx, ly, rise, run or ly / 2
        s.ends, s.gable, s.sag, s.lift, s.reach, s.push, s.pitch, s.split, s.curl = ends, gable, sag, lift, reach, push, pitch, split, curl
        s.side = [((0, 0), (1, 0), (0, 1), lx, ends[0], ends[1]), ((lx, 0), (0, 1), (-1, 0), ly, ends[1], ends[1]),
                  ((lx, ly), (-1, 0), (0, -1), lx, ends[1], ends[0]), ((0, ly), (0, -1), (1, 0), ly, ends[0], ends[0])]
        s.live = [True, ends[1] == "hip", True, ends[0] == "hip"]
        s.ridged = gable is not None or "hip" not in ends

    def height(s, a):
        q = np.asarray(a, float) / s.run
        z = s.rise * (s.sag * q + (1 - s.sag) * q ** 2)
        return np.where(q > 1, s.rise * (1 + (q - 1) * 0.55), z) if s.split else z

    def at(s, k, u, a, dz=0.0):
        """Point of side k, u along the eave from its first corner, a metres in from the eave (in plan)."""
        c, e, n, size, e0, e1 = s.side[k]
        u, a = np.broadcast_arrays(np.asarray(u, float), np.asarray(a, float))
        g0 = np.clip(1 - np.maximum(u, 0) / s.reach, 0, 1) ** 2.2 * (e0 == "hip")
        g1 = np.clip(1 - np.maximum(size - u, 0) / s.reach, 0, 1) ** 2.2 * (e1 == "hip")
        along, inn = u + s.push * (g1 - g0), a - s.push * (g0 + g1)
        return np.stack([c[0] + e[0] * along + n[0] * inn, c[1] + e[1] * along + n[1] * inn, s.height(a) + s.lift * (g0 + g1) + dz], -1)

    def limit(s, k, u):
        """How far up the slope a tile course at u runs."""
        _, _, _, size, e0, e1 = s.side[k]
        u = np.asarray(u, float)
        b = np.minimum(np.where(e0 == "hip", u, 1e3), np.where(e1 == "hip", size - u, 1e3))
        if k % 2:
            deep = s.gable + 0.4 if s.gable is not None else s.ly / 2 if s.split and k == 1 else s.run
            return np.minimum(b, deep)
        if s.gable is not None:
            return np.where(b < s.gable, b, s.run)
        x = u if k == 0 else size - u
        return np.minimum(b, np.where(x > s.split[0], s.ly / 2, s.run) if s.split else s.run)

    def tiles(s, g, k, pal, window=None):
        """Half-round cover tiles over shallow pans, in overlapping courses, each row ending in a round cap."""
        size = s.side[k][3]
        n = max(round(size / s.pitch), 3)
        w = size / n
        f = np.array([-0.5, -0.31, -0.29, -0.24, -0.15, -0.05, 0.05, 0.15, 0.24, 0.29, 0.31])
        h = np.where(np.abs(f) < 0.3, np.sqrt(np.clip(1 - (f / 0.3) ** 2, 0, 1)) * 0.36, -0.05 * np.abs(np.cos(math.pi * f))) * s.pitch
        U = np.append((np.arange(n)[:, None] + 0.5 + f).ravel() * w, size)
        H = np.append(np.tile(h, n), h[0])
        lim = s.limit(k, U)
        course = np.arange(0, lim.max() + 0.36, 0.36)
        rows = np.stack([course[:-1], course[1:]], 1).ravel()
        step = np.tile([0.022, 0.0], len(course) - 1)
        p = s.at(k, U, np.minimum(rows[:, None], lim))
        p[..., 2] += H + step[:, None]
        r, c = p.shape[:2]
        keep = lambda i: window is None or window[0] <= U[i] <= window[1]
        faces = [(j * c + i, j * c + i + 1, (j + 1) * c + i + 1, (j + 1) * c + i) for i in range(c - 1) if keep(i)
                 for j in range(r - 1) if rows[j] < max(lim[i], lim[i + 1])]
        g.add(p.reshape(-1, 3), faces, pal["tile"])
        e, m = s.side[k][1], s.side[k][2]
        turn = np.array([[e[0], -m[0], 0], [e[1], -m[1], 0], [0, 0, 1]], float)          # local -y faces out of the eave
        a = np.arange(10) * math.pi / 5
        for i in range(n):
            u = (i + 0.5) * w
            if window and not window[0] <= u <= window[1]:
                continue
            q, R = s.at(k, u, -0.015, 0.045), s.pitch * 0.37
            ring = [np.c_[np.cos(a) * R * m1, np.full(10, d), np.sin(a) * R * m1] for m1, d in ((1, -0.05), (1, 0.02), (0.72, 0.045), (0.66, 0.02))]
            v = np.concatenate(ring) @ turn.T + q
            g.add(v, [(j * 10 + i1, j * 10 + (i1 + 1) % 10, (j + 1) * 10 + (i1 + 1) % 10, (j + 1) * 10 + i1) for j in range(3) for i1 in range(10)]
                  + [tuple(30 + j for j in range(10))], pal["end"])
        u = np.linspace(0.05, size - 0.05, max(int(size / 0.35), 6))
        if window:
            u = np.linspace(max(u[0], window[0]), min(u[-1], window[1]), len(u))
        strip(g, s.at(k, u, 0.02, -0.035), 0.05, 0.07, pal["end"], 0.01)

    def under(s, g, k, pal, depth, window=None):
        """Eaves from below: soffit, red fascia, square rafter ends in two tiers."""
        size, e0, e1 = s.side[k][3:]
        lo, hi = window or (0.0, size)
        U = np.linspace(lo, hi, max(int((hi - lo) / 0.3), 4))
        m = pal["beam_x"] if k % 2 == 0 else pal["beam"]
        top = np.minimum(depth + 0.25, s.limit(k, U))
        rows = np.linspace(0, 1, 5)[:, None]
        p = s.at(k, U, rows * top, -0.10)
        g.grid(p[:, ::-1], pal["dull"], False)
        strip(g, s.at(k, U, 0.07, -0.13), 0.09, 0.13, m)
        n = max(round((hi - lo) / 0.27), 2)
        for i in range(n):
            u = lo + (hi - lo) * (i + 0.5) / n
            b = min(u if e0 == "hip" else 9, size - u if e1 == "hip" else 9, depth + 0.2)
            if b < 0.25:
                continue
            strip(g, s.at(k, u, np.linspace(0.02, min(b, depth * 0.62), 3), -0.245), 0.085, 0.10, m, 0.008)
            if b > depth * 0.5:
                strip(g, s.at(k, u, np.linspace(depth * 0.40, b, 3), -0.36), 0.095, 0.11, m, 0.008)
        q = (U > depth * 0.42 + lo * (e0 != "hip")) & (U < size - depth * 0.42)
        if q.sum() > 2:
            strip(g, s.at(k, U[q], depth * 0.44, -0.305), 0.10, 0.07, m, 0.01)

    def roll(s, g, path, pal, w=0.24, h=0.20):
        """Ridge of stacked flat tiles under a round cap."""
        p = np.asarray(path, float)
        lift = lambda d: p + np.array([0, 0, d])
        strip(g, lift(h * 0.30), w, h, pal["tile"], 0.012)
        strip(g, lift(h * 0.62), w * 1.16, h * 0.16, pal["band"], 0.008)
        strip(g, lift(h * 0.92), w * 0.92, h * 0.40, pal["tile"], 0.012)
        sweep(g, lift(h * 1.22), w * 0.78, h * 0.62, pal["ridge"], 10)

    def horns(s, g, pal, size=1.0):
        """Hip ridges that run out past the corner and sweep up into a thorn."""
        out, up = s.curl
        curve = bezier([(-0.6, 0.0), (0, 0.0), (0.30 * out, 0.05 * up), (0.60 * out, 0.24 * up), (0.84 * out, 0.56 * up), (out, up)], 8)
        for k in range(4):
            if s.side[k][4] != "hip":
                continue
            top = s.gable if s.gable is not None else (s.ly / 2 if s.split and k in (1, 2) else s.run)
            e, n = np.array(s.side[k][1]), np.array(s.side[k][2])
            d = -(e + n) / math.sqrt(2)
            a = np.linspace(top, 0.0, 14)
            hip = s.at(k, a, a)
            s.roll(g, hip, pal, 0.22 * size, 0.19 * size)
            base, slope = hip[-1], (hip[-1] - hip[-3])
            slope = slope[2] / max(np.hypot(*slope[:2]), 1e-6)
            v = np.array([(*(base[:2] + d * q), base[2] + 0.12 * size + w + max(q, 0) * slope * 0.35 + min(q, 0) * slope) for q, w in curve])
            t = np.linspace(0, 1, len(v))
            sweep(g, v, 0.27 * size * (1 - t) ** 0.8 + 0.02, 0.34 * size * (1 - t) ** 0.72 + 0.02, pal["horn"], 10, 2.6)
            # hip rafter with a carved end under the corner
            q = s.at(k, np.linspace(0.02, 1.5, 5), np.linspace(0.02, 1.5, 5), -0.33)
            strip(g, q, 0.17, 0.24, pal["post"], 0.02)
            strip(g, q[1:] - (0, 0, 0.22), 0.15, 0.20, pal["post"], 0.02)
            if s.gable is not None:                                   # the ridge down the gable ends in a small curl
                w = np.array([(*(s.at(k, top, top)[:2] - d * q), s.at(k, top, top)[2] + z) for q, z in ((-0.35, 0.06), (0.0, 0.16), (0.3, 0.26), (0.5, 0.52))])
                sweep(g, bezier(w, 5), np.linspace(0.24, 0.03, 16) * size, np.linspace(0.26, 0.03, 16) * size, pal["horn"], 8)

    def gables(s, g, pal, pendant=True):
        """Red triangles with curved barge boards; the verge ridges run down beside them."""
        for end in (0, 1):
            kind = s.ends[end]
            if kind == "butt" or (kind == "hip" and s.gable is None):
                continue
            inn = s.gable if kind == "hip" else 0.0
            x = lambda d: d if end == 0 else s.lx - d                 # d metres in from this end's eave
            foot = 0.62 * inn if kind == "hip" else 0.0
            a = np.linspace(foot, s.run, 16)
            y = np.concatenate([a, s.ly - a[-2::-1]])
            z = s.height(np.minimum(y, s.ly - y))
            line = lambda d, dz: np.c_[np.full(len(y), x(d)), y, z + dz]
            strip(g, line(inn + 0.02, -0.17), 0.09, 0.26, pal["beam"], 0.015)
            strip(g, line(inn + 0.10, -0.33), 0.07, 0.12, pal["dull"], 0.012)
            q = inn + (0.36 if kind == "hip" else 0.5)
            low = float(s.height(q)) - 0.03 if kind == "hip" else -0.15
            use = z - 0.2 > low
            wall = np.stack([np.c_[np.full(use.sum(), x(q)), y[use], np.full(use.sum(), low)], np.c_[np.full(use.sum(), x(q)), y[use], z[use] - 0.2]])
            g.grid(wall if end else wall[:, ::-1], pal["dull"] if kind == "hip" else pal["post"], False)
            if kind == "hip":
                yy = y[use]
                strip(g, [(x(q - 0.05), yy[0] - 0.1, low + 0.11), (x(q - 0.05), yy[-1] + 0.1, low + 0.11)], 0.11, 0.18, pal["beam"])
                mid, top = s.ly / 2, float(z.max()) - 0.42
                inset = np.array([(mid - (mid - yy[0]) * 0.70, low + 0.20), (mid + (mid - yy[0]) * 0.70, low + 0.20), (mid, top - 0.12)])
                g.add([(x(q - 0.03), *p) for p in inset], [(0, 1, 2)[::1 if end else -1]], pal["post"])
                for yb in (yy[0] + (yy[-1] - yy[0]) * np.array([0.0, 1.0])):
                    strip(g, [(x(q - 0.045), yb, low + 0.12), (x(q - 0.045), mid, top + 0.02)], 0.09, 0.13, pal["beam"], up=(1, 0, 0))
                if pendant:
                    m = Matrix.Translation((x(inn - 0.05), mid, top + 0.10)) @ Matrix.Rotation(math.pi / 2, 4, "Z")
                    extrude(g, [(-0.10, 0.22), (-0.14, 0.02), (-0.10, -0.20), (0, -0.30), (0.10, -0.20), (0.14, 0.02), (0.10, 0.22)], 0.08, pal["metal"], m, 0.02)
            for side in (0, 2):
                u = inn + 0.10 if (side == 0) == (end == 0) else s.lx - inn - 0.10
                s.roll(g, s.at(side, u, np.linspace(inn if kind == "hip" else 0.02, s.run, 12), 0.02), pal, 0.20, 0.16)
                n = max(int((s.run - foot) / 0.30), 2)                    # verge tiles: a dotted line down the gable
                for i in range(n):
                    p = s.at(side, inn - 0.02 if (side == 0) == (end == 0) else s.lx - inn + 0.02, foot + (s.run - foot) * (i + 0.5) / n, 0.02)
                    r = s.pitch * 0.33
                    g.lathe([(r, 0), (r, 0.07), (r * 0.7, 0.09), (0.001, 0.08)], pal["end"], 10,
                            Matrix.Translation(p) @ Matrix.Rotation(-math.pi / 2 if end == 0 else math.pi / 2, 4, "Y"))

    def crest(s, g, pal, h=0.42, tall=(2.6, 1.9)):
        """Main ridge with a tall beaked horn at each end."""
        x0 = s.gable if s.ends[0] == "hip" else 0.0
        x1 = s.lx - (s.gable if s.ends[1] == "hip" else 0.0)
        t = np.linspace(-1, 1, 25)
        z = s.rise + 0.02 + 0.22 * np.abs(t) ** 4 * bool(tall[0])
        s.roll(g, np.c_[(x0 + x1) / 2 + t * (x1 - x0) / 2, np.full(25, s.ly / 2), z], pal, 0.34, h)
        beak = [(0.10, 1.0), (0.17, 0.70), (0.27, 0.45), (0.42, 0.32), (0.55, 0.27), (0.44, 0.21), (0.28, 0.12), (0.10, 0.0), (0.02, -0.15),
                (-0.50, -0.15), (-0.62, 0.05), (-0.40, 0.15), (-0.22, 0.26), (-0.06, 0.44), (0.03, 0.70)]
        for x, face, size in ((x0, -1, tall[0]), (x1, 1, tall[1])):
            if not size:
                continue
            p = np.array(beak) * (0.95 if size < 2 else 1.0, size)
            m = Matrix.Translation((x, s.ly / 2, s.rise + 0.45)) @ Matrix.Scale(face, 4, (1, 0, 0))
            for depth, q, mat in ((0.17, 1.0, pal["horn"]),):
                body = bezier(np.concatenate([p, p[:1]]), 4)[:-1]
                extrude(g, body[::face], depth, mat, m, 0.045)
            for e in (-1, 1):
                g.lathe([(0.13, 0), (0.13, 0.03), (0.09, 0.05), (0.075, 0.02), (0.045, 0.02), (0.03, 0.045), (0.001, 0.05)], pal["horn"], 14,
                        Matrix.Translation((x + face * 0.13, s.ly / 2 + e * 0.085, s.rise + 0.45 + 0.26 * size)) @ Matrix.Rotation(-e * math.pi / 2, 4, "X"))

    def build(s, g, pal, eave=1.1, size=1.0, windows=None, tall=(2.6, 1.9), h=0.42):
        """eave = overhang beyond the wall; windows = {side: (u0, u1)} leaves out eaves that run into another roof."""
        for k in range(4):
            if s.live[k]:
                w = (windows or {}).get(k)
                s.tiles(g, k, pal, w)
                s.under(g, k, pal, eave, w)
        s.horns(g, pal, size)
        if s.ridged:
            s.gables(g, pal)
            s.crest(g, pal, h, tall)


# ---- Whole buildings -----------------------------------------------------------------------------------------------------
LEVELS = dict(lintel=2.28, mid=2.72, plate=3.08, eave=3.62, wall=(4.66, 5.92), top=6.45)       # above the deck, painting 4


def piles(g, xs, ys, foot, pal, ties=(-1.0, -1.9), r=0.27, inner=True, skip=()):
    """Grid of piles with double tie beams, their tenons showing on the far face of each pile."""
    pts = [(x, y) for x in xs for y in ys if inner or x in (xs[0], xs[-1]) or y in (ys[0], ys[-1])]
    for x, y in pts:
        if (x, y) not in skip:
            post(g, x, y, foot, -0.33, r, pal["post"], 20)
    for z in ties:
        for y in ys:
            for a, b in zip(xs, xs[1:]):
                strip(g, [(a, y, z), (b, y, z)], 0.17, 0.32, pal["beam_x"], 0.02)
        for x in xs if inner else (xs[0], xs[-1]):
            for a, b in zip(ys, ys[1:]):
                strip(g, [(x, a, z), (x, b, z)], 0.17, 0.32, pal["beam"], 0.02)
        for x, y in pts:
            for dx, dy in ((0, -1), (-1, 0), (1, 0), (0, 1)):
                strip(g, [(x + dx * r * 0.8, y + dy * r * 0.8, z), (x + dx * (r + 0.05), y + dy * (r + 0.05), z)], 0.10, 0.26, pal["post"], 0.012)


def deck(g, x0, y0, x1, y1, pal, over=0.5):
    """Floor boards on a double edge beam."""
    a, b, c, d = x0 - over, y0 - over, x1 + over, y1 + over
    g.box((a + 0.05, b + 0.05, -0.12), (c - 0.05, d - 0.05, 0.0), pal["floor"])
    for off, w, z, h in ((0.0, 0.22, -0.055, 0.15), (0.09, 0.22, -0.25, 0.21)):
        q = [(a + off, b + off), (c - off, b + off), (c - off, d - off), (a + off, d - off)]
        for p, r in zip(q, q[1:] + q[:1]):
            strip(g, [(*p, z), (*r, z)], w, h, grain(pal, p, r), 0.018)


def spikes(g, x, y, z, height, pal):
    turned(g, (x, y, z), [(0.15, 0), (0.18, 0.06), (0.11, 0.10), (0.12, 0.19), (0.085, 0.24), (0.080, height * 0.42), (0.058, height * 0.45),
                          (0.050, height * 0.62), (0.034, height * 0.65), (0.012, height), (0.0005, height + 0.02)], pal["horn"], 12)


def finial(g, x, y, z, height, pal, rings=8):
    """Stupa finial: a stack of shrinking rings on a bowl."""
    p = [(0.10, 0), (0.24, 0.02), (0.27, 0.08), (0.20, 0.15), (0.12, 0.18)]
    zc = 0.18
    for i in range(rings):
        r, h = 0.25 * (1 - i / rings) ** 0.8 + 0.05, 0.20 * (1 - 0.45 * i / rings)
        p += [(r * 0.45, zc), (r * 0.92, zc + h * 0.26), (r, zc + h * 0.45), (r * 0.92, zc + h * 0.62), (r * 0.45, zc + h * 0.86)]
        zc += h
    p += [(0.03, zc), (0.04, zc + 0.05), (0.02, zc + 0.12), (0.001, zc + 0.26)]
    k = height / (zc + 0.26)
    turned(g, (x, y, z), [(r, q * k) for r, q in p], pal["metal"], 20)


def hall(name, xs, ys, upper, pal, parent, foot, porch=None, rows=5, ends=2, spike=(), crown=None, tall=(2.6, 1.9), gable=1.2,
         ties=(-1.0, -1.9), over=1.1, crest=0.42):
    """Two-storey pavilion on piles. xs, ys: post lines; upper: (x0, y0, x1, y1) of the upper storey's walls.

    porch = (i, j, depth) opens the front bay between posts i and j and carries a cross-gabled porch over it.
    """
    lv = LEVELS
    g = Geo()
    piles(g, xs, ys, foot, pal, ties)
    deck(g, xs[0], ys[0], xs[-1], ys[-1], pal)
    rim = [(x, ys[0]) for x in xs] + [(xs[-1], y) for y in ys[1:]] + [(x, ys[-1]) for x in xs[-2::-1]] + [(xs[0], y) for y in ys[-2:0:-1]]
    corner = {(x, y) for x in (xs[0], xs[-1]) for y in (ys[0], ys[-1])}
    mid = np.array([(xs[0] + xs[-1]) / 2, (ys[0] + ys[-1]) / 2])
    for i, (x, y) in enumerate(rim):
        post(g, x, y, 0, 3.12, 0.19, pal["post"])
        out = (0, y - mid[1]) if y in (ys[0], ys[-1]) else (x - mid[0], 0)
        bracket(g, x, y, 3.10, out, pal, 0.92, (x, y) in corner)
        turned(g, (x, y, 0), [(0.23, 0), (0.23, 0.10), (0.195, 0.14)], pal["dull"], 14)
    gate = porch and (xs[porch[0]], xs[porch[1]])
    for a, b in zip(rim, rim[1:] + rim[:1]):
        bay(g, a, b, pal, lv, open_=bool(gate) and a[1] == b[1] == ys[0] and gate[0] <= a[0] < gate[1], ends=(a in corner, b in corner))
    g.box((xs[0], ys[0], 3.12), (xs[-1], ys[-1], 3.2), pal["dull"])               # ceiling
    if gate:                                                                 # inner screen behind the porch
        bay(g, (gate[0], ys[0] + 1.1), (gate[1], ys[0] + 1.1), pal, lv)
    e = 0.36
    x0, y0, x1, y1 = xs[0] - e, ys[0] - e, xs[-1] + e, ys[-1] + e
    knobs = [(x, y0) for x in [x0, *xs[1:-1], x1]] + [(x, y1) for x in (x0, x1)] + [(x, y) for x in (x0, x1) for y in ys[1:-1]]
    runs = [((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)), ((x0, y1), (x0, y0))]
    if gate:                                                                 # the front rail opens where the porch joins
        l, r = gate[0] - e, gate[1] + e
        knobs = [q for q in knobs if not (q[1] == y0 and gate[0] <= q[0] <= gate[1])] + [(l, y0), (r, y0)]
        runs += [((x0, y0), (l, y0)), ((r, y0), (x1, y0))]
    else:
        runs.append(((x0, y0), (x1, y0)))
    for q in runs:
        rail(g, q, pal, [])
    rail(g, [], pal, knobs)
    put(g, f"{name} body", parent=parent)

    # lower roof: a skirt round the upper storey
    ux0, uy0, ux1, uy1 = upper
    g = Geo()
    lx, ly = xs[-1] - xs[0] + 2 * over, ys[-1] - ys[0] + 2 * over
    run = uy0 - ys[0] + over
    wide = xs[-1] - ux1 > uy0 - ys[0] + 0.5
    low = Roof(lx, ly, lv["wall"][0] - lv["eave"] + 0.06, run, sag=0.62, split=(ux1 - xs[0] + over, 0) if wide else None)
    low.build(g, pal, over)
    o = put(g, f"{name} lower roof", parent=parent)
    o.location = (xs[0] - over, ys[0] - over, lv["eave"])

    # upper storey
    g = Geo()
    q = [(ux0, uy0), (ux1, uy0), (ux1, uy1), (ux0, uy1)]
    for i, (a, b) in enumerate(zip(q, q[1:] + q[:1])):
        panels(g, a, b, *lv["wall"], ends if i % 2 else rows, pal)
        block(g, (*a, lv["wall"][0]), (0.26, 0.26, lv["wall"][1] - lv["wall"][0] + 0.1), pal["post"])
        size, at = frame(a, b)
        n = ends if i % 2 else rows
        for j in range(n + 1):
            u = size * j / n
            bracket(g, *at(u, 0.05, lv["wall"][1]), at(0, 1, 0)[:2] - np.array(at(0, 0, 0)[:2]), pal, 0.72)
        strip(g, [at(0, 0, lv["wall"][1] + 0.34), at(size, 0, lv["wall"][1] + 0.34)], 0.2, 0.2, grain(pal, a, b))
    put(g, f"{name} upper storey", parent=parent)
    g = Geo()
    lx, ly = ux1 - ux0 + 2 * over, uy1 - uy0 + 2 * over
    top = Roof(lx, ly, 2.62, gable=gable, sag=0.46)
    top.build(g, pal, over, tall=tall, h=crest)
    ridge = lambda x: top.rise + 0.13 + crest + 0.22 * abs(2 * (x - gable) / (lx - 2 * gable) - 1) ** 4
    for x, h in spike:
        spikes(g, x - ux0 + over, ly / 2, ridge(x - ux0 + over) - 0.05, h, pal)
    if crown:
        finial(g, crown[0] - ux0 + over, ly / 2, ridge(crown[0] - ux0 + over) - 0.05, crown[1], pal)
    o = put(g, f"{name} upper roof", parent=parent)
    o.location = (ux0 - over, uy0 - over, lv["top"])
    if porch:
        build_porch(name, gate, ys[0], porch[2], uy0, pal, parent, foot, ties, over)


LOTUS = [(0.0, 1.0), (0.10, 0.70), (0.13, 0.35), (0.08, 0.0), (-0.08, 0.0), (-0.13, 0.35), (-0.10, 0.70)]


def build_porch(name, gate, y, depth, back, pal, parent, foot, ties, over):
    """Cross-gabled porch: two posts forward of the wall, its ridge running back into the upper storey."""
    (a, b), f, lv = gate, y - depth, LEVELS
    g = Geo()
    for x in (a, b):
        post(g, x, f, foot, -0.33, 0.29, pal["post"], 20)
        post(g, x, f, 0, 3.12, 0.20, pal["post"])
        turned(g, (x, f, 0), [(0.24, 0), (0.24, 0.10), (0.205, 0.14)], pal["dull"], 14)
        bracket(g, x, f, 3.10, (0, -1), pal, 0.95, True)
    for z in ties:
        strip(g, [(a, f, z), (b, f, z)], 0.17, 0.32, pal["beam_x"], 0.02)
        for x in (a, b):
            strip(g, [(x, f, z), (x, y, z)], 0.17, 0.32, pal["beam"], 0.02)
            for d in ((0, -1), (-1, 0), (1, 0)):
                strip(g, [(x + d[0] * 0.2, f + d[1] * 0.2, z), (x + d[0] * 0.34, f + d[1] * 0.34, z)], 0.10, 0.26, pal["post"], 0.012)
    deck(g, a, f, b, y - 0.05, pal)
    e = 0.36
    rail(g, [(a - e, y - e), (a - e, f - e), (b + e, f - e), (b + e, y - e)], pal, [(a - e, f - e), (b + e, f - e)])
    for p, q in (((a, y), (a, f)), ((a, f), (b, f)), ((b, f), (b, y))):
        size, at = frame(p, q)
        m = grain(pal, p, q)
        strip(g, [at(0, 0, lv["lintel"] + 0.16), at(size, 0, lv["lintel"] + 0.16)], 0.22, 0.34, m)
        strip(g, [at(0, 0, lv["plate"]), at(size, 0, lv["plate"])], 0.24, 0.15, m)
        g.add([at(0, 0, 2.5), at(size, 0, 2.5), at(size, 0, 3.05), at(0, 0, 3.05)], [(0, 1, 2, 3), (3, 2, 1, 0)], pal["dull"])
        yaw = math.atan2(q[1] - p[1], q[0] - p[0])
        scroll(g, *at(0.17, 0, lv["lintel"]), yaw, pal)
        scroll(g, *at(size - 0.17, 0, lv["lintel"]), yaw + math.pi, pal)
    for i in range(7):                                                      # lotus over the opening
        t = math.radians((i - 3) * 27)
        m = Matrix.Translation(((a + b) / 2 + math.sin(t) * 0.12, f - 0.10 - 0.012 * (3 - abs(i - 3)), 2.66)) @ Matrix.Rotation(t, 4, "Y")
        extrude(g, bezier(np.array(LOTUS + LOTUS[:1]) * (0.62, 0.42 - 0.03 * abs(i - 3)), 3)[:-1], 0.05, pal["block"], m, 0.014)
    g.box((a, f, 3.12), (b, y, 3.2), pal["dull"])
    put(g, f"{name} porch", parent=parent)
    g = Geo()
    width, long = b - a + 2 * over, back - f + over                        # own axes: x runs back into the building
    r = Roof(long, width, 1.72, ends=("hip", "butt"), gable=1.22, sag=0.50, reach=2.4)
    r.build(g, pal, over, tall=(1.75, 0), h=0.32)
    o = put(g, f"{name} porch roof", parent=parent)
    o.matrix_local = Matrix.Translation((b + over, f - over, lv["eave"] + 0.03)) @ Matrix.Rotation(math.pi / 2, 4, "Z")


def gallery(name, x0, x1, y0, y1, bays, pal, parent, foot, ties=(-1.0, -1.9), roofed=True, ends=("butt", "butt")):
    """Straight corridor on piles along x, open at the sides; without `roofed` it is a bridge. bays: how many, or the post lines."""
    g = Geo()
    xs = list(np.linspace(x0, x1, bays + 1)) if np.isscalar(bays) else list(bays)
    piles(g, xs, [y0, y1], foot, pal, ties, 0.25)
    e = 0.30
    g.box((x0, y0 - e, -0.12), (x1, y1 + e, 0.0), pal["floor"] if roofed else pal["block"])
    for y, s in ((y0 - e, 1), (y1 + e, -1)):
        strip(g, [(x0, y, -0.055), (x1, y, -0.055)], 0.20, 0.16, pal["beam_x"], 0.018)
        strip(g, [(x0, y + 0.07 * s, -0.24), (x1, y + 0.07 * s, -0.24)], 0.20, 0.22, pal["beam_x"], 0.018)
        rail(g, [(x0, y + 0.1 * s), (x1, y + 0.1 * s)], pal, [] if roofed else [(x, y + 0.1 * s) for x in xs])
    if roofed:
        for x in xs:
            for y in (y0, y1):
                post(g, x, y, 0, 2.5, 0.14, pal["post"], 14)
                block(g, (x, y, 2.38), (0.42, 0.24, 0.11), pal["post"])
            strip(g, [(x, y0, 2.42), (x, y1, 2.42)], 0.15, 0.2, pal["beam"])
        for y in (y0, y1):
            strip(g, [(x0, y, 2.52), (x1, y, 2.52)], 0.2, 0.22, pal["beam_x"])
            strip(g, [(x0, y, 2.10), (x1, y, 2.10)], 0.10, 0.10, pal["dull"])
    put(g, f"{name} deck", parent=parent)
    if roofed:
        g = Geo()
        r = Roof(x1 - x0, y1 - y0 + 1.4, 1.16, ends=ends, sag=0.72, pitch=0.29)
        r.build(g, pal, 0.7, tall=(0, 0), h=0.24)
        o = put(g, f"{name} roof", parent=parent)
        o.location = (x0, y0 - 0.7, 2.62)


def anchor(name, at, yaw=0.0, scale=1.0, coll=COLL):
    """Empty that carries a building in its own axes."""
    o = bpy.data.objects.new(name, None)
    o.matrix_world = Matrix.Translation(at) @ Matrix.Rotation(yaw, 4, "Z") @ Matrix.Scale(scale, 4)
    collection(coll).objects.link(o)
    return o


# ---- Lake pavilions, SPEC 1.7 ----------------------------------------------------------------------------------------------
def kiosk(name, half, body, pal, parent, foot, chamfer=0.0, wall=2.6, rise=1.9, cap=0.8, spire=3.4, over=1.0, crown=1.5, ladder=False, ties=(-1.3, -2.6)):
    """One-room pavilion: square swept roof under a flat cap with four upturned horns and a needle.

    half = (x, y) of the deck, chamfer cuts its corners; body = (x, y) half size of the room.
    """
    (hx, hy), c, (bx, by) = half, chamfer, body
    g = Geo()
    rim = [(-hx + c, -hy), (hx - c, -hy), (hx, -hy + c), (hx, hy - c), (hx - c, hy), (-hx + c, hy), (-hx, hy - c), (-hx, -hy + c)] if c else \
          [(-hx, -hy), (hx, -hy), (hx, hy), (-hx, hy)]
    g.prism(np.array(rim) * 0.985, -0.14, 0.0, pal["floor"])
    g.add([(x, y, -0.14) for x, y in np.array(rim) * 0.985], [tuple(range(len(rim)))[::-1]], pal["floor"])
    stand = []
    for a, b in zip(rim, rim[1:] + rim[:1]):
        size, at = frame(a, b)
        m = grain(pal, a, b)
        strip(g, [at(-0.05, 0, -0.07), at(size + 0.05, 0, -0.07)], 0.26, 0.20, m)
        strip(g, [at(0, -0.10, -0.33), at(size, -0.10, -0.33)], 0.24, 0.32, m)
        n = max(round(size / 2.4), 1)
        knobs = [at(size * i / n, -0.12, 0)[:2] for i in range(n)]
        rail(g, [at(0, -0.12, 0)[:2], at(size, -0.12, 0)[:2]], pal, knobs, 0.95, r=0.10)
        feet = [at(size * i / n, -0.45, 0)[:2] for i in range(n + 1)]
        stand += feet[:-1]
        for z in ties:
            strip(g, [(*feet[0], z), (*feet[-1], z)], 0.18, 0.30, m)
    for x, y in stand:
        post(g, x, y, foot, -0.45, 0.30, pal["post"], 16)
    q = [(-bx, -by), (bx, -by), (bx, by), (-bx, by)]
    lv = dict(lintel=wall - 0.75, mid=wall - 0.42, plate=wall - 0.08)
    for a, b in zip(q, q[1:] + q[:1]):
        size, at = frame(a, b)
        n = max(round(size / 2.2), 2)
        pts = [at(size * i / n, 0, 0)[:2] for i in range(n + 1)]
        for i, (p, r) in enumerate(zip(pts, pts[1:])):
            bay(g, p, r, pal, lv, open_=ladder, ends=(i == 0, i == n - 1))
            post(g, *p, 0, wall, 0.19, pal["post"])
            bracket(g, *p, wall, at(0, 1, 0)[:2] - np.array(at(0, 0, 0)[:2]), pal, 0.85, i == 0)
    if ladder:                                                          # down the west side
        x, m = -hx - 0.1, pal["post"]
        for y in (-0.45, 0.45):
            strip(g, [(x - 1.6, y, foot + 0.3), (x, y, 0.1)], 0.10, 0.16, m)
        for i in range(12):
            t = (i + 0.5) / 12
            strip(g, [(x - 1.6 * (1 - t), -0.45, foot + 0.3 + (0.1 - foot - 0.3) * t), (x - 1.6 * (1 - t), 0.45, foot + 0.3 + (0.1 - foot - 0.3) * t)], 0.16, 0.05, m)
    put(g, f"{name} body", parent=parent)
    g = Geo()
    lx, ly = 2 * (bx + over), 2 * (by + over)
    r = Roof(lx, ly, rise, ly / 2 - cap, sag=0.40, lift=0.55, reach=3.2, push=0.2, curl=(1.3, 1.25), pitch=0.34)
    r.build(g, pal, over, 1.5)
    wide = lx / 2 - r.run
    top = [(lx / 2 - wide, ly / 2 - cap), (lx / 2 + wide, ly / 2 - cap), (lx / 2 + wide, ly / 2 + cap), (lx / 2 - wide, ly / 2 + cap)]
    g.prism(top, rise - 0.2, rise + 0.12, pal["tile"])
    for a, b in zip(top, top[1:] + top[:1]):
        r.roll(g, [(*a, rise + 0.05), (*((np.array(a) + b) / 2), rise + 0.02), (*b, rise + 0.05)], pal, 0.26, 0.24)
        d = np.array(a) - (lx / 2, ly / 2)
        d = d / np.hypot(*d)
        horn = bezier([(*(np.array(a) + d * u * crown), rise + 0.25 + w * crown) for u, w in ((-0.45, 0.05), (0, 0.0), (0.34, 0.22), (0.50, 0.62), (0.46, 1.05))], 7)
        t = np.linspace(0, 1, len(horn))
        sweep(g, horn, 0.34 * (1 - t) ** 0.7 + 0.03, 0.34 * (1 - t) ** 0.7 + 0.03, pal["horn"], 10)
    turned(g, (lx / 2, ly / 2, rise), [(cap * 0.9, 0.1), (cap * 0.5, 0.34), (0.26, 0.62), (0.20, 0.85), (0.24, 0.95), (0.13, 1.05), (0.11, spire * 0.55),
                                       (0.15, spire * 0.58), (0.08, spire * 0.62), (0.05, spire * 0.9), (0.005, spire)], pal["horn"], 14)
    o = put(g, f"{name} roof", parent=parent)
    o.location = (-lx / 2, -ly / 2, wall + 0.52)


def build(draft=False, view=None):
    # P1: two storeys, ridge north to south, joinery 1.4 times the size of the grotto's; own x runs north.
    k = 1.4
    a = anchor("lake pavilion north", (147.3, 75.2, 7.0), math.pi / 2, k)
    n, w = 23.4 / k, 11.4 / k
    hall("north pavilion", list(np.linspace(0, n, 8)), list(np.linspace(0, w, 4)), (1.2, 1.2, n - 1.2, w - 1.2), LAKE, a, -8.5 / k,
         rows=7, ends=3, tall=(1.7, 1.7), gable=1.35, ties=(-1.5, -3.0))
    # Bridges run from the court wall (x 67 at the lake, 108.7 beside the upper court) to the pavilions.
    b = anchor("north bridge", (108.0, 91.9, 7.0), 0, k)
    gallery("north bridge", 0, (135.0 - 108.0) / k, 0, 6.2 / k, 8, LAKE, b, -8.5 / k, (-1.5, -3.0), roofed=False)
    # P2: chamfered deck over the lake.
    a = anchor("lake pavilion middle", (91.0, -14.0, 6.5))
    kiosk("middle pavilion", (7.0, 7.0), (4.7, 4.7), LAKE, a, -8.6, 2.9, 3.0, 2.1, 1.5, 5.4, 1.5, 2.2)
    b = anchor("middle bridge", (62.0, -16.9, 6.5), 0, 1.15)
    gallery("middle bridge", 0, 22.3 / 1.15, 0, 5.0 / 1.15, 8, LAKE, b, -8.6 / 1.15, (-1.4, -2.9), roofed=False)
    # P3: small square look-out at the tip of the beach.
    a = anchor("lake pavilion south", (92.7, -55.6, 5.0))
    kiosk("south pavilion", (4.0, 3.2), (2.7, 2.1), LAKE, a, -6.4, 0.0, 4.4, 2.3, 0.55, 4.2, 1.35, 1.7, True, (-1.5, -3.2))


# ---- Materials ---------------------------------------------------------------------------------------------------------------
RED = ((0.50, 0.060, 0.034), (0.25, 0.026, 0.018))
material("pavilions.red")(lambda: lacquer("pavilions.red", *RED, 0.42, coat=0.10))
material("pavilions.red_x")(lambda: lacquer("pavilions.red_x", *RED, 0.42, (0.16, 1.4, 1.4), coat=0.10))
material("pavilions.red_y")(lambda: lacquer("pavilions.red_y", *RED, 0.42, (1.4, 0.16, 1.4), coat=0.10))
material("pavilions.horn")(lambda: stone("pavilions.horn", (0.62, 0.64, 0.60), (0.42, 0.45, 0.45), (0.10, 0.11, 0.12), 0.5, 0.55, 0.01))


@material("pavilions.tile_blue")
def tile_blue():
    """Blue-black glazed tile, each course a little lighter or darker."""
    n = Nodes("pavilions.tile_blue")
    broad, fine = n.noise(0.35, 4, 0.6), n.noise(3.1, 4, 0.6)
    c = n.mix(n.ramp(n.math("ADD", n.math("MULTIPLY", broad, 0.6), n.math("MULTIPLY", fine, 0.4)), 0.36, 0.64), (0.040, 0.078, 0.125), (0.016, 0.028, 0.046))
    c = n.mix(n.ramp(crease(n, 0.18), 0.30, 0.90, 0.85, 0.0), c, (0.003, 0.004, 0.007))
    c = n.mix(n.math("MULTIPLY", edges(n), 0.4), c, (0.13, 0.19, 0.24))
    return n.done(c, 0.42, n.bump(fine, 0.01))
