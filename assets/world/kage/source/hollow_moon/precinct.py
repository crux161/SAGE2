"""The golden precinct: court wall and gates, court floor with its red drawing, dais, and the southern phoenix terrace.

survey and the island views: SPEC 1.2 to 1.5, 3.1 to 3.3 and the altar base of 5.2 (the bird and the kirin are beasts.py's).
silhouette: the south wall and gatehouse 7 m lower, plus the collection SILHOUETTE_2 of SPEC 3.4.

Roofs are laid tile by tile. `Slope` is one roof plane in plan coordinates (u along the eave, w outwards) with concave
pitch and lifted corners; `roof` joins four of them into a skirt, hipped or gable-and-hip roof, `wall` runs two of them
along a mitred polyline. Everything with more than a few hundred faces goes through `Tiles`, which keeps arrays.
"""
import inspect
import math
import sys

import bpy
import numpy as np
from mathutils import Matrix

import materials
import plan
import sdf
from kit import COLL, Geo, Nodes, bezier, collection, extrude, material, mesh_from, object_from, sweep
from paint import DEEP, crease, edges, gilt, grey, lacquer, scan

UP = np.array([0.0, 0.0, 1.0])
SKYLINE = "SILHOUETTE_2"


# ---- Materials ------------------------------------------------------------------------------------------------------
def aged(n, c, size, share, dark, cracks=0.35):
    """Real stone's grain over the painted washes, and hairline cracks in some places. Returns colour and relief (0 to 1)."""
    photo, _, tall = scan(n, "rock_boulder_dry", size)
    photo, tall = grey(n, photo), grey(n, tall)
    c = n.mix(share, c, n.mix(1.0, c, n.mix(n.ramp(photo, 0.42, 0.80), (0.66, 0.66, 0.67), (1.72, 1.71, 1.68)), "MULTIPLY"))
    net = n.new("ShaderNodeTexVoronoi", feature="DISTANCE_TO_EDGE")
    bent = n.new("ShaderNodeVectorMath", operation="ADD")
    wobble = n.new("ShaderNodeTexNoise")
    wobble.inputs["Scale"].default_value, wobble.inputs["Detail"].default_value = 1.1, 5
    n.put(wobble.inputs["Vector"], n.pos)
    n.put(bent.inputs[0], n.pos)
    n.put(bent.inputs[1], wobble.outputs["Color"])
    n.put(net.inputs["Vector"], bent.outputs[0])
    net.inputs["Scale"].default_value = 0.30
    line = n.math("MULTIPLY", n.ramp(net.outputs["Distance"], 0.0015, 0.006, 1.0, 0.0), n.ramp(n.noise(0.23, 3), 0.52, 0.60))
    return n.mix(n.math("MULTIPLY", line, cracks), c, dark), n.math("SUBTRACT", tall, line)


def weathered(name, light, shade, stain, run=0.75, rough=0.8, bump=0.05, wear=0.3, foot=(0.05, 0.045, 0.04), top=9.0):
    """Rendered wall in broad brushed patches: rain runs below the eave (attribute below), damp above the foot (above)."""
    n = Nodes(name)
    broad = n.noise(0.09, 4, 0.55, n.scaled(1, 1, 0.55), warp=0.8)
    brush = n.noise(1.0, 4, 0.6, n.scaled(0.26, 0.26, 0.11), warp=0.6)
    runs = n.noise(1.0, 4, 0.62, n.scaled(1.1, 1.1, 0.045))
    c = n.mix(n.ramp(broad, 0.40, 0.60), light, shade)
    c = n.mix(n.ramp(brush, 0.52, 0.70, 0.0, 0.45), c, shade)
    wet = n.math("MULTIPLY", n.ramp(runs, 0.50, 0.66), n.ramp(n.attr("below"), 0.0, top, 1.0, 0.10))
    c = n.mix(n.math("MULTIPLY", wet, run), c, stain)
    damp = n.math("MULTIPLY", n.ramp(n.math("ADD", n.attr("above"), n.math("MULTIPLY", n.noise(0.4, 4), 3.0)), 1.2, 4.2, 1.0, 0.0), 0.6)
    c = n.mix(damp, c, stain)
    c = n.mix(n.ramp(crease(n, 1.4), 0.25, 0.9, 0.85, 0.0), c, foot)
    c = n.mix(n.math("MULTIPLY", edges(n), wear), c, tuple(min(q * 1.8, 0.9) for q in light))
    c, tall = aged(n, c, 4.5, 0.55, foot, 0.7)
    return n.done(c, rough, n.bump(tall, bump * 0.6, 1.0, n.bump(brush, bump)))


def ground(name, warm, cool, dirt, speck, washes=0.055, bump=0.012, north=None):
    """Pale paving in brushed washes; the attribute dirt darkens it along walls and steps, tone varies it slab by slab."""
    n = Nodes(name)
    wash = n.noise(1.0, 5, 0.58, n.scaled(washes, washes * 2.2, 1), warp=0.9)
    fine, grit = n.noise(0.9, 6, 0.68, warp=0.4), n.noise(7.0, 4, 0.7)
    if north:                                                               # the painted court cools towards the palace
        y = n.new("ShaderNodeSeparateXYZ")
        n.put(y.inputs[0], n.pos)
        far = n.ramp(n.math("ADD", y.outputs["Y"], n.math("MULTIPLY", wash, 60.0)), 85.0, 165.0)
        warm, cool = n.mix(far, warm, north[0]), n.mix(far, cool, north[1])
    c = n.mix(n.ramp(n.math("ADD", wash, n.math("MULTIPLY", n.attr("tone"), 0.16)), 0.44, 0.62), warm, cool)
    c = n.mix(n.ramp(fine, 0.54, 0.74, 0.0, 0.42), c, speck)
    c = n.mix(n.ramp(grit, 0.60, 0.80, 0.0, 0.25), c, dirt)
    near = n.ramp(n.math("ADD", n.attr("dirt"), n.math("MULTIPLY", n.math("SUBTRACT", fine, 0.5), 1.1)), 0.35, 1.0)
    c = n.mix(n.math("MULTIPLY", near, 0.75), c, dirt)
    c = n.mix(n.ramp(crease(n, 0.8), 0.2, 0.9, 0.7, 0.0), c, dirt)
    c, tall = aged(n, c, 6.0, 0.45, dirt, 0.6)
    r = n.math("ADD", 0.62, n.math("MULTIPLY", fine, 0.25))
    return n.done(c, r, n.bump(tall, bump * 2.0, 1.0, n.bump(fine, bump)))


def blocks(name, light, shade, stain, rough, bump=0.010):
    """Dressed stone in separate blocks: every block its own tone, cloudy mottling, water marks and worn arrises."""
    n = Nodes(name)
    own = n.new("ShaderNodeNewGeometry").outputs["Random Per Island"]
    cloud, vein, grit = n.noise(0.55, 5, 0.62, warp=1.4), n.noise(1.6, 6, 0.70, n.scaled(1, 1, 0.45), warp=2.2), n.noise(11.0, 4, 0.7)
    c = n.mix(n.ramp(n.math("ADD", n.math("MULTIPLY", own, 0.34), n.math("MULTIPLY", cloud, 0.66)), 0.34, 0.66), light, shade)
    c = n.mix(n.ramp(vein, 0.55, 0.74, 0.0, 0.55), c, stain)
    c = n.mix(n.ramp(grit, 0.58, 0.78, 0.0, 0.30), c, stain)
    c = n.mix(n.ramp(crease(n, 0.7), 0.2, 0.9, 0.8, 0.0), c, tuple(min(q, p) * 0.3 for q, p in zip(stain, shade)))
    c = n.mix(n.math("MULTIPLY", edges(n), 0.6), c, tuple(min(q * 1.7, 0.8) for q in light))
    c, tall = aged(n, c, 2.8, 0.6, tuple(q * 0.4 for q in stain))
    return n.done(c, n.math("ADD", rough - 0.1, n.math("MULTIPLY", vein, 0.25)), n.bump(tall, bump * 2.5, 1.0, n.bump(vein, bump)))


def lee(mat, shade, share=0.85, lo=-0.12, hi=0.62):
    """Paint the side away from the light. Every key in the island views stands in the west, and painting 3 draws whatever
    looks east almost black: walls, roof slopes and the right flank of each tile."""
    n = Nodes.__new__(Nodes)
    n.mat, n.t = mat, mat.node_tree
    base = n.t.nodes["Principled BSDF"].inputs["Base Color"]
    east = n.new("ShaderNodeSeparateXYZ")
    n.put(east.inputs[0], n.new("ShaderNodeNewGeometry").outputs["Normal"])
    n.put(base, n.mix(n.ramp(east.outputs["X"], lo, hi, 0.0, share), base.links[0].from_socket, shade))
    return mat


def pane(name, colour, rough, lit):
    n = Nodes(name)
    c = n.mix(n.ramp(n.noise(0.35, 4, 0.6, warp=1.0), 0.40, 0.66), colour, lit)
    return n.done(c, rough, None, 0.0, coat_weight=0.6, coat_roughness=0.06)


OWN = {
    "wall": lambda: lee(weathered("precinct.wall", (0.46, 0.325, 0.088), (0.330, 0.228, 0.062), (0.105, 0.070, 0.022), 0.7), (0.050, 0.042, 0.026), 0.80),
    "body": lambda: lee(weathered("precinct.body", (0.36, 0.235, 0.056), (0.225, 0.145, 0.036), (0.070, 0.043, 0.013), 0.75, wear=0.6), (0.045, 0.036, 0.020), 0.72),
    "foot": lambda: weathered("precinct.foot", (0.27, 0.215, 0.125), (0.17, 0.135, 0.085), (0.06, 0.05, 0.035), 0.3),
    "retaining": lambda: weathered("precinct.retaining", (0.36, 0.39, 0.375), (0.23, 0.255, 0.250), (0.085, 0.080, 0.062), 0.8, top=13.0),
    "tower": lambda: moonside(weathered("precinct.tower", (0.115, 0.088, 0.062), (0.070, 0.056, 0.043), (0.022, 0.019, 0.016), 0.8, wear=1.0, top=16.0), (0.125, 0.088, 0.045)),
    "trim": lambda: moonside(weathered("precinct.trim", (0.190, 0.150, 0.100), (0.115, 0.092, 0.064), (0.036, 0.030, 0.022), 0.5, wear=1.0, top=16.0), (0.140, 0.102, 0.055)),
    "red": lambda: moonside(weathered("precinct.red", (0.52, 0.165, 0.120), (0.34, 0.100, 0.076), (0.12, 0.035, 0.028), 0.4, wear=1.0), (0.170, 0.055, 0.042), -0.40, 0.40),
    # the roofs' eave caps and the pans between the ribs, apart so the ribs read from afar and the night can grade them
    "tile": lambda: lee(gilt("precinct.tile", (0.54, 0.400, 0.103), (0.28, 0.205, 0.052), DEEP, 0.56, 0.16, 0.02, 0.5), (0.105, 0.073, 0.024), 0.88, 0.0, 0.50),
    "ridge": lambda: gilt("precinct.ridge", (0.95, 0.80, 0.38), (0.78, 0.60, 0.22), DEEP, 0.34, 0.50, 0.008),
    "cap": lambda: gilt("precinct.cap", (0.80, 0.56, 0.17), (0.62, 0.42, 0.115), DEEP, 0.40, 0.5, 0.008),
    "pan": lambda: lee(gilt("precinct.pan", (0.105, 0.075, 0.022), (0.060, 0.044, 0.014), DEEP, 0.70, 0.10, 0.02, 0.5), (0.020, 0.016, 0.009)),
    "night_pan": lambda: weathered("precinct.night_pan", (0.026, 0.028, 0.018), (0.016, 0.018, 0.013), (0.006, 0.006, 0.005), 0.3),
    "night_cap": lambda: moonlit("precinct.night_cap", (0.150, 0.125, 0.055), (0.080, 0.070, 0.036), (0.30, 0.25, 0.11), 0.6, 0.0, 0.10),
    "horn": lambda: gilt("precinct.horn", (0.80, 0.58, 0.20), (0.55, 0.38, 0.11), DEEP, 0.36, 0.6, 0.008),
    "night_horn": lambda: moonlit("precinct.night_horn", (0.30, 0.205, 0.080), (0.15, 0.105, 0.045), (0.66, 0.48, 0.19), power=1.1, sky=0.30),
    "night_ridge": lambda: moonlit("precinct.night_ridge", (0.34, 0.235, 0.085), (0.18, 0.125, 0.048), (0.66, 0.48, 0.19), power=0.9, sky=1.0),
    "night_tile": lambda: moonlit("precinct.night_tile", (0.190, 0.175, 0.078), (0.085, 0.088, 0.048), (0.30, 0.29, 0.13), 0.6, 0.1, 0.32, 0.34),
    "night_wall": lambda: weathered("precinct.night_wall", (0.060, 0.047, 0.032), (0.034, 0.029, 0.023), (0.012, 0.010, 0.008), 0.7),
    "night_body": lambda: weathered("precinct.night_body", (0.085, 0.078, 0.066), (0.045, 0.045, 0.042), (0.014, 0.013, 0.012), 0.6),
    "beam": lambda: weathered("precinct.beam", (0.085, 0.066, 0.044), (0.050, 0.040, 0.029), (0.015, 0.012, 0.010), 0.4),
    "rubble": lambda: blocks("precinct.rubble", (0.300, 0.305, 0.330), (0.175, 0.185, 0.215), (0.070, 0.070, 0.080), 0.85, 0.03),
    "granite": lambda: night_stone("precinct.granite", (0.115, 0.086, 0.066), (0.024, 0.021, 0.019), (0.310, 0.200, 0.150), 0.00, 0.22),
    "crag": lambda: night_stone("precinct.crag", (0.090, 0.075, 0.036), (0.016, 0.015, 0.009), (0.240, 0.200, 0.100), 0.30, 0.75),
    "night_beam": lambda: weathered("precinct.night_beam", (0.030, 0.024, 0.018), (0.018, 0.015, 0.012), (0.006, 0.005, 0.004), 0.4),
    "dim": lambda: moonlit("precinct.dim", (0.100, 0.076, 0.040), (0.052, 0.042, 0.025), (0.50, 0.38, 0.17), power=0.26, sky=0.45),
    "court": lambda: ground("precinct.court", (0.790, 0.740, 0.590), (0.670, 0.660, 0.600), (0.250, 0.245, 0.225), (0.840, 0.800, 0.640), north=((0.380, 0.420, 0.455), (0.270, 0.315, 0.360))),
    "terrace": lambda: ground("precinct.terrace", (0.450, 0.370, 0.320), (0.365, 0.310, 0.298), (0.165, 0.135, 0.120), (0.500, 0.430, 0.300), 0.08, 0.03),
    "altar": lambda: blocks("precinct.altar", (0.022, 0.023, 0.034), (0.010, 0.011, 0.017), (0.042, 0.043, 0.052), 0.34, 0.006),
    "bronze": lambda: gilt("precinct.bronze", (0.070, 0.074, 0.066), (0.034, 0.044, 0.042), (0.007, 0.008, 0.008), 0.38, 0.7, 0.008, 0.4),
    "marble": lambda: lee(blocks("precinct.marble", (0.540, 0.520, 0.450), (0.390, 0.380, 0.335), (0.190, 0.180, 0.150), 0.70), (0.140, 0.155, 0.170), 0.7),
    "facing": lambda: lee(blocks("precinct.facing", (0.370, 0.355, 0.305), (0.250, 0.245, 0.220), (0.105, 0.100, 0.085), 0.78), (0.085, 0.095, 0.105), 0.7),
    "riser": lambda: blocks("precinct.riser", (0.130, 0.130, 0.125), (0.075, 0.078, 0.078), (0.032, 0.032, 0.032), 0.80),
    "inlay": lambda: blocks("precinct.inlay", (0.400, 0.040, 0.036), (0.270, 0.026, 0.025), (0.150, 0.035, 0.030), 0.60),
    "joint": lambda: plain_dark("precinct.joint", (0.105, 0.095, 0.085)),
    "pool": lambda: pane("precinct.pool", (0.300, 0.370, 0.420), 0.30, (0.400, 0.455, 0.480)),
    "step": lambda: blocks("precinct.step", (0.075, 0.082, 0.102), (0.045, 0.050, 0.066), (0.020, 0.021, 0.028), 0.45, 0.006),
    "crimson": lambda: lacquer("precinct.crimson", (0.36, 0.034, 0.032), (0.17, 0.014, 0.016), 0.36),
    "glass": lambda: pane("precinct.glass", (0.030, 0.008, 0.011), 0.24, (0.075, 0.018, 0.022)),
    "skylight": lambda: pane("precinct.skylight", (0.120, 0.165, 0.210), 0.15, (0.420, 0.480, 0.520)),
}


