"""The Castle of the Hollow Moon as people on Earth see it: a small dark shape that crosses the sky with the full moon.

A headland with pines and a torii stands over a bay at dusk. The sky is a free photographed one (Poly Haven,
"Qwantani Dusk 2"); the moon and the castle's outline are laid over it in the same shader. Air glows in front of the
castle as it does in front of the sky, so away from the moon the outline all but melts into the dusk and only the
moon's disc and halo cut it out.
"""
import math

import bpy
import numpy as np
from mathutils import Matrix, Vector

import air
import trees
from kit import CACHE, LIBRARY, Geo, Nodes, bezier, fbm, material, mesh_from, object_from, put, ridged, scatter, smooth, sweep
import paint  # noqa: F401

MOON = Vector((0.0, 1.0, 0.1665)).normalized()         # 9.5 degrees up, due north like the castle's own axis
MOON_RADIUS = math.tan(math.radians(0.262))
OUTLINE = 1.80                                         # width of the outline picture (view "outline") in moon radii
SUMMIT, TOP = (26.0, 1600.0), 252.0
DUSK = (0.078, 0.102, 0.145)                            # the photograph taken down to deep dusk
SKY_TURN = math.radians(50)                            # the calm side of the photographed dusk faces north


def height(x, y):
    """Meadow at the watcher's feet, a bay, the headland beyond it and hills further off."""
    x, y = np.asarray(x, float), np.asarray(y, float)
    near = 14.0 - 0.085 * np.maximum(y - 4, 0) + 0.5 * fbm(x / 22, y / 22, 4, 3) - 26 * smooth(30, 130, y + 0.10 * np.abs(x))
    u, w = x - SUMMIT[0], y - SUMMIT[1]
    d = np.hypot(u / np.where(u > 0, 1.0, 2.1), w)        # steep to the sea in the east, a long back to the west
    rough = ridged(x / 330 + 4.1, y / 330, 6, 11) * 46 + fbm(x / 60, y / 60, 5, 5) * 7
    head = 215 * np.exp(-(d / 300) ** 1.7) + 95 * np.exp(-(((u + 620) / 420) ** 2 + (w / 330) ** 2)) + 60 * np.exp(-(d / 110) ** 2) - 26
    head = head + rough * smooth(20, 260, d)
    k = smooth(14, 75, np.hypot(u, w))
    head = head * k + TOP * (1 - k)
    far = (ridged(x / 1500 + 9, y / 1500 + 2, 6, 21) * 300 + 60) * smooth(2300, 3600, y) - 12
    return np.maximum(np.maximum(near, head), far)


def sheet(name, x0, x1, y0, y1, step, mat):
    x, y = np.arange(x0, x1 + step, step), np.arange(y0, y1 + step, step)
    gx, gy = np.meshgrid(x, y)
    n = len(x)
    i = (np.arange(len(y) - 1)[:, None] * n + np.arange(n - 1)).ravel()
    p = np.c_[gx.ravel(), gy.ravel(), height(gx, gy).ravel()]
    object_from(mesh_from(name, p, np.c_[i, i + 1, i + n + 1, i + n], mat))


def haze(n, shader, start=500.0, reach=5200.0):
    """Dusk air between the camera and a far surface."""
    z = n.new("ShaderNodeCameraData").outputs["View Distance"]
    f = n.math("SUBTRACT", 1.0, n.math("EXPONENT", n.math("DIVIDE", n.math("MAXIMUM", n.math("SUBTRACT", z, start), 0.0), -reach)))
    glow, mix = n.new("ShaderNodeEmission"), n.new("ShaderNodeMixShader")
    glow.inputs[0].default_value = (0.018, 0.024, 0.042, 1)
    n.put(mix.inputs[0], f)
    n.t.links.new(shader, mix.inputs[1])
    n.t.links.new(glow.outputs[0], mix.inputs[2])
    out = next(k for k in n.t.nodes if k.type == "OUTPUT_MATERIAL")
    n.t.links.new(mix.outputs[0], out.inputs[0])
    return n.mat


