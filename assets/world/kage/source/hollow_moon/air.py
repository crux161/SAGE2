"""Sky, moon, cloud, mist and outdoor light for the Hollow Moon.

The sky is one world shader, so water and polished stone reflect the same sky the camera sees: a teal ground wound
into emerald spirals (painting 3), or a near-black night with torn clouds lit from behind by the moon (painting 2).
Surfaces are lit by a sun lamp and a plain two-colour dome instead, which keeps the noise and the balance in hand.
The castle travels between the Earth and the Moon. The Moon therefore stands in the north, behind the palace, and the
Earth in the south: its blue light fills the fronts of things that the Moon only edges.
"""
import math

import bpy
from mathutils import Vector

import plan
from kit import COLL, LIBRARY, Geo, Nodes, collection, material, put

# One entry per kind of light in plan.VIEWS. Colours are linear and shown as they are (standard view transform).
SKIES = {
    "day": dict(base=(0.020, 0.225, 0.245), dark=(0.005, 0.052, 0.040), aurora=(0.040, 0.260, 0.135), crest=(0.17, 0.46, 0.25),
                cover=0.50, wind=1.0, veils=0.95, wisps=0.0, stars=0.6, moon=0.0, sea=0.0,
                dome=((0.27, 0.36, 0.55), (0.060, 0.13, 0.14), 0.62), key=((1.0, 0.93, 0.80), 4.3, (-0.78, -0.13, 0.62), 0.004)),
    "moon": dict(base=(0.004, 0.036, 0.048), dark=(0.0015, 0.0050, 0.015), aurora=(0.014, 0.085, 0.052), crest=(0.045, 0.15, 0.075),
                 cover=0.50, wind=0.0, veils=0.55, wisps=1.0, stars=0.9, moon=1.0, sea=0.85,
                 dome=((0.020, 0.060, 0.085), (0.020, 0.050, 0.055), 0.50), key=((1.0, 0.86, 0.52), 5.0, (-0.10, 0.93, 0.36), 0.12)),
    "dusk": dict(base=(0.008, 0.095, 0.115), dark=(0.002, 0.014, 0.020), aurora=(0.028, 0.190, 0.105), crest=(0.12, 0.36, 0.21),
                 cover=0.50, wind=0.8, veils=0.85, wisps=0.8, stars=0.8, moon=1.0, sea=0.7,
                 dome=((0.060, 0.140, 0.185), (0.030, 0.080, 0.085), 0.60), key=((1.0, 0.84, 0.55), 5.5, (-0.36, 0.80, 0.48), 0.03)),
}
EARTHLIGHT = {"moon": ((0.42, 0.62, 1.0), 0.16, (0.62, -0.62, 0.48)), "dusk": ((0.55, 0.74, 1.0), 1.15, (-0.52, -0.78, 0.34))}
# Centre of each spiral as (pixel x, pixel y) in painting 3, how far it winds (radians) and its reach (radians of sky).
SPIRALS = [((530, 235), 7.0, 0.100), ((2010, 150), -6.6, 0.095), ((380, 1400), -6.0, 0.105), ((2420, 1230), 6.2, 0.100)]


def ray(px, py):
    """Direction seen at a pixel of painting 3 (level camera looking north)."""
    return Vector(((px - 1343.8) / 1640, 1.0, (166 - py) / 1640)).normalized()


class Sky(Nodes):
    """Nodes on a world instead of a material: `pos` is the direction looked at."""

    def __init__(self, name):
        self.world = bpy.data.worlds.new(name)
        self.world.use_nodes = True
        self.t = self.world.node_tree
        self.pos = self.new("ShaderNodeTexCoord").outputs["Generated"]

    def vec(self, op, a, b=None, scale=None):
        n = self.new("ShaderNodeVectorMath", operation=op)
        self.put(n.inputs[0], a)
        self.put(n.inputs[1], tuple(b) if b is not None and not isinstance(b, bpy.types.NodeSocket) else b)
        if scale is not None:
            self.put(n.inputs["Scale"], scale)
        return n.outputs["Value" if op in ("DOT_PRODUCT", "LENGTH", "DISTANCE") else "Vector"]


