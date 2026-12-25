"""The golden palace: violet boulder mound with stair and door, red colonnade, eight concave roofs on tapering planked
shafts, dormer gables, the four horn blades with their S-scroll brackets, ring roof, lantern, crescent and needle.

Local frame: the palace axis is the origin, x east, y north. Only the south side is modelled; it is instanced four times,
the gables twice. Numbers are SPEC.md section 2. The two paintings disagree about storey heights and the brackets, so
LEVELS, as_front() and as_far() redraw the same parts for each. boulders() scatters matching violet rocks for other modules.
"""
import inspect
import math
import time
import zipfile

import bpy
import numpy as np
from mathutils import Matrix, Vector

import kit
import plan
import sdf
from kit import Nodes, bezier, material, mesh_from, object_from, scatter, smooth
from paint import crease, edges, grey, scan

F = np.float32
R2 = math.sqrt(2)
SIDES = [Matrix.Rotation(k * math.pi / 2, 4, "Z") for k in range(4)]


# ---- Materials ------------------------------------------------------------------------------------------------
def old_gold(name, bright, dull, deep, rough, metal, streak=(2.2, 2.2, 0.5), hollow=0.5, bump=0.012, dark=0.85, rim=0.0, wrap=0.90, strokes=False,
        worn=0.4, bordered=False):
    """Worn gold leaf over timber or tile, in three values like the paint: bright, dull, and brown where the leaf has gone.

    The mesh attribute `tone` (0 bright .. 1 brown) sets single tiles and boards; `strokes` draws the wear as long brush
    marks down each batten, along the attributes `rib` and `down`; `bordered` metal shines only where it is bright. `rim` is how much an edge glows when
    the moon stands behind the tower: a disc 40 degrees wide wraps light round every arris, more on the outer sides.
    before() turns it on through the node named "backlight".
    """
    n = Nodes(name)
    broad, fine = n.noise(0.10, 4, 0.6, warp=0.6), n.noise(1.0, 5, 0.62, n.scaled(*streak))
    v = n.math("ADD", n.math("MULTIPLY", n.attr("tone"), 0.62), n.math("ADD", n.math("MULTIPLY", broad, 0.26), n.math("MULTIPLY", fine, 0.24)))
    if strokes:
        q = n.new("ShaderNodeCombineXYZ")
        n.put(q.inputs[0], n.attr("rib")), n.put(q.inputs[1], n.attr("down"))
        long_, short = n.noise(1.0, 3, 0.55, n.scaled(1.0, 0.06, 1.0, q.outputs[0])), n.noise(1.0, 3, 0.6, n.scaled(3.2, 0.16, 1.0, q.outputs[0]))
        mark = n.ramp(n.math("ADD", n.math("MULTIPLY", long_, 0.60), n.math("MULTIPLY", short, 0.40)), 0.36, 0.64)
        v = n.math("ADD", n.math("MULTIPLY", v, 0.74), n.math("MULTIPLY", mark, 0.22))
    c = n.mix(n.ramp(v, 0.20, 0.50), bright, dull)
    c = n.mix(n.ramp(v, 0.46, 0.80, 0.0, 0.85), c, deep)
    rubbed = n.ramp(n.noise(3.2, 7, 0.72, n.scaled(1.0, 1.0, 0.45), 0.4), 0.50, 0.68)              # hand-sized patches where the leaf is thin
    c = n.mix(n.math("MULTIPLY", rubbed, 0.42), c, tuple(0.45 * q for q in dull))
    c = n.mix(n.ramp(crease(n, hollow), 0.35, 0.95, dark, 0.0), c, deep)
    c = n.mix(n.math("MULTIPLY", edges(n), worn), c, tuple(min(q * 1.4, 0.98) for q in bright))
    g = n.new("ShaderNodeNewGeometry")
    side, at, dot = n.new("ShaderNodeSeparateXYZ"), n.new("ShaderNodeSeparateXYZ"), n.new("ShaderNodeVectorMath", operation="DOT_PRODUCT")
    n.put(side.inputs[0], g.outputs["Normal"]), n.put(at.inputs[0], g.outputs["Position"])
    c = n.mix(n.ramp(side.outputs["X"], 0.15, 0.70, 0.0, 0.55), c, tuple(1.5 * q for q in deep))   # the lee side is painted brown, not green with sky
    power = n.new("ShaderNodeValue", name="backlight")
    power.outputs[0].default_value = 0.0
    c = n.mix(power.outputs[0], c, n.mix(1.0, c, (0.50, 0.66, 0.98), "MULTIPLY"))   # against the moon the eye stops down and the gold greys
    if rim:
        n.put(dot.inputs[0], g.outputs["Normal"]), n.put(dot.inputs[1], g.outputs["Incoming"])
        turned = n.ramp(n.math("ABSOLUTE", dot.outputs["Value"]), wrap - 0.24, wrap, 1.0, 0.0)
        outer = n.math("MULTIPLY", side.outputs["X"], n.ramp(at.outputs["X"], -2.0, 2.0, -1.0, 1.0))
        if bordered:
            outer = n.math("MAXIMUM", outer, n.math("MULTIPLY", outer, -0.8))
        outer = n.math("MULTIPLY", outer, 0.75)
        lit = n.ramp(n.math("ADD", outer, n.math("ADD", n.math("MULTIPLY", side.outputs["Z"], 0.60), 3 * max(wrap - 1, 0))), 0.18, 0.62)
        far = n.ramp(at.outputs["Y"], plan.PALACE[1], plan.PALACE[1] + 14)
        lit = n.math("ADD", n.math("MULTIPLY", lit, n.math("SUBTRACT", 1.0, n.math("MULTIPLY", far, 0.88))),
                n.math("MULTIPLY", far, 0.10))   # the rear pair stands dim in the haze
        if bordered:
            lit = n.math("MULTIPLY", lit, n.ramp(n.attr("tone"), 0.05, 0.36, 1.0, 0.0))
        if strokes:
            lit = n.math("MULTIPLY", lit, n.ramp(mark, 0.85, 0.05, 0.25, 1.5))                 # on the tiles, most on the bare streaks
        n.bsdf.inputs["Emission Color"].default_value = (0.64, 0.46, 0.17, 1)
        n.put(n.bsdf.inputs["Emission Strength"], n.math("MULTIPLY", n.math("MULTIPLY", turned, lit), n.math("MULTIPLY", power.outputs[0], rim)))
    n.bsdf.inputs["Specular Tint"].default_value = (1.0, 0.66, 0.26, 1)       # so the green sky does not turn the gold olive
    r = n.math("ADD", rough - 0.08, n.math("ADD", n.math("MULTIPLY", fine, 0.20),
            n.math("ADD", n.math("MULTIPLY", n.attr("tone"), 0.10), n.math("MULTIPLY", rubbed, 0.16))))
    return n.done(c, r, n.bump(fine, bump), metal)


LEAF, OCHRE, UMBER = (0.99, 0.75, 0.260), (0.56, 0.345, 0.070), (0.075, 0.034, 0.007)
material("palace.tile")(lambda: old_gold("palace.tile", LEAF, OCHRE, UMBER, 0.38, 0.50, hollow=0.45, rim=0.10, strokes=True, worn=0.0))
material("palace.gap")(lambda: old_gold("palace.gap", (0.024, 0.013, 0.005), (0.014, 0.008, 0.003), (0.004, 0.003, 0.001), 0.8, 0.0))
material("palace.plank")(lambda: old_gold("palace.plank", (0.97, 0.64, 0.170), (0.56, 0.330, 0.062), UMBER, 0.36, 0.45, (1.6, 1.6, 0.10), 0.35, worn=0.15))
material("palace.sheet")(lambda: old_gold("palace.sheet", (0.96, 0.74, 0.250), (0.50, 0.335, 0.070), (0.16, 0.090, 0.016), 0.36, 0.45,
        (0.5, 0.5, 0.18), 0.9, 0.006, rim=1.7, worn=0.6, bordered=True))
TRIM = (0.98, 0.70, 0.225), (0.70, 0.46, 0.110), UMBER, 0.32, 0.40, (1.2, 1.2, 1.2), 0.6, 0.006, 0.6
material("palace.trim")(lambda: old_gold("palace.trim", *TRIM, 1.5, 0.99))                    # ridges and ribs: the moon draws their outline
material("palace.rail")(lambda: old_gold("palace.rail", *TRIM, 0.10, 0.99))                    # beams and eave caps: it does not
material("palace.leaf")(lambda: old_gold("palace.leaf", *TRIM, 1.5, 1.6))                     # finials: they shine all over
material("palace.under")(lambda: old_gold("palace.under", (0.20, 0.110, 0.035), (0.11, 0.050, 0.022), (0.016, 0.009, 0.005), 0.55, 0.35, hollow=0.8))
material("palace.band")(lambda: old_gold("palace.band", (0.27, 0.145, 0.042), (0.13, 0.056, 0.021), (0.020, 0.009, 0.005), 0.45, 0.45, hollow=0.8))
material("palace.post")(lambda: old_gold("palace.post", (0.68, 0.085, 0.036), (0.50, 0.055, 0.026), (0.09, 0.012, 0.008), 0.42, 0.0, (1.4, 1.4, 0.2)))
material("palace.tread")(lambda: old_gold("palace.tread", (0.50, 0.52, 0.38), (0.24, 0.26, 0.19), (0.045, 0.055, 0.050), 0.78, 0.0, (1.5, 1.5, 1.5), 0.4))
material("palace.beam")(lambda: old_gold("palace.beam", (0.15, 0.20, 0.25), (0.055, 0.080, 0.110), (0.020, 0.027, 0.040), 0.55, 0.0, (0.8, 0.8, 0.8), 0.5))


@material("violet_rock")
def violet_rock():
    """Violet stone as painted: every struck face has one of three flat values, lilac where it looks up, black in the clefts.

    The mesh attribute `tone` numbers the faces. At night (node "backlight", set by before()) the violet cools to slate and
    the tops catch a little moon.
    """
    n = Nodes("violet_rock")
    m = n.math
    n.bsdf.inputs["Specular IOR Level"].default_value = 0.15
    photo, _, tall = scan(n, "dark_rock", 7.0)
    photo, tall = grey(n, photo), grey(n, tall)
    stain, fine = n.noise(0.13, 3, 0.55, warp=0.5), n.noise(1.0, 5, 0.6, n.scaled(1.9, 1.9, 0.45))   # stained down the cleavage
    value = m("ADD", m("ADD", m("MULTIPLY", n.attr("tone"), 0.60), m("MULTIPLY", n.up(), 0.34)), m("ADD", m("MULTIPLY", stain, 0.30), m("MULTIPLY", fine, 0.22)))
    c = n.mix(n.ramp(value, 0.50, 0.58), (0.036, 0.048, 0.140), (0.080, 0.100, 0.325))
    c = n.mix(n.ramp(value, 0.72, 0.80), c, (0.185, 0.215, 0.510))
    c = n.mix(n.ramp(value, 0.90, 0.98, 0.0, 0.8), c, (0.300, 0.325, 0.610))
    c = n.mix(0.40, c, n.mix(1.0, c, n.mix(n.ramp(photo, 0.02, 0.24), (0.35, 0.35, 0.42), (1.75, 1.75, 1.70)), "MULTIPLY"))   # grain of real stone
    c = n.mix(n.ramp(crease(n, 3.0), 0.20, 0.80, 0.92, 0.0), c, (0.010, 0.013, 0.036))
    east = n.new("ShaderNodeSeparateXYZ")
    n.put(east.inputs[0], n.new("ShaderNodeNewGeometry").outputs["Normal"])
    c = n.mix(n.ramp(east.outputs["X"], -0.05, 0.60, 0.0, 0.72), c, (0.018, 0.024, 0.060))      # the lee side is painted almost black
    night = n.new("ShaderNodeValue", name="backlight")
    night.outputs[0].default_value = 0.0
    c = n.mix(m("MULTIPLY", night.outputs[0], 0.75), c, n.mix(1.0, c, (3.4, 3.4, 1.10), "MULTIPLY"))
    n.bsdf.inputs["Emission Color"].default_value = (0.050, 0.075, 0.105, 1)
    n.put(n.bsdf.inputs["Emission Strength"], m("MULTIPLY", night.outputs[0], m("MULTIPLY", n.ramp(n.up(), -0.10, 0.75), n.ramp(value, 0.60, 0.95, 0.05, 0.75))))
    return n.done(c, 0.88, n.bump(m("ADD", tall, m("MULTIPLY", fine, 0.6)), 0.12))


