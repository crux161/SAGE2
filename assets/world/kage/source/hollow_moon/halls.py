"""The three great interiors: phoenix hall (painting 5), kirin gate hall (painting 6) and throne hall (painting 7).

Each hall is a complete set in its own coordinates: the camera stands over the origin, y runs into the picture, and
the outside is seen through door and windows. Where a form was traced, it is given in pixels of its painting and put
back into space by `Lens`, so the match is exact by construction. Light is theatrical, as in the paintings: every group
of surfaces has its own linked lamps, because the painters lit undersides, nave faces and carpets one by one.
"""
import inspect
import math

import bpy
import numpy as np
from mathutils import Matrix, Vector

import materials
import paint
import plan
import sdf
from kit import CACHE, COLL, Geo, Nodes, bezier, extrude, fbm, material, mesh_from, object_from, offset_poly, put, scatter, smooth, sweep

TAU = 2 * math.pi


class Lens:
    """Pixel of a painting (level camera with shift) to a point at distance y, and lists traced in an enlarged crop."""

    def __init__(self, cx, horizon, f, eye):
        self.cx, self.hy, self.f, self.eye = cx, horizon, f, eye

    def at(self, px, py, y):
        return ((px - self.cx) * y / self.f, y, self.eye + (self.hy - py) * y / self.f)

    def crop(self, rows, y, scale, ox, oy):
        """(u, v[, width]) in a crop -> (x, z[, width]) in metres on the plane at y."""
        q = np.asarray(rows, float)
        out = np.c_[(ox + q[:, 0] * scale - self.cx) * y / self.f, self.eye + (self.hy - oy - q[:, 1] * scale) * y / self.f]
        return np.c_[out, q[:, 2:] * scale * y / self.f] if q.shape[1] > 2 else out


L5, L6, L7 = Lens(765, 1125, 1240, 1.7), Lens(1130, 1253, 1163, 1.5), Lens(1151, 1215, 1507, 1.6)
SHOWN = 2304 / 2212                                       # some lists were traced on a 2212 px wide copy


# ---- Materials --------------------------------------------------------------------------------------------------
def shade(n, shader):
    """Send a shader node straight to the output instead of the Principled one."""
    n.t.links.new(shader, n.t.nodes["Material Output"].inputs["Surface"])
    n.mat.cycles.emission_sampling = "NONE"               # painted light: seen, but never sampled as a lamp
    return n.mat


def wood(name, lit, deep, axis=2, rough=0.42, coat=0.15, under=0.0, grain=7.0):
    """Painted timber with long brush streaks along `axis`. under > 0: only undersides keep the colour."""
    n = Nodes(name)
    s = [grain] * 3
    s[axis] = grain * 0.05
    q = n.math("ADD", n.math("MULTIPLY", n.noise(1.0, 5, 0.62, n.scaled(*s)), 0.65), n.math("MULTIPLY", n.noise(0.45, 3), 0.35))
    c = n.mix(n.ramp(q, 0.40, 0.60), deep, lit)
    if under:
        c = n.mix(n.ramp(n.math("MULTIPLY", n.up(), -1.0), 0.4, 0.9, under, 0.0), c, tuple(v * 0.04 for v in deep))
    n.bsdf.inputs["Coat Weight"].default_value = coat
    n.bsdf.inputs["Coat Roughness"].default_value = 0.25
    return n.done(c, n.math("ADD", rough, n.math("MULTIPLY", q, 0.2)), n.bump(q, 0.004))


def column(name, lit, deep, line, low, high):
    """Round red column: long streaks, darker above, a thin bright line on the limb that faces the nave (x = 0)."""
    n = Nodes(name)
    s = n.new("ShaderNodeSeparateXYZ")
    n.put(s.inputs[0], n.pos)
    q = n.math("ADD", n.math("MULTIPLY", n.noise(1.0, 5, 0.62, n.scaled(7, 7, 0.35)), 0.65), n.math("MULTIPLY", n.noise(0.45, 3), 0.35))
    c = n.mix(n.ramp(q, 0.40, 0.60), deep, lit)
    c = n.mix(n.ramp(s.outputs["Z"], low, high, 0.0, 0.62), c, tuple(v * 0.25 for v in deep))
    m = n.new("ShaderNodeSeparateXYZ")
    n.put(m.inputs[0], n.new("ShaderNodeNewGeometry").outputs["Normal"])
    inner = n.math("LESS_THAN", n.math("MULTIPLY", s.outputs["X"], m.outputs["X"]), 0.0)
    c = n.mix(n.math("MULTIPLY", inner, n.ramp(facing(n), 0.10, 0.42, 1.0, 0.0)), c, line)
    return n.done(c, 0.5, n.bump(q, 0.004))


def brushed(name, light, dark, scale=1.1, rough=0.8, bump=0.010, chips=0.0, stretch=1.0):
    """Stone in two gouache tones with broad diagonal strokes."""
    n = Nodes(name)
    q = n.noise(1.0, 5, 0.6, n.scaled(scale * stretch, scale * stretch, scale * 1.7), warp=0.9)
    c = n.mix(n.ramp(q, 0.42, 0.58), dark, light)
    if chips:
        c = n.mix(n.ramp(n.noise(scale * 5, 4, 0.7), 0.60, 0.66, 0.0, chips), c, tuple(v * 0.25 for v in dark))
    return n.done(c, rough, n.bump(n.math("ADD", q, n.math("MULTIPLY", n.noise(scale * 9, 4), 0.3)), bump))


def polished(name, colour, mirror=0.07, rough=0.07, wave=0.0012, axis=1):
    """Dark lacquered floor. The painters let it mirror the room evenly and faintly, without the rise towards grazing
    view of a real varnish; long soft unevenness draws the reflections out into streaks."""
    n = Nodes(name)
    s = [2.2] * 3
    s[axis] = 0.5
    q = n.noise(1.0, 3, 0.5, n.scaled(*s))
    c = n.mix(n.ramp(n.noise(1.0, 5, 0.6, n.scaled(9, 9, 9)), 0.35, 0.7), colour, tuple(v * 0.45 for v in colour))
    d, g, m = n.new("ShaderNodeBsdfDiffuse"), n.new("ShaderNodeBsdfGlossy"), n.new("ShaderNodeMixShader")
    n.put(d.inputs["Color"], c)
    g.inputs["Color"].default_value = (1, 1, 1, 1)
    n.put(g.inputs["Roughness"], n.math("ADD", rough, n.math("MULTIPLY", q, 0.10)))
    n.put(g.inputs["Normal"], n.bump(q, wave))
    n.put(m.inputs[0], n.math("ADD", mirror, n.math("MULTIPLY", n.math("SUBTRACT", 1.0, facing(n)), mirror * 0.6)))
    n.t.links.new(d.outputs[0], m.inputs[1])
    n.t.links.new(g.outputs[0], m.inputs[2])
    return shade(n, m.outputs[0])


def picture(name, path, glowing=0.5, alpha=False, power=1.0):
    """Material showing a painted image by its UVs, partly lit by the scene and partly by itself."""
    n = Nodes(name)
    t = n.new("ShaderNodeTexImage", extension="EXTEND")
    t.image = paint.image(path, True)
    if glowing >= 1:
        e = n.new("ShaderNodeEmission")
        n.put(e.inputs[0], t.outputs[0])
        e.inputs[1].default_value = power
        if not alpha:
            return shade(n, e.outputs[0])
        m = n.new("ShaderNodeMixShader")
        n.put(m.inputs[0], t.outputs["Alpha"])
        n.t.links.new(n.new("ShaderNodeBsdfTransparent").outputs[0], m.inputs[1])
        n.t.links.new(e.outputs[0], m.inputs[2])
        return shade(n, m.outputs[0])
    n.put(n.bsdf.inputs["Emission Color"], t.outputs[0])
    n.bsdf.inputs["Emission Strength"].default_value = glowing * power
    n.mat.cycles.emission_sampling = "NONE"
    return n.done(t.outputs[0], 0.7)


def glowing(name, bright, dim, scale):
    """Even light of a paper window, a little clouded."""
    n = Nodes(name)
    e = n.new("ShaderNodeEmission")
    n.put(e.inputs[0], n.mix(n.ramp(n.noise(scale, 4, 0.6), 0.38, 0.62), dim, bright))
    return shade(n, e.outputs[0])


def veil(name, colour, power, build):
    """Additive light: transparent, plus emission of build(n) -> strength."""
    n = Nodes(name)
    e, a = n.new("ShaderNodeEmission"), n.new("ShaderNodeAddShader")
    e.inputs[0].default_value = (*colour, 1)
    n.put(e.inputs[1], n.math("MULTIPLY", build(n), power))
    n.t.links.new(n.new("ShaderNodeBsdfTransparent").outputs[0], a.inputs[0])
    n.t.links.new(e.outputs[0], a.inputs[1])
    return shade(n, a.outputs[0])


def facing(n):
    d = n.new("ShaderNodeVectorMath", operation="DOT_PRODUCT")
    g = n.new("ShaderNodeNewGeometry")
    n.put(d.inputs[0], g.outputs["Normal"])
    n.put(d.inputs[1], g.outputs["Incoming"])
    return n.math("ABSOLUTE", d.outputs["Value"])


def _bloom(n):
    """Falls off from the middle of a sphere to nothing at its rim, like the light in the air round a candle."""
    f = facing(n)
    r = n.math("SQRT", n.math("SUBTRACT", 1.0, n.math("MULTIPLY", f, f), clamp=True))
    return n.math("POWER", n.math("SUBTRACT", 1.0, r, clamp=True), 2.4)


def _flame():
    """Candle flame: orange skin, pale yellow heart, seen the same from every side."""
    n = Nodes("halls.flame")
    e = n.new("ShaderNodeEmission")
    n.put(e.inputs[0], n.mix(n.ramp(facing(n), 0.25, 0.85), (1.0, 0.30, 0.02), (1.0, 0.80, 0.24)))
    e.inputs[1].default_value = 1.25
    return shade(n, e.outputs[0])


def _smoke():
    """Flat ribbon of smoke: denser at its rims and near the coals; `u` runs across, `t` along."""
    n = Nodes("halls.smoke")
    u, t = n.math("ABSOLUTE", n.attr("u")), n.attr("t")
    body = n.ramp(u, 0.0, 0.85, 0.62, 1.0)
    a = n.math("MULTIPLY", n.math("MULTIPLY", body, n.ramp(u, 0.90, 1.0, 1.0, 0.0)), n.ramp(t, 0.40, 1.0, 0.92, 0.0))
    a = n.math("MULTIPLY", a, n.ramp(n.noise(1.0, 4, 0.6, n.scaled(9, 9, 1.4)), 0.25, 0.65, 0.55, 1.0))
    e, m = n.new("ShaderNodeEmission"), n.new("ShaderNodeMixShader")
    n.put(e.inputs[0], n.mix(n.ramp(t, 0.0, 0.30), (1.0, 0.74, 0.40), (0.60, 0.545, 0.46)))
    n.put(m.inputs[0], n.math("MULTIPLY", a, n.attr("dense")))
    n.t.links.new(n.new("ShaderNodeBsdfTransparent").outputs[0], m.inputs[1])
    n.t.links.new(e.outputs[0], m.inputs[2])
    return shade(n, m.outputs[0])


def _haze():
    """Thin smoke without a core, fading at both ends and both rims."""
    n = Nodes("halls.haze7")
    u, t = n.math("ABSOLUTE", n.attr("u")), n.attr("t")
    a = n.math("MULTIPLY", n.ramp(u, 0.0, 1.0, 1.0, 0.0), n.math("MULTIPLY", n.ramp(t, 0.0, 0.12), n.ramp(t, 0.6, 1.0, 1.0, 0.0)))
    e, m = n.new("ShaderNodeEmission"), n.new("ShaderNodeMixShader")
    e.inputs[0].default_value = (0.42, 0.42, 0.45, 1)
    n.put(m.inputs[0], n.math("MULTIPLY", a, n.attr("dense")))
    n.t.links.new(n.new("ShaderNodeBsdfTransparent").outputs[0], m.inputs[1])
    n.t.links.new(e.outputs[0], m.inputs[2])
    return shade(n, m.outputs[0])


def _shaft():
    """Card of window light: `u` across the beam, `t` along it, `k` its strength."""
    def light(n):
        u, t = n.math("ABSOLUTE", n.attr("u")), n.attr("t")
        s = n.math("MULTIPLY", n.ramp(u, 0.05, 1.0, 1.0, 0.0), n.math("POWER", n.math("SUBTRACT", 1.0, t, clamp=True), 1.6))
        return n.math("MULTIPLY", n.math("MULTIPLY", s, n.ramp(t, 0.0, 0.06)), n.attr("k"))
    return veil("halls.shaft", (0.16, 0.40, 0.27), 1.0, light)


def _carpet():
    """Red carpet of the phoenix hall. It is painted so bright that its bounce would stain every stone: indirect rays see less of it."""
    n = Nodes("halls.carpet5")
    c = n.mix(n.ramp(n.noise(0.6, 4, 0.6, warp=0.8), 0.38, 0.62), (0.56, 0.034, 0.019), (0.62, 0.040, 0.022))
    c = n.mix(n.new("ShaderNodeLightPath").outputs["Is Diffuse Ray"], c, (0.17, 0.020, 0.012))
    return n.done(c, 0.95)


def along6(name, keys, cloud=0.12):
    """Paint of the kirin hall's floor. The painter carried it from daylight pink at the door to near black at our feet,
    more than light alone does, so the colour itself follows y; `cloud` breaks it into broad soft washes."""
    n = Nodes(name)
    return n.done(_depth(n, keys, cloud), 0.95)


def _depth(n, keys, cloud):
    s = n.new("ShaderNodeSeparateXYZ")
    n.put(s.inputs[0], n.pos)
    y = n.math("ADD", s.outputs["Y"], n.math("MULTIPLY", n.math("SUBTRACT", n.noise(1.0, 4, 0.55, n.scaled(0.35, 1.1, 1), 0.4), 0.5), cloud * 16))
    r = n.new("ShaderNodeValToRGB")
    n.put(r.inputs[0], n.math("DIVIDE", y, 20.5))
    e = r.color_ramp.elements
    while len(e) < len(keys):
        e.new(0.5)
    for q, (at, c) in zip(e, keys):
        q.position, q.color = at / 20.5, (*c, 1)
    return r.outputs[0]


def _boards6():
    """Polished boards: tan where the door's light falls beside the carpet, black in the aisles; a faint even mirror."""
    n = Nodes("halls.boards6")
    c = _depth(n, ((2, (0.0030, 0.0022, 0.0025)), (6, (0.0085, 0.0052, 0.0052)), (9, (0.020, 0.013, 0.012)), (12, (0.055, 0.042, 0.036)), (15, (0.160, 0.122, 0.094)), (20, (0.225, 0.180, 0.140))), 0.05)
    s = n.new("ShaderNodeSeparateXYZ")
    n.put(s.inputs[0], n.pos)
    c = n.mix(n.ramp(n.math("ABSOLUTE", s.outputs["X"]), 2.6, 5.6, 0.0, 0.93), c, (0.0065, 0.0042, 0.0042))
    d, g, m = n.new("ShaderNodeBsdfDiffuse"), n.new("ShaderNodeBsdfGlossy"), n.new("ShaderNodeMixShader")
    n.put(d.inputs["Color"], c)
    g.inputs["Color"].default_value = (1, 1, 1, 1)
    g.inputs["Roughness"].default_value = 0.16
    n.put(g.inputs["Normal"], n.bump(n.noise(1.0, 3, 0.5, n.scaled(2.2, 0.5, 2.2)), 0.0012))
    m.inputs[0].default_value = 0.10
    n.put(m.inputs[1], d.outputs[0])
    n.put(m.inputs[2], g.outputs[0])
    return shade(n, m.outputs[0])


def _rock(name, light, dark):
    """Garden rock in two flat tones with hard edges: the lit planes look up and left, the rest is shadow, both broken by blots."""
    n = Nodes(name)
    s = n.new("ShaderNodeSeparateXYZ")
    n.put(s.inputs[0], n.new("ShaderNodeNewGeometry").outputs["Normal"])
    lean = n.math("ADD", n.math("MULTIPLY", s.outputs["X"], -0.30), n.math("MULTIPLY", s.outputs["Z"], 0.35))
    q = n.math("ADD", lean, n.math("MULTIPLY", n.math("SUBTRACT", n.noise(0.55, 4, 0.6, warp=0.8), 0.5), 2.4))
    c = n.mix(n.ramp(q, -0.02, 0.05), dark, n.mix(n.ramp(n.noise(0.25, 3), 0.4, 0.6), light, tuple(v * 1.25 for v in light)))
    return n.done(n.mix(n.ramp(q, 0.62, 0.70), c, tuple(v * 1.6 for v in light)), 0.95)


def _embers():
    n = Nodes("halls.embers")
    q = n.noise(9, 5, 0.7)
    n.put(n.bsdf.inputs["Emission Color"], n.mix(n.ramp(q, 0.5, 0.7), (0.9, 0.10, 0.01), (1.0, 0.5, 0.08)))
    n.put(n.bsdf.inputs["Emission Strength"], n.ramp(q, 0.40, 0.68, 0.10, 0.9))
    n.mat.cycles.emission_sampling = "NONE"
    return n.done((0.05, 0.02, 0.015), 0.95, n.bump(q, 0.03))


def _halo_gold():
    """Gold band of the halo: burnished flanks, passing into dark red at the crown."""
    n = Nodes("halls.halo_gold")
    s = n.new("ShaderNodeSeparateXYZ")
    n.put(s.inputs[0], n.pos)
    z = n.math("ADD", s.outputs["Z"], n.math("MULTIPLY", n.noise(1.4, 4, 0.6), 1.2))
    gold = n.mix(n.ramp(n.math("ABSOLUTE", n.math("SUBTRACT", z, 5.4)), 0.0, 1.1), (0.62, 0.50, 0.20), (0.20, 0.135, 0.045))
    return n.done(n.mix(n.ramp(z, 6.9, 8.1), gold, (0.10, 0.016, 0.010)), 0.5, n.bump(n.noise(5, 4), 0.01), 0.25)


def _crag():
    """Far crag and towers in the green air: a silhouette paling into mist at its foot."""
    n = Nodes("halls.crag")
    q = n.noise(0.055, 5, 0.62, warp=0.8)
    c = n.mix(n.ramp(q, 0.40, 0.62), (0.010, 0.040, 0.044), (0.026, 0.085, 0.084))
    e = n.new("ShaderNodeEmission")
    n.put(e.inputs[0], n.mix(n.ramp(n.height(), 14, 60, 0.75, 0.0), c, (0.040, 0.130, 0.120)))
    return shade(n, e.outputs[0])


