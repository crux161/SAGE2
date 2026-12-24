"""World-space materials for the cinematic citadel. All are procedural, so nothing needs UVs."""
import bpy


class Nodes:
    """Small helper so shaders read as expressions."""

    def __init__(self, name):
        self.mat = bpy.data.materials.new(name)
        self.mat.use_nodes = True
        self.t = self.mat.node_tree
        self.bsdf = self.t.nodes["Principled BSDF"]
        self.pos = self.new("ShaderNodeNewGeometry").outputs["Position"]

    def new(self, kind, **props):
        n = self.t.nodes.new(kind)
        for k, v in props.items():
            setattr(n, k, v)
        return n

    def put(self, sock, value):
        if isinstance(value, bpy.types.NodeSocket):
            self.t.links.new(value, sock)
        elif value is not None:
            sock.default_value = (*value, 1.0) if isinstance(value, tuple) and len(value) == 3 and sock.type == "RGBA" else value

    def math(self, op, a, b=None, c=None, clamp=False):
        n = self.new("ShaderNodeMath", operation=op, use_clamp=clamp)
        for s, v in zip(n.inputs, (a, b, c)):
            self.put(s, v)
        return n.outputs[0]

    def mix(self, f, a, b, mode="MIX"):
        n = self.new("ShaderNodeMix", data_type="RGBA", blend_type=mode)
        self.put(n.inputs["Factor"], f)
        self.put(n.inputs[6], a)
        self.put(n.inputs[7], b)
        return n.outputs[2]

    def ramp(self, v, lo, hi, a=0.0, b=1.0):
        n = self.new("ShaderNodeMapRange", interpolation_type="SMOOTHSTEP")
        for s, q in zip(n.inputs, (v, lo, hi, a, b)):
            self.put(s, q)
        return n.outputs[0]

    def scaled(self, x, y, z, vec=None):
        n = self.new("ShaderNodeVectorMath", operation="MULTIPLY")
        self.put(n.inputs[0], vec or self.pos)
        n.inputs[1].default_value = (x, y, z)
        return n.outputs[0]

    def noise(self, scale=1.0, detail=4.0, rough=0.55, vec=None, warp=0.0):
        n = self.new("ShaderNodeTexNoise")
        self.put(n.inputs["Vector"], vec or self.pos)
        n.inputs["Scale"].default_value = scale
        n.inputs["Detail"].default_value = detail
        n.inputs["Roughness"].default_value = rough
        n.inputs["Distortion"].default_value = warp
        return n.outputs["Fac"] if "Fac" in n.outputs else n.outputs[0]

    def attr(self, name):
        return self.new("ShaderNodeAttribute", attribute_name=name).outputs["Fac"]

    def up(self):
        s = self.new("ShaderNodeSeparateXYZ")
        self.put(s.inputs[0], self.new("ShaderNodeNewGeometry").outputs["Normal"])
        return s.outputs["Z"]

    def height(self):
        s = self.new("ShaderNodeSeparateXYZ")
        self.put(s.inputs[0], self.pos)
        return s.outputs["Z"]

    def bump(self, h, dist=0.05, strength=1.0, under=None):
        n = self.new("ShaderNodeBump")
        n.inputs["Distance"].default_value = dist
        n.inputs["Strength"].default_value = strength
        self.put(n.inputs["Height"], h)
        self.put(n.inputs["Normal"], under)
        return n.outputs[0]

    def random(self):
        return self.new("ShaderNodeObjectInfo").outputs["Random"]

    def done(self, color, rough=0.8, normal=None, metal=0.0, **more):
        b = self.bsdf.inputs
        self.put(b["Base Color"], color)
        self.put(b["Roughness"], rough)
        self.put(b["Metallic"], metal)
        self.put(b["Normal"], normal)
        for k, v in more.items():
            self.put(b[k.replace("_", " ").title().replace("Ior", "IOR")], v)
        return self.mat


def limewash(name, light, stain, dirt, streak=1.0):
    """Hand-thrown limewash: runs below the parapet, damp rising from the foot, uneven coats."""
    n = Nodes(name)
    below, above = n.attr("below"), n.attr("above")
    runs = n.noise(1.0, 5, 0.6, n.scaled(0.9, 0.9, 0.035))
    fine = n.noise(1.0, 4, 0.6, n.scaled(3.2, 3.2, 0.10))
    coats = n.noise(0.09, 5, 0.6, warp=0.8)
    under = n.ramp(below, 0.0, 16.0, 1.0, 0.18)
    drip = n.math("MULTIPLY", n.ramp(n.math("ADD", n.math("MULTIPLY", runs, 0.7), n.math("MULTIPLY", fine, 0.3)), 0.47, 0.70), under)
    c = n.mix(n.ramp(coats, 0.35, 0.68, 0.0, 0.55), light, stain)
    c = n.mix(n.math("MULTIPLY", drip, 0.62 * streak), c, dirt)
    damp = n.math("MULTIPLY", n.ramp(above, 0.0, 9.0, 1.0, 0.0), n.ramp(n.noise(0.22, 5, 0.65), 0.35, 0.65))
    c = n.mix(n.math("MULTIPLY", damp, 0.7), c, dirt)
    h = n.math("ADD", n.math("MULTIPLY", n.noise(1.1, 3, 0.5, n.scaled(1, 1, 0.45)), 1.0), n.math("MULTIPLY", n.noise(7.0, 4, 0.6), 0.22))
    return n.done(c, 0.86, n.bump(h, 0.16))