def cached(*args):
    """sdf.cached, patient with a file that another build is still writing."""
    for _ in range(60):
        try:
            return sdf.cached(*args)
        except (EOFError, OSError, ValueError, zipfile.BadZipFile):
            time.sleep(1)
    return sdf.cached(*args)


# ---- Fast quad mesh collector -----------------------------------------------------------------------------------
class Bag:
    """Quads by the array. A patch's rows run down or outwards and its columns to the right, seen from outside."""

    def __init__(self):
        self.p, self.q, self.s, self.k, self.t, self.g, self.mats, self.n = [], [], [], [], [], [], [], 0

    def add(self, p, q, mat, soft=True, tone=0.5, mirror=False, grain=0.0):
        p, q = np.asarray(p, float).reshape(-1, 3), np.asarray(q, np.int64).reshape(-1, 4)
        if mat not in self.mats:
            self.mats.append(mat)
        self.p.append(p)
        self.q.append(q + self.n)
        self.s.append(np.full(len(q), soft))
        self.k.append(np.full(len(q), self.mats.index(mat)))
        self.t.append(np.broadcast_to(np.asarray(tone, float).reshape(-1), len(p)))
        self.g.append(np.broadcast_to(np.asarray(grain, float).reshape(-1, 2) if np.ndim(grain) else np.zeros((1, 2)), (len(p), 2)))
        self.n += len(p)
        if mirror:
            self.add(p * (-1, 1, 1), q[:, ::-1], mat, soft, tone)
        return self

    def grid(self, p, mat, soft=True, tone=0.5, wrap=False, mirror=False, grain=0.0):
        """p has shape (..., rows, columns, 3); leading axes are separate patches; tone may be one value a patch or a point;
        grain (..., 2) gives each point its batten and the metres down it."""
        p = np.asarray(p, float)
        r, c = p.shape[-3:-1]
        m = int(np.prod(p.shape[:-3], dtype=int))
        i, j = np.meshgrid(np.arange(r - 1), np.arange(c if wrap else c - 1), indexing="ij")
        i, j = i.ravel(), j.ravel()
        k = (j + 1) % c
        f = np.stack([i * c + j, (i + 1) * c + j, (i + 1) * c + k, i * c + k], 1)
        f = (f[None] + (np.arange(m) * r * c)[:, None, None]).reshape(-1, 4)
        if np.ndim(tone) and np.shape(tone) != p.shape[:-1]:
            tone = np.repeat(np.broadcast_to(tone, p.shape[:-3]).reshape(-1), r * c)
        return self.add(p, f, mat, soft, tone, mirror, grain)

    def boxes(self, at, half, mat, turn=None, bevel=0.12, tone=None, mirror=False):
        """Bars with chamfered long edges, long axis = local z. at (n, 3), half (n, 3) or one, turn (3, 3) or (n, 3, 3)."""
        at = np.asarray(at, float).reshape(-1, 3)
        half = np.broadcast_to(np.asarray(half, float), at.shape)
        b = np.minimum(half[:, 0], half[:, 1]) * bevel * 2
        x, y = half[:, 0], half[:, 1]
        ring = np.stack([np.stack(q, -1) for q in ((x, b - y), (x, y - b), (x - b, y), (b - x, y), (-x, y - b), (-x, b - y), (b - x, -y), (x - b, -y))], 1)
        p = np.stack([np.concatenate([ring, np.broadcast_to((s * half[:, 2])[:, None, None], (len(at), 8, 1))], -1) for s in (-1, 1)], 1)
        if turn is not None:
            p = np.einsum("...ij,...kj->...ki", np.broadcast_to(turn, (len(at), 3, 3))[:, None], p)
        p = p + at[:, None, None]
        f = [(k, (k + 1) % 8, 8 + (k + 1) % 8, 8 + k) for k in range(8)]
        cap = [(0, 1, 2, 7), (7, 2, 3, 6), (6, 3, 4, 5)]
        f += [tuple(q[::-1]) for q in cap] + [tuple(8 + i for i in q) for q in cap]
        f = (np.array(f)[None] + (np.arange(len(at)) * 16)[:, None, None])
        tone = np.repeat(np.random.default_rng(len(at)).random(len(at)) if tone is None else np.broadcast_to(tone, len(at)), 16)
        return self.add(p, f, mat, False, tone, mirror)

    def bar(self, path, width, height, mat, segs=10, power=2.0, up=(0, 0, 1), tone=0.5, mirror=False):
        """Round (power 2) to square (power 8) bar along a path, ends closed."""
        p = np.asarray(path, float)
        w, h = (np.broadcast_to(np.asarray(q, float), len(p)) / 2 for q in (width, height))
        t = np.gradient(p, axis=0)
        t /= np.linalg.norm(t, axis=1, keepdims=True) + 1e-12
        side = np.cross(t, np.broadcast_to(np.asarray(up, float), t.shape))
        side /= np.linalg.norm(side, axis=1, keepdims=True) + 1e-12
        over = np.cross(side, t)
        a = np.arange(segs) * 2 * math.pi / segs + (math.pi / segs if power > 3 else 0)
        c, s = (np.sign(q) * np.abs(q) ** (2 / power) for q in (np.cos(a), np.sin(a)))
        v = p[:, None] + side[:, None] * (c * w[:, None])[..., None] + over[:, None] * (s * h[:, None])[..., None]
        self.grid(v, mat, power < 4, tone, True, mirror)
        for ring, flip in ((v[0], True), (v[-1], False)):
            ring = np.stack([ring, np.broadcast_to(ring.mean(0), ring.shape)])
            self.grid(ring[::-1] if flip else ring, mat, False, tone, True, mirror)
        return self

    def lathe(self, profile, mat, at=(0, 0, 0), segs=16, spin=0.0, soft=True, tone=0.5):
        """(r, z) from bottom to top about a vertical axis; at may be (n, 3) for several."""
        r, z = np.asarray(profile, float).T
        a = np.arange(segs) * 2 * math.pi / segs + spin
        p = np.stack([r[:, None] * np.cos(a), r[:, None] * np.sin(a), np.broadcast_to(z[:, None], (len(r), segs))], -1)
        return self.grid(p + np.asarray(at, float).reshape(-1, 1, 1, 3), mat, soft, tone, True)

    def settle(self, levels):
        """Move storeys up or down to where the painting has them; levels = (z as modelled, z wanted)."""
        self.p = [np.c_[p[:, :2], np.interp(p[:, 2], *levels)] for p in self.p]
        return self

    def turned(self, m):
        """A copy turned by a matrix."""
        b = Bag()
        b.__dict__.update(self.__dict__, p=[p @ np.array(m)[:3, :3].T for p in self.p])
        return b

    def flatten(self, eye):
        """Raise the far half of every storey until its corners hide behind the near ones, as in a drawn elevation.

        eye = (y, z) of the camera in the palace's frame. Painting 2 looks up from far below, yet shows no rear eaves.
        """
        for i, p in enumerate(self.p):
            r = np.interp(p[:, 2], *FLAT)
            lift = (p[:, 2] - eye[1]) / (p[:, 1] - eye[0]) * np.clip(p[:, 1] + r, 0, None) * smooth(43, 47, p[:, 2])
            self.p[i] = np.c_[p[:, :2], p[:, 2] + lift]
        return self

    def mesh(self, name):
        return mesh_from(name, np.concatenate(self.p), np.concatenate(self.q), self.mats, np.concatenate(self.s),
                         np.concatenate(self.k), {"tone": np.concatenate(self.t), **dict(zip(("rib", "down"), np.concatenate(self.g).T))})


def stand(me, root, turns=SIDES):
    """Place a mesh once per turn under the palace's root."""
    for k, m in enumerate(turns):
        o = object_from(me, f"{me.name}.{k}")
        o.parent = root
        o.matrix_local = m