RED, WINE, NIGHT = (0.42, 0.040, 0.030), (0.16, 0.016, 0.013), (0.030, 0.007, 0.006)
RECIPES = {
    "red_z": lambda: wood("halls.red_z", RED, WINE),
    "pillar7": lambda: column("halls.pillar7", (0.34, 0.036, 0.030), (0.16, 0.017, 0.014), (0.72, 0.13, 0.10), 1.5, 8.0),
    "red_y": lambda: wood("halls.red_y", RED, WINE, 1),
    "red_x": lambda: wood("halls.red_x", RED, WINE, 0),
    "red_edge": lambda: wood("halls.red_edge", (0.62, 0.085, 0.065), (0.42, 0.05, 0.04)),
    "bar_y": lambda: wood("halls.bar_y", RED, (0.24, 0.024, 0.018), 1, under=1.0),
    "bar_x": lambda: wood("halls.bar_x", RED, (0.24, 0.024, 0.018), 0, under=1.0),
    "wine": lambda: wood("halls.wine", (0.050, 0.0085, 0.0075), (0.034, 0.0065, 0.006)),
    "door": lambda: wood("halls.door", (0.120, 0.034, 0.028), (0.070, 0.018, 0.015)),
    "door_edge": lambda: wood("halls.door_edge", (0.23, 0.095, 0.065), (0.15, 0.055, 0.040)),
    "night": lambda: wood("halls.night", NIGHT, (0.010, 0.003, 0.003)),
    "umber_y": lambda: wood("halls.umber_y", (0.100, 0.066, 0.053), (0.052, 0.036, 0.030), 1, 0.6, 0.0),
    "umber_x": lambda: wood("halls.umber_x", (0.100, 0.066, 0.053), (0.052, 0.036, 0.030), 0, 0.6, 0.0),
    "umber_z": lambda: wood("halls.umber_z", (0.150, 0.030, 0.021), (0.055, 0.013, 0.010), 2, 0.6, 0.0),
    "coffer5": lambda: brushed("halls.coffer5", (0.034, 0.031, 0.026), (0.021, 0.020, 0.017), 0.5),
    "coffer6": lambda: brushed("halls.coffer6", (0.070, 0.016, 0.014), (0.048, 0.010, 0.010), 0.5),
    "coffer7": lambda: brushed("halls.coffer7", (0.110, 0.014, 0.012), (0.075, 0.009, 0.008), 0.5),
    "silver": lambda: brushed("halls.silver", (0.32, 0.40, 0.42), (0.16, 0.21, 0.23), 1.6, 0.5),
    "jamb": lambda: wood("halls.jamb", (0.34, 0.46, 0.42), (0.17, 0.25, 0.22), 2, 0.7, 0.0, grain=9),
    "blockstone": lambda: brushed("halls.blockstone", (0.215, 0.250, 0.230), (0.115, 0.140, 0.130), 1.3, chips=0.5),
    "blockstone_b": lambda: brushed("halls.blockstone_b", (0.170, 0.200, 0.190), (0.090, 0.112, 0.108), 1.7, chips=0.6),
    "stone_edge": lambda: brushed("halls.stone_edge", (0.36, 0.40, 0.36), (0.22, 0.26, 0.24), 2.0),
    "joint": lambda: brushed("halls.joint", (0.012, 0.014, 0.014), (0.006, 0.007, 0.007)),
    "obsidian": lambda: brushed("halls.obsidian", (0.046, 0.072, 0.082), (0.008, 0.011, 0.014), 1.3, 0.42, stretch=0.32),
    "obsidian_edge": lambda: brushed("halls.obsidian_edge", (0.17, 0.215, 0.24), (0.10, 0.13, 0.145), 1.5, 0.4),
    "foot_stone": lambda: brushed("halls.foot_stone", (0.40, 0.50, 0.50), (0.26, 0.34, 0.35), 3.0, chips=0.7),
    "carpet5": _carpet,
    "carpet6": lambda: along6("halls.carpet6", ((2, (0.013, 0.0050, 0.0050)), (4, (0.019, 0.0056, 0.0058)), (7, (0.062, 0.0082, 0.0095)), (10, (0.105, 0.012, 0.018)), (13, (0.155, 0.027, 0.045)), (17, (0.240, 0.055, 0.092)), (20, (0.225, 0.062, 0.100))), 0.35),
    "carpet7": lambda: brushed("halls.carpet7", (0.50, 0.016, 0.022), (0.43, 0.012, 0.016), 0.6, 0.95, 0.002),
    "border": lambda: brushed("halls.border", (0.50, 0.33, 0.095), (0.36, 0.22, 0.060), 2.5, 0.85, 0.002),
    "web": lambda: brushed("halls.web", (0.70, 0.30, 0.245), (0.62, 0.23, 0.185), 4.0, 0.95, 0.001),
    "scroll": lambda: brushed("halls.scroll", (0.62, 0.20, 0.075), (0.40, 0.095, 0.040), 5.0, 0.9, 0.001),
    "stair_red": lambda: brushed("halls.stair_red", (0.44, 0.050, 0.038), (0.32, 0.034, 0.026), 0.8, 0.9, 0.002),
    "stair_line": lambda: brushed("halls.stair_line", (0.60, 0.16, 0.080), (0.50, 0.10, 0.055), 2.0, 0.9, 0.001),
    "boards": lambda: polished("halls.boards", (0.030, 0.012, 0.014), 0.09, 0.13),
    "tiles": lambda: polished("halls.tiles", (0.008, 0.006, 0.006), 0.19),
    "slats": lambda: paint.gilt("halls.slats", (0.66, 0.50, 0.15), (0.50, 0.36, 0.10), (0.10, 0.06, 0.02), 0.5, 0.2, 0.004, 0.2),
    "panel_gold": lambda: brushed("halls.panel_gold", (0.52, 0.44, 0.13), (0.46, 0.385, 0.108), 0.7, 0.55, 0.003),
    "old_gold": lambda: paint.gilt("halls.old_gold", (0.55, 0.38, 0.13), (0.34, 0.23, 0.080), (0.05, 0.03, 0.012), 0.42, 0.55, 0.006, 0.12),
    "bright_gold": lambda: paint.gilt("halls.bright_gold", (0.85, 0.62, 0.20), (0.62, 0.43, 0.13), (0.10, 0.05, 0.015), 0.36, 0.5, 0.004, 0.1),
    "black_iron": lambda: brushed("halls.black_iron", (0.020, 0.018, 0.012), (0.010, 0.009, 0.007), 2.0, 0.55, 0.003),
    "rose_gold": lambda: paint.gilt("halls.rose_gold", (0.55, 0.38, 0.26), (0.33, 0.21, 0.15), (0.06, 0.035, 0.028), 0.40, 0.5, 0.004, 0.1),
    "stand_dark": lambda: paint.gilt("halls.stand_dark", (0.42, 0.29, 0.13), (0.20, 0.135, 0.060), (0.03, 0.02, 0.01), 0.34, 0.7, 0.002, 0.05),
    "stand_pale": lambda: paint.gilt("halls.stand_pale", (0.78, 0.68, 0.47), (0.56, 0.48, 0.33), (0.12, 0.10, 0.06), 0.38, 0.2, 0.002, 0.05),
    "tassel_gold": lambda: brushed("halls.tassel_gold", (0.50, 0.35, 0.19), (0.28, 0.18, 0.095), 9.0, 0.7, 0.002),
    "tassel_black": lambda: brushed("halls.tassel_black", (0.090, 0.085, 0.100), (0.030, 0.028, 0.034), 9.0, 0.45, 0.002),
    "relief": lambda: brushed("halls.relief", (0.36, 0.35, 0.40), (0.23, 0.22, 0.26), 5.0, 0.7),
    "plaster6": lambda: brushed("halls.plaster6", (0.150, 0.115, 0.135), (0.120, 0.090, 0.108), 0.6, 0.9),
    "dark_panel": lambda: brushed("halls.dark_panel", (0.050, 0.062, 0.058), (0.030, 0.038, 0.036), 0.4, 0.8),
    "ivory": lambda: brushed("halls.ivory", (0.80, 0.74, 0.58), (0.66, 0.58, 0.42), 4.0, 0.5),
    "rim_grey": lambda: brushed("halls.rim_grey", (0.18, 0.20, 0.21), (0.11, 0.125, 0.135), 3.0, 0.6),
    "disc_red": lambda: brushed("halls.disc_red", (0.27, 0.018, 0.013), (0.17, 0.010, 0.008), 1.6, 0.5),
    "corbel": lambda: brushed("halls.corbel", (0.045, 0.16, 0.34), (0.010, 0.030, 0.080), 6.0, 0.5),
    "backwall5": lambda: brushed("halls.backwall5", (0.060, 0.017, 0.013), (0.036, 0.011, 0.009), 0.35, 0.9),
    "ring_red": lambda: brushed("halls.ring_red", (0.30, 0.040, 0.026), (0.17, 0.022, 0.015), 1.0, 0.7),
    "coal": lambda: brushed("halls.coal", (0.030, 0.022, 0.020), (0.010, 0.008, 0.008), 9.0, 0.8, 0.01),
    # outside of the kirin hall
    "court6": lambda: brushed("halls.court6", (0.62, 0.62, 0.52), (0.54, 0.55, 0.47), 0.35, 0.9, 0.003),
    "court_joint": lambda: brushed("halls.court_joint", (0.16, 0.17, 0.16), (0.11, 0.12, 0.12)),
    "court_red": lambda: brushed("halls.court_red", (0.52, 0.060, 0.070), (0.44, 0.045, 0.052), 0.3, 0.9, 0.002),
    "court_faint": lambda: brushed("halls.court_faint", (0.40, 0.41, 0.36), (0.33, 0.34, 0.31)),
    "kerb6": lambda: brushed("halls.kerb6", (0.30, 0.40, 0.42), (0.20, 0.28, 0.30), 0.6),
    "rock6": lambda: _rock("halls.rock6", (0.060, 0.125, 0.205), (0.020, 0.040, 0.058)),
    "rock6_olive": lambda: _rock("halls.rock6_olive", (0.030, 0.055, 0.040), (0.016, 0.030, 0.026)),
    "wall6": lambda: brushed("halls.wall6", (0.085, 0.160, 0.170), (0.068, 0.128, 0.135), 0.10, 0.95, 0.0, 0.3),
    "wall_shade": lambda: brushed("halls.wall_shade", (0.036, 0.068, 0.074), (0.026, 0.050, 0.055), 0.5),
    "tower6": lambda: brushed("halls.tower6", (0.120, 0.210, 0.210), (0.092, 0.168, 0.168), 0.16, 0.95, 0.0, 0.3),
    "tile6": lambda: brushed("halls.tile6", (0.052, 0.088, 0.094), (0.026, 0.046, 0.054), 0.9, 0.8),
    "tile6_pale": lambda: brushed("halls.tile6_pale", (0.15, 0.17, 0.15), (0.09, 0.11, 0.10), 0.9, 0.8),
    # inside of the kirin hall
    "pillar6": lambda: column("halls.pillar6", (0.090, 0.024, 0.021), (0.024, 0.009, 0.008), (0.185, 0.050, 0.043), 1.5, 9.0),
    "beam6": lambda: wood("halls.beam6", (0.062, 0.022, 0.019), (0.030, 0.012, 0.011), 1, 0.6, 0.0),
    "timber6": lambda: wood("halls.timber6", (0.052, 0.015, 0.013), (0.022, 0.008, 0.007), 1, 0.6, 0.0),
    "timber_edge": lambda: wood("halls.timber_edge", (0.085, 0.026, 0.023), (0.050, 0.016, 0.014), 1, 0.6, 0.0),
    "timber_line": lambda: wood("halls.timber_line", (0.17, 0.052, 0.046), (0.10, 0.030, 0.027), 1, 0.6, 0.0),
    "umber6": lambda: wood("halls.umber6", (0.018, 0.010, 0.008), (0.010, 0.006, 0.005), 1, 0.7, 0.0),
    "bar6_x": lambda: wood("halls.bar6_x", (0.070, 0.020, 0.018), (0.046, 0.013, 0.012), 0, 0.7, 0.0),
    "bar6_y": lambda: wood("halls.bar6_y", (0.070, 0.020, 0.018), (0.046, 0.013, 0.012), 1, 0.7, 0.0),
    "bar_edge6": lambda: wood("halls.bar_edge6", (0.115, 0.034, 0.030), (0.080, 0.024, 0.021), 1, 0.7, 0.0),
    "step6": lambda: brushed("halls.step6", (0.036, 0.013, 0.011), (0.024, 0.009, 0.008), 1.0, 0.8),
    "tie6": lambda: wood("halls.tie6", (0.070, 0.045, 0.060), (0.036, 0.024, 0.034), 0, 0.6, 0.0),
    "lattice6": lambda: brushed("halls.lattice6", (0.060, 0.034, 0.028), (0.038, 0.022, 0.018), 2.0, 0.7),
    "lattice_back": lambda: brushed("halls.lattice_back", (0.0050, 0.0065, 0.0065), (0.003, 0.004, 0.004), 1.0, 0.8),
    "cartouche6": lambda: brushed("halls.cartouche6", (0.130, 0.072, 0.030), (0.080, 0.045, 0.020), 2.0, 0.7),
    "fret_line": lambda: brushed("halls.fret_line", (0.80, 0.55, 0.23), (0.45, 0.29, 0.11), 1.6, 0.5),
    "door_gold": lambda: brushed("halls.door_gold", (0.62, 0.52, 0.20), (0.44, 0.34, 0.11), 2.0, 0.6),
    "stand_brass": lambda: paint.gilt("halls.stand_brass", (0.42, 0.33, 0.13), (0.20, 0.155, 0.062), (0.03, 0.025, 0.01), 0.34, 0.5, 0.002, 0.05),
    "board_joint": lambda: brushed("halls.board_joint", (0.0045, 0.0030, 0.0030), (0.0030, 0.0022, 0.0022)),
    "boards6": lambda: _boards6(),
    "border6": lambda: along6("halls.border6", ((0, (0.050, 0.036, 0.013)), (7, (0.120, 0.085, 0.030)), (12, (0.26, 0.19, 0.070)), (20, (0.50, 0.38, 0.17)))),
    "scroll6": lambda: along6("halls.scroll6", ((0, (0.042, 0.018, 0.010)), (7, (0.110, 0.036, 0.018)), (12, (0.25, 0.085, 0.042)), (20, (0.46, 0.19, 0.12)))),
    "crag6": lambda: brushed("halls.crag6", (0.105, 0.22, 0.27), (0.070, 0.155, 0.20), 0.05, 1.0, 0.2),
    "glimmer": lambda: veil("halls.glimmer", (1.0, 0.70, 0.27), 0.22, _bloom),
    "flame": _flame, "smoke": _smoke, "shaft": _shaft, "embers": _embers, "halo_gold": _halo_gold, "crag": _crag,
    "jamb_edge": lambda: brushed("halls.jamb_edge", (0.80, 0.98, 0.92), (0.62, 0.80, 0.74), 2.0, 0.6),
    "post7": lambda: wood("halls.post7", (0.150, 0.030, 0.014), (0.060, 0.010, 0.007), 2, 0.3, 0.5),
    "red_deep": lambda: wood("halls.red_deep", (0.110, 0.012, 0.008), (0.040, 0.006, 0.005), 0),
    "umber7": lambda: wood("halls.umber7", (0.060, 0.032, 0.022), (0.038, 0.020, 0.015), 0, 0.7, 0.0),
    "silk7": lambda: brushed("halls.silk7", (0.24, 0.022, 0.014), (0.15, 0.013, 0.010), 1.2, 0.8, 0.02),
    "canopy": lambda: brushed("halls.canopy", (0.075, 0.013, 0.0115), (0.058, 0.010, 0.009), 0.8, 0.6),
    "lip7": lambda: brushed("halls.lip7", (0.105, 0.175, 0.170), (0.050, 0.085, 0.085), 0.7, 0.5),
    "roof7": lambda: brushed("halls.roof7", (0.085, 0.070, 0.024), (0.050, 0.041, 0.015), 2.0, 0.6),
    "dragon7": lambda: brushed("halls.dragon7", (0.70, 0.52, 0.17), (0.46, 0.32, 0.085), 3.0, 0.5),
    "rim_dark": lambda: brushed("halls.rim_dark", (0.050, 0.056, 0.058), (0.026, 0.030, 0.032), 3.0, 0.6),
    "rim_light": lambda: brushed("halls.rim_light", (0.30, 0.33, 0.34), (0.19, 0.21, 0.22), 3.0, 0.6),
    "gilt7": lambda: brushed("halls.gilt7", (0.95, 0.76, 0.26), (0.62, 0.46, 0.13), 5.0, 0.5, 0.02),
    "black_sun": lambda: brushed("halls.black_sun", (0.012, 0.007, 0.006), (0.006, 0.004, 0.004), 1.0, 0.7),
    "corbel_lit": lambda: brushed("halls.corbel_lit", (0.10, 0.27, 0.52), (0.040, 0.12, 0.27), 6.0, 0.5),
    "brazier_edge": lambda: brushed("halls.brazier_edge", (0.16, 0.060, 0.030), (0.060, 0.024, 0.015), 3.0, 0.5),
    "fret_gold": lambda: brushed("halls.fret_gold", (0.42, 0.26, 0.095), (0.26, 0.155, 0.055), 1.6, 0.5),
    "step7": lambda: brushed("halls.step7", (0.052, 0.034, 0.030), (0.034, 0.022, 0.020), 0.8, 0.5),
    "step7_edge": lambda: brushed("halls.step7_edge", (0.20, 0.145, 0.115), (0.13, 0.095, 0.078), 1.2, 0.5),
    "haze7": lambda: _haze(),
    # phoenix hall
    "pillar5": lambda: brushed("halls.pillar5", (0.205, 0.245, 0.240), (0.105, 0.135, 0.140), 1.1, chips=0.6),
    "flag5": lambda: brushed("halls.flag5", (0.180, 0.180, 0.165), (0.115, 0.118, 0.110), 1.2, chips=0.35),
    "flag5_b": lambda: brushed("halls.flag5_b", (0.150, 0.148, 0.138), (0.095, 0.098, 0.093), 1.5, chips=0.35),
    "board5": lambda: brushed("halls.board5", (0.062, 0.078, 0.074), (0.044, 0.056, 0.054), 0.4, 0.8),
    "rail5": lambda: wood("halls.rail5", (0.13, 0.026, 0.021), (0.045, 0.011, 0.010), 1),
    "edge5": lambda: wood("halls.edge5", (0.34, 0.066, 0.050), (0.19, 0.036, 0.028)),
    "post5": lambda: wood("halls.post5", (0.125, 0.044, 0.030), (0.034, 0.015, 0.012), 2, 0.5, 0.0, grain=4),
    "beam5": lambda: wood("halls.beam5", (0.120, 0.048, 0.036), (0.034, 0.018, 0.015), 1, 0.6, 0.0, grain=4),
    "sill5": lambda: wood("halls.sill5", (0.20, 0.26, 0.20), (0.10, 0.12, 0.10), 1, 0.7, 0.0),
    "slat5": lambda: wood("halls.slat5", (0.060, 0.115, 0.085), (0.035, 0.070, 0.052), 2, 0.7, 0.0),
    "pane5": lambda: glowing("halls.pane5", (0.200, 0.470, 0.290), (0.120, 0.310, 0.200), 0.5),
    "umber_edge": lambda: wood("halls.umber_edge", (0.17, 0.085, 0.066), (0.095, 0.045, 0.036), 1, 0.6, 0.0),
    "red_x5": lambda: wood("halls.red_x5", (0.26, 0.050, 0.040), (0.13, 0.024, 0.020), 0, 0.6, 0.0),
    "red_y5": lambda: wood("halls.red_y5", (0.26, 0.050, 0.040), (0.13, 0.024, 0.020), 1, 0.6, 0.0),
    "cusp5": lambda: brushed("halls.cusp5", (0.42, 0.080, 0.058), (0.24, 0.040, 0.030), 2.0, 0.6),
    "cloth5": lambda: brushed("halls.cloth5", (0.58, 0.075, 0.060), (0.46, 0.055, 0.045), 0.8, 0.9, 0.002),
    "side5": lambda: brushed("halls.side5", (0.20, 0.036, 0.030), (0.12, 0.022, 0.018), 1.0, 0.7),
    "runner5": lambda: brushed("halls.runner5", (0.16, 0.028, 0.030), (0.085, 0.014, 0.017), 1.8, 0.8),
    "slate5": lambda: brushed("halls.slate5", (0.125, 0.130, 0.150), (0.080, 0.075, 0.090), 1.6, 0.45),
    "pitwall": lambda: brushed("halls.pitwall", (0.22, 0.055, 0.030), (0.12, 0.028, 0.018), 2.0, 0.8),
    "iron5": lambda: brushed("halls.iron5", (0.020, 0.016, 0.014), (0.009, 0.008, 0.008), 1.5, 0.5, 0.002),
    "halo_dark": lambda: brushed("halls.halo_dark", (0.022, 0.012, 0.010), (0.013, 0.008, 0.007), 0.7, 0.8),
    "halo_ground": lambda: brushed("halls.halo_ground", (0.092, 0.024, 0.018), (0.066, 0.019, 0.015), 0.45, 0.8),
    "ring_line": lambda: brushed("halls.ring_line", (0.42, 0.075, 0.050), (0.27, 0.045, 0.030), 1.0, 0.7),
}
for _k, _make in RECIPES.items():
    material(f"halls.{_k}")(_make)


# ---- Forms --------------------------------------------------------------------------------------------------------
def _chamfered():
    """Unit box with cut arrises: for each of 24 points the corner and the axis it lies out on; faces, and 1 for arris."""
    points = [(c, a) for c in np.ndindex(2, 2, 2) for a in range(3)]
    index = {p: i for i, p in enumerate(points)}
    pos = np.array([[(2 * s - 1) * (1.0 if i == a else 0.8) for i, s in enumerate(c)] for c, a in points])
    faces = []
    for a in range(3):
        b, d = (a + 1) % 3, (a + 2) % 3
        for s in (0, 1):
            ring = []
            for q, r in ((0, 0), (1, 0), (1, 1), (0, 1)):
                c = [0, 0, 0]
                c[a], c[b], c[d] = s, q, r
                ring.append(index[tuple(c), a])
            faces.append((ring, 0))
            for t in (0, 1):                               # arris between face (a, s) and face (b, t)
                e = []
                for q, w in ((0, a), (1, a), (1, b), (0, b)):
                    c = [0, 0, 0]
                    c[a], c[b], c[d] = s, t, q
                    e.append(index[tuple(c), w])
                faces.append((e, 1))
    faces += [([index[c, a] for a in range(3)], 1) for c in np.ndindex(2, 2, 2)]
    out = []
    for f, arris in faces:
        p = pos[f]
        out.append((f if np.dot(np.cross(p[1] - p[0], p[2] - p[0]), p.mean(0)) > 0 else f[::-1], arris))
    return points, out


_CORNERS, _FACES = _chamfered()


def block(g, lo, hi, mat, edge=None, cut=0.012, xf=None):
    """Box with cut arrises; the arrises take the lighter `edge` material, the thin line round every painted form."""
    lo, hi = np.minimum(lo, hi).astype(float), np.maximum(lo, hi).astype(float)
    cut = min(cut, float((hi - lo).min()) * 0.3)
    v = [[(hi[i] - (0 if i == a else cut)) if s else (lo[i] + (0 if i == a else cut)) for i, s in enumerate(c)] for c, a in _CORNERS]
    g.add(v, [f for f, e in _FACES if not e], mat, xf=xf)
    g.add(v, [f for f, e in _FACES if e], edge or mat, xf=xf)


def beam(g, a, b, wide, high, mat, edge=None, cut=0.012, up=(0, 0, 1)):
    """Straight timber from a to b (its axis), `high` measured towards `up`."""
    a, b = Vector(a), Vector(b)
    y = (b - a).normalized()
    x = y.cross(Vector(up)).normalized()
    z = x.cross(y)
    m = Matrix((x, y, z)).transposed().to_4x4()
    m.translation = a
    block(g, (-wide / 2, 0, -high / 2), (wide / 2, (b - a).length, high / 2), mat, edge, cut, m)


def closed(poly, corner=68, n=6):
    """Smooth a closed outline; points where it turns by more than `corner` degrees stay sharp."""
    p = np.asarray(poly, float)
    e = np.roll(p, -1, 0) - p
    a = np.arctan2(e[:, 1], e[:, 0])
    turn = np.abs((a - np.roll(a, 1) + math.pi) % TAU - math.pi)
    keep = np.flatnonzero(turn > math.radians(corner))
    if not len(keep):
        k = len(p)
        q = bezier(np.concatenate([p[-2:], p, p[:3]]), n)
        return q[2 * n:(2 + k) * n]
    out = []
    for i, j in zip(keep, np.roll(keep, -1)):
        run = p[np.arange(i, j + (len(p) if j <= i else 0) + 1) % len(p)]
        out.append(bezier(run, n)[:-1] if len(run) > 2 else run[:1])
    return np.concatenate(out)


def plate(name, loops, depth, face, rim, xf=None, bevel=0.012):
    """Pierced plate: the first loop is the outline, the rest are holes, in its own x-z plane. Reveals take `rim`."""
    cu = bpy.data.curves.new(name, "CURVE")
    cu.dimensions, cu.fill_mode = "2D", "BOTH"
    cu.extrude, cu.bevel_depth, cu.bevel_resolution, cu.offset = depth / 2 - bevel, bevel, 0, -bevel
    for q in loops:
        s = cu.splines.new("POLY")
        s.points.add(len(q) - 1)
        s.points.foreach_set("co", np.c_[q, np.zeros(len(q)), np.ones(len(q))].ravel())
        s.use_cyclic_u = True
    o = bpy.data.objects.new(name, cu)
    bpy.context.scene.collection.objects.link(o)
    me = bpy.data.meshes.new_from_object(o.evaluated_get(bpy.context.evaluated_depsgraph_get()))
    bpy.data.objects.remove(o)
    bpy.data.curves.remove(cu)
    me.transform(Matrix.Rotation(math.pi / 2, 4, "X"))
    me.materials.clear()
    for m in (face, rim):
        me.materials.append(materials.get(m))
    nor = np.empty(len(me.polygons) * 3, np.float32)
    me.polygons.foreach_get("normal", nor)
    me.polygons.foreach_set("material_index", (np.abs(nor.reshape(-1, 3)[:, 1]) < 0.9).astype(np.int32))
    me.polygons.foreach_set("use_smooth", np.zeros(len(me.polygons), bool))
    return object_from(me, name, xf=xf)


def fret(key):
    """Cut-outs of a pierced panel from plan.FRETWORK, smoothed; the outline, if it has one, comes first."""
    d = next(v for k, v in plan.FRETWORK.items() if k.startswith(key))
    d = {k: np.asarray(v, float) for k, v in d.items()}
    return ([closed(d.pop("outline"), 55)] if "outline" in d else []) + [closed(q) for q in d.values()]


def mirrored(holes, outline=None):
    """Complete a half panel about x = 0. Holes that touch the axis become one."""
    out = []
    for q in holes:
        if np.sum(np.abs(q[:, 0]) < 0.0045) >= 2:          # the half lies against the axis: join it to its twin
            half = q[q[:, 0] < -0.0045]
            top, low = q[np.abs(q[:, 0]) < 0.0045][:, 1].max(), q[np.abs(q[:, 0]) < 0.0045][:, 1].min()
            half = half[np.argsort(-half[:, 1])]
            out.append(np.concatenate([[(0, top)], half, [(0, low)], (half * (-1, 1))[::-1]]))
        else:
            out += [q, (q * (-1, 1))[::-1]]
    return out


def strip(g, path, width, z, mat, wobble=0.0, seed=0):
    """Flat painted line on the floor, 1 mm of body, its edges a little uneven."""
    p = np.asarray(path, float)
    n = max(int(np.linalg.norm(np.diff(p, axis=0), axis=1).sum() / 0.06), 2)
    s = np.r_[0, np.cumsum(np.linalg.norm(np.diff(p, axis=0), axis=1))]
    t = np.linspace(0, s[-1], n)
    q = np.c_[np.interp(t, s, p[:, 0]), np.interp(t, s, p[:, 1])]
    d = np.gradient(q, axis=0)
    d /= np.linalg.norm(d, axis=1, keepdims=True)
    o = np.c_[-d[:, 1], d[:, 0]]
    w = np.broadcast_to(width, n)[:, None] / 2 if np.ndim(width) == 0 else np.interp(t, np.linspace(0, s[-1], len(width)), width)[:, None] / 2
    a = q + o * w * (1 + wobble * fbm(t * 5, seed * 3.7, 3, 4)[:, None])
    b = q - o * w * (1 + wobble * fbm(t * 5, seed * 3.7 + 90, 3, 5)[:, None])
    v = np.concatenate([np.c_[a, np.full(n, z)], np.c_[b, np.full(n, z)]])
    g.add(v, [(n + i, n + i + 1, i + 1, i) for i in range(n - 1)], mat)


def ribbon(name, path, widths, mat, **attrs):
    """Sheet along a path in space, facing -y, carrying `u` (-1..1 across) and `t` (0..1 along)."""
    p, w = np.asarray(path, float), np.asarray(widths, float) / 2
    d = np.gradient(p, axis=0)
    d /= np.linalg.norm(d, axis=1, keepdims=True)
    o = np.c_[-d[:, 2], np.zeros(len(p)), d[:, 0]]
    u = np.linspace(-1, 1, 9)
    v = p[:, None] + o[:, None] * (u[None] * w[:, None])[..., None]
    k = len(u)
    f = [(i * k + j, (i + 1) * k + j, (i + 1) * k + j + 1, i * k + j + 1) for i in range(len(p) - 1) for j in range(k - 1)]
    at = {"u": np.tile(u, len(p)), "t": np.repeat(np.linspace(0, 1, len(p)), k), **{q: np.full(len(p) * k, s) for q, s in attrs.items()}}
    return air(object_from(mesh_from(name, v.reshape(-1, 3), f, mat, attrs=at)))


def air(o):
    """Glow, smoke and flame are seen but neither cast shadows nor light walls."""
    o.visible_shadow = o.visible_diffuse = False
    return o


def quad(name, corners, mat):
    """Picture plane: corners from the lower left, counter-clockwise, with UVs."""
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(map(float, c)) for c in corners], [], [(0, 1, 2, 3)])
    me.uv_layers.new(name="uv").data.foreach_set("uv", [0, 0, 1, 0, 1, 1, 0, 1])
    me.materials.append(mat)
    return object_from(me)


def vine(length, height, seed=0, wave=None):
    """Running scroll: a waving stem with a curl in every hollow and small leaves. Strokes as (points, widths)."""
    rng = np.random.default_rng(seed)
    wave = wave or height * 2.1
    amp = height * 0.30
    x = np.linspace(0, length, max(int(length / height * 24), 8))
    out = [(np.c_[x, amp * np.sin(x * TAU / wave)], np.full(len(x), 0.075 * height))]
    for i in range(int(length / (wave / 2))):
        c = np.array([(i + 0.5) * wave / 2, -amp * 0.25 * (-1) ** i])
        sgn, a = (-1) ** i, np.linspace(0, 1, 26)
        r = height * (0.33 * (1 - a) + 0.07)
        th = sgn * (a * rng.uniform(6.2, 8.2) - 2.0)
        out.append((c + np.c_[r * np.cos(th), -r * np.sin(th)], height * (0.085 - 0.03 * a) + 0.05 * height * (a > 0.93)))
        for _ in range(3):
            q = c + rng.uniform(-0.42, 0.42, 2) * height * (1.0, 0.9)
            b = rng.uniform(0, TAU)
            t = np.linspace(0, 1, 8)
            leaf = q + np.c_[np.cos(b + 1.4 * t), np.sin(b + 1.4 * t)] * (t * height * 0.20)[:, None]
            out.append((leaf, height * 0.10 * np.sin(np.clip(t, 0.12, 0.95) * math.pi)))
    keep = lambda p: np.c_[np.clip(p[:, 0], 0.02 * height, length - 0.02 * height), np.clip(p[:, 1], -0.47 * height, 0.47 * height)]
    return [(keep(p), w) for p, w in out]