@material("earth.hill")
def _hill():
    n = Nodes("earth.hill")
    wood = n.noise(0.12, 8, 0.68)
    n.done(n.mix(n.ramp(wood, 0.38, 0.66), (0.010, 0.017, 0.012), (0.045, 0.060, 0.034)), 0.95, n.bump(wood, 5.0))
    return haze(n, n.bsdf.outputs[0])


@material("earth.meadow")
def _meadow():
    n = Nodes("earth.meadow")
    q = n.noise(1.6, 7, 0.65)
    return n.done(n.mix(n.ramp(q, 0.35, 0.65), (0.030, 0.034, 0.018), (0.090, 0.080, 0.045)), 0.95, n.bump(q, 0.08))


@material("earth.bay")
def _bay():
    n = Nodes("earth.bay")
    h = n.math("ADD", n.noise(0.35, 4, 0.55, n.scaled(1.0, 0.45, 1.0)), n.math("MULTIPLY", n.noise(2.2, 4, 0.6), 0.16))
    n.done((0.006, 0.012, 0.018), 0.07, n.bump(h, 0.22, 0.6))
    return haze(n, n.bsdf.outputs[0], 900.0, 9000.0)


@material("earth.susuki")
def _susuki():
    n = Nodes("earth.susuki")
    k = n.attr("plume")
    c = n.mix(k, n.mix(n.random(), (0.055, 0.070, 0.026), (0.150, 0.130, 0.060)), (0.66, 0.60, 0.52))
    n.done(c, 0.7)
    through, mix = n.new("ShaderNodeBsdfTranslucent"), n.new("ShaderNodeMixShader")     # the moon stands behind the plumes
    n.put(through.inputs[0], c)
    n.put(mix.inputs[0], n.math("ADD", 0.25, n.math("MULTIPLY", k, 0.40)))
    n.t.links.new(n.bsdf.outputs[0], mix.inputs[1])
    n.t.links.new(through.outputs[0], mix.inputs[2])
    out = next(q for q in n.t.nodes if q.type == "OUTPUT_MATERIAL")
    n.t.links.new(mix.outputs[0], out.inputs[0])
    return n.mat


@material("earth.lamp")
def _lamp():
    return paint.glow("earth.lamp", (1.0, 0.50, 0.17), 14.0)


def susuki(seed):
    """One clump of pampas grass, the grass of moon-viewing nights: arched blades and silver plumes that nod one way."""
    r = np.random.default_rng(seed)
    pts, faces, plume = [], [], []

    def blade(path, w, k):
        t = np.gradient(path, axis=0)
        side = np.cross(t, (0.2, 1.0, 0.1))
        side /= np.linalg.norm(side, axis=1, keepdims=True) + 1e-9
        b, m = sum(map(len, pts)), len(path)
        half = (w * np.sin(np.linspace(0.35, math.pi, m)) ** 0.7)[:, None] * side
        pts.append(np.concatenate([path - half, path + half]))
        plume.append(np.full(2 * m, k))
        faces.extend((b + i, b + i + 1, b + m + i + 1, b + m + i) for i in range(m - 1))

    for _ in range(46):
        a, h, lean = r.uniform(0, 2 * math.pi), r.uniform(0.6, 1.35), r.uniform(0.2, 0.75)
        s = np.linspace(0, 1, 7)
        out = np.array([math.cos(a), math.sin(a)])
        q = np.c_[(out * r.uniform(0, 0.12) + np.outer(s ** 1.6 * lean, out)), h * (s - 0.42 * s ** 3)]
        blade(q, r.uniform(0.004, 0.008), 0.0)
    for _ in range(8):
        a, h = r.uniform(0, 2 * math.pi), r.uniform(1.45, 2.05)
        s = np.linspace(0, 1, 8)
        lean = np.array([math.cos(a), math.sin(a)]) * r.uniform(0.05, 0.3) + (0.14, 0)
        stem = np.c_[np.outer(s ** 1.5, lean), h * s]
        blade(stem, 0.0022, 0.15)
        for j in range(74):                               # hair-fine branches of the plume
            f = j / 73
            base = stem[-1] + np.array([0.16 * f ** 1.4, 0, 0.02 + 0.26 * f])
            b, l = r.uniform(0, 2 * math.pi), 0.20 * (1 - 0.62 * f) * r.uniform(0.7, 1.2)
            q = np.linspace(0, 1, 5)[:, None]
            blade(base + q * (np.array([math.cos(b) * 0.33 + 0.55, math.sin(b) * 0.33, 0.55]) * l) - q ** 2 * (0, 0, 0.32 * l), 0.0015, 1.0)
    return mesh_from(f"susuki{seed}", np.concatenate(pts), faces, "earth.susuki", True, attrs={"plume": np.concatenate(plume)})