def masonry(name, a, b, joint, moss=0.4, course=0.95):
    """Fitted dry stone with dark joints; moss on ledges and near the ground."""
    n = Nodes(name)
    warped = n.new("ShaderNodeVectorMath", operation="ADD")
    n.put(warped.inputs[0], n.scaled(0.62 / course, 0.62 / course, 1.0 / course))
    w = n.new("ShaderNodeTexNoise")
    n.put(w.inputs["Vector"], n.pos)
    w.inputs["Scale"].default_value = 0.35
    k = n.new("ShaderNodeVectorMath", operation="SCALE")
    n.put(k.inputs[0], w.outputs["Color"])
    k.inputs["Scale"].default_value = 0.55
    n.put(warped.inputs[1], k.outputs[0])
    v1 = n.new("ShaderNodeTexVoronoi", feature="DISTANCE_TO_EDGE")
    v2 = n.new("ShaderNodeTexVoronoi", feature="F1")
    for v in (v1, v2):
        n.put(v.inputs["Vector"], warped.outputs[0])
        v.inputs["Randomness"].default_value = 0.72
    edge = n.ramp(v1.outputs["Distance"], 0.012, 0.075)
    tone = n.new("ShaderNodeSeparateColor")
    n.put(tone.inputs[0], v2.outputs["Color"])
    c = n.mix(tone.outputs[0], a, b)
    c = n.mix(n.ramp(n.noise(1.8, 6, 0.65), 0.3, 0.75, 0.0, 0.5), c, joint)
    c = n.mix(edge, joint, c)
    grow = n.math("MULTIPLY", n.ramp(n.math("ADD", n.up(), n.math("MULTIPLY", n.noise(0.35, 5, 0.6), 1.3)), 0.70, 1.15), moss)
    c = n.mix(grow, c, (0.060, 0.085, 0.022))
    wet = n.ramp(n.height(), 1.0, 4.5, 1.0, 0.0)
    c = n.mix(wet, c, n.mix(0.72, c, (0.012, 0.016, 0.014)))
    h = n.math("ADD", n.math("MULTIPLY", edge, 1.0), n.math("MULTIPLY", n.noise(2.6, 5, 0.6), 0.55))
    return n.done(c, n.math("SUBTRACT", 0.88, n.math("MULTIPLY", wet, 0.55)), n.bump(h, 0.14))


def plain(name, a, b, rough, scale=2.0, metal=0.0, bump=0.02, grain=(1, 1, 1), **more):
    n = Nodes(name)
    q = n.noise(scale, 5, 0.6, n.scaled(*grain))
    return n.done(n.mix(n.ramp(q, 0.3, 0.7), a, b), rough, n.bump(q, bump), metal, **more)


def frieze():
    """Penma: a deep band of cut tamarisk twigs, dyed oxblood."""
    n = Nodes("penma")
    q = n.noise(14.0, 3, 0.7)
    big = n.noise(0.25, 4, 0.6)
    c = n.mix(n.ramp(q, 0.35, 0.7), (0.040, 0.008, 0.008), (0.175, 0.026, 0.022))
    c = n.mix(n.ramp(big, 0.45, 0.75, 0.0, 0.45), c, (0.20, 0.060, 0.040))
    return n.done(c, 0.95, n.bump(q, 0.10))


def cloth(name, color, alt=None):
    n = Nodes(name)
    c = n.mix(n.ramp(n.noise(0.8, 4), 0.35, 0.7, 0.0, 0.5), color, alt or tuple(q * 0.6 for q in color))
    return n.done(c, 0.85, None, transmission_weight=0.0, sheen_weight=0.25)


def lamp(name, color, power):
    n = Nodes(name)
    n.bsdf.inputs["Emission Color"].default_value = (*color, 1)
    n.bsdf.inputs["Emission Strength"].default_value = power
    return n.done(color, 0.6)


