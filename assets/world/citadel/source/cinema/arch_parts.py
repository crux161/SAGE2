"""Building parts for architecture.py: instanced prototypes, battered blocks, curved roofs, stairs, scaffolds.

Prototypes face -Y with their origin on the wall plane, so Wall.matrix / scatter() can hang them on
leaning walls. Everything that repeats goes through `Kit`, which collects placements and scatters once.
"""
import math

import numpy as np

import core
import materials
from core import Geo, fbm, offset_poly

TAU = 2 * math.pi


# ---- Extra materials ------------------------------------------------------------------------------------
def _glaze():
    return materials.plain("glaze", (0.020, 0.052, 0.045), (0.045, 0.080, 0.060), 0.33, 0.9, 0, 0.02)


def _lime(name, light, stain, dirt, stone=(0.20, 0.175, 0.145), wear=1.0):
    """Limewash with a history: poured coats, rain runs under the parapet, and stone grinning through at the foot."""
    n = materials.Nodes(name)
    below, above = n.attr("below"), n.attr("above")
    big, coats = n.noise(0.021, 3, 0.5), n.noise(0.13, 6, 0.62, warp=0.9)
    c = n.mix(n.ramp(big, 0.38, 0.62, 0.0, 0.55), light, stain)
    c = n.mix(n.ramp(coats, 0.42, 0.70, 0.0, 0.50), c, stain)
    pour = n.noise(1.0, 3, 0.55, n.scaled(0.33, 0.33, 0.022))                   # broad pours, then fine runs
    runs = n.noise(1.0, 5, 0.65, n.scaled(1.5, 1.5, 0.045))
    fine = n.noise(1.0, 3, 0.6, n.scaled(5.0, 5.0, 0.11))
    c = n.mix(n.ramp(pour, 0.52, 0.66, 0.0, 0.30 * wear), c, dirt)
    fade = n.math("ADD", n.ramp(below, 1.0, 26.0, 0.85, 0.10), n.ramp(below, 2.0, 7.0, 0.35, 0.0))
    drip = n.math("MULTIPLY", n.ramp(n.math("ADD", n.math("MULTIPLY", runs, 0.65), n.math("MULTIPLY", fine, 0.35)), 0.49, 0.64), fade)
    c = n.mix(n.math("MULTIPLY", drip, 0.60 * wear, clamp=True), c, dirt)
    ragged = n.math("ADD", n.noise(0.30, 6, 0.68), n.math("MULTIPLY", n.noise(0.07, 2), 0.5))
    damp = n.math("MULTIPLY", n.ramp(above, 0.0, 13.0, 1.0, 0.0), n.ramp(ragged, 0.55, 0.95))
    c = n.mix(n.math("MULTIPLY", damp, 0.75), c, dirt)
    bare = n.ramp(n.math("SUBTRACT", n.math("MULTIPLY", ragged, 9.0), above), 3.6, 4.1)       # plaster gone at the foot
    c = n.mix(bare, c, n.mix(n.ramp(n.noise(1.1, 5, 0.7), 0.35, 0.65), stone, tuple(q * 0.45 for q in stone)))
    h = n.math("ADD", n.math("MULTIPLY", n.noise(0.9, 3, 0.5, n.scaled(1, 1, 0.5)), 1.0), n.math("MULTIPLY", n.noise(6.0, 4, 0.6), 0.25))
    return n.done(c, 0.88, n.bump(n.math("SUBTRACT", h, n.math("MULTIPLY", bare, 0.8)), 0.18))


M = materials.MAKERS
M.setdefault("glaze", _glaze)
M.setdefault("valance", lambda: materials.cloth("valance", (0.74, 0.69, 0.58), (0.58, 0.52, 0.42)))
M.setdefault("ember", lambda: materials.lamp("ember", (1.0, 0.47, 0.15), 1.6))
M.setdefault("lime", lambda: _lime("lime", (0.80, 0.76, 0.675), (0.65, 0.58, 0.47), (0.27, 0.205, 0.140), wear=1.4))
M.setdefault("oxblood", lambda: _lime("oxblood", (0.205, 0.022, 0.017), (0.125, 0.017, 0.015), (0.045, 0.012, 0.011), (0.10, 0.03, 0.025)))
M.setdefault("saffron", lambda: _lime("saffron", (0.50, 0.245, 0.050), (0.38, 0.165, 0.036), (0.16, 0.075, 0.030)))
M.setdefault("plinth", lambda: materials.masonry("plinth", (0.33, 0.295, 0.245), (0.165, 0.150, 0.132), (0.030, 0.027, 0.023), 0.55, 1.55))
M.setdefault("flags", lambda: materials.masonry("flags", (0.34, 0.31, 0.26), (0.235, 0.215, 0.185), (0.12, 0.105, 0.085), 0.18, 2.2))


# ---- Prototypes --------------------------------------------------------------------------------------------
def hexa(g, quad, y0, y1, mat):
    """Convex quad in x-z (counter-clockwise seen from -Y), extruded from y0 (front) back to y1."""
    q = np.asarray(quad, float)
    v = np.concatenate([np.c_[q[:, 0], np.full(4, y0), q[:, 1]], np.c_[q[:, 0], np.full(4, y1), q[:, 1]]])
    g.add(v, [(0, 1, 2, 3), (1, 0, 4, 5), (2, 1, 5, 6), (3, 2, 6, 7), (0, 3, 7, 4)], mat)


def bar(g, x0, x1, z0, z1, y0, y1, mat):
    hexa(g, [(x0, z0), (x1, z0), (x1, z1), (x0, z1)], y0, y1, mat)


def _canopy(g, half, z, deep=0.62):
    """Layered lintel: beam, a course of pale rafter ends, a second beam, a thin slate lid."""
    g.box((-half, -deep * .45, z), (half, .3, z + .17), "timber_red")
    n = max(int(half * 2 / .34), 3)
    for x in np.linspace(-half + .06, half - .06, n):
        g.box((x - .07, -deep * .72, z + .17), (x + .07, .3, z + .31), "white_trim")
    g.box((-half - .10, -deep * .85, z + .31), (half + .10, .3, z + .43), "timber")
    g.box((-half - .20, -deep, z + .43), (half + .20, .3, z + .55), "slate")


def _cloth(g, half, z, drop, y, seed, hem="cloth_blue"):
    n = max(int(half * 10), 6)
    x = np.linspace(-half, half, n)
    yy = y + .05 * np.sin(np.arange(n) * 2.1 + seed)
    low = z - drop + .04 * np.sin(np.arange(n) * 1.3 + seed)
    for lo, hi, m in ((low + .16, np.full(n, z), "valance"), (low, low + .16, hem)):
        g.grid(np.stack([np.stack([x, yy, lo], 1), np.stack([x, yy, hi], 1)]), m, False)


