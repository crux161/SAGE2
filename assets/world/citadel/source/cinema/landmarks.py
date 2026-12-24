"""Everything built outside the walls: twin-spired crown, grand stair, guardians, harbour and lower town,
overlook, bridges, plains road, beacons and the sluice. Life.py peoples it through the ANCHOR lists."""
import math

import bpy
import numpy as np
from mathutils import Matrix, Vector

import core
import materials
from core import Geo, battered, kit, offset_poly, rect, smooth

TAU = 2 * math.pi
DRAFT = False
# Filled while building, read by life.py: routes are (points, half width), areas are (polygon, z).
ANCHOR = dict(routes=[], areas=[], masts=[], banners=[], poles=[], stalls=[], roofs=[], lamps=[])


def scatter(name, *args, **kw):
    """core.scatter, finishing the job where Blender 5.3 no longer takes modifier inputs as mod[key]."""
    try:
        return core.scatter(name, *args, **kw)
    except TypeError:
        o = bpy.data.objects[name]
        mod = o.modifiers["scatter"]
        key = next(s.identifier for s in mod.node_group.interface.items_tree if s.name == "Source")
        getattr(mod.properties.inputs, key).value = bpy.data.collections[f"{name}.src"]
        return o


# ---- Where we build: a raster that lowers the terrain under floors and keeps plants off them -----------------
X0, Y0, NX, NY = -480.0, -420.0, 1121, 941
FIXED = np.zeros((NY, NX), bool)     # what houses may not overlap; the open quay is not part of it
CUT = np.full((NY, NX), 1e3)          # highest allowed ground, metre cells
BUILT = np.zeros((NY, NX), bool)


def _window(lo, hi):
    i0, j0 = max(int(lo[0] - X0), 0), max(int(lo[1] - Y0), 0)
    i1, j1 = min(int(hi[0] - X0) + 2, NX), min(int(hi[1] - Y0) + 2, NY)
    X, Y = np.meshgrid(np.arange(i0, i1) + X0, np.arange(j0, j1) + Y0)
    return (slice(j0, j1), slice(i0, i1)), X, Y


def _edge_dist(poly, X, Y):
    """Signed distance to a polygon, positive outside."""
    d, inside = np.full(X.shape, 1e9), np.zeros(X.shape, bool)
    for (ax, ay), (bx, by) in zip(poly, np.roll(poly, -1, 0)):
        ex, ey = bx - ax, by - ay
        t = np.clip(((X - ax) * ex + (Y - ay) * ey) / (ex * ex + ey * ey + 1e-9), 0, 1)
        d = np.minimum(d, np.hypot(X - ax - t * ex, Y - ay - t * ey))
        inside ^= ((ay > Y) != (by > Y)) & (X < (bx - ax) * (Y - ay) / (by - ay + 1e-12) + ax)
    return np.where(inside, -d, d)


def claim(poly, z=None, margin=2.0, bank=3.0):
    """Reserve a footprint; with z, the ground inside is cut to z and banked back up at `bank` m per m."""
    poly = np.asarray(poly, float)[:, :2]
    w, X, Y = _window(poly.min(0) - 22, poly.max(0) + 22)
    d = _edge_dist(poly, X, Y)
    BUILT[w] |= d < 1.5
    if z is not None:
        CUT[w] = np.minimum(CUT[w], z + np.maximum(d - margin, 0) * bank)


def claim_path(pts, half, drop=0.3, margin=2.0, bank=3.0):
    pts = np.asarray(pts, float)
    for a, b in zip(pts[:-1], pts[1:]):
        w, X, Y = _window(np.minimum(a, b)[:2] - half - 20, np.maximum(a, b)[:2] + half + 20)
        e = (b - a)[:2]
        t = np.clip(((X - a[0]) * e[0] + (Y - a[1]) * e[1]) / (e @ e + 1e-9), 0, 1)
        d = np.hypot(X - a[0] - t * e[0], Y - a[1] - t * e[1]) - half
        BUILT[w] |= d < 1.5
        CUT[w] = np.minimum(CUT[w], a[2] + (b[2] - a[2]) * t - drop + np.maximum(d - margin, 0) * bank)


def _cell(x, y, table, op):
    i = np.clip(((np.asarray(x) - X0)).astype(int), 0, NX - 2)
    j = np.clip(((np.asarray(y) - Y0)).astype(int), 0, NY - 2)
    return op(op(table[j, i], table[j, i + 1]), op(table[j + 1, i], table[j + 1, i + 1]))


def _limit(x, y):
    """Highest ground allowed at a point, interpolated so cut banks come out smooth."""
    x, y = np.asarray(x, float), np.asarray(y, float)
    u, v = np.clip(x - X0, 0, NX - 1.01), np.clip(y - Y0, 0, NY - 1.01)
    i, j = u.astype(int), v.astype(int)
    fu, fv = u - i, v - j
    q = (CUT[j, i] * (1 - fu) + CUT[j, i + 1] * fu) * (1 - fv) + (CUT[j + 1, i] * (1 - fu) + CUT[j + 1, i + 1] * fu) * fv
    return np.where((x > X0) & (x < X0 + NX - 1) & (y > Y0) & (y < Y0 + NY - 1), q, 1e3)


def keep_out(x, y):
    """True where something is built; for planting and crowds."""
    x, y = np.asarray(x, float), np.asarray(y, float)
    inside = (x > X0) & (x < X0 + NX - 1) & (y > Y0) & (y < Y0 + NY - 1)
    return inside & _cell(x, y, BUILT, np.logical_or)


def fixed(poly):
    w, X, Y = _window(np.min(poly, 0) - 2, np.max(poly, 0) + 2)
    FIXED[w] |= _edge_dist(np.asarray(poly, float), X, Y) < .5


def carve():
    """Lower the terrain sheets to the floors we built, and make core.ground agree."""
    import terrain
    base = getattr(terrain, "_uncut", None) or terrain.height
    terrain._uncut = base

    def height(x, y):
        x, y = np.asarray(x, float), np.asarray(y, float)
        return np.minimum(base(x, y), _limit(x, y))

    terrain.height = height
    c = bpy.data.collections.get("terrain")
    for o in (c.objects if c else []):
        if o.type != "MESH" or not len(o.data.vertices):
            continue
        co = np.empty(len(o.data.vertices) * 3, np.float32)
        o.data.vertices.foreach_get("co", co)
        co = co.reshape(-1, 3)
        z = np.minimum(co[:, 2], _limit(co[:, 0].astype(float), co[:, 1].astype(float)))
        if (z < co[:, 2]).any():
            co[:, 2] = z
            o.data.vertices.foreach_set("co", co.ravel())
            o.data.update()


def gz(x, y):
    return float(core.ground(float(x), float(y)))


# ---- Materials of our own ----------------------------------------------------------------------------------
def _guardian():
    """Dark figure stone: rain-washed high points, soot in the hollows, lichen on shoulders."""
    n = materials.Nodes("guardian")
    p = n.new("ShaderNodeNewGeometry").outputs["Pointiness"]
    big = n.noise(0.35, 5, 0.6)
    c = n.mix(n.ramp(big, 0.35, 0.68), (0.235, 0.215, 0.185), (0.135, 0.140, 0.128))
    runs = n.noise(1.0, 5, 0.6, n.scaled(2.2, 2.2, 0.16))
    c = n.mix(n.ramp(runs, 0.47, 0.66, 0.0, 0.78), c, (0.048, 0.045, 0.040))
    c = n.mix(n.ramp(p, 0.40, 0.495, 0.85, 0.0), c, (0.030, 0.028, 0.025))
    c = n.mix(n.ramp(p, 0.52, 0.62, 0.0, 0.55), c, (0.40, 0.37, 0.32))
    lich = n.math("MULTIPLY", n.ramp(n.up(), 0.25, 0.75), n.ramp(n.noise(1.7, 6, 0.7), 0.48, 0.60))
    c = n.mix(n.math("MULTIPLY", lich, 0.8), c, n.mix(n.noise(0.6), (0.36, 0.30, 0.10), (0.30, 0.33, 0.24)))
    return n.done(c, 0.83, n.bump(n.noise(5.0, 6, 0.7), 0.05))


def _dressed(name, a, b):
    """Squared stone in level courses; the joint pattern follows either wall direction."""
    n = materials.Nodes(name)
    q = n.new("ShaderNodeSeparateXYZ")
    n.put(q.inputs[0], n.pos)
    c = n.new("ShaderNodeCombineXYZ")
    n.put(c.inputs[0], n.math("ADD", n.math("MULTIPLY", q.outputs[0], .93), n.math("MULTIPLY", q.outputs[1], .71)))
    n.put(c.inputs[1], q.outputs[2])
    t = n.new("ShaderNodeTexBrick", offset=.5)
    n.put(t.inputs["Vector"], c.outputs[0])
    for k, v in (("Scale", 1.0), ("Mortar Size", .012), ("Mortar Smooth", .35), ("Bias", 0.0), ("Brick Width", 1.12), ("Row Height", .44)):
        t.inputs[k].default_value = v
    t.inputs["Color1"].default_value, t.inputs["Color2"].default_value, t.inputs["Mortar"].default_value = (*a, 1), (*b, 1), (.110, .100, .085, 1)
    up = n.ramp(n.math("ABSOLUTE", n.up()), .55, .8)                    # tops have no courses
    col = n.mix(up, t.outputs["Color"], n.mix(.5, a, b))
    col = n.mix(n.ramp(n.noise(1.3, 6, .65), .35, .75, 0, .45), col, (.10, .092, .078))
    runs = n.noise(1.0, 5, .6, n.scaled(1.6, 1.6, .10))
    col = n.mix(n.ramp(runs, .52, .72, 0, .5), col, (.085, .078, .066))
    col = n.mix(n.math("MULTIPLY", up, n.ramp(n.noise(.8, 5), .52, .68)), col, (.075, .095, .032))
    wet = n.ramp(n.height(), .8, 3.4, 1.0, 0.0)
    col = n.mix(wet, col, (.030, .034, .026))
    h = n.math("ADD", n.math("MULTIPLY", n.math("SUBTRACT", 1.0, t.outputs["Fac"]), n.math("SUBTRACT", 1.0, up)), n.math("MULTIPLY", n.noise(3.0, 5, .6), .4))
    return n.done(col, n.math("SUBTRACT", .86, n.math("MULTIPLY", wet, .5)), n.bump(h, .06))


def _field(name, a, b, rows):
    n = materials.Nodes(name)
    w = n.new("ShaderNodeTexWave", wave_type="BANDS", bands_direction="DIAGONAL")
    n.put(w.inputs["Vector"], n.pos)
    w.inputs["Scale"].default_value, w.inputs["Distortion"].default_value = rows, 0.6
    f = w.outputs["Fac"]
    c = n.mix(n.math("MULTIPLY", n.ramp(f, 0.2, 0.8), n.ramp(n.noise(0.3, 5), 0.2, 0.6)), a, b)
    return n.done(c, 0.95, n.bump(f, 0.12))


materials.MAKERS.update({
    "guardian": _guardian,
    "dressed": lambda: _dressed("dressed", (0.345, 0.315, 0.262), (0.270, 0.250, 0.215)),
    "tread": lambda: materials.plain("tread", (0.47, 0.435, 0.37), (0.33, 0.305, 0.26), 0.85, 0.9, 0, 0.03),
    "field_gold": lambda: _field("field_gold", (0.20, 0.13, 0.055), (0.46, 0.33, 0.10), 0.9),
    "field_green": lambda: _field("field_green", (0.10, 0.085, 0.040), (0.13, 0.21, 0.045), 0.7),
    "field_dark": lambda: _field("field_dark", (0.075, 0.050, 0.032), (0.12, 0.085, 0.052), 1.1),
    "road": lambda: materials.plain("road", (0.36, 0.29, 0.20), (0.25, 0.19, 0.125), 0.95, 0.7, 0, 0.04),
    "sack": lambda: materials.plain("sack", (0.50, 0.38, 0.22), (0.36, 0.26, 0.15), 0.95, 5.0, 0, 0.02),
    "clay": lambda: materials.plain("clay", (0.33, 0.13, 0.065), (0.20, 0.085, 0.050), 0.6, 3.0, 0, 0.01),
    "leaf": lambda: materials.plain("leaf", (0.055, 0.115, 0.020), (0.025, 0.060, 0.012), 0.7, 6.0, 0, 0.15),
    "bloom": lambda: materials.plain("bloom", (0.75, 0.10, 0.16), (0.80, 0.42, 0.50), 0.7, 9.0, 0, 0.05),
})


# ---- Small building tools -------------------------------------------------------------------------------------
def at(x, y, z, yaw=0.0, scale=1.0):
    return Matrix.Translation((x, y, z)) @ Matrix.Rotation(yaw, 4, "Z") @ Matrix.Scale(scale, 4)


