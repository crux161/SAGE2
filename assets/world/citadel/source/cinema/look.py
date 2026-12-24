"""Late-afternoon light, baked cloud sky and aerial haze for the cinematic citadel."""
import math
import os
from pathlib import Path

import bpy
from mathutils import Vector

import core

SUN = Vector((-0.78, -0.60, 0.42)).normalized()      # towards the sun: south-west, 23 degrees up
SKY = Path(os.environ.get("MEIRO_SKY", core.OUT / "sky.exr"))
# Haze: extinction per metre at sea level, its scale height, and its colour away from / towards the sun.
SHOWN, FILL, SHADE = 1.0, 2.0, 2.8    # sky strength for the lens, for diffuse light, and for that from away from the sun
AIR = 0.075           # brightness of the physical sky
HAZE = dict(density=1 / 7600, scale=420.0, cool=(0.40, 0.55, 0.78), warm=(1.05, 0.84, 0.62), power=1.0)


def sun(scene, strength=7.0, color=(1.0, 0.77, 0.52)):
    o = bpy.data.objects.new("sun", bpy.data.lights.new("sun", "SUN"))
    o.data.energy, o.data.angle, o.data.color = strength, math.radians(0.6), color
    o.rotation_euler = SUN.to_track_quat("Z", "Y").to_euler()
    scene.collection.objects.link(o)


def _air(t):
    s = t.nodes.new("ShaderNodeTexSky")
    s.sky_type = "MULTIPLE_SCATTERING"
    s.sun_disc = False
    s.sun_elevation = math.asin(SUN.z)
    s.sun_rotation = math.atan2(SUN.x, SUN.y)
    s.altitude = 50
    return s


def atmosphere(scene, strength=AIR):
    w = scene.world = bpy.data.worlds.new("sky")
    w.use_nodes = True
    t = w.node_tree
    t.links.new(_air(t).outputs[0], t.nodes["Background"].inputs[0])
    t.nodes["Background"].inputs[1].default_value = strength
    return w


def baked(scene):
    w = scene.world = bpy.data.worlds.new("sky")
    w.use_nodes = True
    t = w.node_tree
    e = t.nodes.new("ShaderNodeTexEnvironment")
    e.image = bpy.data.images.load(str(SKY), check_existing=True)
    # Below the horizon repeat the horizon itself, so the far sea dissolves into it.
    g, x, c = (t.nodes.new(k) for k in ("ShaderNodeTexCoord", "ShaderNodeSeparateXYZ", "ShaderNodeCombineXYZ"))
    up = t.nodes.new("ShaderNodeMath")
    up.operation, up.inputs[1].default_value = "MAXIMUM", 0.006
    t.links.new(g.outputs["Generated"], x.inputs[0])
    t.links.new(x.outputs[2], up.inputs[0])
    for q, src in enumerate((x.outputs[0], x.outputs[1], up.outputs[0])):
        t.links.new(src, c.inputs[q])
    t.links.new(c.outputs[0], e.inputs[0])
    # The bake covers the cloud band only; higher up the same sky continues without clouds.
    dim, rise, mix = t.nodes.new("ShaderNodeVectorMath"), t.nodes.new("ShaderNodeMapRange"), t.nodes.new("ShaderNodeMix")
    dim.operation, dim.inputs["Scale"].default_value = "SCALE", AIR
    t.links.new(_air(t).outputs[0], dim.inputs[0])
    t.links.new(x.outputs[2], rise.inputs[0])
    rise.inputs[1].default_value, rise.inputs[2].default_value = 0.60, 0.65
    mix.data_type = "RGBA"
    t.links.new(rise.outputs[0], mix.inputs["Factor"])
    t.links.new(e.outputs[0], mix.inputs[6])
    t.links.new(dim.outputs[0], mix.inputs[7])
    t.links.new(mix.outputs[2], t.nodes["Background"].inputs[0])
    # The sky lights the shaded north and east walls a little more than it shows itself to the lens.
    lp, lift = t.nodes.new("ShaderNodeLightPath"), t.nodes.new("ShaderNodeMapRange")
    # Cycles marks no ray type on sky light it samples directly, so ask for "neither camera nor glossy" instead.
    see = t.nodes.new("ShaderNodeMath")
    see.operation = "MAXIMUM"
    t.links.new(lp.outputs["Is Camera Ray"], see.inputs[0])
    t.links.new(lp.outputs["Is Glossy Ray"], see.inputs[1])
    t.links.new(see.outputs[0], lift.inputs[0])
    lift.inputs[4].default_value = SHOWN
    # Most of the extra comes from the sky opposite the sun, which only the shaded sides see.
    way, back, more = (t.nodes.new(k) for k in ("ShaderNodeTexCoord", "ShaderNodeVectorMath", "ShaderNodeMapRange"))
    back.operation = "DOT_PRODUCT"
    back.inputs[1].default_value = Vector((-SUN[0], -SUN[1], 0)).normalized()
    t.links.new(way.outputs["Generated"], back.inputs[0])
    t.links.new(back.outputs["Value"], more.inputs[0])
    more.inputs[1].default_value, more.inputs[2].default_value = -0.1, 0.7
    more.inputs[3].default_value, more.inputs[4].default_value = FILL, SHADE
    t.links.new(more.outputs[0], lift.inputs[3])
    t.links.new(lift.outputs[0], t.nodes["Background"].inputs[1])