def window(name, w=1.15, h=2.1, sur=.42, kind="lattice", canopy=True, valance=None):
    """Black trapezoid surround, wider at the sill; origin at the bottom centre of the opening."""
    g, a = Geo(), w / 2
    b, t, s = a + sur * 1.5, a + sur * .75, sur * .75
    hexa(g, [(-b, -s), (b, -s), (a, 0), (-a, 0)], -.12, .5, "black")
    hexa(g, [(-b, -s), (-a, 0), (-a, h), (-t, h + .18)], -.12, .5, "black")
    hexa(g, [(a, 0), (b, -s), (t, h + .18), (a, h)], -.12, .5, "black")
    bar(g, -a, a, h, h + .18, -.12, .5, "black")
    bar(g, -a - .1, a + .1, -.10, .03, -.26, .3, "timber")
    back = {"lit": "ember", "shutter": "timber_red"}.get(kind, "void")
    bar(g, -a, a, 0, h, .04, .3, back)
    if kind == "shutter":
        bar(g, -.02, .02, 0, h, .02, .1, "black")
        for z in (.3, h - .4):
            bar(g, -a, a, z, z + .10, .0, .1, "timber")
    else:
        for x in np.linspace(-a, a, 3 if w < 1.6 else 5)[1:-1]:
            bar(g, x - .04, x + .04, 0, h, -.03, .1, "timber")
        for z in np.linspace(0, h, 4)[1:-1]:
            bar(g, -a, a, z - .035, z + .035, -.02, .1, "timber")
        if kind == "ajar":
            hexa(g, [(-a, 0), (-a + a * .9, 0), (-a + a * .9, h), (-a, h)], -.05, .1, "timber_red")
    if canopy:
        _canopy(g, t + .12, h + .18, .62 if w < 1.6 else .85)
        if valance:
            _cloth(g, t + .10, h + .2, .55, -.46 if w < 1.6 else -.66, len(name), valance)
    return g.mesh(name)


def rabsel(name, w=5.0, h=3.3, deep=1.15, body="timber_red", hem="cloth_gold"):
    """Projecting timber bay window, the mark of a grand room. Origin at the bottom centre on the wall."""
    g, a = Geo(), w / 2
    for s in (-1, 1):                                              # black surround on the wall
        hexa(g, [(s * a, -.5), (s * (a + .9), -.7), (s * (a + .55), h + .5), (s * a, h + .5)][::s], -.10, .4, "black")
    for i, d in enumerate((.35, .62, .9)):                          # stepped corbels
        g.box((-a + .1, -deep * d, -.62 + i * .2), (a - .1, .4, -.42 + i * .2), ("timber", "gilt", "timber")[i])
    g.box((-a, -deep, 0), (a, .4, .95), body)
    n = max(int(w / 1.0), 3)
    xs = np.linspace(-a, a, n + 1)
    g.box((-a + .06, -deep + .14, .95), (a - .06, .4, h - .3), "void")
    for i, x in enumerate(xs):
        g.box((x - .09, -deep - .03, .1), (x + .09, -deep + .2, h - .3), "timber")
        if i < n:
            m = (x + xs[i + 1]) / 2
            g.box((x + .16, -deep - .03, .22), (xs[i + 1] - .16, -deep, .82), "cloth_gold" if i % 2 else "cloth_blue")
            g.box((m - .03, -deep + .04, .95), (m + .03, -deep + .12, h - .3), "timber_pale")
            for z in (1.35, 1.75, 2.15):
                g.box((x, -deep + .05, z), (xs[i + 1], -deep + .11, z + .05), "timber_pale")
    g.box((-a - .05, -deep - .06, h - .3), (a + .05, .4, h), body)
    _canopy(g, a + .15, h, deep + .75)
    _cloth(g, a + .1, h + .08, .7, -deep - .42, 3, hem)
    return g.mesh(name)


def balcony(name, w=9.0, h=4.0, deep=2.0, hem="cloth_gold"):
    """One storey of an open timber gallery; stacks at a 4 m pitch."""
    g, a = Geo(), w / 2
    g.box((-a - .2, -deep - .15, -.28), (a + .2, .6, -.10), "timber")
    g.box((-a - .1, -deep - .02, -.10), (a + .1, .6, .02), "timber_pale")
    for x in np.arange(-a + .2, a, .55):
        g.box((x - .07, -deep - .32, -.42), (x + .07, .5, -.28), "white_trim")
    g.box((-a, -.05, 0), (a, .5, h - .3), "void")
    for x in np.linspace(-a, a, 5):                                  # door leaves behind
        g.box((x - .45, -.12, 0), (x + .45, .1, h - .9), "timber_red")
    for x in np.linspace(-a + .1, a - .1, 5):
        g.box((x - .13, -deep, 0), (x + .13, -deep + .26, h - .75), "timber_red", taper=.02)
        g.box((x - .55, -deep + .02, h - .75), (x + .55, -deep + .24, h - .58), "gilt")
        g.box((x - .8, -deep + .02, h - .58), (x + .8, -deep + .24, h - .42), "timber")
    g.box((-a - .1, -deep - .04, h - .42), (a + .1, .4, h - .28), "timber_red")
    for z in (.30, .95):
        g.box((-a, -deep + .05, z), (a, -deep + .15, z + .10), "timber")
    for x in np.arange(-a + .25, a, .36):
        g.box((x - .04, -deep + .07, .02), (x + .04, -deep + .13, .95), "timber_red")
    _cloth(g, a, h - .45, .6, -deep - .1, 2, hem)
    return g.mesh(name)


def gallery_bay(name, upper=False, w=3.2, h=3.7, deep=2.7):
    """One bay of a court colonnade: post, bracket, beam, floor over, doors behind."""
    g, a = Geo(), w / 2
    g.box((-a, 0, 0), (a, .25, h), "white")
    g.box((-.62, -.06, 0), (.62, .1, 2.35), "black")
    g.box((-.45, -.09, 0), (.45, .1, 2.15), "timber_red" if not upper else "void")
    g.box((-a - .15, -deep - .16, 0), (-a + .15, -deep + .14, h - .8), "timber_red", taper=.03)
    g.box((-a - .24, -deep - .25, 0), (-a + .24, -deep + .23, .22), "ashlar")
    g.box((-a - .6, -deep - .13, h - .8), (-a + .6, -deep + .11, h - .6), "timber")
    g.box((-a - .95, -deep - .13, h - .6), (-a + .95, -deep + .11, h - .42), "timber_red")
    g.box((-a, -deep - .16, h - .42), (a, -deep + .14, h - .2), "timber")
    for x in np.arange(-a + .27, a, .53):
        g.box((x - .08, -deep - .5, h - .2), (x + .08, .1, h - .04), "white_trim")
    g.box((-a, -deep - .62, h - .04), (a, .2, h + .08), "slate" if upper else "timber")
    if upper:
        for z in (.38, .92):
            g.box((-a, -deep - .06, z), (a, -deep + .04, z + .09), "timber")
        for x in np.arange(-a + .2, a, .4):
            g.box((x - .035, -deep - .04, .05), (x + .035, -deep + .02, .95), "timber_red")
    return g.mesh(name)