def spiral(n, vec, centre, wind, reach):
    """Wind the sky round `centre`: most in the middle, nothing beyond a few times `reach`."""
    r = n.vec("DISTANCE", n.pos, centre)
    k = n.math("DIVIDE", r, reach)
    turn = n.math("MULTIPLY", n.math("EXPONENT", n.math("MULTIPLY", k, -1.0)), wind)
    q = n.new("ShaderNodeVectorRotate", rotation_type="AXIS_ANGLE")
    n.put(q.inputs["Vector"], vec)
    q.inputs["Axis"].default_value = centre
    n.put(q.inputs["Angle"], turn)
    return q.outputs[0]


def heavens(n, s):
    """Painted night: teal ground, dark cloud masses and emerald veils, all wound into the spirals."""
    p, near = n.pos, 0.0
    for at, wind, reach in SPIRALS:
        near = n.math("MAXIMUM", near, n.ramp(n.vec("DISTANCE", n.pos, ray(*at)), reach * 1.6, reach * 3.6, 1.0, 0.0))
        p = spiral(n, p, ray(*at), wind * s["wind"], reach) if s["wind"] else p
    lean = n.new("ShaderNodeVectorRotate", rotation_type="Y_AXIS")
    n.put(lean.inputs["Vector"], p)
    lean.inputs["Angle"].default_value = 0.42
    p = lean.outputs[0]
    brush = n.scaled(1.0, 1.0, 2.1 if s["wind"] else 3.4, p)  # strokes lie flatter than they are long, and lean
    mass = n.noise(2.3, 5, 0.50, brush, 0.5)
    veil = n.noise(3.1, 7, 0.62, n.vec("ADD", brush, (4.0, 1.0, 7.0)), 0.9)
    hair = n.noise(11.0, 5, 0.65, n.scaled(1.0, 1.0, 2.6, p), 0.6)
    c = n.mix(n.ramp(mass, s["cover"] - 0.10, s["cover"] + 0.13), s["dark"], s["base"])
    lit = n.math("ADD", n.math("MULTIPLY", veil, 0.86), n.math("MULTIPLY", hair, 0.14))
    show = n.math("MULTIPLY", s["veils"], n.ramp(near, 0.0, 1.0, 1.0 - 0.86 * s["wind"], 1.0))
    c = n.mix(n.math("MULTIPLY", n.ramp(lit, 0.46, 0.66), show), c, s["aurora"])
    c = n.mix(n.math("MULTIPLY", n.ramp(lit, 0.56, 0.74), show), c, s["crest"])
    return c


def stars(n, c, amount):
    """Few and small, gathered in loose groups, as the painter flicked them on."""
    v = n.new("ShaderNodeTexVoronoi", feature="F1")
    n.put(v.inputs["Vector"], n.pos)
    v.inputs["Scale"].default_value = 62.0
    pick = n.new("ShaderNodeSeparateColor")
    n.put(pick.inputs[0], v.outputs["Color"])
    size = n.math("MULTIPLY", n.math("POWER", pick.outputs[1], 3.0), 0.045)
    dot = n.math("LESS_THAN", v.outputs["Distance"], n.math("ADD", size, 0.018))
    some = n.math("GREATER_THAN", pick.outputs[0], n.ramp(n.noise(3.0, 2), 0.42, 0.66, 1.0, 0.62))
    return n.mix(n.math("MULTIPLY", n.math("MULTIPLY", dot, some), amount), c, (0.55, 0.92, 0.72))