def bar(g, a, b, w, h, mat, up=(0, 0, 1.0), xf=None):
    """Squared timber or stone from a to b."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    t = (b - a) / (np.linalg.norm(b - a) + 1e-9)
    u = np.cross(t, up)
    if np.linalg.norm(u) < 0.05:
        u = np.cross(t, (0, 1.0, 0))
    u /= np.linalg.norm(u)
    n = np.cross(u, t)
    v = [p + u * w / 2 * i + n * h / 2 * j for p in (a, b) for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
    g.add(v, [(0, 1, 2, 3), (7, 6, 5, 4)] + [(i, i + 4, (i + 1) % 4 + 4, (i + 1) % 4) for i in range(4)], mat, xf=xf)


def pipe(g, path, r, mat, segs=6, xf=None):
    p = np.asarray(path, float)
    if xf is not None:
        m = np.array(xf)
        p = p @ m[:3, :3].T + m[:3, 3]
        r = np.asarray(r) * float(np.linalg.norm(m[:3, 0]))
    g.tube(p, r, mat, segs)


def ball(g, c, r, mat, xf=None, segs=10, rings=6):
    """Ellipsoid; r is a number or (rx, ry, rz)."""
    r = np.broadcast_to(r, 3)
    a = np.linspace(-math.pi / 2, math.pi / 2, rings + 1)
    m = (xf or Matrix.Identity(4)) @ Matrix.Translation(c) @ Matrix.Diagonal((*map(float, r), 1))
    g.lathe([(max(math.cos(t), 1e-3), math.sin(t)) for t in a], mat, segs, m)


def rot2(p, yaw):
    c, s = math.cos(yaw), math.sin(yaw)
    p = np.asarray(p, float)
    return p @ np.array([[c, s], [-s, c]])


def roof(g, hx, hy, z, rise, mat="slate", xf=None, lift=1.2, ridge=None, rib=0.55, trim="gilt", soffit="timber_red", thick=0.28):
    """Hipped roof with a sagging slope and upswept corners. hx, hy are half sizes at the eaves, z the eave line."""
    rl = max(hx - hy * 0.92, 0.02) if ridge is None else ridge
    xf = xf or Matrix.Identity(4)

    def z_of(s, t):
        return z + rise * np.clip(1 - t, 0, 1) ** 1.75 + lift * np.abs(s) ** 3.2 * t ** 2.2

    def side(s, t, k):                       # k: 0 south, 1 east, 2 north, 3 west
        flare = 1 + 0.035 * np.abs(s) ** 4 * t ** 2
        if k % 2 == 0:
            q = np.stack([s * (rl + (hx - rl) * t) * flare, -hy * t * flare, z_of(s, t)], -1)
        else:
            q = np.stack([(rl + (hx - rl) * t) * flare, s * hy * t * flare, z_of(s, t)], -1)
        return q if k < 2 else q * (-1, -1, 1)
    T = np.linspace(0, 1, 9)
    for k in range(4):
        S, V = np.meshgrid(np.linspace(-1, 1, 21), T)
        top = side(S, V, k)
        low = top - (0, 0, thick)
        g.add(top.reshape(-1, 3), _quads(9, 21, True), mat, True, xf=xf)
        g.add(low.reshape(-1, 3), _quads(9, 21, False), soffit, True, xf=xf)
        e = np.stack([low[-1] - (0, 0, 0.10), top[-1] + (0, 0, 0.06)])
        g.add(e.reshape(-1, 3), _quads(2, 21, False), trim if trim else mat, False, xf=xf)
        # tile ribs run straight down the slope, from the ridge or the hip to the eave
        run = hx if k % 2 == 0 else hy
        inner = rl if k % 2 == 0 else 0.0
        for q in np.arange(-run + rib / 2, run, rib) if rib else ():
            t0 = max((abs(q) - inner) / max(run - inner, 1e-6), 0.02)
            if t0 > 0.97:
                continue
            t = np.linspace(t0, 1.0, max(int(8 * (1 - t0)) + 2, 3))
            w = inner + (run - inner) * t
            p = side(q / np.maximum(w, 1e-6), t, k) + (0, 0, 0.02)
            pipe(g, p, 0.085, mat, 4, xf)
        # hip rolls with curled ends
        t = np.linspace(0, 1.03, 12)
        p = side(np.ones(12), t, k) + (0, 0, 0.10)
        p[-1, 2] += 0.22 + lift * 0.12
        pipe(g, p, np.linspace(0.17, 0.24, 12), mat, 6, xf)
        if trim:
            ball(g, p[-1], (0.24, 0.24, 0.34), trim, xf, 8, 4)
    if rl > 0.3:
        g.box((-rl - 0.2, -0.24, z + rise - 0.1), (rl + 0.2, 0.24, z + rise + 0.55), mat, xf)
        for s in (-1, 1):
            pipe(g, [(s * (rl - 0.3), 0, z + rise + 0.3), (s * (rl + 0.35), 0, z + rise + 0.7), (s * (rl + 0.45), 0, z + rise + 1.3)],
                 [0.26, 0.22, 0.05], trim or mat, 8, xf)
    return z_of


def _quads(r, c, up):
    f = [(j * c + i, j * c + i + 1, (j + 1) * c + i + 1, (j + 1) * c + i) for j in range(r - 1) for i in range(c - 1)]
    return [q[::-1] for q in f] if up else f


def rafters(g, hx, hy, inx, iny, z, rise, xf, lift=1.2, step=0.6, mat="timber_red"):
    """Rafter ends fanning under the eaves from the wall plate (inx, iny)."""
    for k, (run, dep, ins) in enumerate(((hx, hy, iny), (hy, hx, inx)) * 2):
        for q in np.arange(-run * 0.97, run * 0.97, step):
            s = q / run
            a = np.array([q * min(1, ins / dep + 0.25), -ins * 0.98, z + rise * (1 - ins / dep) ** 1.75 - 0.42])
            b = np.array([q, -dep * 0.975, z - 0.36 + lift * abs(s) ** 3.2 * 0.95])
            m = xf @ Matrix.Rotation(k * math.pi / 2, 4, "Z")
            bar(g, a, b, 0.14, 0.18, mat, xf=m)


def window(g, m, w=1.0, h=1.7, awn=True):
    """Trapezoid black surround, dark opening, lintel and pleated white valance, on a wall matrix."""
    t = 0.30
    g.add([(-w / 2 - t, -0.05, -t * 0.7), (w / 2 + t, -0.05, -t * 0.7), (w / 2 + t * 0.6, -0.05, h + t * 0.5), (-w / 2 - t * 0.6, -0.05, h + t * 0.5)],
          [(0, 1, 2, 3)], "black", xf=m)
    g.box((-w / 2, -0.10, 0), (w / 2, -0.02, h), "void", m)
    g.box((-0.04, -0.14, 0), (0.04, -0.06, h), "timber_red", m)
    g.box((-w / 2, -0.14, h * 0.55), (w / 2, -0.06, h * 0.55 + 0.07), "timber_red", m)
    g.box((-w / 2 - 0.14, -0.22, -0.12), (w / 2 + 0.14, 0, 0), "timber", m)
    g.box((-w / 2 - 0.36, -0.36, h + 0.02), (w / 2 + 0.36, 0, h + 0.18), "timber_red", m)
    if awn:
        g.add([(-w / 2 - 0.3, -0.36, h + 0.02), (w / 2 + 0.3, -0.36, h + 0.02), (w / 2 + 0.3, -0.30, h - 0.28), (-w / 2 - 0.3, -0.30, h - 0.28)],
              [(3, 2, 1, 0)], "cloth_white", xf=m)


def doorway(g, m, w=2.4, h=2.9, arch=False):
    t = 0.45
    g.add([(-w / 2 - t, -0.05, 0), (w / 2 + t, -0.05, 0), (w / 2 + t * 0.7, -0.05, h + t), (-w / 2 - t * 0.7, -0.05, h + t)], [(0, 1, 2, 3)], "black", xf=m)
    g.box((-w / 2, -0.12, 0), (w / 2, -0.02, h), "void", m)
    for s in (-1, 1):
        g.box((s * w / 2 - 0.13, -0.28, 0), (s * w / 2 + 0.13, 0, h), "timber_red", m)
    g.box((-w / 2 - 0.5, -0.55, h), (w / 2 + 0.5, 0, h + 0.28), "timber_red", m)
    g.box((-w / 2 - 0.65, -0.70, h + 0.28), (w / 2 + 0.65, 0, h + 0.40), "gilt", m)


def crownband(g, top, z, h=1.5, out=0.12, coping="slate"):
    """Oxblood twig frieze between pale courses, closed by an overhanging coping."""
    p = offset_poly(top, -out)
    g.prism(offset_poly(top, -out - 0.10), z - 0.22, z, "white_trim")
    g.prism(p, z, z + h, "penma")
    g.prism(offset_poly(top, -out - 0.12), z + h, z + h + 0.20, "white_trim")
    g.prism(offset_poly(top, -out - 0.42), z + h + 0.20, z + h + 0.42, coping)
    g.prism(offset_poly(top, -out - 0.10), z + h + 0.42, z + h + 0.62, coping)


def block(g, poly, z0, z1, foot=None, batter=0.10, rows=(), sizes=(1.0, 1.7), gap=2.6, band=1.5, mat="white", stone=1.6, skip=()):
    """A citadel-style house or tower: stone foot, battered lime wall, windows, frieze and flat roof."""
    foot = z0 - 10 if foot is None else foot
    battered(g, offset_poly(poly, -(z0 + stone - foot) * 0.16 - 0.15), foot, z0 + stone, "ishigaki", 0.16)
    walls, top = battered(g, poly, z0 + stone - 0.4, z1, mat, batter)
    for i, w in enumerate(walls):
        for z in rows:
            if i in skip:
                continue
            u0, u1 = w.span(z)
            n = max(int((u1 - u0 - 1.6) / gap), 0)
            for u in (np.arange(n) - (n - 1) / 2) * gap + (u0 + u1) / 2:
                window(g, w.matrix(float(u), z), *sizes)
    if band:
        crownband(g, top, z1, band)
    g.prism(top, z1 + 0.1, z1 + band * 0.7 + 0.12, "earth_roof")
    return walls, top


def parapet(g, a, b, z, h=1.1, th=0.7, deep=0.8, z2=None, stripe=True, mat="white_bright"):
    """Limewashed breast wall with oxblood line and dark coping, from a to b (z to z2 if it steps)."""
    a, b = np.asarray(a, float)[:2], np.asarray(b, float)[:2]
    L = float(np.hypot(*(b - a)))
    if L < 0.05:
        return
    d = (b - a) / L
    m = Matrix.Translation((*a, 0)) @ Matrix.Rotation(math.atan2(d[1], d[0]), 4, "Z")
    n = 1 if z2 is None else max(int(round(L / 3.0)), 1)
    for i in range(n):
        q = z if z2 is None else z + (z2 - z) * i / n
        lo = q if z2 is None else z + (z2 - z) * (i + 1) / n
        hi = max(q, lo) + h
        x0, x1 = L * i / n, L * (i + 1) / n
        g.box((x0, -th / 2, min(q, lo) - deep), (x1, th / 2, hi), mat, m)
        if stripe:
            g.box((x0, -th / 2 - 0.025, hi - 0.34), (x1, th / 2 + 0.025, hi - 0.10), "penma", m)
        g.box((x0 - 0.07, -th / 2 - 0.13, hi), (x1 + 0.07, th / 2 + 0.13, hi + 0.15), "coping", m)
        g.box((x0 - 0.02, -th / 2 + 0.05, hi + 0.15), (x1 + 0.02, th / 2 - 0.05, hi + 0.26), "coping", m)


STEPS = dict(pos=[], yaw=[], size=[])
LANTERNS, TUBS = [], []


def step(x, y, z, yaw, w, tread, rng, high=0.42):
    """One course of the stair, in worn blocks. Nosing at (x, y), z the walking surface, front towards -Y local."""
    n = max(int(round(w / 2.1)), 1)
    for k in range(n):
        u = (k + 0.5) / n * w - w / 2
        STEPS["pos"].append((x + math.cos(yaw) * u, y + math.sin(yaw) * u, z + rng.uniform(-0.014, 0.008)))
        STEPS["yaw"].append(yaw + rng.uniform(-0.003, 0.003))
        STEPS["size"].append((w / n - 0.012, tread + 0.05 + rng.uniform(0, 0.02), high))


def flush_steps():
    g = Geo()
    g.box((-0.5, 0, -1), (0.5, 1, 0), "tread")
    scatter("steps", g.mesh("step"), STEPS["pos"], STEPS["yaw"], STEPS["size"], coll="landmarks")
    if LANTERNS:
        p = np.array(LANTERNS)
        scatter("lanterns", kit("kaido/joyato"), p[:, :3], p[:, 3], 1.0, coll="landmarks")
        ANCHOR["lamps"] += [tuple(q[:3] + (0, 0, 1.6)) for q in p]
    if TUBS:
        g = Geo()
        g.lathe([(0.42, 0), (0.62, 0.15), (0.70, 0.62), (0.78, 0.66), (0.78, 0.76), (0.62, 0.76), (0.5, 0.70)], "dressed", 10)
        rng = np.random.default_rng(3)
        for _ in range(16):
            a, r = rng.uniform(0, TAU), rng.uniform(0, 0.6)
            ball(g, (math.cos(a) * r, math.sin(a) * r, rng.uniform(0.95, 1.7)), rng.uniform(0.22, 0.42), "leaf", segs=6, rings=4)
        for _ in range(16):
            a, r = rng.uniform(0, TAU), rng.uniform(0.3, 0.9)
            ball(g, (math.cos(a) * r, math.sin(a) * r, rng.uniform(1.0, 1.95)), 0.085, "bloom", segs=5, rings=3)
        p = np.array(TUBS)
        scatter("planters", g.mesh("planter"), p[:, :3], p[:, 0] * 7.3, np.random.default_rng(4).uniform(0.85, 1.2, len(p)), coll="landmarks")


def platform(g, poly, z, foot=None, gaps=(), wall="ishigaki", floor="paving", batter=0.14, rail=True, h=1.1):
    """Paved terrace on battered stone. `gaps` are (x, y, radius) where the parapet is left open."""
    poly = np.asarray(poly, float)
    foot = min(gz(*p) for p in poly) - 10 if foot is None else foot
    battered(g, offset_poly(poly, -batter * (z - foot)), foot, z, wall, batter, floor, 0.16)
    g.prism(offset_poly(poly, -0.22), z - 0.45, z - 0.02, "dressed", False)
    claim(poly, z - 0.5)
    if not rail:
        return
    p = offset_poly(poly, 0.45)
    for a, b in zip(p, np.roll(p, -1, 0)):
        L = np.hypot(*(b - a))
        t = np.linspace(0, 1, max(int(L / 0.5), 2))
        q = a + (b - a) * t[:, None]
        ok = np.ones(len(t), bool)
        for gx, gy, r in gaps:
            ok &= np.hypot(q[:, 0] - gx, q[:, 1] - gy) > r
        i = 0
        while i < len(t):
            if ok[i]:
                j = i
                while j + 1 < len(t) and ok[j + 1]:
                    j += 1
                if j > i:
                    parapet(g, q[i], q[j], z, h)
                    for e, cut in ((i, i > 0), (j, j < len(t) - 1)):
                        if cut:                      # pier where the wall stops at an opening
                            g.box((q[e][0] - 0.65, q[e][1] - 0.65, z - 0.5), (q[e][0] + 0.65, q[e][1] + 0.65, z + h + 0.45), "white_bright")
                            g.box((q[e][0] - 0.80, q[e][1] - 0.80, z + h + 0.45), (q[e][0] + 0.80, q[e][1] + 0.80, z + h + 0.65), "coping")
                i = j + 1
            else:
                i += 1


# ---- Grand stair -------------------------------------------------------------------------------------------------
def flight(g, a, b, width, riser, rests, rng, side_mat="dressed", rail=True, deep=10.0, rest=4.0):
    """Stone flight from a (top) down to b with `rests` level landings. Returns the nosing profile function."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    L = float(np.hypot(*(b - a)[:2]))
    d = (b - a)[:2] / L
    left = np.array([-d[1], d[0]])
    yaw = math.atan2(d[1], d[0]) + math.pi / 2
    n = int(round((a[2] - b[2]) / riser))
    r = (a[2] - b[2]) / n
    tread = (L - rest * rests) / n
    at_rest = {int(round(n * (k + 1) / (rests + 1))) for k in range(rests)}
    s, S, Z = 0.0, [0.0], [a[2]]
    for i in range(1, n + 1):
        deepn = tread + (rest if i in at_rest else 0)
        s += deepn
        z = a[2] - r * i
        p = a[:2] + d * s
        step(p[0], p[1], z, yaw, width, deepn, rng)
        if i % 5 == 0:                                                # darker nosings, so the flight reads as steps from far off
            g.box((-width / 2, -.03, -.02), (width / 2, .35, .03), "coping", at(p[0], p[1], z, yaw))
        S += [s - deepn + 0.01, s]
        Z += [z, z]
        if i in at_rest:
            for q in (-1, 1):
                for e in (0.8, rest - 0.4):
                    c = a[:2] + d * (s - deepn + e) + left * q * (width / 2 + 0.45)
                    g.box((-0.6, -0.6, -1.5), (0.6, 0.6, 2.0), "white_bright", at(c[0], c[1], z, yaw))
                    g.box((-0.75, -0.75, 2.0), (0.75, 0.75, 2.2), "coping", at(c[0], c[1], z, yaw))
                    LANTERNS.append((c[0], c[1], z + 2.42, yaw))
    prof = lambda q: np.interp(q, S, Z)
    # Battered flanks rooted in the rock.
    half = width / 2 + 0.95
    st = np.linspace(0, L, max(int(L / 1.6), 2) + 1)
    zt = np.minimum(prof(st), prof(np.minimum(st + 1.6, L))) - 0.25
    for q in (-1, 1):
        edge = a[:2] + d * st[:, None] + left * q * half
        zb = core.ground(edge[:, 0] + left[0] * q * 2, edge[:, 1] + left[1] * q * 2) - deep
        zb = np.minimum(zb, zt - 3)
        rows = np.linspace(0, 1, 9)[:, None]
        z = zt + (zb - zt) * rows
        xy = edge + left * q * ((zt - z) * 0.13)[..., None]
        grid = np.concatenate([xy, z[..., None]], -1)
        g.grid(grid if q > 0 else grid[:, ::-1], side_mat, True, *( (zt - z, 99.0) if q > 0 else ((zt - z)[:, ::-1], 99.0)))
        if rail:
            k = max(int(L / 3.0), 1)
            for i in range(k):
                s0, s1 = L * i / k, L * (i + 1) / k
                p0, p1 = (a[:2] + d * e + left * q * (width / 2 + 0.45) for e in (s0, s1))
                hi = float(prof(s0 + 0.05))
                parapet(g, p0, p1, hi, 1.05, 0.9, hi - float(prof(s1)) + 0.9)
    claim_path([(*(a[:2] + d * e), float(prof(e))) for e in np.linspace(0, L, 25)], half, 0.7)
    path = [(*(a[:2] + d * e), float(prof(e))) for e in np.arange(0, L, .33)]
    ANCHOR["routes"].append((np.array(path), width / 2 - 0.8))
    return prof


def grand_stair():
    rng = np.random.default_rng(17)
    T, L, F = (np.array(core.STAIR[k]) for k in ("top", "landing", "foot"))
    d1, d2 = (L - T)[:2], (F - L)[:2]
    d1, d2 = d1 / np.hypot(*d1), d2 / np.hypot(*d2)
    n1, n2 = np.array([-d1[1], d1[0]]), np.array([-d2[1], d2[0]])   # left of each descent
    g = Geo()
    # Threshold outside the forecourt gate, turning the axis from the gate to the stair.
    a = np.array([*(T[:2] + d1 * 9.0), T[2]])
    head = np.array([a[:2] - n1 * 6.0, a[:2] + n1 * 6.0, (9.5, -157.5), (9.5, -152.4)])
    platform(g, head, T[2] - 0.02, gaps=[(*a[:2], 5.6), (0, -152.4, 9.6), (-7, -152.4, 6)])
    # Bastion where the stair turns: the tall corner of the sketch.
    c = L[:2]
    bast = np.array([c - d1 * 3.5 - n1 * 6.4, c - d1 * 3.5 + n1 * 6.0, c + d2 * 8.5 + n2 * 6.0, c + d2 * 8.5 - n2 * 6.0,
                     c + d1 * 9.6 + n1 * 4.0, c + d1 * 10.4 - n1 * 4.5, c - n1 * 11.0 + d1 * 4])
    h = bast.mean(0)
    bast = bast[np.argsort(np.arctan2(bast[:, 1] - h[1], bast[:, 0] - h[0]))]
    platform(g, bast, L[2], gaps=[(*(c - d1 * 3.5), 5.7), (*(c + d2 * 8.5), 5.7)])
    ANCHOR["areas"].append((offset_poly(bast, 1.6), L[2]))
    flight(g, a, (*(c - d1 * 3.5), L[2]), 10.0, 0.182, 1, rng, rest=2.4)
    end = np.array([*(F[:2] - d2 * 1.0), core.QUAY_Z])
    flight(g, (*(c + d2 * 8.5), L[2]), end, 10.0, 0.172, 2, rng)
    for q in (-1, 1):                                        # newels and lamps at the foot
        p = end[:2] + n2 * q * 6.2
        g.box((-1.1, -1.1, -4), (1.1, 1.1, 2.4), "white_bright", at(*p, core.QUAY_Z, math.atan2(d2[1], d2[0])))
        g.box((-1.3, -1.3, 2.4), (1.3, 1.3, 2.65), "coping", at(*p, core.QUAY_Z, math.atan2(d2[1], d2[0])))
        LANTERNS.append((*p, core.QUAY_Z + 2.95, 0))
    for p in (c + d1 * 5.5 - n1 * 4, c + d1 * 5.0 + n1 * 1.5, c - n1 * 7.5, c + n1 * 6.0):
        TUBS.append((*p, L[2]))
    LANTERNS.append((*(c + d1 * 7.2 - n1 * 1.0), L[2] + 0.3, 0.7))
    ANCHOR["poles"] += [(*(c - n1 * 9.0 + d1 * 4.5), L[2], 12.0, -.2, "red"), (*(c + d1 * 8.6 + n1 * 1.5), L[2], 12.0, .1, "gold"),
                        (*(end[:2] + n2 * 8.6), core.QUAY_Z, 11.0, 0, "blue"), (*(end[:2] - n2 * 8.6), core.QUAY_Z, 11.0, 0, "red")]
    g.obj("grand_stair", "landmarks")