MOON = (0.0, 20.0, 50.0)          # painting 2: every form is lit as if by a lamp behind the gate, warm, from the disc's foot


def toward(n):
    """Cosine between the surface and the way to the moon of painting 2."""
    way = n.new("ShaderNodeVectorMath", operation="SUBTRACT")
    way.inputs[0].default_value = MOON
    n.put(way.inputs[1], n.pos)
    unit = n.new("ShaderNodeVectorMath", operation="NORMALIZE")
    n.put(unit.inputs[0], way.outputs[0])
    v = n.new("ShaderNodeVectorMath", operation="DOT_PRODUCT")
    n.put(v.inputs[0], n.new("ShaderNodeNewGeometry").outputs["Normal"])
    n.put(v.inputs[1], unit.outputs[0])
    return v.outputs["Value"]


def moonlit(name, lit, shade, rim, rough=0.45, metal=0.35, power=0.55, sky=0.0):
    """Old gold by night: brown in the mass, with the painted light line wherever a form begins to turn to the moon."""
    n = Nodes(name)
    patch = n.noise(0.5, 4, 0.6)
    line = n.math("MAXIMUM", n.ramp(toward(n), -0.20, 0.60, 0.0, 0.25), n.ramp(n.up(), -0.22, 0.50, 0.0, sky))       # seen from below, so the upper rounding counts
    line = n.math("MULTIPLY", line, n.ramp(patch, 0.30, 0.62, 0.55, 1.0))
    c = n.mix(n.ramp(patch, 0.36, 0.64), lit, shade)
    n.put(n.bsdf.inputs["Emission Color"], rim)
    n.put(n.bsdf.inputs["Emission Strength"], n.math("MULTIPLY", line, power))
    return n.done(c, rough, n.bump(patch, 0.02), metal)


def moonside(mat, colour, lo=-0.05, hi=0.22):
    """What little of a wall faces the moon is warm: light added there, for the lamp itself only grazes it."""
    n = Nodes.__new__(Nodes)
    n.mat, n.t = mat, mat.node_tree
    n.pos = n.new("ShaderNodeNewGeometry").outputs["Position"]
    b = n.t.nodes["Principled BSDF"].inputs
    b["Emission Color"].default_value = (*colour, 1)
    n.put(b["Emission Strength"], n.math("MULTIPLY", n.math("MULTIPLY", n.ramp(toward(n), lo, hi), n.ramp(crease(n, 1.2), 0.45, 0.95)),
                                         n.ramp(n.noise(0.35, 5, 0.62, n.scaled(1, 1, 0.4), warp=0.8), 0.38, 0.62, 0.30, 1.0)))
    return mat


def night_stone(name, lit, dark, arris, lo, hi):
    """Rock of painting 2: nearly black towards us, one flat lit value on what turns to the moon, flakes of it elsewhere."""
    n = Nodes(name)
    flake = n.noise(0.42, 5, 0.62, n.scaled(1, 1, 0.45), warp=1.0)
    side = n.ramp(n.math("ADD", toward(n), n.math("MULTIPLY", n.math("SUBTRACT", flake, 0.5), 1.3)), lo, hi)
    c = n.mix(side, dark, n.mix(n.ramp(flake, 0.45, 0.60), lit, tuple(q * 0.6 for q in lit)))
    c = n.mix(n.ramp(crease(n, 2.0), 0.2, 0.9, 0.9, 0.0), c, tuple(q * 0.3 for q in dark))
    c = n.mix(n.math("MULTIPLY", edges(n), 0.8), c, arris)
    c, tall = aged(n, c, 7.0, 0.5, tuple(q * 0.3 for q in dark), 0.6)
    return n.done(c, 0.85, n.bump(tall, 0.10))


def plain_dark(name, colour):
    n = Nodes(name)
    return n.done(colour, 0.95)


for _key, _make in OWN.items():
    material(f"precinct.{_key}")(_make)


# ---- Tiled roofs ----------------------------------------------------------------------------------------------------
class Tiles:
    """Quads by the hundred thousand, kept as arrays per material."""

    def __init__(self):
        self.v, self.f, self.m, self.mats, self.n = [], [], [], [], 0
        self.rng = np.random.default_rng(7)

    def quads(self, v, f, mat):
        if mat not in self.mats:
            self.mats.append(mat)
        self.v.append(np.asarray(v, float).reshape(-1, 3))
        self.f.append(np.asarray(f, int).reshape(-1, 4) + self.n)
        self.m.append(np.full(len(self.f[-1]), self.mats.index(mat)))
        self.n += len(self.v[-1])

    def sheet(self, p, mat, loop=False):
        """Surface through points of shape (rows, columns, 3); its front side is columns x rows."""
        r, c = p.shape[:2]
        i, j = np.meshgrid(np.arange(r - 1), np.arange(c if loop else c - 1), indexing="ij")
        i, j, k = i.ravel(), j.ravel(), (j.ravel() + 1) % c
        self.quads(p, np.stack([i * c + j, i * c + k, (i + 1) * c + k, (i + 1) * c + j], 1), mat)

    def bar(self, a, b, side, over, w, h, mat):
        """Square bar from a to b; side and over are unit vectors across it."""
        c = np.array([(-1, -1), (1, -1), (1, 1), (-1, 1)]) / 2
        ring = c[:, :1] * w * side + c[:, 1:] * h * over
        flip = np.dot(np.cross(side, over), np.subtract(b, a)) < 0
        ring = ring[::-1] if flip else ring
        self.sheet(np.stack([a + ring, b + ring]), mat, True)
        self.quads([a + ring, b + ring], [(3, 2, 1, 0), (4, 5, 6, 7)], mat)

    def obj(self, name, coll=COLL, sharp=38):
        me = mesh_from(name, np.concatenate(self.v), np.concatenate(self.f), self.mats, True, np.concatenate(self.m))
        me.set_sharp_from_angle(angle=math.radians(sharp))
        return object_from(me, name, coll)


class Slope:
    """One roof plane. org + d*u + n*w; the eave is at w0, the top at w1; lo(w) and hi(w) bound u.

    bend > 1 makes the pitch concave. curl = (left, right) says which ends turn up; they rise `rise` metres and reach out
    `reach` metres over the last `span` metres of eave. part is the share of the whole rise this plane covers.
    """

    def __init__(self, org, d, w, z, lo, hi, bend=1.6, curl=(0, 0), rise=1.0, reach=1.0, span=4.0, part=1.0, grade=0.0):
        self.org, self.d = np.array([*org[:2], 0.0]), np.array([*d[:2], 0.0])
        self.out = np.array([d[1], -d[0], 0.0])
        self.w, self.z, self.lo, self.hi, self.bend, self.curl = w, z, lo, hi, bend, curl
        self.rise, self.reach, self.span, self.part, self.grade = rise, reach, span, part, grade

    def at(self, u, t):
        u, t = np.broadcast_arrays(np.asarray(u, float), np.asarray(t, float))
        w = self.w[0] + (self.w[1] - self.w[0]) * t
        near = lambda q: np.clip(1 - q / self.span, 0, 1) ** 2.4 * (1 - t * self.part) ** 2
        a, b = self.curl[0] * near(u - self.lo(w)), self.curl[1] * near(self.hi(w) - u)
        z = self.z[0] + (self.z[1] - self.z[0]) * t ** self.bend + self.grade * u + (a + b) * self.rise
        return self.org + self.d * (u + (b - a) * self.reach)[..., None] + self.out * (w + (a + b) * self.reach)[..., None] + UP * z[..., None]

    def edge(self, n=24, end=1, t0=0.0, t1=1.0):
        """Points down one end of the plane, top first."""
        t = np.linspace(t1, t0, n)
        return self.at((self.lo, self.hi)[end](self.w[0] + (self.w[1] - self.w[0]) * t), t)

    def _path(self, u, wide):
        t = np.linspace(0, 1, 161)
        w = self.w[0] + (self.w[1] - self.w[0]) * t
        ok = np.flatnonzero((u >= self.lo(w) - 1e-6) & (u <= self.hi(w) + 1e-6))
        if len(ok) < 5:
            return None
        s = np.linspace(t[ok[0]], t[ok[-1]], 18)
        p = self.at(u, s)
        run = np.r_[0, np.cumsum(np.linalg.norm(np.diff(p, axis=0), axis=1))]
        g = np.gradient(p, axis=0)
        return p, g / np.linalg.norm(g, axis=1, keepdims=True), run, ok[0] == 0

    def lay(self, T, pitch=1.25, r=0.29, tile=0.75, mat="precinct.tile", cap="precinct.cap", pans="precinct.pan"):
        """Half-round cover tiles over shallow pans, every tile lipping over the one below, a round cap at each eave end."""
        w = np.linspace(*self.w, 30)
        u0, u1 = self.lo(w).min(), self.hi(w).max()
        n = max(int(round((u1 - u0) / pitch)), 1)
        step = (u1 - u0) / n
        a = np.linspace(-1.25, 1.25, 7)                         # a little less than a half circle, so no seam is open below
        cover = np.stack([np.sin(a) * r, np.cos(a) * r * 0.95 - r * 0.15], 1)
        x = np.linspace(-1, 1, 5) * (step / 2 - r * 0.55)
        pan = np.stack([x, 0.02 - (1 - (x / x[-1]) ** 2) * min(0.10, step * 0.12)], 1)
        for k in range(2 * n + 1):
            own = k % 2 == 1                                    # covers sit on the odd half steps, pans between them
            q = self._path(u0 + k * step / 2, step)
            if q is None:
                continue
            p, g, run, eave = q
            cut = np.arange(0, run[-1] - tile * 0.4, tile) + (0 if own else tile * 0.5) * (len(run) > 0)
            cut = np.unique(np.r_[0, cut[cut < run[-1] - 0.05], run[-1]])
            s = np.repeat(cut, 2)[1:-1]
            lip = np.tile([0.045 if own else 0.03, 0.0], len(cut) - 1) + np.repeat(T.rng.uniform(-0.008, 0.012, len(cut) - 1), 2)
            at = np.stack([np.interp(s, run, p[:, i]) for i in range(3)], 1)
            go = np.stack([np.interp(s, run, g[:, i]) for i in range(3)], 1)
            over = np.cross(self.d, go)
            over /= np.linalg.norm(over, axis=1, keepdims=True)
            sec = cover * T.rng.uniform(0.95, 1.05) if own else pan
            T.sheet(at[:, None] + self.d * sec[None, :, :1] + over[:, None] * (sec[None, :, 1:] + lip[:, None, None]), mat if own else pans)
            if own and eave:
                self._cap(T, at[0] + over[0] * r * 0.34, over[0], -go[0], r * 1.12, cap)

    def _cap(self, T, c, over, out, r, mat):
        a = np.arange(8) * math.pi / 4 + math.pi / 8
        ring = self.d * np.cos(a)[:, None] + over * np.sin(a)[:, None]
        rows = np.stack([c + ring * q * r + out * e for q, e in ((1, -0.05), (1, 0.07), (0.76, 0.08), (0.68, 0.045))])
        T.sheet(rows, mat, True)
        T.quads(rows[-1], [(0, 1, 2, 3), (0, 3, 4, 7), (4, 5, 6, 7)], mat)

    def under(self, T, inner, drop=0.34, rafters=0.9, size=0.17, mat="soffit", trim="gold_plank"):
        """Closing deck below the tiles, fascia board, soffit back to the wall at w = inner, and rafters."""
        w = self.w[0] + (self.w[1] - self.w[0]) * np.linspace(0, 1, 7)
        lo, hi = self.lo(w), self.hi(w)
        n = max(int((hi[0] - lo[0]) / 0.8), 8)
        s = np.linspace(0, 1, n)
        T.sheet(np.stack([self.at(a + (b - a) * s, t) - UP * 0.12 for a, b, t in zip(lo, hi, np.linspace(0, 1, 7))]), mat)
        top = self.at(lo[0] + (hi[0] - lo[0]) * s, 0.0)
        a, b = float(self.lo(np.float64(inner))), float(self.hi(np.float64(inner)))
        u = a + (b - a) * s
        back = self.org + self.d * u[:, None] + self.out * inner + UP * (self.z[0] - drop + 0.1 + self.grade * u)[:, None]
        lip = top - self.out * 0.10
        T.sheet(np.stack([lip - UP * drop, lip + UP * 0.12]), trim)                 # its top closes the gaps between the caps
        T.sheet(np.stack([back, lip - UP * drop]), mat)
        m = int((b - a) / rafters)
        if m < 2 or not size:
            return
        for u in a + (b - a) * (np.arange(m) + 0.5) / m:
            p0 = self.org + self.d * u + self.out * inner + UP * (self.z[0] - drop + 0.05 - size / 2 + self.grade * u)
            p1 = self.at(u, 0.0) - self.out * 0.28 - UP * (drop + size / 2 - 0.02)
            g = (p1 - p0) / np.linalg.norm(p1 - p0)
            T.bar(p0, p1, self.d, np.cross(self.d, g), size, size, mat)


def roll(G, path, size, mat="precinct.ridge", tip=0.0, taper=0.35):
    """Ridge roll: a flat-sided course with a round bead on it. tip > 0 carries the lower end on into an upturned horn."""
    p = np.asarray(path, float)
    h = np.full(len(p), float(size))
    if tip:
        out = p[-1] - p[-3]
        flat = np.array([out[0], out[1], 0]) / (np.hypot(*out[:2]) + 1e-9)
        lean = max(out[2] / (np.hypot(*out[:2]) + 1e-9), 0.0)
        a = np.linspace(0, 1, 9)[1:]
        more = p[-1] + flat * (tip * (a - 0.34 * a ** 2))[:, None] + UP * (tip * (lean * a * 0.8 + 0.62 * a ** 2.0))[:, None]
        h = np.r_[h * np.linspace(1, 0.92, len(h)), size * (0.92 - 0.80 * a ** 1.3)]
        p = np.concatenate([p, more])
    sweep(G, p + UP * h[:, None] * 0.18, h * 0.78, h * 0.95, mat, 10, 5)
    sweep(G, p + UP * h[:, None] * 0.72, h * 0.98, h * 0.55, mat, 10, 2)