# ---- Roofs --------------------------------------------------------------------------------------------------------
class Roof:
    """One side of a square roof. s runs -1..1 from west to east hip, t 0..1 from the top down to the eave.

    prof = (r, z) half profile, top first. reach = how far the tiled corner swings out and up; tip = (e, z) where the
    hip's horn ends on the diagonal; ribs = battens a side.
    """

    def __init__(self, name, prof, ribs, reach, tip, roll, fascia, wall, course):
        self.name, self.ribs, self.reach, self.tip, self.roll, self.fascia, self.wall, self.course = name, ribs, reach, tip, roll, fascia, wall, course
        c = bezier(prof, 16)
        d = np.r_[0, np.cumsum(np.hypot(*np.diff(c, axis=0).T))]
        self.long, self.d, self.c = d[-1], d / d[-1], c
        self.eave = c[-1]

    def rz(self, t):
        return np.interp(t, self.d, self.c[:, 0]), np.interp(t, self.d, self.c[:, 1])

    def height(self, r):
        return np.interp(r, self.c[:, 0], self.c[:, 1])

    def radius(self, z):
        return np.interp(-np.asarray(z), -self.c[:, 1], self.c[:, 0])

    def at(self, s, t, dr=0.0, dz=0.0):
        s, t = np.broadcast_arrays(np.asarray(s, float), np.asarray(t, float))
        r, z = self.rz(t)
        lift = np.clip((np.abs(s) - 0.60) / 0.40, 0, 1) ** 2.2 * t ** 3
        r = r + self.reach[0] * lift + dr
        return np.stack([s * r, -r, z + self.reach[1] * lift + dz], -1)

    def frame(self, s, t):
        """Point, sideways and outward unit vectors."""
        h = 1e-3
        tan = self.at(s, np.minimum(t + h, 1)) - self.at(s, np.maximum(t - h, 0))
        lat = self.at(np.asarray(s) + h, t) - self.at(np.asarray(s) - h, t)
        up = np.cross(tan, lat)
        unit = lambda q: q / np.linalg.norm(q, axis=-1, keepdims=True)
        up = unit(up)
        return self.at(s, t), unit(np.cross(up, unit(tan))), up, unit(tan)

    def build(self, bag):
        rng = np.random.default_rng(self.ribs)
        n, m = self.ribs, max(int(round(self.long / self.course)), 3)
        gap = 2.0 / n
        s = -1 + gap * (np.arange(n) + 0.5)
        edge = np.linspace(0, 1, m + 1)
        t = np.stack([edge[:-1], edge[1:]], 1)                                  # course, upper and lower end
        width = gap * self.rz(t)[0]                                             # rib spacing there
        # round cover tiles, each a little wider and higher at its lower lip
        a = np.linspace(math.pi, 0, 9)
        across, over = (np.sign(q) * np.abs(q) ** 0.55 for q in (np.cos(a), np.sin(a)))   # broad backs, narrow dark joints, as painted
        p, lat, up, tan = self.frame(s[:, None, None], t[None])
        rad = 0.415 * width * np.array([0.93, 1.0])
        shift = rng.uniform(-0.012, 0.012, (n, m, 1)) * width
        ring = (p + lat * shift[..., None])[..., None, :] + (lat[..., None, :] * across[:, None] + up[..., None, :] * over[:,
                None] * 0.50) * rad[None, ..., None, None]
        # brown under the storey above, bright towards the eave, and every batten its own streak
        down = (np.arange(m) + 0.5) / m
        tone = np.clip(0.74 - 0.60 * smooth(0.05, 0.95, down) + rng.normal(0, 0.20, (n, 1)) + rng.normal(0, 0.22,
                (n, 1)) * (1 - 2 * down) + rng.normal(0, 0.09, (n, m)), 0, 1)
        tone[:, -1] = rng.uniform(-0.5, 0.0, n)                                  # polished lips along the eave
        grain = np.stack(np.broadcast_arrays((np.arange(n) * 3.7 + self.eave[0])[:, None, None, None] + 0.45 * across, (t * self.long)[None, ..., None]), -1)
        bag.grid(ring, "palace.tile", tone=tone, grain=grain)
        inner = p[:, :, 1:, None] + (ring[:, :, 1:] - p[:, :, 1:, None]) * 0.86
        bag.grid(np.concatenate([ring[:, :, 1:], inner], 2), "palace.tile", False, tone=tone)
        # hollow under-tiles between them, stepped the same way
        v = np.linspace(-1, 1, 5)
        ps = -1 + gap * np.arange(n + 1)
        pan = ps[:, None, None, None] + v * gap * 0.5
        pan = np.clip(pan, -1, 1)
        q, _, pu, _ = self.frame(pan, t[None, ..., None])
        dip = -0.14 - 0.08 * (1 - v ** 2) + np.array([0.0, 0.075])[:, None]
        q = q + pu * (dip * width[..., None])[None, ..., None]
        lip = np.concatenate([q[:, :, 1:], q[:, :, 1:] - pu[:, :, 1:] * (0.10 * width[:, 1:, None, None])[None]], 2)
        tone = rng.random((n + 1, m))
        bag.grid(q, "palace.gap", tone=tone).grid(lip, "palace.gap", False, tone=tone)
        # round end caps and hanging drip tiles
        w = gap * self.eave[0]
        p, lat, up, tan = self.frame(s, np.ones(n))
        out = np.stack([np.zeros(n), np.full(n, -1.0), np.zeros(n)], -1)
        out = out * 0.85 + tan * 0.5
        out /= np.linalg.norm(out, axis=-1, keepdims=True)
        rise = np.cross(out, lat)
        a = np.linspace(0, 2 * math.pi, 16, endpoint=False)
        disc = [(0.37, -0.10), (0.40, 0.02), (0.41, 0.14), (0.385, 0.21), (0.33, 0.21), (0.30, 0.16), (0.27, 0.15), (0.13, 0.15), (0.12, 0.17),
                (0.07, 0.20), (0.0, 0.21)]   # stands clear of the tile's own end
        cap = np.stack([(p + up * 0.02 * w)[:, None] + (lat[:, None] * np.cos(a)[:, None] - rise[:, None] * np.sin(a)[:,
                None] * 0.86) * r * w + out[:, None] * h * w for r, h in disc], 1)
        bag.grid(cap, "palace.rail", tone=rng.random(n) * 0.4, wrap=True)
        q, _, _, _ = self.frame(np.clip(ps[:, None] + v * gap * 0.42, -1, 1), 1.0)
        drop = np.array([0.0, 0.30, 0.40, 0.30, 0.0]) * w
        lip = np.stack([q + (0, -0.03, 0.02), q + (0, -0.05, -0.06) - drop[:, None] * (0, 0, 1), q + (0, 0.06, -0.08) - drop[:, None] * (0, 0, 1)], 1)
        bag.grid(lip, "palace.tile", False, tone=0.4 + 0.5 * rng.random(n + 1))
        self.under(bag, w)
        self.hip(bag)

    def under(self, bag, w):
        """Fascia, soffit and two tiers of rafters."""
        f, (rw, zw) = self.fascia, self.wall
        s = np.linspace(-1, 1, 49)
        g = f * 0.42
        steps = [(-0.02, -0.02), (-0.06, -0.20 * f), (-g, -0.24 * f), (-g, -0.62 * f), (-g * 0.8, -0.66 * f), (-g * 0.8, -f), (-g * 2.2, -f)]
        edge = np.stack([self.at(s, 1.0, dr, dz) for dr, dz in steps])
        bag.grid(edge[:2], "palace.trim", False).grid(edge[1:5], "palace.under", False).grid(edge[4:], "palace.band", False)
        wall = np.stack([s * rw, np.full(49, -rw), np.full(49, zw)], -1)
        k = np.linspace(0, 1, 6)[:, None, None]
        bag.grid(edge[-1] * (1 - k) + wall * k, "palace.under")
        n = max(int(round(2 * self.eave[0] / max(w * 0.8, 0.45))), 6)
        x = -1 + (np.arange(n) + 0.5) * 2 / n
        a, b = self.at(x, 1.0, -g * 1.5, -f), np.stack([x * rw, np.full(n, -rw), np.full(n, zw)], -1)
        for lo, hi, size, down in ((0.0, 1.0, 0.13, 0.10), (0.42, 1.0, 0.17, 0.32)):
            p, q = a + (b - a) * lo, a + (b - a) * hi
            z = (q - p) / np.linalg.norm(q - p, axis=1, keepdims=True)
            u = np.cross(z, (1.0, 0, 0))
            u /= np.linalg.norm(u, axis=1, keepdims=True)
            turn = np.stack([np.cross(u, z), u, z], -1)
            half = np.stack([np.full(n, size * f), np.full(n, size * f), np.linalg.norm(q - p, axis=1) / 2], 1)
            bag.boxes((p + q) / 2 - (0, 0, down * f), half, "palace.band", turn)

    def hip(self, bag):
        """Ridge roll down the east hip, running out into the lifted horn, with the corner beam under it."""
        d, t = self.roll, np.linspace(0, 1, 26)
        line = self.at(np.ones(26), t, 0, d * 0.22)
        if self.tip is None:
            bag.bar(line, d, d * 1.15, "palace.trim", 12)
            bag.bar(line - (0, 0, d * 0.45), d * 1.9, d * 0.7, "palace.gap", 8, 6)
            return
        end = np.array([self.tip[0], -self.tip[0], self.tip[1]])
        go = (line[-1] - line[-3]) / np.linalg.norm(line[-1] - line[-3])
        far = np.linalg.norm(end - line[-1])
        ctl = line[-1] + go * far * 0.55 - (0, 0, far * 0.04)
        u = np.linspace(0, 1, 16)[1:, None]
        horn = line[-1] * (1 - u) ** 2 + ctl * 2 * u * (1 - u) + end * u ** 2
        path = np.concatenate([line, horn])
        k = np.r_[np.ones(26), (1 - u[:, 0] ** 1.6) * 0.97 + 0.03]
        deep = np.r_[np.linspace(1.15, 1.5, 26), 1.5 + 0.35 * np.sin(math.pi * u[:, 0] ** 0.7)]
        bag.bar(path, d * k, d * k * deep, "palace.trim", 12)
        bag.bar(line - (0, 0, d * 0.45), d * 1.9, d * 0.7, "palace.gap", 8, 6)
        corner = np.array([self.wall[0], -self.wall[0], self.wall[1]])
        low = np.stack([corner - (0, 0, 0.25 * self.fascia), (corner + self.at(1, 1.0)) / 2 - (0, 0, 0.75 * self.fascia),
                        self.at(1, 1.0, 0, -0.62 * self.fascia), horn[5] - (0, 0, d * 0.45)])
        bag.bar(bezier(low, 6), np.linspace(1.3, 0.5, 19) * d, np.linspace(1.6, 0.5, 19) * d, "palace.band", 8, 6)


def roofs():
    """SPEC section 2 half profiles; walls are the (r, z) where each soffit meets the storey below."""
    return [
        Roof("R1", [(30.0, 41.5), (31.6, 38.5), (34.6, 34.7), (38.1, 31.4), (41.9, 29.1), (45.8, 27.0), (49.8, 25.0)], 60, (0.6, 0.7), None, 1.25,
                1.35, (45.2, 23.9), 1.25),
        Roof("R2", [(16.5, 60.0), (18.6, 55.8), (22.1, 51.9), (25.9, 49.5), (30.4, 47.4), (33.0, 46.5)], 44, (1.3, 0.9), (36.0, 48.7), 1.0, 0.95, (29.9, 45.7), 1.1),
        Roof("R3", [(10.5, 71.0), (11.6, 68.5), (13.4, 66.2), (15.3, 64.8), (17.6, 63.6), (19.0, 63.0)], 28, (2.4, 1.6), (24.6, 67.7), 0.80, 0.80,
                (16.0, 62.1), 0.9),
        Roof("R4", [(7.8, 88.5), (8.3, 86.8), (9.2, 85.2), (10.2, 84.2), (11.3, 83.4), (12.0, 83.0)], 20, (1.7, 1.1), (16.2, 86.2), 0.62, 0.62, (8.7, 82.3), 0.75),
        Roof("R5", [(5.8, 108.0), (6.2, 106.5), (6.9, 105.0), (7.6, 104.1), (8.5, 103.3), (9.0, 103.0)], 16, (1.8, 1.1), (13.7, 106.3), 0.55, 0.55,
                (6.5, 102.3), 0.7),
        Roof("R6", [(4.45, 131.0), (4.6, 130.1), (4.8, 129.2), (5.1, 128.7), (5.5, 128.3), (5.9, 128.0)], 13, (0.9, 0.2), (10.0, 129.6), 0.66, 0.40,
                (4.6, 127.5), 0.6),
        Roof("R7", [(4.0, 138.0), (4.2, 137.4), (4.4, 136.8), (4.7, 136.4), (5.0, 136.1), (5.2, 136.0)], 12, (0.9, 0.6), (7.8, 138.2), 0.40, 0.36,
                (3.95, 135.6), 0.5),
        Roof("R8", [(2.4, 143.4), (2.7, 142.5), (3.1, 141.9), (3.6, 141.5), (4.2, 141.2), (4.6, 141.0)], 11, (1.0, 0.6), (8.0, 143.4), 0.40, 0.36,
                (3.5, 140.6), 0.5),
    ]


# ---- Walls, shafts and gables ---------------------------------------------------------------------------------------
def beam(bag, r, z, half, mat="palace.rail", bevel=0.2):
    """Horizontal beam along one side, mitred by running full length; half = (out, up)."""
    x = np.array([-1, 1.0])
    o, h = half
    b = min(o, h) * bevel * 2
    ring = [(0, h), (o - b, h), (o, h - b), (o, b - h), (o - b, -h), (0, -h)]
    bag.grid(np.stack([np.stack([x * (r + dr), np.full(2, -(r + dr)), np.full(2, z + dz)], -1) for dr, dz in ring]), mat, False)