# ---- Painting on walls: flat tones laid over each other, as in gouache ----------------------------------------------
class Canvas:
    """Raster in metres. Colours are sRGB 0..1 as mixed on the paper."""

    def __init__(self, lo, hi, per_metre, colour=None):
        self.lo, self.k = np.asarray(lo, float), per_metre
        w, h = (int(round((b - a) * per_metre)) for a, b in zip(lo, hi))
        self.rgb = np.zeros((h, w, 3), np.float32)
        self.alpha = np.full((h, w), 0.0 if colour is None else 1.0, np.float32)
        if colour is not None:
            self.rgb[:] = colour

    def cover(self, poly, sub=4):
        """Antialiased coverage of a polygon (non-zero winding), rows from the bottom."""
        h, w = self.alpha.shape
        p = (np.asarray(poly, float) - self.lo) * self.k
        acc = np.zeros((h * sub, w + 2), np.float32)
        for (x0, y0), (x1, y1) in zip(p * (1, sub), np.roll(p, -1, 0) * (1, sub)):
            if y0 == y1:
                continue
            s, a, b = (1, y0, y1) if y0 < y1 else (-1, y1, y0)
            r = np.arange(max(math.ceil(a - 0.5), 0), min(math.ceil(b - 0.5), h * sub))
            if not len(r):
                continue
            x = np.clip(x0 + (r + 0.5 - y0) * (x1 - x0) / (y1 - y0), 0, w)
            i = x.astype(int)
            acc[r, i] += s * (1 - (x - i))
            acc[r, i + 1] += s * (x - i)
        c = np.clip(np.abs(np.cumsum(acc, 1)[:, :w]), 0, 1)
        return c.reshape(h, sub, w).mean(1)

    def lay(self, mask, low, high=None, z=None):
        """Lay a tone through a mask, passing from `low` to `high` between the heights z."""
        c = np.asarray(low, np.float32)[None, None]
        if high is not None:
            y = self.lo[1] + np.arange(self.alpha.shape[0]) / self.k
            t = smooth(z[0], z[1], y)[:, None, None].astype(np.float32)
            c = c * (1 - t) + np.asarray(high, np.float32) * t
        a = mask + self.alpha * (1 - mask)
        m = (mask / np.maximum(a, 1e-6))[..., None]
        self.rgb = self.rgb * (1 - m) + c * m
        self.alpha = a

    def fill(self, poly, low, high=None, z=None, strength=1.0, soft=0.0):
        m = self.cover(poly) * strength
        self.lay(blur(m, soft * self.k) if soft else m, low, high, z)

    def stroke(self, path, low, high=None, z=None, grow=1.0, strength=1.0, soft=0.0, shift=0.0):
        """Tapering brush stroke through (x, z, width) rows; `shift` moves it sideways by part of its width."""
        p = bezier(path, 12)
        d = np.gradient(p[:, :2], axis=0)
        d /= np.linalg.norm(d, axis=1, keepdims=True) + 1e-9
        o, w = np.c_[-d[:, 1], d[:, 0]], np.maximum(p[:, 2:3], 0) / 2
        c = p[:, :2] + o * w * shift
        self.fill(np.concatenate([c + o * w * grow, (c - o * w * grow)[::-1]]), low, high, z, strength, soft)

    def save(self, name, brush=0.10, scale=3.0, seed=0):
        """Break the tones with dry brush marks and write a PNG under build/."""
        h, w = self.alpha.shape
        x, y = np.meshgrid(np.arange(w) / self.k, np.arange(h) / self.k)
        q = fbm(x * scale + 2 * fbm(x * 0.7, y * 0.7, 2, seed + 1), y * scale * 0.6, 5, seed)[..., None]
        out = np.concatenate([np.clip(self.rgb * (1 + brush * q), 0, 1), self.alpha[..., None]], 2).astype(np.float32)
        im = bpy.data.images.new(name, w, h, alpha=True)
        im.alpha_mode = "STRAIGHT"
        im.pixels.foreach_set(out.ravel())
        path = CACHE / f"{name}.png"
        im.filepath_raw, im.file_format = str(path), "PNG"
        im.save()
        bpy.data.images.remove(im)
        return path


def blur(a, r):
    """Three box blurs of radius r pixels: close to a Gaussian."""
    r = max(int(r), 1)
    for axis in (0, 1):
        for _ in range(3):
            n = a.shape[axis]
            pad = [(r + 1, r) if i == axis else (0, 0) for i in (0, 1)]
            c = np.cumsum(np.pad(a, pad, mode="edge"), axis)
            a = (np.take(c, np.arange(n) + 2 * r + 1, axis) - np.take(c, np.arange(n), axis)) / (2 * r + 1)
    return a


def painted(name, make):
    """Path of a painted picture, repainted only when the code that makes it changes."""
    import hashlib
    src = "".join(inspect.getsource(q) for q in (Canvas, blur, make))
    tag = hashlib.sha1(src.encode()).hexdigest()[:10]
    path = CACHE / f"{name}_{tag}.png"
    return path if path.exists() else make().save(path.stem)


def tongue(c, path, dark, mid, light, z):
    """One lick of flame: dark outline, body, a light stroke on its left flank and a dark one inside."""
    c.stroke(path, dark, grow=1.22)
    c.stroke(path, mid, light, z)
    p = np.array(path, float)
    p[:, 2] *= 0.42
    c.stroke(p, light, None, None, 0.55, 0.75, shift=1.35)
    c.stroke(p, dark, None, None, 0.32, 0.8, shift=-0.75)


# ---- Light --------------------------------------------------------------------------------------------------------------
def night():
    """Black world: a hall has only the light that is made for it."""
    w = bpy.context.scene.world = bpy.data.worlds.new("halls")
    w.use_nodes = True
    w.node_tree.nodes["Background"].inputs[1].default_value = 0.0


def group(name, *objects):
    """Set of objects for light linking; not part of the scene tree."""
    c = bpy.data.collections.get(name) or bpy.data.collections.new(name)
    for o in objects:
        if o and o.name not in c.objects:
            c.objects.link(o)
    return c


def lamp(name, kind, power, colour, at=(0, 0, 0), to=(0, 0, 0), size=0.02, only=None, block_by=None, shape=None, gloss=True):
    """Lamp aimed from `at` to `to`. `only` limits what it lights, `block_by` what may shade it."""
    d = bpy.data.lights.new(name, kind)
    d.energy, d.color = power, colour
    if kind == "SUN":
        d.angle = size
    elif kind == "AREA":
        d.shape, d.size, d.size_y = "RECTANGLE", *(shape or (size, size))
    else:
        d.shadow_soft_size = size
    o = bpy.data.objects.new(name, d)
    o.location = at
    if kind != "POINT":
        o.rotation_euler = (Vector(to) - Vector(at)).to_track_quat("-Z", "Y").to_euler()
    bpy.context.scene.collection.objects.link(o)
    if only:
        o.light_linking.receiver_collection = only
        o.light_linking.blocker_collection = block_by or only
    o.visible_camera, o.visible_glossy = False, gloss
    return o


def lit(name, objs, power, colour, to, block=None, gloss=False, size=0.1):
    """Painter's lamp: even light on one group of things along the direction `to`, shaded only by that group or `block`.
    Without `gloss` it leaves no highlight, so dark paint stays dark."""
    by = group(f"{name} by", *block) if block else None
    return lamp(name, "SUN", power, colour, (0, 0, 0), to, size, group(name, *objs), by, gloss=gloss)


# ---- Candle stands -----------------------------------------------------------------------------------------------------
def stand_mesh(kind, metal):
    """Lathe-turned stand: "cage" (5) with crossed rings, "lyre" (7) with bowed ribs, "ring" (6) tall with one flat ring."""
    g = Geo()
    if kind == "ring":
        g.lathe([(0, 0), (0.170, 0), (0.170, 0.016), (0.160, 0.030), (0.105, 0.050), (0.088, 0.070), (0.048, 0.085), (0.030, 0.105), (0.021, 0.13), (0.021, 1.355),
                 (0.032, 1.360), (0.034, 1.380), (0.026, 1.390), (0.033, 1.400), (0.033, 1.425), (0.024, 1.435), (0.024, 1.690), (0.042, 1.698), (0.092, 1.712), (0.128, 1.738), (0.130, 1.750),
                 (0.122, 1.750), (0.085, 1.730), (0, 1.726)], metal, 40)
        a = np.linspace(-0.44 * math.pi, 1.44 * math.pi, 48)
        r = 0.112 * (1 + 0.05 * np.cos(2 * a))
        sweep(g, np.c_[r * np.cos(a), np.zeros(48), 1.515 + 1.08 * r * np.sin(a)], 0.018, 0.022, metal, 8, 3, up=(0, 1, 0))
        return g.mesh("halls.stand_ring"), 1.734
    if kind == "lyre":
        g.lathe([(0, 0), (0.177, 0), (0.177, 0.014), (0.168, 0.026), (0.112, 0.050), (0.050, 0.068), (0.034, 0.080), (0.030, 0.098), (0.019, 0.115), (0.0165, 0.83),
                 (0.028, 0.862), (0.030, 0.885), (0.018, 0.900), (0, 0.903)], metal, 36)
        g.lathe([(0, 1.150), (0.040, 1.150), (0.052, 1.166), (0.095, 1.182), (0.103, 1.190), (0.103, 1.203), (0.094, 1.206), (0.080, 1.196), (0, 1.194)], metal, 36)
        p = bezier([(0.022, 0.875), (0.075, 0.892), (0.112, 0.945), (0.108, 1.010), (0.066, 1.080), (0.048, 1.120), (0.062, 1.150), (0.080, 1.160), (0.092, 1.150)], 7)
        for a in (0.0, 1.05, 2.09, 3.14, 4.19, 5.24):
            sweep(g, np.c_[p[:, 0] * math.cos(a), p[:, 0] * math.sin(a), p[:, 1]], 0.016, 0.011, metal, 7, 3)
        return g.mesh("halls.stand_lyre"), 1.196
    g.lathe([(0, 0), (0.157, 0), (0.157, 0.014), (0.148, 0.028), (0.095, 0.050), (0.045, 0.066), (0.032, 0.080), (0.030, 0.100), (0.0185, 0.115), (0.0175, 0.80),
             (0.028, 0.835), (0.030, 0.862), (0.019, 0.880), (0.010, 0.890), (0.010, 1.135), (0.026, 1.145), (0.030, 1.165), (0.022, 1.180), (0.055, 1.198), (0.095, 1.213), (0.098, 1.224), (0.090, 1.226), (0.070, 1.215), (0, 1.213)], metal, 36)
    a = np.linspace(-math.pi / 2, math.pi / 2, 15)
    for turn in np.arange(0.3, TAU, TAU / 6):
        r = 0.008 + 0.112 * np.cos(a) ** 0.75
        sweep(g, np.c_[r * math.cos(turn), r * math.sin(turn), 1.008 + 0.140 * np.sin(a)], 0.021, 0.015, metal, 7, 3)
    return g.mesh("halls.stand_cage"), 1.215


def candles(name, at, kind, metal, radiance=1.0, reach=0.26, glow=True, power=1.1):
    """Stands with lit candles at (x, y) points; flames end at z 1.5 to 1.6 (2.16 for the tall kind)."""
    stand, seat = stand_mesh(kind, metal)
    tall = {"ring": 0.255, "cage": 0.185, "lyre": 0.205}[kind]                 # wax, as painted
    wide = {"ring": 0.95, "cage": 0.86, "lyre": 0.80}[kind]
    g = Geo()
    a = np.linspace(0, TAU, 28, endpoint=False)
    r = 0.031 * wide
    rows = [np.c_[q * np.cos(a), q * np.sin(a), np.full(28, z)] for q, z in ((r * 1.04, 0), (r, 0.03), (r * 0.97, tall - 0.03))]
    lip = 0.010 * np.sin(a * 2 + 1) + 0.006 * np.sin(a * 5)
    rows += [np.c_[r * 1.05 * np.cos(a), r * 1.05 * np.sin(a), tall - 0.012 + lip], np.c_[r * 0.9 * np.cos(a), r * 0.9 * np.sin(a), tall + lip],
             np.c_[r * 0.5 * np.cos(a), r * 0.5 * np.sin(a), np.full(28, tall - 0.008)], np.zeros((28, 3)) + (0, 0, tall - 0.012)]
    g.grid(np.concatenate([np.stack(rows), np.stack(rows)[:, :1]], 1), "wax")
    for b, d in ((0.6, 0.075), (2.4, 0.05), (4.1, 0.10), (5.2, 0.035)):    # runs of wax
        z = np.linspace(tall - 0.004, tall - d, 8)
        g.tube(np.c_[np.full(8, r * 1.0 * math.cos(b)), np.full(8, r * 1.0 * math.sin(b)), z], np.r_[0.004, 0.005, 0.005, 0.005, 0.005, 0.006, 0.008, 0.002], "wax", 7)
    g.tube([(0, 0, tall - 0.015), (0.002, 0, tall + 0.012), (0.004, 0, tall + 0.028)], 0.0022, "blackwood", 5)
    f = Geo()
    f.lathe([(r * wide * 1.12 * w, z * wide) for w, z in ((0, 0), (0.55, 0.012), (0.88, 0.035), (1.0, 0.060), (0.86, 0.092), (0.56, 0.128), (0.28, 0.165), (0.11, 0.198), (0, 0.222))], "halls.flame", 20)
    h = Geo()
    h.lathe([(reach * math.cos(t), reach * math.sin(t)) for t in np.linspace(-math.pi / 2, math.pi / 2, 17)], "halls.glimmer", 32)
    p = np.asarray(at, float)
    p = np.c_[p, np.zeros(len(p))] if p.shape[1] == 2 else p
    rng = np.random.default_rng(len(p))
    up = lambda z: p + (0, 0, z)
    objs = [scatter(f"{name} stands", stand, p, coll=COLL), scatter(f"{name} wax", g.mesh("halls.wax"), up(seat), rng.uniform(0, 6, len(p)), coll=COLL)]
    air(scatter(f"{name} flames", f.mesh("halls.flames"), up(seat + tall + 0.02), size=np.c_[np.ones((len(p), 2)), rng.uniform(0.94, 1.03, len(p))], coll=COLL))
    if glow:
        air(scatter(f"{name} glow", h.mesh("halls.glow"), up(seat + tall + 0.10), coll=COLL))
    for i, q in enumerate(up(seat + tall + 0.10)):
        lamp(f"{name} {i}", "POINT", power * radiance, (1.0, 0.62, 0.22), q, size=0.03)
    return objs


def tassel(g, at, silk, cord=0.30, size=1.0, metal=None, chain=False):
    """Hanging tassel; `at` is where its cord is tied. Two turned knots and a fluted skirt."""
    x, y, z = at
    if chain:
        for i in range(int(cord / 0.035)):
            g.lathe([(0, 0), (0.010, 0.006), (0.013, 0.016), (0.010, 0.026), (0, 0.032)], metal or silk, 8, Matrix.Translation((x, y, z - 0.034 * (i + 1))))
    else:
        t = np.linspace(0, 1, 28)
        for s in (0, math.pi):
            a = t * cord * 60 + s
            g.tube(np.c_[x + 0.007 * np.cos(a), y + 0.007 * np.sin(a), z - t * cord], 0.008, silk, 6)
    m = Matrix.Translation((x, y, z - cord)) @ Matrix.Scale(size, 4)
    g.lathe([(0, 0.01), (0.03, 0), (0.052, -0.03), (0.055, -0.055), (0.035, -0.09), (0.028, -0.10), (0.05, -0.115), (0.066, -0.145), (0.060, -0.175), (0.036, -0.20), (0.034, -0.21)][::-1], silk, 20, m)
    a = np.linspace(0, TAU, 120, endpoint=False)
    rows = []
    for r, d in ((0.036, 0.205), (0.062, 0.235), (0.080, 0.30), (0.090, 0.42), (0.097, 0.56), (0.101, 0.70), (0.100, 0.755)):
        q = r * (1 + 0.11 * np.cos(a * 20) * min(1, (d - 0.2) * 8) + 0.02 * np.sin(a * 7 + d * 9))
        drop = d + (0.012 * np.sin(a * 13) if d > 0.7 else 0)
        rows.append(np.c_[q * np.cos(a), q * np.sin(a), np.broadcast_to(-drop, a.shape)])
    rows.append(np.c_[0.02 * np.cos(a), 0.02 * np.sin(a), np.full(120, -0.70)])
    p = np.stack(rows)[:, ::-1]
    p = np.concatenate([p, p[:, :1]], 1) * size + (x, y, z - cord)
    g.grid(p, silk)


# ---- Throne hall (painting 7) --------------------------------------------------------------------------------------------
def _outside7():
    """What the windows of the throne hall show, in pixels of the painting (z = -py): green cloud, crags, needle towers."""
    c = Canvas((0, -1300), (2304, -150), 0.8, (0.2, 0.4, 0.33))
    h, w = c.alpha.shape
    x, y = np.meshgrid(np.arange(w) / c.k, np.arange(h) / c.k + c.lo[1])
    q = fbm(x * 0.0035 + 0.9 * fbm(x * 0.002, y * 0.004, 3, 7), (y - 0.35 * np.abs(x - 1151)) * 0.0085, 5, 3)
    t = smooth(-1200, -330, y + 210 * q)
    keys = np.array([(0.26, 0.52, 0.45), (0.23, 0.56, 0.42), (0.16, 0.42, 0.33), (0.11, 0.29, 0.21), (0.075, 0.205, 0.145)])
    c.rgb[:] = np.stack([np.interp(t, np.linspace(0, 1, 5), keys[:, k]) for k in range(3)], -1)
    soft = lambda a, lo, hi: smooth(lo, hi, a)[..., None]
    olive = soft(fbm(x * 0.004 + 31, (y - 0.3 * np.abs(x - 1151)) * 0.012, 4, 9), 0.08, 0.42) * soft(y, -1130, -950)
    c.rgb += olive * ((0.19, 0.40, 0.20) - c.rgb) * 0.75
    pale = soft(fbm(x * 0.006 + 3, (y + 0.3 * np.abs(x - 1151)) * 0.013, 5, 21), 0.16, 0.50) * soft(y, -560, -760)
    c.rgb += pale * ((0.42, 0.66, 0.58) - c.rgb) * 0.55
    crags = [[(20, 1060), (60, 1030), (75, 1010), (85, 1000), (89, 1006), (97, 975), (101, 1002), (108, 985), (111, 955), (116, 948), (115, 930), (112, 918), (119, 922), (121, 885), (126, 836),
              (131, 885), (133, 922), (139, 918), (137, 932), (136, 948), (141, 958), (144, 985), (149, 963), (152, 1000), (156, 995), (160, 1015), (168, 1050), (200, 1080), (200, 1160), (20, 1160)],
             [(330, 1062), (355, 1052), (362, 1055), (368, 1040), (374, 1044), (380, 1034), (383, 1010), (384.5, 962), (387, 1010), (389, 1034), (396, 1032), (395, 1046), (404, 1056), (410, 1053), (430, 1072), (430, 1160), (330, 1160)],
             [(520, 1118), (536, 1110), (543, 1100), (547, 1096), (548.5, 1070), (551, 1096), (556, 1102), (566, 1112), (590, 1120), (590, 1170), (520, 1170)],
             [(655, 1125), (668, 1118), (676, 1122), (690, 1130), (690, 1170), (655, 1170)],
             [(2030, 1106), (2045, 1100), (2060, 1085), (2071, 1072), (2075, 1052), (2079, 1046), (2081, 1022), (2084, 1046), (2088, 1054), (2092, 1072), (2104, 1080), (2113, 1076), (2116, 1090), (2145, 1100), (2160, 1112), (2160, 1175), (2030, 1175)],
             [(1780, 1124), (1798, 1118), (1806, 1108), (1815, 1110), (1821, 1098), (1824, 1080), (1826, 1022), (1828.5, 1080), (1832, 1100), (1846, 1106), (1858, 1118), (1870, 1124), (1870, 1175), (1780, 1175)],
             [(1640, 1132), (1652, 1120), (1662, 1123), (1672, 1130), (1680, 1175), (1640, 1175)]]
    for k, p in enumerate(crags):
        p = np.array(p) * SHOWN * (1, -1)
        c.fill(p, (0.24, 0.47, 0.46), (0.12, 0.31, 0.31), (-1190, -1050), soft=0.7)
        m = c.cover(p) * (fbm(x * 0.05 + 0.02 * y, y * 0.03, 5, k) > 0.05) * smooth(-1190, -1090, y)
        c.lay(blur(m, 1) * 0.55, (0.09, 0.25, 0.26))
    return c


def _sunrise():
    """The altar picture: ochre and white cloud bands over a blue sea, one curling wave. Traced in metres (x, z)."""
    m = lambda rows: (np.array(rows, float) - (808, 568)) * (0.01115, -0.01115) + (0, 1.5)
    white, ochre, olive = (0.86, 0.87, 0.85), (0.74, 0.60, 0.29), (0.40, 0.355, 0.17)
    c = Canvas((-2.95, 1.45), (2.95, 6.3), 130, ochre)
    curve = lambda rows, n=6: bezier(m(rows), n)
    wash = lambda edge, colour, soft=0.012: c.fill(np.concatenate([curve(edge), m([(1080, 100), (530, 100)])]), colour, soft=soft)
    wash([(540, 334), (580, 332), (606, 320), (600, 310), (556, 306), (590, 292), (640, 280), (650, 262), (634, 246), (606, 233), (650, 221), (702, 212), (716, 200), (700, 187), (745, 185), (790, 168), (800, 145),
          (862, 145), (870, 164), (960, 184), (972, 199), (926, 205), (904, 212), (960, 219), (1012, 215), (1040, 230), (1024, 245), (1030, 262), (998, 275), (1010, 290), (1080, 310)], olive)
    top = [(540, 347), (640, 350), (673, 331), (664, 308), (640, 300), (735, 293), (743, 275), (734, 262), (690, 258), (671, 248), (692, 243), (755, 245), (800, 235), (835, 222), (890, 218), (888, 228), (868, 236),
           (930, 240), (976, 246), (964, 258), (991, 275), (984, 288), (925, 292), (914, 300), (940, 315), (990, 325), (1080, 321)]
    low = [(1080, 397), (960, 400), (888, 414), (911, 426), (904, 441), (876, 440), (850, 416), (745, 396), (640, 400), (540, 406)]
    c.fill(np.concatenate([curve(top), curve(low)]), white, soft=0.006)
    c.fill(curve([(988, 438), (1010, 429), (1080, 427), (1080, 451), (1010, 449), (988, 438)]), olive, soft=0.006)
    sea = [(540, 436), (600, 438), (630, 424), (645, 418), (655, 440), (690, 456), (740, 455), (800, 470), (880, 480), (930, 469), (960, 478), (1010, 470), (1080, 464)]
    c.fill(np.concatenate([curve(sea), m([(1080, 590), (530, 590)])]), (0.24, 0.52, 0.53), (0.36, 0.63, 0.64), (1.5, 2.4))
    a = np.linspace(0, 1, 20)
    th, r = 3.5 - 9.8 * a, (0.36 * (1 - a) + 0.05)
    c.stroke(np.c_[m([(676, 431)]) + np.c_[r * np.cos(th), r * np.sin(th) * 0.9], 0.16 - 0.09 * a], (0.34, 0.61, 0.63))
    rng = np.random.default_rng(4)
    for x, y, s in ((600, 470, 60), (585, 485, 40), (570, 515, 34), (625, 500, 70), (640, 538, 90), (610, 545, 50), (905, 490, 60), (975, 490, 60), (1010, 480, 60), (950, 515, 80), (1030, 510, 50), (900, 520, 40), (690, 480, 40), (560, 500, 30)):
        u = np.linspace(0, 1, 6)
        z = y + np.cumsum(rng.normal(0, 3.4, 6)) - 7 * np.sin(u * math.pi)
        c.stroke(np.c_[m(np.c_[x - s / 2 + s * u, z]), 0.03 * np.sin(np.clip(u, 0.1, 0.92) * math.pi)], (0.10, 0.17, 0.22), strength=0.9)
    return c


def _blaze():
    """Flames of the brazier on clear ground: long licks that part and rejoin, red at the foot, pale and thin at the tips."""
    c = Canvas((-1.3, 0), (1.3, 2.6), 150)
    rng = np.random.default_rng(11)
    crown = lambda x: np.interp(x, [-1.15, -0.85, -0.5, -0.3, -0.05, 0.2, 0.42, 0.7, 1.0, 1.15], [0.12, 0.35, 0.9, 1.75, 1.05, 2.35, 1.6, 0.7, 0.3, 0.1])
    licks = []
    for i in range(70):
        x = np.clip(rng.normal(0, 0.55), -1.12, 1.12)
        top, t = crown(x) * rng.uniform(0.35, 1.0), np.linspace(0, 1, 9)
        sway = 0.11 * np.sin(t * rng.uniform(5, 10) + rng.uniform(0, 6)) * t ** 0.6
        licks.append((x * (1 - 0.30 * t) + sway, top * t, rng.uniform(0.10, 0.24) * (1 - t) ** 0.8 * (0.8 + 0.45 * np.sin(t * 9 + i))))
    for tone, k, a in (((0.62, 0.15, 0.03), 1.0, 0.45), ((0.86, 0.31, 0.06), 0.78, 0.5), ((0.96, 0.52, 0.16), 0.50, 0.45), ((1.0, 0.80, 0.46), 0.26, 0.55)):
        for x, z, w in licks:
            c.stroke(np.c_[x, z * (0.6 + 0.4 * k), np.abs(w) * k + 0.006], tone, strength=a, soft=0.007)
    return c


def boss(g, at, r, mat, high=0.05, segs=14):
    """Domed stud on a wall seen from -y."""
    a = np.linspace(0, math.pi / 2, 5)
    g.lathe(np.c_[r * np.cos(a), high * np.sin(a)], mat, segs, Matrix.Translation(at) @ Matrix.Rotation(math.pi / 2, 4, "X"))


def disc(g, at, rings, segs=64):
    """Turned plate facing -y: rows (r, height, material) from the rim inwards."""
    x = Matrix.Translation(at) @ Matrix.Rotation(math.pi / 2, 4, "X")
    for (r0, h0, m), (r1, h1, _) in zip(rings, rings[1:]):
        g.lathe([(r0, h0), (r1, h1)], m, segs, x, False)