def horn(G, at, out, pts, size, mat="precinct.ridge", flat=0.55):
    """Ornament in the vertical plane through `out`: pts are (outwards, up) in metres, size its girth at the root."""
    p = np.array([np.asarray(at, float) + np.asarray(out, float) * a + UP * b for a, b in pts])
    p = bezier(p, 6)
    s = np.linspace(0, 1, len(p))
    g = size * np.clip(np.sin(np.clip(0.25 + s, 0, 1) * math.pi) * 0.25 + (1 - s) ** 0.8, 0.07, 2)
    side = np.cross(out, UP)
    sweep(G, p, g, g * flat, mat, 10, 2.4, side)


def rolled(yaw):
    c, s = math.cos(yaw), math.sin(yaw)
    return np.array([c, s]), np.array([-s, c])


def roof(T, G, at, yaw, eave, z, top, gable=1.0, bend=1.6, pitch=0.95, r=0.225, curl=(1.2, 1.2, 3.5), size=0.5, tip=1.2,
         inner=None, finial=None, mat="precinct.tile", ridge="precinct.ridge", drop=0.32, rafters=0.8, fill="oxblood"):
    """Four slopes about `at`, the long axis turned by yaw. eave and top are half sizes (along, across); top (r, 0) is a ridge.

    gable < 1 keeps the ends hipped only up to that share of the rise and puts an upright gable above.
    """
    (a, b), (ra, rb) = eave, top
    x, y = rolled(yaw)
    along = lambda t: a - (a - ra) * np.minimum(t / gable, 1.0)
    across = lambda t: b - (b - rb) * t
    inner = inner or (a - 2.0, b - 2.0)
    kw = dict(bend=bend, curl=(1, 1), rise=curl[0], reach=curl[1], span=min(curl[2], a * 0.9, b * 0.9))
    planes = []
    for d in (x, -x):
        half = lambda w: along((b - w) / (b - rb))
        s = Slope(at, d, (b, rb), z, lambda w, half=half: -half(w), half, **kw)
        planes.append(s)
        s.lay(T, pitch, r, mat=mat)
        s.under(T, inner[1], drop, rafters)
    z1 = z[0] + (z[1] - z[0]) * gable ** bend
    for d in (y, -y):
        half = lambda w: across((a - w) / max(a - ra, 1e-6) * gable)
        if a - ra < 0.05:
            continue
        s = Slope(at, d, (a, ra), (z[0], z1), lambda w, half=half: -half(w), half, part=gable, **kw)
        s.lay(T, pitch, r, mat=mat)
        s.under(T, inner[0], drop, rafters)
    for s in planes:
        for end in (0, 1):
            p = s.edge(34, end)
            roll(G, p + UP * size * 0.2, size, ridge, tip)
            if gable < 1:                                       # barge board under the roll, and the gable's face behind it
                t = np.linspace(1, gable, 14)
                q = s.at((-1, 1)[end] * ra, t) - UP * 0.42
                sweep(G, q, 0.20, 0.62, ridge, 8, 6)
    if gable < 1:
        t = np.linspace(gable, 1, 12)
        w, h = across(t), z[0] + (z[1] - z[0]) * t ** bend - 0.15
        for sgn in (-1, 1):
            c = np.array([*(np.asarray(at) + x * sgn * (ra - 0.75)), 0.0])
            for wx, dx, m in ((1.0, 0.0, fill), (0.42, 0.10, "soffit")):
                v = np.concatenate([np.c_[-w, h], np.c_[w, h][::-1][1:]]) * (wx, 1) + (0, 0 if wx == 1 else 0.35)
                p = c + np.r_[x, 0] * sgn * dx + np.r_[y, 0] * v[:, :1] + UP * v[:, 1:]
                G.add(p, [tuple(range(len(p)))[::sgn]], m)
            for k in (0.30, 0.62):                              # two rails across the triangle
                zz = h[0] + (h[-1] - h[0]) * k
                half = np.interp(zz, h, w) * 0.96
                q = c + np.r_[x, 0] * sgn * 0.14
                T.bar(q - np.r_[y, 0] * half + UP * zz, q + np.r_[y, 0] * half + UP * zz, np.r_[x, 0], UP, 0.16, 0.22, ridge)
    if rb < 0.05 and ra > 0.05:
        p = np.linspace(-1, 1, 9)[:, None] * np.r_[x, 0] * ra + np.r_[np.asarray(at), z[1]]
        roll(G, p + UP * size * 0.25, size * 1.25, ridge)
        for sgn in (-1, 1) if finial else ():
            finial(G, p[0 if sgn < 0 else -1] + UP * size * 0.3, np.r_[x, 0] * sgn)
    elif rb >= 0.05:
        q = [np.asarray(at) + x * i * ra + y * j * rb for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1), (-1, -1))]
        for p0, p1 in zip(q, q[1:]):
            roll(G, [(*p0, z[1] + size * 0.15), (*((p0 + p1) / 2), z[1] + size * 0.15), (*p1, z[1] + size * 0.15)], size * 0.8, "gold_plank")


# ---- Walls along a line ---------------------------------------------------------------------------------------------
def corners(line):
    """Per segment: start, direction, length, and the tangent of half the turn at either end (left turns positive)."""
    p = np.asarray(line, float)
    d = np.diff(p, axis=0)
    size = np.hypot(*d.T)
    d /= size[:, None]
    turn = [0.0] + [math.tan(math.atan2(a[0] * b[1] - a[1] * b[0], a @ b) / 2) for a, b in zip(d, d[1:])] + [0.0]
    yield from zip(p, d, size, turn, turn[1:])


def course(G, line, section, mats, foot=0.0, top=9.0, grade=0.0):
    """Sweep an open section [(w outwards, z)] listed bottom outside, over the top, to bottom inside, with mitred corners.

    grade is the fall along a single segment, metres per metre.
    """
    for p, d, size, k0, k1 in corners(line):
        out = np.array([d[1], -d[0]])
        for (wa, za), (wb, zb), m in zip(section, section[1:], mats):
            v = [(*(p + d * u + out * w), z) for u, w, z in ((-wa * k0, wa, za), (size + wa * k1, wa, za), (size + wb * k1, wb, zb), (-wb * k0, wb, zb))]
            z = np.array([za, za, zb, zb])
            v = np.array(v) + UP * grade * np.array([-wa * k0, size + wa * k1, size + wb * k1, -wb * k0])[:, None]
            G.add(v, [(0, 1, 2, 3)], m, below=top - z, above=z - foot)
        for k, u in ((k0, 0.0), (k1, size)):                    # close loose ends
            if k == 0:
                v = [(*(p + d * u + out * w), z + grade * u) for w, z in section]
                G.add(v, [tuple(range(len(v)))[::1 if u else -1]], mats[0], below=top - np.array(section)[:, 1], above=np.array(section)[:, 1] - foot)


def wall(T, G, line, lift=0.0, grade=0.0, thick=5.6, deep=0.0, rise=1.5, ridge=0.85):
    """Golden court wall. `line` is the outer face, the court on its left. lift raises the roof, the foot stays or goes `deep` down;
    rise is the height of the roof, ridge the girth of the roll on it."""
    e, h = 9.5 + lift, 8.6 + lift
    side = lambda w: [(w + 0.45, -deep), (w + 0.45, 0.9), (w + 0.15, 1.25), (w, 1.25), (w, h - 1.35), (w + 0.16, h - 1.2), (w + 0.16, h - 0.95),
                      (w + 0.42, h - 0.8), (w + 0.42, h - 0.1), (w + 0.75, h + 0.05), (w + 0.75, h + 0.55)]
    outer, inner = side(0.0), [(-thick - w, z) for w, z in side(0.0)][::-1]
    skin = ["precinct.foot"] * 3 + ["precinct.wall", "soffit", "soffit", "soffit", "precinct.body", "soffit", "soffit"]
    course(G, line, outer + inner, skin + ["soffit"] + skin[::-1], 0.0, h - 1.3, grade)
    kw = dict(bend=1.35, rise=0.75, reach=0.55, span=3.2)
    for p, d, size, k0, k1 in corners(line):
        q = p + d * size
        for org, dd, w, lo, hi, curl in (
                (p, d, (1.4, -thick / 2), lambda w: -w * k0, lambda w: size + w * k1, (k0 > 0.1, k1 > 0.1)),
                (q, -d, (thick + 1.4, thick / 2), lambda w: w * k1, lambda w: size - w * k0, (k1 < -0.1, k0 < -0.1))):
            s = Slope(org, dd, w, (e, e + rise), lo, hi, curl=tuple(map(float, curl)), grade=grade if dd is d else -grade, **kw)
            if grade and dd is not d:
                s.z = (e + grade * size, e + rise + grade * size)
            s.lay(T)
            s.under(T, w[0] - 0.7, 0.30)
            if s.curl[1]:
                roll(G, s.edge(20) + UP * 0.12, 0.42, tip=1.3)
        a = np.linspace(k0 * thick / 2, size - k1 * thick / 2, max(int(size / 6), 3))
        roll(G, [(*(p + d * u - np.array([d[1], -d[0]]) * thick / 2), e + rise + 0.08 + grade * u) for u in a], ridge)


# ---- Building bits --------------------------------------------------------------------------------------------------
def block(G, lo, hi, z0, z1, mat, xf=None, top=None, skip=()):
    """Four-sided block from a foot rectangle (x0, y0, x1, y1) to a top one; carries the below/above wall attributes."""
    q = [np.array([(a[0], a[1]), (a[2], a[1]), (a[2], a[3]), (a[0], a[3])], float) for a in (lo, hi)]
    v = np.concatenate([np.c_[q[0], np.full(4, z0)], np.c_[q[1], np.full(4, z1)]])
    faces = {"foot": (3, 2, 1, 0), "top": (4, 5, 6, 7), "s": (0, 1, 5, 4), "e": (1, 2, 6, 5), "n": (2, 3, 7, 6), "w": (3, 0, 4, 7)}
    G.add(v, [f for k, f in faces.items() if k not in skip], mat, below=(top or z1) - v[:, 2], above=v[:, 2], xf=xf)


def bar(G, a, b, w, h, mat, up=UP, xf=None):
    """Square bar between two points, w across and h along `up`."""
    a, b, up = (np.asarray(q, float) for q in (a, b, up))
    t = (b - a) / np.linalg.norm(b - a)
    s = np.cross(t, up)
    s /= np.linalg.norm(s)
    o = np.cross(s, t)
    c = [s * i * w / 2 + o * j * h / 2 for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
    G.add([p + q for p in (a, b) for q in c], [(3, 2, 1, 0), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)], mat, xf=xf)


def frame(x, y, z=0.0, yaw=0.0):
    return Matrix.Translation((x, y, z)) @ Matrix.Rotation(math.radians(yaw), 4, "Z")


def stairs(G, xf, width, run, rise, n, mat, cheek=(0.9, 0.35), side_mat=None, riser=None, nosing=None):
    """n treads climbing along local +x from the origin, with sloping cheeks of (width, height above the nosings).

    riser: material of the steps' faces; nosing: depth of the tread plate, all of the tread unless given.
    """
    for i in range(n):
        x, z = run * i / n, rise * (i + 1) / n
        G.box((x, -width / 2, 0), (run + 0.02 * i, width / 2, z - 0.05), riser or mat, xf=xf)
        G.box((x - 0.06, -width / 2, z - 0.09), (x + (nosing or run / n + 0.04), width / 2, z), mat, xf=xf)
    w, up = cheek
    for s in (-1, 1):
        extrude(G, [(-0.5, 0), (run, 0), (run, rise + up), (-0.1, up + 0.02), (-0.5, up)], w, side_mat or mat, xf @ Matrix.Translation((0, s * (width / 2 + w / 2), 0)), 0.07)


def bevel(o, width=0.05, segments=2, angle=40):
    m = o.modifiers.new("arris", "BEVEL")
    m.width, m.segments, m.limit_method, m.angle_limit = width, segments, "ANGLE", math.radians(angle)
    return o


def put(G, name, width=0.05, coll=COLL, z=0.0):
    o = G.obj(name, coll)
    o.location.z = z
    return bevel(o, width) if width else o


def brackets(G, a, b, out, z0, z1, reach, step=1.6, mat="oxblood"):
    """Row of simple bracket sets under an eave: a block, two crossed arms and three smaller blocks, twice over."""
    a, b, out = (np.asarray(q, float) for q in (a, b, out))
    d = (b - a) / np.linalg.norm(b - a)
    n = max(int(np.linalg.norm(b - a) / step), 1)
    h = (z1 - z0) / 4
    yaw = math.atan2(d[1], d[0])
    for i in range(n + 1):
        p = a + (b - a) * i / n
        m = Matrix.Translation((*p, z0)) @ Matrix.Rotation(yaw, 4, "Z")          # local -y points out
        G.box((-0.22, -0.30, 0), (0.22, 0.2, h * 0.8), mat, xf=m)
        for k in (0, 1):
            r, w = reach * (k + 1) / 2, step * (0.26 + 0.12 * k)
            z = h * (0.8 + 1.6 * k)
            G.box((-0.11, -r, z), (0.11, 0.1, z + h * 0.8), mat, xf=m)
            G.box((-w, -r + 0.05, z + h * 0.1), (w, -r + 0.30, z + h * 0.8), mat, xf=m)
            for x in (-w + 0.14, 0, w - 0.14):
                G.box((x - 0.15, -r - 0.02, z + h * 0.8), (x + 0.15, -r + 0.34, z + h * 1.6), "gold_plank", xf=m)


# ---- Gates ----------------------------------------------------------------------------------------------------------
def spear(G, p, out):
    """Upright ridge-end spike of the gatehouse: a stout foot, a small beak outwards, a straight blade."""
    horn(G, p, out, [(-0.9, 0.05), (-0.25, 0.10), (0.02, 0.6), (-0.10, 1.3), (-0.16, 2.2), (-0.08, 3.1), (0.02, 3.9)], 0.78, flat=0.7)
    horn(G, p, out, [(-0.4, 0.15), (0.35, 0.12), (0.75, 0.32), (0.95, 0.72)], 0.46)


def curl(G, p, out):
    """Smaller end horn of the side gates."""
    horn(G, p, out, [(-0.6, 0.0), (0.2, 0.05), (0.5, 0.5), (0.45, 1.1), (0.62, 1.9)], 0.55)