def panel(bag, r0, z0, r1, z1, mat, rows=2):
    k = np.linspace(1, 0, rows)
    r, z = r0 + (r1 - r0) * k, z0 + (z1 - z0) * k
    bag.grid(np.stack([np.stack([-r, -r, z], -1), np.stack([r, -r, z], -1)], 1), mat, False)


def brackets(bag, r, z0, z1, n, out):
    """A row of bracket sets: seat, cross arm with three blocks, and an arm reaching `out` to carry the eave."""
    x = (np.arange(n) + 0.5) * 2 * r / n - r
    h, w = z1 - z0, min(2 * r / n, 1.5 * (z1 - z0))
    pt = lambda dx, dy, dz: np.stack([x + dx * w, np.full(n, -r - dy), np.full(n, z0 + dz * h)], -1)
    flat = np.array([[0, 0, 1], [0, 1, 0], [1, 0, 0.0]]).T                   # long axis along x
    deep = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0.0]]).T                  # long axis along -y
    bag.boxes(pt(0, out * 0.22, 0.13), (0.13 * w, out * 0.22, 0.13 * h), "palace.band")
    bag.boxes(pt(0, out * 0.22, 0.38), (0.10 * h, 0.10 * out + 0.04, 0.36 * w), "palace.under", flat)
    for dx in (-0.31, 0, 0.31):
        bag.boxes(pt(dx, out * 0.22, 0.60), (0.09 * w, 0.18 * out, 0.11 * h), "palace.band")
    bag.boxes(pt(0, out * 0.5, 0.50), (0.075 * w, 0.10 * h, out * 0.5), "palace.band", deep)
    bag.boxes(pt(0, out * 0.9, 0.70), (0.10 * w, 0.12 * out, 0.10 * h), "palace.rail")
    bag.boxes(pt(0, out * 0.9, 0.88), (0.09 * h, 0.09 * out + 0.03, 0.42 * w), "palace.under", flat)


def shaft(bag, r0, z0, r1, z1, rib, board=0.9):
    """Tapering planked wall between round corner ribs, slightly flared at the foot like the painted ones."""
    rng = np.random.default_rng(int(z0))
    k = np.linspace(1, 0, 13)
    r, z = r1 + (r0 - r1) * (1 - k) ** 1.35, z0 + (z1 - z0) * k
    n = max(int(round(2 * r0 / board)), 5)
    a = -1 + 2 * np.arange(n) / n
    v = np.array([0.0, 0.035, 0.075, 0.925, 0.965, 1.0]) * 2 / n
    dip = np.array([-0.10, -0.085, 0, 0, -0.085, -0.10])
    s = a[:, None, None] + v
    r_ = r[None, :, None] + dip + rng.uniform(-0.03, 0.03, (n, 1, 1))
    bag.grid(np.stack([s * r[None, :, None], -r_, np.broadcast_to(z[None, :, None], r_.shape)], -1), "palace.plank", False,
             tone=np.broadcast_to(rng.uniform(0.18, 0.55, (n, 1, 1)) + 0.45 * smooth(0.55, 1.0, k)[None, :, None], r_.shape))         # browner under the eave above
    bag.bar(np.stack([r, -r, z], -1)[::-1], rib, rib, "palace.trim", 12)
    foot, head = z0 + min(1.5, (z1 - z0) * 0.12), z1 - 0.35
    at = lambda q: float(np.interp(q, z[::-1], r[::-1]))
    beam(bag, at(foot), foot, (rib * 0.34, rib * 0.26))
    beam(bag, at(head), head, (rib * 0.45, 0.35))
    ring = np.array([(0.62, -0.4), (0.8, -0.25), (0.8, 0.25), (0.62, 0.4)]) * rib
    bag.lathe([(q, foot + dz) for q, dz in ring], "palace.trim", (at(foot), -at(foot), 0), 14)


def dentils(bag, r, z0, z1, bay=3.4):
    """The red-gold band between the two great roofs: posts, rails and interlocking key blocks before a dark wall."""
    h = z1 - z0
    panel(bag, r - 0.7, z0, r - 0.7, z1, "palace.under")
    beam(bag, r - 0.7, z0 + 0.09 * h, (0.75, 0.09 * h))
    beam(bag, r - 0.7, z1 - 0.10 * h, (0.70, 0.10 * h), "palace.band")
    beam(bag, r - 0.7, z0 + 0.50 * h, (0.30, 0.05 * h), "palace.band")
    n = int(round(2 * r / bay))
    x = -r + (np.arange(n + 1)) * 2 * r / n
    y = np.full(n + 1, -r + 0.45)
    bag.boxes(np.stack([x, y, np.full(n + 1, z0 + 0.5 * h)], -1)[1:-1], (0.24, 0.34, 0.42 * h), "palace.band")
    bag.boxes([(-r + 0.38, -r + 0.38, z0 + 0.5 * h)], (0.44, 0.44, 0.5 * h), "palace.band")
    # two interlocking frames a bay, hung from the middle rail
    m = x[:-1] + bay / 2
    for left, right, z in ((-0.40, 0.12, 0.70), (-0.12, 0.40, 0.30)):
        bag.boxes(np.stack([m + (left + right) / 2 * bay, y[:-1] + 0.1, np.full(n, z0 + z * h)], -1), (0.05 * h, 0.20, (right - left) / 2 * bay),
                "palace.band", np.array([[0, 0, 1], [0, 1, 0], [-1, 0, 0.0]]).T)
        for q in (left, right):
            bag.boxes(np.stack([m + q * bay, y[:-1] + 0.1, np.full(n, z0 + (z + 0.5) / 2 * h)], -1), (0.05 * h, 0.18, abs(z - 0.5) / 2 * h + 0.05), "palace.band")


def louvres(bag, r, z0, z1, n):
    """Short dark storey with upright gold bars."""
    panel(bag, r - 0.35, z0, r - 0.35, z1, "void")
    x = -r + (np.arange(n) + 0.5) * 2 * r / n
    bag.boxes(np.stack([x, np.full(n, -r + 0.12), np.full(n, (z0 + z1) / 2)], -1), (0.33 * r / n * 2, 0.14, (z1 - z0) / 2), "palace.plank")
    beam(bag, r - 0.35, z0 + 0.12, (0.42, 0.12))
    beam(bag, r - 0.35, z1 - 0.12, (0.42, 0.12), "palace.band")
    bag.boxes([(r - 0.12, -r + 0.12, (z0 + z1) / 2)], (0.28, 0.28, (z1 - z0) / 2), "palace.trim")


def leaf(bag, x, y, z, size):
    """Gable finial: a flame leaf on a bud."""
    k = np.linspace(0, 1, 18)
    w = np.interp(k, [0, 0.10, 0.18, 0.40, 0.70, 0.90, 1], [0.13, 0.17, 0.11, 0.21, 0.12, 0.045, 0.004]) * size * 1.5
    bag.bar(np.stack([np.full(18, x), np.full(18, y), z + k * size], -1), w, w * 0.62, "palace.leaf", 12, up=(0, 1, 0), tone=0.0)
    k = np.linspace(0, 1, 12)
    for q in (-1, 1):                                                         # curling away at its foot
        path = bezier([(0, 0.05), (0.11, 0.09), (0.17, 0.17), (0.24, 0.21)], 4)[:12] * size
        bag.bar(np.stack([x + q * path[:, 0], np.full(len(path), y), z + path[:, 1]], -1), size * (0.13 - 0.12 * k[:len(path)]), size * 0.10,
                "palace.leaf", 8, up=(0, 1, 0), tone=0.1)


