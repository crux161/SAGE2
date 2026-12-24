"""What makes the island breathe: people, prayer-style flags, banners, market stalls, boats and birds.

Everything moves gently over frames 1-600 (24 fps) in whole cycles, so the shot can loop. Cloth is one mesh per
kind, moved by a small node group from per-vertex sway attributes; birds and walkers are instances whose
position is computed from the scene time; boats ride on plain `frame` drivers.
"""
import math

import bpy
import numpy as np
from mathutils import Matrix, Vector

import core
import landmarks as lm
import materials
from core import Geo
from landmarks import at, ball, bar, scatter

TAU = 2 * math.pi
LOOP = 600.0            # frames in which waves, wing beats and laps complete whole cycles
SHOT = 41.0             # seconds a walker needs road for: the length of the orbit and a little more
WIND = np.array([0.90, 0.36, 0.0])         # blowing off the sea, west-south-west


# ---- Materials ---------------------------------------------------------------------------------------------------
def _palette(name, colors, rough=0.85, by=None):
    """Each instance takes one colour of the list, at random or by its attribute `by`."""
    n = materials.Nodes(name)
    r = n.new("ShaderNodeValToRGB")
    r.color_ramp.interpolation = "CONSTANT"
    e = r.color_ramp.elements
    while len(e) < len(colors):
        e.new(1.0)
    for i, c in enumerate(colors):
        e[i].position, e[i].color = i / len(colors), (*c, 1)
    if by:
        q = n.new("ShaderNodeAttribute")
        q.attribute_type, q.attribute_name = "INSTANCER", by
        n.put(r.inputs[0], q.outputs["Fac"])
    else:
        n.put(r.inputs[0], n.random())
    c = n.mix(n.ramp(n.noise(4.0, 3), 0.3, 0.7, 0, .35), r.outputs[0], (0.05, 0.04, 0.035))
    return n.done(c, rough)


def _banner(name, field, mark, edge):
    """Woven banner: border, ringed disc, lozenges and bars. The cloth stores u (-1..1) in `below`, metres down in `above`."""
    n = materials.Nodes(name)
    u, v = n.attr("below"), n.attr("above")
    au = n.math("ABSOLUTE", u)
    border = n.math("MULTIPLY", n.math("GREATER_THAN", au, .74), n.math("LESS_THAN", au, .88))
    # disc in the upper part, u is a half width of about one metre
    d = n.math("SQRT", n.math("ADD", n.math("POWER", u, 2.0), n.math("POWER", n.math("SUBTRACT", v, 1.9), 2.0)))
    ring = n.math("MULTIPLY", n.math("GREATER_THAN", d, .42), n.math("LESS_THAN", d, .56))
    core_ = n.math("LESS_THAN", d, .26)
    loz = n.math("ADD", n.math("MULTIPLY", au, 1.25), n.math("PINGPONG", v, .75))
    diamonds = n.math("MULTIPLY", n.math("MULTIPLY", n.math("LESS_THAN", loz, .42), n.math("GREATER_THAN", v, 3.0)), n.math("LESS_THAN", au, .7))
    f = n.math("ADD", n.math("ADD", ring, core_), n.math("ADD", border, diamonds), clamp=True)
    c = n.mix(n.ramp(n.noise(1.2, 5), .3, .75, 0, .35), field, tuple(q * .5 for q in field))
    c = n.mix(f, c, mark)
    c = n.mix(n.math("GREATER_THAN", au, .88), c, edge)
    m = n.done(c, .85, n.bump(n.noise(40, 2), .004), sheen_weight=.2)
    return m


def _foam():
    """Broken white water: streaks that thin out astern (`above` runs from 1 at the hull to 0)."""
    n = materials.Nodes("wake")
    a = n.math("MULTIPLY", n.ramp(n.noise(.9, 6, .7), .40, .62), n.math("MULTIPLY", n.attr("above"), n.attr("below")))
    return n.done((.82, .88, .88), .6, None, alpha=n.math("MULTIPLY", a, .85))


FLAGS = [(0.030, 0.13, 0.46), (0.80, 0.78, 0.72), (0.55, 0.035, 0.025), (0.045, 0.28, 0.10), (0.80, 0.46, 0.05)]
ROBES = [(.26, .035, .030), (.42, .075, .030), (.55, .26, .045), (.050, .085, .17), (.30, .24, .17), (.10, .13, .085), (.33, .045, .06),
         (.52, .45, .34), (.040, .11, .115), (.45, .17, .035), (.15, .11, .09), (.24, .03, .05)]
materials.MAKERS.update({
    "robe": lambda: _palette("robe", ROBES),
    "robe_walk": lambda: _palette("robe_walk", ROBES, by="tint"),       # a walker's mesh changes with each stride, its robe must not
    "stall": lambda: _palette("stall", [(.50, .030, .022), (.72, .40, .06), (.05, .16, .36), (.70, .66, .58), (.30, .05, .05), (.10, .24, .14)]),
    "straw": lambda: materials.plain("straw", (.52, .38, .17), (.36, .25, .11), .9, 9.0),
    "hair": lambda: materials.plain("hair", (.018, .014, .012), (.03, .022, .018), .6),
    "gull": lambda: materials.plain("gull", (.82, .82, .80), (.62, .64, .66), .7, 3.0, 0, 0),
    "gull_tip": lambda: materials.plain("gull_tip", (.05, .05, .055), (.10, .10, .11), .7, 3.0, 0, 0),
    "raptor": lambda: materials.plain("raptor", (.10, .060, .035), (.17, .11, .065), .8, 6.0, 0, 0),
    "hull": lambda: materials.plain("hull", (.20, .105, .050), (.10, .052, .028), .55, 1.6, 0, .02, (.35, .35, 3.0)),
    "hull_paint": lambda: materials.plain("hull_paint", (.36, .045, .030), (.20, .028, .022), .5, 1.5),
    "wake": _foam,
    "banner_red": lambda: _banner("banner_red", (.44, .026, .022), (.80, .43, .07), (.62, .30, .05)),
    "banner_gold": lambda: _banner("banner_gold", (.74, .38, .05), (.40, .025, .022), (.33, .025, .025)),
    "banner_blue": lambda: _banner("banner_blue", (.030, .105, .32), (.82, .78, .68), (.72, .40, .07)),
    "banner_white": lambda: _banner("banner_white", (.76, .71, .60), (.42, .030, .026), (.40, .03, .03)),
    **{f"flag_{i}": (lambda i=i: materials.cloth(f"flag_{i}", FLAGS[i], tuple(q * .72 for q in FLAGS[i]))) for i in range(5)},
})


# ---- Motion ----------------------------------------------------------------------------------------------------------
class Tree:
    """Tiny wrapper to write geometry node expressions."""

    def __init__(self, name):
        self.g = bpy.data.node_groups.new(name, "GeometryNodeTree")
        for io in ("INPUT", "OUTPUT"):
            self.g.interface.new_socket("Geometry", in_out=io, socket_type="NodeSocketGeometry")
        self.i, self.o = self.g.nodes.new("NodeGroupInput"), self.g.nodes.new("NodeGroupOutput")
        self.frame = self.node("GeometryNodeInputSceneTime").outputs["Frame"]

    def node(self, kind, **props):
        n = self.g.nodes.new(kind)
        for k, v in props.items():
            setattr(n, k, v)
        return n

    def put(self, sock, v):
        if isinstance(v, bpy.types.NodeSocket):
            self.g.links.new(v, sock)
        elif v is not None:
            sock.default_value = v

    def math(self, op, a, b=None, c=None):
        n = self.node("ShaderNodeMath", operation=op)
        for s, v in zip(n.inputs, (a, b, c)):
            self.put(s, v)
        return n.outputs[0]

    def vec(self, op, a, b=None, scale=None):
        n = self.node("ShaderNodeVectorMath", operation=op)
        self.put(n.inputs[0], a)
        if b is not None:
            self.put(n.inputs[1], b)
        if scale is not None:
            self.put(n.inputs["Scale"], scale)
        return n.outputs[0]

    def xyz(self, x, y, z):
        n = self.node("ShaderNodeCombineXYZ")
        for s, v in zip(n.inputs, (x, y, z)):
            self.put(s, v)
        return n.outputs[0]

    def attr(self, name, kind="FLOAT"):
        n = self.node("GeometryNodeInputNamedAttribute", data_type=kind)
        n.inputs["Name"].default_value = name
        return n.outputs["Attribute"]

    def wave(self, cycles, phase):
        """sin of whole cycles per loop, so frame 601 equals frame 1."""
        t = self.math("ADD", self.math("MULTIPLY", self.math("DIVIDE", self.frame, LOOP), cycles), phase)
        return self.math("SINE", self.math("MULTIPLY", t, TAU))


