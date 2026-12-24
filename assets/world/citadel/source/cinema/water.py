"""The sea, the river's fall into the harbour, and the thin double fall by the sea gate.

Everything moves with the frame number inside the shaders, so any frame can be rendered on its own.
"""
import math

import bpy
import numpy as np

import core
import materials
import terrain
from core import fbm, noise, smooth

FPS = 24.0


def _clock(n, speed=1.0):
    """Seconds since frame 0, times `speed`, as a shader value."""
    v = n.new("ShaderNodeValue")
    d = v.outputs[0].driver_add("default_value").driver
    d.type, d.expression = "SCRIPTED", f"frame*{speed / FPS:.6f}"
    return v.outputs[0]


def _drift(n, dx, dy, vec=None):
    """World position sliding at (dx, dy) metres a second."""
    c = n.new("ShaderNodeCombineXYZ")
    n.put(c.inputs[0], _clock(n, -dx))
    n.put(c.inputs[1], _clock(n, -dy))
    a = n.new("ShaderNodeVectorMath", operation="ADD")
    n.put(a.inputs[0], vec or n.pos)
    n.put(a.inputs[1], c.outputs[0])
    return a.outputs[0]


def _stretch(n, vec, angle, sx, sy):
    """Rotate about z, then scale: long-crested waves."""
    m = n.new("ShaderNodeMapping", vector_type="TEXTURE")
    n.put(m.inputs["Vector"], vec)
    m.inputs["Rotation"].default_value = (0, 0, angle)
    m.inputs["Scale"].default_value = (sx, sy, 1e3)
    return m.outputs[0]


def _noise4(n, vec, scale, detail, rough, speed, warp=0.0):
    t = n.new("ShaderNodeTexNoise", noise_dimensions="4D")
    n.put(t.inputs["Vector"], vec)
    for k, v in (("Scale", scale), ("Detail", detail), ("Roughness", rough), ("Distortion", warp)):
        t.inputs[k].default_value = v
    n.put(t.inputs["W"], _clock(n, speed))
    return t.outputs[0]


# ---- Sea ------------------------------------------------------------------------------------------------------------
def _axis(lo, hi, step, far, grow):
    """Even steps where the shores are, widening towards the horizon."""
    a, s, out = 0.0, step, []
    while a < far:
        s *= grow
        a += s
        out.append(a)
    out = np.array(out)
    return np.concatenate([lo - out[::-1], np.arange(lo, hi + step / 2, step), hi + out])


def sea(draft):
    step = 3.0 if draft else 1.5
    xs, ys = _axis(-450, 560, step, 26000, 1.07), _axis(-410, 505, step, 26000, 1.07)
    X, Y = np.meshgrid(xs, ys)
    depth = -terrain.height(X, Y)
    cave = (X > terrain.CAVE_W) & (X < 163.5) & (np.abs(Y + 38) < 22)
    depth[cave] = -terrain.cave_floor(X[cave], Y[cave])
    line = terrain.waterline()(X, Y)
    line = line + 1.6 * smooth(160, 146, X) * (np.abs(Y + 38) < 24) * (line > 0)                # still water inside the cave
    # The mainland's shore shelves evenly, so its depth gives the distance.
    main = -terrain.mainland()[0](X, Y)
    line = np.minimum(line, np.where(main < 29, (main - 0.6) / 0.35, 200))
    sand = terrain.marks(X, Y)["sand"]
    sand = np.maximum(sand, smooth(24, 10, main) * 0.8)
    sand = np.maximum(sand, 0.75 * smooth(150, 190, X) * smooth(345, 300, X) * smooth(34, 22, np.abs(Y + 36)))      # the lagoon's white bed
    sand = np.maximum(sand, 0.35 * smooth(70, 40, np.hypot(X + 8, Y + 250)))
    churn = np.exp(-(((X - POOL[0]) / 13) ** 2 + ((Y - POOL[1] + 5) / 15) ** 2))
    for (x, y, r) in terrain.EAST_FALLS:
        churn = np.maximum(churn, np.exp(-((X - x - 5) ** 2 + (Y - y) ** 2) / (r * 1.7) ** 2))
    d = np.hypot(X, Y)
    Z = 160 * smooth(7000, 26000, d) * 0                       # flat: the look module blends sea and sky at the horizon
    f = terrain._quads(len(ys), len(xs))
    f = f[line.ravel()[f].max(1) > -2.5]
    used, inv = np.unique(f, return_inverse=True)
    pick = lambda a: a.ravel()[used]
    o = terrain._object("sea", np.stack([pick(X), pick(Y), pick(Z)], -1), inv.reshape(-1, 4), "sea",
                        dict(depth=pick(np.clip(depth, 0, 30)), shore=pick(np.clip(line, -3, 60)), sand=pick(sand), churn=pick(churn)), 4)
    core.collection("terrain").objects.unlink(o)
    core.collection("water").objects.link(o)