def door(name, w=2.2, h=3.0, grand=False):
    g, a = Geo(), w / 2
    s = .8 if grand else .45
    hexa(g, [(-a - s * 1.5, 0), (-a, 0), (-a, h), (-a - s, h + s * .6)], -.2, .5, "black")
    hexa(g, [(a, 0), (a + s * 1.5, 0), (a + s, h + s * .6), (a, h)], -.2, .5, "black")
    bar(g, -a, a, h, h + s * .6, -.2, .5, "black")
    g.box((-a, .1, 0), (a, .4, h), "void")
    for sg in (-1, 1):
        x0, x1 = sorted((sg * a, sg * a * .28))
        g.box((x0, .02, 0), (x1, .12, h), "timber_red")
        for z in np.arange(.4, h - .2, .7):
            g.box((x0 + .05, -.02, z), (x1 - .05, .1, z + .10), "gilt" if grand else "iron")
    k = a + s * 1.2
    _canopy(g, k, h + s * .6, .9 if not grand else 1.5)
    if grand:
        _canopy(g, k + .4, h + s * .6 + .55, 2.1)
        _cloth(g, k + .2, h + s * .6 + .65, 1.0, -1.7, 1, "cloth_gold")
    g.box((-k, -1.3, -.6), (k, .4, .0), "ashlar")
    return g.mesh(name)


def small_things():
    """Everything that sits on roofs or bands, as {name: mesh}."""
    out = {}
    g = Geo()                                                             # pale rafter-end dot
    g.box((-.15, -.14, -.13), (.15, .2, .13), "white_trim", taper=0)
    out["dot"] = g.mesh("dot")
    g = Geo()                                                             # gilt medallion, faces -Y
    rot = core.Matrix.Rotation(math.pi / 2, 4, "X")
    g.lathe([(.95, -.1), (.95, .06), (.80, .12), (.62, .07), (.45, .16), (.18, .24), (0.01, .27)], "gilt", 14, rot)
    out["medal"] = g.mesh("medal")
    g = Geo()                                                             # victory banner
    g.lathe([(.55, 0), (.62, .15), (.40, .25), (.52, .32), (.56, 1.05), (.64, 1.1), (.64, 1.2), (.54, 1.25), (.58, 1.95),
             (.70, 2.02), (.66, 2.16), (.30, 2.35), (.16, 2.6), (.22, 2.72), (.10, 2.85), (.02, 3.35)], "gilt", 12)
    g.box((-.8, -.8, -1.2), (.8, .8, 0), "white_trim", taper=.1)
    out["banner"] = g.mesh("banner")
    g = Geo()                                                             # dark yak-hair drum with white bands
    g.lathe([(.5, 0), (.55, .1), (.55, .7)], "black", 10)
    g.lathe([(.57, .7), (.57, .85)], "cloth_white", 10)
    g.lathe([(.55, .85), (.55, 1.6)], "black", 10)
    g.lathe([(.57, 1.6), (.57, 1.75)], "cloth_white", 10)
    g.lathe([(.55, 1.75), (.5, 2.1), (.1, 2.25), (.06, 3.2), (.01, 3.3)], "gilt", 10)
    g.box((-.65, -.65, -1.2), (.65, .65, 0), "white_trim", taper=.08)
    out["drum"] = g.mesh("drum")
    g = Geo()                                                             # chimney
    g.box((-.55, -.55, -.3), (.55, .55, 1.5), "white", taper=.12)
    g.box((-.6, -.6, 1.5), (.6, .6, 1.62), "slate")
    for s in (-1, 1):
        g.box((s * .42 - .1, -.5, 1.62), (s * .42 + .1, .5, 1.95), "white")
    g.box((-.7, -.7, 1.95), (.7, .7, 2.08), "slate")
    out["chimney"] = g.mesh("chimney")
    g = Geo()                                                             # stair-head hut
    g.box((-1.7, -2.1, -.4), (1.7, 2.1, 2.7), "white", taper=.12)
    g.box((-1.72, -2.12, 2.7), (1.72, 2.12, 3.15), "penma")
    g.box((-1.95, -2.35, 3.15), (1.95, 2.35, 3.3), "slate")
    g.box((-.62, -2.12, 0), (.62, -1.8, 2.15), "black")
    g.box((-.45, -2.15, 0), (.45, -1.8, 2.0), "void")
    out["hut"] = g.mesh("hut")
    g = Geo()                                                             # long store with a timber front
    g.box((-4.2, -1.5, -.4), (4.2, 1.9, 2.5), "saffron", taper=.08)
    g.box((-4.25, -1.6, 2.5), (4.25, 1.95, 2.9), "penma")
    g.box((-4.5, -3.0, 2.9), (4.5, 2.2, 3.05), "slate")
    for x in np.linspace(-4.1, 4.1, 5):
        g.box((x - .1, -2.8, -.1), (x + .1, -2.6, 2.9), "timber_red")
    for x in (-2.6, 0, 2.6):
        g.box((x - .5, -1.62, 0), (x + .5, -1.2, 2.0), "timber_red" if x else "void")
    out["store"] = g.mesh("store")
    g = Geo()                                                             # open pergola with drying cloth
    for x in (-3, 0, 3):
        for y in (-1.6, 1.6):
            g.box((x - .09, y - .09, -.1), (x + .09, y + .09, 2.5), "timber")
    for y in (-1.6, 1.6):
        g.box((-3.4, y - .08, 2.5), (3.4, y + .08, 2.68), "timber")
    for x in np.linspace(-3.2, 3.2, 9):
        g.box((x - .05, -2.0, 2.68), (x + .05, 2.0, 2.8), "timber_pale")
    for i, c in enumerate(("cloth_white", "cloth_red", "cloth_gold", "cloth_white")):
        x = np.linspace(-2.9 + i * 1.5, -1.7 + i * 1.5, 7)
        w = .06 * np.sin(np.arange(7) * 1.9 + i)
        g.grid(np.stack([np.stack([x, w * 2, x * 0 + .75 + .2 * (i % 2)], 1), np.stack([x, w * 0, x * 0 + 2.35], 1)]), c, False)
    g.box((-3.1, -.03, 2.33), (3.1, .03, 2.38), "timber_pale")
    out["pergola"] = g.mesh("pergola")
    for k, c in enumerate(("cloth_white", "cloth_gold", "cloth_blue")):      # awning on four poles
        g = Geo()
        u, v = np.meshgrid(np.linspace(-1, 1, 9), np.linspace(-1, 1, 7))
        z = 2.75 - .38 * (1 - u ** 2) * (1 - v ** 2) + .1 * np.abs(u * v)
        g.grid(np.stack([u * 2.6, v * 1.9, z], -1), c)
        for x in (-2.5, 2.5):
            for y in (-1.8, 1.8):
                g.box((x - .06, y - .06, -.1), (x + .06, y + .06, 2.85), "timber")
        g.box((-1.1, -.5, 0), (1.1, .5, .75), "timber_pale")
        out[f"awning{k}"] = g.mesh(f"awning{k}")
    g = Geo()                                                             # light-well lantern over an inner court
    g.box((-4.2, -3.2, -.4), (4.2, 3.2, 1.0), "white", taper=.05)
    g.box((-3.8, -2.8, 1.0), (3.8, 2.8, 2.5), "void")
    for x in np.linspace(-3.9, 3.9, 6):
        for y in (-2.9, 2.9):
            g.box((x - .12, y - .12, 1.0), (x + .12, y + .12, 2.5), "timber_red")
    for y in np.linspace(-2.9, 2.9, 4):
        for x in (-3.9, 3.9):
            g.box((x - .12, y - .12, 1.0), (x + .12, y + .12, 2.5), "timber_red")
    g.box((-4.4, -3.4, 2.5), (4.4, 3.4, 2.95), "penma")
    g.box((-4.75, -3.75, 2.95), (4.75, 3.75, 3.1), "slate")
    g.box((-4.1, -3.1, 3.1), (4.1, 3.1, 3.25), "earth_roof")
    out["lantern"] = g.mesh("lantern")
    g = Geo()                                                             # jars, sacks and stacked fuel by a parapet
    for i, (x, y, r) in enumerate(((-.8, 0, .42), (.1, .25, .36), (.8, -.1, .46), (1.6, .2, .3))):
        g.lathe([(r * .5, 0), (r, r * .8), (r * .95, r * 1.4), (r * .5, r * 1.9), (r * .62, r * 2.1)], ("timber", "ashlar")[i % 2], 9,
                core.Matrix.Translation((x, y, 0)))
    g.box((-2.9, -.4, 0), (-1.5, .5, .9), "timber_pale", taper=.12)
    out["jars"] = g.mesh("jars")
    g = Geo()                                                             # gutter spout
    g.box((-.14, -1.25, -.12), (.14, .4, .10), "timber")
    out["spout"] = g.mesh("spout")
    g = Geo()                                                             # bracket set under an eave, faces -Y
    for i, (hw, y) in enumerate(((.22, -.25), (.5, -.55), (.8, -.95))):
        g.box((-hw, y, i * .27), (hw, .3, i * .27 + .16), ("timber_red", "gilt", "timber_red")[i])
        g.box((-.12, y - .15, i * .27 + .10), (.12, .3, i * .27 + .27), "timber")
    out["bracket"] = g.mesh("bracket")
    g = Geo()                                                             # whitewashed incense oven, bulbous with a chimney
    g.box((-1.3, -1.3, -.2), (1.3, 1.3, .5), "ashlar")
    g.lathe([(1.0, .5), (1.35, 1.2), (1.25, 1.9), (.75, 2.5), (.42, 2.9), (.40, 3.7), (.52, 3.75), (.50, 3.95), (.3, 3.95)], "white", 14)
    g.box((-.35, -1.42, .7), (.35, -1.0, 1.35), "void")
    out["oven"] = g.mesh("oven")
    g = Geo()                                                             # gilt finial for ridges
    g.lathe([(.42, 0), (.50, .2), (.26, .42), (.46, .75), (.50, 1.05), (.22, 1.35), (.30, 1.5), (.12, 1.75), (.17, 1.95), (.02, 2.7)], "gilt", 12)
    out["finial"] = g.mesh("finial")
    g = Geo()                                                             # ridge-end flame, sweeps to +X
    p = np.array([(0, 0, 0), (.5, 0, .1), (.95, 0, .45), (1.1, 0, .95), (.95, 0, 1.4)])
    g.tube(p, [.30, .28, .22, .13, .03], "gilt", 7)
    out["horn"] = g.mesh("horn")
    rng = np.random.default_rng(3)
    for k in range(4):                                                       # tumbled building stones
        g = Geo()
        s = np.array([(-1, -1, -1), (1, -1, -1), (1, 1, -1), (-1, 1, -1), (-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1)], float)
        s *= np.array([(.62, .42, .32), (.5, .5, .4), (.8, .35, .3), (.45, .4, .45)][k]) * rng.uniform(.75, 1.15, (8, 3))
        g.add(s, [(3, 2, 1, 0), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)], ("ruin", "ruin", "white", "ashlar")[k])
        out[f"stone{k}"] = g.mesh(f"stone{k}")
    return out