def haze_group():
    """Colour and amount of air between the camera and a surface, from an exponential atmosphere."""
    g = bpy.data.node_groups.new("haze", "ShaderNodeTree")
    g.interface.new_socket("Shader", in_out="INPUT", socket_type="NodeSocketShader")
    a = g.interface.new_socket("Alpha", in_out="INPUT", socket_type="NodeSocketFloat")
    a.default_value = 1.0
    g.interface.new_socket("Shader", in_out="OUTPUT", socket_type="NodeSocketShader")
    N, L = g.nodes, g.links

    def m(op, *q):
        n = N.new("ShaderNodeMath")
        n.operation = op
        for s, v in zip(n.inputs, q):
            if isinstance(v, bpy.types.NodeSocket):
                L.new(v, s)
            else:
                s.default_value = v
        return n.outputs[0]
    i, o = N.new("NodeGroupInput"), N.new("NodeGroupOutput")
    geo, lp = N.new("ShaderNodeNewGeometry"), N.new("ShaderNodeLightPath")
    p, v = N.new("ShaderNodeSeparateXYZ"), N.new("ShaderNodeSeparateXYZ")
    L.new(geo.outputs["Position"], p.inputs[0])
    L.new(geo.outputs["Incoming"], v.inputs[0])
    dist = lp.outputs["Ray Length"]
    h = HAZE["scale"]
    z1 = m("MAXIMUM", p.outputs[2], 0.0)
    z0 = m("MAXIMUM", m("ADD", p.outputs[2], m("MULTIPLY", v.outputs[2], dist)), 0.0)
    dz = m("DIVIDE", m("SUBTRACT", z1, z0), h)
    near = m("LESS_THAN", m("ABSOLUTE", dz), 0.01)
    dz = m("ADD", dz, m("MULTIPLY", near, 0.02))
    mean = m("MULTIPLY", m("EXPONENT", m("DIVIDE", z0, -h)), m("DIVIDE", m("SUBTRACT", 1.0, m("EXPONENT", m("MULTIPLY", dz, -1.0))), dz))
    fog = m("SUBTRACT", 1.0, m("EXPONENT", m("MULTIPLY", m("MULTIPLY", mean, dist), -HAZE["density"])))
    fog = m("MULTIPLY", m("MULTIPLY", fog, lp.outputs["Is Camera Ray"]), i.outputs["Alpha"])
    dot = N.new("ShaderNodeVectorMath")
    dot.operation = "DOT_PRODUCT"
    L.new(geo.outputs["Incoming"], dot.inputs[0])
    dot.inputs[1].default_value = tuple(-q for q in SUN)
    lobe = m("POWER", m("MAXIMUM", m("ADD", m("MULTIPLY", dot.outputs["Value"], 0.5), 0.5), 0.0), 4.0)
    c = N.new("ShaderNodeMix")
    c.data_type = "RGBA"
    L.new(lobe, c.inputs["Factor"])
    c.inputs[6].default_value, c.inputs[7].default_value = (*HAZE["cool"], 1), (*HAZE["warm"], 1)
    e = N.new("ShaderNodeEmission")
    L.new(c.outputs[2], e.inputs[0])
    e.inputs[1].default_value = HAZE["power"]
    mix = N.new("ShaderNodeMixShader")
    L.new(fog, mix.inputs[0])
    L.new(i.outputs["Shader"], mix.inputs[1])
    L.new(e.outputs[0], mix.inputs[2])
    L.new(mix.outputs[0], o.inputs[0])
    return g


def add_haze():
    """Append the haze to every material, so soft cards, water and rock all sink into the same air."""
    g = haze_group()
    for mat in bpy.data.materials:
        t = mat.node_tree
        if not t:
            continue
        # Lamps glow but are not sampled as lights: thousands of tiny panes would starve the sun of samples,
        # and the haze itself is an emission.
        mat.cycles.emission_sampling = "NONE"
        out = next((n for n in t.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output), None)
        if not out or not out.inputs["Surface"].links:
            continue
        src = out.inputs["Surface"].links[0].from_socket
        n = t.nodes.new("ShaderNodeGroup")
        n.node_tree = g
        t.links.new(src, n.inputs["Shader"])
        node = src.node
        if node.type == "BSDF_PRINCIPLED" and node.inputs["Alpha"].links:
            t.links.new(node.inputs["Alpha"].links[0].from_socket, n.inputs["Alpha"])
        elif node.type == "MIX_SHADER" and any(l.from_node.type == "BSDF_TRANSPARENT" for q in node.inputs[1:] for l in q.links):
            clear_first = any(l.from_node.type == "BSDF_TRANSPARENT" for l in node.inputs[1].links)
            if node.inputs[0].links:
                f = node.inputs[0].links[0].from_socket
                if not clear_first:
                    inv = t.nodes.new("ShaderNodeMath")
                    inv.operation = "SUBTRACT"
                    inv.inputs[0].default_value = 1.0
                    t.links.new(f, inv.inputs[1])
                    f = inv.outputs[0]
                t.links.new(f, n.inputs["Alpha"])
            else:
                k = node.inputs[0].default_value
                n.inputs["Alpha"].default_value = k if clear_first else 1 - k
        t.links.new(n.outputs[0], out.inputs["Surface"])


def build(draft=False):
    scene = bpy.context.scene
    sun(scene)
    baked(scene) if SKY.exists() else atmosphere(scene)
    add_haze()