def moon(n, c, s):
    """Full moon on a plane square to the camera, so it stays round at the edge of a wide lens. Set by before()."""
    axes = {}
    for k in ("right", "up", "ahead"):
        axes[k] = n.new("ShaderNodeCombineXYZ", name=f"moon_{k}").outputs[0]
    centre = [n.new("ShaderNodeValue", name=f"moon_{k}").outputs[0] for k in ("x", "y", "radius")]
    depth = n.math("MAXIMUM", n.vec("DOT_PRODUCT", n.pos, axes["ahead"]), 1e-4)
    u, v = (n.math("DIVIDE", n.math("SUBTRACT", n.math("DIVIDE", n.vec("DOT_PRODUCT", n.pos, axes[k]), depth), q), centre[2])
            for k, q in (("right", centre[0]), ("up", centre[1])))
    r2 = n.math("ADD", n.math("MULTIPLY", u, u), n.math("MULTIPLY", v, v))
    r = n.math("SQRT", r2)
    toward = n.math("SQRT", n.math("MAXIMUM", n.math("SUBTRACT", 1.0, r2), 0.0))
    ball = n.new("ShaderNodeCombineXYZ")                     # the near side faces +x in the LROC map; seen from outside
    for sock, q in zip(ball.inputs, (toward, n.math("MULTIPLY", u, -1.0), v)):
        n.put(sock, q)
    skin = n.new("ShaderNodeTexEnvironment", interpolation="Cubic")
    skin.image = bpy.data.images.load(str(LIBRARY / "moon/lroc_color_16bit_srgb_8k.tif"), check_existing=True)
    n.put(skin.inputs[0], ball.outputs[0])
    grey = n.new("ShaderNodeRGBToBW")
    n.put(grey.inputs[0], skin.outputs[0])
    tone = n.new("ShaderNodeValToRGB")                       # maria to rays, in the painting's creams
    ramp = tone.color_ramp
    ramp.elements[0].position, ramp.elements[0].color = 0.07, (0.15, 0.150, 0.080, 1)
    ramp.elements[1].position, ramp.elements[1].color = 0.60, (1.0, 0.95, 0.70, 1)
    for at, q in ((0.15, (0.33, 0.310, 0.155)), (0.24, (0.56, 0.49, 0.25)), (0.36, (0.80, 0.70, 0.40))):
        ramp.elements.new(at).color = (*q, 1)
    n.put(tone.inputs[0], grey.outputs[0])
    disc = n.mix(n.ramp(r, 0.90, 1.0, 0.0, 0.55), tone.outputs[0], (0.98, 0.93, 0.60))
    ahead = n.math("GREATER_THAN", n.vec("DOT_PRODUCT", n.pos, axes["ahead"]), 0.02)
    halo = n.math("EXPONENT", n.math("MULTIPLY", n.math("MAXIMUM", n.math("SUBTRACT", r, 1.0), 0.0), -13.0))
    wide = n.math("EXPONENT", n.math("MULTIPLY", n.math("MAXIMUM", n.math("SUBTRACT", r, 1.0), 0.0), -2.2))
    c = n.mix(n.math("MULTIPLY", n.math("MULTIPLY", wide, 0.16), ahead), c, (0.16, 0.36, 0.24), "ADD")
    c = n.mix(n.math("MULTIPLY", n.math("MULTIPLY", halo, 0.62 * s["moon"]), ahead), c, (0.52, 0.52, 0.22))
    c = n.mix(n.math("MULTIPLY", n.ramp(r, 0.995, 1.003, 1.0, 0.0), ahead), c, n.vec("SCALE", disc, scale=s.get("gain", 1.0)))
    return c, r, u, v


def cloud(n, c, s, r):
    """Torn clouds. Light comes from the moon, so a cloud's edge is bright on the side that faces it."""
    flow = n.scaled(1.0, 1.0, 2.2)
    toward = n.new("ShaderNodeCombineXYZ", name="moon_dir").outputs[0]

    def mass(at):
        return n.math("ADD", n.math("MULTIPLY", n.noise(2.7, 9, 0.56, at, 0.35), 0.78),
                      n.math("MULTIPLY", n.noise(1.5, 3, 0.5, n.vec("ADD", at, (2.0, 5.0, 1.0))), 0.42))
    here = mass(flow)
    there = mass(n.vec("ADD", flow, n.vec("SCALE", n.vec("SUBTRACT", toward, n.pos), scale=0.085)))
    near = n.ramp(r, 0.9, 1.9)                              # they part round the moon, leaving a few wisps before it
    body = n.math("MULTIPLY", n.ramp(here, 0.555, 0.665), n.ramp(near, 0.0, 1.0, 0.16, 1.0))
    lit = n.ramp(n.math("SUBTRACT", here, there), -0.03, 0.09)
    strength = n.ramp(r, 1.0, 4.2, 1.0, 0.42)
    tone = n.mix(n.math("MULTIPLY", lit, strength), (0.0022, 0.0055, 0.012), (0.10, 0.22, 0.185))
    return n.mix(n.math("MULTIPLY", body, 0.92 * s["wisps"]), c, tone)