def _sea():
    n = materials.Nodes("sea")
    m, add = n.math, lambda a, b, k=1.0: n.math("MULTIPLY_ADD", b, k, a)
    depth, shore, sand, churn = (n.attr(k) for k in ("depth", "shore", "sand", "churn"))
    away = n.new("ShaderNodeCameraData").outputs["View Distance"]
    wide, mid = n.noise(0.011, 4, 0.6), n.noise(0.09, 5, 0.62)
    # Colour from the depth of water over sand or rock.
    d = add(depth, mid, 2.2)
    shoal = n.mix(sand, (0.022, 0.120, 0.118), (0.060, 0.390, 0.375))
    c = n.mix(n.ramp(depth, 0.0, 2.0), n.mix(sand, (0.050, 0.070, 0.050), (0.29, 0.32, 0.245)), shoal)
    weed = m("MULTIPLY", n.ramp(n.noise(0.055, 5, 0.65, warp=0.8), 0.52, 0.66), n.ramp(depth, 1.2, 3.5))
    c = n.mix(m("MULTIPLY", weed, 0.55), c, (0.012, 0.090, 0.095))
    c = n.mix(n.ramp(d, 3.0, 13.0), c, (0.009, 0.115, 0.160))
    c = n.mix(n.ramp(d, 9.0, 28.0), c, n.mix(wide, (0.0035, 0.026, 0.064), (0.005, 0.044, 0.088)))
    # Waves: swell from the south-west, chop across it, ripples close to the camera.
    swell = _noise4(n, _stretch(n, _drift(n, 3.2, 2.4), 0.65, 13, 44), 1.0, 2, 0.4, 0.06)
    chop = _noise4(n, _stretch(n, _drift(n, 1.6, 1.9), 0.95, 3.2, 8.5), 1.0, 4, 0.55, 0.22)
    ripple = _noise4(n, _drift(n, 0.5, 0.7), 1.1, 4, 0.62, 0.5, 0.4)
    gust = n.ramp(n.noise(0.006, 4, 0.6, _drift(n, 5, 3)), 0.36, 0.64, 0.55, 1.15)
    calm = n.ramp(shore, 0, 40, 0.55, 1.0)                     # the lee of the rocks is quieter
    power = m("MULTIPLY", gust, calm)
    fade = n.ramp(away, 60, 420, 1, 0)
    h = m("MULTIPLY", swell, 1.5)
    h = add(h, chop, 0.52)
    h = add(h, m("MULTIPLY", ripple, fade), 0.12)
    # Foam. Lace is what is left between bubbles: a net of cells torn by noise.
    warp = n.new("ShaderNodeVectorMath", operation="ADD")
    n.put(warp.inputs[0], _drift(n, 0.25, 0.2))
    w = n.new("ShaderNodeTexNoise")
    n.put(w.inputs["Vector"], n.pos)
    w.inputs["Scale"].default_value = 0.45
    w.inputs["Detail"].default_value = 5
    k = n.new("ShaderNodeVectorMath", operation="SCALE")
    n.put(k.inputs[0], w.outputs["Color"])
    k.inputs["Scale"].default_value = 3.2
    n.put(warp.inputs[1], k.outputs[0])
    nets = []
    for s, lo, hi in ((0.50, 0.0, 0.13), (1.6, 0.0, 0.22)):
        v = n.new("ShaderNodeTexVoronoi", feature="DISTANCE_TO_EDGE")
        n.put(v.inputs["Vector"], warp.outputs[0])
        v.inputs["Scale"].default_value = s
        nets.append(n.ramp(v.outputs["Distance"], lo, hi, 1, 0))
    lace = m("MAXIMUM", nets[0], m("MULTIPLY", nets[1], 0.8))
    torn = _noise4(n, n.pos, 0.35, 5, 0.65, 0.10)
    # Each stretch of shore breathes in its own time.
    phase = add(m("MULTIPLY", n.noise(0.035, 2), 14.0), _clock(n, 0.8))
    breath = m("SINE", phase)
    surge = n.ramp(n.noise(0.017, 3, 0.6), 0.40, 0.66)          # some stretches lie open to the swell, others are quiet
    reach = add(add(add(-1.3, breath, 0.5), torn, 3.0), surge, 2.2)
    edge = m("SUBTRACT", shore, reach)
    lap = n.ramp(edge, -1.0, 0.5, 1, 0)
    wash = m("MULTIPLY", m("MULTIPLY", n.ramp(edge, -0.5, 4.0, 1, 0), add(0.35, surge, 0.65)), m("MULTIPLY", add(m("MULTIPLY", lace, 0.9), torn, 0.15), n.ramp(torn, 0.36, 0.56)))
    # Breakers roll in over the sand in curved lines.
    roll = m("FRACT", add(add(m("MULTIPLY", shore, 1 / 10.5), _clock(n, 0.11)), n.noise(0.022, 3), 2.2))
    crest = m("MULTIPLY", n.ramp(roll, 0.0, 0.10), n.ramp(roll, 0.12, 0.36, 1, 0))
    surf = m("MULTIPLY", m("MULTIPLY", crest, n.ramp(shore, 10, 26, 1, 0)), m("MULTIPLY", n.ramp(sand, 0.25, 0.6), n.ramp(depth, 1.4, 3.4, 1, 0)))
    surf = m("MULTIPLY", surf, add(add(0.10, lace, 0.6), n.ramp(torn, 0.42, 0.60), 0.6))
    # Rare whitecaps where the gusts are.
    caps = m("MULTIPLY", n.ramp(_noise4(n, _stretch(n, _drift(n, 1.6, 1.9), 0.95, 1.4, 4.5), 1.0, 3, 0.6, 0.12), 0.71, 0.76), m("MULTIPLY", n.ramp(gust, 0.8, 1.1), n.ramp(shore, 25, 55)))
    boil = n.ramp(add(m("MULTIPLY", churn, 1.25), _noise4(n, _drift(n, 0.3, -1.2), 0.9, 5, 0.7, 0.9), 0.9), 0.72, 1.05)
    boil = m("MULTIPLY", boil, n.ramp(churn, 0.05, 0.25))
    foam = m("MAXIMUM", m("MAXIMUM", m("MULTIPLY", lap, n.ramp(_noise4(n, n.pos, 1.7, 4, 0.7, 0.3), 0.32, 0.52, 0.25, 0.95)), m("MULTIPLY", wash, 0.75)), m("MAXIMUM", m("MAXIMUM", surf, m("MULTIPLY", caps, 0.7)), boil), clamp=True)
    c = n.mix(m("MULTIPLY", churn, 0.6), c, (0.10, 0.36, 0.38))
    c = n.mix(foam, c, (0.74, 0.78, 0.78))
    h = add(h, foam, 0.10)
    far = n.ramp(away, 150, 3500)
    rough = add(add(0.055, far, 0.17), foam, 0.5)
    b = n.new("ShaderNodeBump")
    b.inputs["Distance"].default_value = 1.0
    n.put(b.inputs["Strength"], m("MULTIPLY", power, n.ramp(away, 300, 6000, 0.55, 0.25)))
    n.put(b.inputs["Height"], h)
    return n.done(c, rough, b.outputs[0], ior=1.333, specular_ior_level=m("MULTIPLY_ADD", foam, -0.45, 0.5))   # foam must not mirror the sun