def fishtail(g, x0, x1, z0, z1, y, mat, left, right):
    """Gilt mount on a beam; an end marked True is cut to a cusped swallow tail."""
    h, n = z1 - z0, 0.34 * (z1 - z0)
    tail = [(0, 0), (-n * 1.5, 0.10 * h), (-n * 0.5, 0.22 * h), (-n * 1.1, 0.36 * h), (0.55 * n, 0.5 * h), (-n * 1.1, 0.64 * h), (-n * 0.5, 0.78 * h), (-n * 1.5, 0.90 * h), (0, h)]
    a = [(x1 - dx, z0 + dz) for dx, dz in tail] if right else [(x1, z0), (x1, z1)]
    b = [(x0 + dx, z0 + dz) for dx, dz in tail[::-1]] if left else [(x0, z1), (x0, z0)]
    m = Matrix.Translation((0, y, 0))
    extrude(g, np.array(a + b), 0.05, mat, m, 0.008)


def throne_side():
    """Left wall of the throne hall in the measured coordinates: columns, windows, beams, brackets."""
    red, wall, slab = Geo(), Geo(), Geo()
    ys, x = [-1.0, 5.6, 11.75, 16.7, 23.0, 28.9, 35.0, 41.0, 46.0], -9.0
    low = 1.6 - 1.6 / K7
    ends = {11.75: (0.255, 0.715, 0.79, 0.768, 0.895), 16.7: (0.21, 0.62, 0.72, 0.715, 0.80)}
    for y in ys[:-1]:
        red.lathe([(0.275, low), (0.275, 16.0)], "halls.pillar7", 48, Matrix.Translation((x, y, 0)))
        block(red, (x - 0.5, y - 0.42, low), (-8.44, y + 0.42, 0.13), "halls.red_y", "halls.red_edge", 0.03)
        # spandrel: black board whose lower edge carries the red strut
        edge = np.array([(-8.83, 12.92), (-7.62, 14.42), (-7.36, 14.50)])
        extrude(wall, [(-9.0, 12.75), (-8.83, 12.96), (-7.62, 14.46), (-7.33, 14.54), (-7.33, 16.02), (-9.0, 16.02)], 0.44, "halls.night", Matrix.Translation((0, y + 0.02, 0)))
        for a, b in zip(edge, edge[1:]):
            beam(red, (a[0], y, a[1]), (b[0], y, b[1]), 0.52, 0.10, "halls.bar_x", "halls.red_edge", 0.02)
        block(red, (-7.40, y - 0.26, 14.47), (-7.28, y + 0.26, 16.0), "halls.red_z", "halls.red_edge", 0.02)
    for y0, y1 in zip(ys, ys[1:]):
        L = y1 - y0
        p0, p1, l1, s1, b1 = ends.get(y0, (0.21, 0.60, 0.72, 0.71, 0.80))
        p0, p1, l1, s1, b1 = (y0 + q * L for q in (p0, p1, l1, s1, b1))
        block(wall, (-9.75, y0, low), (-9.35, y1, 1.90), "halls.night")
        block(wall, (-9.75, y0, 9.42), (-9.35, y1, 16.0), "halls.night")
        block(wall, (-9.75, y0, 1.88), (-9.35, p0, 9.44), "halls.night")
        block(wall, (-9.75, p1 + 0.03, 1.88), (-9.35, y1, 9.44), "halls.night")
        block(slab, (-9.74, p1, 1.9), (-9.36, p1 + 0.05, 9.42), "halls.jamb")
        block(slab, (-9.765, p1 - 0.02, 1.9), (-9.70, p1 + 0.05, 9.42), "halls.jamb_edge")
        block(slab, (-9.37, s1, 1.9), (-9.15, s1 + 0.12, 9.2), "halls.silver")
        block(slab, (-9.37, y0 + 0.2, 9.32), (-9.05, l1 + 0.12, 9.58), "halls.jamb", "halls.jamb_edge", 0.014)
        block(wall, (-9.37, y0, 9.6), (-9.22, l1 + 0.25, 10.75), "halls.wine")
        block(wall, (-9.37, y0, 11.4), (-9.28, l1 + 0.25, 14.9), "halls.night")
        block(slab, (-9.37, y0, 10.74), (-9.10, b1, 10.80), "halls.silver")
        block(red, (-9.37, y0, 10.80), (-9.10, b1, 11.45), "halls.red_y", "halls.red_edge", 0.02)
        block(slab, (-9.37, y0, 15.0), (-9.16, y0 + 0.88 * L, 15.12), "halls.silver")
        block(red, (-9.5, y0, 1.80), (-9.12, y0 + 0.76 * L, 1.93), "halls.red_y", "halls.red_edge", 0.02)
        block(wall, (-9.37, y0, 1.32), (-9.20, y0 + 0.74 * L, 1.82), "halls.wine")
        for z in (1.60, 1.22):
            block(slab, (-9.37, y0, z), (-9.06, y0 + 0.77 * L, z + 0.085), "halls.silver", None, 0.02)
        block(wall, (-9.37, y0, low), (-9.16, y0 + 0.70 * L, 1.03), "halls.wine", None, 0.03)
        block(red, (-9.4, y0 + 0.4, low), (-8.62, y1 - 0.4, 0.085), "halls.red_y", "halls.red_edge", 0.04)
    return red, wall, slab


K7 = 0.911            # the painted wall foot lies on the floor of a hall this much narrower than its columns suggest; the
                      # architecture is therefore drawn nearer to the eye by this factor, which leaves the picture unchanged


def altar(g, dark):
    """End wall of the throne hall in the measured coordinates: panels, discs, lintel, canopy, boat-shaped roof."""
    Y = 43.7
    dark.box((-9.6, Y + 0.02, -0.2), (9.6, Y + 0.3, 17.0), "halls.night")
    block(g, (-9.2, Y - 0.35, 0.6), (9.2, Y + 0.02, 1.48), "halls.wine", "halls.red_edge", 0.02)
    for s in (-1, 1):
        block(g, (s * 5.02, Y - 0.05, 1.48), (s * 8.98, Y + 0.02, 6.86), "halls.panel_gold")
        for x, w in ((4.75, 0.56), (3.13, 0.44)):
            g.lathe([(w / 2, 0.9), (w / 2, 7.0 if x > 4 else 6.3)], "halls.post7", 28, Matrix.Translation((s * x, Y - 0.32, 0)))
        block(g, (s * 3.36, Y - 0.12, 1.48), (s * 4.48, Y - 0.05, 6.9), "halls.night")
        for i in range(17):
            block(g, (s * 3.38, Y - 0.17, 1.50 + 0.312 * i), (s * 4.46, Y - 0.11, 1.755 + 0.312 * i), "halls.slats", None, 0.01)
    # lintel, its mounts, the lower beam with a gilt cartouche
    for x0, x1 in ((-9.0, -5.02), (-4.47, 4.47), (5.02, 9.0)):
        block(g, (x0, Y - 0.48, 6.88), (x1, Y, 7.52), "halls.wine")
        block(g, (x0, Y - 0.54, 7.52), (x1, Y, 7.60), "halls.silver")
        block(g, (x0, Y - 0.54, 6.80), (x1, Y, 6.88), "halls.silver")
    fishtail(g, -1.98, 1.98, 6.90, 7.50, Y - 0.51, "halls.gilt7", True, True)
    for q in (-1.08, -0.54, 0, 0.54, 1.08):
        boss(g, (q, Y - 0.535, 7.20), 0.075, "halls.old_gold", 0.05)
        boss(g, (q, Y - 0.57, 7.20), 0.045, "halls.bright_gold", 0.03)
    for s in (-1, 1):
        for a, b, tail in ((4.45, 3.62, 1), (5.05, 5.88, 1)):
            x0, x1 = sorted((s * a, s * b))
            inner_right = s * b > s * a
            fishtail(g, x0, x1, 6.90, 7.50, Y - 0.51, "halls.gilt7", not inner_right, inner_right)
            for k, (u, v, r) in enumerate(((0.16, 0.14, 0.05), (0.30, 0.40, 0.075), (0.18, 0.46, 0.05), (0.40, 0.14, 0.045), (0.45, 0.50, 0.04), (0.28, 0.12, 0.05))):
                boss(g, (s * a + (s * (b - a) / abs(b - a)) * u, Y - 0.535, 6.90 + v), r, "halls.old_gold", 0.035, segs=10)
    block(g, (-2.9, Y - 0.40, 6.30), (2.9, Y - 0.1, 6.80), "halls.red_deep", "halls.red_edge")
    block(g, (-2.9, Y - 0.42, 6.22), (2.9, Y - 0.1, 6.31), "halls.bright_gold")
    a = np.linspace(0, TAU, 60)
    p = np.c_[1.13 * np.sign(np.cos(a)) * np.abs(np.cos(a)) ** 0.35, np.full(60, Y - 0.42), 6.56 + 0.10 * np.sign(np.sin(a)) * np.abs(np.sin(a)) ** 0.6]
    g.tube(p, 0.024, "halls.bright_gold", 6)
    for q in (-0.75, -0.4, 0.4, 0.75):
        g.tube(np.c_[q + 0.15 * np.cos(a), np.full(60, Y - 0.42), 6.56 + 0.055 * np.sin(a)], 0.017, "halls.bright_gold", 5)
    rng = np.random.default_rng(2)
    for s in (-1, 1):                                          # carved corbels: a wing of scrolls
        lobe = bezier([(-4.35, 6.78), (-3.9, 6.62), (-3.75, 6.42), (-3.4, 6.36), (-3.2, 6.22), (-2.95, 6.22), (-2.7, 6.40), (-2.45, 6.46), (-2.3, 6.64), (-1.95, 6.78)], 5)
        extrude(g, np.concatenate([lobe, [(-1.95, 6.82), (-4.35, 6.82)]]) * (-s, 1), 0.34, "halls.corbel", Matrix.Translation((0, Y - 0.40, 0)), 0.02)
        for _ in range(26):
            x = rng.uniform(-4.0, -2.2)
            z = rng.uniform(np.interp(x, lobe[:, 0], lobe[:, 1]) + 0.05, 6.78)
            b, r = np.linspace(0, rng.uniform(3.5, 6), 12) + rng.uniform(0, 6), np.linspace(0.085, 0.02, 12)
            g.tube(np.c_[-s * x + r * np.cos(b), np.full(12, Y - 0.59), z + r * np.sin(b) * 0.8], 0.016, "halls.corbel_lit", 5)
        block(g, (s * 2.75, Y - 0.5, 6.12), (s * 3.55, Y - 0.1, 6.22), "halls.red_deep", "halls.bright_gold", 0.03)
    # the hood over the picture: a sloping front between raking posts, red silk behind it
    for z0, z1, w0, w1, m in ((7.60, 8.22, 4.30, 3.88, "halls.umber7"), (8.30, 9.24, 3.82, 3.26, "halls.wine")):
        g.add([(-w0, Y - 0.5, z0), (w0, Y - 0.5, z0), (w1, Y - 0.42, z1), (-w1, Y - 0.42, z1)], [(0, 1, 2, 3)], m)
    for z, w in ((8.22, 3.95), (9.24, 3.35)):
        block(g, (-w, Y - 0.60, z), (w, Y - 0.3, z + 0.08), "halls.silver", None, 0.02)
    u = np.linspace(-3.22, 3.22, 90)
    rows = [np.c_[u * (1 - 0.13 * t), Y - 0.36 + 0.03 * np.sin(u * 9 + 5 * t) * (1 - t), 9.32 + 0.82 * t + 0.05 * np.abs(u / 3.2) ** 6 * (t > 0.9)] for t in np.linspace(0, 1, 9)]
    g.grid(np.stack(rows), "halls.silk7")
    block(g, (-2.4, Y - 0.40, 9.98), (2.4, Y - 0.1, 10.4), "halls.night")
    for s in (-1, 1):
        beam(g, (s * 4.62, Y - 0.52, 7.55), (s * 3.12, Y - 0.52, 9.70), 0.18, 0.16, "halls.wine", "halls.silver", 0.02, up=(0, -1, 0))
    # canopy board: the lower edge as measured, a grey lip under it, the board 0.95 deep
    c = bezier([(-9.35, 8.62), (-8.3, 9.05), (-7.4, 9.42), (-6.4, 9.05), (-5.2, 8.62), (-4.3, 8.78), (-3.7, 9.40), (-3.1, 10.25), (-2.3, 10.78), (0, 10.84)], 14)
    c = np.concatenate([c, (c * (-1, 1))[::-1][1:]])
    top = bezier([(-9.35, 9.75), (-8.3, 10.35), (-7.4, 10.62), (-6.3, 10.25), (-5.4, 9.72), (-4.5, 9.85), (-3.8, 10.55), (-3.0, 11.45), (-2.2, 11.78), (0, 11.74)], 14)
    top = np.concatenate([top, (top * (-1, 1))[::-1][1:]])
    n = len(c)
    wine7 = "halls.canopy"
    g.add(np.concatenate([np.c_[c[:, 0], np.full(n, Y - 0.95), c[:, 1]], np.c_[top[:, 0], np.full(n, Y - 0.95), top[:, 1]], np.c_[top[:, 0], np.full(n, Y), top[:, 1]]]),
          [(i, i + 1, n + i + 1, n + i) for i in range(n - 1)] + [(n + i, n + i + 1, 2 * n + i + 1, 2 * n + i) for i in range(n - 1)], wine7)
    sweep(g, np.c_[c[:, 0], np.full(n, Y - 0.90), c[:, 1]], 0.16, 0.15, "halls.lip7", 10, 5)
    g.add([(-9.0, Y - 0.2, 7.5), (9.0, Y - 0.2, 7.5), (9.0, Y - 0.2, 9.5), (3.9, Y - 0.2, 9.5), (2.4, Y - 0.2, 10.8), (-2.4, Y - 0.2, 10.8), (-3.9, Y - 0.2, 9.5), (-9.0, Y - 0.2, 9.5)], [tuple(range(8))], "halls.wine")
    # gilt boat-shaped roof with its row of tile ends, and the disc over it
    t = np.linspace(-1, 1, 61)
    foot = 11.66 + 1.35 * np.clip((np.abs(t) - 0.66) / 0.34, 0, 1) ** 1.7
    crest = 12.36 + 0.95 * np.clip((np.abs(t) - 0.60) / 0.40, 0, 1) ** 1.9
    xs = 3.42 * np.sign(t) * np.abs(t) ** 0.93
    rows = np.stack([np.c_[xs, np.full(61, Y - 1.35), foot], np.c_[xs * 0.995, np.full(61, Y - 1.38), foot + 0.10], np.c_[xs * 0.97, np.full(61, Y - 1.05), foot * 0.55 + crest * 0.45], np.c_[xs * 0.95, np.full(61, Y - 0.9), crest]])
    g.grid(rows[:2], "halls.bright_gold")
    g.grid(rows[1:], "halls.roof7")
    for q in np.linspace(-2.3, 2.3, 17):
        boss(g, (q, Y - 1.28, 11.94), 0.075, "halls.old_gold", 0.10, segs=10)
    disc(g, (0, Y - 1.0, 12.88), [(0.50, 0, "halls.old_gold"), (0.50, 0.10, "halls.old_gold"), (0.43, 0.12, "halls.roof7"), (0.33, 0.06, "halls.old_gold"), (0.20, 0.11, "halls.roof7"), (0.14, 0.09, "halls.bright_gold"), (0.0, 0.18, "")])
    # left disc: three red rings, ivory glyphs, toothed rim
    L, y = (-7.03, Y - 0.05, 4.0), Y - 0.22
    disc(g, L, [(1.55, 0.0, "halls.rim_grey"), (1.55, 0.16, "halls.rim_grey"), (1.50, 0.18, "halls.rim_dark"), (1.25, 0.18, "halls.ivory"), (1.22, 0.19, "halls.disc_red"), (0.98, 0.17, "halls.ivory"), (0.95, 0.18, "halls.rim_dark"), (0.81, 0.17, "halls.ivory"), (0.785, 0.18, "halls.disc_red"), (0, 0.17, "")])
    at = lambda r, deg: (L[0] + r * math.sin(math.radians(deg)), L[2] + r * math.cos(math.radians(deg)))
    for i in range(28):
        a = i * 360 / 28 + 4
        (x0, z0), (x1, z1) = at(1.27, a), at(1.53, a)
        beam(g, (x0, y, z0), (x1, y, z1), 0.11 if i % 2 else 0.07, 0.04, "halls.rim_light", None, 0.01, up=(0, -1, 0))
    for a in (0, 35, 62, 92, 128, 180, 215, 262, 318, 340):
        (x0, z0), (x1, z1) = at(0.99, a), at(1.23, a)
        beam(g, (x0, y, z0), (x1, y, z1), 0.045, 0.04, "halls.ivory", None, 0.01, up=(0, -1, 0))
    for i, a in enumerate((2, 38, 72, 104, 130, 158, 180, 206, 232, 262, 290, 320, 340)):
        for r, k in ((0.62, 0.075), (0.88, 0.05)):
            x, z = at(r + 0.03 * math.sin(i * 2.3), a + (0 if k > 0.06 else 14))
            boss(g, (x, y, z), k * (0.8 + 0.4 * math.sin(i * 1.7) ** 2), "halls.ivory", 0.05, segs=7)
    for z, r in ((0.14, 0.075), (0.02, 0.055), (-0.14, 0.07), (0.05, 0.05), (-0.62, 0.075)):
        boss(g, (L[0], y, L[2] + z), r, "halls.ivory", 0.06, segs=10)
    # right disc: five dragons in a ring, traced as swelling strokes
    R = (7.03, Y - 0.05, 4.0)
    disc(g, R, [(1.55, 0.0, "halls.rim_grey"), (1.55, 0.18, "halls.rim_grey"), (1.37, 0.18, "halls.rim_dark"), (1.36, 0.12, "halls.disc_red"), (0, 0.12, "")])
    for rows in ([(335, 1565, 30), (370, 1530, 48), (410, 1505, 48), (440, 1522, 36), (425, 1570, 26), (415, 1594, 12)], [(350, 1520, 10), (380, 1500, 26), (425, 1490, 16)], [(275, 1548, 14), (262, 1600, 28), (288, 1650, 28), (324, 1668, 10)],
                 [(290, 1560, 10), (304, 1578, 12), (276, 1586, 14)], [(228, 1688, 26), (262, 1716, 58), (300, 1702, 26)], [(270, 1720, 24), (262, 1748, 30), (292, 1758, 14)], [(312, 1788, 18), (370, 1780, 48), (408, 1822, 40), (442, 1800, 30), (432, 1750, 30), (402, 1730, 14)],
                 [(478, 1582, 16), (516, 1600, 34), (552, 1650, 62), (566, 1702, 64), (532, 1762, 44), (472, 1830, 8)], [(552, 1572, 24), (546, 1610, 42), (520, 1590, 14)], [(562, 1745, 40), (540, 1800, 22), (522, 1818, 6)], [(450, 1625, 10), (482, 1646, 32), (482, 1694, 20)],
                 [(334, 1722, 22), (366, 1712, 10)], [(384, 1652, 20), (412, 1652, 32), (442, 1652, 20)], [(462, 1550, 6), (474, 1534, 12)]):
        q = np.array(rows, float)
        p = bezier(np.c_[R[0] + (q[:, 0] - 413) * 0.00674, np.full(len(q), Y - 0.19), R[2] - (q[:, 1] - 1662) * 0.00674], 5)
        w = np.interp(np.linspace(0, 1, len(p)), np.linspace(0, 1, len(q)), q[:, 2] * 0.0068)
        sweep(g, p, np.maximum(w, 0.02), np.maximum(w, 0.02) * 0.9, "halls.dragon7", 8, up=(0, 1, 0))
    disc(g, (0, Y - 0.10, 4.37), [(0.715, 0.0, "halls.ivory"), (0.71, 0.07, "halls.black_sun"), (0.66, 0.09, "halls.black_sun"), (0, 0.11, "")], segs=96)


def brazier(g, y, z):
    """Black carved chest on lion feet with gilt scrolls; the coals are level with its rim."""
    for w, d, z0, z1, m in ((1.30, 0.72, 0.00, 0.13, "halls.black_iron"), (1.10, 0.58, 0.10, 0.62, "halls.black_iron"), (1.16, 0.62, 0.60, 0.72, "halls.black_iron"), (1.12, 0.60, 0.70, 0.90, "halls.red_deep"), (1.30, 0.74, 0.88, 1.02, "halls.black_iron")):
        block(g, (-w, y - d, z + z0), (w, y + d, z + z1), m, "halls.brazier_edge", 0.03)
    for s in (-1, 1):
        a = np.linspace(0, 1, 26)
        for x, r0, h in ((1.18, 0.20, 0.36), (1.22, 0.13, 0.72)):
            th = 1.5 + 6.5 * a
            r = r0 * (1 - 0.8 * a)
            sweep(g, np.c_[s * (x + r * np.cos(th)), np.full(26, y - 0.70), z + h + r * np.sin(th)], 0.06 * (1.1 - 0.7 * a), 0.05, "halls.old_gold", 7, up=(0, 1, 0))
        for x in (0.42, 0.62, 0.20):
            boss(g, (s * x, y - 0.60, z + 0.34 + 0.12 * math.sin(x * 9)), 0.07, "halls.old_gold", 0.06, segs=9)
    boss(g, (0, y - 0.60, z + 0.40), 0.12, "halls.old_gold", 0.08, segs=12)