def scatter(name, *args):
    """core.scatter, tolerating Blender 5.3, where modifier inputs moved from mod[key] to mod.properties.inputs."""
    try:
        return core.scatter(name, *args)
    except TypeError:
        o = core.bpy.data.objects[name]
        mod = o.modifiers[0]
        key = next(s.identifier for s in mod.node_group.interface.items_tree if s.name == "Source")
        getattr(mod.properties.inputs, key).value = core.bpy.data.collections[f"{name}.src"]
        return o


class Kit:
    """Prototype library plus a list of placements; flush() makes one instancer per family."""

    def __init__(self):
        self.p = {
            "slit": window("slit", .62, 1.75, .30, "lattice"),
            "slit_bare": window("slit_bare", .50, 1.45, .26, "lattice", False),
            "std": window("std"), "ajar": window("ajar", kind="ajar"), "shut": window("shut", kind="shutter"),
            "lit": window("lit", kind="lit"), "val_b": window("val_b", valance="cloth_blue"), "val_r": window("val_r", valance="cloth_red"),
            "big": window("big", 2.1, 2.7, .52, valance="cloth_red"), "big_b": window("big_b", 2.1, 2.7, .52, "ajar", valance="cloth_blue"),
            "big_lit": window("big_lit", 2.1, 2.7, .52, "lit"),
            "rabsel": rabsel("rabsel"), "rabsel_w": rabsel("rabsel_w", 7.4, 3.3, 1.3, "timber_red", "cloth_red"),
            "balcony": balcony("balcony"), "balcony_s": balcony("balcony_s", 5.6, 4.0, 1.6, "cloth_red"),
            "gal0": gallery_bay("gal0"), "gal1": gallery_bay("gal1", True),
            "door": door("door"), "portal": door("portal", 3.6, 4.6, True),
        }
        self.p.update(small_things())
        self.rows = []

    def put(self, name, pos, yaw=0.0, size=1.0, tilt=0.0, roll=0.0):
        s = size if isinstance(size, (tuple, list)) else (size, size, size)
        self.rows.append((name, *map(float, pos), float(yaw), float(tilt), float(roll), *s))

    def on(self, name, wall, u, z, off=.10, size=1.0):
        self.put(name, wall.at(u, z, off), wall.yaw, size, -wall.tilt)

    def flush(self, name="arch"):
        order = sorted({r[0] for r in self.rows})
        idx = {n: i for i, n in enumerate(order)}
        q = np.array([r[1:] for r in self.rows])
        scatter(name, [self.p[n] for n in order], q[:, :3], q[:, 3], q[:, 6:9], [idx[r[0]] for r in self.rows], q[:, 4], q[:, 5])
        return len(q)