def dormer(bag, roof, plane, half, foot, apex, finial, rib):
    """Gable on the middle of a roof side: concave tiled slopes, two barge boards, a dark slatted triangle, a leaf."""
    curve = np.array([(0, 0), (0.075, 0.09), (0.24, 0.30), (0.50, 0.615), (0.76, 0.875), (0.92, 0.975), (1.0, 0.965)])   # painting 2, foot curled
    c = bezier(curve, 8) * (half, apex - foot)
    c = np.stack([c[:, 0], apex - c[:, 1]], -1)
    tan = np.gradient(c, axis=0)
    tan /= np.linalg.norm(tan, axis=1, keepdims=True)
    nrm = np.stack([-tan[:, 1], tan[:, 0]], -1)                              # up and outwards
    mitre = nrm.copy()
    mitre[0] = (0, 1 / max(nrm[0, 1], 0.4))
    # tiles run down the slope; each rib stops where it dives into the great roof
    deep = plane - roof.radius(apex)
    n = int(deep / rib) + 1
    y = -(plane - 0.45 - rib * np.arange(n))
    reach = np.array([np.interp(0, (c[:, 1] - roof.height(-q))[::-1], np.arange(len(c))[::-1]) if c[-1, 1] < roof.height(-q) else len(c) - 1 for q in y])
    k = np.linspace(0, 1, 15) * (np.minimum(reach + 1.5, len(c) - 1))[:, None]
    look = lambda v: np.stack([np.interp(k, np.arange(len(c)), v[:, i]) for i in (0, 1)], -1)
    p, u = look(c), look(nrm)
    a = np.linspace(math.pi, 0, 7)
    e = np.stack([p[..., 0], np.broadcast_to(y[:, None], k.shape), p[..., 1]], -1)
    up = np.stack([u[..., 0], np.zeros(k.shape), u[..., 1]], -1)
    ring = e[..., None, :] + up[..., None, :] * (np.sin(a) * 0.36 * rib)[:, None] + np.cos(a)[:, None] * (0, 0.36 * rib, 0)
    grain = np.stack(np.broadcast_arrays((np.arange(n) * 3.7)[:, None, None] + 0.45 * np.cos(a), k[..., None]), -1)
    bag.grid(ring, "palace.tile", tone=0.2 + 0.5 * np.random.default_rng(3).random(n), mirror=True, grain=grain)
    meet = np.stack([np.interp(reach, np.arange(len(c)), c[:, 0]), y, np.interp(reach, np.arange(len(c)), c[:, 1])], -1)[reach < len(c) - 1.5]
    if len(meet) > 2:                                                         # a roll in the valley where the two roofs meet
        bag.bar(meet + (0.05, 0, 0.1 * rib), 0.62 * rib, 0.5 * rib, "palace.trim", 10, mirror=True)
    sheet = np.stack([np.stack([c[:, 0], np.full(len(c), q), c[:, 1]], -1) for q in (-plane, -plane + deep + 1.5)], 1)
    bag.grid(sheet, "palace.tile", mirror=True)
    bag.bar([(0, -plane - 0.3, apex + 0.12), (0, -plane + deep + 1, apex + 0.12)], 0.9 * rib, 0.9 * rib, "palace.trim", 10)
    size = half / 13.7
    # barge boards: section (out of the gable, across the board)
    def board(top, low, front, back, mat, first=0):
        s = [(back, top), (front - 0.12, top), (front, top - 0.12 * size), (front, low + 0.12 * size), (front - 0.12, low), (back, low)]
        rows = np.stack([np.stack([c[first:, 0] + mitre[first:, 0] * o, np.full(len(c) - first, -plane - f), c[first:, 1] + mitre[first:, 1] * o],
                -1) for f, o in s], 1)
        bag.grid(rows[:, ::-1].transpose(1, 0, 2), mat, False, mirror=True)
        bag.grid(np.stack([rows[-1, :3], rows[-1, :2:-1]]), mat, False, mirror=True)
    board(0.28 * size, -0.95 * size, 0.55, -0.5, "palace.sheet")
    board(-1.95 * size, -2.50 * size, -0.15, -0.9, "palace.rail")            # the inner frame, dark air between the two
    lip = np.stack([c[:, 0] + mitre[:, 0] * 0.30 * size, np.full(len(c), -plane - 0.42), c[:, 1] + mitre[:, 1] * 0.30 * size], -1)
    bag.bar(lip, 0.42 * size, 0.42 * size, "palace.trim", 8, mirror=True)
    line = lambda o, f: np.stack([c[4:, 0] + mitre[4:, 0] * o, np.full(len(c) - 4, -plane - f), c[4:, 1] + mitre[4:, 1] * o], -1)
    bag.bar(line(-0.80 * size, 0.55), 0.20 * size, 0.20 * size, "palace.sheet", 8, tone=0.0, mirror=True)
    path = line(-0.28 * size, 0.55)
    run = np.r_[0, np.cumsum(np.linalg.norm(np.diff(path, axis=0), axis=1))]
    at = np.arange(1.6 * size, run[-1] - size, 1.5 * size)
    q = np.stack([np.interp(at, run, path[:, i]) for i in range(3)], -1)      # a row of gilt nail heads
    a = np.linspace(0, 2 * math.pi, 12, endpoint=False)
    dome = [q[:, None] + np.stack([u * np.cos(a), np.full(12, -h), -u * np.sin(a)], -1) * size * 0.17 for u,
            h in ((1.15, -0.2), (1.15, 0.12), (0.85, 0.2), (0.75, 0.6), (0.4, 0.9), (0.05, 1.0))]
    bag.grid(np.stack(dome, 1), "palace.rail", tone=0.5, wrap=True, mirror=True)
    # dark triangle, sill, slats and lozenge
    back = -plane + 1.1
    along = np.array([[0, 0, 1], [0, 1, 0], [-1, 0, 0.0]]).T
    span = lambda z: float(np.interp(-z, -c[:, 1][:-6], c[:, 0][:-6]))
    tri = np.stack([np.stack([c[:, 0] * 0, np.full(len(c), back), c[:, 1]], -1), np.stack([c[:, 0], np.full(len(c), back), c[:, 1]], -1)], 1)
    bag.grid(tri, "void", False, mirror=True)
    x = np.linspace(-1, 1, 23) * span(foot + 0.05 * (apex - foot))             # boarded back wall, seen between the bars
    z = np.interp(np.abs(x), c[:, 0], c[:, 1]) - 1.2 * size
    keep = z > foot + 0.10 * (apex - foot)
    bag.boxes(np.stack([x, np.full(23, back - 0.06), (z + foot) / 2], -1)[keep],
            np.stack([np.full(23, 0.42 * (x[1] - x[0])), np.full(23, 0.05), (z - foot) / 2], -1)[keep], "palace.under", tone=0.9)
    sill = foot + 0.07 * (apex - foot)
    bag.boxes([(0, -plane - 0.05, sill)], (0.26 * size, 0.42, span(sill) - 0.6 * size), "palace.rail", along, tone=0.6)
    for q in (0.24, 0.42):
        z = foot + q * (apex - foot)
        bag.boxes([(0, back - 0.2, z)], (0.20 * size, 0.2, max(span(z) - 1.0 * size, 0.3)), "palace.band", along)
    x = np.linspace(-1, 1, 7) * span(foot + 0.15 * (apex - foot)) * 0.62
    bag.boxes([(q, back - 0.1, foot + 0.16 * (apex - foot)) for q in x], (0.16 * size, 0.14, 0.09 * (apex - foot)), "palace.under")
    k = bezier([(0.0, 0.55), (0.10, 0.95), (0.24, 1.30), (0.38, 1.05), (0.52, 0.62), (0.66, 0.85), (0.80, 0.66), (1.0, 0.04)],
            5)   # pendant: a shield under the apex, a drop below it
    bag.bar(np.stack([0 * k[:, 0], 0 * k[:, 0] - plane - 0.62, apex + 0.1 - 4.4 * size * k[:, 0]], -1), 2 * k[:, 1] * size,
            0.5 * size * np.minimum(k[:, 1] * 2, 1), "palace.sheet", 14, 2.6, up=(0, 1, 0), tone=0.65)
    leaf(bag, 0, -plane - 0.25, apex - 0.1, finial - apex + 0.1)


def colonnade(bag):
    """Red posts under the main eave, their feet among the boulders, darkness behind."""
    r, z0, z1 = 44.4, 19.6, 23.9
    x = np.arange(16) * 5.55 - r
    n = np.ones(16)
    bag.boxes(np.stack([x, -r * n, (z0 + z1) / 2 * n], -1), (0.55, 0.55, (z1 - z0) / 2), "palace.post")
    bag.boxes(np.stack([x, -r * n, 22.9 * n], -1), (0.80, 0.80, 0.16), "palace.rail")
    beam(bag, r - 0.42, 23.35, (0.84, 0.30), "palace.band")
    brackets(bag, r + 0.42, 22.95, 24.0, 32, 1.5)
    panel(bag, 41.5, z0, 41.5, 24.2, "void")
    y = (np.arange(48) + 0.5) * 83 / 48 - 41.5
    bag.boxes(np.stack([y, np.full(48, -41.4), np.full(48, 21.8)], -1), (0.12, 0.12, 2.2), "oxblood")
    for z in (20.9, 22.4):
        beam(bag, 41.4, z, (0.2, 0.1), "oxblood")
    q = np.array([(45.7, 18.0), (45.7, 19.45), (45.5, 19.6), (41.0, 19.6)])[::-1]
    bag.grid(np.stack([np.stack([-q[:, 0], -q[:, 0], q[:, 1]], -1), np.stack([q[:, 0], -q[:, 0], q[:, 1]], -1)], 1), "slate_blue", False)


def crown(bag, needle, front):
    """Slab, crescent, bead and the great needle above the cap roof."""
    bag.lathe([(3.5, 143.2), (3.6, 143.35), (3.6, 143.75), (3.4, 143.9), (0.0, 143.95)], "palace.trim", segs=4, spin=math.pi / 4, soft=False)
    bag.lathe([(1.5, 143.8), (1.55, 144.0), (0.95, 144.3), (0.75, 144.7), (0.95, 145.1), (0.6, 145.5)], "palace.trim", segs=20)
    x = np.linspace(-1, 1, 41)
    if front:                                                                 # a bowl whose tips turn in; painting 3 has two straight arms
        path = np.stack([4.9 * np.sin(1.90 * x), 0 * x, 150.3 - 3.8 * np.cos(1.90 * x)], -1)
    else:
        path = np.stack([4.9 * np.sign(x) * np.abs(x) ** 0.95, 0 * x, 145.0 + 5.8 * np.abs(x) ** 1.35], -1)
    w = 0.14 + (1.15 if front else 1.55) * (1 - np.abs(x) ** 1.6)
    bag.bar(path, w, w * 0.8, "palace.trim", 12, up=(0, 1, 0))
    z, b = 145.0, 145.0 + 0.55 * needle
    bag.lathe([(0.55 + 0.006 * needle, z), (0.55, z + 0.35 * needle), (0.45, b - 0.5), (0.60, b - 0.3), (0.70, b), (0.60, b + 0.3), (0.38, b + 0.5),
            (0.28, z + 0.8 * needle), (0.03, z + 0.5 + needle)], "palace.trim", segs=14)


# Storey heights as modelled, and where each painting has them (read off the eaves on the axis).
STOREYS = (0, 25, 41.5, 46.5, 60, 63, 71, 83, 88.5, 103, 108, 128, 131, 136, 138, 141, 146, 156, 184)
LEVELS = {True: (0, 25, 43.5, 47.7, 63.3, 66.6, 75.5, 85.8, 91.0, 106, 110.7, 130.8, 133.6, 138.5, 140.5, 143, 148.4, 159.5, 191.2),
          False: (0, 25, 39.6, 45.2, 57.3, 60.6, 67.2, 80.4, 84.6, 101.2, 105.1, 125.4, 128.2, 134, 136, 139.4, 144.4, 154.4, 182)}


FLAT = (47, 60, 67, 75, 86, 91, 106, 111, 131, 138, 143), (33, 18, 19, 10, 12, 7, 9, 5.5, 5.9, 5.2, 4.6)      # height in painting 2, half width of the eave there


def tower(root, needle, draft=False, view=None):
    """What repeats on the four sides, the gables of the north and south sides, and the crown."""
    bag, all_ = Bag(), roofs()
    for r in all_:
        if draft:
            r.course *= 2.5
        r.build(bag)
    colonnade(bag)
    dentils(bag, 30.4, 41.35, 45.75)
    gables = Bag()                                                            # painted on the front; the flanks show none in either view
    up = 0.0 if plan.front(view) else 0.8                                     # painting 3 draws them a little taller
    dormer(gables, all_[0], 45.2, 13.6, 27.7, 40.2 + up, 44.6 + 2.4 * up, 1.25)
    dormer(gables, all_[1], 28.2, 9.6, 48.8, 58.5 + up, 61.4 + 2.2 * up, 1.10)
    panel(bag, 16.0, 60.0, 16.0, 62.6, "palace.under")
    beam(bag, 16.0, 60.1, (0.65, 0.35))
    brackets(bag, 16.0, 60.5, 62.2, 13, 1.7)
    shaft(bag, 10.6, 70.8, 8.8, 80.5, 1.25)
    shaft(bag, 7.9, 88.3, 6.5, 101.0, 1.05)
    shaft(bag, 5.9, 107.8, 4.6, 126.7, 0.90)
    for r, z0, z1, n, out in ((8.6, 80.5, 82.4, 9, 1.7), (6.3, 101.0, 102.4, 7, 1.4), (4.45, 126.7, 127.6, 6, 0.6)):
        panel(bag, r, z0, r, z1 + 0.3, "palace.under")
        beam(bag, r, z0 + 0.1, (0.45, 0.2))
        brackets(bag, r, z0 + 0.3, z1, n, out)
    for r in (all_[0], all_[3], all_[4]):
        beam(bag, r.rz(0)[0] - 0.3, r.rz(0)[1] + 0.05, (0.55, 0.30))
    lantern(bag)
    ring_needles(bag, 6.2 if plan.front(view) else 8.8)
    louvres(bag, 3.85, 138.0, 140.7, 7)
    louvres(bag, 4.0, 134.4, 135.8, 7)
    core = Bag()
    crown(core, needle, plan.front(view))
    if plan.front(view):                                                      # painting 2 sets small hooks on the hips of the two top roofs
        for k, (roof, t) in enumerate(((all_[7], 0.80), (all_[7], 1.0), (all_[6], 0.90))):
            for m in SIDES:
                x, y, z = np.array(m)[:3, :3] @ roof.at(1.0, t)
                leaf(core, x, y, z, (2.6, 1.6, 2.2)[k])
    for b in (bag, gables, core):
        b.settle((STOREYS, LEVELS[plan.front(view)]))
    if plan.front(view):
        eye = np.array(plan.VIEWS[view]["eye"]) - (*plan.PALACE, plan.FRONT["palace"])
        for k, m in enumerate(SIDES):
            stand(bag.turned(m).flatten(eye[1:]).mesh(f"palace.side{k}"), root, SIDES[:1])
    else:
        stand(bag.mesh("palace.side"), root)
    stand(gables.mesh("palace.gable"), root, SIDES[::2])
    stand(core.mesh("palace.crown"), root, SIDES[:1])