def _sway():
    """position += sway * (sin + a little of a faster sin)."""
    if "sway" in bpy.data.node_groups:
        return bpy.data.node_groups["sway"]
    t = Tree("sway")
    a, ph, cy = t.attr("sway", "FLOAT_VECTOR"), t.attr("phase"), t.attr("cycles")
    w = t.math("ADD", t.wave(cy, ph), t.math("MULTIPLY", t.wave(t.math("ROUND", t.math("MULTIPLY", cy, 1.7)), t.math("MULTIPLY", ph, 2.3)), .4))
    s = t.node("GeometryNodeSetPosition")
    t.put(s.inputs["Geometry"], t.i.outputs[0])
    t.put(s.inputs["Offset"], t.vec("SCALE", a, scale=w))
    t.put(t.o.inputs[0], s.outputs[0])
    return t.g


class Cloth(Geo):
    """Geo whose vertices also carry sway (vector), phase (turns) and cycles per loop."""

    def __init__(self):
        super().__init__()
        self.sw = []

    def cloth(self, v, faces, mat, sway, phase, cycles, below=99.0, above=99.0):
        v = np.asarray(v, float).reshape(-1, 3)
        self.add(v, faces, mat, True, below, above)
        n = len(v)
        self._fill(n)
        self.sw.append(np.c_[np.broadcast_to(sway, (n, 3)), np.broadcast_to(phase, n), np.broadcast_to(cycles, n)])

    def _fill(self, last=0):
        gap = self.n - last - sum(len(q) for q in self.sw)       # vertices added by the still tools
        if gap:
            self.sw.append(np.c_[np.zeros((gap, 4)), np.ones(gap)])

    def obj(self, name, coll="life"):
        self._fill()
        o = super().obj(name, coll)
        a = np.concatenate(self.sw).astype(np.float32)
        o.data.attributes.new("sway", "FLOAT_VECTOR", "POINT").data.foreach_set("vector", a[:, :3].ravel())
        for k, key in ((3, "phase"), (4, "cycles")):
            o.data.attributes.new(key, "FLOAT", "POINT").data.foreach_set("value", np.ascontiguousarray(a[:, k]))
        o.modifiers.new("sway", "NODES").node_group = _sway()
        return o