# ---- Rings, bands and blocks -----------------------------------------------------------------------------------
def ring(g, poly, out, inn, z0, z1, mat, top=None, under=True, foot=0.0):
    """Closed band around a polygon, from `out` metres outside to `inn` metres inside; `foot` widens its lower edge."""
    a, b, n = offset_poly(poly, -out), offset_poly(poly, inn), len(poly)
    v = np.concatenate([np.c_[offset_poly(poly, -out - foot), np.full(n, z0)], np.c_[a, np.full(n, z1)], np.c_[b, np.full(n, z0)], np.c_[b, np.full(n, z1)]])
    i, j = np.arange(n), (np.arange(n) + 1) % n
    side = np.concatenate([np.stack([i, j, n + j, n + i], 1), np.stack([2 * n + j, 2 * n + i, 3 * n + i, 3 * n + j], 1)])
    lid = np.stack([n + i, n + j, 3 * n + j, 3 * n + i], 1)
    g.add(v, side, mat)
    g.add(v, lid, top or mat)
    if under:
        g.add(v, np.stack([j, i, 2 * n + i, 2 * n + j], 1), top or mat)


def inside(poly, x, y):
    """Point in polygon, by crossings."""
    c, n = False, len(poly)
    for i in range(n):
        (x0, y0), (x1, y1) = poly[i], poly[i - 1]
        if (y0 > y) != (y1 > y) and x < (x1 - x0) * (y - y0) / (y1 - y0) + x0:
            c = not c
    return c


class Block:
    """A battered building. `poly` is the footprint at `foot`, where plaster starts; stone runs on below."""

    def __init__(self, name, poly, foot, top, mat="lime", batter=.11, base=None, band=2.6, rows=3, bay=4.0, style="std",
                 roof="earth_roof", clutter=1.0, medals=0, double=False, stone="plinth", skip=(), corner="drum", seed=None, parapet=True, dry=0.0):
        self.__dict__.update(locals())
        self.poly = np.asarray(core.rect(*poly) if np.ndim(poly) == 1 else poly, float)
        self.lid = offset_poly(self.poly, batter * (top - foot))
        self.base = foot - 6 if base is None else base
        self.seed = sum(map(ord, name)) if seed is None else seed

    def at(self, z):
        t = max((z - self.foot) / (self.top - self.foot), 0)
        return self.poly + (self.lid - self.poly) * t

    def holds(self, x, y, z, grow=0.0):
        if not self.base <= z <= self.top + grow:
            return False
        lo, hi = self.poly.min(0) - 1, self.poly.max(0) + 1
        return bool(lo[0] < x < hi[0] and lo[1] < y < hi[1] and inside(self.at(z), x, y))

    def shell(self, g):
        """Walls, band, parapet and roof. Leaves self.walls for dressing."""
        hs = self.foot - self.base
        if hs > .5:
            core.battered(g, offset_poly(self.poly, -.17 * hs - .45), self.base, self.foot, self.stone, .17, None, .3, 2.0)
            ring(g, self.poly, .55, .4, self.foot - .05, self.foot + .22, "coping")
        first = len(g.at)
        self.walls, _ = core.battered(g, self.poly, self.foot, self.top, self.mat, self.batter)
        for a in g.at[first:]:                       # houses on roofs have no damp, broken foot
            a[:, 1] += self.dry
        t, z, h = self.lid, self.top, self.band
        if h:
            self.floor = z - .1
            q = self.batter
            ring(g, t, .30 + q * h, .5, z - h - .42, z - h - .16, "white_trim", foot=q * .3)
            ring(g, t, .62 + q * h, .5, z - h - .16, z - h, "slate")
            ring(g, t, .24, .5, z - h, z, "penma", foot=q * h)
            if self.double:
                ring(g, t, .46 + q * h * .42, .5, z - h * .42 - .16, z - h * .42, "slate")
                ring(g, t, .32 + q * h * .42, .5, z - h * .42 - .42, z - h * .42 - .16, "white_trim")
            ring(g, t, .38, .7, z, z + .28, "white_trim")
            ring(g, t, .85, .95, z + .28, z + .46, "slate")
            ring(g, t, .35, .55, z + .46, z + .80, "coping")
        elif not self.parapet:
            self.floor = z
        else:
            self.floor = z - .1
            ring(g, t, .25, .55, z - .2, z + .85, "white_trim", "coping")
            ring(g, t, .45, .75, z + .85, z + 1.05, "slate")
        inner = offset_poly(t, .45)
        g.add(np.c_[inner, np.full(len(inner), self.floor)], [tuple(range(len(inner)))], self.roof)

    def dress(self, kit, blocks, rng):
        """Windows, dot courses, medallions, spouts and corner ornaments, wherever nothing else is in the way."""
        other = [b for b in blocks if b is not self and b.lid[:, 0].size]
        near = [b for b in other if (b.poly.max(0) + 2 > self.poly.min(0)).all() and (b.poly.min(0) - 2 < self.poly.max(0)).all()]

        def free(w, u, z, half=1.2, up=2.6, off=.7):
            for du in (-half, half):
                for dz in (0, up):
                    x, y, _ = w.at(u + du, min(z + dz, w.z1), off)
                    if any(b.holds(x, y, z + dz, .9) for b in near):
                        return False
            return True
        z1, h = self.top, self.band
        for k, w in enumerate(self.walls):
            lo, hi = w.span(z1)
            n = max(int((hi - lo) / .78), 1)
            for lev in ([z1 - h - .29, z1 + .14] if h else []) + ([z1 - h * .42 - .29] if self.double and h else []):
                for u in np.linspace(lo + .1, hi - .1, n):
                    x, y, _ = w.at(u, z1, .55)
                    if not any(b.holds(x, y, lev) for b in near):
                        kit.put("dot", (*w.at(u, min(lev, z1), .42)[:2], lev), w.yaw)
            if self.medals and hi - lo > 8:
                m = max(int((hi - lo) / self.medals), 2)
                for u in np.linspace(lo, hi, m + 1)[:-1] + (hi - lo) / m / 2:
                    if free(w, u, z1 - h * .5 - .5, .8, .8):
                        kit.put("medal", (*w.at(u, z1 - h * (.21 if self.double else .5), .28)[:2], z1 - h * (.21 if self.double else .5)), w.yaw, min(h * (.24 if self.double else .42), 1.15))
            for u in np.arange(lo + 5, hi - 4, 13.0) + rng.uniform(-2, 2):
                if h and free(w, u, z1 - h - 1.2, .5, .3):
                    kit.on("spout", w, u, z1 - h - .75, .1)
            if k in self.skip or not self.rows or hi - lo < 5:
                continue
            self._windows(kit, w, lo, hi, free, np.random.default_rng(self.seed * 7 + k))
        if self.corner:
            for c, o in zip(offset_poly(self.lid, .55), self.lid):
                if not any(b.holds(*c, z1 + 1.5) for b in near):
                    kit.put(self.corner, (*c, z1 + .9), 0, 1.0 if self.corner == "banner" else .85)

    def _windows(self, kit, w, lo, hi, free, r):
        """Bays keep to one vertical line per column, but group unevenly, and rows thin out downwards."""
        palace = self.style == "palace"
        pitch, x, cols = self.bay * (.98 if palace else .84) * r.uniform(.92, 1.1), lo + r.uniform(2.6, 3.6), []
        beat = int(r.integers(3, 6))
        while x < hi - 2.4:
            cols.append(x)
            x += pitch * (1.55 if len(cols) % beat == 0 and hi - lo > 26 else 1.0)
        cols = np.array(cols) + (hi - 2.6 - cols[-1]) / 2 if cols else []
        top = self.top - self.band - (4.1 if palace else 3.75)
        plain = ["std"] * 9 + ["ajar"] * 3 + ["shut"] * 3 + ["val_b", "val_r", "lit"]
        grand = ["big"] * 5 + ["big_b"] * 3 + ["big_lit"]
        for row in range(self.rows):
            z = top - row * (4.6 if palace else 4.0)
            last = row == self.rows - 1 and self.rows > 1
            if z < self.foot + (1.0 if self.dry > 50 else 5):
                break
            for i, u in enumerate(cols):
                if palace and abs(u - (lo + hi) / 2) < getattr(self, "bare", 0) or r.random() < (.02, .04, .10, .22)[min(row, 3)]:
                    continue
                name = r.choice(grand) if palace else "slit" if last or self.style == "slit" else r.choice(plain)
                if free(w, u, z):
                    kit.on(str(name), w, u, z, .12, 1.0 if palace else .92)