def lantern(bag):
    """The storey with the wave motif, framed and recessed."""
    r, z0, z1 = 4.0, 130.9, 134.4
    panel(bag, r - 0.25, z0, r - 0.25, z1, "palace.plank")
    beam(bag, r - 0.25, z0 + 0.2, (0.35, 0.2))
    beam(bag, r - 0.25, z1 - 0.18, (0.35, 0.18))
    bag.boxes([(r - 0.05, -r + 0.05, (z0 + z1) / 2)], (0.32, 0.32, (z1 - z0) / 2), "palace.trim")
    a = np.linspace(0, 1, 26)
    for x0, sign in ((-1.35, 1), (1.35, -1)):                                 # two breaking waves face each other
        th = math.pi * (1.05 - 1.9 * a)
        curl = np.stack([x0 + sign * (0.2 + (1.15 - 0.75 * a) * np.cos(th) * -1), np.full(26, -r + 0.2), 132.55 + (0.95 - 0.55 * a) * np.sin(th)], -1)
        bag.bar(curl, 0.34 - 0.22 * a, 0.30, "palace.trim", 8, up=(0, 1, 0))
    bag.bar([(-2.7, -r + 0.2, 131.7), (0, -r + 0.2, 131.95), (2.7, -r + 0.2, 131.7)], 0.22, 0.3, "palace.trim", 8, up=(0, 1, 0))


def ring_needles(bag, tall):
    """A bud and a thin needle on each arm of the ring roof."""
    e = 9.65
    prof = [(0.05, 128.2), (0.62, 128.8), (0.92, 129.5), (0.70, 130.1), (0.34, 130.6), (0.44, 130.8), (0.30, 131.1), (0.24, 131.1 + 0.3 * tall),
            (0.18, 131.1 + 0.7 * tall), (0.04, 131.1 + tall)]
    bag.lathe(prof, "palace.trim", (e, -e, 0), 10)


# ---- Horn blades and S-brackets ------------------------------------------------------------------------------------------
HORN_UP = [(75.0, 56.8), (74.2, 54.0), (73.3, 51.0), (71.0, 45.9), (68.5, 40.8), (65.2, 35.8), (61.6, 32.4), (58.2, 30.1), (55.5, 29.2)]
HORN_LOW = [(50.5, 23.6), (56.5, 25.6), (60.6, 28.0), (64.0, 31.2), (67.5, 36.1), (70.4, 41.5), (72.9, 48.0), (74.4, 54.0), (75.0, 56.8)]
POST_OUT = [(53.2, 30.2), (51.9, 30.9), (50.0, 32.8), (48.3, 36.0), (47.4, 40.6), (47.2, 45.4), (47.0, 49.0), (45.7, 51.2), (43.5, 51.5), (41.5, 50.6)]
HOOK_OUT = [(38.0, 54.3), (40.3, 55.6), (43.7, 57.4), (45.0, 59.6), (45.2, 62.5), (45.2, 65.2), (44.7, 66.4), (43.4, 66.8), (39.4, 66.9),
        (37.4, 67.6), (36.7, 69.4), (36.55, 73.0)]
HOOK_IN = [(35.25, 73.0), (35.2, 69.0), (35.0, 65.6), (35.5, 63.7), (37.0, 63.1), (39.6, 63.0), (41.0, 62.4), (41.4, 61.2), (40.4, 59.5),
        (37.0, 57.2), (34.0, 53.9), (32.1, 49.8), (32.0, 46.8), (31.0, 45.6)]
POST_IN = [(31.5, 44.6), (34.5, 44.8), (38.1, 44.2), (41.2, 45.3), (42.5, 44.6), (43.1, 42.4), (43.5, 37.3), (44.8, 32.7), (47.0, 28.2), (47.6, 25.2)]
VOLUTES = [((55.1, 31.5), 2.95, 200, 1), ((38.1, 50.7), 3.5, -12, -1)]       # centre (e, z), radius, where the groove starts, sense


def as_drawn(e, z):
    return e, z


def as_front(e, z):
    """Painting 2 draws the horns shorter and stouter, and the posts and needles nearer the tower."""
    free = np.clip((e - 55) / 20, 0, 1)
    return np.interp(e, [0, 32, 36, 45, 55, 75], [0, 31.0, 34.0, 43.2, 52.6, 70.1]), z - 8.5 * free ** 1.3 - 1.4 * np.clip((e - 50) / 6, 0, 1) * (1 - free)


def as_far(e, z):
    """Painting 3 draws the rear pair lower than true perspective puts it, so its horns clear the front pair's hooks."""
    return e, z - np.interp(e, [32, 45, 55, 75], [8.0, 8.0, 7.0, 17.0]) * np.clip((z - 20) / 12, 0, 1)


def bracket(voxel, draw):
    """Horn, post, scroll and hook as one plate in the diagonal plane: x = distance from the axis, y across, z up.

    A 2-D distance field of the outline gives the section: a chamfer, a slim raised border and a face let in between;
    the two volutes are cut by a tapering spiral groove. Beyond the lower volute the plate thins to the horn's point and
    becomes a wedge, thick along the upper edge. Returns points, quads and the tone of the gold.
    """
    volutes = [(draw(*map(np.float64, c)), *more) for c, *more in VOLUTES]
    runs = [bezier(np.stack(draw(*np.array(q).T), -1), 14) for q in (HORN_UP, POST_OUT, HOOK_OUT, HOOK_IN, POST_IN, HORN_LOW)]
    outline = np.concatenate(runs) * (R2, 1)
    wide = R2 * 0.92                                                          # the volutes look round from the court
    a = np.linspace(0, 2 * math.pi, 240, endpoint=False)
    discs = [np.stack([c[0] * R2 + r * wide * np.cos(a), c[1] + r * np.sin(a)], -1) for c, r, _, _ in volutes]
    u = np.linspace(0, 1, 500)
    spirals = [np.stack([c[0] * R2 + r * wide * (1 - 0.80 * u ** 0.85) * np.cos(q), c[1] + r * (1 - 0.80 * u ** 0.85) * np.sin(q)], -1)
               for c, r, start, turn in volutes for q in [np.radians(start + turn * 540 * u)]]

    def dense(poly, step=0.04):
        p = np.concatenate([poly, poly[:1]])
        d = np.r_[0, np.cumsum(np.hypot(*np.diff(p, axis=0).T))]
        k = np.linspace(0, d[-1], int(d[-1] / step))
        return np.stack([np.interp(k, d, p[:, i]) for i in (0, 1)], -1)

    def inside(poly, q):
        hit = np.zeros(len(q), bool)
        for (x0, z0), (x1, z1) in zip(poly, np.roll(poly, -1, 0)):
            if z0 != z1:
                hit ^= ((z0 > q[:, 1]) != (z1 > q[:, 1])) & (q[:, 0] < (x1 - x0) * (q[:, 1] - z0) / (z1 - z0) + x0)
        return hit

    in_disc = lambda q, grow=0.0: np.any([((q[:, 0] - c[0] * R2) / wide) ** 2 + (q[:, 1] - c[1]) ** 2 < (r + grow) ** 2 for c, r, _, _ in volutes], 0)
    rim, rings = dense(outline), np.concatenate([dense(d) for d in discs])
    rim = np.concatenate([rim[~in_disc(rim, -0.01)], rings[~inside(outline, rings)]])
    step = 0.05
    lo = np.array([outline[:, 0].min() - 1, outline[:, 1].min() - 1])
    n = np.ceil((np.array([outline[:, 0].max() + 1, outline[:, 1].max() + 1]) - lo) / step).astype(int) + 1
    gx, gz = np.meshgrid(lo[0] + np.arange(n[0]) * step, lo[1] + np.arange(n[1]) * step, indexing="ij")
    q = np.stack([gx.ravel(), gz.ravel()], -1)

    def nearest(line, far=2.6):
        """Distance to a polyline on the raster, by stamping a square round each segment; long gaps are not joined."""
        out = np.full(n, far, F)
        k = int(far / step)
        for (x, z), (u, w) in zip(line[:-1], line[1:]):
            size = (u - x) ** 2 + (w - z) ** 2
            if size > 0.09:
                continue
            i, j = int((x - lo[0]) / step), int((z - lo[1]) / step)
            s = np.s_[max(i - k, 0):i + k + 1, max(j - k, 0):j + k + 1]
            px, pz = gx[s] - x, gz[s] - z
            t = np.clip((px * (u - x) + pz * (w - z)) / (size + 1e-12), 0, 1)
            out[s] = np.minimum(out[s], np.hypot(px - t * (u - x), pz - t * (w - z)))
        return out
    d = nearest(rim[::3])
    d = np.where((inside(outline, q) | in_disc(q)).reshape(n), d, -d)
    groove = np.minimum(*[nearest(s[::2]) + 0.13 * k for s, k in ((spirals[0], 1), (spirals[1], 1))]) - 0.30
    upper, lower = (nearest(dense(q * (R2, 1), 0.2), 7.0) for q in (runs[0], runs[-1]))
    root, tip = runs[0][-1] * (R2, 1), runs[0][0] * (R2, 1)
    free = smooth(0.13, 0.36, ((gx - root[0]) * (tip[0] - root[0]) + (gz - root[1]) * (tip[1] - root[1])) / ((tip - root) @ (tip - root)))
    out = np.clip((np.hypot(gx - tip[0], gz - tip[1])) / np.hypot(*(tip - root)), 0, 1)
    body = 1.30 - 0.32 * smooth(50, 62, gz) * (1 - free)                       # half thickness, thinner in the hook
    body = body * (1 - free) + free * (0.09 + 1.27 * out ** 0.8) * (0.42 + 0.58 * lower / (lower + upper + 1e-6))

    def section(k):
        """Height of the face, k metres in from an edge: a broad chamfer, a flat border, a bead, and a field let in."""
        bead = 0.09 * np.sqrt(np.clip(1 - ((k - 0.98) / 0.11) ** 2, 0, 1))
        return np.clip(k / 0.42, 0, 1) * 0.42 - 0.42 - 0.17 * smooth(0.72, 0.80, k) + bead
    fine = np.clip(body / 0.95, 0, 1)                                          # the relief flattens out towards the point
    top = np.minimum(body + section(d) * fine, body + section(np.clip(groove, 0, 9)) * 0.75 - 0.42 * (groove < 0))
    look = lambda f, i, j, u, v: (f[i, j] * (1 - u) + f[i + 1, j] * u) * (1 - v) + (f[i, j + 1] * (1 - u) + f[i + 1, j + 1] * u) * v

    def shape(x, y, z):
        i, j = (x - lo[0]) / step, (z - lo[1]) / step
        i, j = np.clip(i, 0, n[0] - 2), np.clip(j, 0, n[1] - 2)
        a, b = i.astype(int), j.astype(int)
        u, v = i - a, j - b
        return np.maximum((np.abs(y) - look(top, a, b, u, v)) * 0.75, -look(d, a, b, u, v)).astype(np.float32)
    clay = sdf.Clay()
    for x0, z0, x1, z1 in ((0, 0, 1, 0.62), (0, 0.62, 0.45, 1)):               # nothing above the horn, so skip that corner
        a, b = lo + n * step * (x0, z0), lo + n * step * (x1, z1)
        clay.shape(lambda x, y, z, a=a, b=b: np.maximum(shape(x, y, z),
                np.maximum(np.maximum(a[0] - x, x - b[0]), np.maximum(a[1] - z, z - b[1])) - F(0.5)).astype(F),
                   (a[0] - 0.6, -1.6, a[1] - 0.6), (b[0] + 0.6, 1.6, b[1] + 0.6))
    p, f = clay.mesh(voxel)
    i, j = (np.clip((p[:, a] - lo[b]) / step, 0, n[b] - 1).astype(int) for a, b in ((0, 0), (2, 1)))
    k = np.minimum(d[i, j], np.clip(groove, 0, 9)[i, j])
    face = smooth(body[i, j] - 0.62, body[i, j] - 0.38, np.abs(p[:, 1]))       # 0 on the plate's narrow sides
    line = np.exp(-((k - 0.84) / 0.07) ** 2) + (groove[i, j] < 0.05)              # a dark line drawn round the field
    dull = np.maximum(0.78 * smooth(0.55, 0.80, k) - 0.10, 0.30 * (groove[i, j] < 0.8)) + 0.9 * line
    return p, f, 0.18 + (dull - 0.18) * face                                   # polished borders, dull field, brown in the grooves