def rail(G, a, b, z, height, bays, mat="precinct.crimson", post=0.16, xf=None, up=0.12):
    """Balustrade of square posts and two rails with a slim panel strip."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    for i in range(bays + 1):
        p = a + (b - a) * i / bays
        G.box((p[0] - post, p[1] - post, z), (p[0] + post, p[1] + post, z + height + 0.15), mat, xf=xf)
    for k, h in ((0.12, up), (0.55, up), (1.0, up * 1.4)):
        bar(G, (*a, z + height * k), (*b, z + height * k), 0.18, h * 2, mat, xf=xf)


def lattice_door(G, x0, x1, z0, z1, y, leaves=2, rows=4, mat="precinct.crimson", xf=None):
    """Panelled leaves with paired upright bars in the top panels, black behind. Faces -y."""
    G.box((x0 - 0.1, y + 0.16, z0), (x1 + 0.1, y + 0.5, z1), "void", xf=xf)
    w = (x1 - x0) / leaves
    for i in range(leaves):
        a, b = x0 + i * w + 0.05, x0 + (i + 1) * w - 0.05
        for u in np.linspace(a, b - 0.24, 3):                              # stiles
            G.box((u, y - 0.08, z0), (u + 0.24, y + 0.16, z1), mat, xf=xf)
        for zz in np.linspace(z0, z1 - 0.24, rows + 1):
            G.box((a, y - 0.05, zz), (b, y + 0.16, zz + 0.24), mat, xf=xf)
        for u in np.linspace(a + 0.24, b - 0.24, 7)[1:-1]:                 # muntins of the two upper rows
            G.box((u - 0.04, y + 0.02, z0 + (z1 - z0) * 0.5), (u + 0.04, y + 0.12, z1 - 0.2), mat, xf=xf)
        half = np.linspace(a, b - 0.24, 3)
        for u in half[:2]:                                                 # solid lower panels, sunk
            G.box((u + 0.24, y + 0.05, z0 + 0.24), (u + (half[1] - half[0]), y + 0.16, z0 + (z1 - z0) * 0.5), "oxblood", xf=xf)
        s = b - 0.12 if i % 2 == 0 else a + 0.12
        G.lathe([(0.02, -0.07), (0.17, -0.05), (0.19, 0.0)], "brass", 12,
                (xf or Matrix()) @ Matrix.Translation((s, y - 0.12, z0 + (z1 - z0) * 0.42)) @ Matrix.Rotation(math.pi / 2, 4, "X"))


def gatehouse(T, G, skirt=12.85, eave=(12.0, 6.0, 16.9), ridge=(9.9, 19.45), tips=0.55):
    """Main gate, SPEC 3.1: battered gold body, red lattice door, tiled skirt, red gallery, hipped roof with spears.

    skirt: height of the lower roof's upper edge; eave: half sizes and height of the upper roof's eave; ridge: half length
    and height; tips: how far the corners rise. Painting 2 draws both roofs taller than painting 3.
    """
    x, y0 = plan.GATE[0], plan.GATE[1]
    f, b = y0 - 6.4, y0 + 6.0                                              # south and north face at the foot
    gold = "precinct.body"
    for s in (-1, 1):
        o = lambda a, c: (min(s * a, s * c), max(s * a, s * c))            # mirrored x interval
        for (w0, d0), (w1, d1), z0, z1 in (((16.6, 0.0), (15.3, 0.75), 0, 2.0), ((15.0, 0.95), (13.1, 2.35), 2.0, 10.4)):
            p, q = o(5.7, w0), o(5.7, w1)
            block(G, (p[0], f + d0, p[1], b - d0), (q[0], f + d1, q[1], b - d1), z0, z1, gold, top=10.4)
        # light arrises: plinth top, outer corner, door reveal
        bar(G, (s * 5.7, f + 0.80, 2.03), (s * 15.25, f + 0.80, 2.03), 0.22, 0.14, "precinct.ridge")
        bar(G, (s * 14.95, f + 0.98, 2.1), (s * 13.05, f + 2.38, 10.3), 0.16, 0.16, "precinct.ridge", (0, 1, 0))
        G.box((min(s * 5.72, s * 5.2), f + 0.7, 0), (max(s * 5.72, s * 5.2), f + 3.4, 9.2), "precinct.beam")
        G.box((min(s * 5.2, s * 3.75), f + 2.6, 0.4), (max(s * 5.2, s * 3.75), f + 3.3, 9.2), "oxblood")
        G.box((min(s * 3.75, s * 3.40), f + 2.35, 0.4), (max(s * 3.75, s * 3.40), f + 3.2, 9.0), "precinct.crimson")
    block(G, (-5.7, f + 2.15, 5.7, b - 2.2), (-5.7, f + 2.35, 5.7, b - 2.35), 9.2, 10.4, gold)
    G.box((-5.7, f + 1.95, 8.75), (5.7, f + 3.2, 9.35), "precinct.crimson")
    G.box((-5.2, f + 2.30, 8.05), (5.2, f + 3.1, 8.35), "precinct.crimson")
    for u in np.linspace(-4.6, 4.6, 9):
        G.box((u - 0.12, f + 2.4, 8.35), (u + 0.12, f + 3.0, 8.75), "precinct.crimson")
    lattice_door(G, -3.4, 3.4, 0.7, 8.05, f + 2.75)
    G.box((-5.2, f + 3.2, 0), (5.2, b - 3.0, 10.0), "void")
    G.box((-5.2, f + 1.2, 0), (5.2, f + 3.3, 0.45), "pale_stone")
    extrude(G, [(0, 0), (3.2, 0), (3.2, 0.45), (0, 0.03)], 9.6, "pale_stone", frame(0, f - 2.0, 0, 90), 0.02)
    # cornice and brackets
    mid = (f + b) / 2
    for w, h0, h1, m in ((13.3, 10.4, 10.8, "gold_plank"), (12.8, 10.8, 12.0, "precinct.beam")):
        d = 3.95 + (w - 12.8)
        G.box((-w, mid - d - 0.3, h0), (w, mid + d + 0.3, h1), m)
    for sy in (-1, 1):
        q = [(-13.0 * -sy, mid + sy * 4.3), (13.0 * -sy, mid + sy * 4.3)]
        brackets(G, q[0], q[1], (0, sy), 10.8, 12.0, 1.5)
    for sx in (-1, 1):
        brackets(G, (sx * 12.9, mid - sx * 4.0), (sx * 12.9, mid + sx * 4.0), (sx, 0), 10.8, 12.0, 1.1)
    roof(T, G, (x, mid), 0, (14.6, 7.2), (12.2, skirt), (11.0, 4.0), bend=1.4, curl=(tips, 1.0, 3.6), size=0.50, tip=tips, inner=(12.9, 4.4))
    # gallery behind the red rail
    ez, fl = eave[2], skirt - 0.05
    G.box((-10.4, mid - 2.8, fl - 0.4), (10.4, mid + 2.8, ez), "void")
    for i in range(10):
        u = -10.6 + 21.2 * i / 9
        for sy in (-1, 1):
            G.box((u - 0.20, mid + sy * 3.35 - 0.20, fl), (u + 0.20, mid + sy * 3.35 + 0.20, ez - 0.3), "precinct.crimson")
    for sy in (-1, 1):
        for i in range(9):                                                 # dark lattice in every bay
            u = -10.6 + 21.2 * (i + 0.5) / 9
            for k in (-0.55, 0, 0.55):
                G.box((u + k - 0.05, mid + sy * 3.0 - 0.06, fl), (u + k + 0.05, mid + sy * 3.0 + 0.06, ez - 0.5), "oxblood")
        G.box((-11.2, mid + sy * 3.35 - 0.2, ez - 0.75), (11.2, mid + sy * 3.35 + 0.2, ez - 0.35), "precinct.crimson")
        rail(G, (-11.3, mid + sy * 4.15), (11.3, mid + sy * 4.15), fl, 1.75, 9, post=0.2, up=0.15)
        brackets(G, (-11.0 * -sy, mid + sy * 3.4), (11.0 * -sy, mid + sy * 3.4), (0, sy), ez - 0.8, ez, 1.0, 1.25)
    for sx in (-1, 1):
        rail(G, (sx * 11.3, mid - 4.15), (sx * 11.3, mid + 4.15), fl, 1.75, 3, post=0.2, up=0.15)
    roof(T, G, (x, mid), 0, eave[:2], (ez, ridge[1]), (ridge[0], 0.0), bend=1.45, curl=(tips, 0.8, 3.2), size=0.62, tip=tips, inner=(10.8, 3.6), finial=spear)


def side_gate(T, G, x, y, yaw):
    """Gate pavilion astride a side wall, SPEC 3.2; ridge along the wall, dark passage between framed buttresses."""
    m = frame(x, y, 0, yaw)
    gold = "precinct.body"
    for s in (-1, 1):
        o = lambda a, c: (min(s * a, s * c), max(s * a, s * c))
        p, q = o(2.7, 11.6), o(2.7, 11.0)
        block(G, (p[0], -3.5, p[1], 3.5), (q[0], -3.2, q[1], 3.2), 0, 9.0, gold, m)
        for t in (-1, 1):                                                  # buttress with a light frame round its face
            p, q = o(2.7, 7.3), o(2.9, 6.6)
            w = lambda a, c: (min(t * a, t * c), max(t * a, t * c))
            lo, hi = w(2.6, 7.0), w(2.6, 4.3)
            block(G, (p[0], lo[0], p[1], lo[1]), (q[0], hi[0], q[1], hi[1]), 0, 9.0, gold, m)
            c = [(s * 2.7, t * 7.02, 0.0), (s * 7.3, t * 7.02, 0.0), (s * 6.6, t * 4.32, 8.95), (s * 2.9, t * 4.32, 8.95)]
            for i in range(4):
                bar(G, c[i], c[(i + 1) % 4], 0.26, 0.20, "precinct.ridge", (0, t, 0.3), m)
    G.box((-2.75, -3.3, 7.4), (2.75, 3.3, 9.0), gold, xf=m)
    G.box((-2.75, -0.5, 0), (2.75, 0.5, 7.4), "void", xf=m)
    lattice_door(G, -2.7, 2.7, 0.1, 7.3, -0.75, 2, 4, "oxblood", m)
    lattice_door(G, -2.7, 2.7, 0.1, 7.3, -0.75, 2, 4, "oxblood", m @ Matrix.Rotation(math.pi, 4, "Z"))
    for t in (-1, 1):
        G.box((-3.0, min(t * 3.3, t * 3.7), 6.9), (3.0, max(t * 3.3, t * 3.7), 7.6), "precinct.beam", xf=m)
    G.box((-11.2, -4.5, 8.75), (11.2, 4.5, 9.1), "precinct.beam", xf=m)
    a = math.radians(yaw)
    roof(T, G, (x, y), a, (12.4, 5.9), (9.4, 11.5), (10.0, 3.7), bend=1.45, curl=(0.8, 0.8, 3.0), size=0.44, tip=0.8, inner=(11.1, 4.4))
    G.box((-9.7, -3.4, 11.0), (9.7, 3.4, 13.0), "oxblood", xf=m)
    for t in (-1, 1):
        for u in np.linspace(-9.6, 9.6, 9):
            G.box((u - 0.16, t * 3.45 - 0.14, 11.2), (u + 0.16, t * 3.45 + 0.14, 13.0), "precinct.beam", xf=m)
        for z in (11.9, 12.55):
            G.box((-9.8, t * 3.42 - 0.12, z), (9.8, t * 3.42 + 0.12, z + 0.2), "gold_plank", xf=m)
        for u in (-3.3, 0, 3.3):
            G.box((t * 9.72 - 0.12, u - 0.16, 11.2), (t * 9.72 + 0.12, u + 0.16, 13.0), "precinct.beam", xf=m)
        G.box((t * 9.74 - 0.12, -3.45, 12.5), (t * 9.74 + 0.12, 3.45, 12.7), "gold_plank", xf=m)
    roof(T, G, (x, y), a, (10.9, 5.5), (13.0, 19.0), (8.6, 0.0), 0.40, 1.55, curl=(0.9, 0.9, 3.0), size=0.50, tip=0.9, inner=(9.7, 3.4), finial=curl)


def far_gate(T, G):
    """North-west gate, SPEC 3.2: one battered block, a dark opening the path runs through, one hipped roof."""
    x, y = -191.0, 253.0
    m = frame(x, y)
    for s in (-1, 1):
        o = lambda a, c: (min(s * a, s * c), max(s * a, s * c))
        p, q = o(5.5, 15.0), o(5.5, 12.4)
        block(G, (p[0], -5.6, p[1], 5.6), (q[0], -4.2, q[1], 4.2), 0, 12.6, "precinct.body", m)
        bar(G, (s * 5.5, -5.45, 0), (s * 5.5, -4.45, 8.8), 0.25, 0.25, "precinct.ridge", (0, 1, 0), m)
        G.box((min(s * 5.5, s * 4.7), -1.4, 0), (max(s * 5.5, s * 4.7), -0.6, 8.8), "precinct.beam", xf=m)
    G.box((-5.5, -4.5, 8.8), (5.5, 4.4, 12.6), "precinct.body", xf=m)
    bar(G, (-5.5, -4.55, 8.8), (5.5, -4.55, 8.8), 0.25, 0.25, "precinct.ridge", xf=m)
    G.box((-5.5, 3.4, 0), (5.5, 3.8, 8.8), "void", xf=m)
    G.box((-13.2, -4.9, 12.5), (13.2, 4.9, 13.1), "precinct.beam", xf=m)
    roof(T, G, (x, y), 0, (14.2, 6.6), (13.4, 19.6), (10.5, 0.0), bend=1.5, pitch=1.2, r=0.28, curl=(1.2, 1.2, 3.8), size=0.55, tip=1.6, inner=(13.0, 4.8), finial=spear)


# ---- Court ----------------------------------------------------------------------------------------------------------
LOWER, UPPER = (-59.5, -83.0, 59.5, 42.0), (-114.0, 42.0, 114.0, 242.0)


def slabs(rng, area, size=(5.5, 8.5), cut=(6.0, 12.0)):
    """Irregular broken courses covering a rectangle: [(x0, y0, x1, y1)]."""
    x0, y0, x1, y1 = area
    y, out = y0, []
    while y < y1 - 0.1:
        h = rng.uniform(*size)
        h = y1 - y if y1 - y - h < size[0] else h
        x = x0
        while x < x1 - 0.1:
            w = rng.uniform(*cut)
            w = x1 - x if x1 - x - w < cut[0] else w
            out.append((x, y, x + w, y + h))
            x += w
        y += h
    return out


def ribbon(T, path, width, z, mat):
    """Flat strip on the ground along (x, y) points; width per point."""
    p = np.asarray(path, float)
    t = np.gradient(p, axis=0)
    t /= np.linalg.norm(t, axis=1, keepdims=True) + 1e-9
    s = np.c_[t[:, 1], -t[:, 0]] * (np.broadcast_to(width, len(p)) / 2)[:, None]
    rows = np.stack([np.c_[p + s, np.full(len(p), z)], np.c_[p - s, np.full(len(p), z)]], 0)
    T.sheet(np.swapaxes(rows, 0, 1)[:, ::-1], mat)


def joints(T, rng, tiles, area, keep=0.72, z=0.006):
    """Hairline joints along slab edges, broken and tapering, and a few wandering cracks."""
    for x0, y0, x1, y1 in tiles:
        for a, b, odds in (((x0, y0), (x1, y0), keep * 0.8), ((x0, y0), (x0, y1), keep * 1.15)):
            if rng.random() > odds:
                continue
            lo, hi = sorted(rng.uniform(0, 1, 2)) if rng.random() < 0.45 else (0.0, 1.0)
            if hi - lo < 0.15:
                continue
            n = 9
            s = np.linspace(lo, hi, n)[:, None]
            p = np.array(a) + (np.array(b) - a) * s
            p += rng.normal(0, 0.022, (n, 1)) * ((0, 1) if a[1] == b[1] else (1, 0))
            w = rng.uniform(0.07, 0.15) * (0.35 + 0.65 * np.sin(np.linspace(0.12, 0.88, n) * math.pi)) * rng.uniform(0.7, 1.3, n)
            ribbon(T, p, w, z, "precinct.joint")
    x0, y0, x1, y1 = area
    for _ in range(int((x1 - x0) * (y1 - y0) / 700)):
        n, a = rng.integers(8, 20), rng.uniform(0, 2 * math.pi)
        turn = np.cumsum(rng.normal(0, 0.30, n))
        p = np.array([rng.uniform(x0 + 6, x1 - 6), rng.uniform(y0 + 6, y1 - 6)]) + np.cumsum(np.c_[np.cos(a + turn), np.sin(a + turn)] * 0.7, 0)
        ribbon(T, p, 0.065 * np.linspace(1, 0.15, n) * rng.uniform(0.6, 1.3, n), z + 0.001, "precinct.joint")


def paving(name, tiles, dirt, mat, cell=1.6):
    """Floor sheet, slab by slab, with a tone per slab and dirt(x, y) per point."""
    v, f, tone, n = [], [], [], 0
    rng = np.random.default_rng(3)
    for x0, y0, x1, y1 in tiles:
        a, b = (max(int((q1 - q0) / cell), 1) + 1 for q0, q1 in ((x0, x1), (y0, y1)))
        x, y = np.meshgrid(np.linspace(x0, x1, a), np.linspace(y0, y1, b))
        i, j = np.meshgrid(np.arange(b - 1), np.arange(a - 1), indexing="ij")
        k = (i * a + j).ravel() + n
        v.append(np.c_[x.ravel(), y.ravel(), np.zeros(a * b)])
        f.append(np.stack([k, k + 1, k + a + 1, k + a], 1))
        tone.append(np.full(a * b, rng.uniform(-0.5, 0.5)))
        n += a * b
    v = np.concatenate(v)
    return object_from(mesh_from(name, v, np.concatenate(f), mat, False, attrs=dict(tone=np.concatenate(tone), dirt=dirt(v[:, 0], v[:, 1]))))


def court_dirt(x, y):
    """Grime along the foot of the walls, round the dais and below the mound."""
    inner = np.where(y < 45, 55.8, 101.0 + (y - 45) * 0.057)
    wall = np.minimum(np.minimum(inner - np.abs(x), y + 79.5), np.minimum(np.where(np.abs(x) > 56, y - 45, 99), 238.6 - y))
    dais = np.hypot(np.maximum(np.abs(x) - 15.8, 0), np.maximum(np.abs(y) - 21.4, 0))
    mound = np.abs(np.hypot(x / 90, (y - 149) / 74) - 1) * 80
    return np.clip(1 - np.maximum(wall, 0) / 7, 0, 1) + 0.6 * np.clip(1 - dais / 3, 0, 1) + 0.5 * np.clip(1 - mound / 8, 0, 1)


def inlay(T):
    """The red drawing of SPEC 1.3, flush with the paving."""
    line = lambda pts, w=0.75: [ribbon(T, np.linspace(a, b, max(int(math.dist(a, b) / 3), 2)), w, 0.012 + 0.001 * i, "precinct.inlay") for i, (a, b) in enumerate(zip(pts, pts[1:]))]
    line([(0, -76), (0, -20)], 5.2)
    line([(0, 20), (0, 68)], 5.2)
    for s in (-1, 1):
        line([(s * 57, -0.2), (s * 15, -0.2)], 5.4)
        line([(s * 36.4, -80), (s * 36.4, -2.9)])
        line([(s * 36.4, 2.5), (s * 36.4, 90)])
        line([(s * 5.1, 72), (s * 5.1, 30.33)])
        line([(s * 4.73, 30.7), (s * 20.4, 30.7)])
        line([(s * 20, 30.7), (s * 20, 6.43)])
        line([(s * 19.63, 6.8), (s * 57, 6.8)])
        line([(s * 6.2, -80), (s * 6.2, -27.9)])
        line([(s * 5.83, -28.3), (s * 20.7, -28.3)])
        line([(s * 20.3, -31), (s * 20.3, -6.8)])
        line([(s * 19.93, -7.2), (s * 57, -7.2)])
    line([(-60, 51.5), (-36.4, 51.5)])
    line([(43, 51.5), (60, 51.5)])
    box = lambda x0, y0, x1, y1, w: [line([a, b], w) for a, b in (((x0 - w / 2, y0), (x1 + w / 2, y0)), ((x1, y0), (x1, y1)), ((x1 + w / 2, y1), (x0 - w / 2, y1)), ((x0, y1), (x0, y0)))]
    box(26.3, -53, 45.3, -34.5, 1.2)


def small_altar(G, x, y, prongs):
    """Black chest with a sunk red panel, a flared red tray and black prongs."""
    m = frame(x, y)
    b = "precinct.altar"
    block(G, (-1.7, -1.3, 1.7, 1.3), (-1.65, -1.25, 1.65, 1.25), 0, 0.28, b, m)
    block(G, (-1.42, -1.02, 1.42, 1.02), (-1.38, -1.0, 1.38, 1.0), 0.28, 1.74, b, m)
    for s in (-1, 1):
        G.box((-0.85, s * 1.0 - 0.05, 0.55), (0.85, s * 1.0 + 0.05, 1.35), "precinct.crimson", xf=m)
        for z in (0.42, 1.38):
            G.box((-1.2, s * 1.02 - 0.07, z), (1.2, s * 1.02 + 0.07, z + 0.12), b, xf=m)
        for u in (-1.22, 1.0):
            G.box((u, s * 1.02 - 0.08, 0.3), (u + 0.22, s * 1.02 + 0.08, 1.6), b, xf=m)
    block(G, (-1.35, -1.0, 1.35, 1.0), (-1.62, -1.24, 1.62, 1.24), 1.72, 2.12, "precinct.crimson", m)
    block(G, (-1.62, -1.24, 1.62, 1.24), (-1.55, -1.18, 1.55, 1.18), 2.12, 2.30, b, m)
    G.box((-1.35, -0.95, 2.30), (1.35, 0.95, 2.42), b, xf=m)
    block(G, (-0.62, -0.5, 0.62, 0.5), (-0.45, -0.36, 0.45, 0.36), 2.42, 3.0, "precinct.crimson", m)
    for u, h in ((-0.85, 4.1), (0.0, 4.4), (0.85, 4.0))[::1 if prongs == 3 else 2]:
        sweep(G, [(x + u, y + 0.3, 2.4), (x + u * 1.02, y + 0.3, 3.2), (x + u * 1.12, y + 0.3, h)], [0.24, 0.18, 0.03], [0.24, 0.18, 0.03], b, 8, 4, (0, 1, 0))


def pyramid(G, at, foot, top, z0, z1, uprights=(0.0,), rows=3, size=0.5):
    """Red lattice frustum over dark glass, open at the top over a sunk pale sheet."""
    m = frame(*at, z0)
    h = z1 - z0
    a, b = foot[0] / 2, foot[1] / 2
    ta, tb = top[0] / 2, top[1] / 2
    block(G, (-a + 0.3, -b + 0.3, a - 0.3, b - 0.3), (-ta + 0.3, -tb + 0.3, ta - 0.3, tb - 0.3), 0.0, h - 0.6, "precinct.glass", m, skip=("top",))
    G.box((-ta + 0.35, -tb + 0.35, h - 0.62), (ta - 0.35, tb - 0.35, h - 0.12), "precinct.skylight", xf=m)
    red = "precinct.crimson"
    foot_c, top_c = np.array([(-a, -b, 0.15), (a, -b, 0.15), (a, b, 0.15), (-a, b, 0.15)]), np.array([(-ta, -tb, h), (ta, -tb, h), (ta, tb, h), (-ta, tb, h)])
    for i in range(4):
        p0, p1, q0, q1 = foot_c[i], foot_c[(i + 1) % 4], top_c[i], top_c[(i + 1) % 4]
        mid = (p0 + p1) / 2
        out = np.array([mid[0], mid[1], 0]) / np.hypot(*mid[:2])
        bar(G, p0, q0, size * 1.2, size * 1.2, red, out, m)
        bar(G, p0 + UP * 0.15, p1 + UP * 0.15, size, size * 1.3, red, xf=m)
        bar(G, q0, q1, size * 1.5, size * 1.1, red, xf=m)
        for k in range(1, rows):
            t = k / rows
            bar(G, p0 + (q0 - p0) * t, p1 + (q1 - p1) * t, size * 0.72, size * 0.8, red, xf=m)
        for u in uprights:
            for off in (-0.42, 0.42) if len(uprights) == 1 else (0,):
                c = 0.5 + u
                a0, a1 = p0 + (p1 - p0) * (c + off / np.linalg.norm(p1 - p0)), q0 + (q1 - q0) * (c + off / np.linalg.norm(q1 - q0))
                bar(G, a0, a1, size * 0.72, size * 0.62, red, out, m)


def ashlar(G, half, z0, z1, mat, rng, length=2.4, deep=0.7, top=False, xf=Matrix()):
    """Rectangular course about the origin in separate blocks, each a hair out of line, so joints and arrises are real."""
    for turn in range(4):
        m = xf @ Matrix.Rotation(turn * math.pi / 2, 4, "Z")
        a, b = half if turn % 2 == 0 else half[::-1]
        n = max(int(round(2 * a / length)), 1)
        cut = np.r_[-a, -a + 2 * a * (np.arange(1, n) + rng.uniform(-0.18, 0.18, n - 1)) / n, a - deep]          # corner stone belongs to the next side
        for x0, x1 in zip(cut, cut[1:]):
            y = -b - rng.uniform(0, 0.015)
            G.box((x0 + 0.012, y, z0), (x1 - 0.012, -b + deep, z1 - rng.uniform(0, 0.008)), mat, xf=m)
    a, b = half[0] - deep, half[1] - deep
    if top:
        for x0, y0, x1, y1 in slabs(rng, (-a, -b, a, b), (2.0, 3.0), (2.4, 4.2)):
            G.box((x0 + 0.012, y0 + 0.012, z0), (x1 - 0.012, y1 - 0.012, z1 - rng.uniform(0, 0.008)), mat, xf=xf)
    G.box((-half[0] + 0.05, -half[1] + 0.05, z0), (half[0] - 0.05, half[1] - 0.05, z1 - 0.05), "precinct.joint", xf=xf)


def dais(G):
    """Pale three-level dais with stairs on three sides and the bronze block that carries the kirin."""
    s, rng = "precinct.marble", np.random.default_rng(23)
    n, rise = 5, 2.45 / 5
    for i in range(n):
        a, b = 15.8 - 3.5 * i / n, 21.4 - 3.4 * i / n
        z = rise * i
        ashlar(G, (a, b), z, z + rise - 0.13, "precinct.riser", rng)
        ashlar(G, (a + 0.20, b + 0.20), z + rise - 0.16, z + rise, s, rng, 3.1, 1.4, i == n - 1)
    stairs(G, frame(0, -23.0, 0, 90), 5.0, 5.1, 2.45, 8, s, (0.9, 0.42), riser="precinct.riser")
    for t, yaw in ((-1, 0), (1, 180)):
        m = frame(t * 17.2, -0.2, 0, yaw)
        stairs(G, m, 5.5, 5.0, 2.45, 8, s, (0.7, 0.30), riser="precinct.riser")
        for q in (-1, 1):                                                  # sloping handrail on short posts
            y = q * 3.1
            bar(G, (-0.5, y, 1.15), (5.0, y, 3.65), 0.46, 0.42, s, xf=m)
            for x in (-0.25, 2.3, 4.8):
                G.box((x - 0.2, y - 0.2, 0), (x + 0.2, y + 0.2, 1.2 + (x + 0.5) * 0.4545), s, xf=m)
    ashlar(G, (9.12, 14.82), 2.4, 2.72, s, rng, 2.6)
    ashlar(G, (9.0, 14.7), 2.70, 3.55, "precinct.facing", rng, 2.2)
    G.box((-8.75, -14.45, 3.5), (8.75, 14.45, 3.75), "precinct.beam")
    ashlar(G, (9.0, 14.7), 3.72, 4.82, "precinct.facing", rng, 2.5)
    ashlar(G, (9.16, 14.86), 4.78, 5.10, s, rng, 2.9, 1.2, True)
    # block: moulded foot, sunk panels with a relief of clouds, heavy slab
    m, b = frame(0, -5.2), "precinct.bronze"
    for w, z0, z1 in ((4.95, 5.1, 5.45), (4.70, 5.45, 5.7), (4.25, 5.7, 8.2), (4.55, 8.0, 8.35), (4.75, 8.35, 8.6), (5.0, 8.6, 9.25)):
        G.box((-w, -w - 0.25, z0), (w, w + 0.25, z1), b, xf=m)
    block(G, (-5.0, -5.25, 5.0, 5.25), (-4.85, -5.1, 4.85, 5.1), 9.25, 9.4, b, m)
    for yaw in (0, 90, 180, 270):
        q = m @ Matrix.Rotation(math.radians(yaw), 4, "Z")
        d = 4.5 if yaw % 180 == 0 else 4.25
        for z in (5.7, 7.72):
            G.box((-4.1, -d - 0.16, z), (4.1, -d + 0.1, z + 0.28), b, xf=q)
        for x in (-4.2, -1.55, 1.27, 3.92):
            G.box((x, -d - 0.16, 5.7), (x + 0.28, -d + 0.1, 8.0), b, xf=q)
        for x in (-2.75, 0.0, 2.75):
            for sgn in (-1, 1):                                            # paired scrolls either side of a boss
                a = np.linspace(0, 1.6 * math.pi, 16)
                r = 0.52 * (1 - a / a[-1] * 0.72)
                p = np.c_[x + sgn * (0.50 + r * np.cos(a)), np.full(16, -d - 0.03), 6.75 + r * np.sin(a)]
                p = np.array([(q @ Matrix.Translation(v)).translation for v in p])
                sweep(G, p, 0.15 * np.linspace(0.7, 1.1, 16), 0.14, b, 8, 2, np.array(q.col[1])[:3])
            G.lathe([(0.02, 0.22), (0.2, 0.17), (0.28, 0.0)], b, 12, q @ Matrix.Translation((x, -d, 7.25)) @ Matrix.Rotation(math.pi / 2, 4, "X"))


def court(draft):
    rng = np.random.default_rng(11)
    tiles = [slabs(rng, LOWER), slabs(rng, UPPER)]
    paving("precinct.court", tiles[0] + tiles[1], court_dirt, "precinct.court", 3.0 if draft else 1.6)
    T = Tiles()
    for t, area in zip(tiles, (LOWER, UPPER)):
        joints(T, rng, t, area)
    inlay(T)
    T.obj("precinct.inlay")
    G = Geo()
    dais(G)
    pyramid(G, (35.6, -43.7), (12.0, 12.2), (7.3, 7.3), 0.0, 6.0)
    # sunk blue square: red kerb, pale rim inside, water-smooth slab 0.35 m down
    for x0, y0, x1, y1 in ((31.1, 43.7, 42.9, 44.9), (31.1, 59.0, 42.9, 60.2), (31.1, 44.9, 32.3, 59.0), (41.7, 44.9, 42.9, 59.0)):
        G.box((x0, y0, -0.5), (x1, y1, 0.16), "precinct.inlay")
    G.box((32.2, 44.8, 0.02), (41.8, 59.1, 0.06), "precinct.pool")
    for (x, y), k in zip(((-20.2, 27), (20, 27), (-20.2, -31), (20.4, -31)), (3, 3, 2, 2)):
        small_altar(G, x, y, k)
    put(G, "precinct.court things", 0.045)


# ---- Phoenix terrace ------------------------------------------------------------------------------------------------
def obelisk(G, x, y, horns):
    """Black truncated pyramid with converging red ribs, SPEC 1.5."""
    m, b = frame(x, y), "precinct.altar"
    half = lambda z: 3.15 - (z - 1.4) * 0.298
    block(G, (-3.95, -3.95, 3.95, 3.95), (-3.88, -3.88, 3.88, 3.88), 0, 1.05, b, m)
    block(G, (-3.88, -3.88, 3.88, 3.88), (-3.35, -3.35, 3.35, 3.35), 1.05, 1.42, b, m)
    block(G, (-3.15, -3.15, 3.15, 3.15), (-1.75, -1.75, 1.75, 1.75), 1.4, 6.1, b, m)
    for a, c, z0, z1 in ((1.8, 2.05, 6.0, 6.3), (2.05, 1.98, 6.3, 6.62), (1.55, 1.5, 6.62, 7.1), (1.5, 1.1, 7.1, 7.5)):
        block(G, (-a, -a, a, a), (-c, -c, c, c), z0, z1, b, m)
    G.box((-0.55, -0.4, 7.45), (0.55, 0.4, 7.58), b, xf=m)
    for yaw in (0, 90, 180, 270):
        q = m @ Matrix.Rotation(math.radians(yaw), 4, "Z")
        out = np.array([0, -1.0, 0.298])
        face = lambda u, z: (u * half(z), -half(z) - 0.02, z)
        bar(G, face(-0.80, 5.6), face(0.80, 5.6), 0.18, 0.12, "precinct.crimson", out, q)
        for u in (-0.72, -0.24, 0.24, 0.72):
            bar(G, face(u, 1.8), face(u, 5.6), 0.26, 0.14, "precinct.crimson", out, q)
        for t in (-1, 1):                                                  # raised corner arrises
            bar(G, face(t * 0.985, 1.45), face(t * 0.985, 6.0), 0.26, 0.14, "precinct.step", out, q)
    if horns:
        for s in (-1, 1):
            sweep(G, [(x + s * 1.75, y - 1.2, 6.55), (x + s * 2.3, y - 1.25, 6.8), (x + s * 2.45, y - 1.2, 7.4), (x + s * 2.1, y - 1.1, 8.0)],
                  [0.34, 0.32, 0.22, 0.04], [0.34, 0.30, 0.2, 0.04], "precinct.ridge", 8)
        G.lathe([(0.24, 7.5), (0.3, 7.7), (0.1, 7.9), (0.16, 8.1), (0.02, 8.45)], "precinct.crimson", 10, m)


def altar(G, T):
    """Stepped black altar with inlaid red bands, three stairs, and the hexagonal plinth the bird stands on."""
    b, red, step, rng = "precinct.altar", "precinct.inlay", "precinct.step", np.random.default_rng(31)
    mid, bird = -109.0, plan.BEASTS["phoenix"]["at"][1]
    block(G, (-14.6, -10.3, 14.6, 10.3), (-14.6, -10.3, 14.6, 10.3), 0, 0.42, b, frame(0, mid))
    for x, y, w, d in ((-9.05, mid, 5.1, 9.85), (9.05, mid, 5.1, 9.85), (0, mid + 0.5, 4.0, 9.35)):       # the middle stands back for the stair
        ashlar(G, (w, d), 0.40, 1.16, b, rng, 3.6, xf=frame(x, y))
        ashlar(G, (w + 0.05, d + 0.17), 1.14, 1.5, b, rng, 4.2, 1.6, True, frame(x, y))
    c = frame(0, -108.2)
    ashlar(G, (10.55, 7.95), 1.45, 2.30, b, rng, 3.4, xf=c)
    ashlar(G, (10.78, 8.2), 2.28, 2.6, b, rng, 3.8, 1.6, True, c)
    # red band round tier 1, open at the stairs
    for x0, y0, x1, y1 in ((-13.3, -118.1, -4.7, -116.95), (4.7, -118.1, 13.3, -116.95), (-13.3, -99.75, 13.3, -98.95),
                           (-13.3, -116.95, -12.1, -111.8), (-13.3, -104.6, -12.1, -99.75), (12.1, -116.95, 13.3, -111.8), (12.1, -104.6, 13.3, -99.75)):
        G.box((x0, y0, 1.45), (x1, y1, 1.53), red)
    stairs(G, frame(0, -121.4, 0, 90), 6.4, 5.0, 2.6, 11, step, (0.85, 0.55), b, b, 0.13)
    for s in (-1, 1):
        for y, z in ((-121.75, 0.0), (-116.2, 2.6)):
            G.box((s * 3.62 - 0.55, y - 0.45, z), (s * 3.62 + 0.55, y + 0.45, z + 0.9), b)
        q = frame(s * 19.3, -108.2, 0, 0 if s < 0 else 180)
        stairs(G, q, 5.4, 8.6, 2.6, 11, step, (0.6, 0.62), b, b, 0.16)
        for t in (-1, 1):                                                  # pale line along each cheek's back
            bar(G, (-0.1, t * 3.0, 0.68), (8.6, t * 3.0, 3.26), 0.30, 0.10, step, xf=q)
    a = np.linspace(0, 2 * math.pi, 97)
    oval = lambda rx, ry, t: np.c_[rx * np.cos(t), bird + ry * np.sin(t)]
    ribbon(T, oval(6.55, 4.85, a), 1.2, 2.625, red)
    for k in (0.62, 2.52, 3.76, 5.66):                                     # broken arcs in the corners
        t = np.linspace(k - 0.24, k + 0.24, 14)
        ribbon(T, oval(9.6, 6.5, t), 0.75 * np.clip(np.sin(np.linspace(0.25, 2.9, 14)) * 1.5, 0.35, 1), 2.628, red)
    for r0, r1, z0, z1, mat in ((4.6, 4.55, 2.58, 2.80, b), (4.55, 4.40, 2.80, 2.90, step), (3.60, 3.50, 2.88, 3.38, b), (3.50, 3.32, 3.38, 3.50, step),
                                (3.30, 3.24, 3.48, 3.60, b)):
        hexa = lambda r: [(r * math.cos(t), r * 0.86 * math.sin(t)) for t in np.arange(6) * math.pi / 3]
        p, q = hexa(r0), hexa(r1)
        v = [(x, y + bird, z0) for x, y in p] + [(x, y + bird, z1) for x, y in q]
        G.add(v, [(i, (i + 1) % 6, 6 + (i + 1) % 6, 6 + i) for i in range(6)] + [tuple(range(6, 12))], mat)


def lamp(G, x, y):
    """Black pillar with sunk faces under a small white stone lantern."""
    m, b, w = frame(x, y) @ Matrix.Scale(0.95, 4), "precinct.altar", "coping"
    block(G, (-0.90, -0.90, 0.90, 0.90), (-0.86, -0.86, 0.86, 0.86), 0, 0.32, b, m)
    block(G, (-0.80, -0.80, 0.80, 0.80), (-0.66, -0.66, 0.66, 0.66), 0.32, 0.62, b, m)
    block(G, (-0.62, -0.62, 0.62, 0.62), (-0.57, -0.57, 0.57, 0.57), 0.6, 3.75, b, m)
    block(G, (-0.56, -0.56, 0.56, 0.56), (-0.92, -0.92, 0.92, 0.92), 3.70, 4.08, b, m)
    G.box((-0.98, -0.98, 4.06), (0.98, 0.98, 4.24), w, xf=m)
    G.box((-0.60, -0.60, 4.2), (0.60, 0.60, 5.02), "precinct.riser", xf=m)
    for turn in range(4):
        q = m @ Matrix.Rotation(turn * math.pi / 2, 4, "Z")
        for u in (-0.56, 0.56):                                                # pillar's corner strips, then the lantern's frame
            G.box((u - 0.13, -0.72, 0.6), (u + 0.13, -0.54, 3.78), b, xf=q)
        for z in (0.62, 2.0, 3.5):
            G.box((-0.6, -0.70, z), (0.6, -0.54, z + 0.22), b, xf=q)
        G.box((-0.76, -0.76, 4.22), (-0.50, -0.50, 5.05), w, xf=q)
        G.box((-0.6, -0.74, 4.22), (0.6, -0.58, 4.40), w, xf=q)
        G.box((-0.6, -0.74, 4.88), (0.6, -0.58, 5.05), w, xf=q)
        G.box((-0.06, -0.70, 4.38), (0.06, -0.58, 4.90), w, xf=q)
    G.box((-0.98, -0.98, 5.02), (0.98, 0.98, 5.18), w, xf=m)
    block(G, (-0.96, -0.96, 0.96, 0.96), (-0.42, -0.42, 0.42, 0.42), 5.18, 5.52, w, m)
    G.box((-0.34, -0.34, 5.5), (0.34, 0.34, 5.68), w, xf=m)


def terrace(draft):
    """Floor, red drawing, parapets on their retaining walls, stair to the void, lamps, obelisks and the altar base."""
    west = [q[:2] for q in plan.LAYOUT["terrace_parapet_W"]]
    east = [q[:2] for q in plan.LAYOUT["terrace_parapet_E"]]
    west, east = west[:-1] + [(-61.0, -82.0)], east[:-1] + [(61.2, -82.0)]
    outline = [(-7.3, -129.2)] + west + east[::-1] + [(7.3, -129.2)]
    import bmesh
    bm = bmesh.new()
    f = bm.faces.new([bm.verts.new((*q, 0.0)) for q in outline])
    bmesh.ops.triangulate(bm, faces=[f])
    bmesh.ops.subdivide_edges(bm, edges=bm.edges[:], cuts=1)
    for q in bm.faces:
        if q.normal.z < 0:
            q.normal_flip()
    me = bpy.data.meshes.new("precinct.terrace")
    bm.to_mesh(me)
    bm.free()
    me.materials.append(materials.get("precinct.terrace"))
    object_from(me)
    T, G = Tiles(), Geo()
    red = "precinct.inlay"
    line = lambda a, b, w, z=0.012: ribbon(T, np.linspace(a, b, max(int(math.dist(a, b) / 3), 2)), w, z, red)
    for s in (-1, 1):
        for y, w in ((-103.9, 0.9), (-107.05, 1.8), (-109.9, 0.9)):
            line((s * 26.5, y), (s * 13, y), w)
        line((s * 4.2, -120), (s * 4.2, -127), 0.9)
        for x in (29.3, 31.3):
            line((s * x, -106.8), (s * x, -90.2), 0.75, 0.014)
        # ring: broken where the triple lines cross it
        for a0, a1 in ((0.142, math.pi / 2), (-math.pi / 2 + 0.17, -0.205)):
            t = np.linspace(a0, a1, 48)
            ribbon(T, np.c_[s * 22.95 * np.cos(t), -106.4 + 17.05 * np.sin(t)][::s], 1.15, 0.016, red)
    line((0, -120), (0, -127), 2.8)
    rng = np.random.default_rng(5)
    for _ in range(16):
        n, a = rng.integers(6, 14), rng.uniform(-0.6, 0.6)
        p = np.array([rng.uniform(-48, 48), rng.uniform(-112, -90)]) + np.cumsum(np.c_[np.cos(a + rng.normal(0, 0.2, n)), np.sin(a + rng.normal(0, 0.2, n))] * 0.8, 0)
        ribbon(T, p, 0.06 * np.linspace(1, 0.2, n), 0.008, "precinct.joint")
    T.obj("precinct.terrace inlay")
    # parapet: coping proud of the wall on both faces, retaining wall below, going down past the rock's lip
    section = [(0.15, -13.0), (0.0, 1.05), (0.18, 1.12), (0.18, 1.42), (0.08, 1.5), (-0.95, 1.5), (-1.05, 1.42), (-1.05, 1.12), (-0.88, 1.05), (-0.88, -0.5)]
    mats = ["precinct.retaining"] + ["coping"] * 7 + ["precinct.retaining"]
    for path in (west[::-1], east):
        course(G, path, section, mats, -13.0, 1.05)
    for s in (-1, 1):                                                      # short return to the stair's posts
        G.box((min(s * 6.9, s * 12.9), -129.3, -13), (max(s * 6.9, s * 12.9), -128.35, 1.1), "precinct.retaining")
        G.box((min(s * 6.9, s * 12.9), -129.45, 1.1), (max(s * 6.9, s * 12.9), -128.2, 1.5), "coping")
    void_stair(G)
    for s in (-1, 1):
        lamp(G, s * 7.8, -126.4)
    for x, y, horns in ((-29.9, -110, False), (29.9, -110, False), (-28.9, -87, True), (29.2, -87, True)):
        obelisk(G, x, y, horns)
    T2 = Tiles()
    altar(G, T2)
    T2.obj("precinct.altar inlay")
    put(G, "precinct.terrace things", 0.05)


def void_stair(G):
    """White stair falling south from y -129; the last flight is broken off over nothing."""
    rng = np.random.default_rng(2)
    n, run, rise = 40, 0.55, 0.275
    end = n * run
    for i in range(n):
        y, z = -129.2 - i * run, -rise * (i + 1)
        left = max(0, i - (n - 9))                                         # treads lose their ends towards the break
        x0, x1 = -5.5 + left * rng.uniform(0.1, 0.55), 5.5 - left * rng.uniform(0.0, 0.7)
        G.box((x0, y - run - 0.04, z - 1.4 - 0.4 * rng.random()), (x1, y + 0.02, z - 0.05), "pale_stone")
        G.box((x0, y - run - 0.10, z - 0.09), (x1, y, z), "pale_stone")
    G.box((-5.5, -129.4, -4.0), (5.5, -127.5, -0.02), "pale_stone")
    slope = rise / run
    for s, cut in ((-1, end - 3.4), (1, end - 1.2)):
        side = [(0, -3.2), (0, 1.15), (0.6, 1.25), (cut, 1.15 - slope * cut), (cut + 0.5, 0.4 - slope * cut), (cut - 0.3, -0.7 - slope * cut), (cut - 1.1, -2.0 - slope * cut), (cut - 2.4, -2.9 - slope * cut)]
        extrude(G, side, 1.5, "coping", frame(s * 6.25, -129.2, 0, -90), 0.10)
        m = frame(s * 6.25, -129.6)
        block(G, (-0.95, -0.95, 0.95, 0.95), (-0.92, -0.92, 0.92, 0.92), -3.0, 2.2, "coping", m)
        block(G, (-1.12, -1.12, 1.12, 1.12), (-1.12, -1.12, 1.12, 1.12), 2.2, 2.5, "coping", m)
        block(G, (-1.02, -1.02, 1.02, 1.02), (-0.7, -0.7, 0.7, 0.7), 2.5, 3.0, "coping", m)


# ---- Walls and gates of the island ----------------------------------------------------------------------------------
SPLAY = (107.0, 117.5)          # outer half width of the upper court at its south and north end (SPEC 1.2, splay)


def precinct_walls():
    T, G = Tiles(), Geo()
    a, b = SPLAY
    lean = math.degrees(math.atan2(b - a, 204.7))
    at = lambda y: a + (b - a) * (y - 39.5) / 204.7
    wall(T, G, [(12.2, -85.1), (61.4, -85.1), (61.4, -15.5)])
    wall(T, G, [(-61.4, -15.5), (-61.4, -85.1), (-12.2, -85.1)])
    for line in ([(61.4, 3.5), (61.4, 39.5), (a, 39.5), (at(120.5), 120.5)], [(at(141.0), 141.0), (b, 244.2), (-b, 244.2), (-at(141.0), 141.0)],
                 [(-at(120.5), 120.5), (-a, 39.5), (-61.4, 39.5), (-61.4, 3.5)]):
        wall(T, G, line, 3.4 if line[1][1] > 200 else 1.5, rise=2.6 if line[1][1] > 200 else 2.1)
    wall(T, G, [(-264, 251.0), (-203, 251.0)], 3.7, deep=9.0, rise=2.6)
    wall(T, G, [(-179, 251.0), (-b + 2, 251.0)], 3.7, rise=2.6)
    gatehouse(T, G)
    for s in (-1, 1):
        side_gate(T, G, s * 58.6, -6.0, 90)
        side_gate(T, G, s * (at(130) - 2.8), 130.0, 90 - s * lean)
    far_gate(T, G)
    T.obj("precinct.tiles")
    put(G, "precinct.walls", 0.05)


def boulders(*args):
    """palace.py's violet rocks. If the palace itself is not built its module is let go again: stage.py asks every loaded
    module for its changes per view, and palace.py's need the palace."""
    built = "palace" in sys.modules
    from palace import boulders as lay
    lay(*args)
    if not built:
        del sys.modules["palace"]