# ---- Curved roofs ----------------------------------------------------------------------------------------------------
def hip_roof(g, kit, cx, cy, a, b, z, rise, mat="slate", lift=1.3, yaw=0.0, stop=None, rib=.62, over=3.0, trim=None, finial=1.0):
    """Hipped roof over half-sizes a >= b at the eaves: hollow slope, corners that sweep up and out, tile ribs.

    `stop` cuts the slope that many metres in from the eave, for the skirt roof of a two-tier pavilion.
    """
    trim = trim or ("gilt" if mat == "gilt" else "coping")
    dmax = min(stop or b, b)
    R = np.array([[math.cos(yaw), -math.sin(yaw)], [math.sin(yaw), math.cos(yaw)]])

    def surf(face, u, d, dz=0.0):
        L, D = (a, b) if face % 2 == 0 else (b, a)
        t = d / b
        c = np.clip(np.abs(u) / np.maximum(L - d, .05), 0, 1) ** 5
        e = .55 * lift * c * (1 - t) ** 2
        q = np.stack([u + np.sign(u) * e, -(D - d + e)], -1)
        for _ in range(face):
            q = np.stack([-q[..., 1], q[..., 0]], -1)
        q = q @ R.T + (cx, cy)
        return np.concatenate([q, (z + rise * (.52 * t + .48 * t * t) + lift * c * (1 - t) ** 2 + dz)[..., None]], -1)
    for f in range(4):
        L = a if f % 2 == 0 else b
        n = max(int(2 * L / rib), 6)
        us = np.linspace(-L, L, n + 1)
        rows = 9
        s = np.linspace(0, 1, rows)[:, None]
        dt = np.minimum(dmax, L - np.abs(us))[None]
        U, d = np.broadcast_to(us, (rows, n + 1)), s * dt
        g.grid(surf(f, U, d), mat, True)
        du = np.minimum(d, over)
        g.grid(surf(f, U, du, -.34)[:, ::-1], "timber_red", True)                       # soffit
        g.grid(np.stack([surf(f, us, us * 0, -.36), surf(f, us, us * 0, .05)]), trim if mat == "gilt" else "timber", False)
        r = .15                                                                          # round tiles
        ur = (us[1:] + us[:-1]) / 2
        dr = s * np.minimum(dmax, L - np.abs(ur))[None]
        sec = [surf(f, np.broadcast_to(ur, dr.shape) + o * r, dr, h * r) for o, h in ((-1, -.1), (-.6, .85), (.6, .85), (1, -.1))]
        v = np.stack(sec, 2)                                                              # rows, ribs, 4, 3
        m = len(ur)
        k = (np.arange(rows - 1)[:, None, None] * m * 4 + np.arange(m)[None, :, None] * 4 + np.arange(3)[None, None]).ravel()
        g.add(v.reshape(-1, 3), np.stack([k, k + 1, k + 1 + m * 4, k + m * 4], 1), mat, True)
        k = np.arange(m) * 4
        g.add(v[0], np.stack([k, k + 1, k + 2, k + 3], 1)[:, ::-1], trim)
        d1 = np.linspace(0, dmax, 9)                                                      # hip ridge
        hip = surf(f, np.maximum(L - d1, 0), d1, .22)
        g.tube(hip, np.linspace(.30, .24, 9), trim, 7)
        o = hip[0] - hip[1]
        kit.put("horn", hip[0] - o * .1, math.atan2(o[1], o[0]), .8 + .25 * lift)
    if dmax >= b - .01:
        p = np.array([[-(a - b), 0], [a - b, 0]]) @ R.T + (cx, cy)
        zr = z + rise
        if a - b > .6:
            path = np.c_[np.linspace(p[0], p[1], 9), zr + .55 + .5 * np.abs(np.linspace(-1, 1, 9)) ** 3]
            g.tube(path, .34, trim, 8)
            g.tube(path - (0, 0, .42), .30, "white_trim" if mat != "gilt" else "gilt", 6)
            for q in p:
                kit.put("finial", (*q, zr + .75), 0, finial * .8)
            kit.put("finial", (cx, cy, zr + .6), 0, finial * 1.1)
        else:
            kit.put("finial", (cx, cy, zr - .1), 0, finial * 1.5)
        return zr + 3
    return z + rise


def columns_on(rect_half, step):
    """Even column positions round a rectangle, with outward yaw."""
    a, b = rect_half
    out = []
    for f, (L, D) in enumerate(((a, b), (b, a), (a, b), (b, a))):
        n = max(int(round(2 * L / step)), 2)
        for u in np.linspace(-L, L, n + 1)[:-1]:
            x, y = u, -D
            for _ in range(f):
                x, y = -y, x
            out.append((x, y, f * math.pi / 2, u == -L))
    return out