def throne(draft=False, view=None):
    night()
    A = Matrix.Translation((0, 0, 1.6)) @ Matrix.Scale(K7, 4) @ Matrix.Translation((0, 0, -1.6))
    M = A @ Matrix.Diagonal((-1, 1, 1, 1))
    sides = {}
    for g, k in zip(throne_side(), ("red", "wall", "slab")):
        o = put(g, f"throne {k}")
        o.matrix_world = A
        sides[k] = [o, object_from(o.data, f"throne {k} right", xf=M)]
    # ceiling: six coffers across, deep reveals in shadow
    c = Geo()
    for i in range(-3, 4):
        block(c, (2.45 * i - 0.15, -4, 16.0), (2.45 * i + 0.15, 43.8, 16.62), "halls.bar_y", None, 0.02)
    y = 19.3 - 2.45 * 9
    while y < 43.8:
        block(c, (-7.35, y - 0.15, 16.015), (7.35, y + 0.15, 16.60), "halls.bar_x", None, 0.02)
        y += 2.45
    c.box((-7.5, -4, 16.55), (7.5, 43.8, 16.75), "halls.coffer7")
    for s in (-1, 1):
        c.box((s * 7.40, -4, 16.0), (s * 9.8, 43.8, 16.3), "halls.night")
    ceiling = put(c, "throne ceiling")
    ceiling.matrix_world = A
    # pierced screen: three panels cut from the traced openings
    side, centre = fret("p7_side_left"), fret("p7_centre_left_half")
    bead = [np.c_[1.25 - q[:, 0], q[:, 1]][::-1] for k, q in plan.FRETWORK[next(k for k in plan.FRETWORK if k.startswith("p7_side"))].items() if k.startswith("bead") for q in [closed(q)]]
    frets = []
    for s in (1, -1):
        loops = [q * (5.60 * s, 5.60) for q in side + bead]
        frets.append(plate("throne screen side", loops, 0.22, "halls.black_iron", "halls.fret_gold", A @ Matrix.Translation((-9.02 * s, 29.6, 15.92)), 0.03))
    w = 6.86
    border = np.array([(-0.5, 0), (0.5, 0), (0.5, -0.565), (-0.5, -0.565)])
    frets.append(plate("throne screen centre", [q * w for q in [border] + mirrored(centre)], 0.30, "halls.black_iron", "halls.fret_gold", A @ Matrix.Translation((0, 29.55, 15.92)), 0.03))
    e = Geo()
    block(e, (-3.46, 29.34, 12.0), (3.46, 29.76, 12.09), "halls.bright_gold", None, 0.02)
    for s in (-1, 1):
        block(e, (s * 9.04, 29.42, 9.90), (s * 7.05, 29.78, 9.99), "halls.bright_gold", None, 0.02)
    block(e, (-9.1, 29.3, 15.9), (9.1, 29.9, 16.05), "halls.black_iron")
    o = put(e, "throne screen rims")
    o.matrix_world = A
    frets.append(o)
    # altar wall
    g, dark = Geo(), Geo()
    altar(g, dark)
    wall = put(g, "throne altar")
    wall.matrix_world = A
    put(dark, "throne end").matrix_world = A
    art = quad("throne picture", [(-2.94, 43.60, 1.48), (2.94, 43.60, 1.48), (2.94, 43.60, 6.28), (-2.94, 43.60, 6.28)], picture("halls.sunrise", painted("sunrise", _sunrise), 1.0, power=0.70))
    art.matrix_world = A
    # floor, carpet, steps
    f = Geo()
    for x0 in np.arange(-10.5, 10.4, 3.0):
        for y0 in np.arange(-6.0, 36.0, 3.0):
            block(f, (x0 + 0.012, y0 + 0.012, -0.05), (x0 + 2.988, y0 + 2.988, 0.0), "halls.tiles", None, 0.008)
    f.box((-10.5, -6, -0.10), (10.5, 40, -0.03), "void")
    put(f, "throne floor")
    s = Geo()
    for i in range(5):
        block(s, (-2.75, 35.55 + 0.34 * i, 0.18 * i - 0.01), (2.75, 37.6, 0.18 * (i + 1)), "halls.step7", "halls.step7_edge", 0.015)
    for k in (-1, 1):
        extrude(s, [(35.35, 0.0), (37.35, 0.0), (37.35, 1.02), (37.1, 1.02), (35.35, 0.20)], 0.34, "halls.step7", Matrix.Translation((k * 2.93, 0, 0)) @ Matrix.Rotation(math.pi / 2, 4, "Z"), 0.02)
    block(s, (-9.4, 37.2, 0.0), (9.4, 40.2, 0.90), "halls.step7", "halls.step7_edge", 0.02)
    brazier(s, 38.55, 0.90)
    steps = put(s, "throne steps")
    p = Geo()
    block(p, (-1.95, -2.0, 0.0), (1.95, 35.3, 0.012), "halls.carpet7")
    z = 0.0135
    for k in (-1, 1):
        strip(p, [(k * 1.87, -2.0), (k * 1.87, 35.3)], 0.16, z, "halls.border", 0.05, 3)
    strip(p, [(-1.9, 35.22), (1.9, 35.22)], 0.16, z, "halls.border", 0.05, 5)
    for n in range(-1, 3):
        o = 12.1 * n
        q = lambda x, y: ((x, y + o), (-x, y + o))
        D0, E0, A1, B, C, D1, E1 = q(1.84, 4.6), (0, 4.66 + o), q(0.95, 6.05), q(1.86, 7.5), q(0.92, 8.8), q(1.84, 10.35), (0, 10.35 + o)
        F, G, H, I, J, Kc = q(0.88, 12.1), q(1.84, 13.8), (0, 13.5 + o), q(0.85, 15.0), q(1.84, 16.6), (0, 16.5 + o)
        lines = [(A1[0], A1[1]), (C[0], C[1]), (D1[0], E1), (E1, D1[1]), (J[0], Kc), (Kc, J[1])]
        for k in (0, 1):
            lines += [(D0[k], A1[k]), (E0, A1[k]), (A1[k], B[k]), (A1[k], C[k]), (B[k], C[k]), (C[k], D1[k]), (C[k], E1),
                      (D1[k], F[k]), (E1, F[k]), (F[k], G[k]), (F[k], I[k]), (G[k], I[k]), (F[k], H), (H, I[k]), (I[k], J[k]), (I[k], Kc)]
        for k, (a, b) in enumerate(lines):
            if min(a[1], b[1]) > -2 and max(a[1], b[1]) < 35.2:
                strip(p, [a, b], 0.09, z + 0.0003 * (1 + k % 5), "halls.border", 0.06, k)
    carpet = put(p, "throne carpet")
    # fire and smoke
    b = quad("throne fire", [(-1.3, 38.2, 1.90), (1.3, 38.2, 1.90), (1.3, 38.2, 4.05), (-1.3, 38.2, 4.05)], picture("halls.blaze", painted("blaze", _blaze), 1.0, True, 1.05))
    air(b)
    t = np.linspace(0, 1, 40)
    for k, (x0, w0, ph) in enumerate(((-0.45, 0.42, 0.0), (0.15, 0.55, 1.4), (0.55, 0.32, 2.3))):
        ribbon(f"throne smoke {k}", np.c_[x0 + 0.22 * np.sin(t * 6 + ph) * (0.3 + t), np.full(40, 38.0 - 0.1 * k), 3.4 + 7.4 * t], w0 * (0.8 + 0.4 * np.sin(t * 9 + ph)), "halls.haze7", dense=0.20)
    # candles
    n = np.arange(17)
    pts = [(sx * 2.95, 5.36 + 1.76 * i) for i in n for sx in (-1, 1)]
    stands = candles("throne candle", pts, "lyre", "halls.stand_pale", 1.0, 0.18)
    # the world outside
    px = np.array([(0, 1300), (2304, 1300), (2304, 150), (0, 150)], float)
    back = air(quad("throne outside", [L7.at(u, v, 300.0) for u, v in px], picture("halls.outside7", painted("outside7", _outside7), 1.0)))
    back.visible_diffuse = False
    # light
    green, rose, warm = (0.55, 1.0, 0.86), (1.0, 0.72, 0.66), (1.0, 0.86, 0.62)
    lit("ceiling", [ceiling], 0.42, rose, (0, 0.10, 1), size=0.2)
    lit("struts", sides["red"], 0.62, rose, (0, 0.35, 1), size=0.3)
    for k, s in enumerate((-1, 1)):
        own = [sides["red"][k], sides["wall"][k]]
        lit(f"nave {k}", own, 0.62, rose, (s, 0.22, 0.05), size=0.15)
        lit(f"panes {k}", [sides["slab"][k]], 0.55, green, (s * 0.7, 0.45, 0.62), size=0.4)
        lit(f"foot {k}", [sides["red"][k]], 0.45, rose, (s * 0.25, 0.1, -1), size=0.4)
    lit("altar", [wall], 0.62, warm, (0.10, 1, -0.16), size=0.03)
    lit("altar low", [wall, steps], 0.14, warm, (0.0, 0.7, 0.7), size=0.3)
    lamp("altar glow", "POINT", 420, (1.0, 0.92, 0.66), (0, 36.7, 4.0), size=0.6, only=group("altar glow", wall), block_by=group("altar glow by", carpet), gloss=False)
    lit("carpet", [carpet], 1.15, (1.0, 0.95, 0.9), (0, 0.1, -1), size=0.3)
    lit("steps", [steps], 0.75, warm, (0.1, 0.8, -1), size=0.3)
    lit("screen", frets, 1.6, warm, (0.35, 0.75, 0.62), size=0.2, gloss=True)
    for x, e in ((0.8, 1.5), (-0.8, 0.5)):
        lit(f"stands {x}", stands, e, (1.0, 0.92, 0.78), (x, 0.75, -0.55), size=0.3, gloss=True)
    lamp("fire", "POINT", 160, (1.0, 0.50, 0.16), (0, 37.6, 3.0), size=0.5, only=group("fire", *sides["red"], steps, *stands), block_by=group("fire by", steps))


# ---- Phoenix hall (painting 5) ------------------------------------------------------------------------------------------
Y5 = 17.3             # end wall
SCREEN5 = [            # openings of the hanging bronze screen, traced in an enlargement (0.3714 px a unit, from px 1784)
    [(225, 858), (180, 870), (140, 905), (118, 960), (118, 1020), (140, 1090), (175, 1160), (200, 1212), (205, 1180), (215, 1110), (245, 1000), (254, 930), (245, 880)],
    [(100, 1135), (100, 1490), (125, 1480), (165, 1420), (188, 1340), (180, 1240), (150, 1180)],
    [(375, 838), (335, 855), (300, 900), (275, 980), (255, 1080), (235, 1180), (232, 1255), (262, 1200), (320, 1175), (380, 1185), (372, 1130), (385, 1050), (412, 960), (415, 890), (400, 850)],
    [(285, 850), (320, 780), (370, 725), (420, 710), (446, 720), (458, 770), (447, 830), (410, 790), (350, 795)],
    [(215, 835), (295, 770), (272, 820), (250, 835)],
    [(455, 675), (575, 600), (565, 690), (560, 740), (512, 800), (505, 750), (480, 695)],
    [(612, 560), (595, 610), (595, 705), (650, 690), (645, 610), (628, 570)],
    [(650, 530), (800, 425), (770, 500), (755, 570), (762, 665), (725, 665), (690, 680), (690, 610), (675, 555)],
    [(790, 608), (810, 500), (860, 410), (920, 360), (978, 340), (975, 430), (910, 440), (855, 480), (810, 560)],
    [(945, 300), (1020, 265), (995, 305)],
    [(1170, 200), (1100, 220), (1050, 290), (1030, 380), (1045, 470), (1085, 560), (1115, 645), (1137, 605), (1170, 500), (1215, 400), (1228, 300), (1215, 225)],
    [(1145, 160), (1258, 85), (1258, 210), (1215, 170)],
    [(1262, 370), (1230, 450), (1180, 580), (1155, 700), (1160, 800), (1200, 870), (1262, 895)],
    [(960, 478), (890, 490), (840, 540), (822, 630), (850, 710), (885, 780), (895, 865), (930, 810), (990, 775), (1040, 770), (1085, 800), (1080, 710), (1050, 590), (1005, 500)],
    [(565, 795), (500, 850), (440, 940), (410, 1050), (410, 1150), (445, 1260), (480, 1350), (487, 1430), (520, 1370), (560, 1330), (530, 1250), (512, 1160), (530, 1080), (580, 1020), (605, 985), (580, 900)],
    [(600, 765), (645, 735), (640, 850), (632, 935), (608, 860)],
    [(695, 730), (780, 710), (830, 750), (858, 850), (855, 960), (820, 1120), (802, 1262), (775, 1248), (795, 1180), (785, 1070), (750, 990), (700, 960), (655, 960), (680, 900), (690, 800)],
    [(650, 1025), (700, 1005), (735, 1035), (730, 1060), (690, 1055), (645, 1088)],
    [(555, 1130), (585, 1070), (615, 1045), (610, 1100), (590, 1115)],
    [(600, 1140), (560, 1160), (545, 1220), (555, 1280), (570, 1315), (608, 1280), (636, 1240), (615, 1235), (620, 1200), (636, 1180), (615, 1150)],
    [(660, 1140), (690, 1095), (725, 1090), (745, 1130), (738, 1200), (715, 1250), (670, 1245), (685, 1215), (665, 1190)],
    [(635, 1310), (605, 1335), (585, 1365), (612, 1440), (605, 1540), (575, 1600), (636, 1570), (636, 1440)],
    [(560, 1380), (525, 1430), (513, 1500), (520, 1560), (545, 1590), (562, 1520), (562, 1440)],
    [(664, 1310), (700, 1290), (738, 1290), (715, 1360), (715, 1440), (742, 1510), (700, 1540), (664, 1560)],
    [(768, 1310), (785, 1350), (792, 1410), (785, 1460), (765, 1480), (752, 1430), (754, 1360)],
    [(835, 1400), (825, 1460), (798, 1510), (905, 1455), (865, 1435)],
    [(125, 1520), (170, 1480), (205, 1420), (216, 1385), (235, 1440), (250, 1530), (250, 1640), (225, 1700), (235, 1620), (205, 1555), (165, 1525)],
    [(100, 1570), (145, 1580), (175, 1620), (182, 1690), (150, 1760), (102, 1805)],
    [(290, 1455), (330, 1460), (370, 1510), (390, 1590), (385, 1650), (350, 1700), (255, 1740), (290, 1650), (302, 1560)],
    [(330, 1215), (280, 1235), (250, 1290), (252, 1360), (285, 1415), (350, 1420), (400, 1450), (430, 1520), (432, 1595), (445, 1560), (455, 1480), (440, 1370), (400, 1270), (365, 1225)],
    [(490, 1565), (470, 1620), (412, 1672), (518, 1618)],
    [(1030, 825), (970, 840), (905, 940), (870, 1060), (835, 1180), (835, 1270), (870, 1350), (910, 1395), (880, 1330), (880, 1220), (920, 1120), (990, 1050), (1055, 1020), (1070, 930), (1060, 850)],
    [(1035, 1078), (980, 1110), (925, 1190), (910, 1270), (930, 1345), (970, 1385), (1020, 1395), (1080, 1375), (1040, 1310), (1025, 1210)],
    [(1125, 870), (1140, 950), (1115, 1040), (1070, 1130), (1060, 1200), (1085, 1290), (1130, 1335), (1185, 1330), (1135, 1260), (1115, 1160), (1135, 1060), (1180, 980), (1215, 940), (1160, 920)],
    [(1262, 985), (1205, 1040), (1170, 1120), (1165, 1190), (1190, 1250), (1262, 1298)]]


def _firewall():
    """End wall of the phoenix hall in pixels of the painting (z = -py): the fire murals and the flames round the halo."""
    c = Canvas((640, -1262), (1700, -400), 1.7, (0.085, 0.060, 0.052))
    h, w = c.alpha.shape
    x, y = np.meshgrid(np.arange(w) / c.k + c.lo[0], np.arange(h) / c.k + c.lo[1])
    q = fbm(x * 0.012, y * 0.007, 5, 2)
    c.rgb += (smooth(-930, -1240, y + 60 * q) * 0.8)[..., None] * ((0.42, 0.125, 0.085) - c.rgb)
    c.rgb *= (1 + 0.22 * q)[..., None]
    rng = np.random.default_rng(3)
    def lick(rows, crop, dark, mid, light, z):
        ox, oy, s = crop
        p = np.array(rows, float)
        p = np.c_[ox + p[:, 0] * s, -(oy + p[:, 1] * s), p[:, 2] * s]
        c.stroke(p, dark, grow=1.20, strength=0.75, soft=0.8)
        c.stroke(p, mid, light, z)
        for k in range(14):                                     # streaks that run with the flame
            a_, b_ = sorted(rng.uniform(-0.15, 1.1, 2))
            if b_ - a_ < 0.3:
                continue
            t = np.clip(np.linspace(a_, b_, 7), 0, 1)
            m = bezier(p, 8)
            q_ = np.stack([np.interp(t, np.linspace(0, 1, len(m)), m[:, i]) for i in range(3)], 1)
            grow = rng.uniform(0.07, 0.22)
            q_[:, 2] *= grow * np.sin(np.linspace(0.12, 0.97, 7) * math.pi)
            tone = (dark, dark, light, tuple(0.5 * u + 0.5 * v for u, v in zip(mid, dark)), tuple(min(v * 1.12, 1) for v in light))[int(rng.integers(5))]
            c.stroke(q_, tone, strength=rng.uniform(0.5, 0.95), soft=0.7, shift=rng.uniform(-0.8, 0.8) / grow)
    a, b, e = (680, 760, 0.28), (1260, 760, 0.30), (740, 400, 0.4667)
    # flames bordering the halo, tips outwards
    ember = ((0.20, 0.060, 0.050), (0.45, 0.115, 0.075), (0.60, 0.195, 0.125), (-1000, -500))
    halo = [[(830, 250, 60), (830, 150, 34), (832, 110, 20), (820, 70, 1)], [(890, 260, 60), (870, 180, 28), (870, 118, 1)], [(950, 290, 60), (905, 210, 30), (915, 142, 1)], [(1050, 330, 70), (1005, 250, 40), (980, 200, 20), (985, 150, 1)],
            [(1070, 330, 50), (1055, 235, 38), (1022, 165, 20), (1025, 95, 1)], [(1120, 500, 80), (1160, 400, 44), (1152, 310, 26), (1185, 240, 1)], [(1110, 470, 50), (1098, 380, 26), (1130, 280, 1)], [(1130, 620, 70), (1200, 570, 32), (1230, 500, 1)],
            [(1180, 720, 80), (1248, 645, 50), (1250, 580, 26), (1288, 505, 1)], [(1230, 800, 80), (1290, 710, 40), (1312, 620, 1)], [(1270, 890, 80), (1330, 805, 46), (1352, 745, 24), (1335, 685, 1)], [(1300, 830, 40), (1362, 790, 26), (1388, 728, 1)],
            [(1280, 1000, 60), (1345, 925, 32), (1355, 850, 1)], [(640, 260, 50), (610, 190, 30), (605, 160, 16), (630, 110, 1)], [(700, 240, 40), (740, 150, 20), (790, 60, 1)], [(400, 620, 80), (330, 540, 50), (308, 450, 30), (350, 335, 1)], [(350, 680, 70), (292, 570, 32), (275, 482, 1)],
            [(260, 720, 80), (265, 620, 34), (262, 500, 1)], [(230, 780, 80), (155, 690, 50), (185, 600, 30), (168, 514, 1)], [(200, 850, 70), (132, 750, 32), (120, 645, 1)], [(200, 870, 60), (95, 850, 34), (48, 810, 20), (58, 745, 1)], [(200, 1010, 70), (140, 965, 40), (128, 925, 20), (94, 905, 1)],
            [(210, 900, 50), (190, 840, 40), (165, 870, 20), (150, 830, 1)]]
    t = np.linspace(-0.72 * math.pi, 1.72 * math.pi, 90)
    rim = np.c_[1087 + 262 * np.cos(t - math.pi / 2 + math.pi / 2), -817 + 316 * np.sin(t)]
    keep = rim[:, 1] > -940
    c.stroke(np.c_[rim[keep], np.full(keep.sum(), 26.0)][::3], (0.33, 0.085, 0.06), soft=2)
    for a_ in np.arange(-0.12 * math.pi, 1.12 * math.pi, 0.115):
        a_ += rng.uniform(-0.03, 0.03)
        foot = np.array((1087 + 262 * math.cos(a_), -817 + 314 * math.sin(a_)))
        out, tall = np.array((math.cos(a_), 0.7 * math.sin(a_) + 0.35)), rng.uniform(34, 82)
        out /= np.linalg.norm(out)
        side = np.array((-out[1], out[0])) * (1 if rng.random() < 0.5 else -1)
        q = np.array([foot - 14 * out, foot + 0.35 * tall * out + 0.13 * tall * side, foot + 0.68 * tall * out + (0, 0.10 * tall) - 0.05 * tall * side, foot + 0.8 * tall * out + (0, 0.32 * tall) + 0.10 * tall * side])
        c.stroke(np.c_[q, tall * np.array((0.62, 0.40, 0.20, 0.02))], (0.26, 0.070, 0.055), (0.42, 0.115, 0.080), (-1000, -520), soft=0.8)
    for r in halo:
        lick(r, e, *ember)
    fire = ((0.27, 0.055, 0.042), (0.72, 0.165, 0.100), (0.68, 0.26, 0.19), (-1190, -860))
    glow = lambda px0, px1, top: c.fill([(px0, -1262), (px1, -1262), (px1 - 14, top - 40), (px1 - 50, top), ((px0 + px1) / 2, top - 14), (px0 + 26, top + 6), (px0, top - 30)], (0.70, 0.170, 0.105), (0.40, 0.095, 0.065), (-1200, top), 0.8, 14)
    glow(684, 940, -1120)
    glow(1290, 1496, -1130)
    left = [[(160, 1010, 34), (90, 950, 50), (50, 880, 34), (35, 780, 1)], [(330, 1540, 280), (290, 1300, 270), (215, 1040, 240), (195, 820, 185), (245, 610, 125), (272, 470, 88), (240, 385, 62), (172, 320, 34), (185, 250, 18), (222, 195, 1)],
            [(235, 720, 60), (300, 545, 60), (342, 500, 30), (360, 474, 1)], [(210, 680, 60), (180, 560, 30), (156, 500, 15), (162, 440, 1)], [(250, 1010, 60), (272, 870, 40), (322, 805, 22), (312, 740, 1)],
            [(720, 1500, 230), (795, 1270, 100), (762, 1125, 62), (690, 1060, 30), (650, 1020, 14), (642, 965, 1)], [(790, 1290, 60), (822, 1170, 32), (786, 1122, 1)], [(630, 1480, 240), (640, 1230, 170), (565, 1085, 90), (518, 1020, 40), (526, 965, 1)],
            [(480, 1500, 230), (430, 1230, 210), (400, 1060, 175), (432, 925, 130), (492, 795, 90), (462, 700, 50), (416, 640, 20), (412, 568, 1)], [(370, 980, 60), (424, 855, 38), (402, 755, 28), (352, 690, 16), (345, 628, 1)], [(490, 930, 60), (542, 820, 32), (534, 780, 1)],
            [(150, 1460, 80), (60, 1290, 48), (80, 1200, 52), (150, 1125, 36), (140, 1035, 1)]]
    right = [[(300, 945, 10), (276, 870, 24), (285, 788, 1)], [(400, 1050, 50), (310, 990, 24), (250, 898, 1)], [(560, 720, 70), (612, 580, 40), (648, 525, 40), (602, 450, 20), (580, 400, 12), (595, 360, 1)], [(600, 740, 50), (650, 670, 26), (650, 605, 1)],
             [(680, 1300, 180), (720, 1080, 110), (690, 930, 60), (640, 850, 26), (625, 788, 1)], [(560, 1420, 340), (610, 1180, 330), (590, 980, 230), (470, 780, 180), (470, 680, 110), (525, 580, 84), (485, 505, 70), (440, 420, 60), (462, 330, 50), (490, 235, 22), (470, 122, 1)],
             [(480, 400, 40), (525, 270, 28), (500, 172, 1)], [(440, 930, 100), (360, 790, 70), (372, 680, 50), (425, 590, 1)], [(430, 910, 70), (350, 862, 60), (320, 800, 28), (325, 744, 1)], [(350, 1200, 170), (190, 1170, 150), (92, 1080, 110), (92, 980, 80), (170, 912, 42), (236, 816, 1)]]
    for rows, crop in ((left, a), (right, b)):
        for r in rows:
            lick(r, crop, *fire)
    dim = ((0.115, 0.055, 0.045), (0.32, 0.110, 0.075), (0.36, 0.13, 0.09), (-1240, -1000))
    for r in ([(970, 1420, 90), (965, 1190, 62), (1030, 1070, 48), (1062, 975, 30), (1002, 900, 20), (985, 820, 1)], [(1200, 1300, 90), (1190, 1100, 64), (1155, 980, 40), (1168, 905, 28), (1196, 828, 1)], [(1040, 1330, 60), (1050, 1170, 40), (1112, 1050, 1)]):
        lick(r, b, *dim)
    # hot strokes low in the fire, and the dark curls between them
    hot, warm, dark = (0.99, 0.58, 0.27), (0.93, 0.42, 0.20), (0.40, 0.085, 0.055)
    for rows, crop, tone, k in (([(420, 1490, 20), (560, 1450, 74), (602, 1330, 60), (565, 1230, 56), (480, 1160, 44), (425, 1100, 56), (400, 1010, 22), (405, 980, 1)], a, hot, 0.9), ([(330, 1120, 6), (355, 1050, 40), (350, 960, 24), (380, 900, 1)], a, warm, 0.7), ([(700, 1360, 6), (770, 1270, 26), (790, 1180, 20), (770, 1120, 1)], a, hot, 0.6),
                                ([(100, 1060, 20), (160, 1190, 50), (240, 1170, 40), (270, 1120, 1)], b, hot, 0.8), ([(100, 1080, 20), (110, 1000, 30), (140, 950, 1)], b, warm, 0.7), ([(320, 830, 20), (400, 890, 40), (470, 960, 30), (500, 1060, 1)], b, warm, 0.7), ([(560, 900, 10), (590, 1000, 30), (560, 1100, 1)], b, hot, 0.5),
                                ([(240, 1240, 10), (232, 1360, 50), (280, 1470, 40), (290, 1480, 1)], a, dark, 0.75), ([(320, 1240, 8), (320, 1350, 26), (400, 1400, 34), (480, 1330, 34), (492, 1240, 26), (440, 1180, 1)], a, dark, 0.75), ([(100, 1050, 10), (120, 900, 24), (150, 800, 16), (165, 700, 1)], a, dark, 0.6),
                                ([(140, 1000, 10), (160, 1060, 44), (210, 1090, 30), (240, 1060, 1)], b, dark, 0.8), ([(470, 1180, 6), (520, 1170, 30), (600, 1200, 26), (630, 1260, 1)], b, dark, 0.6), ([(600, 1060, 6), (640, 960, 24), (600, 860, 14), (560, 800, 1)], b, dark, 0.5), ([(400, 1060, 1), (450, 980, 26), (430, 900, 8)], b, dark, 0.6)):
        ox, oy, s = crop
        p = np.array(rows, float)
        c.stroke(np.c_[ox + p[:, 0] * s, -(oy + p[:, 1] * s), p[:, 2] * s], tone, strength=k, soft=0.8)
    # joints of the wall panels and the dark corner posts
    for px, wide in ((688, 3), (1501, 5), (1536, 3)):
        c.fill([(px, -1262), (px + wide, -1262), (px + wide, -640), (px, -640)], (0.02, 0.015, 0.013), soft=0.6)
    return c


def courses(rng, length, height, rows, wide, joint):
    """Random masonry on a rectangle: (u0, v0, u1, v1) of each stone."""
    v, out = 0.0, []
    while v < height - 0.05:
        h = min(rng.uniform(*rows), height - v)
        h = height - v if height - v - h < rows[0] * 0.5 else h
        u = -rng.uniform(0, wide[1])
        while u < length:
            w = rng.uniform(*wide)
            if min(u + w, length) - max(u, 0) > 0.06:
                out.append((max(u, 0) + joint / 2, v + joint / 2, min(u + w, length) - joint / 2, v + h - joint / 2))
            u += w
        v += h
    return out


def masonry(g, at, u, v, length, height, rows, wide, mats, seed=0, joint=0.022, deep=0.10, cut=0.014):
    """Stones on the rectangle at + u, v; they stand `deep` out of a dark bed on the side u x v, each a little proud or shy."""
    rng = np.random.default_rng(seed)
    u, v = Vector(u).normalized(), Vector(v).normalized()
    m = Matrix((u, v, u.cross(v))).transposed().to_4x4()
    m.translation = Vector(at)
    for u0, v0, u1, v1 in courses(rng, length, height, rows, wide, joint):
        block(g, (u0, v0, -deep), (u1, v1, rng.uniform(-0.006, 0.004)), mats[int(rng.integers(len(mats)))], None, cut, m)
    g.box((0, 0, -deep - 0.05), (length, height, -0.03), "halls.joint", m)