# ---- Flags and banners -------------------------------------------------------------------------------------------------
def flag_line(c, a, b, rng, sag=0.10, size=0.95, pitch=1.25, lead=0.04):
    """A catenary hung with square flags in the five-colour order, all leaning with the wind."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    L = float(np.linalg.norm(b - a))
    n = max(int(L / pitch), 4)
    lead = min(lead, 1.5 / L)
    curve = lambda t: a + (b - a) * t[..., None] - np.array([0, 0, 1.0]) * (4 * t * (1 - t) * sag * L)[..., None] + WIND * (4 * t * (1 - t) * .02 * L)[..., None]
    ph, cy = rng.uniform(), int(rng.integers(5, 9))
    T = np.linspace(0, 1, max(n // 3, 10))
    P = curve(T)
    body = lambda t: np.outer(np.sin(np.pi * t), WIND * .012 * L + (0, 0, .004 * L))
    # rope as a thin three-sided strip
    r = .022 + size * .012
    ring = np.array([(0, 0, r), (r, r * .3, -r * .5), (-r, -r * .3, -r * .5)])
    v = (P[:, None] + ring[None]).reshape(-1, 3)
    f = [(i * 3 + k, i * 3 + (k + 1) % 3, i * 3 + 3 + (k + 1) % 3, i * 3 + 3 + k) for i in range(len(T) - 1) for k in range(3)]
    c.cloth(v, f, "sack", np.repeat(body(T), 3, 0), np.repeat(ph + T * .4, 3), cy)
    d = (b - a) / L
    for i in range(n):
        t0 = lead + (1 - 2 * lead) * (i + .06) / n
        t1 = t0 + (1 - 2 * lead) * .84 / n * min(size / .95, 1.2)
        s = size * rng.uniform(.86, 1.08)
        U, V = np.meshgrid(np.array([t0, (t0 + t1) / 2, t1]), np.array([0, .5, 1.0]))
        blow = rng.uniform(.15, .55)
        q = curve(U) + (0, 0, -1.0) * (V * s * math.sqrt(1 - blow * blow))[..., None] + WIND * (V ** 1.4 * s * blow)[..., None]
        flap = body(U.ravel()) + WIND * (V.ravel() * s * .22)[:, None] + np.outer(V.ravel() * (U.ravel() - t0) / (t1 - t0), (0, 0, .10 * s))
        # rope motion and flutter share the slow phase, the flutter being mostly the second harmonic
        c.cloth(q, [(0, 1, 4, 3), (1, 2, 5, 4), (3, 4, 7, 6), (4, 5, 8, 7)], f"flag_{i % 5}", flap, ph + U.ravel() * .4 - V.ravel() * .18, cy)


def banner(c, x, y, z, length, yaw, colour, width=2.0, rng=None, pole=False):
    """Long vertical cloth hung from a spar at its top; travelling waves run down it."""
    rng = rng or np.random.default_rng(int(abs(x * 7 + y * 3)) % 997)
    nu, nv = 7, max(int(length / .45), 8)
    U, V = np.meshgrid(np.linspace(-1, 1, nu), np.linspace(0, 1, nv))
    side, out = np.array([math.cos(yaw), math.sin(yaw), 0]), np.array([math.sin(yaw), -math.cos(yaw), 0])
    drift = float(WIND @ side)
    tail = np.where(V > .93, np.abs(U) * -.0, 0)
    fold = .10 * np.sin(V * length * 1.1 + U * 1.3) * V
    p = np.array([x, y, z]) + side * (U * width / 2 * (1 - .04 * V) + drift * .10 * length * V ** 2 * .5)[..., None] + out * (.12 + fold + .16 * V)[..., None]
    p = p - np.array([0, 0, 1.0]) * (V * length + tail)[..., None]
    amp = (V ** 1.2 * .20 + .02)[..., None] * out + (V ** 1.6 * .10)[..., None] * side
    c.cloth(p, lm._quads(nv, nu, True), f"banner_{colour}", amp.reshape(-1, 3), (rng.uniform() - V * length * .13 + U * .06).ravel(), int(rng.integers(9, 14)),
            U.ravel(), V.ravel() * length)
    a, b = (np.array([x, y, z + .06]) + side * s * (width / 2 + .25) + out * .1 for s in (-1, 1))
    c.tube([a, b], .07, "timber", 6)
    for q in (a, b):
        ball(c, q, .13, "gilt", segs=8, rings=4)
    if not pole:
        for s in (-.6, .6):
            c.tube([np.array([x, y, z + .06]) + side * s * width / 2 + out * .1, np.array([x, y, z + .5]) + side * s * width / 2 - out * .15], .03, "sack", 3)


def standing_banner(c, x, y, z, height, yaw, colour):
    side = np.array([math.cos(yaw), math.sin(yaw), 0])
    c.box((x - .55, y - .55, z - .3), (x + .55, y + .55, z + .55), "ashlar", taper=.08)
    c.tube([(x, y, z), (x, y, z + height)], [.11, .07], "timber_red", 8)
    c.lathe([(.07, 0), (.20, .2), (.09, .42), (.15, .6), (.02, 1.2)], "gilt", 8, at(x, y, z + height))
    p = np.array([x, y, z]) + side * 1.02
    banner(c, p[0], p[1], z + height - .7, height * .70, yaw, colour, 1.7, pole=True)


def clear(depsgraph, a, b, sag, L):
    """True if the rope between two points hits nothing."""
    t = np.linspace(.03, .97, 14)
    p = np.asarray(a) + (np.asarray(b) - a) * t[:, None] - np.outer(4 * t * (1 - t) * sag * L + 1.0 * np.sin(np.pi * t), (0, 0, 1.0))
    for q0, q1 in zip(p[:-1], p[1:]):
        d = Vector(q1 - q0)
        if bpy.context.scene.ray_cast(depsgraph, Vector(q0), d.normalized(), distance=d.length)[0]:
            return False
    return True


def flags(dg):
    rng = np.random.default_rng(71)
    c = Cloth()
    pts = []
    try:
        import architecture
        pts = [tuple(map(float, p)) for p in architecture.FLAG_POINTS]
    except (ImportError, AttributeError):
        pass
    masts = list(lm.ANCHOR["masts"])
    roofs = list(lm.ANCHOR["roofs"])
    every = sorted(set(pts), key=lambda p: -p[2])
    used, lines = {}, 0

    def tie(a, b, sag=.09, size=1.0, limit=3):
        nonlocal lines
        L = float(np.linalg.norm(np.subtract(a, b)))
        if L < 8 or used.get(a, 0) >= limit or used.get(b, 0) >= limit or not clear(dg, a, b, sag, L):
            return False
        flag_line(c, a, b, rng, sag, size, 1.3 * size)
        used[a], used[b] = used.get(a, 0) + 1, used.get(b, 0) + 1
        lines += 1
        return True
    # From the summit out to lower roofs, spread round the compass
    for top in every[:6]:
        got = []
        for p in sorted(every[1:], key=lambda p: abs(np.hypot(p[0] - top[0], p[1] - top[1]) - 95)):
            a = math.atan2(p[1] - top[1], p[0] - top[0])
            far = np.hypot(p[0] - top[0], p[1] - top[1])
            if 35 < far < 185 and top[2] - p[2] > 12 and all(abs((a - q + math.pi) % TAU - math.pi) > .7 for q in got) and len(got) < 3:
                if tie(top, p, .055, 1.45, 5):
                    got.append(a)
    # The horned tower: a line between its horns and long ones out to the bastions
    horns = [m for m in masts if m[2] > 110]
    if len(horns) == 2:
        tie(horns[0], horns[1], .16, 1.1, 6)
        seen = []                                                    # directions already hung, so lines fan out
        for h in horns:
            n = 0
            for p in sorted(every, key=lambda p: math.dist(p, h)):
                a = math.atan2(p[1] - h[1], p[0] - h[0])
                if 25 < math.dist(p, h) < 140 and p[2] < h[2] + 34 and n < 2 and all(abs((a - q + math.pi) % TAU - math.pi) > .5 for q in seen) and tie(h, p, .06, 1.35, 6):
                    n += 1
                    seen.append(a)
    # Neighbouring roofs of about the same height
    for i, a in enumerate(every):
        n = 0
        for b in sorted(every[i + 1:], key=lambda p: math.dist(p, a)):
            if n < 1 and 14 < math.dist(a, b) < 62 and abs(a[2] - b[2]) < 26 and tie(a, b, .10, .95, 2):
                n += 1
    # Overlook masts to the gatehouse and down to the parapet; roofs of the town and harbour
    low = [m for m in masts if m[2] < 110]
    for m in low:
        base = m[2] - (26 if m[0] < 120 else 19)
        n = 0
        for r in roofs:
            if 8 < math.dist(m, r) < 45 and n < 2 and tie(m, r, .10, .85, 7):
                n += 1
        for a in np.linspace(.4, TAU, 5, endpoint=False):
            e = (m[0] + math.cos(a) * 14, m[1] + math.sin(a) * 9, base + .3)
            if abs(core.ground(e[0], e[1]) - base) < 3:
                tie(m, e, .07, .8, 7)
    town = [r for r in roofs if r[1] < -160 and r[0] < 80]
    for i, a in enumerate(town):
        for b in sorted(town[i + 1:], key=lambda p: math.dist(p, a)):
            if 9 < math.dist(a, b) < 34 and rng.random() < .75 and tie(a, b, .10, .62, 2):
                break
    n = c.obj("flag_lines")
    d = Cloth()
    for q in lm.ANCHOR["banners"]:
        banner(d, *q, width=2.3 if q[3] > 7 else 1.6)
    for q in lm.ANCHOR["poles"]:
        standing_banner(d, *q)
    for x, y, col in ((-15.5, -153.3, "red"), (12.2, -153.3, "gold"), (22, -150, "blue"), (52, -152.6, "red"), (64, -152.6, "white"), (76, -152.6, "gold"), (88, -152.6, "blue")):
        if pts:
            standing_banner(d, x, y, core.COURT_Z + (0 if x > -13 else 0), 12.5, 0, col)
    d.obj("banners")
    return lines


# ---- People ----------------------------------------------------------------------------------------------------------------
def person(kind, step=0.0):
    """Robed figure about 1.7 m, facing -Y, 200-400 triangles. `step` in turns swings the hem and arms."""
    g = Geo()
    s = math.sin(step * TAU)
    flat = Matrix.Diagonal((1, .74, 1, 1))
    sit = kind == "sit"
    drop = .62 if sit else 0
    prof = [(.30, .02), (.27, .14), (.225, .62), (.175, .92), (.215, 1.20), (.185, 1.36), (.075, 1.47)]
    if sit:
        prof = [(.42, .02), (.44, .12), (.30, .30), (.20, .42), (.215, .62), (.185, .74), (.075, .85)]
    if kind == "woman":
        prof = [(.36, .02), (.32, .14), (.22, .62), (.155, .95), (.195, 1.18), (.165, 1.33), (.07, 1.44)]
    g.lathe(prof, "robe", 10, flat)
    if step or kind in ("walk", "carry", "pole"):                    # leading and trailing hem
        for q in (-1, 1):
            m = Matrix.Translation((q * .09, -.17 * s * q, 0)) @ Matrix.Rotation(.24 * s * q, 4, "X")
            g.lathe([(.13, .03), (.15, .30), (.13, .62)], "robe", 7, m)
            g.box((q * .09 - .05, -.17 * s * q - .15, 0), (q * .09 + .05, -.17 * s * q + .11, .09), "hair")
    g.lathe([(.18, .90 - drop), (.195, .93 - drop), (.195, 1.0 - drop), (.18, 1.03 - drop)], "cloth_gold" if kind != "guard" else "timber", 10, flat)
    H = 1.60 - drop
    ball(g, (0, -.015, H), (.088, .098, .118), "skin", segs=8, rings=6)
    if kind in ("walk", "carry", "sit"):
        g.lathe([(.30, H + .02), (.17, H + .11), (.03, H + .20)], "straw", 9)
    elif kind == "monk":
        g.tube([(.16, -.13, 1.36), (.05, -.17, 1.10), (-.10, -.17, .95)], .045, "cloth_gold", 5)
    elif kind == "guard":
        g.lathe([(.125, H + .02), (.11, H + .10), (.02, H + .24)], "iron", 8)
        g.lathe([(.23, .86), (.235, 1.05), (.215, 1.32)], "iron", 10, flat)
    else:
        ball(g, (0, .02, H + .035), (.098, .105, .105), "hair", segs=8, rings=5)
        ball(g, (0, .06, H + .15), .045, "hair", segs=6, rings=4)
    hand = {"stand": ((.10, -.24, 1.02), (-.10, -.24, 1.02)), "talk": ((.30, -.30, 1.22), (-.16, -.24, 1.0)), "carry": ((.20, -.14, 1.46), (-.20, -.14, 1.46)),
            "guard": ((.27, -.05, .86), (-.34, -.20, 1.22)), "sit": ((.12, -.28, .42), (-.12, -.28, .42)), "monk": ((.05, -.25, 1.16), (-.05, -.25, 1.16)),
            "parasol": ((.10, -.22, 1.18), (-.22, -.04, .86)), "pole": ((.24, -.24, 1.34), (-.25, .04, .88)), "woman": ((.08, -.24, 1.0), (-.08, -.24, 1.0))}.get(kind,
            ((.25, -.20 * s - .04, .90), (-.25, .20 * s - .04, .90)))
    for q, h in zip((1, -1), hand):
        sh = np.array([q * .19, 0, 1.33 - drop])
        el = (sh + h) / 2 + np.array([q * .09, .05, -.06])
        g.tube([sh, el, np.array(h)], [.072, .080, .088], "robe", 6)
        ball(g, h, .040, "skin", segs=6, rings=4)
    if kind == "carry":
        g.lathe([(.05, 1.42), (.30, 1.46), (.36, 1.72), (.30, 1.78), (.02, 1.80)], "straw", 9, Matrix.Translation((0, .26, -.42)))
        ball(g, (0, .26, 1.42), (.28, .24, .16), "sack", segs=8, rings=4)
    if kind == "guard":
        g.tube([(-.36, -.22, .02), (-.36, -.22, 2.45)], .020, "timber", 5)
        g.lathe([(.045, 2.45), (.05, 2.55), (.005, 2.85)], "iron", 5, Matrix.Translation((-.36, -.22, 0)))
    if kind == "monk":
        g.tube([(.34, -.12, .0), (.30, -.16, 1.75)], .018, "timber", 5)
    if kind == "parasol":
        g.tube([(.10, -.22, 1.05), (.12, -.10, 2.15)], .013, "timber", 4)
        g.lathe([(.68, 1.93), (.38, 2.08), (.03, 2.17)], "stall", 12, Matrix.Translation((.12, -.10, 0)))
    if kind == "pole":                                                # shoulder pole with two baskets
        g.tube([(.18, -1.0, 1.36), (.18, 0, 1.47), (.18, 1.0, 1.36)], .022, "timber_pale", 5)
        for y in (-.95, .95):
            for d in (-.16, .16):
                g.tube([(.18, y, 1.37), (.18 + d, y, .62)], .008, "sack", 3)
            g.lathe([(.14, .30), (.24, .55), (.25, .62), (.05, .68)], "straw", 9, Matrix.Translation((.18, y, 0)))
    return g.mesh(f"person.{kind}.{int(step * 4)}")


STILL = ["stand", "talk", "woman", "monk", "guard", "sit", "parasol"]
MOVING = ["walk", "carry", "pole"]


def _walkers():
    """Instances that travel along route curves by arc length, with four stride poses."""
    t = Tree("walkers")
    src = t.node("GeometryNodeObjectInfo", transform_space="ORIGINAL")
    src.name = "routes"
    s = t.math("ADD", t.attr("s0"), t.math("MULTIPLY", t.math("DIVIDE", t.frame, 24.0), t.attr("speed")))
    sc = t.node("GeometryNodeSampleCurve", mode="LENGTH", data_type="FLOAT")
    t.put(sc.inputs["Curves"], src.outputs["Geometry"])
    t.put(next(q for q in sc.inputs if q.name == "Length"), s)
    t.put(sc.inputs["Curve Index"], t.attr("route", "INT"))
    tan = t.node("ShaderNodeSeparateXYZ")
    t.put(tan.inputs[0], sc.outputs["Tangent"])
    sgn = t.math("SIGN", t.attr("speed"))
    yaw = t.math("ADD", t.math("ARCTAN2", t.math("MULTIPLY", tan.outputs[1], sgn), t.math("MULTIPLY", tan.outputs[0], sgn)), math.pi / 2)
    side = t.vec("SCALE", t.xyz(t.math("MULTIPLY", tan.outputs[1], -1.0), tan.outputs[0], 0.0), scale=t.attr("side"))
    bob = t.math("MULTIPLY", t.math("ABSOLUTE", t.math("SINE", t.math("MULTIPLY", s, 4.4))), .03)
    pos = t.vec("ADD", t.vec("ADD", sc.outputs["Position"], side), t.xyz(0.0, 0.0, bob))
    sp = t.node("GeometryNodeSetPosition")
    t.put(sp.inputs["Geometry"], t.i.outputs[0])
    t.put(sp.inputs["Position"], pos)
    ci = t.node("GeometryNodeCollectionInfo")
    ci.name = "poses"
    ci.inputs["Separate Children"].default_value = ci.inputs["Reset Children"].default_value = True
    inst = t.node("GeometryNodeInstanceOnPoints")
    inst.inputs["Pick Instance"].default_value = True
    # a pace covers about 0.7 m, so two make a full cycle of four poses
    pose = t.math("FLOORED_MODULO", t.math("FLOOR", t.math("MULTIPLY", t.math("ABSOLUTE", s), 4 / 1.4)), 4.0)
    t.put(inst.inputs["Points"], sp.outputs[0])
    t.put(inst.inputs["Instance"], ci.outputs[0])
    t.put(inst.inputs["Instance Index"], t.math("ADD", t.math("MULTIPLY", t.attr("kind", "INT"), 4.0), pose))
    e = t.node("FunctionNodeEulerToRotation")
    t.put(e.inputs[0], t.xyz(0.0, 0.0, yaw))
    t.put(inst.inputs["Rotation"], e.outputs[0])
    t.put(inst.inputs["Scale"], t.attr("size", "FLOAT_VECTOR"))
    t.put(t.o.inputs[0], inst.outputs[0])
    return t.g, src, ci


def _points(name, pos, coll="life", **attrs):
    me = bpy.data.meshes.new(name)
    pos = np.asarray(pos, np.float32).reshape(-1, 3)
    me.vertices.add(len(pos))
    me.vertices.foreach_set("co", pos.ravel())
    for k, v in attrs.items():
        v = np.asarray(v)
        kind = "FLOAT_VECTOR" if v.ndim == 2 else "INT" if v.dtype.kind == "i" else "FLOAT"
        v = np.ascontiguousarray(v, np.int32 if kind == "INT" else np.float32).ravel()
        me.attributes.new(k, kind, "POINT").data.foreach_set("vector" if kind == "FLOAT_VECTOR" else "value", v)
    o = bpy.data.objects.new(name, me)
    core.collection(coll).objects.link(o)
    return o


def _library(name, meshes):
    lib = bpy.data.collections.new(name)
    for k, me in enumerate(meshes):
        lib.objects.link(bpy.data.objects.new(f"{name}.{k:03d}", me))
    return lib


class Crowd:
    """Standing people, each checked by a ray against the real floor so nobody floats or stands in a wall."""

    def __init__(self, dg, rng):
        self.dg, self.rng, self.rows = dg, rng, []

    def put(self, x, y, z, yaw, kind, reach=2.5, tol=1.2):
        ok, hit, n, *_ = bpy.context.scene.ray_cast(self.dg, Vector((x, y, z + reach)), Vector((0, 0, -1)), distance=reach + tol)
        if not ok or n.z < .6 or hit.z < 1.0 or abs(hit.z - z) > tol:
            return False
        for a in (0, 2.1, 4.2):                                      # elbow room
            if bpy.context.scene.ray_cast(self.dg, hit + Vector((0, 0, 1.0)), Vector((math.cos(a), math.sin(a), 0)), distance=.45)[0]:
                return False
        self.rows.append((*hit, yaw, STILL.index(kind)))
        return True

    def group(self, x, y, z, n, spread=1.1, kinds=("stand", "talk", "woman", "monk", "talk"), tol=1.2):
        """People in talk: a loose ring facing its middle."""
        a0 = self.rng.uniform(0, TAU)
        for i in range(n):
            a = a0 + TAU * i / n + self.rng.normal(0, .25)
            r = spread * self.rng.uniform(.7, 1.15) * (.6 + n * .11)
            self.put(x + math.cos(a) * r, y + math.sin(a) * r, z, a - math.pi / 2 + self.rng.normal(0, .25), self.rng.choice(kinds), tol=tol)

    def done(self):
        q = np.array(self.rows)
        s = np.random.default_rng(5).uniform(.92, 1.07, len(q))
        scatter("people", [person(k) for k in STILL], q[:, :3], q[:, 3], s, q[:, 4].astype(int), coll="life")
        return len(q)


def inside(poly, p):
    return lm._edge_dist(np.asarray(poly, float), np.array([p[0]]), np.array([p[1]]))[0] < 0


def people(dg, draft):
    rng = np.random.default_rng(83)
    crowd = Crowd(dg, rng)
    # Areas: knots of talkers, loners at the edge looking out
    for poly, z in lm.ANCHOR["areas"]:
        poly = np.asarray(poly, float)
        lo, hi = poly.min(0), poly.max(0)
        size = abs(np.sum(poly[:, 0] * np.roll(poly[:, 1], -1) - poly[:, 1] * np.roll(poly[:, 0], -1))) / 2
        for _ in range(int(np.clip(size / 55, 1, 16))):
            p = rng.uniform(lo, hi)
            if inside(poly, p):
                h = z if z is not None else float(core.ground(*p))
                crowd.group(*p, h, int(rng.choice((1, 2, 3, 4, 5), p=(.15, .3, .3, .15, .1))))
    # Stall keepers and customers
    for x, y, z, yaw in lm.ANCHOR["stalls"]:
        f = np.array([math.sin(yaw), -math.cos(yaw)])
        s = np.array([math.cos(yaw), math.sin(yaw)])
        crowd.put(*(np.array([x, y]) - f * .5 + s * .3), z, yaw, "stand")
        for _ in range(rng.integers(1, 4)):
            p = np.array([x, y]) + f * rng.uniform(2.0, 3.1) + s * rng.uniform(-1.3, 1.3)
            crowd.put(*p, z, yaw + math.pi + rng.normal(0, .35), rng.choice(("woman", "stand", "talk", "parasol")))
    # Guards in pairs at thresholds, and a company drawn up in the forecourt
    T, F = core.STAIR["top"], core.STAIR["foot"]
    for x, y, z, yaw in ((-3.0, -153.4, 46, 0), (3.0, -153.4, 46, 0), (-2.6, -136, 46, math.pi), (2.6, -136, 46, math.pi), (34.4, -223.4, 4, 0), (41.6, -223.4, 4, 0),
                         (122.5, -227.6, 34, .1), (129.5, -227.0, 34, .1)):
        crowd.put(x, y, z, yaw, "guard", tol=2.5)
    try:
        import architecture
        z = architecture.FORE_Z
        for i in range(8):
            for j in range(5):
                crowd.put(24 + i * 1.7, -134 + j * 1.9, z, math.pi / 2, "guard")
        for k in range(26):
            crowd.put(*(rng.uniform((-24, -132), (22, -120))), z, rng.uniform(0, TAU), rng.choice(("monk", "stand", "woman")))
        spots = architecture.ROOF_SPOTS
        for i in rng.permutation(len(spots))[:34]:
            x, y, z = spots[i]
            crowd.group(x + rng.uniform(-5, 5), y + rng.uniform(-4, 4), z, int(rng.integers(1, 5)))
        for x0, y0, x1, y1, z in architecture.COURTS.values():
            for _ in range(5):
                crowd.group(rng.uniform(x0 + 3, x1 - 3), rng.uniform(y0 + 3, y1 - 3), z, int(rng.integers(2, 6)), kinds=("monk", "monk", "talk", "sit"))
        for x, y, z in architecture.FLAG_POINTS[::5]:                  # watchers behind roof parapets
            crowd.group(x + rng.uniform(-4, 4), y + rng.uniform(-4, 4), z - 3, 2, tol=3.0)
    except (ImportError, AttributeError):
        pass
    n = crowd.done()
    # Travellers
    routes = [(np.asarray(q, float), w) for q, w in lm.ANCHOR["routes"] if len(q) > 1]
    cu = bpy.data.curves.new("routes", "CURVE")
    cu.dimensions = "3D"
    rows = []
    for k, (q, w) in enumerate(routes):
        sp = cu.splines.new("POLY")
        sp.points.add(len(q) - 1)
        sp.points.foreach_set("co", np.c_[q, np.ones(len(q))].ravel())
        L = float(np.linalg.norm(np.diff(q, axis=0), axis=1).sum())
        stair = w > 3.5
        count = int(np.clip(L / (1.5 if stair else 7.0), 1, 60))
        while count > 0:
            m = min(int(rng.choice((1, 2, 3, 5), p=(.35, .35, .2, .1))), count)   # companions share pace and way
            v = rng.uniform(.75, 1.1) * rng.choice((-1, 1)) * (.62 if stair else 1)
            if abs(v) * SHOT > L * .7:
                v *= L * .7 / (abs(v) * SHOT)
            travel = v * SHOT
            s0 = rng.uniform(max(0, -travel) + .5, L - max(0, travel) - .5)
            lane = rng.uniform(-w, w) * .85
            for _ in range(m):
                rows.append((k, np.clip(s0 + rng.normal(0, .8), .3 + max(0, -travel), L - .3 - max(0, travel)), v, np.clip(lane + rng.normal(0, .7), -w, w),
                             int(rng.choice(3, p=(.62, .2, .18))), rng.uniform(.93, 1.07)))
            count -= m
    ro = bpy.data.objects.new("routes", cu)
    core.collection("life").objects.link(ro)
    ro.hide_render = True
    a = np.array(rows)
    o = _points("walkers", np.zeros((len(a), 3)), route=a[:, 0].astype(int), s0=a[:, 1], speed=a[:, 2], side=a[:, 3], kind=a[:, 4].astype(int), size=np.repeat(a[:, 5:6], 3, 1),
                tint=np.random.default_rng(7).uniform(0, .999, len(a)))
    g, src, ci = _walkers()
    src.inputs["Object"].default_value = ro
    poses = [person(k, (p + .5) / 4) for k in MOVING for p in range(4)]
    for me in poses:
        for i, q in enumerate(me.materials):
            if q.name == "robe":
                me.materials[i] = materials.get("robe_walk")
    ci.inputs["Collection"].default_value = _library("walkers.src", poses)
    o.modifiers.new("walk", "NODES").node_group = g
    return n, len(a)


# ---- Market --------------------------------------------------------------------------------------------------------------------
def stalls():
    rng = np.random.default_rng(37)
    out = []
    for k in range(4):
        g = Geo()
        w, d = 3.4, 2.2
        for x in (-w / 2, w / 2):
            bar(g, (x, -d / 2, 0), (x, -d / 2, 2.25), .09, .09, "timber")
            bar(g, (x, d / 2, 0), (x, d / 2, 2.9), .09, .09, "timber")
        U, V = np.meshgrid(np.linspace(-1, 1, 9), np.linspace(0, 1, 6))
        g.grid(np.stack([U * (w / 2 + .3), d / 2 + .2 - V * (d + 1.0), 2.95 - .85 * V - .10 * np.sin(np.pi * V) - .05 * np.cos(U * 6) * V], -1), "stall")
        x = np.linspace(-w / 2 - .3, w / 2 + .3, 13)                  # scalloped valance
        y0 = d / 2 + .2 - d - 1.0
        g.grid(np.stack([np.stack([x, np.full(13, y0), np.full(13, 2.10)], -1), np.stack([x, np.full(13, y0 - .02), 1.86 + .07 * (np.arange(13) % 2)], -1)]), "cloth_white")
        g.box((-w / 2, -d / 2 - .1, .0), (w / 2, -d / 2 + .75, .82), "timber_pale")
        g.box((-w / 2 - .05, -d / 2 - .2, .82), (w / 2 + .05, -d / 2 + .8, .90), "stall")
        for i in range(26):
            m = ("clay", "cloth_gold", "cloth_green", "cloth_red", "sack", "bloom")[(i // 5 + k) % 6]
            ball(g, (-w / 2 + .25 + (i % 13) * .245, -d / 2 + .1 + (i // 13) * .38 + rng.uniform(-.05, .05), .98), (.13, .13, .11), m, segs=6, rings=4)
        for s in (-1, 1):
            ball(g, (s * w * .42, y0 + .1, 1.72), (.15, .15, .19), "lamp", segs=8, rings=5)
        out.append(g.mesh(f"stall.{k}"))
    p = lm.ANCHOR["stalls"]
    if p:
        q = np.array(p)
        scatter("stalls", out, q[:, :3], q[:, 3] + rng.normal(0, .05, len(q)), rng.uniform(.92, 1.05, len(q)), rng.integers(0, 4, len(q)), coll="life")


# ---- Boats ------------------------------------------------------------------------------------------------------------------------
def hull(g, L, B, D, draft, bow=1.0, stern=.45, paint="hull"):
    """Clinker hull along +X (bow), waterline at z = 0, with thwarts, bottom boards and a raked stem."""
    n, k = 29, 15
    t = np.linspace(-1, 1, n)
    beam = B / 2 * np.where(t < 0, (1 - np.abs(t) ** 3.2 * .62), (1 - np.abs(t) ** 2.3) ** .82 + .012)
    sheer = D * (1 + np.where(t > 0, bow, stern) * np.abs(t) ** 2.6)
    keel = -draft + (draft + D * .75) * np.abs(np.clip(t * np.where(t > 0, 1.0, .92), -1, 1)) ** 5
    x = t * L / 2 + np.where(t > 0, .04 * L * t ** 3, 0)
    a = np.linspace(-math.pi / 2, math.pi / 2, k)

    def shell(shrink, up):
        y = np.sign(np.sin(a)) * np.abs(np.sin(a)) ** .72 * np.maximum(beam - shrink, .005)[:, None]
        z = (keel + up)[:, None] + (sheer - keel - up * .3)[:, None] * (1 - np.cos(a) ** 1.15)
        return np.stack([np.broadcast_to(x[:, None], y.shape), y, z], -1)
    out, inn = shell(0, 0), shell(.07, .10)
    g.grid(out, paint)
    g.grid(inn[:, ::-1], "timber_pale")
    for j in (0, 3, 5):                                               # rail and rubbing strakes
        for q in (j, k - 1 - j):
            g.tube(out[:, q] * (1, 1.012, 1) + (0, 0, .03 if j == 0 else 0), .07 if j == 0 else .035, "timber", 5)
    g.box((x[2], -B * .30, keel[n // 2] + .28), (x[-7], B * .30, keel[n // 2] + .34), "timber_pale")
    for q in (6, 11, 17, 21):
        bar(g, (x[q], -beam[q] * .97, sheer[q] - .24), (x[q], beam[q] * .97, sheer[q] - .24), .28, .07, "timber_pale")
    tip = out[-1, k // 2]
    s = L / 12
    g.tube([tip + (-.5 * s, 0, -.9 * s), (x[-1] + .06 * s, 0, sheer[-1] - .1 * s), (x[-1] + .42 * s, 0, sheer[-1] + .75 * s), (x[-1] + .34 * s, 0, sheer[-1] + 1.35 * s)], [.13 * s, .14 * s, .11 * s, .05 * s], "hull_paint", 7)
    ball(g, (x[-1] + .33 * s, 0, sheer[-1] + 1.42 * s), .13 * s, "gilt", segs=8, rings=5)
    return lambda u: (float(np.interp(u, t, x)), float(np.interp(u, t, sheer)), float(np.interp(u, t, beam)))


def sail(c, tack, peak, clew, mat="sail", belly=.16, rows=13, cols=11, battens=6):
    """Three-cornered curved sail like the sketch's: a leaning yard from tack to peak, the leech drawn in to the clew."""
    tack, peak, clew = (np.array(q, float) for q in (tack, peak, clew))
    U, V = np.meshgrid(np.linspace(0, 1, cols), np.linspace(0, 1, rows))
    luff = tack + (peak - tack) * V[..., None]
    leech = clew + (peak - clew) * (V ** .92)[..., None] - np.array([1.0, 0, 0]) * (np.sin(np.pi * V) * -.07 * np.linalg.norm(peak - clew))[..., None]
    p = luff + (leech - luff) * U[..., None]
    w = np.linalg.norm(leech - luff, axis=-1)
    nrm = np.array([0, 1.0, 0])
    p = p + nrm * (belly * w * np.sin(np.pi * U ** .8) * (.55 + .45 * np.sin(np.pi * np.clip(V + .15, 0, 1))))[..., None]
    p = p + np.array([0, 0, -.05]) * (np.sin(np.pi * U) * (V < .01) * w)[..., None]
    amp = nrm * (np.sin(np.pi * U) * .05 * w)[..., None]
    c.cloth(p, lm._quads(rows, cols, True), mat, amp.reshape(-1, 3), (U * .5 + V * .3).ravel(), 6)
    for i in np.linspace(2, rows - 3, battens).astype(int):            # sewn bands
        q = p[i] + nrm * .02
        c.cloth(np.stack([q, q + (0, .01, .14)]), lm._quads(2, cols, True), "timber_pale", np.concatenate([amp[i]] * 2), np.concatenate([U[i] * .5 + V[i] * .3] * 2), 6)
    c.tube(p[:, 0] + (peak - tack) * np.linspace(-.02, .05, rows)[:, None], np.linspace(.10, .05, rows), "timber", 6)
    return p