def horns(root, draft, view):
    """Four brackets with their needles; `view` decides how they are drawn."""
    turns = [Matrix.Rotation(math.pi / 4 + k * math.pi / 2, 4, "Z") for k in range(4)]
    front = plan.front(view)
    near = as_front if front else as_drawn
    if front:                                                                 # the rear pair peeps out between the front ones
        turns[:2] = [Matrix.Translation((0, 0, 8.5)) @ m for m in turns[:2]]
    sets = [(near, turns[2:]), (as_far, turns[:2])] if view == "survey" else [(near, turns)]
    for draw, places in sets:
        p, f, tone = cached("palace_bracket", lambda: bracket(0.18 if draft else 0.06, draw), inspect.getsource(bracket), inspect.getsource(draw),
                          HORN_UP, HORN_LOW, POST_OUT, HOOK_OUT, HOOK_IN, POST_IN, VOLUTES, draft)
        stand(mesh_from(f"palace.bracket.{draw.__name__}", p, f, "palace.sheet", True, attrs={"tone": tone}), root, places)
        x, drop = draw(np.float64(35.9), 0.0)[0] * R2, 73.0 - float(draw(np.float64(35.9), 73.0)[1])
        prof = np.array([(1.00, 71.0), (0.92, 73.5), (0.80, 79), (0.70, 87.6), (0.82, 87.8), (0.82, 88.5), (0.64, 88.8), (0.46, 99), (0.42, 101.6),
                (0.48, 101.8), (0.48, 102.2), (0.36, 102.4), (0.04, 110.8)])
        prof[:, 1] -= drop * np.clip((110.8 - prof[:, 1]) / 38, 0, 1) * (110.8 - 71) / 39.8
        bag = Bag()
        if draw is as_front:                                                  # painting 2 swells the needle into the hook
            prof[:, 0] *= np.interp(prof[:, 1], [71, 100], [1.35, 1.0])
        bag.lathe(prof, "palace.trim", (x, 0, 0), 14)
        stand(bag.mesh(f"palace.needle.{draw.__name__}"), root, places)


# ---- Mound, stair and loose rocks -------------------------------------------------------------------------------------------
CHIPS = np.random.default_rng(8).random((8192, 7)).astype(F)
# Outline on the paving. The painted flanks fall straight from the platform's corners, so the north side stays narrow.
FOOT = np.array([(-93, 119), (-72, 96), (-45, 83), (-17, 74), (22, 78), (50, 87), (73, 99), (83, 119), (77, 147), (66, 182), (52, 207), (0, 214),
        (-52, 207), (-66, 182), (-82, 148)], float) - (0, 149)
STAIR = ((-81.5, 0.0, 3.75), (-54.0, 15.0, 2.45))                             # (y, z, half width) at the foot and the head


def foot_distance(x, y):
    """Metres inside the mound's outline (negative outside)."""
    best, hit = np.full(np.shape(x), 1e9), np.zeros(np.shape(x), bool)
    for a, b in zip(FOOT, np.roll(FOOT, -1, 0)):
        d = b - a
        k = np.clip(((x - a[0]) * d[0] + (y - a[1]) * d[1]) / (d @ d), 0, 1)
        best = np.minimum(best, np.hypot(x - a[0] - k * d[0], y - a[1] - k * d[1]))
        hit ^= ((a[1] > y) != (b[1] > y)) & (x < d[0] * (y - a[1]) / (d[1] + 1e-12) + a[0])
    return np.where(hit, best, -best)


def flakes(x, y, z, size, seed, tall=1.7):
    """Struck faces: every cell of a jittered lattice carries a tilted plane and the lowest one shows, so the surface breaks
    into flat scoops with sharp arrises between them. Returns the height in cells, 0 on average, and a random tone per face."""
    p = [x / F(size), y / F(size), z / F(size * tall)]
    cell = [np.floor(q).astype(np.int64) for q in p]
    best, who = np.full(x.shape, 9, F), np.zeros(x.shape, F)
    for i, j, k in np.ndindex(3, 3, 3):
        at = [c + d - 1 for c, d in zip(cell, (i, j, k))]
        t = CHIPS[(at[0] * 73856093 ^ at[1] * 19349663 ^ at[2] * 83492791 ^ seed * 7919) & 8191]
        r = [q - c.astype(F) - t[..., a] for a, (q, c) in enumerate(zip(p, at))]
        v = sum((t[..., 3 + a] - F(0.5)) * F(1.5) * r[a] + F(0.36) * r[a] * r[a] for a in range(3)) + (t[..., 6] - F(0.5)) * F(0.3)
        near = v < best
        best, who = np.where(near, v, best), np.where(near, t[..., 6], who)
    return best + F(0.10), who


def broken(x, y, z, size):
    """Relief of the violet stone, metres outwards, and the tone of each face: big planes, chips on them."""
    (a, p), (b, q) = flakes(x, y, z, size, 3), flakes(x, y, z, size * 0.36, 4, 1.3)
    return F(0.17 * size) * a + F(0.055 * size) * b, F(0.68) * p + F(0.32) * q


def rock(clay, at, top, half, lean, rng, k=0.10, sides=6, bury=2.5, taper=0.11):
    """One cleft block: a convex solid of random planes with upright flanks, broad broken shoulders and a tilted top."""
    at, h = np.asarray(at, float), top + bury
    n, d = [], []
    turn = rng.uniform(0, 2 * math.pi)

    def plane(a, nz, reach, z):
        v = np.array([math.cos(a), math.sin(a), nz])
        v /= np.linalg.norm(v)
        n.append(v), d.append(v @ np.array([math.cos(a) * reach, math.sin(a) * reach, z]))
    for i in range(sides):                                                    # flanks
        plane(turn + (i + rng.uniform(-0.30, 0.30)) * 2 * math.pi / sides, taper * rng.uniform(0.2, 1.8), half * rng.uniform(0.80, 1.12), 0)
    for i in range(4):                                                        # shoulders, broken at different heights
        plane(turn + (i + rng.uniform(-0.35, 0.35)) * math.pi / 2, rng.uniform(0.50, 1.20), half * rng.uniform(0.72, 0.98), h - half * rng.uniform(0.35, 1.10))
    for _ in range(2):
        plane(rng.uniform(0, 2 * math.pi), rng.uniform(1.8, 4.0), 0, h * rng.uniform(0.98, 1.0))
    base = at - (0, 0, bury)
    lx, ly = lean

    def f(x, y, z):
        dz = z - F(base[2])
        dx, dy = x - F(base[0]) - dz * F(lx), y - F(base[1]) - dz * F(ly)
        best = None
        for (a, b, c), e in zip(n, d):
            q = dx * F(a) + dy * F(b) + dz * F(c) - F(e)
            best = q if best is None else -sdf.smin(-best, -q, k)
        return np.maximum(best, -dz)
    r = half * 1.4
    far = np.array([lx, ly]) * h
    clay.shape(f, (base[0] - r + min(far[0], 0), base[1] - r + min(far[1], 0), base[2]),
            (base[0] + r + max(far[0], 0), base[1] + r + max(far[1], 0), base[2] + h + 0.3), 0.06)


def chisel(clay, voxel, size, keep):
    """Mesh a clay and thin it to the share `keep` of its faces: flat planes, sharp arrises. Returns points, triangles, tone."""
    p, q = clay.mesh(voxel)
    o = object_from(mesh_from("chisel", p, q, []))
    m = o.modifiers.new("chisel", "DECIMATE")
    m.ratio, m.use_collapse_triangulate = keep, True
    me = o.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
    v, t = np.empty(len(me.vertices) * 3, F), np.empty(len(me.loops), np.int32)
    me.vertices.foreach_get("co", v), me.loops.foreach_get("vertex_index", t)
    raw = o.data
    bpy.data.objects.remove(o), bpy.data.meshes.remove(raw)
    v, t = v.reshape(-1, 3), t.reshape(-1, 3)
    corners = v[t].reshape(-1, 3)                                              # each face keeps its own corners, so its tone stays flat
    return corners, np.arange(len(corners)).reshape(-1, 3), np.repeat(broken(*v[t].mean(1).T, size)[1], 3)


# Fall of the mound from the platform's edge (0) to the outline (1), read off painting 3 in front of the stair.
FALL = (0, 0.10, 0.25, 0.45, 0.70, 0.88, 1.0), (20.9, 19.0, 15.6, 10.4, 5.2, 2.6, 0.9)
CHIP = 3.6                                                                    # metres across the big struck faces


def mound(voxel, keep):
    """Ridges of tall cleft blocks, packed like organ pipes, that step down from the platform's edge to the paving."""
    rng, clay = np.random.default_rng(23), sdf.Clay()
    turn = np.linspace(0, 2 * math.pi, 1441)
    ray = np.stack([np.sin(turn), np.cos(turn)], -1)
    inner = 48.6 / np.abs(ray).max(1)
    reach = np.linspace(20, 125, 1051)
    outer = reach[(foot_distance(ray[:, None, 0] * reach, ray[:, None, 1] * reach) > 0).sum(1) - 1]

    def core(x, y, z):
        """The solid behind the blocks, so that no gap between two of them is deeper than a cleft."""
        a, r = np.arctan2(x, y) % (2 * math.pi), np.hypot(x, y)
        lo, hi = np.interp(a, turn, inner), np.interp(a, turn, outer)
        return ((z - np.interp((r - lo) / (hi - lo), *FALL) + 3.4) * 0.7).astype(F)
    clay.shape(core, (-110, -90, -2), (110, 90, 19.5))
    clay.box((0, 0, 7.6), (45.6, 45.6, 11.0), 0.6)
    at = lambda q, u: ray[int(q) % 1440] * (inner[int(q) % 1440] * (1 - u) + outer[int(q) % 1440] * u)
    # The ridges start 5.6 m apart under the eave; where they fan out round the corners, new ones start between them.
    run = np.r_[0, np.cumsum(np.hypot(*np.diff(ray * inner[:, None], axis=0).T))]
    ridges = np.interp((np.arange(int(run[-1] / 5.6)) + rng.uniform(-0.2, 0.2, int(run[-1] / 5.6))) * 5.6, run, np.arange(1441))
    for u in (0.0, 0.13, 0.27, 0.42, 0.57, 0.72, 0.86, 0.97):
        gap = lambda: np.array([np.hypot(*(at(b, u) - at(a, u))) for a, b in zip(ridges, np.r_[ridges[1:], ridges[0]])])
        wide = np.flatnonzero(gap() > 8.4)
        ridges = np.sort(np.r_[ridges, [(ridges[i] + (ridges[(i + 1) % len(ridges)] - ridges[i]) % 1440 / 2) % 1440 for i in wide]])
        for q, room in zip(ridges, gap()):
            if rng.random() < 0.06 * (u > 0):
                continue
            p, big = at(q + rng.uniform(-3, 3), min(u + rng.uniform(-0.05, 0.05) * (u > 0), 1)), rng.random() < 0.16
            size = np.clip(room, 3.6, 7) * rng.uniform(0.54, 0.72) * (1.35 if big else 1) * np.interp(u, [0, 0.3, 0.7, 1], [1.22, 1.05, 0.95, 0.62])
            high = float(np.interp(u, *FALL)) + (rng.uniform(0.3, 1.9) if u == 0 else rng.uniform(-1.3, 1.9) + 1.2 * big)
            foot = max(high - 11, -1.0)
            out = p / np.linalg.norm(p)
            lean = -out * rng.uniform(0.08, 0.26) + rng.uniform(-0.08, 0.08, 2)
            rock(clay, (*(p - lean * (high - foot)), foot), high - foot, size, lean, rng, 0.26, rng.integers(5, 8))
    (y0, z0, w0), (y1, z1, w1) = STAIR
    # clear the stair's slot and a recess for the door
    clay.cut.shape(lambda x, y, z: np.maximum(np.abs(x) - F(w0 + 0.5),
            np.maximum((z0 - 0.7 + (y - y0) * (z1 - z0) / (y1 - y0) - z) * 0.88, y - F(y1 + 0.5))).astype(F),
                   (-w0 - 1, y0 - 20, z0 - 3), (w0 + 1, y1 + 1, 30), 0.3)
    clay.cut.box((0, y1 + 1.0, 18.5), (3.0, 4.0, 4.6), 0.2, 0.2)
    clay.detail(lambda x, y, z: broken(x, y, z, CHIP)[0], 0.5)
    clay.keep.box((0, 0, 14), (120, 120, 14.6), 0.0)
    return chisel(clay, voxel, CHIP, keep)