def foot_stones():
    """Violet boulders half buried along the outer foot of the south and shoulder walls."""
    rng = np.random.default_rng(17)
    rows = [(-59.0, -18.5, -87.3, 0.0, 2.0, 2.0), (18.5, 59.0, -87.3, 0.0, 2.0, 2.0), (-107, -64.5, 37.0, 0.5, 3.1, 3.3), (64.5, 106, 37.0, 0.5, 3.0, 3.2), (66, 106, 33.6, 0.5, 3.0, 3.2)]
    for i, (x0, x1, y, z, step, mean) in enumerate(rows):                    # two rows by the lake
        n = int((x1 - x0) / step)
        t = (np.arange(n) + 0.5 + rng.uniform(-0.25, 0.25, n)) / n
        size = mean * rng.choice([0.70, 0.92, 1.1, 1.4], n, p=[0.25, 0.35, 0.28, 0.12])
        boulders(np.c_[x0 + (x1 - x0) * t, y + 0.4 - size * 0.6 + rng.uniform(-0.3, 0.3, n), np.full(n, z)], size, i, f"precinct.boulders.{i}")
    # grey stones that rolled out over the terrace, a few to a heap
    p = np.concatenate([np.array(c) + rng.normal(0, (1.6, 0.8), (n, 2)) for c, n in (((-47, -93.5), 4), ((-39.5, -96.0), 5), ((38, -92.5), 4), ((46, -92.0), 4), ((53.5, -97.0), 3))])
    size = rng.uniform(0.25, 0.75, len(p))
    size[-1] = 1.5
    boulders(np.c_[p, np.zeros(len(p))], size, 9, "precinct.rubble")
    for q in bpy.data.collections["precinct.rubble.src"].objects:
        q.material_slots[0].link = "OBJECT"
        q.material_slots[0].material = materials.get("precinct.rubble")