MAKERS = {
    # walls
    "white": lambda: limewash("white", (0.80, 0.765, 0.69), (0.70, 0.63, 0.52), (0.34, 0.265, 0.19)),
    "white_bright": lambda: limewash("white_bright", (0.84, 0.81, 0.75), (0.76, 0.70, 0.60), (0.42, 0.34, 0.26), 0.7),
    "crimson": lambda: limewash("crimson", (0.30, 0.040, 0.030), (0.215, 0.030, 0.026), (0.085, 0.022, 0.020)),
    "ochre": lambda: limewash("ochre", (0.62, 0.33, 0.075), (0.50, 0.24, 0.055), (0.24, 0.115, 0.045)),
    "penma": frieze,
    "ishigaki": lambda: masonry("ishigaki", (0.235, 0.215, 0.185), (0.120, 0.115, 0.108), (0.020, 0.019, 0.017)),
    "ashlar": lambda: masonry("ashlar", (0.40, 0.365, 0.305), (0.255, 0.235, 0.205), (0.050, 0.046, 0.040), 0.25, 0.7),
    "ruin": lambda: masonry("ruin", (0.27, 0.225, 0.18), (0.13, 0.115, 0.10), (0.018, 0.016, 0.015), 0.6, 0.8),
    "paving": lambda: masonry("paving", (0.36, 0.335, 0.29), (0.26, 0.24, 0.21), (0.10, 0.09, 0.075), 0.35, 1.3),
    # roofs and trim
    "gilt": lambda: plain("gilt", (0.95, 0.60, 0.17), (0.72, 0.40, 0.095), 0.27, 1.3, 1.0, 0.012),
    "bronze": lambda: plain("bronze", (0.20, 0.13, 0.065), (0.085, 0.13, 0.105), 0.48, 1.6, 0.8),
    "slate": lambda: plain("slate", (0.060, 0.066, 0.076), (0.105, 0.105, 0.105), 0.55, 1.2, 0, 0.03),
    "earth_roof": lambda: plain("earth_roof", (0.42, 0.35, 0.265), (0.29, 0.235, 0.175), 0.95, 0.5, 0, 0.05),
    "coping": lambda: plain("coping", (0.17, 0.15, 0.13), (0.09, 0.082, 0.075), 0.85, 2.0, 0, 0.04),
    "white_trim": lambda: plain("white_trim", (0.82, 0.79, 0.73), (0.70, 0.66, 0.58), 0.8, 3.0),
    "timber": lambda: plain("timber", (0.115, 0.055, 0.030), (0.050, 0.026, 0.017), 0.62, 3.0, 0, 0.02, (1, 1, 0.12)),
    "timber_red": lambda: plain("timber_red", (0.36, 0.050, 0.030), (0.20, 0.032, 0.022), 0.45, 2.0, 0, 0.012, (1, 1, 0.2)),
    "timber_pale": lambda: plain("timber_pale", (0.34, 0.22, 0.13), (0.20, 0.13, 0.08), 0.75, 3.0, 0, 0.02, (1, 1, 0.12)),
    "iron": lambda: plain("iron", (0.055, 0.050, 0.048), (0.13, 0.058, 0.032), 0.55, 2.0, 0.6),
    "black": lambda: plain("black", (0.020, 0.018, 0.017), (0.035, 0.030, 0.027), 0.7, 2.0),
    "void": lambda: plain("void", (0.006, 0.006, 0.007), (0.010, 0.009, 0.009), 0.35, 1.0, 0, 0.0),
    "statue": lambda: plain("statue", (0.17, 0.165, 0.155), (0.075, 0.095, 0.080), 0.72, 0.6, 0, 0.05),
    # cloth, light, people
    "cloth_red": lambda: cloth("cloth_red", (0.50, 0.030, 0.022)),
    "cloth_gold": lambda: cloth("cloth_gold", (0.75, 0.36, 0.045)),
    "cloth_blue": lambda: cloth("cloth_blue", (0.030, 0.13, 0.42)),
    "cloth_white": lambda: cloth("cloth_white", (0.80, 0.78, 0.72), (0.62, 0.58, 0.50)),
    "cloth_green": lambda: cloth("cloth_green", (0.045, 0.26, 0.095)),
    "sail": lambda: cloth("sail", (0.72, 0.58, 0.40), (0.55, 0.42, 0.28)),
    "skin": lambda: plain("skin", (0.42, 0.24, 0.15), (0.32, 0.17, 0.10), 0.6),
    "lamp": lambda: lamp("lamp", (1.0, 0.46, 0.14), 2.6),
}


def get(name):
    """Material by name. Other modules register their own with `materials.MAKERS[name] = function`."""
    m = bpy.data.materials.get(name)
    if m is None:
        m = MAKERS[name]()
        m.name = name
    return m