def hall(g, kit, cx, cy, w, d, z, h=5.0, rise=6.0, mat="slate", body="white", yaw=0.0, over=2.6, step=3.4, lift=1.3, stop=None, rib=.62,
         rail=True, finial=1.0, plinth=.9, base="white_trim"):
    """Columned hall w by d (outer column line) with bracketed eaves and a hipped roof. Returns the top height."""
    xf = core.Matrix.Translation((cx, cy, 0)) @ core.Matrix.Rotation(yaw, 4, "Z")
    a, b = w / 2, d / 2
    g.box((-a - 1.5, -b - 1.5, z - 1.2), (a + 1.5, b + 1.5, z + plinth * .5), base, xf)
    g.box((-a - .9, -b - .9, z + plinth * .5), (a + .9, b + .9, z + plinth), "coping", xf)
    f, top = z + plinth, z + plinth + h
    q = min(2.0, b * .28)                                                                # gallery depth
    g.box((-a + q, -b + q, f), (a - q, b - q, top + .8), body, xf)
    g.box((-a + q - .06, -b + q - .06, top - 1.1), (a - q + .06, b - q + .06, top - .1), "penma", xf)
    for x, y, r, corner in columns_on((a - q, b - q), step):                                 # doors and lattice in the wall
        k = xf @ core.Matrix.Translation((x, y, 0)) @ core.Matrix.Rotation(r, 4, "Z")
        if corner:
            continue
        lit = (int(abs(x * 3 + y * 7)) % 5) == 0
        g.box((-1.15, -.10, f), (1.15, .3, f + h * .62), "black", k)
        g.box((-.95, -.13, f + .1), (.95, .3, f + h * .58), "ember" if lit else "void", k)
        for x1 in (-.95, -.32, .32, .95):
            g.box((x1 - .06, -.18, f), (x1 + .06, .2, f + h * .6), "timber_red", k)
        for z1 in (.25, .45):
            g.box((-1, -.16, f + h * z1), (1, .2, f + h * z1 + .07), "timber_red", k)
    for x, y, r, corner in columns_on((a, b), step):
        k = xf @ core.Matrix.Translation((x, y, 0)) @ core.Matrix.Rotation(r, 4, "Z")
        g.lathe([(.36, f), (.36, f + .2), (.27, f + .24), (.24, top - .6)], "timber_red", 8, k)
        g.box((-.7, -.17, top - .62), (.7, .17, top - .42), "gilt" if body != "white" else "timber", k)
        p = xf @ core.Vector((x, y, top - .1))
        kit.put("bracket", p, yaw + r, (1, 1, .95))
        if corner:
            kit.put("bracket", p, yaw + r - math.pi / 4, (1, 1.3, .95))
    for i in range(4):                                                                     # beams and rail
        L, D = (a, b) if i % 2 == 0 else (b, a)
        k = xf @ core.Matrix.Rotation(i * math.pi / 2, 4, "Z")
        g.box((-L - .3, -D - .15, top - .42), (L + .3, -D + .15, top - .08), "timber_red", k)
        g.box((-L, -D - .20, top - .33), (L, -D - .15, top - .17), "gilt", k)
        if rail:
            for z1 in (.35, .95):
                g.box((-L, -D - .06, f + z1), (L, -D + .06, f + z1 + .1), "timber", k)
    return hip_roof(g, kit, cx, cy, a + over, b + over, top + .55, rise, mat, lift, yaw, stop, rib, over + .4, None, finial)