# ---- Silhouette of painting 2 ---------------------------------------------------------------------------------------
# Sizes are the painted widths divided by what a square turned by its yaw shows of itself to the eye of painting 2.
def beak(G, at, yaw, tall):
    """Half the sagging ridge of a corner tower: from the middle it swells, sweeps up into a blade and throws a beak outwards."""
    out = np.array([math.cos(yaw), math.sin(yaw), 0.0])

    def curve(pts, girth, flat, power):
        path = bezier([np.asarray(at) + out * a + UP * b for a, b in pts], 6)
        g = np.interp(np.linspace(0, 1, len(path)), np.linspace(0, 1, len(girth)), girth)
        sweep(G, path, g, g * flat, "precinct.horn", 12, power, np.cross(out, UP))
    curve([(-4.1, -0.25), (-2.6, -0.10), (-1.2, 0.42), (-0.1, 1.30), (0.62, 2.45), (0.74, 1.4 + 2.2 * tall), (0.52, 1.4 + 3.7 * tall), (0.72, 1.4 + 5.2 * tall)],
          (0.80, 0.95, 1.25, 1.62, 1.66, 1.02, 0.52, 0.05), 0.62, 2.6)
    curve([(-0.2, 1.5), (0.80, 2.25), (1.35, 2.40), (1.80, 2.85)], (1.25, 1.05, 0.62, 0.08), 0.62, 2.4)