def sea(n, c, s):
    """Cloud floor far below the island."""
    sep = n.new("ShaderNodeSeparateXYZ")
    n.put(sep.inputs[0], n.pos)
    z = sep.outputs["Z"]
    q = n.scaled(1.0, 1.0, 2.8)
    billow = n.noise(2.9, 9, 0.54, q, 0.5)
    down = n.ramp(n.math("ADD", z, n.math("MULTIPLY", billow, 0.34)), -0.16, 0.10, 1.0, 0.0)
    crest = n.ramp(n.math("ADD", billow, n.math("MULTIPLY", n.noise(13, 6, 0.6, q), 0.30)), 0.545, 0.76)
    deep, high = tuple(v * 1.05 for v in s["base"]), tuple(0.30 * a + 0.70 * b for a, b in zip(s["crest"], (0.30, 0.47, 0.38)))
    return n.mix(n.math("MULTIPLY", down, s["sea"]), c, n.mix(crest, deep, high))


def world(scene, s):
    n = Sky("hollow moon sky")
    c = heavens(n, s)
    c = stars(n, c, s["stars"])
    if s["sea"]:
        c = sea(n, c, s)
    if s["moon"]:
        c, r, *_ = moon(n, c, s)
        c = cloud(n, c, s, r)
    seen, dome = (n.new("ShaderNodeBackground") for _ in range(2))
    n.put(seen.inputs[0], c)
    up = n.new("ShaderNodeSeparateXYZ")
    n.put(up.inputs[0], n.pos)
    high, low, power = s["dome"]
    n.put(dome.inputs[0], n.mix(n.ramp(up.outputs["Z"], -0.35, 0.45), low, high))
    dome.inputs[1].default_value = power
    path, pick = n.new("ShaderNodeLightPath"), n.new("ShaderNodeMixShader")
    n.put(pick.inputs[0], path.outputs["Is Diffuse Ray"])
    n.t.links.new(seen.outputs[0], pick.inputs[1])
    n.t.links.new(dome.outputs[0], pick.inputs[2])
    out = next(q for q in n.t.nodes if q.type == "OUTPUT_WORLD")
    n.t.links.new(pick.outputs[0], out.inputs[0])
    n.world.cycles.sampling_method = "NONE"                 # the lamps carry the light: no importance map of the sky
    scene.world = n.world


def lamp(name, colour, power, towards, angle):
    d = bpy.data.lights.new(name, "SUN")
    d.energy, d.color, d.angle = power, colour, angle
    o = bpy.data.objects.new(name, d)
    o.rotation_euler = Vector(towards).to_track_quat("Z", "Y").to_euler()
    collection(COLL).objects.link(o)


@material("air.mist")
def _mist():
    """Soft-edged sheet of lit vapour; `edge` is 0 at the rim of the sheet."""
    n = Nodes("air.mist")
    q = n.scaled(0.012, 0.012, 0.030)
    d = n.math("ADD", n.math("MULTIPLY", n.noise(1.0, 8, 0.58, q, 0.7), 0.75), n.math("MULTIPLY", n.noise(3.3, 5, 0.6, q), 0.25))
    a = n.math("MULTIPLY", n.ramp(d, 0.42, 0.68), n.ramp(n.attr("edge"), 0.0, 0.9))
    glow, clear, mix = n.new("ShaderNodeEmission"), n.new("ShaderNodeBsdfTransparent"), n.new("ShaderNodeMixShader")
    n.put(glow.inputs[0], n.mix(n.ramp(d, 0.45, 0.72), (0.022, 0.075, 0.072), (0.13, 0.25, 0.21)))
    n.put(mix.inputs[0], n.math("MULTIPLY", a, n.attr("dense")))
    n.t.links.new(clear.outputs[0], mix.inputs[1])
    n.t.links.new(glow.outputs[0], mix.inputs[2])
    out = next(k for k in n.t.nodes if k.type == "OUTPUT_MATERIAL")
    n.t.links.new(mix.outputs[0], out.inputs[0])
    return n.mat