# ---- Falls ------------------------------------------------------------------------------------------------------------
LIP, POOL = core.FALL["lip"], core.FALL["pool"]


def _curtain(geo, part, lip, foot, toward, width, seed, off, rows=110, cols=44, spread=1.35):
    """One sheet of falling water: it leaves the lip with a little speed and is thrown out by every ledge it meets.

    `toward` is the horizontal unit vector away from the cliff. Returns the points hit at the bottom.
    """
    rng = np.random.default_rng(seed)
    (lx, ly, lz), (tx, ty) = lip, toward
    ax, ay = -ty, tx                                             # across the fall
    s, t = np.linspace(-1, 1, cols), np.linspace(0, 1, rows)
    drop = (lz - foot) * t ** 1.15
    P, wet = np.zeros((rows, cols, 3)), np.zeros((rows, cols))
    for i, q in enumerate(s):
        reach = 0.0
        for j in range(rows):
            half = width / 2 * (1 + (spread - 1) * t[j])
            cx, cy = lx + ax * q * half, ly + ay * q * half
            z = lz - drop[j]
            free = 1.5 * math.sqrt(max(drop[j], 0) * 0.42) + 0.25
            got = terrain.hit((cx + tx * 30, cy + ty * 30, z), (-tx, -ty, 0), 45, (part,))
            rock = 30 - math.hypot(got[0][0] - cx - tx * 30, got[0][1] - cy - ty * 30) if got else -5.0
            reach = max(reach + 0.012, min(rock + 0.35, 17.0), min(free, reach + 0.5))
            P[j, i] = cx + tx * (reach + off), cy + ty * (reach + off), z
            wet[j, i] = rock + 0.12 + off
    # Water has no corners: smooth down the fall and across it.
    for _ in range(14):
        P[1:-1, :, :2] = (P[:-2, :, :2] + 2 * P[1:-1, :, :2] + P[2:, :, :2]) / 4
        P[:, 1:-1, :2] = (P[:, :-2, :2] + 2 * P[:, 1:-1, :2] + P[:, 2:, :2]) / 4
    # The smoothing may not push the water back into the rock.
    start = np.stack([lx + ax * s * width / 2 * (1 + (spread - 1) * t[:, None]), ly + ay * s * width / 2 * (1 + (spread - 1) * t[:, None])], -1)
    out = (P[..., :2] - start) @ np.array([tx, ty])
    P[..., :2] += (np.maximum(np.minimum(wet, 17.5) - out, 0)[..., None] * np.array([tx, ty]))
    P[..., :2] += (np.array([tx, ty]) * (0.35 * fbm(s[None] * 5 + seed, t[:, None] * 4, 3, seed) * (0.3 + t[:, None]))[..., None])
    geo.append((P, np.broadcast_to(s * width / 2, (rows, cols)), np.broadcast_to((np.sqrt(np.maximum(drop, 0)) * 3.0)[:, None], (rows, cols)),
                np.broadcast_to(t[:, None], (rows, cols)), rng.uniform(0, 50)))
    return P[-1]