def boat_large(hero=True):
    c = Cloth()
    L = 17.0
    at_ = hull(c, L, 4.6, 1.25, .75, 1.15, .95, "hull")
    x0, s0, _ = at_(.12)
    c.tube([(x0, 0, -.2), (x0 + .15, 0, 6), (x0 - .1, 0, 12.4)], [.19, .16, .08], "timber", 8)
    p = sail(c, (x0 + 5.6, -.25, 2.3), (x0 - 1.4, -.1, 13.6), (x0 - 6.1, .9, 2.1))
    for a, b in (((x0 - .1, 0, 12.2), (at_(.97)[0], 0, at_(.97)[1])), ((x0 - .1, 0, 12.2), (at_(-.97)[0], 0, at_(-.97)[1])), ((x0, 0, 10.5), (x0 - 1.6, 2.1, 1.3)), ((x0, 0, 10.5), (x0 - 1.6, -2.1, 1.3)), (tuple(p[0, -1]), (at_(-.86)[0], .8, at_(-.86)[1]))):
        c.tube([a, b], .022, "sack", 3)
    # after shelter of matting on hoops, steering oar, cargo
    xs = np.linspace(at_(-.72)[0], at_(-.30)[0], 7)
    a = np.linspace(0, math.pi, 11)
    c.grid(np.stack([np.stack([np.full(11, x), 1.55 * np.cos(a), 1.35 + 1.65 * np.sin(a) ** .8 + .03 * (i % 2)], -1) for i, x in enumerate(xs)]), "straw")
    for x in xs[[0, 3, 6]]:
        c.tube([(x, 1.58 * math.cos(q), 1.36 + 1.68 * math.sin(q) ** .8) for q in a], .05, "timber", 5)
    c.tube([(at_(-.9)[0], .4, 2.6), (at_(-1)[0] - 1.6, .7, .2), (at_(-1)[0] - 2.4, .8, -.8)], [.05, .06, .05], "timber", 6)
    for q, (y, m) in enumerate(((-.8, "sack"), (.1, "timber_pale"), (.8, "sack"), (-.4, "cloth_blue"))):
        ball(c, (x0 + 1.4 + (q % 2) * .8, y, .75), (.5, .42, .42), m, segs=8, rings=5)
    for i, (u, y, k) in enumerate(((-.82, .3, "walk"), (-.2, -.9, "talk"), (-.12, .8, "stand"), (.34, -.6, "talk"), (.42, .55, "woman"), (.66, 0, "stand"))):
        lm_person(c, u and at_(u)[0], y, .15 if abs(u) < .75 else .7, k, i)
    pennant(c, (x0 - .1, 0, 12.6), 2.6, "cloth_red")
    return c