def needle(G, at, h, r, mat="precinct.horn"):
    """Turned spike with a swollen foot."""
    G.lathe([(r, -0.3), (r * 1.15, h * 0.10), (r * 0.80, h * 0.24), (r * 0.42, h * 0.45), (r * 0.26, h * 0.72), (0.02, h)], mat, 10, Matrix.Translation(at))


def corner_tower(T, G, x, y, z, yaw, far=False):
    """Battered watch-tower with a corbelled balcony, SPEC 3.4. yaw (degrees) is the direction of its ridge.

    The two near ones carry beaks and three needles; the far ones are slimmer, and their gable with a knob looks forward.
    """
    m, a = frame(x, y, z, yaw), math.radians(yaw)
    k, up = (0.85, 1.9) if far else (1.0, 0.0)
    wall_, dark, pale = "precinct.tower", "precinct.beam", "precinct.trim"
    z1 = 14.0 + up
    half = lambda h: k * (5.75 - 0.68 * h / 14.0)                             # face of the shaft at height h
    block(G, (-half(-9), -half(-9), half(-9), half(-9)), (-half(z1), -half(z1), half(z1), half(z1)), -9.0, z1, wall_, m, z1)
    d1, d2 = 5.15 * k, 6.75 * k                                               # corbel at its foot and its head
    block(G, (-d1, -d1, d1, d1), (-d2, -d2, d2, d2), z1, z1 + 1.8, dark, m)
    G.box((-d1 - 0.18, -d1 - 0.18, z1 - 0.42), (d1 + 0.18, d1 + 0.18, z1 + 0.02), pale, xf=m)
    deck = z1 + 1.75
    G.box((-d2 - 0.1, -d2 - 0.1, deck), (d2 + 0.1, d2 + 0.1, deck + 0.5), pale, xf=m)
    G.box((-d2 + 0.12, -d2 + 0.12, deck + 0.5), (d2 - 0.12, d2 - 0.12, deck + 0.62), dark, xf=m)
    b, c = 4.55 * k, deck + 5.6                                               # lantern
    G.box((-b + 0.3, -b + 0.3, deck + 0.4), (b - 0.3, b - 0.3, c), "void", xf=m)
    for turn in range(4):
        q = m @ Matrix.Rotation(turn * math.pi / 2, 4, "Z")
        face = lambda u, h, off=0.0: (u * half(h), -half(h) - off, h)
        out = np.array([0, -1.0, 0.05])
        for u in (-0.90, 0.90):                                               # plaster corner strips, then dark framing between
            bar(G, face(u, -9, -0.06), face(u, z1 - 0.4, -0.06), 1.05 * k, 0.40, pale, out, q)
        for u in (-0.66, -0.13, 0.13, 0.66):
            bar(G, face(u, -9, -0.03), face(u, z1 - 0.4, -0.03), 0.62 * k, 0.30, dark, out, q)
        for h in (3.2, 9.6, 10.55, 13.0):
            bar(G, face(-0.80, h + up, 0.05), face(0.80, h + up, 0.05), 0.52 if h > 9 else 0.34, 0.30, dark, (0, -1, 0), q)
        for i in range(9):                                                    # struts of the corbel
            u = (i - 4) / 4.35
            bar(G, (u * d1, -d1 - 0.10, z1 + 0.05), (u * d2, -d2 - 0.02, z1 + 1.72), 0.52 * k, 0.30, pale, (0, -1, -0.6), q)
        r0, r1 = deck + 0.5, deck + 2.1                                       # parapet: sill, blocks and a heavy top rail
        n = 14 if far else 6
        w = d2 - 0.25
        for h0, h1, t in ((r0, r0 + 0.32, 0.22), (r1 - 0.42, r1, 0.26)):
            G.box((-w, -w - t, h0), (w, -w + t, h1), pale, xf=q)
        G.box((-w, -w + 0.10, r0), (w, -w + 0.16, r1 - 0.1), dark, xf=q)       # boarded behind, so no sky shows through
        for i in range(1, n):
            u = -w + 2 * w * i / n
            t = 0.12 if far else 0.24
            G.box((u - t, -w - 0.18, r0 + 0.3), (u + t, -w + 0.18, r1 - 0.4), pale, xf=q)
        G.box((-w - 0.32, -w - 0.32, r0 - 0.1), (-w + 0.32, -w + 0.32, r1 + 0.25), pale, xf=q)
        block(G, (-w - 0.32, -w - 0.32, -w + 0.32, -w + 0.32), (-w - 0.04, -w - 0.04, -w + 0.04, -w + 0.04), r1 + 0.25, r1 + 0.95, pale, q)
        for u in (-0.97, -0.36, 0.36, 0.97):                                  # lantern: posts, plaster panels, one open bay
            G.box((u * b - 0.22, -b - 0.1, deck + 0.5), (u * b + 0.22, -b + 0.2, c), dark, xf=q)
        for s in (-1, 1):
            G.box((min(s * b * 0.9, s * b * 0.44), -b + 0.05, deck + 0.5), (max(s * b * 0.9, s * b * 0.44), -b + 0.25, c - 0.8), wall_, xf=q)
            G.box((min(s * b * 0.88, s * b * 0.46), -b, deck + 2.9), (max(s * b * 0.88, s * b * 0.46), -b + 0.2, deck + 3.2), dark, xf=q)
        G.box((-b, -b - 0.12, c - 0.9), (b, -b + 0.2, c - 0.5), pale if far else dark, xf=q)
    e, top = 6.4 * k if far else 5.7, z + deck + (11.2 if far else 10.0)
    eave = z + deck + 5.4
    ridge = 4.4 * k if far else 4.0
    roof(T, G, (x, y), a, (e, e), (eave, top), (ridge, 0.0), 0.30 if far else 0.62, 1.55, pitch=0.72, r=0.18, curl=(1.5, 0.75, 4.2) if far else (2.3, 0.95, 5.0),
         size=0.50, tip=0.7 if far else 1.5, inner=(b, b), ridge="precinct.dim" if far else "precinct.ridge", fill="precinct.beam")
    for s in (-1, 1):
        p = frame(x, y, 0, yaw) @ Matrix.Translation((s * ridge, 0, top + 0.35))
        if far:
            G.lathe([(0.34, -0.2), (0.62, 0.35), (0.62, 0.9), (0.26, 1.25), (0.42, 1.6), (0.30, 2.0), (0.14, 2.6), (0.02, 3.0)], "precinct.dim", 12, p)
        else:
            beak(G, p.translation, a + (0 if s > 0 else math.pi), 1.28 if s * x < 0 else 0.86)
    if not far:
        for u, h in ((-2.0, 4.6), (0.0, 3.4), (2.0, 4.8)):
            needle(G, (frame(x, y, 0, yaw) @ Matrix.Translation((u, 0, top + 0.5))).translation, h, 0.40)


def spire_rings(G, x, y, z0, z1, r, mat="precinct.dim", rings=5):
    """Pagoda finial: a bowl, a stack of rings on a tapering mast and a long needle."""
    h = z1 - z0
    rows = [(r * 1.7, 0.0), (r * 1.9, h * 0.04), (r * 1.1, h * 0.08), (r * 1.4, h * 0.11), (r * 0.7, h * 0.15)]
    for i in range(rings):
        t, q = 0.18 + 0.075 * i, r * (1.05 - 0.11 * i)
        rows += [(r * 0.38, h * t), (q, h * (t + 0.012)), (q, h * (t + 0.030)), (r * 0.36, h * (t + 0.042))]
    G.lathe(rows + [(r * 0.30, h * 0.62), (r * 0.16, h * 0.85), (0.02, h)], mat, 14, Matrix.Translation((x, y, z0)))


def pagoda(T, G, x, y, yaw=20):
    """Four storeys on a flared base roof."""
    a, m = math.radians(yaw), frame(x, y, 0, yaw)
    for i, (z, e, b) in enumerate(((16.4, 5.7, 4.1), (20.4, 5.6, 3.9), (26.0, 5.2, 3.65), (31.5, 5.0, 3.45), (36.8, 4.5, 3.1))):
        up = 5.0 if i == 4 else 3.3
        if i:
            G.box((-b, -b, z - 4.2), (b, b, z + 0.4), "precinct.night_body", xf=m)
            for turn in range(4):
                q = m @ Matrix.Rotation(turn * math.pi / 2, 4, "Z")
                rail(G, (-b - 0.75, -b - 0.75), (b + 0.75, -b - 0.75), z - 3.1, 1.0, 6, "precinct.beam", 0.10, q, 0.07)
                for u in np.linspace(-b, b, 5):
                    G.box((u - 0.16, -b - 0.14, z - 3.4), (u + 0.16, -b + 0.1, z + 0.3), "precinct.beam", xf=q)
                G.box((-b - 0.8, -b - 0.8, z - 0.45), (b + 0.8, -b, z - 0.1), "precinct.beam", xf=q)
                for u in (-0.5, 0.5):
                    G.box((u * b - b * 0.18, -b - 0.05, z - 2.9), (u * b + b * 0.18, -b + 0.05, z - 0.9), "void", xf=q)
            G.box((-b - 1.0, -b - 1.0, z - 3.35), (b + 1.0, b + 1.0, z - 3.05), "precinct.beam", xf=m)
        top = 0.35 if i == 4 else b - 0.4
        roof(T, G, (x, y), a, (e, e), (z, z + up), (top, top), bend=1.5, pitch=0.75, r=0.18, curl=(0.95, 0.7, 3.2), size=0.36, tip=0.85, inner=(b, b),
             drop=0.25, rafters=0.7, ridge="precinct.dim")
    G.box((-4.3, -4.3, 4), (4.3, 4.3, 16), "precinct.night_body", xf=m)
    spire_rings(G, x, y, 41.8, 52.8, 0.55)


def kiosk(T, G, x, y):
    """Single pyramid roof with a ball and a rod."""
    m = frame(x, y, 0, 12)
    G.box((-3.7, -3.7, 6), (3.7, 3.7, 17.4), "precinct.night_body", xf=m)
    for turn in range(4):
        q = m @ Matrix.Rotation(turn * math.pi / 2, 4, "Z")
        for u in (-3.6, -1.2, 1.2, 3.6):
            G.box((u - 0.2, -3.9, 6), (u + 0.2, -3.6, 17.2), "precinct.beam", xf=q)
    roof(T, G, (x, y), math.radians(12), (5.1, 5.1), (17.2, 21.0), (0.7, 0.7), bend=1.5, pitch=0.75, r=0.18, curl=(0.7, 0.6, 2.6), size=0.36, tip=0.8, inner=(3.7, 3.7), ridge="precinct.dim")
    G.lathe([(0.95, 20.7), (1.05, 21.3), (0.5, 21.6), (0.75, 22.0), (0.62, 22.5), (0.2, 22.8), (0.16, 25.0), (0.26, 25.2), (0.02, 26.0)], "precinct.dim", 12, Matrix.Translation((x, y, 0)))