# ---- Guardians ------------------------------------------------------------------------------------------------------
def loft(g, pts, radii, segs=18, front=(0, -1.0, 0), fold=None):
    """Closed limb with elliptical sections: radii are (across, front-to-back). fold(a, t) scales the section."""
    p = np.asarray(pts, float)
    t = np.linspace(0, 1, len(p))
    k = max(len(p) * 4, 10)                              # Catmull-Rom style resample keeps joints soft
    T = np.linspace(0, 1, k)
    m = np.gradient(p, t, axis=0)
    i = np.clip(np.searchsorted(t, T, "right") - 1, 0, len(p) - 2)
    h = (t[i + 1] - t[i])[:, None]
    q = ((T - t[i]) / (t[i + 1] - t[i]))[:, None]
    P = (2 * q ** 3 - 3 * q ** 2 + 1) * p[i] + (q ** 3 - 2 * q ** 2 + q) * h * m[i] + (3 * q ** 2 - 2 * q ** 3) * p[i + 1] + (q ** 3 - q ** 2) * h * m[i + 1]
    R = np.asarray([np.broadcast_to(r, 2) for r in radii], float)
    s = smooth(0, 1, q)
    R = R[i] * (1 - s) + R[i + 1] * s
    P = np.concatenate([[P[0]], P, [P[-1]]])
    R = np.concatenate([[[1e-4, 1e-4]], R, [[1e-4, 1e-4]]])
    d = np.gradient(P, axis=0)
    d[0], d[-1] = P[2] - P[1], P[-2] - P[-3]
    d /= np.linalg.norm(d, axis=1, keepdims=True) + 1e-12
    f = np.asarray(front, float)
    u = np.cross(d, f)
    u /= np.linalg.norm(u, axis=1, keepdims=True) + 1e-9
    w = np.cross(u, d)
    a = np.arange(segs) * TAU / segs
    F = np.ones((len(P), segs)) if fold is None else fold(a[None], np.linspace(0, 1, len(P))[:, None]) * np.ones((len(P), segs))
    v = P[:, None] + (u[:, None] * (np.cos(a) * F)[..., None] * R[:, :1, None] + w[:, None] * (np.sin(a) * F)[..., None] * R[:, 1:, None])
    r = len(P)
    g.add(v.reshape(-1, 3), [(i * segs + j, i * segs + (j + 1) % segs, (i + 1) * segs + (j + 1) % segs, (i + 1) * segs + j)
                             for i in range(r - 1) for j in range(segs)], "guardian", True)


def lames(g, m, a0, a1, rows, r0, r1, z0, z1, n=6, th=0.012, scallop=0.018, lap=0.35, bow=0.0):
    """Overlapping rows of small plates laced side by side, on an elliptical cone (radii at top r0, bottom r1).

    Angles run from the front (-Y) towards +X. Each plate has a rounded foot and a raised middle."""
    r0, r1 = np.broadcast_to(r0, 2).astype(float), np.broadcast_to(r1, 2).astype(float)
    cols = n * 4 + 1
    u = np.linspace(0, 1, cols)
    ang = math.radians(a0) + (math.radians(a1) - math.radians(a0)) * u
    cell = (u * n) % 1.0
    plate = np.sin(np.pi * np.where(np.isclose(u * n, np.round(u * n)), 0, cell)) ** 0.6
    for k in range(rows):
        t0, t1 = k / rows, min((k + 1 + lap) / rows, 1.12)
        g0 = []
        for j, t in enumerate(np.linspace(t0, t1, 4)):
            base = r0 + (r1 - r0) * t + bow * math.sin(math.pi * min(t, 1))
            lift = th * (0.4 + 1.6 * j / 3) + plate * th * 0.9 + (rows - k) * 0.0008
            z = z0 + (z1 - z0) * t - (scallop * plate if j == 3 else 0)
            g0.append(np.stack([np.sin(ang) * (base[0] + lift), -np.cos(ang) * (base[1] + lift), np.broadcast_to(z, cols)], -1))
        front = np.array(g0)
        back = front.copy()
        s = 1 - th * 1.2 / max(r0.mean(), 0.05)
        back[..., :2] *= s
        v = np.concatenate([front.reshape(-1, 3), back.reshape(-1, 3)])
        o = 4 * cols
        f = _quads(4, cols, True) + [tuple(i + o for i in q) for q in _quads(4, cols, False)]
        rim = [i for i in range(cols)] + [j * cols + cols - 1 for j in range(1, 4)] + [3 * cols + i for i in range(cols - 2, -1, -1)] + [cols * 2, cols]
        f += [(rim[i], rim[(i + 1) % len(rim)], rim[(i + 1) % len(rim)] + o, rim[i] + o) for i in range(len(rim))]
        g.add(v, f, "guardian", False, xf=m)


def look_to(o, z, front=(0, -1.0, 0)):
    """Frame at o with local z along `z` and local -Y as near `front` as it can be."""
    z = Vector(z).normalized()
    y = -Vector(front)
    y = (y - z * y.dot(z)).normalized()
    x = y.cross(z)
    return Matrix.Translation(o) @ Matrix((x, y, z)).transposed().to_4x4()


def warrior(pose, seed):
    """Armoured guardian about 1.95 m at human scale, facing -Y. Soft forms are fused by a voxel remesh, plates stay crisp."""
    rng = np.random.default_rng(seed)
    J = {k: np.array(v, float) for k, v in pose["joints"].items()}
    b, c = Geo(), Geo()                                   # body, crisp armour
    V = lambda *q: np.array(q, float)
    chest, pelvis = J["chest"], J["pelvis"]
    up = (J["neck"] - pelvis) / np.linalg.norm(J["neck"] - pelvis)
    turn = pose["turn"]
    tf = V(math.sin(turn), -math.cos(turn), 0)            # where the chest faces
    # Trunk under the armour
    loft(b, [pelvis - (0, 0, .10), pelvis, (pelvis + chest) / 2, chest, J["neck"] - up * .05, J["neck"] + up * .03],
         [(.15, .12), (.165, .125), (.145, .115), (.185, .135), (.13, .085), (.062, .062)], 24, tf)
    # Legs: full trousers bloused over the knee, greaves, heavy boots
    for s in "RL":
        hip, kn, an, toe = J["hip" + s], J["knee" + s], J["ankle" + s], J["toe" + s]
        sh = kn + (an - kn) * .30
        fold = lambda a, t, p=rng.uniform(0, 6): 1 + .075 * np.sin(5 * a + p + 3 * t) * np.sin(np.pi * t) + .035 * np.sin(11 * a + 2 * p) * t
        loft(b, [hip + (0, 0, .06), hip + (kn - hip) * .35, kn + (0, 0, .04), kn + (an - kn) * .12, sh, sh + (an - kn) * .06],
             [(.10, .11), (.125, .125), (.120, .125), (.128, .130), (.085, .09), (.05, .05)], 28, fold=fold)
        loft(b, [kn + (an - kn) * .2, kn + (an - kn) * .45, an + (0, 0, .03), an - (0, 0, .03)], [(.068, .075), (.066, .072), (.050, .056), (.055, .062)], 16)
        ft = toe - an
        loft(b, [an - ft * .42 + (0, 0, -.035), an + (0, 0, -.02), an + ft * .5 + (0, 0, -.045), toe + (0, 0, -.055)],
             [(.038, .040), (.055, .062), (.056, .046), (.040, .026)], 14, (0, 0, 1.0))
        gm = look_to(kn + (an - kn) * .27, kn - an, ft * (1, 1, 0) + (1e-6, 0, 0))
        for w0, w1, z0, z1 in ((.078, .068, .02, -.17), (.070, .064, -.13, -.25)):
            lames(c, gm, -95, 95, 1, w0, w1, z0, z1, 5, .010, .0)
        ball(c, (0, -.055, .055), (.060, .035, .062), "guardian", gm, 12, 8)          # knee cop
    # Hanging coat behind and between the tassets
    wa = pelvis + (0, 0, .10)
    # Skirt of lamellar panels, swung by the stance
    hm = look_to(wa, up * .6 + V(0, 0, 1), (tf + V(0, -1, 0)) / 2)
    for k, (a, w) in enumerate(((0, 40), (50, 44), (101, 46), (153, 46), (-50, 44), (-101, 46), (-154, 46))):
        sway = pose["swing"] * math.sin(math.radians(a)) * 10
        lames(c, hm @ Matrix.Rotation(math.radians(sway), 4, "X"), a - w / 2, a + w / 2, 6, (.180, .145), (.300 + .015 * (k % 2), .265), -.01, -.50 + .035 * (k % 3), 5)
    loft(b, [wa + (0, 0, -.02), wa + (0, 0, -.22), wa + (0, .02, -.52), wa + (0, .03, -.56)], [(.165, .13), (.21, .175), (.245, .215), (.10, .10)], 40,
         fold=lambda a, t: 1 + .06 * np.sin(9 * a) * t)
    # Cuirass: laced rows over a breastplate, shoulder straps
    cm = look_to(chest, up, tf)
    lames(c, cm, -180, 180, 5, (.205, .158), (.182, .142), .05, -.24, 26, .009, .010, .4)
    ball(c, (0, -.055, .085), (.172, .118, .098), "guardian", cm, 28, 12)
    lames(c, cm, -62, 62, 1, (.196, .160), (.212, .168), .070, .020, 9, .010, .010)
    ball(c, (0, -.172, .092), (.050, .020, .050), "guardian", cm, 20, 6)
    ball(c, (0, -.186, .092), (.026, .018, .026), "guardian", cm, 16, 6)
    nm = look_to(J["neck"] + (0, .01, .015), up, tf)
    lames(c, nm, -180, 180, 3, (.080, .082), (.180, .140), .045, -.085, 16, .008, .008, .4)              # laced gorget
    for s in (-1, 1):
        lames(c, cm, s * 38 - 9, s * 38 + 9, 1, (.150, .110), (.186, .160), .205, .080, 1, .010, .0)     # shoulder straps
    # Sash with a knot and flying ends
    ring = [(math.sin(a) * .190, -math.cos(a) * .150, .012 * math.sin(3 * a)) for a in np.linspace(0, TAU, 40)]
    for dz, r in ((.015, .026), (-.022, .024), (.045, .017)):
        pipe(b, np.array(ring) + (0, 0, dz), r, "guardian", 8, hm)
    ball(b, (.035, -.180, 0), (.042, .035, .040), "guardian", hm)
    for e, w in ((-.02, .020), (.085, .024)):
        q = [(.03, -.19, 0), (.03 + e * .6, -.235, -.12), (.02 + e * 1.6 + pose["swing"] * .04, -.290, -.30), (e * 2.3 + pose["swing"] * .09, -.305, -.46)]
        loft(b, [tuple(hm @ Vector(p)) for p in q], [(w, .012), (w * 1.4, .012), (w * 1.7, .012), (w * 2.0, .010)], 10)
    # Arms with full sleeves, splinted forearms and working fists
    for s, sg in (("R", -1), ("L", 1)):
        sh, el, ha = J["shoulder" + s], J["elbow" + s], J["hand" + s]
        fw = ha - el
        fold = lambda a, t, p=rng.uniform(0, 6): 1 + .07 * np.sin(6 * a + p + 7 * t) * np.sin(np.pi * t)
        loft(b, [sh + (chest - sh) * .25, sh, sh + (el - sh) * .5, el, el + fw * .28], [(.080, .080), (.088, .088), (.078, .080), (.084, .086), (.058, .058)], 20, fold=fold)
        loft(b, [el + fw * .1, el + fw * .45, ha - fw * .16, ha], [(.052, .052), (.054, .050), (.036, .036), (.036, .034)], 16)
        am = look_to(el + fw * .22, el - ha, V(sg, -.6, .3))
        lames(c, am, -110, 110, 4, (.062, .062), (.048, .048), .01, -.155, 4, .008, .006)
        grip = J["grip" + s] / np.linalg.norm(J["grip" + s])
        k = np.cross(grip, fw / np.linalg.norm(fw))
        k /= np.linalg.norm(k) + 1e-9
        ball(b, ha - fw / np.linalg.norm(fw) * .01, (.046, .046, .046), "guardian")
        for q in range(4):                                # fingers wrapped round the haft
            o = ha + grip * (q - 1.5) * .023 + fw / np.linalg.norm(fw) * .02
            ar = [o + (k * math.cos(t) + np.cross(k, grip) * math.sin(t)) * .034 for t in np.linspace(-2.4, 1.9, 9)]
            pipe(b, ar, .0135, "guardian", 6)
        # Great shoulder board: six laced rows hung over the upper arm
        arm = (sh - el) / np.linalg.norm(sh - el)
        hang = arm * .55 + V(0, 0, .75) + V(-sg, 0, 0) * .22
        sm = look_to(sh + V(sg * .012, 0, .055), hang, V(sg, -.38, 0))
        lames(c, sm, -74, 74, 6, (.128, .128), (.178, .158), .02, -.335, 7, .011, .012, .35, .012)
        ball(c, (0, -.02, .015), (.112, .125, .045), "guardian", sm, 18, 8)
        for q in (-1, 1):
            pipe(c, [(q * .07, -.05, .05), (q * .085, -.10, .045), (q * .095, -.135, .0)], .010, "guardian", 6, sm)
    # Head: mask, bowl, brow, flared neck guard, horns and flame crest
    hd = look_to(J["head"], pose["head_up"], V(math.sin(pose["gaze"]), -math.cos(pose["gaze"]), pose["nod"]))
    H = lambda *q: tuple(hd @ Vector(q))
    ball(b, H(0, -.005, 0), (.082, .092, .110), "guardian")
    loft(b, [H(0, -.045, -.05), H(0, -.075, -.085), H(0, -.070, -.112)], [(.055, .03), (.044, .032), (.022, .02)], 14)   # jaw
    loft(b, [H(0, -.096, .022), H(0, -.112, -.012), H(0, -.112, -.030)], [(.011, .011), (.017, .017), (.022, .013)], 10)  # nose
    for s in (-1, 1):
        ball(b, H(s * .045, -.080, -.022), (.026, .018, .020), "guardian")                                              # cheek
        pipe(b, [H(s * .008, -.100, .034), H(s * .036, -.102, .044), H(s * .070, -.078, .060)], [.012, .015, .010], "guardian", 8)   # scowling brow
        pipe(b, [H(s * .006, -.112, -.048), H(s * .034, -.106, -.052), H(s * .066, -.082, -.034), H(s * .088, -.066, .0)], [.013, .014, .010, .003], "guardian", 7)  # moustache
    a = np.linspace(0, math.pi / 2, 9)
    prof = [(.118 * math.cos(t) ** .8 + .001, .045 + .125 * math.sin(t)) for t in a]
    segs, rows = 48, []
    for r, z in prof:
        an = np.arange(segs) * TAU / segs
        q = r * (1 + .045 * np.abs(np.cos(an * 8)) ** 6)
        rows.append(np.c_[q * np.cos(an), q * np.sin(an) * 1.10, np.full(segs, z)])
    c.add(np.concatenate(rows), [(i * segs + k, i * segs + (k + 1) % segs, (i + 1) * segs + (k + 1) % segs, (i + 1) * segs + k)
                                 for i in range(len(rows) - 1) for k in range(segs)], "guardian", True, xf=hd)
    lames(c, hd, -52, 52, 1, (.118, .130), (.146, .185), .072, .038, 1, .012, 0)                                       # peak
    lames(c, hd, 62, 298, 4, (.122, .134), (.215, .205), .060, -.120, 13, .010, .010, .35)                              # neck guard
    for s in (-1, 1):
        t = np.linspace(0, 1, 14)
        horn = pose["horn"]
        q = np.stack([s * (.095 + horn[0] * np.sin(t * 2.0)), -.085 - .02 * np.sin(t * 3), .085 + horn[1] * t ** 1.15 + .02 * np.sin(t * 3)], -1)
        pipe(c, q, .026 * (1 - t) ** .75 + .0035, "guardian", 10, hd)
        lames(c, hd, s * 60 - 13, s * 60 + 13, 1, (.128, .150), (.170, .185), .075, .13, 1, .010, 0)                    # blown-back ears
        lames(c, hd, s * 60 - 13, s * 60 + 13, 1, (.128, .150), (.170, .185), .070, .062, 1, .010, 0)
    # flame-shaped comb, front to back over the bowl
    t = np.linspace(0, 1, 40)
    y, zb = -.115 + .24 * t, .045 + .128 * np.sqrt(np.clip(1 - ((t - .48) / .56) ** 2, 0, 1))
    zt = zb + pose["comb"] * (np.sin(np.pi * np.clip(t * 1.02, 0, 1)) ** .7) * (.72 + .28 * np.abs(np.sin(t * 11 + .6)))
    sheet = [np.stack([np.full(40, x), y + .04 * k, zb * (1 - k) + zt * k], -1) for x, k in ((-.013, 0), (-.005, 1), (.005, 1), (.013, 0))]
    c.add(np.concatenate(sheet), _quads(4, 40, True), "guardian", False, xf=hd)
    # Mantle: hangs from the shoulders, dragged sideways by the wind; it also carries the weight of the stone
    nu, nv = 60, 34
    S, U = np.meshgrid(np.linspace(-1, 1, nu), np.linspace(0, 1, nv))
    wind = pose["wind"]
    half = .20 + .20 * U ** .8
    ang = S * (1.35 - .15 * U)
    fold = (.030 * np.sin(S * 13 + 2.2 * U) + .016 * np.sin(S * 23 - 3 * U)) * U ** .7
    cx, cy = J["neck"][0], J["neck"][1] + .02
    x = cx + np.sin(ang) * half * 1.12 + wind * U ** 1.7 * (.75 + .25 * S)
    y = cy + .05 + np.cos(ang) * (.105 + .17 * U ** .8) + fold + .08 * U ** 2
    z = J["neck"][2] - .015 - .05 * np.abs(S) - U * (pose["mantle"] + .06 * np.sin(S * 4 + 1))
    outer = np.stack([x, y, z], -1)
    inner = outer - np.stack([np.sin(ang), np.cos(ang), 0 * ang], -1) * .032
    v = np.concatenate([outer.reshape(-1, 3), inner.reshape(-1, 3)])
    o = nu * nv
    rim = list(range(nu)) + [j * nu + nu - 1 for j in range(1, nv)] + [(nv - 1) * nu + i for i in range(nu - 2, -1, -1)] + [j * nu for j in range(nv - 2, 0, -1)]
    b.add(v, _quads(nv, nu, False) + [tuple(i + o for i in q) for q in _quads(nv, nu, True)] +
          [(rim[(i + 1) % len(rim)], rim[i], rim[i] + o, rim[(i + 1) % len(rim)] + o) for i in range(len(rim))], "guardian", True)
    pose["arm"](c, b, J)
    # rock underfoot
    ball(b, (0.03, .02, -.02), (.42, .30, .060), "guardian", None, 24, 6)
    return b, c