def aisle(stone, red, side):
    """Raised stone aisle of the phoenix hall: terrace, pillars with braces, tie beams and railing. side -1 left, 1 right."""
    X = lambda x: x if side < 0 else 9.18 - x                 # the right aisle mirrors the left about the nave's middle
    top, m = 0.42, ("halls.blockstone", "halls.blockstone_b")
    lo = lambda x0, x1: (min(X(x0), X(x1)), max(X(x0), X(x1)))
    def box(g, x0, x1, y0, y1, z0, z1, mat, edge=None, cut=0.02):
        a, b = lo(x0, x1)
        block(g, (a, y0, z0), (b, y1, z1), mat, edge, cut)
    a, b = lo(-5.45, -2.25)
    masonry(stone, (a, -1, top), (1, 0, 0), (0, 1, 0), b - a, 18.2, (0.36, 0.66), (0.4, 0.95), m, 3 + side)
    masonry(stone, (X(-2.25), -1.0 if side < 0 else 17.2, 0.0), (0, -side, 0), (0, 0, 1), 18.2, 0.27, (0.24, 0.27), (0.45, 0.95), m, 5 + side)
    rng = np.random.default_rng(8 + side)
    y = -1.0
    while y < 17:                                             # coping
        w = rng.uniform(0.55, 1.0)
        box(stone, -2.62, -2.21, y + 0.01, y + w - 0.012, 0.28, top + 0.012 + rng.uniform(-0.004, 0.004), m[int(rng.integers(2))], "halls.stone_edge", 0.022)
        y += w
    pillar = ("halls.pillar5", "halls.stone_edge")
    for y in (1.68, 5.65, 9.62, 13.6) if side > 0 else ():     # the right aisle has no pillars, only ties to its outer wall
        box(stone, -3.05, -1.40, y + 0.10, y + 0.42, 4.13, 4.5, "halls.blockstone_b", None, 0.02)
        box(stone, -2.90, -1.40, y + 0.08, y + 0.44, 4.05, 4.14, "halls.stone_edge", None, 0.012)
        beam(stone, (X(-2.88), y + 0.26, 4.09), (X(-3.5), y + 0.26, 3.66), 0.36, 0.10, "halls.stone_edge", None, 0.012)
    for y in (1.68, 5.65, 9.62, 13.6) if side < 0 else ():
        box(stone, -2.60, -2.23, y, y + 0.48, top, 1.55, *pillar, 0.022)
        box(stone, -2.605, -2.225, y - 0.005, y + 0.485, 1.565, 3.14, *pillar, 0.022)
        for s, y0 in ((-1, y), (1, y + 0.48)):                # corbels under the long beam
            extrude(stone, [(y0, 2.52), (y0 + s * 0.10, 2.52), (y0 + s * 0.62, 3.14), (y0, 3.14)], 0.34, pillar[0], Matrix.Translation(((X(-2.6) + X(-2.24)) / 2, 0, 0)) @ Matrix.Rotation(math.pi / 2, 4, "Z"), 0.02)
        if y < 2:
            continue                                          # over the painter's shoulder
        # tie to the red column, with its strut
        box(stone, -2.24, -1.12, y + 0.10, y + 0.42, 3.36, 4.26, "halls.joint", None, 0.02)
        box(stone, -1.80, -1.10, y + 0.08, y + 0.44, 3.27, 3.37, "halls.stone_edge", None, 0.012)
        beam(stone, (X(-2.24), y + 0.26, 2.86), (X(-1.76), y + 0.26, 3.33), 0.36, 0.10, "halls.stone_edge", None, 0.012)
        extrude(stone, [(X(-2.24), 2.92), (X(-1.80), 3.36), (X(-2.24), 3.36)], 0.24, "halls.joint", Matrix.Translation((0, y + 0.28, 0)))
        # brace on the outer wall
        box(stone, -5.45, -5.25, y + 2.6, y + 2.95, top, 2.35, "halls.blockstone_b", None, 0.02)
        beam(stone, (X(-5.35), y + 2.77, 2.30), (X(-4.55), y + 2.77, 3.10), 0.34, 0.16, "halls.blockstone_b", None, 0.015)
    for y in np.arange(-1.3, 17.0, 1.55) if side < 0 else ():
        box(stone, -2.63, -2.20, y + 0.008, y + 1.542, 3.13, 3.74, *pillar, 0.02)
    a, b = lo(-5.6, -1.35)
    stone.box((a, -2, 3.76 if side < 0 else 4.9), (b, 17.4, 3.9 if side < 0 else 5.0), "halls.joint")
    # railing on the coping
    end = 5.48 if side < 0 else 17.0
    spans = [(-1.0, 5.48), (9.95, 17.0)] if side < 0 else [(-1.0, 17.0)]
    for y0, y1 in spans:
        for z in (0.915, 0.735):
            box(red, -2.345, -2.275, y0, y1, z - 0.034, z + 0.034, "halls.rail5", "halls.edge5", 0.008)
        for y in np.arange(y1 - 0.66, y0, -0.66):
            box(red, -2.335, -2.285, y - 0.045, y + 0.045, top, 0.90, "halls.rail5", None, 0.008)
        q = y1 if side < 0 and y1 < 9 else y0
        box(red, -2.37, -2.25, q - 0.07, q + 0.07, top, 1.03, "halls.rail5", "halls.edge5", 0.012)


def dais5(g):
    """Black stepped dais with red cloth on its treads, red stair and the runner between two slanting slabs."""
    red, dark, edge = "halls.cloth5", "halls.obsidian", "halls.obsidian_edge"
    def tier(x0, x1, y0, y1, z0, z1):
        block(g, (x0, y0, z0), (x1, y1, z1 - 0.012), dark, edge, 0.014)
        g.box((x0 - 0.012, y0 - 0.004, z1 - 0.014), (x1 + 0.012, y1, z1), red)
        g.box((x0 - 0.010, y0 + 0.012, z0 + 0.004), (x0 - 0.002, y1, z1 - 0.014), "halls.side5")       # the west ends glow in the light of the mural
    tier(-0.95, 10.1, 14.4, Y5, 0.0, 0.645)
    tier(1.04, 7.72, 12.15, 14.4, 0.0, 0.345)
    tier(1.10, 7.66, 12.62, 14.45, 0.33, 0.665)
    for i in range(7):
        y = 12.10 + 0.076 * i
        block(g, (2.88 + 0.004 * i, y, 0.094 * i), (5.82, 12.75, 0.094 * (i + 1)), "halls.stair_red", "halls.stair_line", 0.010)
    tier(1.47, 7.10, 13.90, Y5 - 0.6, 0.64, 1.03)
    tier(1.90, 6.66, 14.20, Y5 - 0.8, 1.0, 1.47)
    tier(2.23, 6.22, 14.50, Y5 - 1.0, 1.45, 1.90)
    block(g, (2.67, 14.78, 1.88), (5.50, 16.6, 2.44), dark, edge, 0.02)
    for x0, x1, low in ((3.76, 3.68, 1), (3.69, 3.66, 0), (5.09, 4.95, 1), (4.80, 4.76, 0)):       # slabs, in two leaning lengths a side
        a, b = ((x0, 13.60, 0.68), (x1, 14.00, 1.51)) if low else ((x0, 14.02, 1.44), (x1, 14.36, 2.00))
        beam(g, a, b, 0.21, 0.10, dark, edge, 0.018, up=(0, -1, 0.4))
    block(g, (3.80, 13.70, 0.66), (4.98, 14.2, 1.40), "halls.runner5", red, 0.02)
    block(g, (3.74, 14.12, 1.38), (4.70, 14.6, 1.93), "halls.runner5", red, 0.02)


def pit5(g, coal):
    """Skewed fire pit with a slate rim, embers and coals, and the four stepped blocks."""
    rim = np.array([(2.52, 6.62), (4.72, 6.80), (5.08, 8.62), (2.84, 8.24)])
    inner = offset_poly(rim, 0.26)
    stone, edge = "halls.slate5", "halls.obsidian_edge"
    for i in range(4):
        j = (i + 1) % 4
        q = [rim[i], rim[j], inner[j], inner[i]]
        g.prism(q, 0.0, 0.17, "halls.obsidian", True, stone)
        a, b = rim[i], rim[j]
        g.tube([(*a, 0.17), (*b, 0.17)], 0.008, edge, 5)
        a, b = inner[i], inner[j]
        g.tube([(*a, 0.17), (*b, 0.17)], 0.007, edge, 5)
        g.add([(*inner[i], 0.168), (*inner[j], 0.168), (*inner[j], 0.02), (*inner[i], 0.02)], [(0, 1, 2, 3)], "halls.pitwall")
    g.prism(offset_poly(rim, 0.2), 0.0, 0.09, "halls.embers")
    for cx, cy, yaw in ((2.74, 6.28, 0.02), (5.03, 6.86, -0.02), (2.62, 8.46, 0.03), (5.36, 9.16, 0.0)):
        for i, w in enumerate((0.76, 0.60, 0.44)):
            m = Matrix.Translation((cx, cy, 0)) @ Matrix.Rotation(yaw, 4, "Z")
            block(g, (-w / 2, -w / 2, 0.12 * i - (0.002 if i else 0)), (w / 2, w / 2, 0.12 * (i + 1)), "halls.obsidian", edge, 0.010, m)
            t = w / 2 - 0.012
            g.box((-t, -t, 0.12 * (i + 1) - 0.004), (t, t, 0.12 * (i + 1) + 0.0015), "halls.slate5", m)
    rng = np.random.default_rng(6)
    n = 95
    p = np.c_[rng.normal(3.86, 0.30, n), rng.normal(7.62, 0.17, n), rng.uniform(0.09, 0.15, n)]
    lump = Geo()
    a = np.linspace(0, TAU, 9)
    rows = [np.c_[r * np.cos(a) * (1 + 0.25 * np.sin(a * 3 + z * 40)), r * np.sin(a), np.full(9, z)] for r, z in ((0.001, -0.03), (0.034, -0.018), (0.045, 0.0), (0.030, 0.022), (0.001, 0.03))]
    lump.grid(np.stack(rows)[:, ::-1], "halls.coal", False)
    coal.append(scatter("coals", lump.mesh("halls.lump"), p, rng.uniform(0, 6, n), rng.uniform(0.5, 1.25, n), tilt=rng.uniform(-0.6, 0.6, n), coll=COLL))


WEB5 = dict(             # spider's web of the carpet, traced in a top view of the painting (110 px a metre, x from -1, y down from 13)
    rays=[(15, [(555, 660), (553, 722), (545, 862), (540, 1046), (538, 1600)]), (8, [(485, 700), (425, 822), (380, 900), (330, 990), (298, 1046), (30, 1560)]), (16, [(400, 712), (312, 772), (235, 830), (145, 902), (44, 989)]),
          (12, [(420, 613), (270, 638), (187, 648), (52, 660)]), (17, [(420, 550), (325, 495), (245, 433), (155, 385), (52, 306)]), (18, [(410, 362), (378, 305), (335, 220), (268, 105)]), (16, [(576, 390), (583, 328), (592, 232), (612, 52)]),
          (15, [(740, 450), (800, 405), (868, 350), (972, 262), (1125, 150)]), (16, [(800, 524), (880, 492), (1008, 465), (1125, 435)]), (17, [(740, 650), (815, 668), (900, 695), (1128, 765)]), (20, [(640, 705), (690, 790), (725, 855), (766, 960), (990, 1560)])],
    rings=[[(312, 772), (375, 785), (425, 822)], [(235, 830), (320, 855), (380, 900)], [(145, 902), (245, 930), (330, 990)], [(46, 1015), (150, 1090), (230, 1180)], [(470, 740), (510, 725), (553, 720)], [(425, 822), (480, 797), (550, 788)], [(380, 900), (450, 875), (545, 862)],
           [(330, 990), (430, 962), (540, 948)], [(225, 1190), (380, 1120), (540, 1100)], [(553, 720), (595, 692), (640, 680)], [(550, 788), (595, 755), (650, 738)], [(550, 862), (610, 815), (690, 785)], [(545, 945), (620, 890), (725, 852)], [(540, 1100), (650, 1030), (775, 985)],
           [(690, 785), (745, 725), (815, 668)], [(725, 852), (800, 770), (900, 698)], [(775, 985), (880, 850), (1040, 740)], [(765, 655), (790, 590), (815, 520)], [(820, 660), (835, 580), (875, 498)], [(900, 700), (935, 590), (1000, 470)], [(798, 525), (788, 460), (800, 405)], [(885, 490), (860, 430), (868, 350)],
           [(1008, 465), (975, 380), (972, 262)], [(800, 405), (740, 340), (583, 328)], [(868, 350), (760, 262), (592, 232)], [(972, 262), (880, 182), (760, 152), (650, 148), (602, 120)], [(602, 120), (500, 180), (335, 220)], [(592, 236), (480, 272), (378, 305)], [(583, 330), (500, 354), (405, 350)],
           [(268, 108), (170, 220), (60, 305)], [(335, 220), (265, 310), (155, 385)], [(378, 305), (330, 370), (245, 433)], [(405, 355), (380, 440), (325, 495)], [(155, 385), (130, 520), (72, 657)], [(245, 433), (225, 560), (187, 648)], [(325, 495), (300, 570), (270, 638)], [(392, 530), (375, 590), (350, 625)],
           [(72, 657), (125, 770), (145, 902)], [(187, 648), (220, 730), (235, 830)], [(270, 638), (305, 700), (312, 772)], [(350, 625), (372, 670), (385, 715)]])


def web5(g):
    """The painted web, laid down as traced."""
    at = lambda q: np.array(q, float) * (1 / 110, -1 / 110) + (-1, 13)
    for i, (w, q) in enumerate(WEB5["rays"]):
        strip(g, at(q), w / 110, 0.0145, "halls.web", 0.14, i)
    for i, q in enumerate(WEB5["rings"]):
        strip(g, bezier(at(q), 14), 0.078, 0.0149 + 0.0002 * (i % 3), "halls.web", 0.20, 20 + i)


def beamlight(name, a, b, wide0, wide1, k):
    """Card of light in the air facing the eye, from window point a to b."""
    a, b = np.array(a, float), np.array(b, float)
    n = 24
    t = np.linspace(0, 1, n)[:, None]
    return ribbon(name, a + (b - a) * t, wide0 + (wide1 - wide0) * t[:, 0], "halls.shaft", k=k)


def phoenix(draft=False, view=None):
    night()
    stone, red, roof, dais, pit = Geo(), Geo(), Geo(), Geo(), Geo()
    # columns and long beams with the clerestory; both sides
    R = lambda s, x: x if s < 0 else 9.18 - x                 # nave faces at x -1.0 and 10.18
    panes = Geo()
    for s in (-1, 1):
        def box(g, x0, x1, y0, y1, z0, z1, mat, edge=None, cut=0.02):
            a, b = sorted((R(s, x0), R(s, x1)))
            block(g, (a, y0, z0), (b, y1, z1), mat, edge, cut)
        first = 7.70 if s < 0 else 10.13
        low = 4.23 if s < 0 else 4.58
        ys = [first + 3.6 * i for i in range(-3, 3) if first + 3.6 * i < 17 and (s > 0 or i >= 0)]     # the left one nearer the eye is left out, as painted
        for y in ys:
            box(red, -1.42, -1.0, y, y + 0.60, 0.0, low + 0.1, "halls.post5", "halls.edge5", 0.018)
            if s > 0:
                box(red, -1.42, -0.985, y + 0.10, y + 0.50, low, 6.9, "halls.post5", None, 0.018)
        box(red, -1.44, -1.02, -2, Y5, low, 5.55, "halls.beam5", "halls.edge5", 0.016)
        box(red, -1.40, -1.0, -2, Y5, 5.50, 5.62, "halls.sill5", "halls.jamb", 0.014)
        box(red, -1.40, -1.0, -2, Y5, 6.50, 8.0, "halls.umber_y")
        for y in np.arange(-2, Y5, 0.36):
            if s < 0 or all(not (q - 0.05 < y < q + 0.60) for q in ys):
                box(red, -1.05, -1.022 if s < 0 else -0.99, y, y + 0.075, 5.60, 6.52, "halls.slat5", None, 0.006)
        a, b = sorted((R(s, -1.035), R(s, -1.06)))
        panes.box((a, -2, 5.6), (b, Y5, 6.52), "halls.pane5")
        aisle(stone, red, s)
    window = air(put(panes, "phoenix panes"))
    # stair up to the left aisle
    for i in range(5):
        for y0, w in zip((5.92, 6.75, 7.45, 8.35), (0.83, 0.70, 0.90, 0.85)):
            block(stone, (-2.3, y0 + 0.006, 0.0), (-2.24 + 0.105 * (i + 1), y0 + w - 0.006, 0.42 - 0.075 * i - 0.004), "halls.blockstone" if (i + int(y0)) % 2 else "halls.blockstone_b", "halls.stone_edge", 0.012)
    for y0 in (5.70, 9.22):
        extrude(stone, [(-2.32, 0.0), (-1.50, 0.0), (-1.50, 0.10), (-2.21, 0.50), (-2.32, 0.50)], 0.19, "halls.blockstone", Matrix.Translation((0, y0 + 0.1, 0)), 0.016)
    masonry(stone, (-2.35, -1, 0), (1, 0, 0), (0, 1, 0), 1.62, 18.3, (0.30, 0.62), (0.32, 0.85), ("halls.flag5", "halls.flag5_b"), 1, 0.028)
    masonry(stone, (9.98, -1, 0), (1, 0, 0), (0, 1, 0), 1.62, 18.3, (0.30, 0.62), (0.32, 0.85), ("halls.flag5", "halls.flag5_b"), 2, 0.028)
    # outer walls: blocks on the left, dark boards on the right
    masonry(stone, (-5.45, -1.0, 0.42), (0, 1, 0), (0, 0, 1), 18.3, 3.4, (0.44, 0.52), (0.6, 1.0), ("halls.blockstone", "halls.blockstone_b"), 12)
    stone.box((14.60, -1, 0.4), (14.7, Y5, 3.9), "halls.board5")
    for y in np.arange(-0.6, Y5, 1.9):
        block(stone, (14.53, y, 0.4), (14.61, y + 0.12, 3.8), "halls.joint")
    for z in (0.42, 2.9, 3.3):
        block(stone, (14.52, -1, z), (14.62, Y5, z + 0.10), "halls.joint")
    # ceiling: flat lattice between the main beams, sloping lattice to the walls
    xs, h = [1.36, 2.92, 4.48, 6.04, 7.70], 8.86
    cross = [12.5 - 1.22 * i for i in range(1, 13)] + [13.7, 14.9, 16.1]
    for i, x in enumerate(xs):
        wide = 0.34 if i in (0, 4) else 0.24
        block(roof, (x - wide / 2, -2.5, h - (0.04 if wide > 0.3 else 0)), (x + wide / 2, 12.6, h + 0.5), "halls.umber_y", "halls.umber_edge", 0.02)
    for y in cross[:12]:
        block(roof, (xs[0], y - 0.11, h + 0.015), (xs[-1], y + 0.11, h + 0.45), "halls.umber_x", "halls.umber_edge", 0.02)
    roof.box((xs[0], -2.6, h + 0.42), (xs[-1], 12.6, h + 0.55), "halls.coffer5")
    block(roof, (xs[0], 12.38, h - 0.10), (xs[-1], 12.62, h + 0.18), "halls.red_x5", "halls.edge5", 0.02)
    roof.box((xs[0] - 0.2, 12.55, 11.75), (xs[-1] + 0.2, Y5 + 0.2, 11.9), "halls.night")       # behind the tie the roof is open and dark
    for x in (xs[0] + 0.1, xs[-1] - 0.1):
        roof.box((x - 0.05, 12.45, h), (x + 0.05, Y5 + 0.2, 11.9), "halls.night")
    roof.box((xs[0], 12.45, h + 0.1), (xs[-1], 12.55, 11.9), "halls.night")
    for s in (-1, 1):
        S = lambda x: x if s > 0 else 9.06 - x                # slopes mirror about the middle of the lattice
        near, far = lambda y: 7.70 - max(0, y - 12.5) * 0.25, 10.25
        z0, z1 = h - 0.02, 7.42
        for f in np.linspace(0.0, 1.0, 4)[1:]:
            for ya, yb in ((-2.5, 12.5), (12.5, Y5)):
                p, q = (Vector((S(near(y) + (far - near(y)) * f), y, z0 + (z1 - z0) * f)) for y in (ya, yb))
                beam(roof, p, q, 0.20, 0.34, "halls.umber_y", "halls.umber_edge", 0.02)
        p, q = Vector((S(7.70), 12.5, h - 0.02)), Vector((S(near(Y5)), Y5, h - 0.14))
        beam(roof, p, q, 0.30, 0.40, "halls.red_y5", "halls.edge5", 0.02)
        for y in cross:
            beam(roof, (S(near(y)), y, z0 + 0.03), (S(far), y, z1 + 0.03), 0.18, 0.32, "halls.umber_x", "halls.umber_edge", 0.02)
        lift = 0.36
        v = [(S(near(-2.5)), -2.5, z0 + lift), (S(near(12.5)), 12.5, z0 + lift), (S(near(Y5)), Y5, z0 + lift), (S(far), Y5, z1 + lift), (S(far), -2.5, z1 + lift)]
        roof.add(v, [(0, 1, 2, 3, 4)], "halls.coffer5")
        # cusped board at the end of the tie beam
        q = np.array([(100, 540), (128, 560), (152, 592), (176, 640), (196, 690), (214, 680), (240, 680), (270, 695), (298, 722), (322, 745), (380, 748), (440, 742)], float)
        low = np.array([((1450 + 0.7764 * u - 765) * 12.45 / 1240, 1.7 + (1125 - 0.7764 * v_) * 12.45 / 1240) for u, v_ in q])
        low = bezier(low[:5], 4).tolist() + bezier(low[4:], 4)[1:].tolist()
        low = np.array(low)
        n = len(low)
        for k in range(n - 1):
            p, q_ = low[k], low[k + 1]
            roof.add([(S(p[0]), 12.30, p[1]), (S(q_[0]), 12.30, q_[1]), (S(q_[0]), 12.72, q_[1]), (S(p[0]), 12.72, p[1])], [(0, 1, 2, 3) if s < 0 else (3, 2, 1, 0)], "halls.cusp5", True)
        up = [(low[-1][0], z1 + 0.25), (low[0][0], z0 + 0.1)]
        for y in (12.31, 12.71):
            roof.add([(S(a), y, b) for a, b in [*low, *up]], [tuple(range(n + 2))], "halls.night")
    ceiling = put(roof, "phoenix roof")
    # end wall with its murals; the halo stands out from it
    px = np.array([(640, 1262), (1700, 1262), (1700, 400), (640, 400)], float)
    mural = quad("phoenix murals", [L5.at(u, v, Y5) for u, v in px], picture("halls.murals5", painted("murals5", _firewall), 0.42, power=1.15))
    halo = Geo()
    k = Y5 / 1240
    cx, _, cz = L5.at(1087, 817, Y5)
    t = np.linspace(0, TAU, 145)
    def ring(ax, az, wide, d0, d1, mat, at=(cx, cz)):
        rows = [np.c_[at[0] + (ax - e) * np.cos(t), np.full(145, Y5 - d), at[1] + (az - e) * np.sin(t)] for e, d in ((0, d0), (0.0, d1 - 0.02), (0.02, d1), (wide - 0.02, d1), (wide, d1 - 0.02), (wide, d0))]
        halo.grid(np.stack(rows)[::-1], mat, False)
    def plate_(ax, az, d, mat, at=(cx, cz)):
        halo.add(np.r_[[(at[0], Y5 - d, at[1])], np.c_[at[0] + ax * np.cos(t[:-1]), np.full(144, Y5 - d), at[1] + az * np.sin(t[:-1])]], [(0, 1 + (i + 1) % 144, 1 + i) for i in range(144)], mat)
    ring(259 * k, 312 * k, 34 * k, 0.01, 0.16, "halls.halo_gold")
    ring(262.5 * k, 315.5 * k, 4 * k, 0.01, 0.17, "halls.ring_line")
    plate_(226 * k, 279 * k, 0.03, "halls.halo_dark")
    ring(214 * k, 267 * k, 4 * k, 0.03, 0.08, "halls.ring_line")
    plate_(210 * k, 263 * k, 0.045, "halls.halo_ground")
    c2 = L5.at(1101.5, 682, Y5)
    at2 = (c2[0], c2[2])
    plate_(158 * k, 158 * k, 0.055, "halls.halo_dark", at2)
    ring(143 * k, 143 * k, 19 * k, 0.05, 0.12, "halls.ring_red", at2)
    ring(92 * k, 92 * k, 21 * k, 0.05, 0.13, "halls.ring_red", at2)
    plate_(72 * k, 72 * k, 0.065, "halls.halo_ground", at2)
    halo = put(halo, "phoenix halo")
    # floor, carpet, pit
    c = Geo()
    block(c, (-0.74, -2.0, 0.0), (9.98, 14.4, 0.012), "halls.carpet5")
    for x in (-0.65, 9.89):
        strip(c, [(x, -2.0), (x, 14.4)], 0.18, 0.0135, "halls.border", 0.05, 2)
    web5(c)
    carpet = put(c, "phoenix carpet")
    dais5(dais)
    coals = []
    pit5(pit, coals)
    # hanging screens and their tassels
    trace = [closed(np.c_[5.5 * 1240 / (1784 + 0.3714 * p[:, 0] - 765), 1.7 + (1125 - 0.3714 * p[:, 1]) * 5.5 / (1784 + 0.3714 * p[:, 0] - 765)], 62, 5) for p in (np.array(q, float) for q in SCREEN5)]
    frame = np.array([(4.50, 4.0), (6.55, 4.0), (6.55, 5.88), (4.50, 5.88)])
    quarter = Matrix.Rotation(math.pi / 2, 4, "Z")
    right = plate("phoenix screen right", [frame, *trace], 0.07, "halls.iron5", "halls.rose_gold", Matrix.Translation((5.54, 0, 0)) @ quarter, 0.006)
    wide = lambda q: np.c_[3.41 + (q[:, 0] - 4.50) * (6.80 - 3.41) / 2.05, 3.98 + (q[:, 1] - 4.0) * 1.80 / 1.88]
    left = plate("phoenix screen left", [wide(q) for q in [frame, *trace]], 0.055, "halls.rose_gold", "halls.iron5", Matrix.Translation((0.83, 0, 0)) @ quarter, 0.006)
    hang = Geo()
    for x, ys_, top in ((5.54, (4.56, 6.48), 5.88), (0.83, (3.46, 6.74), 5.78)):
        for y in ys_:
            t_ = np.linspace(0, 1, 60)
            zt = 8.9
            for ph in (0, math.pi):
                a_ = t_ * (zt - top) * 34 + ph
                hang.tube(np.c_[x + 0.008 * np.cos(a_), y + 0.008 * np.sin(a_), top + (zt - top) * t_], 0.009, "halls.tassel_black", 6)
            tassel(hang, (x, y, 4.0), "halls.tassel_black", 0.13, 0.52, "halls.tassel_black", True)
    screens = [right, left, put(hang, "phoenix tassels")]
    # candles
    pts = [(-0.5, y) for y in (4.5, 5.7, 6.8, 8.05, 9.7, 11.2, 12.6)] + [(8.62, y) for y in (7.56, 8.30, 9.12, 9.98, 10.8, 11.6, 12.5, 13.35, 14.05)]
    stands = candles("phoenix candle", pts, "cage", "halls.stand_dark", 1.3, 0.17)
    # smoke in the measured curves
    S = {"A": [(-.43, .1, .08), (-.43, .4, .08), (-.50, .7, .09), (-.65, 1.0, .09), (-.71, 1.3, .09), (-.59, 1.5, .10), (-.41, 1.7, .13), (-.45, 2.0, .15), (-.63, 2.2, .12), (-.74, 2.4, .08), (-.66, 2.7, .06), (-.56, 3.0, .05)],
         "B": [(-.18, .1, .15), (-.16, .4, .09), (-.19, .8, .12), (-.32, 1.0, .17), (-.36, 1.25, .09), (-.27, 1.5, .05), (-.18, 1.9, .02)],
         "C": [(-.05, .1, .13), (-.03, .4, .08), (.02, .7, .10), (.10, 1.0, .12), (-.01, 1.2, .09), (-.05, 1.4, .08), (.05, 1.7, .08), (-.11, 2.1, .05), (-.21, 2.3, .04), (-.39, 2.5, .03)],
         "D": [(.11, .1, .12), (.23, .4, .09), (.36, .8, .17), (.30, 1.0, .15), (.24, 1.25, .09), (.36, 1.4, .06), (.53, 1.6, .13), (.60, 1.9, .12), (.53, 2.1, .12), (.37, 2.35, .10), (.37, 2.5, .12), (.53, 2.7, .10), (.53, 3.2, .06)]}
    for i, (key, q) in enumerate(S.items()):
        p = bezier(q, 14)
        for j, (w, d, dx) in enumerate(((0.86, 0.66, 0.0), (1.9, 0.20, 0.02))):
            ribbon(f"phoenix smoke {key}{j}", np.c_[4.24 + p[:, 0] + dx, np.full(len(p), 8.0 - 0.02 * i + 0.01 * j), p[:, 1]], np.maximum(p[:, 2], 0.03) * w * 0.6, "halls.smoke", dense=d)
    # shafts of window light, in pixels of the painting on planes at their windows' depth
    for i, (a, b, y, w0, w1, power) in enumerate((((545, 60), (905, 455), 5.4, 0.85, 1.3, 0.26), ((560, 130), (850, 480), 6.0, 0.16, 0.34, 0.24), ((590, 180), (840, 525), 6.3, 0.30, 0.42, 0.30), ((602, 300), (800, 520), 7.2, 0.40, 0.62, 0.26),
                                                  ((612, 420), (800, 640), 8.2, 0.55, 1.0, 0.26), ((632, 530), (830, 770), 9.8, 0.42, 0.70, 0.34), ((655, 640), (880, 850), 12.0, 0.6, 1.2, 0.30), ((664, 700), (905, 900), 14.0, 0.9, 1.5, 0.28),
                                                  ((2120, 560), (1480, 940), 9.4, 0.7, 1.4, 0.20), ((1900, 660), (1400, 925), 11.6, 0.6, 1.5, 0.22), ((1660, 705), (1330, 880), 14.6, 0.9, 1.6, 0.42), ((1650, 760), (1360, 930), 14.8, 0.5, 1.2, 0.26))):
        beamlight(f"phoenix shaft {i}", L5.at(*a, y), L5.at(*b, y), w0, w1, power)
    objs = {k_: put(g, f"phoenix {k_}") for k_, g in (("stone", stone), ("red", red), ("dais", dais), ("pit", pit))}
    # light
    cool, pale, rose, fire = (0.80, 1.0, 0.94), (0.72, 0.88, 1.0), (1.0, 0.46, 0.38), (1.0, 0.55, 0.22)
    lit("carpet", [carpet], 1.9, (1.0, 0.95, 0.9), (0, 0.1, -1), size=0.3)
    lamp("carpet glow", "POINT", 330, (1.0, 0.9, 0.8), (4.4, 6.6, 4.6), size=0.6, only=group("carpet glow", carpet), block_by=group("carpet glow by", objs["pit"], objs["dais"]), gloss=False)
    lamp("bounce", "AREA", 15, rose, (4.6, 8.6, 0.25), (4.6, 8.6, 5), only=group("bounce", objs["red"], *screens), shape=(8.0, 8.0), gloss=False)
    lamp("bounce roof", "AREA", 42, (1.0, 0.72, 0.62), (4.6, 11.0, 0.9), (4.6, 11.0, 5), only=group("bounce roof", ceiling), shape=(6.0, 4.0), gloss=False)
    lit("roof", [ceiling], 0.15, (0.95, 1.0, 0.95), (0.1, 0.25, 1), size=0.3)
    none = [carpet]                                           # a lamp shaded by the carpet only: in effect by nothing
    lit("aisle", [objs["stone"]], 0.45, cool, (-0.80, 0.10, -0.50), none, size=0.3)
    lamp("aisle near", "POINT", 30, cool, (-1.7, 1.2, 2.0), size=0.6, only=group("aisle"), gloss=False)
    lamp("aisle wall", "POINT", 62, cool, (-3.6, 5.2, 1.3), size=0.8, only=group("aisle"), gloss=False)
    lamp("aisle right", "POINT", 110, cool, (12.6, 7.0, 1.9), size=0.8, only=group("aisle"), gloss=False)
    lit("posts", [objs["red"]], 0.22, (1.0, 0.85, 0.75), (-0.25, 0.9, -0.25), none, size=0.3)
    for x in (-1, 1):
        lit(f"nave side {x}", [objs["red"]], 0.42, (1.0, 0.36, 0.28), (x, 0.02, 0.05), none, size=0.2)
    lit("dais", [objs["dais"], objs["pit"]], 1.25, pale, (0.25, 0.42, -0.90), size=0.2)
    lit("halo", [halo], 1.15, (1.0, 0.92, 0.75), (0.2, 0.9, -0.3), size=0.2)
    lit("murals", [mural], 0.9, (1.0, 0.95, 0.9), (0, 1, 0), size=0.2)
    lit("iron", screens, 1.5, (1.0, 0.88, 0.8), (0.85, 0.35, 0.35), size=0.4, gloss=True)
    for x, e_ in ((0.8, 1.6), (-0.8, 0.6)):
        lit(f"stands {x}", stands, e_, (1.0, 0.92, 0.78), (x, 0.75, -0.55), size=0.3, gloss=True)
    lamp("pit fire", "POINT", 24, fire, (3.9, 7.6, 0.45), size=0.25, only=group("pit fire", objs["pit"], *coals), gloss=False)