def lm_person(c, x, y, z, kind, i):
    """Merge a figure into a boat; robes there take plain cloth colours."""
    me = person(kind)
    v = np.empty(len(me.vertices) * 3)
    me.vertices.foreach_get("co", v)
    yaw = (1.4, 3.0, .4, 4.4, 5.3, 1.6)[i % 6]
    names = [m.name for m in me.materials]
    by = {}
    for p in me.polygons:
        by.setdefault(names[p.material_index], []).append(tuple(p.vertices))
    v = v.reshape(-1, 3)
    for name, f in by.items():
        k = np.unique(np.concatenate([np.array(q) for q in f]))
        new = {int(o): j for j, o in enumerate(k)}
        c.add(v[k], [tuple(new[int(o)] for o in q) for q in f], ("cloth_red", "cloth_blue", "timber", "cloth_gold", "cloth_white", "cloth_green")[i % 6] if name == "robe" else name, True, xf=at(x, y, z, yaw))


def pennant(c, p, length, mat):
    U, V = np.meshgrid(np.linspace(0, 1, 9), np.array([-1.0, 1.0]))
    q = np.stack([-U * length * .9, U * length * .35 + .12 * np.sin(U * 7), V * .30 * (1 - U * .9) - .25 * U ** 2], -1) + p
    c.cloth(q, lm._quads(2, 9, False), mat, np.stack([U * 0, U * .28, U * .10], -1).reshape(-1, 3), (-U * 1.1).ravel(), 26)