def _blade(g, a, d, flat, length, w, curve=0.0, th=0.018, tip=0.25):
    """Single-edged blade from a along d; `flat` is the direction of its width."""
    d, flat = (np.asarray(q, float) / np.linalg.norm(q) for q in (d, flat))
    n = np.cross(d, flat)
    t = np.linspace(0, 1, 22)
    wide = w * np.clip((1 - t) / tip, 0, 1) ** .55
    mid = np.asarray(a, float) + d * (t * length)[:, None] + flat * (curve * t ** 2)[:, None]
    back, edge = mid - flat * w * .5, mid - flat * w * .5 + flat * wide[:, None]
    ridge = back + (edge - back) * .45
    v = np.concatenate([back, ridge + n * th, edge, ridge - n * th])
    k = len(t)
    g.add(v, [(i + j * k, i + 1 + j * k, i + 1 + (j + 1) % 4 * k, i + (j + 1) % 4 * k) for j in range(4) for i in range(k - 1)], "guardian")


def _arm_sword(c, b, J):
    """Great sword across the body: right fist at the hilt, left palm steadying the blade."""
    a, e = J["handR"], J["handL"]
    d = (e - a) / np.linalg.norm(e - a)
    pipe(c, [a - d * .20, a - d * .1, a + d * .10], .017, "guardian", 8)
    ball(c, a - d * .215, .030, "guardian")
    g = a + d * .115
    f = np.cross(d, (0, -1.0, 0))
    pipe(c, [g - f * .10, g - f * .05, g, g + f * .05, g + f * .10], [.010, .017, .020, .017, .010], "guardian", 8)
    _blade(c, g, d, f, 1.12, .085, .06, .015)


def _arm_glaive(c, b, J):
    """Polearm grounded at the right side, sword hung at the left hip."""
    h = J["handR"]
    d = J["gripR"] / np.linalg.norm(J["gripR"])
    foot = h - d * (h[2] / d[2])
    top = h + d * .72
    pipe(c, [foot, h, top], .0185, "guardian", 10)
    for q in np.linspace(.35, .69, 5):
        pipe(c, [h + d * q, h + d * (q + .018)], .026, "guardian", 10)
    ball(c, top, (.040, .040, .032), "guardian")
    _blade(c, top, d, (-1.0, -.25, 0), .62, .115, .13, .017, .35)
    _blade(c, top + d * .10, (.9, .2, .55), (0, 0, 1.0), .15, .05, .03, .012, .6)
    # horsehair tassel streaming under the head
    for q in range(7):
        t = np.linspace(0, 1, 8)[:, None]
        p = top - d * .02 + V3(.24 + .02 * q, .05 * math.sin(q), -.10 - .035 * q) * t + V3(0, .02 * math.sin(q * 2), .05) * np.sin(t * 4)
        pipe(b, p, np.linspace(.020, .007, 8), "guardian", 6)
    hl = J["handL"]
    s = np.array([-.18, -.62, .22]) * -1
    s /= np.linalg.norm(s)
    pipe(c, [hl - s * .17, hl + s * .03], .016, "guardian", 8)
    ball(c, hl + s * .05, (.045, .045, .014), "guardian", None, 12, 5)
    pipe(c, [hl + s * .06, hl + s * .45 - V3(0, 0, .02), hl + s * .92 + V3(0, 0, .02)], [.024, .023, .017], "guardian", 10)


def V3(*q):
    return np.array(q, float)


POSES = [dict(  # weight on the right leg, sword drawn across, head turned to the sea
    joints=dict(pelvis=(-.03, 0, 1.0), chest=(.015, -.015, 1.37), neck=(.03, -.02, 1.575), head=(.025, -.055, 1.725),
                hipR=(-.125, 0, .97), kneeR=(-.165, -.055, .54), ankleR=(-.185, .035, .085), toeR=(-.255, -.165, .06),
                hipL=(.085, 0, .945), kneeL=(.225, -.190, .555), ankleL=(.285, -.130, .085), toeL=(.400, -.300, .06),
                shoulderR=(-.215, -.035, 1.485), elbowR=(-.435, -.150, 1.285), handR=(-.285, -.355, 1.375), gripR=(.72, 0, -.55),
                shoulderL=(.260, .010, 1.455), elbowL=(.420, -.130, 1.205), handL=(.215, -.350, 1.035), gripL=(.72, 0, -.55)),
    turn=-.22, swing=.7, gaze=.38, nod=-.10, head_up=(.05, -.03, 1.0), horn=(.150, .300), comb=.085, wind=.22, mantle=1.33, arm=_arm_sword),
    dict(  # weight on the left leg, glaive grounded, hand on the hilt, chin down
    joints=dict(pelvis=(.045, 0, 1.0), chest=(-.005, -.005, 1.38), neck=(-.03, -.015, 1.585), head=(-.045, -.055, 1.735),
                hipR=(-.075, 0, .945), kneeR=(-.225, -.150, .550), ankleR=(-.330, -.060, .085), toeR=(-.445, -.210, .06),
                hipL=(.140, 0, .97), kneeL=(.165, -.060, .54), ankleL=(.150, .040, .085), toeL=(.225, -.165, .06),
                shoulderR=(-.275, 0, 1.475), elbowR=(-.500, -.030, 1.335), handR=(-.560, -.215, 1.545), gripR=(.035, .02, 1.0),
                shoulderL=(.205, .0, 1.480), elbowL=(.435, .070, 1.270), handL=(.270, -.120, 1.095), gripL=(.18, .62, -.22)),
    turn=.24, swing=-.5, gaze=-.42, nod=-.22, head_up=(-.06, -.04, 1.0), horn=(.215, .205), comb=.150, wind=-.20, mantle=1.30, arm=_arm_glaive)]


def guardian(pose, x, y, z, yaw, scale, name, seed):
    body, crisp = warrior(pose, seed)
    o = body.obj(name, "landmarks")
    m = o.modifiers.new("fuse", "REMESH")
    m.mode, m.voxel_size, m.use_smooth_shade = "VOXEL", (0.016 if DRAFT else 0.0085), True
    s = o.modifiers.new("relax", "SMOOTH")
    s.factor, s.iterations = 0.5, 3
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(o.evaluated_get(dg))
    o.modifiers.clear()
    o.data = me
    if not me.materials:
        me.materials.append(materials.get("guardian"))
    p = crisp.obj(name + ".armour", "landmarks")
    for q in (o, p):
        q.matrix_world = at(x, y, z, yaw, scale)
    return o


def plinth(g, x, y, z, high, half, yaw):
    """Tall stepped pedestal rooted in the slope, with sunk panels and a heavy dark cornice."""
    m = at(x, y, 0, yaw)
    sq = lambda h: rot2(rect(-h, -h, h, h), yaw) + (x, y)
    foot = min(gz(*p) for p in sq(half + 1)) - 10
    battered(g, sq(half + 0.9 + (z + 1.2 - foot) * 0.10), foot, z + 1.2, "ishigaki", 0.10, "dressed")
    walls, top = battered(g, sq(half), z + 1.2, z + high - 1.7, "dressed", 0.035, None, 0.03, 1.5)
    g.prism(sq(half + 0.35), z + 1.2, z + 1.75, "dressed")
    for w in walls:
        for u in (0.29, 0.71):                               # framed panels, each with a plain boss
            k = w.matrix(w.length * u, z + 2.6)
            pw, ph = w.length * 0.165, high - 6.0
            for a, b in (((-pw, 0), (pw, 0.22)), ((-pw, ph - 0.22), (pw, ph)), ((-pw, 0), (-pw + 0.22, ph)), ((pw - 0.22, 0), (pw, ph))):
                g.box((a[0], -0.14, a[1]), (b[0], 0.02, b[1]), "dressed", k)
            ball(g, (0, 0, ph / 2), (pw * 0.52, 0.22, pw * 0.52), "guardian", k, 16, 6)
    q = z + high - 1.7
    for h0, a, b, mat in ((0.10, 0, 0.35, "dressed"), (0.40, 0.35, 1.0, "penma"), (0.75, 1.0, 1.35, "slate"), (0.55, 1.35, 1.7, "dressed")):
        g.prism(offset_poly(top, -h0), q + a, q + b, mat)
    claim(sq(half + 1.5), None)
    return Matrix(m)


def guardians():
    T, L = (np.array(core.STAIR[k]) for k in ("top", "landing"))
    d = (L - T)[:2] / np.hypot(*(L - T)[:2])
    n = np.array([-d[1], d[0]])
    g = Geo()
    for i, (s, off, yaw, seed) in enumerate(((36.0, -11.9, -0.30, 5), (23.0, 11.9, 0.34, 9))):
        p = T[:2] + d * s + n * off
        z = T[2] + (L[2] - T[2]) * (s - 9) / 37.0
        plinth(g, *p, z - 0.8, 12.0, 4.6, yaw)
        guardian(POSES[i], *p, z + 11.2 + 0.35, yaw, 9.3, f"guardian_{'ab'[i]}", seed)
    g.obj("plinths", "landmarks")


# ---- Twin-spired crown ---------------------------------------------------------------------------------------------
def spire_crown():
    try:
        import architecture
        z = float(getattr(architecture, "SPIRE_Z", 82.0))
    except ImportError:
        z = 82.0
    x, y = core.SPIRE
    k0 = 1.26                                                    # pavilion drawn at 1, built a quarter larger
    m = at(x, y - 4.0, z + 3.6, 0, k0)
    g = Geo()
    walls, top = battered(g, rect(x - 21.8, y - 18, x + 21.8, y + 10), z - 1, z + 2.6, "white", .05)
    crownband(g, top, z + 2.4, 1.3, .1)
    HX, HY, ROOF = 19.5, 12.5, 9.2                               # eaves half sizes, eave height
    # Two-stepped stone base with a balustrade
    g.box((-16.4, -10.6, -1.5), (16.4, 10.6, 0.7), "dressed", m)
    g.box((-15.6, -9.8, 0.7), (15.6, 9.8, 1.4), "dressed", m)
    for sx, sy, n, ax in ((0, -9.5, 13, 0), (0, 9.5, 13, 0), (-15.3, 0, 8, 1), (15.3, 0, 8, 1)):
        run = 15.3 if ax == 0 else 9.5
        for k in range(n + 1):
            q = -run + 2 * run * k / n
            p = (q, sy) if ax == 0 else (sx, q)
            g.box((p[0] - 0.13, p[1] - 0.13, 1.4), (p[0] + 0.13, p[1] + 0.13, 2.75), "timber_red", m)
            ball(g, (*p, 2.88), 0.17, "gilt", m, 8, 4)
        for h in (1.75, 2.5):
            a, b = ((-run, sy, h), (run, sy, h)) if ax == 0 else ((sx, -run, h), (sx, run, h))
            bar(g, a, b, 0.12, 0.16, "timber_red", xf=m)
    # Columns: 6 x 4, each with a stone shoe, gilt collar and spreading brackets
    cols = [(cx, cy) for cx in np.linspace(-13.2, 13.2, 6) for cy in (-7.6, -2.6, 2.6, 7.6) if abs(cx) > 12 or abs(cy) > 5 or abs(cx) > 6]
    for cx, cy in cols:
        k = m @ Matrix.Translation((cx, cy, 1.4))
        g.lathe([(0.75, 0), (0.80, 0.25), (0.55, 0.45), (0.50, 0.5), (0.47, 3.5), (0.40, 6.2)], "timber_red", 14, k)
        g.lathe([(0.48, 5.3), (0.56, 5.4), (0.56, 5.75), (0.48, 5.85)], "gilt", 14, k)
        for e, h in ((0.8, 6.15), (1.35, 6.60), (1.95, 7.05)):
            for a in (0, 1):
                v = (e, 0.24) if a == 0 else (0.24, e)
                g.box((-v[0], -v[1], h), (v[0], v[1], h + 0.34), "timber_red" if h < 6.9 else "cloth_blue", k)
        g.box((-0.55, -0.55, 6.05), (0.55, 0.55, 6.25), "gilt", k)
    for cy in (-7.6, 7.6):
        for h, t in ((7.35, 0.55), (8.55, 0.5)):
            bar(g, (-14.6, cy, h), (14.6, cy, h), 0.42, t, "timber_red" if h < 8 else "timber", xf=m)
        bar(g, (-14.0, cy - 0.24 * np.sign(cy) * -1, 7.35), (14.0, cy - 0.24 * np.sign(cy) * -1, 7.35), 0.06, 0.2, "gilt", xf=m)
    for cx in (-13.2, 13.2):
        for h, t in ((7.35, 0.55), (8.55, 0.5)):
            bar(g, (cx, -9.0, h), (cx, 9.0, h), 0.42, t, "timber_red" if h < 8 else "timber", xf=m)
    # Inner chamber: a small lattice shrine holding the great lamp that is lit at dusk
    g.box((-4.0, -2.6, 1.4), (4.0, 2.6, 2.4), "dressed", m)
    g.box((-3.4, -2.1, 2.4), (3.4, 2.1, 8.0), "timber", m)
    for q in np.linspace(-3.4, 3.4, 9):
        for s in (-1, 1):
            g.box((q - 0.07, s * 2.1 - 0.1, 2.4), (q + 0.07, s * 2.1 + 0.1, 8.0), "gilt", m)
    g.box((-14.4, -8.8, 8.7), (14.4, 8.8, 8.95), "timber", m)
    rise = 5.6
    prof = roof(g, HX, HY, ROOF, rise, "bronze", m, 2.6, 11.0, 0.62)
    rafters(g, HX, HY, 13.4, 7.8, ROOF, rise, m, 2.6, 0.75)
    # The horns: flared feet riding the roof, a long waist, a lip that opens again, ribbed and banded with gilt
    for s in (-1, 1):
        zz = np.array([-2.4, -0.8, .2, 1.2, 2.4, 4.0, 6, 8.5, 12, 16, 21, 26, 30.5, 33.6, 35.6, 36.6, 37.0])
        rr = np.array([7.8, 7.0, 6.0, 5.1, 4.25, 3.55, 3.0, 2.62, 2.32, 2.10, 1.94, 1.84, 1.80, 1.88, 2.08, 2.36, 2.30])
        Z = np.concatenate([np.linspace(-2.4, 8, 26), np.linspace(8.6, 37.0, 50)])
        R = np.interp(Z, zz, rr)
        for _ in range(3):
            R[1:-1] = (R[:-2] + 2 * R[1:-1] + R[2:]) / 4
        seg = 48
        a = np.arange(seg) * TAU / seg
        flute = 1 - 0.055 * np.abs(np.cos(a * 6)) ** 4
        lean = s * 0.9 * smooth(6, 37, Z) ** 1.6          # horns open slightly outwards
        base = prof(0.62, 0.55) - 0.4
        v = np.stack([s * 11.4 + lean[:, None] + R[:, None] * np.cos(a) * flute, R[:, None] * np.sin(a) * flute * (1 - .10 * smooth(4, -2, Z))[:, None],
                      base + Z[:, None] * np.ones(seg)], -1)
        g.add(v.reshape(-1, 3), [(i * seg + j, i * seg + (j + 1) % seg, (i + 1) * seg + (j + 1) % seg, (i + 1) * seg + j) for i in range(len(Z) - 1) for j in range(seg)],
              "bronze", True, xf=m)
        for h, t in ((6.4, .5), (7.4, .22), (14, .4), (14.9, .2), (22, .4), (28.6, .35), (29.5, .2), (34.8, .5)):
            r = float(np.interp(h, Z, R)) + 0.07
            k = m @ Matrix.Translation((s * 11.4 + float(np.interp(h, Z, lean)), 0, base + h))
            g.lathe([(r - .1, -t / 2), (r + .06, -t / 2), (r + .13, 0), (r + .06, t / 2), (r - .1, t / 2)], "gilt", 32, k)
        k = m @ Matrix.Translation((s * 11.4 + lean[-1], 0, base + 36.8))
        g.lathe([(2.3, 0), (2.45, .25), (2.0, .6), (1.0, .9), (.5, 1.3), (.55, 1.7), (.75, 2.1), (.45, 2.7), (.12, 3.4), (.05, 6.2)], "gilt", 20, k)
        ANCHOR["masts"].append(tuple(k @ Vector((0, 0, 3.0))))
    g.obj("spire_crown", "landmarks")