def torii(at, tall, yaw):
    """Plain shrine gate of the myojin kind; the lintel's ends sweep up."""
    g = Geo()
    w = tall * 0.44
    for s in (-1, 1):
        sweep(g, [(s * w * 1.10, 0, -1.0), (s * w * 0.98, 0, tall * 0.96)], tall * 0.085, tall * 0.085, "oxblood", 20)
        sweep(g, [(s * w * 1.10, 0, -1.0), (s * w * 1.09, 0, 0.35)], tall * 0.11, tall * 0.11, "black_stone", 20)
    g.box((-w * 1.32, -tall * 0.025, tall * 0.70), (w * 1.32, tall * 0.025, tall * 0.78), "oxblood")
    g.box((-tall * 0.04, -tall * 0.03, tall * 0.78), (tall * 0.04, tall * 0.03, tall * 0.94), "oxblood")
    u = np.linspace(-1, 1, 25)
    for z, half, h, d, mat in ((0.965, 1.50, 0.055, 0.080, "oxblood"), (1.020, 1.62, 0.050, 0.115, "black_stone")):
        sweep(g, np.c_[u * w * half, 0 * u, tall * (z + 0.055 * np.abs(u) ** 2.6)], tall * d, tall * h, mat, 12, 7.0)
    put(g, "torii").matrix_world = Matrix.Translation(at) @ Matrix.Rotation(yaw, 4, "Z")


def sky(scene):
    n = air.Sky("dusk over the bay")
    photo = n.new("ShaderNodeTexEnvironment", interpolation="Cubic")
    photo.image = bpy.data.images.load(str(LIBRARY / "sky/qwantani_dusk_2_puresky_4k.hdr"), check_existing=True)
    turn = n.new("ShaderNodeVectorRotate", rotation_type="Z_AXIS")
    n.put(turn.inputs["Vector"], n.pos)
    turn.inputs["Angle"].default_value = SKY_TURN
    n.put(photo.inputs[0], turn.outputs[0])
    dusk = n.vec("MULTIPLY", photo.outputs[0], DUSK)
    c, r, u, v = air.moon(n, dusk, dict(moon=0.30, gain=1.75))
    shape = CACHE / "outline.png"
    if shape.exists():
        at = n.new("ShaderNodeCombineXYZ")
        n.put(at.inputs[0], n.math("ADD", n.math("DIVIDE", u, OUTLINE), 0.5))
        n.put(at.inputs[1], n.math("ADD", n.math("DIVIDE", n.math("SUBTRACT", v, 0.06), OUTLINE * 0.75), 0.5))
        pic = n.new("ShaderNodeTexImage", extension="CLIP", interpolation="Cubic")
        pic.image = bpy.data.images.load(str(shape), check_existing=True)
        n.put(pic.inputs[0], at.outputs[0])
        c = n.mix(pic.outputs["Alpha"], c, n.mix(0.45, dusk, (0.0, 0.0, 0.0)))
    real = n.new("ShaderNodeTexEnvironment", interpolation="Cubic")
    real.image = bpy.data.images.load(str(LIBRARY / "sky/starmap_2020_8k.exr"), check_existing=True)
    n.put(real.inputs[0], turn.outputs[0])
    c = n.vec("ADD", c, n.vec("SCALE", real.outputs[0], scale=n.ramp(r, 1.5, 14.0, 0.0, 0.11)))
    back = n.new("ShaderNodeBackground")
    n.put(back.inputs[0], c)
    out = next(k for k in n.t.nodes if k.type == "OUTPUT_WORLD")
    n.t.links.new(back.outputs[0], out.inputs[0])
    scene.world = n.world