def _curtains(name, sheets, mat):
    v, f, a, k = [], [], {q: [] for q in ("across", "along", "fallen", "seed", "rim")}, 0
    for P, u, s, t, seed in sheets:
        r, c = P.shape[:2]
        v.append(P.reshape(-1, 3))
        f.append(terrain._quads(r, c) + k)
        for key, val in zip(("across", "along", "fallen", "seed"), (u, s, t, np.full((r, c), seed))):
            a[key].append(np.asarray(val).ravel())
        a["rim"].append(np.broadcast_to(1 - np.abs(np.linspace(-1, 1, c)), (r, c)).ravel())
        k += r * c
    o = terrain._object(name, np.concatenate(v), np.concatenate(f), mat, {q: np.concatenate(w) for q, w in a.items()}, 4)
    core.collection("terrain").objects.unlink(o)
    core.collection("water").objects.link(o)


def _fallwater():
    """Streaks that race down the sheet; it frays at the edges and turns to spray near the bottom."""
    n = materials.Nodes("fallwater")
    m = n.math
    u, s, t, seed = (n.attr(k) for k in ("across", "along", "fallen", "seed"))
    v = m("SUBTRACT", s, _clock(n, 7.0))
    p = n.new("ShaderNodeCombineXYZ")
    n.put(p.inputs[0], m("ADD", u, m("MULTIPLY", seed, 9.7)))
    n.put(p.inputs[1], v)
    n.put(p.inputs[2], seed)
    ropes = n.noise(1.0, 4, 0.60, n.scaled(0.85, 0.10, 1, p.outputs[0]), 0.35)
    threads = n.noise(1.0, 6, 0.72, n.scaled(4.6, 0.42, 1, p.outputs[0]), 0.25)
    spume = n.noise(1.0, 5, 0.72, n.scaled(1.5, 0.75, 1, p.outputs[0]), 0.5)      # clots of white that tumble in the lower half
    gaps = n.noise(1.0, 3, 0.5, n.scaled(0.28, 0.03, 1, p.outputs[0]))
    q = m("ADD", m("MULTIPLY", ropes, 0.42), m("ADD", m("MULTIPLY", threads, 0.30), m("MULTIPLY", gaps, 0.30)))
    q = m("ADD", q, m("MULTIPLY", m("MULTIPLY", m("SUBTRACT", spume, 0.42), t), 0.75))
    rim = n.attr("rim")                                          # 0 at the edges of the sheet, 1 inside
    body = n.ramp(q, 0.42, 0.62)
    a = m("MULTIPLY", m("MAXIMUM", body, n.ramp(t, 0.0, 0.10, 0.75, 0.0)), n.ramp(m("ADD", rim, m("MULTIPLY", threads, -0.35)), 0.0, 0.32))
    c = n.mix(n.ramp(m("ADD", m("MULTIPLY", threads, 0.6), m("MULTIPLY", spume, 0.4)), 0.36, 0.56), (0.50, 0.63, 0.67), (0.94, 0.96, 0.97))
    c = n.mix(n.ramp(t, 0.0, 0.16, 0.7, 0.0), c, (0.13, 0.30, 0.32))
    return n.done(c, 0.35, n.bump(threads, 0.25, 0.8), alpha=m("MULTIPLY", a, 0.94))