# ---- Roads -----------------------------------------------------------------------------------------------------------
def spline(pts, step=1.5):
    """Rounded polyline resampled at even spacing."""
    p = np.asarray(pts, float)
    for _ in range(3):
        q = np.repeat(p, 2, 0)[1:-1]
        q[0::2] = p[:-1] * 0.75 + p[1:] * 0.25
        q[1::2] = p[:-1] * 0.25 + p[1:] * 0.75
        p = np.concatenate([p[:1], q, p[-1:]])
    s = np.r_[0, np.cumsum(np.hypot(*np.diff(p[:, :2], axis=0).T))]
    t = np.linspace(0, s[-1], max(int(s[-1] / step), 2) + 1)
    return np.stack([np.interp(t, s, p[:, k]) for k in range(p.shape[1])], 1), t


def blur(v, sigma):
    k = np.exp(-0.5 * (np.arange(-int(3 * sigma), int(3 * sigma) + 1) / sigma) ** 2)
    pad = len(k) // 2
    return np.convolve(np.r_[np.full(pad, v[0]), v, np.full(pad, v[-1])], k / k.sum(), "valid")


def road(g, pts, width, z0=None, z1=None, mat="paving", walls=(True, True), soften=7, rng=None, foot=9.0, wall_mat="dressed", rail=0.85):
    """Lane on the ground with retaining sides; where it climbs faster than one in five it turns into steps."""
    rng = rng or np.random.default_rng(8)
    p, t = spline(pts)
    z = core.ground(p[:, 0], p[:, 1]) + 0.25
    ramp = t / t[-1]
    z[0], z[-1] = z0 if z0 is not None else z[0], z1 if z1 is not None else z[-1]
    line = z[0] + (z[-1] - z[0]) * ramp
    z = line + blur(z - line, soften) * np.minimum(1, np.minimum(t, t[-1] - t) / 12)
    d = np.gradient(p[:, :2], axis=0)
    d /= np.linalg.norm(d, axis=1, keepdims=True)
    left = np.c_[-d[:, 1], d[:, 0]]
    q = np.concatenate([p[:, :2], z[:, None]], 1)
    half = width / 2
    cross = np.array([-half, 0, half])
    sheet = np.stack([np.c_[q[:, :2] + left * c, z + (0.05 if c == 0 else 0)] for c in cross[::-1]], 0)
    g.grid(sheet, mat)
    for s, on in zip((-1, 1), walls):
        e = q[:, :2] + left * s * half
        zb = np.minimum(core.ground(e[:, 0], e[:, 1]), z) - foot
        o = e + left * s * 0.12 * foot
        a = np.stack([np.c_[e, z], np.c_[o, zb]], 0)
        g.grid(a if s > 0 else a[:, ::-1], "ishigaki", True)
        if on:
            for i in range(0, len(q) - 2, 2):
                parapet(g, e[i] + left[i] * s * 0.2, e[min(i + 2, len(q) - 1)] + left[min(i + 2, len(q) - 1)] * s * 0.2, max(z[i], z[min(i + 2, len(q) - 1)]), rail, 0.5,
                        1.1 + abs(z[i] - z[min(i + 2, len(q) - 1)]), None, False, wall_mat)
    slope = np.gradient(z, t)
    fine = np.arange(0, t[-1], 0.02)
    zf, sf = np.interp(fine, t, z), np.interp(fine, t, np.abs(slope))
    course = np.floor(zf / 0.17)
    for i in np.flatnonzero(np.diff(course) != 0):
        if sf[i] > 0.2:
            up = zf[i + 1] > zf[i]
            x, y = np.interp(fine[i], t, p[:, 0]), np.interp(fine[i], t, p[:, 1])
            dx, dy = np.interp(fine[i], t, d[:, 0]), np.interp(fine[i], t, d[:, 1])
            yaw = math.atan2(dy, dx) + (-math.pi / 2 if up else math.pi / 2)
            step(x, y, max(course[i], course[i + 1]) * 0.17 + 0.12, yaw, width, 0.17 / sf[i] + 0.06, rng, 0.3)
    claim_path(q, half, 0.35, 1.6)
    for a, b in zip(q[:-1:2], q[2::2]):
        e = (b - a)[:2] / (np.hypot(*(b - a)[:2]) + 1e-9)
        k = np.array([-e[1], e[0]]) * (half + .4)
        fixed([a[:2] - k, b[:2] - k, b[:2] + k, a[:2] + k])
    ANCHOR["routes"].append((q, half - 0.6))
    return q


# ---- Harbour and lower town ------------------------------------------------------------------------------------------
QUAY = np.array([(-56, -236), (50, -236), (53, -222), (51, -201), (-24, -201), (-56, -208)], float)
ARM = np.array([(-56, -288), (-45, -288), (-45, -235), (-56, -235)], float)
GATE = (38.0, -214.0)


def crane_mesh():
    """Treadwheel crane, boom towards -Y."""
    g = Geo()
    g.box((-1.8, -1.6, 0), (1.8, 2.4, 0.35), "timber")
    for s in (-1, 1):
        bar(g, (s * 1.5, 1.9, 0.3), (s * 0.35, -0.2, 7.4), 0.28, 0.28, "timber")
        bar(g, (s * 1.5, -1.3, 0.3), (s * 0.35, -0.2, 7.4), 0.28, 0.28, "timber")
        bar(g, (s * 1.32, -0.95, 1.6), (s * 1.32, 1.5, 1.6), 0.18, 0.18, "timber")
        bar(g, (s * 0.30, 1.0, 5.2), (s * 0.30, -7.6, 10.2), 0.22, 0.30, "timber_pale")
    for q in np.linspace(0, 1, 7):
        p = np.array((0, 1.0, 5.2)) * (1 - q) + np.array((0, -7.6, 10.2)) * q
        bar(g, p - (0.36, 0, 0), p + (0.36, 0, 0), 0.14, 0.14, "timber")
    a = np.linspace(0, TAU, 25)
    for x in (-0.95, 0.95):
        g.tube([(x, 0.4 + 1.75 * math.cos(t), 2.3 + 1.75 * math.sin(t)) for t in a], 0.09, "timber_pale", 5)
        for t in a[:-1:4]:
            bar(g, (x, 0.4, 2.3), (x, 0.4 + 1.75 * math.cos(t), 2.3 + 1.75 * math.sin(t)), 0.09, 0.09, "timber")
    for t in a[:-1]:
        bar(g, (-0.95, 0.4 + 1.7 * math.cos(t), 2.3 + 1.7 * math.sin(t)), (0.95, 0.4 + 1.7 * math.cos(t), 2.3 + 1.7 * math.sin(t)), 0.24, 0.05, "timber")
    g.tube([(0, 0.4, 4.0), (0, 0.6, 5.6), (0, -7.6, 10.35)], 0.035, "sack", 4)
    g.tube([(0, -7.6, 10.3), (0, -7.6, 3.6)], 0.04, "sack", 4)
    g.box((-0.65, -8.25, 2.2), (0.65, -6.95, 3.3), "timber_pale")
    for s in (-1, 1):
        g.tube([(s * 0.6, -7.6, 3.3), (0, -7.6, 3.9)], 0.03, "sack", 4)
    return g.mesh("crane")