def build(draft=False, view=None):
    rng = np.random.default_rng(12)
    sky(bpy.context.scene)
    air.lamp("moonlight", (1.0, 0.90, 0.68), 2.1, MOON, 0.009)
    sheet("meadow", -90, 90, -12, 150, 0.6, "earth.meadow")
    sheet("headland", -1300, 1400, 700, 2350, 16 if draft else 7, "earth.hill")
    sheet("hills", -5200, 5200, 2300, 7600, 60, "earth.hill")
    g = Geo()
    g.add([(-9000, 60, 0), (9000, 60, 0), (9000, 9000, 0), (-9000, 9000, 0)], [(0, 1, 2, 3)], "earth.bay")
    put(g, "bay")

    x, y = rng.uniform(-24, 24, 9000), rng.uniform(1.6, 46, 9000)
    keep = (np.abs(x) < 1.2 + 0.52 * y) & (y + 0.5 * np.abs(x) > 3.6) & (fbm(x / 5, y / 5, 3, 8) + 0.012 * np.abs(x) > 0.02 + 0.5 * np.exp(-(x / (1 + 0.16 * y)) ** 2))
    x, y = x[keep], y[keep]
    scatter("susuki", [susuki(k) for k in range(6)], np.c_[x, y, height(x, y) - 0.03], rng.uniform(-0.5, 0.5, len(x)),
            rng.uniform(0.7, 1.15, len(x)), rng.integers(0, 6, len(x)))

    x, y = rng.uniform(-1100, 1200, 60000), rng.uniform(900, 2000, 60000)
    z = height(x, y)
    bare = (np.hypot(x - SUMMIT[0], y - SUMMIT[1]) > 26) & ~((np.abs(x - 12) < 17) & (y > 1500) & (y < 1600))   # a view of the gate
    keep = (z > 4) & bare & (fbm(x / 90, y / 90, 4, 31) > -0.42)
    x, y, z = x[keep], y[keep], z[keep]
    # The few pines on the summit are placed by hand: they frame the moon from the watcher's side.
    hand = [(-34, 1590, 1.15), (-43, 1597, 0.9), (-27, 1604, 0.62), (39, 1592, 0.95), (50, 1600, 1.25), (58, 1590, 0.8), (-54, 1601, 1.2), (66, 1603, 1.05)]
    hx, hy, hs = np.array(hand).T
    px, py, ps = np.r_[x, hx], np.r_[y, hy], np.r_[rng.uniform(0.7, 1.2, len(x)), hs]
    models = [trees.tree(f"blackpine_{k}") for k in "abc"]
    scatter("pines", models, np.c_[px, py, height(px, py) - 0.3], rng.uniform(0, 6.3, len(px)), ps, rng.integers(0, 3, len(px)))
    torii((14.0, 1588.0, float(height(14.0, 1588.0)) - 0.2), 8.5, 0.12)

    g = Geo()                                             # a fishing village at the water's edge
    for _ in range(90):
        vx = rng.normal(-300, 190)
        row = np.arange(720, 1700, 4.0)
        land = row[np.argmax(height(np.full(len(row), vx), row) > 3.0)] + rng.gamma(1.6, 38)
        vz = float(height(vx, land))
        g.box((vx - 0.7, land - 6.3, vz + 3.0), (vx + 0.7, land - 6, vz + 4.0), "earth.lamp")
    put(g, "village")


def before(name, view, scene):
    scene.view_settings.view_transform, scene.view_settings.look = "AgX", "AgX - Medium High Contrast"
    air.place_moon(scene, MOON, MOON_RADIUS)