# ---- Hall of the kirin (painting 6) --------------------------------------------------------------------------------------
COLUMNS6 = (6.1, 10.2, 14.7, 20.1)
VALANCE6 = [           # bars of the first valance in pixels of an enlargement (3.409 to a pixel of the painting, from 40, 230)
    ([(100, 75), (1395, 1275)], 0.10), ([(121, 60), (121, 890)], 0.09), ([(1383, 1262), (1383, 1770)], 0.09), ([(470, 795), (1185, 1372)], 0.11),
    ([(135, 325), (228, 412)], 0.05), ([(230, 300), (230, 497)], 0.09), ([(245, 330), (402, 472)], 0.05), ([(245, 495), (412, 630)], 0.05), ([(402, 372), (402, 634)], 0.06), ([(284, 262), (284, 362)], 0.05), ([(415, 520), (542, 632)], 0.05), ([(483, 470), (483, 575)], 0.05),
    ([(553, 505), (553, 850)], 0.055), ([(135, 515), (478, 750)], 0.05), ([(203, 575), (203, 745)], 0.05), ([(135, 690), (325, 815)], 0.05), ([(340, 580), (340, 860)], 0.06), ([(415, 590), (482, 642), (490, 668), (480, 780)], 0.045),
    ([(565, 680), (672, 757)], 0.04), ([(600, 655), (602, 612), (690, 690)], 0.035), ([(565, 738), (602, 768), (602, 802), (692, 862)], 0.035), ([(690, 730), (690, 865)], 0.06), ([(690, 735), (832, 862)], 0.045), ([(690, 862), (836, 952)], 0.045), ([(742, 705), (742, 770)], 0.04), ([(810, 765), (810, 835)], 0.04), ([(760, 905), (760, 985)], 0.04),
    ([(828, 872), (870, 828), (905, 888), (920, 950), (915, 1012), (880, 1034), (845, 990), (824, 930), (828, 872)], 0.045), ([(866, 1034), (866, 1090)], 0.05), ([(925, 940), (1030, 1030), (1036, 1062), (1030, 1140)], 0.045), ([(978, 935), (978, 985)], 0.035), ([(918, 1030), (1232, 1292)], 0.045), ([(958, 1072), (958, 1165)], 0.045),
    ([(1040, 1000), (1102, 1056), (1096, 1120)], 0.035), ([(1141, 1060), (1141, 1330)], 0.05), ([(1040, 1086), (1238, 1242)], 0.04), ([(1184, 1125), (1184, 1195)], 0.035), ([(1075, 1245), (1075, 1190), (1112, 1192)], 0.035), ([(1240, 1175), (1240, 1345)], 0.05), ([(1240, 1235), (1328, 1302), (1326, 1418)], 0.045), ([(1240, 1335), (1330, 1420)], 0.045),
    ([(1298, 1222), (1298, 1285)], 0.035), ([(1328, 1348), (1376, 1392)], 0.04), ([(1185, 1275), (1185, 1365)], 0.045), ([(1268, 1365), (1268, 1600)], 0.05), ([(1268, 1470), (1372, 1545)], 0.04), ([(1328, 1500), (1328, 1590)], 0.04), ([(1268, 1548), (1376, 1625)], 0.04)]
CURVES6 = [([(105, 880), (135, 902), (165, 890), (200, 862), (250, 852), (290, 872), (312, 884), (340, 862), (410, 872), (448, 846), (482, 795)], 0.13), ([(1190, 1380), (1200, 1455), (1232, 1530), (1275, 1572)], 0.085), ([(1275, 1580), (1325, 1640), (1348, 1722), (1392, 1768)], 0.085)]


def _court6():
    """Sky, crag and trees behind the court wall, in pixels of the painting (z = -py); u, v are those of an enlargement."""
    c = Canvas((780, -1080), (1480, -600), 2.2, (0.2, 0.45, 0.42))
    m = lambda q: np.array(q, float)[:, :2] / 2.727 * (1, -1) + (800, -620)
    h, w = c.alpha.shape
    n = 3                                                     # the sky is soft: a third of the resolution is enough
    x, y = np.meshgrid(np.arange(0, w + n, n) / c.k + 780, np.arange(0, h + n, n) / c.k - 1080)
    u, v = (x - 800) * 2.727, (-620 - y) * 2.727
    q1, q2 = fbm(u * 0.0045, v * 0.0085, 5, 3), fbm(u * 0.0045 + 9, v * 0.0085, 5, 8)
    u, v = u + 55 * q1, v + 38 * q2
    keys = np.array([(38, 102, 95), (42, 112, 97), (38, 100, 84), (50, 125, 108), (58, 150, 145), (76, 165, 168)]) / 255.0
    sky = np.stack([np.interp(v, (0, 220, 500, 720, 850, 1150), keys[:, i]) for i in range(3)], -1)
    sky *= (1 + 0.10 * fbm(u * 0.012, v * 0.03, 5, 12))[..., None]
    def haze(path, wide, tone, k):
        nonlocal sky
        p, d = np.array(path, float), np.full(u.shape, 1e9)
        for a, b in zip(p[:-1], p[1:]):
            e = b - a
            t = np.clip(((u - a[0]) * e[0] + (v - a[1]) * e[1]) / (e @ e), 0, 1)
            d = np.minimum(d, np.hypot(u - a[0] - t * e[0], (v - a[1] - t * e[1]) * 1.15))
        g = np.exp(-(d / wide) ** 2) * k * np.clip(1 + 0.8 * fbm(u * 0.013 + wide, v * 0.02, 4, int(wide)), 0, 1.4)
        sky += np.clip(g, 0, 1)[..., None] * (np.array(tone) / 255.0 - sky)
    deep, moss, green, lime, pale, cyan = (27, 70, 61), (52, 118, 88), (46, 138, 92), (118, 176, 124), (150, 198, 170), (70, 156, 158)
    for path, wide, tone, k in (([(860, 560), (1010, 585), (1150, 620), (1300, 560), (1500, 470), (1760, 380)], 75, deep, 0.95), ([(1350, 420), (1620, 370)], 90, deep, 0.7), ([(620, 600), (700, 700), (850, 690), (960, 725)], 46, deep, 0.8), ([(30, 560), (200, 600), (340, 600)], 80, deep, 0.7),
                                ([(100, 720), (300, 765), (520, 750)], 38, deep, 0.8), ([(560, 400), (850, 420), (1010, 390)], 44, deep, 0.6), ([(640, 860), (850, 895), (1000, 870), (1260, 880)], 34, moss, 0.9), ([(1330, 770), (1600, 705), (1780, 640)], 40, moss, 0.75),
                                ([(520, 0), (1200, 60)], 90, deep, 0.35), ([(690, 505), (735, 585)], 52, green, 0.9), ([(800, 500), (930, 458), (990, 482), (1050, 520)], 27, green, 0.9), ([(1300, 270), (1250, 350), (1190, 420), (1115, 462)], 30, green, 1.0), ([(1255, 350), (1180, 430)], 11, lime, 0.7), ([(1000, 520), (1100, 510), (1180, 485)], 9, lime, 0.8),
                                ([(850, 610), (950, 632), (1060, 690)], 22, green, 0.8), ([(1060, 725), (1250, 690), (1400, 630), (1550, 560), (1780, 470)], 38, green, 0.9), ([(1080, 715), (1230, 700)], 12, lime, 0.7), ([(1450, 610), (1550, 560)], 13, lime, 0.7), ([(1230, 625), (1360, 590)], 46, cyan, 0.9),
                                ([(650, 408), (530, 430), (430, 452), (340, 486)], 20, lime, 0.85), ([(560, 432), (485, 480), (455, 545), (462, 610), (500, 680), (580, 748)], 34, lime, 0.95), ([(462, 520), (462, 600)], 16, pale, 0.8), ([(520, 610), (590, 668), (655, 725)], 15, lime, 0.9), ([(740, 655), (752, 700), (795, 742), (750, 790)], 24, pale, 0.95),
                                ([(690, 780), (820, 740), (960, 750), (1090, 785), (1200, 790)], 40, lime, 0.7), ([(1115, 770), (1210, 738)], 9, pale, 0.7), ([(1150, 818), (1300, 832), (1450, 805)], 14, lime, 0.8), ([(1330, 862), (1520, 845)], 9, lime, 0.7), ([(280, 878), (560, 902), (760, 960)], 20, pale, 0.75),
                                ([(80, 700), (300, 690)], 30, cyan, 0.6), ([(380, 340), (560, 330)], 26, green, 0.7), ([(620, 985), (800, 1000)], 26, lime, 0.4), ([(1060, 930), (1250, 945)], 22, pale, 0.45)):
        haze(path, wide, tone, k)
    big = np.repeat(np.repeat(np.clip(sky, 0, 1), n, 0), n, 1)[:h, :w]
    c.rgb[:] = np.stack([blur(big[..., i], n) for i in range(3)], -1)
    tone = lambda r, g, b: (r / 255, g / 255, b / 255)
    fill = lambda q, a, b=None, z=None, **k: c.fill(m(q), tone(*a), tone(*b) if b else None, z, **k)
    x, y = np.meshgrid(np.arange(w) / c.k, np.arange(h) / c.k)
    for q, seed in (([(-60, 960), (0, 932), (60, 905), (90, 882), (128, 868), (150, 855), (170, 868), (190, 905), (232, 928), (268, 928), (290, 985), (302, 1030), (335, 1065), (340, 1160), (-60, 1160)], 1), ([(1640, 1075), (1700, 1022), (1760, 1000), (1880, 990), (1880, 1160), (1640, 1160)], 2)):
        fill(q, (54, 94, 114), (44, 80, 100), (-1040, -930))
        r = fbm(x * 0.07 - 0.025 * y, y * 0.028, 5, seed)
        c.lay(c.cover(m(q)) * smooth(0.02, 0.10, r) * 0.9, tone(33, 63, 80))
        c.lay(c.cover(m(q)) * smooth(-0.16, -0.24, r) * 0.7, tone(74, 118, 134))
    fill([(212, 928), (215, 892), (221, 880), (221, 834), (213, 829), (226, 792), (230, 752), (234, 792), (246, 829), (238, 834), (238, 880), (246, 892), (249, 928)], (33, 62, 68))
    fill([(214, 926), (217, 892), (222, 880), (222, 834), (228, 834), (228, 926)], (52, 92, 98))
    fill([(1364, 1140), (1368, 850), (1372, 785), (1377, 850), (1381, 1140)], (50, 105, 112))
    rng = np.random.default_rng(5)
    def leaves(cx, cy, rx, ry, count, dark=(20, 42, 46), light=(46, 92, 78), size=7):
        """Foliage as gouache dabs: dark mass first, lighter dabs on the crown and towards the left."""
        for i in range(count):
            a, r = rng.uniform(0, TAU), math.sqrt(rng.random())
            px, py = cx + rx * r * math.cos(a), cy + ry * r * math.sin(a)
            lit_ = i > count * 0.5 and rng.random() < 0.55 + 0.5 * (cy - py) / ry - 0.25 * (px - cx) / rx
            s, t = size * rng.uniform(0.6, 1.3), np.linspace(0, TAU, 9)[:-1]
            fill(np.c_[px + s * 1.25 * np.cos(t), py + s * 0.8 * np.sin(t)], light if lit_ else dark, strength=0.85)
    for a, b, top, seed in ((150, 232, 1078, 0), (238, 300, 1082, 0), (560, 620, 1108, 0), (690, 780, 1108, 0), (1060, 1120, 1105, 0), (1100, 1245, 1078, 0), (1385, 1500, 1098, 0), (1500, 1640, 1082, 0), (1630, 1880, 1055, 0)):
        for cx in np.arange(a, b, 24):
            top_ = top + rng.uniform(-6, 14)
            leaves(cx + 12, (top_ + 1150) / 2, 24, (1150 - top_) / 2, 60, (21, 45, 48), (36, 78, 70))
    for cx, top, wide in ((70, 1003, 21), (132, 978, 27), (208, 1008, 14), (328, 980, 25), (382, 956, 25), (432, 850, 25), (645, 1028, 18), (688, 1088, 11), (1135, 1042, 13), (1403, 1028, 17), (1457, 1016, 29)):
        tall = 1145 - top
        t = np.linspace(0, 1, 16)
        r = wide * np.minimum(t * 1.35, 1) ** (1.0 if tall < 250 else 1.7) + 0.6
        edge = r * (1 + 0.22 * rng.uniform(-1, 1, 16))
        fill(np.r_[np.c_[cx - edge, top + tall * t], np.c_[cx + edge, top + tall * t][::-1]], (21, 44, 48))
        for i in range(int(tall * 1.1)):
            s = rng.random() ** 0.8
            half = np.interp(s, t, r)
            px, py = cx + rng.uniform(-1, 0.75) * half, top + tall * s
            d = 3 + 0.12 * wide
            fill([(px, py - 1.8 * d), (px + d * 0.7, py), (px, py + d), (px - d * 0.7, py)], (40, 82, 74) if px < cx + 0.1 * half and rng.random() < 0.6 else (17, 36, 41), strength=0.8)
    bark = lambda q: c.stroke(np.c_[m(q), np.array(q)[:, 2] / 2.727], tone(56, 66, 64), tone(40, 50, 52), (-1035, -960))
    for q in ([(1564, 1150, 30), (1560, 1080, 24), (1570, 1020, 20), (1552, 970, 15), (1538, 930, 8)], [(1566, 1030, 12), (1520, 1020, 9), (1470, 1000, 5)], [(1568, 1040, 11), (1620, 1025, 8), (1690, 1003, 5)], [(1555, 975, 9), (1600, 955, 5)], [(1562, 1080, 10), (1530, 1068, 6)]):
        bark(q)
    for cx, cy, rx, ry in ((1545, 936, 78, 15), (1498, 956, 34, 12), (1592, 950, 38, 13), (1468, 997, 50, 13), (1536, 1012, 34, 11), (1684, 1002, 54, 14), (1628, 1014, 26, 9), (1536, 1064, 48, 14), (1548, 1036, 36, 9), (1612, 1052, 26, 9)):
        leaves(cx, cy, rx, ry, int(rx * 2.2), (18, 40, 43), (42, 86, 74), 6)
    return c


def ground6(y):
    """Height of the court. It is painted to a horizon of its own, above the hall's, so in the hall's space it climbs."""
    return np.interp(y, (20.4, 64.0, 90.0), (0.04, 1.28, 3.59))


def on_court(q, lift=0.0):
    """Points of the painting's pixels dropped on the court."""
    ys = np.linspace(20.4, 90, 3000)
    py = 1253 - (ground6(ys) - 1.5) * 1163 / ys               # falls as y grows
    q = np.array(q, float)
    y = np.interp(-q[:, 1], -py, ys)
    return np.c_[(q[:, 0] - 1130) * y / 1163, y, ground6(y) + lift]


def crag6(g, at, wide, tall, lean, seed, mat):
    """Garden rock: a leaning blunt spire with flutes and shelves, taller than wide."""
    rng = np.random.default_rng(seed)
    a, v = np.meshgrid(np.linspace(0, TAU, 65), np.linspace(0, 1, 44))
    r = np.maximum(1 - v ** 2.3, 0) ** 0.62 * (1 - 0.22 * v)
    bump = 0
    for i in range(7):
        k, f, p = int(rng.integers(2, 9)), rng.uniform(1, 7), rng.uniform(0, TAU, 2)
        bump = bump + (0.9 / (k + f * 0.6)) * np.abs(np.sin(k * a / 2 * 2 + 2.2 * np.sin(f * v + p[0]) + p[1]))
    r = r * (0.78 + 0.62 * bump)
    p = np.stack([at[0] + wide * r * np.cos(a) + lean * v * tall, at[1] + 0.8 * wide * r * np.sin(a), at[2] - 0.6 + (tall + 0.6) * v + 0.05 * tall * np.sin(3 * a + seed) * (1 - v)], -1)
    p[:, -1] = p[:, 0]
    g.grid(p, mat)


def tier6(g, x, y, z, half, rise, top, mat="halls.tile6"):
    """One upswept hipped roof of a wall tower; `top` is the half width where it meets the storey above."""
    t = np.linspace(-1, 1, 13)
    ring = lambda r, h, lift: [np.c_[x + r * u, y + r * w, z + h + lift * np.abs(t) ** 4] for u, w in ((t, -np.ones(13)), (np.ones(13), t), (-t, np.ones(13)), (-np.ones(13), -t))]
    rows = [np.concatenate(ring(r, h, k)) for r, h, k in ((half * 0.96, -0.16, 0.30), (half, 0.0, 0.34), (half * 0.80 + 0.2 * top, rise * 0.32, 0.14), (top, rise, 0.0))]
    g.grid(np.stack(rows), mat, False)
    g.box((x - half * 0.94, y - half * 0.94, z - 0.17), (x + half * 0.94, y + half * 0.94, z - 0.10), "halls.joint")