# ---- Stairs and galleries --------------------------------------------------------------------------------------------
def stair(g, p0, p1, width, mat="ashlar", side="white", depth=6.0, riser=.2, parapet=1.1):
    """Solid flight from p0 up to p1 (centres of the end nosings), with sloping parapets."""
    p0, p1 = np.asarray(p0, float), np.asarray(p1, float)
    run = p1[:2] - p0[:2]
    L = float(np.hypot(*run))
    dr = run / L
    rt = np.array([dr[1], -dr[0]])
    n = max(int(abs(p1[2] - p0[2]) / riser), 2)
    s, h = np.arange(n + 1) * L / n, p0[2] + np.arange(n + 1) * (p1[2] - p0[2]) / n
    prof = np.stack([np.repeat(s, 2)[:-1], np.repeat(h, 2)[1:]], 1)                       # zigzag, riser first
    m = len(prof)
    v = np.concatenate([np.c_[p0[:2] + dr * prof[:, :1] + rt * k * width / 2, prof[:, 1]] for k in (1, -1)])
    i = np.arange(m - 1)
    g.add(v, np.stack([i, i + 1, m + i + 1, m + i], 1), mat)
    for k in (1, -1):                                                                       # side walls
        for w0, w1, up, mt in ((width / 2 - .05, width / 2 + .55, parapet, side), (width / 2 - .15, width / 2 + .65, parapet + .18, "coping")):
            c = [p0[:2] + rt * k * w0, p0[:2] + rt * k * w1, p1[:2] + rt * k * w1, p1[:2] + rt * k * w0]
            low = [-depth, -depth, -depth, -depth] if mt == side else [parapet] * 4
            zz = [p0[2], p0[2], p1[2], p1[2]]
            v = [(*c[j], zz[j] + low[j]) for j in range(4)] + [(*c[j], zz[j] + up) for j in range(4)]
            f = [(3, 2, 1, 0), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
            g.add(v, f if k == 1 else [q[::-1] for q in f], mt, below=np.array([9] * 4 + [0] * 4, float))


def gallery(g, kit, p0, p1, z, storeys=2):
    """Colonnade along p0-p1, facing right of the direction of travel (outward for a counter-clockwise edge)."""
    p0, p1 = np.asarray(p0, float), np.asarray(p1, float)
    L = float(np.hypot(*(p1 - p0)))
    dr = (p1 - p0) / L
    yaw = math.atan2(dr[1], dr[0])
    n = max(int(round(L / 3.2)), 1)
    for s in range(storeys):
        for i in range(n):
            q = p0 + dr * L * (i + .5) / n
            kit.put("gal1" if s else "gal0", (*q, z + s * 3.75), yaw, (L / n / 3.2, 1, 1))
    t = z + storeys * 3.75
    k = core.Matrix.Translation((*p0, 0)) @ core.Matrix.Rotation(yaw, 4, "Z")
    g.box((0, -2.9, z), (.35, 1.5, t), "white", k)
    g.box((L - .35, -2.9, z), (L, 1.5, t), "white", k)
    g.box((0, 0.1, z - .5), (L, 1.5, t), "white", k)
    g.box((-.1, -3.05, t), (L + .1, 1.5, t + .75), "penma", k)
    g.box((-.35, -3.35, t + .75), (L + .35, 1.5, t + .92), "slate", k)
    g.box((.3, -2.7, t + .92), (L - .3, 1.5, t + .96), "earth_roof", k)


def scaffold(g, p0, p1, z0, levels, depth=1.8, lift=2.1, bay=2.4, seed=0):
    """Lashed timber scaffold standing along p0-p1, on the right-hand side."""
    rng = np.random.default_rng(seed)
    p0, p1 = np.asarray(p0, float), np.asarray(p1, float)
    L = float(np.hypot(*(p1 - p0)))
    dr = (p1 - p0) / L
    out = np.array([dr[1], -dr[0]])
    n = max(int(L / bay), 1)
    top = [levels - (rng.random() < .3) - (rng.random() < .2) for _ in range(n + 1)]
    for i in range(n + 1):
        for o in (.3, depth):
            q = p0 + dr * L * i / n + out * o
            h = z0 + top[i] * lift + rng.uniform(.4, 1.6)
            g.tube([(*q, z0 - 3), (*(q + rng.normal(0, .06, 2)), h)], .085, "timber_pale", 5)
    for k in range(1, levels + 1):
        zz = z0 + k * lift
        for o in (.3, depth):
            for i in range(n):
                if min(top[i], top[i + 1]) >= k:
                    a, b = p0 + dr * L * i / n + out * o, p0 + dr * L * (i + 1) / n + out * o
                    g.tube([(*(a - dr * .3), zz), (*(b + dr * .3), zz + rng.uniform(-.05, .05))], .06, "timber_pale", 4)
        for i in range(n):
            if min(top[i], top[i + 1]) >= k:
                a = p0 + dr * L * i / n
                yaw = core.Matrix.Translation((*a, zz)) @ core.Matrix.Rotation(math.atan2(dr[1], dr[0]), 4, "Z")
                if rng.random() < .85:
                    for y in np.arange(-depth, -.3, .36):
                        g.box((rng.uniform(-.3, 0), y, .06), (L / n + rng.uniform(0, .35), y + .31, .11), "timber_pale", yaw)
                if (i + k) % 3 == 0:
                    b = a + dr * L / n + out * depth
                    a = a + out * depth
                    g.tube([(*a, zz - lift), (*b, zz)], .05, "timber_pale", 4)


def crane(g, x, y, z, yaw, h=9.0, reach=7.0, drop=12.0, back=3.0, load="stone"):
    """Mast and jib hoist with a rope and its `load`: a slung stone, or a pallet of goods."""
    c, s = math.cos(yaw), math.sin(yaw)

    def P(r, t, k):
        return (x + r * c - t * s, y + r * s + t * c, z + k)
    for r, t in ((-2.2, -1.6), (-2.2, 1.6), (1.4, 0)):
        g.tube([P(r, t, 0), P(0, 0, h * .8)], .14, "timber", 6)
    g.tube([P(0, 0, 0), P(0, 0, h)], .17, "timber", 6)
    g.tube([P(-back, 0, h * .55), P(reach, 0, h * 1.15)], [.17, .11], "timber", 6)
    g.tube([P(0, 0, h), P(reach * .98, 0, h * 1.14)], .035, "timber_pale", 4)
    g.tube([P(reach, 0, h * 1.14), P(reach, 0, h * 1.14 - drop)], .035, "timber_pale", 4)
    g.tube([P(-back, 0, h * .55), P(-back, 0, .3)], .035, "timber_pale", 4)
    q = P(reach, 0, h * 1.14 - drop - .9)
    if load == "goods":
        hook, floor = (q[0], q[1], q[2] + .9), q[2] - 1.9
        for i in (-1, 1):
            for j in (-1, 1):
                g.tube([hook, (q[0] + i * 1.0, q[1] + j * .8, floor)], .03, "timber_pale", 4)
        g.box((q[0] - 1.1, q[1] - .9, floor - .14), (q[0] + 1.1, q[1] + .9, floor), "timber")
        for i, j, w, t, m in ((-.5, -.35, .42, .8, "timber_pale"), (.45, -.3, .38, .65, "timber_red"), (-.4, .42, .36, .6, "timber_red"), (.45, .4, .42, .75, "timber_pale")):
            g.box((q[0] + i - w, q[1] + j - w * .8, floor), (q[0] + i + w, q[1] + j + w * .8, floor + t), m)
        return
    g.box((q[0] - .7, q[1] - .45, q[2]), (q[0] + .7, q[1] + .45, q[2] + .9), "ashlar")


def ragged(g, p0, p1, z0, top, thick, batter=.11, mat="lime", cell=1.1, seed=0):
    """Broken wall: `top(u)` gives its height along p0-p1. Plaster has fallen away near the break."""
    p0, p1 = np.asarray(p0, float), np.asarray(p1, float)
    L = float(np.hypot(*(p1 - p0)))
    dr = (p1 - p0) / L
    out = np.array([dr[1], -dr[0]])
    nu = int(L / cell)
    u = np.linspace(0, L, nu + 1)
    tz = np.array([top(q) for q in u]) + np.round(1.7 * fbm(u / 2.3, u * 0 + seed, 3, 7 + seed)) * .8
    nz = int((tz.max() - z0) / cell)
    t = np.linspace(0, 1, nz + 1)[:, None]
    z = z0 + (tz - z0) * t
    below = tz - z

    def face(back):
        o = -batter * (z - z0) - back * (thick - batter * .4 * (z - z0))
        rough = .28 * fbm(u / 1.7, z / 1.3, 3, seed + 3) * (below < 7)
        q = p0 + dr * u[None, :, None] + out * (o + rough)[..., None]
        return np.concatenate([q, z[..., None]], -1)
    fall = 3.0 + 6.5 * (fbm(u / 6 + 9, z / 7, 4, seed + 5) + .45)
    bare = (below < fall)
    c = nu + 1
    i = (np.arange(nz)[:, None] * c + np.arange(nu)[None])
    b = bare[:-1, :-1]
    F, B = face(0), face(1)
    F[..., :2] -= out * (.22 * bare)[..., None]                                    # plaster stands proud of the core
    q = np.stack([i, i + 1, i + c + 1, i + c], -1)
    g.add(F.reshape(-1, 3), q[~b], mat, True, (below + 3).ravel(), (z - z0).ravel())
    g.add(F.reshape(-1, 3), q[b], "ruin")
    g.add(B.reshape(-1, 3), q.reshape(-1, 4)[:, ::-1], "ruin")
    g.add(np.concatenate([F[-1], B[-1]]), [(k, k + 1, c + k + 1, c + k) for k in range(nu)], "ruin")
    for e, flip in ((0, 1), (nu, 0)):
        n = nz + 1
        v = np.concatenate([F[:, e], B[:, e]])
        g.add(v, [((k, n + k, n + k + 1, k + 1) if not flip else (k + 1, n + k + 1, n + k, k))[::-1] for k in range(nz)], "ruin")
    return tz