def goods_meshes():
    """Crate stack, barrels, sack heap, jars, bales under a cloth."""
    out, rng = [], np.random.default_rng(21)
    g = Geo()
    for x, y, z, s, a in ((0, 0, 0, 1.1, .1), (1.2, .2, 0, 1.0, -.2), (.5, .1, 1.1, .9, .4), (-.1, 1.3, 0, 1.2, .05)):
        m = at(x, y, z, a, s)
        g.box((-.5, -.5, 0), (.5, .5, 1), "timber_pale", m)
        for k in (0.0, .9):
            g.box((-.54, -.54, k), (.54, .54, k + .1), "timber", m)
    out.append(g.mesh("crates"))
    g = Geo()
    for x, y in ((0, 0), (.85, .1), (.4, .8), (1.3, .85)):
        g.lathe([(.05, 0), (.30, 0), (.38, .3), (.40, .5), (.38, .7), (.30, 1.0), (.05, 1.0)], "timber_pale", 10, at(x, y, 0))
        for h in (.2, .75):
            g.lathe([(.36, h), (.40, h + .02), (.40, h + .08), (.36, h + .1)], "iron", 10, at(x, y, 0))
    out.append(g.mesh("barrels"))
    g = Geo()
    for k in range(13):
        lay = 0 if k < 7 else 1 if k < 11 else 2
        ball(g, (rng.uniform(-1, 1) * (1.2 - lay * .4), rng.uniform(-.6, .6) * (1 - lay * .3), .22 + lay * .36), (.48, .30, .22), "sack", segs=8, rings=5)
    out.append(g.mesh("sacks"))
    g = Geo()
    for k in range(7):
        g.lathe([(.12, 0), (.26, .15), (.34, .45), (.26, .78), (.13, .9), (.17, .98)], "clay", 10, at((k % 4) * .72 + rng.uniform(-.08, .08), (k // 4) * .75, 0, 0, rng.uniform(.8, 1.15)))
    out.append(g.mesh("jars"))
    g = Geo()
    x, y = np.meshgrid(np.linspace(-1.6, 1.6, 9), np.linspace(-1, 1, 7))
    z = .95 * (1 - np.abs(x / 1.6) ** 6) * (1 - np.abs(y) ** 6) * (1 + .16 * np.sin(x * 3.1 + 1) * np.cos(y * 2.6)) + .06 + .05 * np.sin(x * 9 + y * 5)
    g.grid(np.stack([x, y, z * (np.maximum(np.abs(x) / 1.6, np.abs(y)) < .99)], -1), "sail")
    for u in (-.8, 0, .8):
        g.tube([(u, -1.02, .05), (u, -.8, .85), (u, .8, .85), (u, 1.02, .05)], .03, "sack", 4)
    out.append(g.mesh("covered"))
    return out


def white_house(w, d, storeys, seed, body="white", hip=False):
    """Flat-roofed lime house of the citadel's own kind; front on y = 0 facing -Y, centred on x."""
    rng = np.random.default_rng(seed)
    g = Geo()
    H = 3.3 * storeys + 0.6
    base = rect(-w / 2, 0, w / 2, d)
    battered(g, offset_poly(base, -1.45), -11, 0.9, "ishigaki", 0.12, None, 0.08)
    crowns = [(base, 0.7, H)]
    if storeys > 1 and rng.random() < 0.6:                          # a taller part to one side
        k = rng.choice((-1, 1)) * w * 0.18
        crowns = [(base, 0.7, H - 3.3), (rect(-w / 2 + max(k, 0) * 1.6 + .1, 0.6, w / 2 + min(k, 0) * 1.6 - .1, d - .2), H - 3.8, H)]
    for n, (poly, z0, z1) in enumerate(crowns):
        walls, top = battered(g, poly, z0, z1, body, 0.055, None, 0.05)
        crownband(g, top, z1, 0.62, 0.05)
        g.prism(top, z1, z1 + 0.5, "earth_roof")
        for i, wl in enumerate(walls):
            for z in np.arange(1.1 if n == 0 else z0 + 1.6, z1 - 1.9, 3.3):
                low = n == 0 and z < 2
                u0, u1 = wl.span(z)
                cnt = max(int((u1 - u0 - .8) / 2.2), 1)
                for j, u in enumerate((np.arange(cnt) - (cnt - 1) / 2) * 2.2 + (u0 + u1) / 2):
                    if low and i == 0 and j == cnt // 2:
                        doorway(g, wl.matrix(float(u), 0.75), 1.3, 2.15)
                    elif rng.random() < (0.75 if i == 0 else 0.45):
                        window(g, wl.matrix(float(u), z + (0.5 if low else 0)), .85, 1.25)
    if hip:                                                          # tiled roof on short posts over an open loft
        c = crowns[-1][0].mean(0)
        hx, hy = np.ptp(crowns[-1][0], 0) / 2
        m = at(c[0], c[1], H + .6)
        g.box((-hx + .9, -hy + .9, 0), (hx - .9, hy - .9, 1.0), "timber", m)
        for a in np.linspace(-hx + .7, hx - .7, 4):
            for q in (-hy + .7, hy - .7):
                g.box((a - .09, q - .09, 0), (a + .09, q + .09, 1.2), "timber_red", m)
        roof(g, hx + .75, hy + .75, 1.15, 1.9, "slate", m, .55, None, .5, None, "timber", .18)
    t = crowns[-1][0]
    for p in () if hip else offset_poly(t, .9):                                   # corner horns with a tuft, kindling stacked along the edge
        g.box((p[0] - .3, p[1] - .3, H + .5), (p[0] + .3, p[1] + .3, H + 1.7), "white_trim", taper=.05)
        g.tube([(*p, H + 1.6), (*p, H + 3.2)], .035, "timber", 4)
    if not hip:
        g.box((-w * .3, 0.7, H + .5), (w * .25, 1.2, H + 1.2), "timber")
    if rng.random() < .7:                                            # awning over the door
        g.add([(-w * .28, -.15, 3.35), (w * .28, -.15, 3.35), (w * .30, -1.9, 2.65), (-w * .30, -1.9, 2.65)], [(3, 2, 1, 0)], rng.choice(["cloth_red", "cloth_gold", "cloth_blue"]))
        for s in (-1, 1):
            bar(g, (s * w * .29, -1.85, 0), (s * w * .29, -1.85, 2.7), .09, .09, "timber")
    return g.mesh(f"white_house.{seed}")


HOUSES = [("machi/machiya_shopfront_lod1", 4.2, 8, .9), ("machi/narrow_row_house_lod1", 4.2, 6, .5), ("machi/dense_tenement_block_lod1", 8.4, 6.6, .55),
          ("machi/cliff_stilt_house_lod1", 7.4, 6.6, .9), ("machi/stepped_duplex_lod1", 9.2, 8, .9), ("machi/courtyard_house_lod1", 11.2, 10, .45)]


def _lifted(me):
    """Copy of a kit mesh whose charred timber is weathered brown instead of black."""
    me = me.copy()
    for i, m in enumerate(me.materials):
        if m and m.name.startswith("trim_"):
            name = "weathered_" + m.name
            q = bpy.data.materials.get(name)
            if q is None:
                q = m.copy()
                q.name = name
                t = q.node_tree
                p = t.nodes["Principled BSDF"].inputs
                for k, dull in (("Metallic", 0.0), ("Roughness", 0.85), ("Specular IOR Level", 0.1)):    # no mirror flash off old boards
                    for link in list(p[k].links):
                        t.links.remove(link)
                    p[k].default_value = dull
                b = p["Base Color"]
                if b.links:
                    src = b.links[0].from_socket
                    x = t.nodes.new("ShaderNodeMix")
                    x.data_type, x.blend_type = "RGBA", "ADD"
                    x.inputs["Factor"].default_value = 1.0
                    t.links.new(src, x.inputs[6])
                    x.inputs[7].default_value = (.105, .066, .042, 1)
                    t.links.new(x.outputs[2], b)
            me.materials[i] = q
    return me


class Village:
    """Collects houses of both families and lays them out along terraces."""

    def __init__(self):
        self.src, self.size = [], []
        for path, w, d, k in HOUSES:
            me = kit(path)
            v = np.empty(len(me.vertices) * 3, np.float32)
            me.vertices.foreach_get("co", v)
            v = v.reshape(-1, 3)
            if abs(v[:, 0].min() + v[:, 0].max()) > 0.1:                # centre the front edge on the origin
                me.transform(Matrix.Translation((-(v[:, 0].min() + v[:, 0].max()) / 2, 0, 0)))
            self.src.append(_lifted(me))
            self.size.append((w, d, k))
        for i, (w, d, s, k, body, hip) in enumerate(((7.5, 8, 2, 1.0, "white", False), (9.5, 8.5, 2, 1.0, "white", False), (6.5, 7, 3, 1.0, "white", False),
                                                     (12, 9, 2, .7, "white_bright", False), (8, 8, 3, .8, "white", False), (6, 7, 1, .7, "white", False),
                                                     (8.5, 8, 2, 1.0, "white", True), (7, 7.5, 2, .7, "ochre", False), (10.5, 8, 2, .8, "white_bright", True), (6.5, 7, 2, .7, "white", True))):
            self.src.append(white_house(w, d, s, 100 + i, body, hip))
            self.size.append((w, d, k))
        self.at, self.last = [], -1

    def put(self, i, x, y, z, yaw, s=1.0):
        self.at.append((x, y, z, yaw, s, i))
        w, d, _ = self.size[i]
        poly = rot2(rect(-w / 2, 0, w / 2, d), yaw) + (x, y)
        claim(poly, None)
        if i == 2 or i >= 6:
            ANCHOR["roofs"].append((x - math.sin(yaw) * d * .5, y + math.cos(yaw) * d * .5, z + {2: 13.8, 11: 5.5, 8: 12.0, 10: 12.0}.get(i, 9.0) + (2.6 if i in (12, 14, 15) else 0)))

    def pick(self, rng, room=99, tall=99):
        high = (6.8, 6.8, 13.8, 10, 9.6, 7.4, 8.3, 8.3, 11.6, 8.3, 11.6, 5.0, 9.3, 8.3, 9.3, 9.3)
        p = np.array([k if w < room and i != self.last and high[i] < tall + 1.5 else 0 for i, (w, d, k) in enumerate(self.size)])
        self.last = int(rng.choice(len(p), p=p / p.sum())) if p.sum() else -1
        return self.last

    def done(self):
        q = np.array(self.at)
        # the kits carry shallow bases, so a stone socle continues each one into the hill
        g = Geo()
        g.box((-.5, 0, -14), (.5, 1, 0), "ishigaki")
        k = q[q[:, 5] < 6]
        if len(k):
            wd = np.array([self.size[int(i)][:2] for i in k[:, 5]])
            scatter("house_socles", g.mesh("socle"), k[:, :3] - (0, 0, 1.0), k[:, 3], np.c_[wd * .97, np.ones(len(k))], coll="landmarks")
        scatter("houses", self.src, q[:, :3], q[:, 3], q[:, 4], q[:, 5], coll="landmarks")
        return len(q)


def lower_town(town):
    """Quay rows, then houses climbing the crag on stepped retaining walls. Each terrace is broken into
    short lengths of slightly different height, so no row reads as one long shelf."""
    rng = np.random.default_rng(29)
    Q = core.QUAY_Z
    g = Geo()
    free = lambda p: not _cell(p[:, 0], p[:, 1], FIXED, np.logical_or).any()
    for x0, x1, yf in ((-19, 7, -219.6), (-51, -24, -207.0), (17, 29, -207.2), (46.5, 52, -209)):
        x = x0
        while x < x1 - 3:
            n = town.pick(rng, min(x1 - x, 12))
            if n < 0:
                break
            w, d, _ = town.size[n]
            if free(rect(x + .4, yf + 1, x + w - .4, yf + d - 1.5)):
                town.put(n, x + w / 2, yf + rng.uniform(-.5, .5), Q, rng.normal(0, .015))
            x += w + rng.choice((.3, .8, 1.8))
    for k, (x0, x1, yf, z0, tall) in enumerate(((19, 47, -199.0, 11.5, 8), (13, 62, -190.6, 19.0, 8), (4, 74, -182.0, 27.0, 10), (6, 64, -173.6, 35.2, 8),
                                                (-58, -40, -200.5, 11.0, 8), (-60, -43, -192.0, 19.0, 9))):
        x = x0 + rng.uniform(0, 2)
        while x < x1 - 7:
            run = min(rng.uniform(10, 21), x1 - x)
            z = z0 + rng.uniform(-1.1, 1.1)
            y = yf + 1.6 * float(core.noise(x / 17.0, k * 3.3, 61))
            a = rng.normal(0, .045)
            box = rot2(rect(0, 0, run, 10.0), a) + (x, y)
            probe = rot2(rect(.3, .6, run - .3, 7.5), a) + (x, y)
            probe = np.concatenate([probe, (probe + np.roll(probe, 1, 0)) / 2])
            if not free(probe):
                x += 2.5
                continue
            ground = core.ground(probe[:, 0], probe[:, 1])
            platform(g, box, z, min(float(ground.min()), z) - 9, rail=False, batter=.07, floor="paving")
            p0, p1 = box[0], box[1]
            e = (p1 - p0) / np.hypot(*(p1 - p0))
            n = np.array([-e[1], e[0]])
            style = rng.choice(3)
            if style == 2:                                            # timber rail
                for h in (.5, 1.0):
                    bar(g, (*(p0 + n * .3), z + h), (*(p1 + n * .3), z + h), .09, .11, "timber")
                for u in np.arange(.2, run, 1.8):
                    bar(g, (*(p0 + n * .3 + e * u), z - .3), (*(p0 + n * .3 + e * u), z + 1.1), .12, .12, "timber")
            else:
                parapet(g, p0 + n * .35, p1 + n * .35, z, .85, .42, .5, None, False, ("white_bright", "dressed")[style])
            ANCHOR["routes"].append((np.array([[*(p0 + n * 1.5 + e * .8), z], [*(p1 + n * 1.5 - e * .8), z]]), .6))
            # steps down against the wall to the lane below
            if run > 12 and k not in (0, 4):
                s0 = p0 + e * 1.0 - n * 1.15
                for i in range(int(7.4 / .2)):
                    q = s0 + e * i * .29
                    if i * .29 < run - 2:
                        step(*q, z - .2 * (i + 1), a - math.pi / 2, 1.7, .30, rng, 2.2)
            u = .2
            while u < run - 3:
                i = town.pick(rng, run - u + .5, tall)
                if i < 0:
                    break
                w = town.size[i][0]
                back = 2.4 + rng.choice((0, .3, .9))
                o = p0 + e * (u + w / 2) + n * back
                town.put(i, *o, z, a + rng.normal(0, .015), rng.uniform(.95, 1.02))
                u += w + rng.choice((.15, .5, 1.3), p=(.5, .3, .2))
            if run - u > 1.5:
                TUBS.append((*(p0 + e * (run - .9) + n * 3.2), z))
            x += run + rng.choice((.1, .3, 2.2), p=(.4, .35, .25))
    g.obj("lower_town", "landmarks")


def frontage(town, q, side, rng, off=3.6, gap=(1, 5), stop=(0.05, 0.95), slope=5.0, tall=8.0):
    """Houses along one side of a road, each on its own socle, wherever the ground lets them stand."""
    s = np.r_[0, np.cumsum(np.hypot(*np.diff(q[:, :2], axis=0).T))]
    u = s[-1] * stop[0]
    while u < s[-1] * stop[1]:
        n = town.pick(rng, 99, tall)
        w, d, _ = town.size[n]
        if u + w / 2 + 1.5 > s[-1]:
            break
        p = np.array([np.interp(u + w / 2, s, q[:, k]) for k in range(3)])
        e = np.array([np.interp(u + w / 2 + 1, s, q[:, k]) for k in range(2)]) - p[:2]
        e /= np.hypot(*e)
        nrm = np.array([-e[1], e[0]]) * side
        yaw = math.atan2(-nrm[1], -nrm[0]) + math.pi / 2             # front turned to the road
        o = p[:2] + nrm * off
        foot = rot2(rect(-w / 2 - .3, .2, w / 2 + .3, d), yaw) + o
        H = core.ground(foot[:, 0], foot[:, 1])
        probe = np.concatenate([foot, [foot.mean(0)]])
        if H.max() - H.min() < slope and H.min() > 5 and not _cell(probe[:, 0], probe[:, 1], BUILT, np.logical_or).any() and abs(H.mean() - p[2]) < 5:
            z = max(float(np.median(H)), p[2] - .4 if abs(H.max() - p[2]) < 2.5 else -99) + .15
            claim(foot, z - .3, 1.5)
            town.put(n, *o, z, yaw)
            u += w + rng.uniform(*gap)
        else:
            u += 3


def harbour(town):
    rng = np.random.default_rng(23)
    Q = core.QUAY_Z
    g = Geo()
    FIXED[:] = BUILT
    platform(g, QUAY, Q, -16, rail=False)
    platform(g, ARM, Q + .02, -20, rail=False)
    ANCHOR["areas"] += [(np.array([(-40, -234), (34, -234), (30, -222), (4, -221), (-40, -222)], float), Q), (offset_poly(ARM, 1.5), Q)]
    # Kerb of long stones round the water's edge
    for a, b in (((-45, -236), (50, -236)), ((-45, -288), (-45, -236)), ((-56, -288), (-45, -288)), ((-56, -212), (-56, -288))):
        a, b = np.array(a, float), np.array(b, float)
        L = np.hypot(*(b - a))
        d = (b - a) / L
        for s in np.arange(0, L - .1, 2.0):
            p, q = a + d * (s + .02), a + d * min(s + 1.98, L)
            n = np.array([-d[1], d[0]]) * .35
            bar(g, (*(p + n), Q + .12), (*(q + n), Q + .12), .8, .34, "dressed")
    bol, piles = Geo(), Geo()
    bol.lathe([(.30, 0), (.30, .1), (.20, .2), (.18, .55), (.30, .72), (.30, .84), (.05, .92)], "iron", 10)
    piles.lathe([(.20, 0), (.20, 8.6), (.05, 8.9)], "timber", 7)
    B = [(x, -235.2, 0) for x in np.arange(-41, 49, 6)] + [(-45.8, y, 0) for y in np.arange(-285, -238, 6)] + [(-55.2, y, 0) for y in np.arange(-285, -214, 8)]
    scatter("bollards", bol.mesh("bollard"), [(x, y, Q + .28) for x, y, _ in B], coll="landmarks")
    P = [(x, -236.75 - .35, -4.0) for x in np.arange(-43, 50, 3.4) if not 4 < x < 28] + [(-44.4 + .35, y, -4.0) for y in np.arange(-287, -238, 3.4)]
    P += [(x + dx, y, -3.4) for x, y0 in ((-24, -237.5), (36, -237.5)) for y in np.arange(-252, y0, 3.5) for dx in (-1.5, 1.5)]
    scatter("piles", piles.mesh("pile"), P, 0, rng.uniform(.95, 1.05, len(P)), coll="landmarks")
    for x in (-24, 36):                                                # timber jetties
        for y in np.arange(-253, -236.5, .32):
            g.box((x - 1.7 + rng.uniform(-.05, .05), y, 1.95), (x + 1.7 + rng.uniform(-.05, .05), y + .29, 2.05), "timber_pale")
        for s in (-1.3, 1.3):
            bar(g, (x + s, -253, 1.82), (x + s, -236, 1.82), .25, .25, "timber")
        bar(g, (x, -238.6, 2.0), (x, -235.6, 4.1), 1.8, .1, "timber")
        ANCHOR["areas"].append((rect(x - 1.2, -252, x + 1.2, -240), 2.05))
    # Water stairs: two flights down to a tide-washed stage
    g.box((11, -241, -14), (21, -236, .55), "dressed")
    for s in (-1, 1):
        for i in range(20):
            x = 16 + s * (5 + .36 * i)
            step(x, -238.4, .55 + .17 * (i + 1), -s * math.pi / 2 * -1 if s > 0 else -math.pi / 2, 3.4, .36, rng, 1.2)
        q = [(16 + s * 4.9, -236.7), (16 + s * 12.4, -236.7), (16 + s * 12.4, -240.3), (16 + s * 4.9, -240.3)]
        g.prism(q if s < 0 else q[::-1], -14, .5, "ishigaki")
        g.add([(16 + s * 5, -240.2, -12), (16 + s * 12.3, -240.2, -12), (16 + s * 12.3, -240.2, 3.9), (16 + s * 5, -240.2, .5)], [(0, 1, 2, 3) if s > 0 else (3, 2, 1, 0)], "ishigaki")
        g.add([(16 + s * 12.3, -236, -12), (16 + s * 12.3, -240.2, -12), (16 + s * 12.3, -240.2, 3.9), (16 + s * 12.3, -236, 3.9)], [(3, 2, 1, 0) if s > 0 else (0, 1, 2, 3)], "ishigaki")
    # Harbour gate: battered tower, road through it, watch storey under a swept roof
    x, y = GATE
    walls, top = block(g, rect(x - 8, y - 8, x + 8, y + 8), Q, Q + 19, -8, .085, (Q + 8.2, Q + 12.8), (1.0, 1.8), 2.7, 1.7)
    for i in (0, 3, 1):
        doorway(g, walls[i].matrix(walls[i].length / 2, Q + .05), 4.4, 5.6)
    m = at(x, y, Q + 21.2)
    watch_room(g, m, 4.6, 4.6, 3.6)
    roof(g, 6.7, 6.7, 3.9, 3.6, "slate", m, 1.3, .8, .5)
    rafters(g, 6.7, 6.7, 4.4, 4.4, 3.9, 3.6, m, 1.3, .7)
    ANCHOR["banners"] += [(x - 5.4, y - 8.15, Q + 17.6, 9.5, 0.0, "gold"), (x + 5.4, y - 8.15, Q + 17.6, 9.5, 0.0, "blue")]
    ANCHOR["roofs"].append((x, y, Q + 29.5))
    fixed(rect(x - 8.5, y - 9, x + 8.5, y + 8.5))
    fixed(rect(-55, -224.5, -29, -210.5))
    # Warehouse on the west quay: long white hall, buttressed, three loading doors, hipped roof
    wx, wy = -46.0, -217.5
    walls, top = block(g, rect(wx - 9, wy - 6.5, wx + 17, wy + 6.5), Q, Q + 7.2, -8, .06, (Q + 4.4,), (.8, .9), 2.6, 0, stone=1.1)
    for u in (.2, .5, .8):
        doorway(g, walls[0].matrix(walls[0].length * u, Q + .05), 2.8, 3.1)
    m = at(wx + 4, wy, Q)
    roof(g, 14.4, 7.6, 7.3, 4.4, "slate", m, .7, None, .5)
    rafters(g, 14.4, 7.6, 12.6, 6.0, 7.3, 4.4, m, .7, .7)
    # Beacon on the mole head
    beacon(g, -50.5, -282, Q, 11.0, 3.4)
    # Working clutter
    cr = [(-12, -232.6, 0), (6, -232.8, .25), (44, -231, .1), (-48.6, -262, 1.45)]
    scatter("cranes", crane_mesh(), [(a, b, Q) for a, b, _ in cr], [c for *_, c in cr], coll="landmarks")
    spots = [(-34, -226), (-20, -230), (-8, -227), (0, -231), (26, -224), (30, -231), (45, -225), (-50, -248), (-52, -258), (-49, -272), (-30, -233)]
    pos, yaw, pick = [], [], []
    for sx, sy in spots:
        for _ in range(rng.integers(3, 6)):
            pos.append((sx + rng.normal(0, 1.7), sy + rng.normal(0, 1.1), Q))
            yaw.append(rng.uniform(0, TAU))
            pick.append(rng.choice(5, p=(.32, .24, .2, .14, .1)))
    scatter("goods", goods_meshes(), pos, yaw, rng.uniform(.85, 1.15, len(pos)), pick, coll="landmarks")
    ANCHOR["stalls"] += [(x, -221.8, Q, 0.0) for x in (-28, -23.5, -19, -14.5, -10, -5.5, -1)] + [(x, -226.5, Q, math.pi) for x in (14, 18.5, 23)]
    for x in (-36, -16, 4, 28, 48):
        LANTERNS.append((x, -234.0, Q, 0))
    for y in (-245, -266):
        LANTERNS.append((-54.2, y, Q, 0))
    g.obj("harbour", "landmarks")


def watch_room(g, m, hx, hy, h):
    """Open timber storey: posts, lattice breast panels, dark core."""
    g.box((-hx - .3, -hy - .3, -.5), (hx + .3, hy + .3, .15), "timber", m)
    for px in np.linspace(-hx, hx, 4):
        for py in np.linspace(-hy, hy, 4):
            if max(abs(px) / hx, abs(py) / hy) > .99:
                g.box((px - .17, py - .17, 0), (px + .17, py + .17, h + .4), "timber_red", m)
                g.box((px - .5, py - .5, h - .05), (px + .5, py + .5, h + .3), "timber_red", m)
    for s in (-1, 1):
        g.box((-hx, s * hy - .06, .15), (hx, s * hy + .06, 1.15), "timber", m)
        g.box((s * hx - .06, -hy, .15), (s * hx + .06, hy, 1.15), "timber", m)
        g.box((-hx, s * hy - .1, 1.15), (hx, s * hy + .1, 1.3), "gilt", m)
        g.box((s * hx - .1, -hy, 1.15), (s * hx + .1, hy, 1.3), "gilt", m)
    g.box((-hx * .55, -hy * .55, 0), (hx * .55, hy * .55, h + .3), "timber", m)
    g.box((-hx, -hy, h + .3), (hx, hy, h + .5), "timber", m)


def beacon(g, x, y, z, high, r, yaw=.39):
    """Tapering eight-sided light tower with a lamp room."""
    a = np.arange(8) * TAU / 8 + yaw
    poly = np.c_[np.cos(a), np.sin(a)] * r + (x, y)
    foot = min(gz(*p) for p in poly) - 10
    walls, top = block(g, poly, z, z + high, min(foot, z - 4), .075, (z + high * .45, z + high * .72), (.7, 1.2), 9, 1.0)
    rt = float(np.hypot(*(top[0] - (x, y))))
    m = at(x, y, z + high + 1.3)
    for p in a:
        g.box((-.11, -.11, 0), (.11, .11, 2.6), "timber_red", m @ Matrix.Translation((math.cos(p) * rt * .8, math.sin(p) * rt * .8, 0)))
    g.lathe([(.1, .3), (.7, .5), (.8, 1.2), (.6, 2.0), (.1, 2.2)], "lamp", 10, m)
    g.box((-rt * .85, -rt * .85, 2.5), (rt * .85, rt * .85, 2.7), "timber", m)
    roof(g, rt * 1.45, rt * 1.45, 2.9, rt * 1.0, "slate", m, .7, .05, .42)
    g.lathe([(.35, 0), (.45, .25), (.2, .5), (.3, .8), (.05, 1.6)], "gilt", 10, m @ Matrix.Translation((0, 0, 2.9 + rt)))
    ANCHOR["roofs"].append((x, y, z + high + 5 + rt))
    ANCHOR["lamps"].append((x, y, z + high + 2.6))


# ---- Overlook terrace ---------------------------------------------------------------------------------------------------
def mast(g, x, y, z, high):
    """Flag mast on a stepped stone foot, with gilt finial, cross-spars and stays."""
    m = at(x, y, z)
    g.box((-1.3, -1.3, -1), (1.3, 1.3, .5), "dressed", m)
    g.box((-.9, -.9, .5), (.9, .9, 1.1), "white_bright", m)
    g.box((-1.0, -1.0, 1.1), (1.0, 1.0, 1.28), "penma", m)
    g.lathe([(.27, 1), (.25, high * .5), (.14, high)], "timber_red", 10, m)
    for h in (.30, .55, .78):
        g.lathe([(.27, -.15), (.32, 0), (.27, .15)], "gilt", 10, m @ Matrix.Translation((0, 0, high * h)))
    for h, w in ((.90, 1.7), (.84, 1.25)):
        g.box((-w, -.07, high * h), (w, .07, high * h + .14), "timber_red", m)
        for s in (-1, 1):
            ball(g, (s * w, 0, high * h + .07), .13, "gilt", m, 8, 4)
    g.lathe([(.12, 0), (.34, .3), (.16, .7), (.26, 1.0), (.03, 2.2)], "gilt", 10, m @ Matrix.Translation((0, 0, high)))
    for a in (.6, 2.7, 4.8):
        g.tube([(x, y, z + high * .8), (x + math.cos(a) * high * .22, y + math.sin(a) * high * .22, z)], .025, "sack", 3)
    ANCHOR["masts"].append((x, y, z + high))


def overlook(town):
    x, y, _ = core.OVERLOOK
    poly = np.array([(90, -226), (94, -246), (112, -255), (135, -248), (140, -224), (128, -211), (101, -211)], float)
    s = np.random.default_rng(1).uniform(-1, 1, (400, 2)) * (24, 20) + (x, y)
    z = max(core.OVERLOOK[2], float(np.percentile(core.ground(s[:, 0], s[:, 1]), 35)))
    g = Geo()
    platform(g, poly, z, z - 12, wall="white", gaps=[(96, -217, 4.2)])
    ANCHOR["areas"].append((offset_poly(poly, 3.0), z))
    # Lower apron wall a few metres down: the double step of the sketch's foreground
    low = offset_poly(poly, -4.5)[0:5]
    g.prism(offset_poly(poly, -.24), z - 1.6, z - .5, "penma", False)
    g.prism(offset_poly(poly, -.34), z - 1.85, z - 1.6, "white_trim", False)
    ring = np.concatenate([low, [(x + 9, y + 8), (x - 9, y + 8)]])     # closes under the terrace, so no loose ends show
    platform(g, ring, z - 7.5, z - 22, rail=False)
    for a, b in zip(low[:-1], low[1:]):
        n = np.array([-(b - a)[1], (b - a)[0]]) / np.hypot(*(b - a)) * .5
        parapet(g, a + n, b + n, z - 7.5, 1.0)
    # Sea wall: a second, planted step, buttressed and pierced by blind arches, so the base climbs with the rock
    sea = offset_poly(poly, -11.5)[0:4]
    platform(g, np.concatenate([sea, [(x + 11, y + 6), (x - 11, y + 6)]]), z - 18.5, z - 56, rail=False, floor="leaf", wall="ishigaki")
    lean, beds = .14, []
    rng = np.random.default_rng(31)
    for a, b in zip(sea[:-1], sea[1:]):
        d = (b - a) / np.hypot(*(b - a))
        n, L, yaw = np.array([d[1], -d[0]]), float(np.hypot(*(b - a))), math.atan2(d[1], d[0])
        edge = np.array([-d[1], d[0]]) * .4
        parapet(g, a + edge, b + edge, z - 18.5, .9, stripe=False)
        k = max(int(L / 7.5), 2)
        for i in range(k + 1):                                        # buttresses, uneven in reach
            u = 1.2 + (L - 2.4) * i / k
            top = z - 19.4 - (1.6 if i % 2 else 0) - rng.uniform(0, .8)
            q = a + d * u
            for h0, h1, t in ((top, z - 56, 1.5),):
                p0, p1 = q + n * (.4 + lean * (z - 18.5 - h0)), q + n * (1.5 + lean * (z - 18.5 - h1))
                w0, w1 = d * 1.0, d * 1.5
                back0, back1 = q - n * .5, q - n * .5 + n * lean * (z - 18.5 - h1) * .9
                v = [(*(back1 - w1), h1), (*(p1 - w1), h1), (*(p1 + w1), h1), (*(back1 + w1), h1),
                     (*(back0 - w0), h0 + .9), (*(p0 - w0), h0), (*(p0 + w0), h0), (*(back0 + w0), h0 + .9)]
                g.add(v, [(4, 5, 6, 7), (1, 2, 6, 5), (0, 1, 5, 4), (2, 3, 7, 6)], "dressed")
        for i in range(k):                                            # storerooms behind barred arches
            u, zc = 1.2 + (L - 2.4) * (i + .5) / k, z - 25.5
            m = Matrix.Translation((*(a + d * u + n * (lean * (z - 18.5 - zc) + .10)), zc)) @ Matrix.Rotation(yaw, 4, "Z") @ Matrix.Rotation(-math.atan(lean), 4, "X")
            t = np.linspace(0, math.pi, 9)
            hole = [(-1.0, -1.7), (1.0, -1.7)] + [(math.cos(c), .2 + math.sin(c)) for c in t]
            rim = [(-1.35, -1.7), (1.35, -1.7)] + [(1.35 * math.cos(c), .2 + 1.35 * math.sin(c)) for c in t]
            g.add([(p, -.02, q) for p, q in hole], [tuple(range(len(hole)))], "void", xf=m)
            nr = len(rim)
            g.add([(p, -.16, q) for p, q in rim] + [(p, -.16, q) for p, q in hole], [(j, (j + 1) % nr, nr + (j + 1) % nr, nr + j) for j in range(1, nr)], "dressed", xf=m)
        for i in range(int(L / 1.9)):
            u = rng.uniform(1.5, L - 1.5)
            beds.append((*(a + d * u - n * rng.uniform(1.6, 5.2)), z - 18.5))
    ANCHOR["ledge"] = beds
    # Gatehouse with the long banner
    gx, gy = 126, -221
    walls, top = block(g, rect(gx - 7, gy - 5.5, gx + 7, gy + 5.5, .12), z, z + 12.5, z - 12, .10, (z + 6.0, z + 9.2), (.95, 1.6), 2.5, 1.6)
    for i in (0, 3):
        doorway(g, walls[i].matrix(walls[i].length / 2, z + .05), 2.6, 3.4)
    m = at(gx, gy, z + 14.6, .12)
    watch_room(g, m, 4.2, 3.0, 2.9)
    roof(g, 6.4, 5.0, 3.2, 2.6, "bronze", m, 1.2, None, .5)
    rafters(g, 6.4, 5.0, 4.0, 2.9, 3.2, 2.6, m, 1.2, .7)
    ANCHOR["roofs"].append((gx, gy, z + 21))
    k = walls[3].matrix(walls[3].length * .22, z + 11.6, .35)
    ANCHOR["banners"] += [(*k.to_translation(), 9.5, walls[3].yaw, "red"), (*walls[0].matrix(walls[0].length * .2, z + 11.6, .35).to_translation(), 9.0, walls[0].yaw, "red"),
                          (*walls[0].matrix(walls[0].length * .8, z + 11.6, .35).to_translation(), 9.0, walls[0].yaw, "gold")]
    # Low pylon at the west corner, as in the painting's right edge
    block(g, rect(95.5, -244, 101, -238.5, .3), z, z + 5.6, z - 14, .11, (), band=1.1)
    mast(g, 108, -249, z, 26)
    mast(g, 133, -242, z, 19)
    for p in ((103, -247.5), (119, -249), (93, -231), (112, -213.5), (117, -227), (117, -231)):
        TUBS.append((*p, z))
    for p in ((98.5, -214), (94, -221), (117.5, -224), (136, -230)):
        LANTERNS.append((*p, z, 0))
    # Down to the harbour: past the saddle behind the hill, through the gate tower
    q = road(g, [(98, -218), (90, -211), (86, -200), (76, -195), (66, -194), (57, -200), (49, -203.5)], 4.6, z - .05, core.QUAY_Z + 8.4, soften=9)
    road(g, [(50, -203), (54.5, -207), (55.5, -216), (52, -224), (45, -227)], 4.0, core.QUAY_Z + 8.4, core.QUAY_Z + .1, soften=3)
    # Hamlet on the shelf between the crag and the headland
    rng = np.random.default_rng(77)
    frontage(town, q, 1, rng, 5.1, (.3, 2.5), (.08, .74), 9)
    frontage(town, q, -1, rng, 5.1, (.3, 2.5), (.08, .74), 9)
    q = road(g, [(89, -205), (104, -199), (122, -197), (140, -190), (143, -181)], 3.4, None, None, soften=8, walls=(False, False))
    frontage(town, q, 1, rng, 4.6, (.4, 3), (.12, .98), 9)
    frontage(town, q, -1, rng, 4.6, (.4, 3), (.12, .98), 9)
    ANCHOR["poles"] += [(*q, z, 10.5, .1 * k, c) for k, (q, c) in enumerate((((98, -243.5), "white"), ((121, -250), "red"), ((138, -234), "gold")))]
    ANCHOR["stalls"] += [(105.5, -215.6, z, 0.0), (109.8, -215.4, z, 0.0), (99.0, -236.5, z, math.pi / 2)]
    pines = [(105, -234, .62, 1.2), (129, -236.5, .5, 4), (113, -216.5, .55, 2.2)]
    for px, py, *_ in pines:                                          # wind-bent pines in kerbed beds
        platform(g, rot2(rect(-2.1, -2.1, 2.1, 2.1), .3) + (px, py), z + .5, z - 1, rail=False, floor="leaf", wall="dressed", batter=0)
    p = np.array(pines)
    scatter("terrace_pines", kit("iso/black_pine_lod1"), np.c_[p[:, :2], np.full(3, z + .45)], p[:, 3], p[:, 2], coll="landmarks")
    g.obj("overlook", "landmarks")


# ---- Bridges ------------------------------------------------------------------------------------------------------------
def truss_bridge():
    A, B = (np.array(p, float) for p in core.TRUSS)
    L = float(np.hypot(*(B - A)[:2]))
    yaw = math.atan2(*(B - A)[1::-1])
    m = at(*A, yaw)
    g = Geo()
    n = 20
    W, H = 2.7, 5.4
    X = np.linspace(0, L, n + 1)
    c = lambda x: 1.8 * (1 - (2 * x / L - 1) ** 2)                 # slight camber
    for s in (-1, 1):
        P = [np.array((x, s * W, c(x))) for x in X]
        U = [p + (0, 0, H) for p in P]
        for a, b in zip(range(n), range(1, n + 1)):
            bar(g, P[a], P[b], .42, .55, "timber_red", xf=m)
            bar(g, U[a], U[b], .38, .42, "timber_red", xf=m)
            bar(g, P[a] + (0, 0, 1.15), P[b] + (0, 0, 1.15), .16, .14, "timber", xf=m)
        for i in range(n + 1):
            bar(g, P[i], U[i], .26, .30, "timber_red", (1, 0, 0), m)
            for a, b in ((P, U), (U, P)):
                if i + 2 <= n:
                    bar(g, a[i] + (0, s * .12, 0), b[i + 2] + (0, s * .12, 0), .12, .22, "timber", (0, 1, 0), m)
    for i, x in enumerate(X):
        z = c(x)
        bar(g, (x, -W - .5, z - .35), (x, W + .5, z - .35), .30, .34, "timber", xf=m)
        bar(g, (x, -W, z + H), (x, W, z + H), .26, .26, "timber_red", xf=m)
        if i < n:
            for s in (-1, 1):
                bar(g, (x, -W * s, z + H), (X[i + 1], W * s, c(X[i + 1]) + H), .13, .13, "timber", xf=m)
    for x in np.arange(0, L, .42):
        g.box((x, -W, c(x) - .12), (x + .38, W, c(x) - .02), "timber_pale", m)
    for f in (1 / 3, 2 / 3):                                         # stone piers with cutwaters and raking struts
        x = L * f
        p = m @ Vector((x, 0, 0))
        top = A[2] + c(x) - 5.0
        foot = min(gz(p.x, p.y), top - 6) - 8
        hexa = np.array([(-2.2, -4.2), (0, -6.4), (2.2, -4.2), (2.2, 4.2), (0, 6.4), (-2.2, 4.2)])
        battered(g, offset_poly(rot2(hexa, yaw) + (p.x, p.y), -(top - foot) * .06), foot, top, "ishigaki", .06, "dressed")
        g.prism(offset_poly(rot2(hexa, yaw) + (p.x, p.y), -.3), top, top + .6, "dressed")
        for s in (-1, 1):
            for dx in (-4, 0, 4):
                bar(g, (x + dx * .25, s * 2.3, top - A[2] + .5), (x + dx, s * W, c(x + dx) - .5), .34, .34, "timber", (0, 1, 0), m)
    for e, (P, s) in enumerate(((A, -1), (B, 1))):                   # abutment, twin pylons, cloth-hung portal
        d = (B - A)[:2] / L * s
        q = P[:2] + d * 5.0
        platform(g, rot2(rect(-6.5, -6.0, 6.5, 6.0), yaw) + q, P[2] - .05, gaps=[(*(q - d * 6.3), 3.4), (*(q + d * 6.3), 3.2)])
        ANCHOR["areas"].append((rot2(rect(-5, -4.5, 5, 4.5), yaw) + q, P[2] - .05))
        k = P[:2] + d * 1.6
        for t in (-1, 1):
            o = k + np.array([-d[1], d[0]]) * t * 4.4
            block(g, rot2(rect(-1.4, -1.4, 1.4, 1.4), yaw) + o, P[2] - .05, P[2] + 6.6, P[2] - 12, .06, (), band=1.0)
            LANTERNS.append((*(q + d * 4.6 + np.array([-d[1], d[0]]) * t * 4.0), P[2], yaw))
    d = (B - A)[:2] / L                                                # watch house on the islet
    h = B[:2] + d * 19 + np.array([-d[1], d[0]]) * 5
    z = max(gz(*h), B[2] - 2) + .3
    walls, top = block(g, rot2(rect(-4.5, -4, 4.5, 4), yaw) + h, z, z + 7.5, z - 14, .08, (z + 4.4,), (.9, 1.5), 2.4, 1.2)
    doorway(g, walls[3].matrix(walls[3].length / 2, z + .05), 1.6, 2.4)
    m2 = at(*h, z + 9.2, yaw)
    watch_room(g, m2, 2.8, 2.4, 2.5)
    roof(g, 4.6, 4.2, 2.8, 2.2, "slate", m2, 1.0, None, .45)
    ANCHOR["roofs"].append((*h, z + 14.5))
    claim(rot2(rect(-5, -4.5, 5, 4.5), yaw) + h, z - .3)
    road(g, [B[:2] + d * 11, B[:2] + d * 16, h - np.array([-d[1], d[0]]) * 5.6], 3.0, B[2] - .02, z, soften=2)
    q = A[:2] - d * 11.3
    road(g, [q, q + (-18, 9), q + (-44, 12), (186, -88), (176, -84)], 4.0, A[2] - .02, None, "road", (False, False))
    g.obj("truss_bridge", "landmarks")


def north_bridge():
    a, b = (np.array(p, float) for p in core.NORTH_BRIDGE)
    za, zb = max(gz(*a), 7.0) + .3, max(gz(*b), 7.0) + .3
    L = float(np.hypot(*(b - a)))
    yaw = math.atan2(*(b - a)[::-1])
    m = at(*a, 0, yaw)
    e = 9.0                                                          # approaches run on into both shores
    deck = lambda x: za + (zb - za) * np.clip(x / L, 0, 1) + 2.6 * np.clip(1 - (2 * x / L - 1) ** 2, 0, 1)
    spans, pier, W = 5, 3.2, 4.4
    sw = (L + pier) / spans
    X = np.unique(np.concatenate([np.linspace(-e, L + e, 60)] + [np.linspace(k * sw + .02, k * sw + sw - pier - .02, 17) for k in range(spans)] +
                                 [[k * sw, k * sw + sw - pier] for k in range(spans)]))
    k = np.floor(X / sw)
    u = X - k * sw
    r = (sw - pier) / 2
    inside = (X > 0) & (X < L) & (u > 0) & (u < sw - pier)
    arch = np.where(inside, 1.2 + (deck(X) - 2.6 - 1.2) * np.sqrt(np.clip(1 - ((u - r) / r) ** 2, 0, 1)), -26)
    g = Geo()
    for s in (-1, 1):
        rows = np.linspace(0, 1, 7)[:, None]
        z = deck(X) + (arch - deck(X)) * rows
        y = s * (W + (deck(X) - z) * .03)
        q = np.stack([np.broadcast_to(X, z.shape), y, z], -1)
        q = q if s > 0 else q[:, ::-1]
        g.add(q.reshape(-1, 3), _quads(7, len(X), False), "dressed", True, xf=m)
        w = np.flatnonzero(inside)
        o = np.stack([X[w], np.full(len(w), s * (W + .12)), arch[w] + .02], -1)
        for i in range(len(w) - 1):                                  # voussoir ring
            if w[i + 1] == w[i] + 1:
                p0, p1 = o[i], o[i + 1]
                bar(g, p0 + (0, 0, .35), p1 + (0, 0, .35), .3, .75, "coping", xf=m)
        for i in np.arange(-e, L + e - .1, 3.0):
            p0, p1 = (m @ Vector((x, s * (W - .3), 0)) for x in (i, min(i + 3.0, L + e)))
            parapet(g, p0, p1, float(max(deck(i), deck(i + 3))), 1.0, .6, 1.0)
        for i in range(spans + 1):
            x = i * sw - pier / 2
            hexa = np.array([(-pier / 2 - .15, 0), (pier / 2 + .15, 0), (pier / 2 + .15, s * 1.2), (0, s * 3.0), (-pier / 2 - .15, s * 1.2)])
            hexa = (hexa if s > 0 else hexa[::-1]) + (x, s * W)
            g.prism(rot2(hexa, yaw) + a, -26, deck(x) - 2.2, "ishigaki", True, "dressed")
            if 0 < i < spans and i % 2:
                p = m @ Vector((x, s * (W - .3), 0))
                LANTERNS.append((p.x, p.y, float(deck(x)) + 1.2, yaw))
    cells = np.stack([np.stack([X, np.full(len(X), y), deck(X)], -1) for y in (W, -W)], 0)
    g.add(cells.reshape(-1, 3), _quads(2, len(X), False), "paving", True, xf=m)
    under = np.stack([np.stack([X, np.full(len(X), y), arch], -1) for y in (W, -W)], 0)
    g.add(under.reshape(-1, 3), _quads(2, len(X), True), "dressed", True, xf=m)
    path = [tuple(m @ Vector((x, 0, float(deck(x))))) for x in np.linspace(-e, L + e, 20)]
    claim_path(path, W + .4, .4)
    ANCHOR["routes"].append((np.array(path), W - 1.4))
    for q, s in ((-e, -1), (L + e, 1)):                              # guard pylons at the island end
        for t in (-1, 1):
            p = m @ Vector((q - s * 1.5, t * 6.2, 0))
            z = float(deck(q))
            block(g, rot2(rect(-1.7, -1.7, 1.7, 1.7), yaw) + (p.x, p.y), z, z + 7.5, z - 14, .07, (), band=1.1)
            if s < 0:
                ANCHOR["banners"].append((p.x, p.y - 1.7, z + 7.0, 5.5, 0.0, "blue"))
    # The mainland road wanders off towards the mountains
    p = m @ Vector((L + e, 0, float(deck(L + e))))
    road(g, [(p.x, p.y), (p.x + 4, p.y + 14), (-44, 524), (-58, 566), (-20, 604), (34, 622), (62, 672), (40, 730)], 4.4, p.z, None, "road", (False, False), 6, foot=5)
    g.obj("north_bridge", "landmarks")
    return m @ Vector((-e, 0, float(deck(-e))))


def plains(town, start):
    """Road from the causeway to the north gate, farmsteads, field walls and a patchwork of strips."""
    rng = np.random.default_rng(31)
    g = Geo()
    import terrain
    way = [(start.x, start.y), (-84, 385), (-92, 352), (-74, 318), (-66, 286), (-40, 254), (-26, 222), (-6, 194), (0, 172)]
    if hasattr(terrain, "ROAD"):                                     # follow the bed the terrain keeps for it
        bed = np.asarray(terrain.ROAD, float)[::-1]
        bed = bed[np.hypot(bed[:, 0] - start.x, bed[:, 1] - start.y) > 14]
        way = [(start.x, start.y), *map(tuple, bed[::4, :2]), tuple(bed[-1, :2])]
    q = road(g, way, 4.6, start.z, None, "road", (False, False), 5)
    kerb, kp, ky = Geo(), [], []
    ball(kerb, (0, 0, .1), (.42, .32, .30), "dressed", None, 6, 4)
    for i in range(1, len(q) - 1):
        d = q[i + 1, :2] - q[i - 1, :2]
        n = np.array([-d[1], d[0]]) / np.hypot(*d)
        for s in (-1, 1):
            if rng.random() < .8:
                kp.append((*(q[i, :2] + n * s * (2.75 + rng.uniform(-.2, .3))), q[i, 2] - .1))
                ky.append(rng.uniform(0, TAU))
        if i % 26 == 9:
            LANTERNS.append((*(q[i, :2] + n * 3.6), gz(*(q[i, :2] + n * 3.6)) + .1, 0))
    # Fields: parallel strips draped over the plain, each plot leaning a little differently
    plots, stones, walls_at = 0, [], []
    for cx, cy, w, h, a in ((-128, 292, 62, 44, .25), (-124, 244, 56, 40, -.12), (0, 262, 58, 42, .38), (32, 222, 54, 32, .10), (-100, 206, 48, 26, .05), (-112, 372, 40, 26, .3), (-54, 346, 34, 30, -.4)):
        cuts = np.sort(rng.uniform(0, 1, 5))
        xs = np.r_[0, cuts[np.r_[True, np.diff(cuts) > .1]], 1]
        for u0, u1 in zip(xs[:-1], xs[1:]):
            U, V = np.meshgrid(np.linspace(u0 + .012, u1 - .012, max(int((u1 - u0) * w / 1.6), 2)), np.linspace(0, 1, int(h / 1.6)))
            p = rot2(np.stack([(U.ravel() - .5) * w, (V.ravel() - .5) * h], -1), a) + (cx, cy)
            H = core.ground(p[:, 0], p[:, 1])
            slope = max(np.ptp(H.reshape(U.shape), 0).max(), np.ptp(H.reshape(U.shape), 1).max()) / h
            if H.min() < 5 or slope > .55 or keep_out(p[:, 0], p[:, 1]).any():
                continue
            g.grid(np.c_[p, H + .28].reshape(*U.shape, 3), rng.choice(["field_gold", "field_green", "field_dark", "field_gold"]))
            BUILT[_cells(p)] = True
            plots += 1
            for x in (u0, u1):                                       # dry-stone walls between strips
                for v in np.arange(0, 1, .55 / h):
                    walls_at.append(((x - .5) * w, (v - .5) * h, a, cx, cy))
    if walls_at:
        s = np.array(walls_at)
        c, k = np.cos(s[:, 2]), np.sin(s[:, 2])
        x, y = s[:, 0] * c - s[:, 1] * k + s[:, 3], s[:, 0] * k + s[:, 1] * c + s[:, 4]
        stones = np.c_[x, y, core.ground(x, y) + .22] + rng.normal(0, .08, (len(x), 3))
        kp += stones.tolist()
        ky += rng.uniform(0, TAU, len(x)).tolist()
    # Farmsteads
    for fx, fy, a in ((-104, 330, .9), (-52, 304, -2.4), (-92, 268, 1.2), (-10, 232, 2.6), (30, 250, .4), (-60, 224, -1.0), (-122, 222, .3)):
        for k, (dx, dy, i) in enumerate(((0, 0, rng.choice((5, 7, 9))), (12, 5, 11), (-10, 8, rng.choice((1, 11))))):
            p = rot2([(dx, dy)], a)[0] + (fx, fy)
            foot = rot2(rect(-6, 0, 6, 9), a) + p
            H = core.ground(foot[:, 0], foot[:, 1])
            if H.min() < 6 or np.ptp(H) > 8.5 or keep_out(foot[:, 0], foot[:, 1]).any():
                continue
            z = float(H.mean() + H.max()) / 2 + .1
            claim(foot, z - .2, 2)
            town.put(int(i), *p, z, a + (k == 2) * .4)
            if k == 0:
                ANCHOR["areas"].append((rot2(rect(-6, -6, 6, -1), a) + p, None))
    frontage(town, q, 1, rng, 5.6, (9, 26), (.10, .62), 6)
    frontage(town, q, -1, rng, 5.6, (9, 26), (.14, .62), 6)
    scatter("field_stones", kerb.mesh("field_stone"), kp, ky, rng.uniform(.6, 1.25, len(kp)), coll="landmarks")
    g.obj("plains", "landmarks")


def west_hamlet(town):
    """Path along the south-western headland to a signal beacon, with a fishing hamlet strung on it."""
    rng = np.random.default_rng(91)
    g = Geo()
    q = road(g, [(-113, -173), (-126, -186), (-150, -196), (-178, -206), (-206, -222), (-232, -240), (-246, -262)], 3.2, None, None, "road", (False, False), 9, rng)
    frontage(town, q, 1, rng, 4.6, (.5, 6), (.16, .62), 8)
    frontage(town, q, -1, rng, 4.6, (.5, 9), (.16, .62), 8)
    x, y = q[-1, :2] + (q[-1, :2] - q[-4, :2]) * 2.0
    a = np.arange(8) * TAU / 8 + .39
    ring = np.c_[np.cos(a), np.sin(a)] * 7.5 + (x, y)
    z = float(np.median(core.ground(ring[:, 0], ring[:, 1]))) + .5
    platform(g, ring, z, gaps=[(*q[-1, :2], 3.0)])
    beacon(g, x, y, z, 13.0, 4.0)
    ANCHOR["areas"].append((offset_poly(ring, 1.4), z))
    ANCHOR["poles"] += [(x - 5.4, y + 2.6, z, 9.5, .3, "red"), (x + 5.0, y - 3.2, z, 9.5, .1, "white")]
    g.obj("west_hamlet", "landmarks")


def _cells(p):
    return np.clip((p[:, 1] - Y0).astype(int), 0, NY - 1), np.clip((p[:, 0] - X0).astype(int), 0, NX - 1)


def islets():
    g = Geo()
    for k, (cx, cy, rx, ry, _) in enumerate((core.ISLETS[0], core.ISLETS[1], core.ISLETS[2])):
        x, y = np.meshgrid(np.linspace(cx - rx * .4, cx + rx * .4, 40), np.linspace(cy - ry * .4, cy + ry * .4, 40))
        h = core.ground(x, y)
        i = h.argmax()
        px, py = float(x.flat[i]), float(y.flat[i])
        a = np.arange(8) * TAU / 8 + .39
        ring = np.c_[np.cos(a), np.sin(a)] * 8.5 + (px, py)
        z = float(np.median(core.ground(ring[:, 0], ring[:, 1]))) + .6
        d = np.array([-px, -py]) / math.hypot(px, py)
        platform(g, ring, z, gaps=[(*(np.array([px, py]) + d * 8), 2.6)])
        if k != 1:
            beacon(g, px, py, z, 15.0, 4.4)
        else:                                                        # open pavilion with a great lamp
            m = at(px, py, z)
            g.box((-3.9, -3.9, 0), (3.9, 3.9, .6), "dressed", m)
            for sx in (-3, 3):
                for sy in (-3, 3):
                    g.lathe([(.34, .6), (.30, 5.0)], "timber_red", 10, m @ Matrix.Translation((sx, sy, 0)))
            for s in (-3, 3):
                bar(g, (-3.6, s, 4.7), (3.6, s, 4.7), .3, .4, "timber_red", xf=m)
                bar(g, (s, -3.6, 4.7), (s, 3.6, 4.7), .3, .4, "timber_red", xf=m)
            roof(g, 5.6, 5.6, 5.2, 3.4, "bronze", m, 1.4, .05, .45)
            g.lathe([(.4, 0), (.6, .4), (.25, .8), (.35, 1.2), (.04, 2.6)], "gilt", 10, m @ Matrix.Translation((0, 0, 8.6)))
            g.lathe([(.1, .6), (.7, .6), (.5, 1.6), (.8, 1.9), (.1, 2.0)], "bronze", 12, m)
            ball(g, (0, 0, 2.5), .55, "lamp", m)
            ANCHOR["roofs"].append((px, py, z + 11))
        ANCHOR["areas"].append((offset_poly(ring, 1.5), z))
        # a stair winding down towards the citadel side
        p = [np.array([px, py]) + d * s + np.array([-d[1], d[0]]) * w for s, w in ((8, 0), (15, 2), (22, -3), (30, 2))]
        p = [q for q in p if gz(*q) > 5]
        if len(p) > 2:
            road(g, p, 2.2, z, None, "paving", (False, False), 4)
    g.obj("islets", "landmarks")


def sluice():
    """Stone water-gate at the foot of the wall: the fall leaves through its three arches, beside a great wheel."""
    x, y, z = core.FALL["lip"]
    w = core.FALL["width"] / 2 + 1.2
    g = Geo()
    foot = -6.0
    battered(g, rect(x - w - 3.2, y - .4, x + w + 3.2, y + 9), foot, z - .5, "ishigaki", .012, "dressed")
    # sill, piers and voussoirs
    g.box((x - w, y - 1.4, z - 1.1), (x + w, y + 7, z - .45), "dressed")
    g.box((x - w, y + 4.0, z - .4), (x + w, y + 6, z + 4.6), "void")
    n, pw = 3, 1.0
    sw = (2 * w + pw) / n
    r = (sw - pw) / 2
    for i in range(n + 1):
        cx = x - w - pw / 2 + sw * i
        g.box((cx - pw / 2, y - .6, z - .5), (cx + pw / 2, y + 4.5, z + 2.0), "dressed")
        g.prism([(cx - pw / 2, y - .6), (cx, y - 1.5), (cx + pw / 2, y - .6)], z - .5, z + 1.7, "dressed")
        g.box((cx - pw / 2, y - .6, z + 2.0), (cx + pw / 2, y + 4.5, z + 5.0), "dressed")
        if i < n:
            c0 = cx + pw / 2 + r
            a = np.linspace(0, math.pi, 13)
            px, pz = c0 - r * np.cos(a), z + 2.0 + r * .8 * np.sin(a)
            for f, up in ((y - .6, True),):
                v = np.concatenate([np.c_[px, np.full(13, f), pz], np.c_[px, np.full(13, f), np.full(13, z + 5.0)]])
                g.add(v, _quads(2, 13, False), "dressed")
            v = np.concatenate([np.c_[px, np.full(13, y - .6), pz], np.c_[px, np.full(13, y + 4.5), pz]])
            g.add(v, _quads(2, 13, True), "dressed", True)
            for q0, q1 in zip(range(12), range(1, 13)):
                bar(g, (px[q0], y - .62, pz[q0] + .2), (px[q1], y - .62, pz[q1] + .2), .35, .42, "coping")
        else:
            continue
    for s in (-1, 1):
        block(g, rect(x + s * (w + 1.9) - 2.1, y - 1.2, x + s * (w + 1.9) + 2.1, y + 6), z - .5, z + 7.2, foot, .05, (z + 3.6,), (.7, 1.3), 9, 1.2, skip=(2,))
    g.box((x - w - .3, y - .6, z + 5.0), (x + w + .3, y + 6, z + 5.5), "dressed")
    g.box((x - w - .3, y - .45, z + 5.5), (x + w + .3, y + 6, z + 6.3), "penma")
    g.box((x - w - .3, y - 1.0, z + 6.3), (x + w + .3, y + 6, z + 6.65), "slate")
    # Undershot wheel on the west flank, turning in the spill
    c = np.array([x - w - 6.2, y - .2, z - 2.2])
    W = Geo()
    R = 5.0
    a = np.linspace(0, TAU, 33)
    for s in (-.9, .9):
        for rr, t in ((R, .16), (R * .82, .10)):
            W.tube([(s, rr * math.cos(q), rr * math.sin(q)) for q in a], t, "timber", 5)
        for q in a[:-1:4]:
            bar(W, (s, 0, 0), (s, R * math.cos(q), R * math.sin(q)), .2, .24, "timber", (1, 0, 0))
    for q in a[:-1]:
        bar(W, (0, R * .80 * math.cos(q), R * .80 * math.sin(q)), (0, R * 1.06 * math.cos(q), R * 1.06 * math.sin(q)), 1.9, .08, "timber_pale", (1, 0, 0) if False else (0, -math.sin(q), math.cos(q)))
    W.tube([(-2.2, 0, 0), (3.4, 0, 0)], .3, "timber", 8)
    o = W.obj("waterwheel", "landmarks")
    o.location = c
    dr = o.driver_add("rotation_euler", 0).driver
    dr.expression = "frame*0.0314159"                                    # three turns in 600 frames, 32 spokes apart
    for s in (-1, 1):
        g.box((c[0] + s * 1.9 - .35, c[1] - .5, foot + 6), (c[0] + s * 1.9 + .35, c[1] + .5, c[2] + .4), "timber" if s < 0 else "dressed")
    battered(g, rect(c[0] - 3.2, c[1] - 1.4, c[0] - 1.6, c[1] + 5), foot, c[2] - .3, "ishigaki", .05, "dressed")
    claim(rect(x - w - 9, y - 2, x + w + 4, y + 9), z - 1.0)
    claim(rect(x - w - .5, y - 12, x + w + .5, y), z - 4.5, 1.5)        # clear lip in front of the arches
    g.obj("sluice", "landmarks")


def build(draft=False):
    global DRAFT
    DRAFT = draft
    CUT[:], BUILT[:], FIXED[:] = 1e3, False, False
    for v in ANCHOR.values():
        v.clear()
    town = Village()
    spire_crown()
    grand_stair()
    guardians()
    sluice()
    harbour(town)
    overlook(town)
    lower_town(town)
    truss_bridge()
    plains(town, north_bridge())
    west_hamlet(town)
    islets()
    print("landmarks: houses", town.done(), "steps", len(STEPS["pos"]))
    flush_steps()
    carve()