def bank(px, py, half_w, half_h, y, dense):
    """Sheet of mist facing south at depth y, placed by its pixels in painting 2."""
    v = plan.VIEWS["silhouette"]
    m = (y - v["eye"][1]) / 1575.0
    cx, cz, w, h = (px - 1151) * m, v["eye"][2] + (1000 - py) * m, half_w * m, half_h * m
    g, k = Geo(), 24
    pts, edge = [], []
    for j in range(k + 1):
        for i in range(k + 1):
            a, b = 2 * i / k - 1, 2 * j / k - 1
            pts.append((cx + a * w, y, cz + b * h))
            edge.append(max(0.0, 1 - math.hypot(a, b)))
    g.add(pts, [(j * (k + 1) + i, j * (k + 1) + i + 1, (j + 1) * (k + 1) + i + 1, (j + 1) * (k + 1) + i) for j in range(k) for i in range(k)], "air.mist", True)
    o = put(g, "mist")
    for name, values in (("edge", edge), ("dense", [dense] * len(pts))):
        o.data.attributes.new(name, "FLOAT", "POINT").data.foreach_set("value", values)
    o.visible_shadow = o.visible_diffuse = o.visible_glossy = False


def build(draft=False, view=None):
    v = plan.VIEWS[view]
    if v["light"] == "outline":
        bpy.context.scene.world = bpy.data.worlds.new("empty")
        bpy.context.scene.world.use_nodes = True
    if v["light"] not in SKIES:
        return                                              # the halls and the grotto light themselves
    s = SKIES[v["light"]]
    world(bpy.context.scene, s)
    lamp("key", *s["key"])
    if v["light"] in EARTHLIGHT:
        lamp("earthlight", *EARTHLIGHT[v["light"]], 0.35)
    if v["set"] == "front":
        for q in [(1560, 1310, 520, 120, -185, 0.62), (1230, 1395, 330, 70, -190, 0.5), (640, 1480, 520, 130, -180, 0.55),
                  (300, 1660, 700, 190, -200, 0.8), (1950, 1640, 700, 200, -200, 0.8), (880, 1560, 260, 60, -190, 0.45)]:
            bank(*q)


# Where the moon stands: (x, y, radius) on the plane square to the camera, or a direction and an angular radius.
# Painting 2 puts its centre at pixel (1149, 645) with a radius of 570, seen with a focal length of 1575 pixels.
MOONS = {"silhouette": ((-0.0019, 0.2254), 0.362)}
MOON_AT, MOON_RADIUS = Vector((-0.13, 1.0, 0.44)).normalized(), 0.30


def place_moon(scene, at, radius):
    """Put the sky's moon at `at` = (x, y) on the plane square to the camera, or along a direction."""
    nodes = scene.world.node_tree.nodes
    turn = scene.camera.rotation_euler.to_matrix()
    right, up, ahead = turn.col[0], turn.col[1], -turn.col[2]
    if len(at) == 3:
        d = at.dot(ahead)
        at = (at.dot(right) / d, at.dot(up) / d) if d > 0.05 else (0.0, 50.0)     # 50: behind the camera, out of sight
    for k, a in (("right", right), ("up", up), ("ahead", ahead)):
        for sock, q in zip(nodes[f"moon_{k}"].inputs, a):
            sock.default_value = q
    for k, q in (("x", at[0]), ("y", at[1]), ("radius", radius)):
        nodes[f"moon_{k}"].outputs[0].default_value = q


def before(name, view, scene):
    if view["light"] not in SKIES and view["light"] != "outline":
        return
    scene.view_settings.view_transform = "Standard"
    scene.view_settings.look = "None"
    scene.render.film_transparent = view["light"] == "outline"
    nodes = scene.world.node_tree.nodes
    if "moon_x" in nodes:
        place_moon(scene, *MOONS.get(name, (MOON_AT, MOON_RADIUS)))
        for sock, q in zip(nodes["moon_dir"].inputs, MOON_AT):
            sock.default_value = q