def _mist():
    """Soft puffs that need no turning to the camera: opaque where the ball is seen face on, nothing at its rim."""
    n = materials.Nodes("mist")
    m = n.math
    g = n.new("ShaderNodeNewGeometry")
    dot = n.new("ShaderNodeVectorMath", operation="DOT_PRODUCT")
    n.put(dot.inputs[0], g.outputs["Normal"])
    n.put(dot.inputs[1], g.outputs["Incoming"])
    face = m("POWER", m("MAXIMUM", dot.outputs["Value"], 0.0), 2.6)
    puff = _noise4(n, _drift(n, 0.5, 0.35), 0.16, 5, 0.6, 0.10)
    a = m("MULTIPLY", face, n.ramp(puff, 0.34, 0.64, 0.03, 0.30))
    a = m("MULTIPLY", a, m("SUBTRACT", 1.0, g.outputs["Backfacing"]))
    # Lit from every side, as fog is.
    n.t.nodes.remove(n.bsdf)
    d, tr, mix, glow, both = (n.new(f"ShaderNode{q}") for q in ("BsdfDiffuse", "BsdfTransparent", "MixShader", "Emission", "AddShader"))
    d.inputs[0].default_value = (0.70, 0.72, 0.74, 1)
    glow.inputs[0].default_value, glow.inputs[1].default_value = (0.62, 0.72, 0.84, 1), 0.42      # light scattered inside the cloud
    n.mat.cycles.emission_sampling = "NONE"
    n.t.links.new(d.outputs[0], both.inputs[0])
    n.t.links.new(glow.outputs[0], both.inputs[1])
    n.put(mix.inputs[0], a)
    n.t.links.new(tr.outputs[0], mix.inputs[1])
    n.t.links.new(both.outputs[0], mix.inputs[2])
    n.t.links.new(mix.outputs[0], n.t.nodes["Material Output"].inputs["Surface"])
    return n.mat