def court(stone, wall, rock):
    """What the open door frames: paved court with red lines, garden rocks, wall with two towers."""
    ys = np.r_[np.linspace(20.4, 64, 12), np.linspace(66, 90.5, 6)]
    for a, b in zip(ys[:-1], ys[1:]):
        stone.add([(-60, a, ground6(a)), (60, a, ground6(a)), (60, b, ground6(b)), (-60, b, ground6(b))], [(0, 1, 2, 3)], "halls.court6")
    rng = np.random.default_rng(3)
    def line(p, wide, mat, lift):
        p = np.array(p, float)
        q = np.concatenate([a + (b - a) * np.linspace(0, 1, 9)[:, None] for a, b in zip(p[:-1], p[1:])])
        q = np.c_[q, ground6(q[:, 1]) + lift]
        d = np.gradient(q[:, :2], axis=0)
        o = np.c_[-d[:, 1], d[:, 0]] / (np.linalg.norm(d, axis=1, keepdims=True) + 1e-9) * wide / 2
        stone.grid(np.stack([q - np.c_[o, 0 * q[:, 2]], q + np.c_[o, 0 * q[:, 2]]]), mat)
    for i in range(8):                                        # paving of the middle way: eight rows of long slabs
        x = -2.36 + 0.675 * i
        line([(x, 20.4), (x, 63.8)], 0.020 if i % 7 else 0.03, "halls.court_joint", 0.006)
        if i < 7:
            y = 20.4 + rng.uniform(0.3, 1.6)
            while y < 62:
                line([(x, y), (x + 0.675, y)], 0.045 + 0.0012 * y, "halls.court_joint", 0.006)
                y += rng.uniform(1.4, 2.3)
    for s in (-1, 1):                                         # faint, broken joints on the sides
        for y in np.arange(21.5, 88, 2.4):
            x = 2.6
            while x < 40:
                n = rng.uniform(1.5, 6)
                if rng.random() < 0.62:
                    line([(s * x, y), (s * (x + n), y)], 0.030 + 0.0010 * y, "halls.court_faint", 0.005)
                if rng.random() < 0.5:
                    line([(s * x, y), (s * x, y + 2.4)], 0.018, "halls.court_faint", 0.005)
                x += n
    crop = lambda q: np.array(q, float) / 2.647 + (790, 880)
    for q in ([(400, 1216), (738, 1022), (622, 1018), (715, 982)], [(612, 1078), (150, 1078), (705, 958)], [(-60, 1013), (425, 1013)], [(-60, 968), (330, 974), (560, 938)], [(-60, 944), (570, 944)], [(100, 986), (290, 938)], [(392, 1138), (522, 1138), (548, 1118), (440, 1118), (392, 1138)]):
        q = crop(q)
        for a, b in zip(q[:-1], q[1:]):
            d = (b - a) / np.linalg.norm(b - a)
            t = np.linspace(-0.01, 1.01, 14)[:, None]
            p = a + (b - a) * t
            w = 0.9 + np.maximum(p[:, 1:] - 1224, 0) * 0.040
            o = np.c_[-d[1] * w * 1.5, d[0] * w * 0.95]
            for s in (-1, 1):
                f = lambda k: np.c_[1130 + s * (p[:, 0] - 1130), p[:, 1]] + k * o * (s, 1)
                e = np.stack([on_court(f(s), 0.012), on_court(f(-s), 0.012)])
                stone.grid(e if e[0, 1, 0] * 0 == 0 else e, "halls.court_red")
    top = lambda py, y: 1.5 + (1253 - py) * y / 1163
    block(stone, (-60, 89.6, 3.4), (60, 90.6, top(1221.5, 90)), "halls.kerb6", None, 0.05)
    # wall with its cap of tiles
    Y = 110.0
    z = top(1046, Y)
    wall.box((-70, Y, 0), (70, Y + 2.5, z), "halls.wall6")
    block(wall, (-70, Y - 0.35, z - 0.25), (70, Y + 2.8, z + 0.05), "halls.wall_shade", None, 0.05)
    for x in np.arange(-40, 40, 0.86):
        wall.box((x, Y - 0.30, z - 0.62), (x + 0.42, Y + 0.05, z - 0.25), "halls.wall_shade")
    wall.add([(-70, Y - 0.75, z + 0.02), (70, Y - 0.75, z + 0.02), (70, Y + 1.2, z + 0.95), (-70, Y + 1.2, z + 0.95)], [(0, 1, 2, 3)], "halls.tile6")
    for x in np.arange(-36, 36, 0.62):                        # round ends of the cover tiles
        wall.tube([(x, Y - 0.80, z + 0.10), (x, Y + 1.2, z + 1.03)], 0.13, "halls.tile6" if rng.random() < 0.8 else "halls.tile6_pale", 7)
    for x, side in ((-13.9, -1), (11.6, 1)):
        y = 105.0
        k = y / 1163
        rows = [np.array([(x - w, y - w, h), (x + w, y - w, h), (x + w, y + w, h), (x - w, y + w, h), (x - w, y - w, h)], float) for w, h in ((52 / 2.647 * k * 1.12, 2.0), (48 / 2.647 * k, top(1025, y)))]
        wall.grid(np.stack(rows), "halls.tower6", False)
        for dx in (-0.22, 0.22):
            wall.box((x + dx - 0.10, y - 1.86, top(1052, y)), (x + dx + 0.10, y - 1.6, top(1045, y)), "halls.night")
        for i, (py, half, body) in enumerate(((1021, 62, 45), (1000.5, 57, 40), (980, 46, 36))):
            zz = top(py, y)
            hw = half / 2.647 * k
            tier6(wall, x, y, zz, hw, 0.75, body / 2.647 * k)
            if i < 2:
                b = body / 2.647 * k
                wall.box((x - b, y - b, zz + 0.5), (x + b, y + b, top((1000.5, 980)[i], y) - 0.05), "halls.tower6")
                for j in range(6):
                    wall.box((x - b + 0.1 + (2 * b - 0.2) * (j + 0.15) / 6, y - b - 0.04, zz + 0.95), (x - b + 0.1 + (2 * b - 0.2) * (j + 0.8) / 6, y - b + 0.1, zz + 1.40), "halls.night")
        zz = top(975, y)
        block(wall, (x - 1.25, y - 0.25, zz + 0.2), (x + 1.25, y + 0.25, zz + 0.75), "halls.tile6", None, 0.05)
        for s in (-1, 1):
            wall.tube([(x + s * 1.2, y, zz + 0.5), (x + s * 1.38, y, zz + 0.95), (x + s * 1.33, y, zz + 1.35)], np.r_[0.16, 0.12, 0.03], "halls.tile6", 7)
    peaks = [(60, 640, 62), (125, 610, 66), (215, 690, 62), (300, 672, 50), (370, 612, 70), (395, 588, 50), (440, 712, 48), (510, 585, 56), (560, 640, 50), (625, 580, 74), (565, 788, 58), (95, 772, 60), (185, 800, 46), (690, 690, 56), (745, 757, 66), (330, 790, 60), (470, 800, 50), (0, 660, 60), (800, 720, 60),
             (1040, 700, 60), (1100, 700, 62), (1180, 645, 56), (1262, 552, 74), (1325, 592, 52), (1390, 545, 84), (1198, 768, 56), (1410, 755, 74), (1470, 640, 60), (1520, 648, 58), (1575, 655, 60), (1640, 650, 64), (1700, 668, 56), (1770, 672, 70), (1560, 770, 60), (1300, 790, 56), (1660, 800, 60), (1740, 780, 50)]
    for i, (u, v, half) in enumerate(peaks):
        y = 101 - 8.5 * (v - 540) / 260 + rng.uniform(-0.6, 0.6)
        px, py = u / 2.647 + 790, v / 2.647 + 880
        lean = rng.uniform(-0.16, 0.05) * (1 if u < 900 else -1)
        tall = top(py, y) - 3.2
        crag6(rock, ((px - 1130) * y / 1163 - lean * tall, y, 3.2), half / 2.647 * y / 1163 * 1.12, tall, lean, i, "halls.rock6")
    for u, v, half in ((255, 535, 74), (205, 620, 60), (330, 590, 50), (1115, 640, 34), (860, 640, 50)):
        y = 104.0
        crag6(rock, ((u / 2.647 + 790 - 1130) * y / 1163, y, 3.0), half / 2.647 * y / 1163 * 1.1, top(v / 2.647 + 880, y) - 3.0, 0.0, u, "halls.rock6_olive")


def leaf_mesh():
    """One leaf of the lattice doors, 0.70 wide, 4.15 high, its face towards -y."""
    g = Geo()
    def bar(x0, x1, z0, z1, d0=-0.045, d1=0.0, mat="halls.door", edge="halls.door_edge", cut=0.006):
        block(g, (x0, d0, z0), (x1, d1, z1), mat, edge, cut)
    for s in (-1, 1):
        bar(s * 0.345, s * 0.295, 0, 4.15)
    for z0, z1 in ((0.0, 0.10), (1.10, 1.17), (1.40, 1.47), (4.06, 4.15)):
        bar(-0.296, 0.296, z0, z1, -0.043)
    g.box((-0.3, -0.012, 0.05), (0.3, 0.03, 1.45), "halls.door")
    g.box((-0.3, 0.02, 1.45), (0.3, 0.03, 4.1), "halls.lattice_back")
    line = lambda q: g.tube([(x, -0.016, z) for x, z in q + q[:1]], 0.011, "halls.cartouche6", 6)
    line([(-0.19, 1.25), (0.19, 1.25), (0.205, 1.285), (0.19, 1.32), (-0.19, 1.32), (-0.205, 1.285)])
    a, b, c, d, n = -0.205, 0.205, 0.20, 0.98, 0.05
    line([(a + n, c), (b - n, c), (b - n, c + n), (b, c + n), (b, d - n), (b - n, d - n), (b - n, d), (a + n, d), (a + n, d - n), (a, d - n), (a, c + n), (a + n, c + n)])
    W, H = 0.59, 2.59 / 3
    def rung(x0, z0, x1, z1):
        w = 0.0125
        bar(min(x0, x1) - w, max(x0, x1) + w, min(z0, z1) - w, max(z0, z1) + w, -0.036, -0.010, "halls.lattice6", "halls.door_edge", 0.004)
    for i in range(3):
        p = lambda u, v: ((u - 0.5) * W, 1.47 + (i + v) * H)
        for q in ([(0.33, 0.29), (0.67, 0.29), (0.67, 0.71), (0.33, 0.71), (0.33, 0.29)], [(0.24, 0.12), (0.76, 0.12)], [(0.24, 0.88), (0.76, 0.88)], [(0.13, 0.20), (0.13, 0.80)], [(0.87, 0.20), (0.87, 0.80)], [(0.24, 0.12), (0.24, 0.20)], [(0.76, 0.12), (0.76, 0.20)], [(0.24, 0.88), (0.24, 0.80)], [(0.76, 0.88), (0.76, 0.80)],
                  [(0.13, 0.20), (0.24, 0.20)], [(0.87, 0.20), (0.76, 0.20)], [(0.13, 0.80), (0.24, 0.80)], [(0.87, 0.80), (0.76, 0.80)], [(0.40, 0.0), (0.40, 0.12)], [(0.60, 0.0), (0.60, 0.12)], [(0.40, 0.88), (0.40, 1.0)], [(0.60, 0.88), (0.60, 1.0)], [(0.40, 0.12), (0.40, 0.29)], [(0.60, 0.12), (0.60, 0.29)], [(0.40, 0.71), (0.40, 0.88)], [(0.60, 0.71), (0.60, 0.88)],
                  [(0.0, 0.43), (0.33, 0.43)], [(0.0, 0.57), (0.33, 0.57)], [(0.67, 0.43), (1.0, 0.43)], [(0.67, 0.57), (1.0, 0.57)], [(0.08, 0.0), (0.92, 0.0)], [(0.0, 0.06), (0.24, 0.06)], [(0.76, 0.06), (1.0, 0.06)]):
            for a_, b_ in zip(q[:-1], q[1:]):
                rung(*p(*a_), *p(*b_))
    return g.mesh("halls.leaf")


def scrollwork(g, xf, length, height, seed):
    """Relief panel: grey frame, dark ground, two interlaced running scrolls that stand out of it."""
    f = 0.055
    for lo, hi in (((0, 0), (length, f)), ((0, height - f), (length, height)), ((0, f), (f, height - f)), ((length - f, f), (length, height - f))):
        block(g, (lo[0], -0.035, lo[1]), (hi[0], 0.0, hi[1]), "halls.relief", None, 0.008, xf)
    g.box((0, -0.004, 0), (length, 0.02, height), "halls.night", xf=xf)
    e = Geo()
    for row in range(2):
        for p, w in vine(length - 2 * f - 0.04, (height - 2 * f) * 0.52, seed + row, 0.62):
            w = np.broadcast_to(w, len(p)) * 0.42
            q = np.c_[p[:, 0] + f + 0.02, np.full(len(p), -0.012), p[:, 1] + height * (0.30 + 0.40 * row)]
            sweep(g, np.array([tuple(xf @ Vector(v)) for v in q]), w * 2, w * 1.3, "halls.relief", 7, 2, up=tuple(xf.to_3x3() @ Vector((0, 1, 0))))


def aisle6(s, wood_, trim, leaves_, leaf):
    """Side aisle: panelled wall with lattice doors, relief panels and struts; s = -1 left, 1 right."""
    n = Vector((-s, 0, 0))                                    # towards the nave
    u = Vector((0, -s, 0))
    def at(y, z=0.0, d=0.0):
        m = Matrix((u, -n, Vector((0, 0, 1)))).transposed().to_4x4()
        m.translation = Vector((s * 9.15, y, z)) + n * d
        return m
    def rail(y0, y1, z0, z1, d, mat="halls.timber6", edge="halls.timber_edge"):
        block(wood_, (s * 9.2, y0, z0), (s * (9.15 - d), y1, z1), mat, edge, 0.015)
    posts = (5.8, 10.1, 14.4, 18.75)
    for i, y in enumerate(posts):
        wood_.lathe([(0.25, 0.0), (0.25, 12.5)], "halls.pillar6", 32, Matrix.Translation((s * 9.0, y, 0)))
        block(trim, (s * 8.70, y - 0.30, 0), (s * 9.20, y + 0.30, 0.15), "halls.foot_stone", None, 0.02)
    for a, b in zip(posts[:-1], posts[1:]):
        rail(a, b, 4.15, 4.55, 0.10)
        rail(a, b, 4.55, 5.62, 0.0, "halls.night", None)
        rail(a, b, 5.55, 6.0, 0.10)
        rail(a, b, 7.32, 7.78, 0.12)
        rail(a, b, 0.0, 0.05, 0.05)
        wood_.box((s * 9.14, a, 6.0), (s * 9.3, b, 7.35), "halls.plaster6")
        wood_.box((s * 9.17, a, 0), (s * 9.3, b, 4.2), "halls.night")
        mid = (a + b) / 2
        for k in range(6):
            leaves_.append(object_from(leaf, "gate leaf", xf=at(mid + (k - 2.5) * 0.70)))
        for y0, wide in ((mid - 1.95, 1.12), (mid - 0.70, 1.52), (mid + 0.95, 1.12)):
            for e in (y0 - 0.11, y0 + wide + 0.02):
                rail(e, e + 0.09, 4.55, 5.56, 0.07)
            scrollwork(trim, at(y0 if s < 0 else y0 + wide, 4.66, 0.02), wide, 0.80, int(y0 * 10))
        for y, half in ((a + 0.26, 1), (mid - 0.98, 0), (mid + 0.98, 0), (b - 0.26, -1)):    # struts of the frieze, cut like clouds
            m = at(y, 6.0, 0.03)
            for q, w in (([(0, 1.34), (0.02, 1.0), (0, 0.62), (0.0, 0.40)], (0.16, 0.13, 0.17, 0.12)),
                         *[([(0, 0.62), (k * 0.10, 0.42), (k * 0.26, 0.22), (k * 0.42, 0.10), (k * 0.52, 0.16), (k * 0.50, 0.27), (k * 0.42, 0.25)], (0.14, 0.15, 0.15, 0.13, 0.10, 0.08, 0.05)) for k in (-1, 1)],
                         *[([(0, 1.05), (k * 0.16, 1.08), (k * 0.28, 1.20), (k * 0.36, 1.16), (k * 0.34, 1.06)], (0.10, 0.10, 0.09, 0.07, 0.04)) for k in (-1, 1)], ([(-0.30, 1.32), (0.30, 1.32)], (0.08, 0.08))):
                if half and q[-1][0] * u.y * half < -0.1:
                    continue
                q = bezier(np.array(q, float), 6)
                w = np.interp(np.linspace(0, 1, len(q)), np.linspace(0, 1, len(w)), w)
                sweep(wood_, np.array([tuple(m @ Vector((p[0], 0, p[1]))) for p in q]), w, 0.09, "halls.timber6", 8, 5, up=tuple(n))
    # wall that closes the aisle beside the door
    lo, hi = sorted((s * 6.2, s * 9.2))
    wood_.box((lo, 19.1, 0), (hi, 19.3, 5.45), "halls.plaster6")
    wood_.box((lo, 19.1, 5.45), (hi, 19.3, 12.6), "halls.night")
    for z0, z1 in ((0, 0.16), (5.40, 5.72), (7.3, 7.6)):
        block(wood_, (lo, 19.0, z0), (hi, 19.12, z1), "halls.timber6", None, 0.015)
    for y in COLUMNS6[1:3]:                                   # ties over the aisle, pale from the door's light
        block(wood_, (s * 9.2, y - 0.1, 6.80), (s * 6.2, y + 0.1, 7.02), "halls.tie6", None, 0.02)


def gate(draft=False, view=None):
    night()
    red, roof, trim, gold = Geo(), Geo(), Geo(), Geo()
    stone, wall, rock = Geo(), Geo(), Geo()
    court(stone, wall, rock)
    p = np.array([(780, 1080), (1480, 1080), (1480, 600), (780, 600)], float)
    air(quad("gate sky", [L6.at(a, b, 135.0) for a, b in p], picture("halls.sky6", painted("court6", _court6), 1.0)))
    # columns, long beams, ceiling
    walls = {}
    leaf, leaves_ = leaf_mesh(), []
    for s in (-1, 1):
        w = Geo()
        for y in COLUMNS6:
            red.lathe([(0.42, 0.10), (0.42, 12.6)], "halls.pillar6", 64, Matrix.Translation((s * 6.0, y, 0)))
            block(trim, (s * 5.48, y - 0.50, 0), (s * 6.48, y + 0.50, 0.21), "halls.foot_stone", None, 0.03)
        block(red, (s * 5.45, -2, 7.22), (s * 5.72, 19.8, 7.58), "halls.beam6", "halls.timber_line", 0.018)
        block(roof, (s * 5.90, -2, 12.42), (s * 6.46, 19.9, 13.0), "halls.umber6", None, 0.02)
        aisle6(s, w, trim, leaves_, leaf)
        walls[s] = put(w, f"gate aisle {s}")
        # valances with their tassels
        for a, b in zip(COLUMNS6[:-1], COLUMNS6[1:]):
            def on(q, a=a, b=b):
                q = np.array(q, float) / 3.409 + (40, 230)
                y = 5.8 * 1163 / (1130 - q[:, 0])
                return np.c_[np.full(len(q), s * 5.8), a + 0.26 + (y - 6.36) * (b - a - 0.56) / 3.54, 1.5 + (1253 - q[:, 1]) * 5.8 / (1130 - q[:, 0])]
            for i, (q, wide) in enumerate(VALANCE6):
                v = on(q)
                for c, d in zip(v[:-1], v[1:]):
                    e = (d - c) / np.linalg.norm(d - c) * wide * 0.42
                    beam(gold, c - e * (len(v) > 2), d + e * (len(v) > 2), wide * 0.9, (0.13 if i < 4 else 0.10) + 0.002 * (i % 5), "halls.fret_gold", "halls.fret_line", 0.007, up=(1, 0, 0))
            for q, wide in CURVES6:
                sweep(gold, bezier(on(q), 6), wide * 0.95, 0.13, "halls.fret_gold", 8, 5, up=(1, 0, 0))
            for q in ((297, 905), (1268, 1610)):
                v = on([q])[0]
                tassel(gold, v, "halls.tassel_gold", 0.33, 1.06)
    xs = (-5.76, -3.85, -1.95, 0.0, 1.95, 3.85, 5.76)
    ys = [19.95 - 1.87 * i for i in range(12)]
    for x in xs:
        block(roof, (x - 0.11, -2, 12.48), (x + 0.11, 19.95, 13.1), "halls.bar6_y", "halls.bar_edge6", 0.018)
    for y in ys:
        block(roof, (xs[0], y - 0.10, 12.495), (xs[-1], y + 0.10, 13.1), "halls.bar6_x", "halls.bar_edge6", 0.018)
    roof.box((xs[0], -2.5, 13.05), (xs[-1], 20, 13.2), "halls.night")
    for x0, x1 in zip(xs[:-1], xs[1:]):
        for y1, y0 in zip(ys[:-1], ys[1:]):
            a, b, c, d = x0 + 0.27, x1 - 0.27, y0 + 0.26, y1 - 0.26
            for lo, hi in (((a, c), (b, c + 0.05)), ((a, d - 0.05), (b, d)), ((a, c), (a + 0.05, d)), ((b - 0.05, c), (b, d))):
                roof.box((*lo, 12.80), (*hi, 13.06), "halls.step6")
            roof.box((a + 0.14, c + 0.14, 12.90), (b - 0.14, d - 0.14, 13.06), "halls.coffer6")
    block(red, (-5.9, 19.72, 12.36), (5.9, 20.0, 12.62), "halls.timber6", "halls.timber_line", 0.02)
    red.box((-9.5, 19.75, 12.60), (9.5, 20.6, 13.4), "halls.night")
    # pierced valance of the door
    half = [q * 11.26 for q in fret("p6_door")]
    outline, holes = half[0], half[1:]
    corner = int(np.argmax(outline.sum(1)))                    # (0, 0), on the axis at the top: go round from the axis below it
    outline = np.roll(outline, -corner, 0)[1:]
    outline = outline[(outline[:, 0] < -1e-4) | (outline[:, 1] <= outline[np.abs(outline[:, 0]) < 1e-4][:, 1].min() + 1e-4)]
    screen = plate("gate door valance", [np.concatenate([outline, (outline * (-1, 1))[::-1]]), *mirrored(holes)], 0.16, "halls.black_iron", "halls.door_gold", Matrix.Translation((0, 20.05, 12.40)), 0.022)
    # floor: boards, gold lines, carpet with its scroll border
    f, lines = Geo(), Geo()
    f.box((-9.4, -2, -0.1), (9.4, 20.36, 0.0), "halls.boards6")
    rng = np.random.default_rng(2)
    for x in np.arange(-9.12, 9.2, 0.608):
        lines.box((x - 0.008, -2, -0.01), (x + 0.008, 20.36, 0.0012), "halls.board_joint")
        for y in rng.uniform(0, 20, 2):
            lines.box((x, y, -0.01), (x + 0.608, y + 0.018, 0.0011), "halls.board_joint")
    block(lines, (-6.4, 20.34, 0.0), (6.4, 20.46, 0.05), "halls.border", None, 0.01)
    for s in (-1, 1):
        strip(lines, [(s * 5.27, -2), (s * 5.27, 20.36)], 0.17, 0.0016, "halls.border6", 0.03, 1)
    carpet = Geo()
    block(carpet, (-1.99, -2, 0), (1.99, 20.36, 0.010), "halls.carpet6")
    for s in (-1, 1):
        for x, wide in ((1.955, 0.055), (1.685, 0.028)):
            strip(carpet, [(s * x, -2), (s * x, 20.36)], wide, 0.0115, "halls.border6", 0.03, 3)
        for q, wide in vine(22.3, 0.215, 5 + s):
            strip(carpet, np.c_[s * 1.815 + s * q[:, 1], q[:, 0] - 2], wide, 0.0112, "halls.scroll6")
    floor = put(f, "gate floor")
    joints, rug = put(lines, "gate floor lines"), put(carpet, "gate carpet")
    pts = [(s * 3.0, y) for s in (-1, 1) for y in (4.15, 6.79, 10.0, 13.3, 17.0, 19.7)]
    stands = candles("gate candle", pts, "ring", "halls.stand_brass", 0.8, 0.19)
    timber, ceiling, trims, frets = put(red, "gate timber"), put(roof, "gate ceiling"), put(trim, "gate trim"), put(gold, "gate valances")
    outside = [put(stone, "gate court"), put(wall, "gate wall"), put(rock, "gate rocks")]
    # light: every surface group takes the tone it has in the painting; a sun of strength pi returns the paint as mixed
    none = [rug]
    lit("paint floor", [floor, joints, rug], math.pi, (1, 1, 1), (0, 0.05, -1), [stands[0]], size=0.12)
    lit("day", outside, 2.6, (1.0, 0.97, 0.90), (0.42, 0.50, -0.76), outside, size=0.05)
    lit("day fill", outside, 0.55, (0.62, 0.80, 1.0), (-0.3, 0.9, -0.2), none, size=0.5)
    lamp("door on wood", "POINT", 420, (1.0, 0.80, 0.72), (0, 18.4, 6.2), size=1.5, only=group("door on wood", timber, ceiling), gloss=False)
    lit("ceiling", [ceiling], 0.42, (1.0, 0.85, 0.8), (0, -0.25, 1), size=0.3)
    for s in (-1, 1):
        lit(f"nave {s}", [timber, walls[s], *leaves_, trims], 0.55, (1.0, 0.86, 0.80), (s, 0.55, -0.10), none, size=0.3)
        lit(f"cool rim {s}", [timber], 0.28, (0.55, 0.55, 1.0), (-s, 0.10, 0.0), none, size=0.2)
        lit(f"valance {s}", [frets], 0.42, (1.0, 0.92, 0.75), (s, 0.65, -0.35), none, size=0.2, gloss=False)
    lit("stands", stands, 1.9, (1.0, 0.95, 0.80), (0.75, 0.55, -0.45), none, size=0.2, gloss=True)
    lit("door gold", [screen], 3.4, (1.0, 0.95, 0.85), (0.25, 0.55, 0.80), none, size=0.2)


# ---- One view -----------------------------------------------------------------------------------------------------------
def before(name, view, scene):
    """The halls are mixed like the paintings: plain sRGB, no filmic roll-off, black where no light falls."""
    if view.get("light") != "hall":
        return
    scene.view_settings.view_transform, scene.view_settings.look = "Standard", "None"
    scene.view_settings.exposure = view.get("exposure", 0.0)
    if not scene.world:
        night()
    seated = [o for o in bpy.data.objects if o.name.startswith("idol")]
    if name == "phoenix_hall" and seated and "idol key" not in bpy.data.objects:      # the statue comes from another module, so it is lit last
        lit("idol key", seated, 2.2, (0.62, 0.84, 1.0), (0.55, 0.42, -0.80), size=0.1, gloss=True)
        lit("idol right", seated, 0.8, (0.60, 0.80, 1.0), (-0.85, 0.25, -0.45), size=0.1, gloss=True)
        lit("idol fire", seated, 1.2, (1.0, 0.16, 0.08), (0.1, 0.55, 0.85), size=0.2)
    beast = [o for o in bpy.data.objects if o.name.startswith(("kirin", "gate pedestal", "frieze"))]
    if name == "gate_hall" and beast and "kirin key" not in bpy.data.objects:
        lit("kirin key", beast, 2.6, (1.0, 0.98, 0.86), (0.50, 0.50, -0.72), size=0.05, gloss=True)
        lit("kirin right", beast, 1.0, (0.75, 0.95, 1.0), (-0.85, 0.35, -0.30), size=0.1)
        group("day by", *beast)
    scene.cycles.max_bounces, scene.cycles.diffuse_bounces, scene.cycles.glossy_bounces = 5, 2, 3
    scene.cycles.use_light_tree = True