def boat_small(kind):
    c = Cloth()
    L = (7.5, 9.5, 6.2)[kind]
    at_ = hull(c, L, L * .27, .72, .38, 1.0, .6, ("hull", "hull_paint", "hull")[kind])
    if kind == 1:                                                     # fishing lugger with one tan sail
        x0 = at_(.15)[0]
        c.tube([(x0, 0, 0), (x0, 0, 7.6)], [.10, .05], "timber", 6)
        sail(c, (x0 + 2.8, -.15, 1.4), (x0 - .7, 0, 8.4), (x0 - 3.1, .5, 1.3), "sail", .15, 10, 8, 4)
        for b in (at_(.95), at_(-.95)):
            c.tube([(x0, 0, 7.4), (b[0], 0, b[1])], .015, "sack", 3)
    elif kind == 0:                                                   # ferry with a mat awning
        xs = np.linspace(at_(-.45)[0], at_(.25)[0], 5)
        a = np.linspace(0, math.pi, 9)
        c.grid(np.stack([np.stack([np.full(9, x), .9 * np.cos(a), .75 + 1.15 * np.sin(a) ** .8], -1) for x in xs]), "straw")
    c.tube([(at_(-.8)[0], .25, 1.3), (at_(-1)[0] - 1.3, .5, -.4)], .035, "timber", 5)
    lm_person(c, at_(-.74)[0], .1, .15, "walk", kind)
    lm_person(c, at_(.55)[0], 0, .05, "sit", kind + 2)
    for k in range(3):
        ball(c, (at_(.05 + k * .12)[0], .25 * (-1) ** k, .25), (.30, .26, .22), ("sack", "straw", "clay")[k], segs=7, rings=4)
    return c