def _puffs(name, centres, seed):
    """Balls of mist; centres are x, y, z, radius."""
    import bmesh
    bm = bmesh.new()
    bmesh.ops.create_icosphere(bm, subdivisions=3, radius=1.0)
    me = bpy.data.meshes.new("puff")
    bm.to_mesh(me)
    bm.free()
    me.polygons.foreach_set("use_smooth", np.ones(len(me.polygons), bool))
    me.materials.append(materials.get("mist"))
    c = np.asarray(centres, float)
    rng = np.random.default_rng(seed)
    size = c[:, 3:4] * np.c_[rng.uniform(0.9, 1.3, len(c)), rng.uniform(0.9, 1.3, len(c)), rng.uniform(0.55, 0.85, len(c))]
    o = terrain.scatter(name, me, c[:, :3], rng.uniform(0, 6.28, len(c)), size, coll="water")
    o.visible_shadow = False


def falls(draft):
    rng = np.random.default_rng(12)
    rows, cols = (50, 22) if draft else (120, 46)
    lx, ly, _ = LIP
    d = np.array([POOL[0] - lx, POOL[1] - ly])
    d = d / np.hypot(*d)
    sheets, feet = [], []
    top = (lx, ly + 2.5, 45.6)
    for k, (w, off, shift) in enumerate(((13.0, 0.0, 0.0), (11.0, 0.7, 0.8), (7.0, 1.3, -2.4), (5.0, 1.7, 3.2), (6.0, 0.3, -9.0), (4.5, 0.3, 8.6))):
        feet.append(_curtain(sheets, terrain.CRAG, (top[0] + shift, top[1], top[2] - 3.5 * (k > 3)), -0.6, d, w, 20 + k, off, rows, cols, 1.85))
    _curtains("great_fall", sheets, "fallwater")
    c = np.concatenate(feet)
    puffs = []
    for _ in range(84):
        q = c[rng.integers(len(c))]
        r = rng.uniform(2.5, 7.5)
        out = rng.uniform(-1, 9)
        puffs.append((q[0] + d[0] * out + rng.normal(0, 4), q[1] + d[1] * out, rng.uniform(0.2, 1) ** 2 * 11 + 0.8, r))
    # Two thin falls side by side, from a crack in the east cliff.
    thin = []
    for k, (x, y, w) in enumerate(terrain.EAST_FALLS):
        h = 42.0 - 5 * k
        for j in range(2):
            foot = _curtain(thin, terrain.GATE, (164.6, y, h), -0.4, (1.0, 0.0), w * (1 - 0.35 * j), 40 + 5 * k + j, 0.45 * j, rows, cols // 2, 1.7)
        q = foot.mean(0)
        for _ in range(9):
            puffs.append((q[0] + rng.uniform(-1, 4), q[1] + rng.normal(0, 2), rng.uniform(0.5, 6), rng.uniform(1.4, 3.6)))
    _curtains("east_falls", thin, "fallwater")
    _puffs("mist", puffs, 3)


def build(draft=False):
    sea(draft)
    falls(draft)


materials.MAKERS.setdefault("sea", _sea)
materials.MAKERS.setdefault("fallwater", _fallwater)
materials.MAKERS.setdefault("mist", _mist)