def gable_hall(T, G, x, y, yaw, half, z, top):
    """Long tiled roof with open gables; only its roof clears the wall."""
    a, m = math.radians(yaw), frame(x, y, 0, yaw)
    l, w = half
    G.box((-l + 1.2, -w + 1.6, z - 12), (l - 1.2, w - 1.6, z + 0.6), "precinct.night_body", xf=m)
    knob = lambda G, p, out: G.lathe([(0.34, -0.3), (0.52, 0.3), (0.30, 0.75), (0.38, 1.05), (0.03, 1.7)], "precinct.dim", 10, Matrix.Translation(p))
    roof(T, G, (x, y), a, (l, w), (z, top), (l - 0.02, 0.0), 0.02, 1.35, curl=(0.25, 0.3, 2.0), pitch=0.8, r=0.2, size=0.46, tip=0.0, inner=(l - 0.4, w - 1.6),
         finial=knob, ridge="precinct.dim", fill="precinct.night_beam")


def stupa(G, x, y, z, top, w):
    """Stepped bell with a spike."""
    h = top - z
    rows = [(0.50, -0.8), (0.50, 0.16), (0.42, 0.18), (0.42, 0.40), (0.30, 0.50), (0.28, 0.62), (0.16, 0.66), (0.20, 0.72), (0.09, 0.78), (0.05, 0.92), (0.004, 1.0)]
    G.lathe([(r * w, t * h) for r, t in rows], "precinct.night_body", 8, frame(x, y, z, 20))


def crown_tower(G, x, y):
    """Dark spire with three crowns of up-curved claws, a ball and a tall rod."""
    m, dark = frame(x, y), "precinct.beam"
    G.lathe([(4.7, -4), (4.5, 5.6), (5.1, 6.0), (5.1, 6.5), (3.7, 7.0), (3.4, 10.6), (2.9, 12.0), (3.3, 12.4), (2.6, 13.1), (2.2, 15.8), (2.6, 16.2), (2.0, 16.9), (1.7, 19.2), (2.1, 19.6),
             (1.3, 20.4), (0.9, 21.2), (1.25, 21.6), (1.25, 22.4), (0.7, 22.9)], dark, 12, m, False)
    for i in range(8):                                                        # buttresses that end in claws as well
        t = 2 * math.pi * (i + 0.3) / 8
        q = m @ Matrix.Rotation(t, 4, "Z")
        block(G, (4.0, -0.55, 6.3, 0.55), (4.0, -0.45, 5.6, 0.45), -4.0, 7.2, dark, q)
        out = np.array([math.cos(t), math.sin(t), 0.0])
        horn(G, np.array([x, y, 7.0]) + out * 4.6, out, [(0, 0), (0.7, 0.2), (1.1, 1.0), (0.95, 1.8), (1.1, 2.5)], 0.62, "precinct.tower")
    G.lathe([(0.7, 22.8), (0.42, 23.4), (0.36, 30.0), (0.27, 36.6), (0.40, 36.9), (0.34, 37.3), (0.02, 37.6)], "precinct.tower", 12, m)
    for z, r, h, n in ((11.6, 4.3, 3.3, 10), (15.6, 3.6, 2.9, 8), (19.0, 2.9, 2.4, 8)):
        G.lathe([(r * 0.62, z - 0.5), (r * 0.98, z + 0.1), (r * 0.98, z + 0.4), (r * 0.60, z + 0.7)], dark, 16, m)
        for i in range(n):
            t = 2 * math.pi * (i + 0.18) / n
            out = np.array([math.cos(t), math.sin(t), 0.0])
            horn(G, np.array([x, y, z]) + out * r * 0.55, out, [(0, 0), (r * 0.38, 0.05), (r * 0.52, h * 0.35), (r * 0.44, h * 0.7), (r * 0.50, h)], 0.62, "precinct.tower")


def red_pyramid(G, x, y):
    """The lattice pyramid as painting 2 has it: larger, closed by a small red box, louvred outer panels."""
    red, m = "precinct.red", frame(x, y)
    z0, z1, a, b = 2.0, 15.6, 16.2, 3.9                                     # half widths at foot and rim
    side = lambda h: a + (b - a) * (h - z0) / (z1 - z0)
    block(G, (-a + 0.5, -a + 0.5, a - 0.5, a - 0.5), (-b + 0.5, -b + 0.5, b - 0.5, b - 0.5), z0, z1 - 0.2, "precinct.glass", m)
    G.box((-2.0, -2.0, z1 - 0.3), (2.0, 2.0, z1 + 1.9), red, xf=m)
    G.box((-2.25, -2.25, z1 + 1.55), (2.25, 2.25, z1 + 1.95), red, xf=m)
    for turn in range(4):
        q = m @ Matrix.Rotation(turn * math.pi / 2, 4, "Z")
        at = lambda u, h, off=0.0: (u * side(h), -side(h) - off, h)
        out = (0, -1, (a - b) / (z1 - z0))
        bar(G, at(-1, z0), at(-1, z1), 1.0, 0.8, red, out, q)
        for u in (-0.27, 0.27):
            bar(G, at(u, z0), at(u, z1), 0.80, 0.5, red, out, q)
        bar(G, at(-1.02, z1), at(1.02, z1), 0.7, 0.75, red, xf=q)
        for h in np.arange(5.0, z1 - 1, 1.55):
            for s in (-1, 1):
                bar(G, at(s * 0.36, h, -0.12), at(s * 0.86, h, -0.12), 0.34, 0.26, red, xf=q)


# ---- Rough stones of the skyline: clay ------------------------------------------------------------------------------
def monolith(clay, z0, z1, foot, top, yaw, seed, bites, chamfer=0.22):
    """Tapering slab-sided stone about the axis with cut corners, a broken head and chunks knocked off its arrises."""
    rng = np.random.default_rng(seed)
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    k = (top - foot) / (z1 - z0)
    slant = rng.uniform(-0.35, 0.35, 2)

    def f(x, y, z):
        u, v = np.abs(x * c + y * s), np.abs(y * c - x * s)
        h = foot + k * (z - z0)
        d = np.maximum(np.maximum(u, v) - h, (u + v) * 0.7071 - h * (1.4142 - chamfer))
        return np.maximum(np.maximum(d, z - z1 - slant[0] * x - slant[1] * y), z0 - z).astype(np.float32)
    r = foot * 1.45
    clay.shape(f, (-r, -r, z0), (r, r, z1 + 0.5 * top))
    for _ in range(bites):
        z = rng.uniform(z0 + 1, z1)
        e, q = foot + k * (z - z0), math.radians(yaw) + math.pi / 4 + rng.integers(4) * math.pi / 2 + rng.normal(0, 0.2)
        turn = np.array(Matrix.Rotation(rng.uniform(0, 3), 3, "Z") @ Matrix.Rotation(rng.uniform(-0.5, 0.5), 3, "X"))
        size = rng.uniform(0.5, 1.3) * e * 0.25
        clay.cut.box((math.cos(q) * e * 1.22, math.sin(q) * e * 1.22, z), (size, size, size * rng.uniform(1.0, 3.2)), 0.05, turn=turn)


def hewn(x, y, z):
    """Split faces: steps between tall cells, and a little grain."""
    a, b, who = sdf.cells(x * 0.75, y * 0.75, z * 0.20, 5)
    return (who - 0.5) * 0.16 * sdf.F(1) + 0.07 * sdf.fbm3(x * 1.1, y * 1.1, z * 0.7, 3, 9)


def stones(voxel):
    """Tall obelisk, blunt obelisk, stump and small shrine at their own origins, then the crag."""
    out = []
    for parts in ([(6.0, 25.6, 5.3, 4.45, -20, 3, 9), (24.5, 48.6, 3.75, 2.85, -20, 7, 7)], [(-6.0, 26.4, 6.3, 3.0, 8, 12, 12)], [(-8.0, 7.6, 2.75, 1.65, -8, 21, 5)],
                  [(-8.0, 7.0, 2.7, 1.9, 8, 31, 5), (6.6, 10.0, 1.15, 0.7, 8, 33, 2), (9.6, 12.8, 0.45, 0.12, 8, 34, 0)]):
        clay = sdf.Clay()
        for p in parts:
            monolith(clay, *p)
        clay.detail(hewn, 0.32)
        out += clay.mesh(voxel)
    # crag: peaks whose flanks are folded into sharp ribs, dark clefts between them
    clay = sdf.Clay()
    peaks = [(0.0, 0.0, 34.6, 1.75, 11, 0.1), (-5.6, -2.5, 29.4, 1.55, 9, 0.5), (6.6, -2.0, 28.4, 1.65, 9, 0.3), (-10.6, -3.0, 22.6, 1.35, 7, 0.8), (-15.0, -3.0, 17.0, 1.2, 6, 0.2), (11.4, -2.5, 20.6, 1.5, 7, 0.6)]

    def ribs(x, y, z):
        high = np.full(x.shape, -9.0)
        for px, py, pz, steep, n, turn in peaks:
            u, v = x - px, (y - py) * 1.25
            r = np.hypot(u, v)
            t = np.arctan2(v, u) / (2 * math.pi) * n + turn + 0.8 * sdf.fbm3(x * 0.12, y * 0.12, z * 0.08, 2, n)
            fold = np.abs((t % 1.0) - 0.5) * 2.0                              # 0 on the crest, 1 in the cleft
            high = np.maximum(high, pz - steep * (r + np.minimum(r, 5.0) * 0.46 * fold) - 0.4 * np.minimum(r, 1.2))
        return ((z - high) * 0.40).astype(np.float32)
    clay.shape(ribs, (-26, -20, 3), (24, 18, 36))
    clay.keep.box((0, 0, 21), (40, 40, 18))
    clay.detail(lambda x, y, z: 0.45 * sdf.fbm3(x * 0.4, y * 0.4, z * 0.25, 3, 2) + 0.9 * (sdf.cells(x * 0.36, y * 0.36, z * 0.20, 3)[2] - 0.5), 0.9)
    return out + list(clay.mesh(voxel * 1.6))


def skyline():
    """Everything painting 2 shows behind the wall that painting 3 does not have, and the towers with their wing walls."""
    T, G = Tiles(), Geo()
    for s in (-1, 1):
        corner_tower(T, G, s * 68.2, -81.0, -4.7, s * 24)
        corner_tower(T, G, s * 168.4, 10.0, -19.5, 90 - s * 63, True)
    pagoda(T, G, 72.0, 45.0)
    kiosk(T, G, -86.0, 35.0)
    crown_tower(G, -127.5, 25.0)
    red_pyramid(G, 33.0, -35.0)
    roof(T, G, (87.5, 35.0), math.radians(8), (7.4, 4.8), (13.8, 17.4), (4.9, 0.0), bend=1.35, curl=(0.5, 0.4, 2.4), pitch=0.8, r=0.2, size=0.42, tip=0.5, inner=(6.4, 3.8),
         ridge="precinct.dim")
    G.box((-6.4, -3.8, 2.0), (6.4, 3.8, 14.2), "precinct.night_body", xf=frame(87.5, 35.0, 0, 8))
    G.lathe([(1.1, -3.0), (1.0, 0.6), (0.62, 0.9), (0.70, 1.6), (0.42, 2.2), (0.28, 5.6), (0.36, 8.2), (0.42, 8.5), (0.02, 9.6)], "precinct.tower", 12, Matrix.Translation((84.5, 35.0, 16.8)))
    gable_hall(T, G, -130.5, 5.0, 64, (6.6, 6.6), 0.4, 6.6)
    gable_hall(T, G, 110.0, 8.0, -64, (7.0, 7.2), 5.6, 12.4)
    stupa(G, 58.0, 50.0, 19.0, 31.5, 3.7)
    stupa(G, -125.0, 45.0, 9.0, 18.0, 3.0)
    T.obj("skyline.tiles", SKYLINE)
    put(G, "skyline", 0.05, SKYLINE)
    data = sdf.cached("precinct_stones", lambda: stones(0.16), *(inspect.getsource(f) for f in (monolith, hewn, stones)))
    for i, (name, x, y, mat) in enumerate((("obelisk", -71.8, 25.0, "granite"), ("blunt", 125.5, 5.0, "granite"), ("stump", -145.0, 5.0, "granite"), ("shrine", 146.0, 15.0, "granite"),
                                           ("crag", -51.5, 35.0, "crag"))):
        object_from(mesh_from(f"skyline.{name}", data[2 * i], data[2 * i + 1], f"precinct.{mat}"), None, SKYLINE, Matrix.Translation((x, y, 0)))


def wings():
    """Walls from the near towers down to the far ones: ridge 3.9 to -6.5 m, SPEC 3.4."""
    fall = 10.4 / math.dist((66.5, -81), (169, 10))
    for s in (-1, 1):
        T, G = Tiles(), Geo()
        line = [(66.5, -83.0), (169.0, 8.0)] if s > 0 else [(-169.0, 8.0), (-66.5, -83.0)]
        wall(T, G, line, grade=-s * fall, deep=16.0, rise=1.8, ridge=0.6)
        z = (3.9 if s > 0 else -6.5) - 11.9                                  # 11.9: ridge of the wall over its foot
        T.obj("wing.tiles", SKYLINE).location.z = z
        put(G, "wing.walls", 0.05, SKYLINE, z)


# Which of the day's materials gives way to which of the night's ("precinct." left out on the right).
NIGHT = {"precinct.beam": "night_beam", "precinct.cap": "night_cap", "precinct.pan": "night_pan", "precinct.ridge": "night_ridge", "precinct.horn": "night_horn", "precinct.tile": "night_tile",
         "precinct.wall": "night_wall", "precinct.foot": "night_wall", "precinct.body": "night_body", "gold_plank": "tower", "precinct.crimson": "beam",
         "pale_stone": "tower"}


def moonlight(objects):
    """Painting 2's grading for this module's own objects: browns for golds, and a warm lamp from the moon that only they see."""
    for o in objects:
        for slot in o.material_slots:
            if slot.material.name in NIGHT:
                slot.material = materials.get("precinct." + NIGHT[slot.material.name])
    d = bpy.data.lights.new("precinct.moonlight", "POINT")
    d.energy, d.color, d.shadow_soft_size, d.use_nodes = 1.0, (1.0, 0.78, 0.45), 6.0, True
    t = d.node_tree
    fall = t.nodes.new("ShaderNodeLightFalloff")                              # as far as the moon: no nearer means no brighter
    fall.inputs["Strength"].default_value = 46.0
    t.links.new(fall.outputs["Constant"], t.nodes["Emission"].inputs["Strength"])
    lamp = bpy.data.objects.new(d.name, d)
    lamp.location = MOON
    collection(COLL).objects.link(lamp)
    own = bpy.data.collections.new("precinct.moonlit")
    for o in objects:
        own.objects.link(o)
    lamp.light_linking.receiver_collection = own


def front(view):
    z = plan.FRONT["gate"] - 1.7                                              # the painted wall and gate stand that much lower still
    before = set(bpy.data.objects)
    T, G = Tiles(), Geo()
    wall(T, G, [(12.2, -85.1), (66.0, -85.1)], deep=8.0, rise=1.8, ridge=0.6)
    wall(T, G, [(-66.0, -85.1), (-12.2, -85.1)], deep=8.0, rise=1.8, ridge=0.6)
    gatehouse(T, G, 14.6, (11.4, 5.8, 17.8), (7.8, 21.2), 1.3)
    T.obj("precinct.tiles").location.z = z
    put(G, "precinct.walls", 0.05, z=z)
    skyline()
    wings()
    if plan.VIEWS[view]["light"] == "moon":
        moonlight(set(bpy.data.objects) - before)


def build(draft=False, view=None):
    if plan.front(view):
        front(view)
        return
    precinct_walls()
    court(draft)
    terrace(draft)
    foot_stones()