def wake(L, B):
    """Two foam arms and a churned track, `above` fading astern."""
    g = Geo()
    for s in (-1, 1):
        U, V = np.meshgrid(np.linspace(0, 1, 26), np.linspace(-1, 1, 5))
        x = L * .46 - U * L * 3.4
        g.grid(np.stack([x, s * (.25 * B * np.minimum(1, U * 8) + U * L * .62) + V * (.25 + U * L * .10), np.full(U.shape, .16)], -1), "wake", True, 1 - V ** 2, (1 - U) ** 1.6)
    U, V = np.meshgrid(np.linspace(0, 1, 26), np.linspace(-1, 1, 7))
    g.grid(np.stack([-L * .42 - U * L * 3.0, V * B * (.34 + .45 * U), np.full(U.shape, .13)], -1), "wake", True, 1 - V ** 2, .8 * (1 - U) ** 1.3)
    return g.mesh("wake")


def boats():
    rng = np.random.default_rng(53)
    protos = {}

    def ship(name, x, y, yaw, speed=0.0, size=1.0):
        if name not in protos:
            c = boat_large() if name == "large" else boat_small(int(name[-1]))
            o = c.obj(f"boat.{name}")
            protos[name] = o
        else:
            src = protos[name]
            o = src.copy()                                            # shares the mesh, own motion
            core.collection("life").objects.link(o)
        o.scale = (size,) * 3
        o.rotation_euler = (0, 0, yaw)
        ph, k = rng.uniform(0, TAU), 1 / size
        a = 1.0 if speed else .5
        w = TAU / LOOP
        vx, vy = math.cos(yaw) * speed / 24, math.sin(yaw) * speed / 24
        for path, i, e in (("location", 0, f"{x:.3f}+frame*{vx:.6f}"), ("location", 1, f"{y:.3f}+frame*{vy:.6f}"),
                           ("location", 2, f"{-.04:.3f}+{.13 * a:.3f}*sin(frame*{w * 7:.6f}+{ph:.3f})+{.06 * a:.3f}*sin(frame*{w * 11:.6f}+{ph * 2:.3f})"),
                           ("rotation_euler", 0, f"{(.07 if speed else 0):.3f}+{.045 * a * k:.4f}*sin(frame*{w * 6:.6f}+{ph + 1:.3f})"),
                           ("rotation_euler", 1, f"{.028 * a * k:.4f}*sin(frame*{w * 7:.6f}+{ph + 2:.3f})")):
            o.driver_add(path, i).driver.expression = e
        if speed:
            L, B = {"large": (17, 4.6), "small0": (7.5, 2.0), "small1": (9.5, 2.6), "small2": (6.2, 1.7)}[name]
            if f"wake.{name}" not in protos:
                protos[f"wake.{name}"] = wake(L, B)
            q = bpy.data.objects.new(f"wake.{o.name}", protos[f"wake.{name}"])
            core.collection("life").objects.link(q)
            q.rotation_euler, q.scale = (0, 0, yaw), (size, size, 1)
            for i, e in ((0, f"{x:.3f}+frame*{vx:.6f}"), (1, f"{y:.3f}+frame*{vy:.6f}")):
                q.driver_add("location", i).driver.expression = e
        return o
    ship("large", -140, -292, .22, 1.5)
    # moored in the basin, along jetties and the mole
    for name, x, y, yaw in (("small0", -28.2, -247, 1.6), ("small2", -19.8, -244, -1.5), ("small1", 31.6, -246, 1.55), ("small0", 40.2, -248, 1.65), ("small2", 40.0, -240.8, -1.5),
                            ("small1", -42.2, -262, 1.5), ("small2", -42.6, -274, -1.6), ("small0", -4.5, -239.0, .06), ("small0", 26, -262, .5)):
        ship(name, x, y, yaw, 0, rng.uniform(.95, 1.1))
    # under way round the island, only where there is depth ahead
    n = 0
    for name, x, y, yaw, v in (("small1", 44, -298, 2.6, 1.1), ("small1", -30, -398, .5, 1.2), ("small0", 180, -345, 2.9, .8), ("small1", -238, -410, 1.1, 1.2), ("small2", -376, -90, 1.9, .7),
                               ("small1", -418, 40, .9, 1.2), ("small1", 432, -330, 2.2, 1.2), ("large", 455, 8, 3.25, 1.3), ("small0", 330, -24, 3.1, .7), ("small1", 392, 236, 3.9, 1.1),
                               ("small2", 100, 384, .2, .7), ("small1", -236, 330, 4.2, 1.0), ("small0", 90, -300, 2.0, .7), ("small2", -330, 60, 4.6, .6), ("small1", 560, -120, 2.7, 1.2)):
        s = np.linspace(-8, v * 40 + 8, 14)
        if float(np.max(core.ground(x + math.cos(yaw) * s, y + math.sin(yaw) * s))) < -1.2:
            ship(name, x, y, yaw, v, rng.uniform(.95, 1.15) if name != "large" else .85)
            n += 1
    return n