def rock_kit(voxel=0.035, size=0.9):
    """Six loose boulders of about unit half width, joined into arrays."""
    out = []
    for k in range(6):
        rng, clay = np.random.default_rng(300 + k), sdf.Clay()
        rock(clay, (0, 0, 0), rng.uniform(0.75, 1.35), 0.95, tuple(rng.uniform(-0.15, 0.15, 2)), rng, 0.05, 6, 0.5, 0.35)
        if k % 2:
            rock(clay, (0.75, rng.uniform(-0.5, 0.5), 0), 0.55, 0.55, (0, 0), rng, 0.05, 5, 0.4, 0.35)
        clay.detail(lambda x, y, z: broken(x + 9 * k, y, z, size)[0], 0.2)
        out += chisel(clay, voxel, size, 0.12)
    return out


def boulders(points, sizes, seed=0, name="boulders", root=None):
    """Scatter violet rocks: points (n, 3) on the ground, sizes = half widths in metres. They sink about a third."""
    a = cached("palace_rocks", rock_kit, *(inspect.getsource(q) for q in (rock, rock_kit, flakes, broken, chisel)))
    kinds = []
    for k in range(6):
        key = f"violet_rock.{k}"
        kinds.append(bpy.data.meshes.get(key) or mesh_from(key, a[3 * k], a[3 * k + 1], "violet_rock", False, attrs={"tone": a[3 * k + 2]}))
    p, rng = np.asarray(points, float).reshape(-1, 3), np.random.default_rng(seed)
    s = np.broadcast_to(np.asarray(sizes, float), len(p))
    o = scatter(name, kinds, p, rng.uniform(0, 2 * math.pi, len(p)), s[:, None] * rng.uniform(0.82, 1.22, (len(p), 3)), rng.integers(0, 6, len(p)),
                rng.normal(0, 0.16, len(p)), rng.normal(0, 0.16, len(p)), coll=kit.COLL)
    o.parent = root
    return o


def rubble(root):
    """Loose rocks along the mound's foot, in clumps, more of them in the south-west as painted."""
    rng = np.random.default_rng(5)
    d = np.roll(FOOT, -1, 0) - FOOT
    pts, size = [], []
    for a, e in zip(FOOT, d):
        run = np.hypot(*e)
        out = np.array([e[1], -e[0]]) / run
        for _ in range(int(run / 4.5)):
            big = rng.random() < 0.3
            p = a + e * rng.beta(0.7, 0.7) + out * (rng.uniform(-1.0, 1.2) if big else abs(rng.normal(0.3, 2.6)))
            if abs(p[0]) > 6:
                pts.append((*p, 0))
                size.append(rng.uniform(1.5, 2.5) if big else rng.uniform(0.45, 1.3))
    boulders(pts, size, 8, "palace.rubble", root)


def stair():
    """27 painted bands of three treads between steel-blue beams, and the vermilion door above them."""
    bag = Bag()
    (y0, z0, w0), (y1, z1, w1) = STAIR
    n = 81
    k = np.arange(n)
    y, z = y0 + (y1 - y0) * k / n, z0 + (z1 - z0) * (k + 1) / n
    run, rise, w = (y1 - y0) / n, (z1 - z0) / n, w0 + (w1 - w0) * k / n
    side = np.stack([-w, w], -1)
    row = lambda dy, dz: np.stack([side, np.broadcast_to((y + dy)[:, None], side.shape), np.broadcast_to((z + dz)[:, None], side.shape)], -1)
    dark = k % 3 == 0                                                          # the painted band: one step in three is darker stone
    top, face = np.stack([row(run, 0), row(0, 0)], 1), np.stack([row(0, 0), row(0.03, -rise)], 1)
    tone = 0.5 * np.random.default_rng(1).random(n)
    bag.grid(top[~dark], "palace.tread", False, tone=tone[~dark]).grid(face[~dark], "palace.tread", False, tone=0.7)
    bag.grid(top[dark], "black_stone", False).grid(face[dark], "black_stone", False)
    bag.grid(np.stack([row(run * 0.4, 0.012), row(-0.02, 0.012), row(-0.02, -0.05)], 1)[~dark], "palace.tread", False, tone=0.0)
    for s in (-1, 1):
        a, b = np.array([s * (w0 + 0.45), y0 - 0.9, z0 - 0.15]), np.array([s * (w1 + 0.45), y1 + 0.6, z1 + 0.65])
        bag.bar(np.linspace(a, b, 2), 0.95, 1.9, "palace.beam", 8, 8, tone=0.9)
        bag.bar(np.linspace(a, b, 2) + (0, 0, 0.98), 1.12, 0.22, "palace.beam", 8, 8, tone=0.1)
        bag.boxes([(s * (w0 + 0.45), y0 - 1.0, 0.75)], (0.72, 0.72, 0.95), "palace.beam", bevel=0.08)
    # landing, black frame, and vermilion leaves standing ajar on darkness
    y = y1 + 1.5
    bag.boxes([(0, y1 + 1.4, z1 - 0.6)], (3.3, 1.8, 0.6), "slate_blue", bevel=0.03)
    flat = np.array([[0, 0, 1], [0, 1, 0], [-1, 0, 0.0]]).T
    for s in (-1, 1):
        bag.boxes([(s * 2.25, y, z1 + 2.45)], (0.50, 0.85, 2.55), "blackwood", bevel=0.08)
        bag.boxes([(s * 1.62, y - 0.2, z1 + 2.1)], (0.15, 0.45, 2.1), "vermilion")
        a = s * 0.42
        leaf_ = np.array([[math.cos(a), math.sin(a), 0], [-math.sin(a), math.cos(a), 0], [0, 0, 1.0]]).T
        at = lambda dx, dy, dz: np.array([s * 1.48, y + 0.25, z1 + dz]) + leaf_ @ np.array([-s * dx, dy, 0])
        bag.boxes([at(0.68, 0, 2.0)], (0.68, 0.10, 1.95), "vermilion", leaf_, bevel=0.10)
        bag.boxes([at(0.68, -0.12, q) for q in (0.7, 2.0, 3.3)], (0.56, 0.05, 0.09), "palace.trim", leaf_)
    bag.boxes([(0, y, z1 + 4.80)], (0.26, 0.95, 2.9), "blackwood", flat, bevel=0.08)
    bag.boxes([(0, y - 0.25, z1 + 4.18)], (0.32, 0.50, 1.75), "vermilion", flat)
    bag.boxes([(0, y + 1.7, z1 + 2.3)], (2.6, 0.3, 2.6), "void", bevel=0.02)
    return bag.mesh("palace.stair")


def build(draft=False, view=None):
    front = plan.front(view)
    root = bpy.data.objects.new("palace", None)
    kit.collection(kit.COLL).objects.link(root)
    root.location = (*plan.PALACE, plan.FRONT["palace"] if front else 0.0)
    tower(root, 40.0 if front else 9.0, draft, view)
    horns(root, draft, view)
    p, f, tone = cached("palace_mound", lambda: mound(*((0.45, 0.30) if draft else (0.24, 0.22))),
            *(inspect.getsource(q) for q in (mound, rock, flakes, broken, chisel, foot_distance)), FOOT, STAIR, FALL, CHIP, draft)
    stand(mesh_from("palace.mound", p, f, "violet_rock", False, attrs={"tone": tone}), root, SIDES[:1])
    stand(stair(), root, SIDES[:1])
    rubble(root)


DAY_KEY = (-0.68, -0.44, 0.58), 0.90                                          # towards the sun; share of the court's key


def day_key(root):
    """Painting 3 lights the court from due west, but the palace from the south-west as well: its front is as bright as its
    left flank. So by day the palace has a sun of its own, and air.py's key is unlinked from it."""
    key = bpy.data.objects.get("key")
    if key is None or "palace.key" in bpy.data.objects:
        return
    parts = {link: bpy.data.collections.new(f"palace.{link.lower()}") for link in ("INCLUDE", "EXCLUDE")}
    for link, part in parts.items():
        for o in root.children_recursive:
            part.objects.link(o)
        for q in part.collection_objects:
            q.light_linking.link_state = link
    own = key.copy()
    own.name, own.data = "palace.key", key.data.copy()
    own.rotation_euler = Vector(DAY_KEY[0]).to_track_quat("Z", "Y").to_euler()
    own.data.energy *= DAY_KEY[1]
    kit.collection(kit.COLL).objects.link(own)
    own.light_linking.receiver_collection, key.light_linking.receiver_collection = parts["INCLUDE"], parts["EXCLUDE"]
    thin = bpy.data.collections.new("palace.no shadow")                        # nor does the painting lay their shadows across the roofs
    for o in root.children_recursive:
        if o.name.startswith(("palace.bracket", "palace.horn", "palace.needle")):
            thin.objects.link(o)
    for q in thin.collection_objects:
        q.light_linking.link_state = "EXCLUDE"
    own.light_linking.blocker_collection = thin


def before(name, view, scene):
    """Painting 2's thin gold edges: the moon wraps every arris that stands against it, at dusk a little."""
    for m in bpy.data.materials:
        node = m.node_tree.nodes.get("backlight") if m.name.startswith(("palace.", "violet_rock")) and m.node_tree else None
        if node:
            node.outputs[0].default_value = {"moon": 1.0, "dusk": 0.30}.get(view["light"], 0.0)
    if view["light"] == "day":
        root = bpy.data.objects.get("palace")               # absent when another module borrowed only the boulders
        if root:
            day_key(root)