# ---- Birds ------------------------------------------------------------------------------------------------------------------------------
def bird(flap, span, body, tip, neck=0.0):
    """Bird flying towards -Y; flap in -1..1 lifts the wings, the hand lagging behind the arm."""
    g = Geo()
    s = span / 2
    ball(g, (0, 0, 0), (span * .055, span * .19, span * .05), body, segs=8, rings=6)
    ball(g, (0, -span * (.19 + neck), span * .015), (span * .034, span * .055, span * .036), body, segs=6, rings=4)
    if neck:
        g.tube([(0, -span * .12, 0), (0, -span * (.19 + neck), .01 * span)], span * .016, body, 5)
        g.tube([(0, span * .15, 0), (0, span * .40, -.01 * span)], span * .008, tip, 4)
    g.add([(-.03 * span, .15 * span, 0), (.03 * span, .15 * span, 0), (.06 * span, .27 * span, 0), (-.06 * span, .27 * span, 0)], [(0, 1, 2, 3)], body)
    a1, a2 = .10 + .55 * flap, -.12 + .45 * flap - .35 * (1 - abs(flap)) * .5
    for q in (-1, 1):
        p1 = np.array([q * s * .48 * math.cos(a1), -s * .06, s * .48 * math.sin(a1)])
        p2 = p1 + np.array([q * s * .52 * math.cos(a2), s * .16, s * .52 * math.sin(a2)])
        r = np.array([q * span * .04, -s * .10, .02 * span])
        t = p1 + (p2 - p1) * .62
        v = [r, p1, p1 + (0, s * .25, 0), r + (0, s * .30, 0), t, t + (0, s * .15, 0), p2]
        f = [(0, 1, 2, 3), (1, 4, 5, 2)]
        g.add(v, f if q < 0 else [k[::-1] for k in f], body, True)
        g.add([v[4], v[6], v[5]], [(0, 1, 2) if q < 0 else (2, 1, 0)], tip)
    return g.mesh(f"bird.{body}.{flap:.2f}")


def _flock():
    """Circling flight: closed Lissajous paths, banking inwards, alternating glides and wing beats."""
    t = Tree("flock")
    A = t.attr
    turn = t.math("ADD", t.math("MULTIPLY", t.math("DIVIDE", t.frame, LOOP), A("laps")), A("phase"))
    a = t.math("MULTIPLY", turn, TAU)
    b = t.math("ADD", t.math("MULTIPLY", a, 2.0), A("wob"))
    r = t.math("ADD", A("radius"), t.math("MULTIPLY", t.math("SINE", b), t.math("MULTIPLY", A("radius"), .13)))
    off = t.xyz(t.math("MULTIPLY", t.math("COSINE", a), r), t.math("MULTIPLY", t.math("MULTIPLY", t.math("SINE", a), r), A("oval")),
                t.math("MULTIPLY", t.math("SINE", t.math("ADD", b, 1.0)), A("rise")))
    sp = t.node("GeometryNodeSetPosition")
    t.put(sp.inputs["Geometry"], t.i.outputs[0])
    t.put(sp.inputs["Offset"], off)
    ci = t.node("GeometryNodeCollectionInfo")
    ci.name = "poses"
    ci.inputs["Separate Children"].default_value = ci.inputs["Reset Children"].default_value = True
    inst = t.node("GeometryNodeInstanceOnPoints")
    inst.inputs["Pick Instance"].default_value = True
    beat = t.math("FLOORED_MODULO", t.math("FLOOR", t.math("MULTIPLY", t.math("ADD", t.math("DIVIDE", t.frame, LOOP), A("phase")), t.math("MULTIPLY", A("beats"), 8.0))), 8.0)
    glide = t.math("GREATER_THAN", t.wave(3.0, A("wob")), A("lazy"))
    pose = t.math("MULTIPLY", beat, t.math("SUBTRACT", 1.0, glide))
    sgn = t.math("SIGN", A("laps"))
    vx, vy = t.math("MULTIPLY", t.math("MULTIPLY", t.math("SINE", a), -1.0), sgn), t.math("MULTIPLY", t.math("MULTIPLY", t.math("COSINE", a), sgn), A("oval"))
    yaw = t.math("ADD", t.math("ARCTAN2", vy, vx), math.pi / 2)
    e = t.node("FunctionNodeEulerToRotation")
    t.put(e.inputs[0], t.xyz(0.0, t.math("MULTIPLY", sgn, .32), yaw))
    t.put(inst.inputs["Points"], sp.outputs[0])
    t.put(inst.inputs["Instance"], ci.outputs[0])
    t.put(inst.inputs["Instance Index"], pose)
    t.put(inst.inputs["Rotation"], e.outputs[0])
    t.put(inst.inputs["Scale"], A("size", "FLOAT_VECTOR"))
    t.put(t.o.inputs[0], inst.outputs[0])
    return t.g, ci


def birds():
    rng = np.random.default_rng(61)
    # Laps are per 600 frames and set the airspeed (10-18 m/s); a part lap flies on past frame 600 instead of looping.
    beat = [0.0, .55, .95, .60, .05, -.5, -.8, -.45]                    # pose 0 is the glide
    total = 0
    for name, n, c, spread, radius, laps, beats, lazy, span, mats, neck in (
            ("gulls_harbour", 34, (-62, -262, 34), (30, 24, 12), (22, 46), 1, 44, .35, 1.5, ("gull", "gull_tip"), 0),
            ("gulls_crown", 24, (20, -30, 176), (30, 26, 14), (52, 104), .45, 38, .30, 1.6, ("gull", "gull_tip"), 0),
            ("cranes", 9, (-40, -60, 214), (5, 5, 3), (205, 232), .27, 24, .55, 2.6, ("gull", "gull_tip"), .17),
            ("kites", 5, (30, 250, 120), (30, 30, 16), (34, 70), .6, 22, -.55, 2.0, ("raptor", "raptor"), 0)):
        pos = np.array(c) + rng.normal(0, 1, (n, 3)) * spread
        phase = rng.uniform(0, 1, n)
        rad = rng.uniform(*radius, n)
        if name == "cranes":                                            # one skein, in a loose V
            k = np.arange(n) - n // 2
            pos = np.array(c) + np.c_[np.zeros(n), np.zeros(n), np.abs(k) * .5]
            phase, rad = .30 + np.abs(k) * .0032 + rng.normal(0, .0004, n), 218 + k * 3.4
        way = np.where(rng.random(n) < .75, 1, -1) if name != "cranes" else np.ones(n)
        o = _points(name, pos, laps=(laps * way).astype(float), phase=phase, wob=rng.uniform(0, 1, n) if name != "cranes" else np.full(n, .2), radius=rad,
                    oval=rng.uniform(.6, .95, n) if name != "cranes" else np.full(n, .86), rise=rng.uniform(2, 7, n) if name != "cranes" else np.full(n, 5.0),
                    beats=np.full(n, float(beats)), lazy=np.full(n, lazy), size=np.repeat(rng.uniform(.88, 1.12, n)[:, None], 3, 1))
        g, ci = _flock()
        ci.inputs["Collection"].default_value = _library(f"{name}.src", [bird(f, span, *mats, neck) for f in beat])
        o.modifiers.new("fly", "NODES").node_group = g
        total += n
    return total


def build(draft=False):
    s = bpy.context.scene
    s.frame_start, s.frame_end, s.render.fps = 1, 600, 24
    dg = bpy.context.evaluated_depsgraph_get()
    lines = flags(dg)
    still, moving = people(dg, draft)
    stalls()
    b = boats()
    print(f"BUILT life: {lines} flag lines, {still} standing, {moving} walking, {b} boats under way, {birds()} birds")
