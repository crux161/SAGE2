"""Small Blender workshop for the Hollow Moon. Coordinates in metres, north along Y."""

from pathlib import Path
from math import tau, sin, cos
import bpy
from mathutils import Vector

KIT = Path(__file__).resolve().parents[2]
OUT = KIT.parents[2] / "build/kage/moon"
OUT.mkdir(exist_ok=True, parents=True)
scene = bpy.context.scene
materials = {}
cache = {}
groups = {}
cameras = {}


def group(name):
    global collection
    if name not in groups:
        groups[name] = bpy.data.collections.new(name)
        scene.collection.children.link(groups[name])
    collection = groups[name]
    return collection


def link(name, data, loc=(0, 0, 0)):
    ob = bpy.data.objects.new(name, data)
    collection.objects.link(ob)
    ob.location = loc
    return ob


def paint(name, rgb, rough=0.45, metal=0, emit=0, grain=0, bump=0.08):
    mat = bpy.data.materials.new(name)
    materials[name] = mat
    mat.diffuse_color = (*rgb, 1)
    mat.use_nodes = True
    graph = mat.node_tree
    shader = graph.nodes.get("Principled BSDF")
    shader.inputs["Roughness"].default_value = rough
    shader.inputs["Metallic"].default_value = metal
    shader.inputs["Base Color"].default_value = (*rgb, 1)
    if emit:
        shader.inputs["Emission Color"].default_value = (*rgb, 1)
        shader.inputs["Emission Strength"].default_value = emit
    if grain:
        tex = graph.nodes.new("ShaderNodeTexCoord")
        noise = graph.nodes.new("ShaderNodeTexNoise")
        noise.inputs["Scale"].default_value = grain
        noise.inputs["Detail"].default_value = 5
        noise.inputs["Roughness"].default_value = 0.71
        graph.links.new(tex.outputs["Object"], noise.inputs[0])
        ramp = graph.nodes.new("ShaderNodeValToRGB")
        a, b = ramp.color_ramp.elements
        a.position = 0.25
        b.position = 0.76
        a.color = (*(v * 0.46 for v in rgb), 1)
        b.color = (*(v * 1.37 for v in rgb), 1)
        graph.links.new(noise.outputs[0], ramp.inputs[0])
        graph.links.new(ramp.outputs[0], shader.inputs["Base Color"])
        bn = graph.nodes.new("ShaderNodeBump")
        bn.inputs["Strength"].default_value = bump
        bn.inputs["Distance"].default_value = 0.16 / grain
        graph.links.new(noise.outputs[0], bn.inputs["Height"])
        graph.links.new(bn.outputs[0], shader.inputs["Normal"])
        for node, x, y in ((tex, -1000, 0), (noise, -800, 0), (ramp, -530, 200), (bn, -500, -200)):
            node.location = (x, y)
    return mat


def palette():
    paint("ink", (0.013, 0.021, 0.027), 0.28, 0.22, grain=3)
    paint("void", (0.002, 0.002, 0.003), 0.82)
    paint("blackwood", (0.054, 0.026, 0.029), 0.31, grain=6)
    paint("oxblood", (0.24, 0.028, 0.013), 0.29, 0.14, grain=6)
    paint("gilt", (0.83, 0.45, 0.123), 0.27, 0.81, grain=9)
    paint("brass", (0.42, 0.19, 0.051), 0.39, 0.75, grain=3)
    paint("jade", (0.029, 0.18, 0.163), 0.32, 0.46, grain=3)
    paint("celadon", (0.37, 0.63, 0.54), 0.25, 0.2, grain=4)
    paint("silk", (0.35, 0.008, 0.012), 0.89, grain=23).node_tree.nodes.get("Principled BSDF").inputs[
        "Specular IOR Level"
    ].default_value = 0.09
    paint("ember", (1, 0.156, 0.028), emit=6)
    paint("flame", (1, 0.50, 0.15), emit=11)
    paint("moon", (0.51, 0.97, 0.91), emit=3.6)
    paint("bone", (0.79, 0.72, 0.49), 0.5, grain=5)
    paint("paper", (0.79, 0.51, 0.23), 0.61, emit=0.34, grain=6)
    paint("slate", (0.095, 0.124, 0.136), 0.51, grain=2, bump=0.31)
    paint("stone", (0.42, 0.42, 0.36), 0.61, grain=1.8, bump=0.42)
    paint("ash", (0.22, 0.24, 0.23), 0.63, grain=1.8, bump=0.43)
    paint("mirror", (0.018, 0.065, 0.083), 0.075, 0.47, grain=1.7, bump=0.039)


def mesh(name, verts, faces, material, smooth=False):
    data = bpy.data.meshes.new(name)
    data.from_pydata(verts, [], faces)
    data.materials.append(materials[material])
    if smooth:
        data.polygons.foreach_set("use_smooth", [True] * len(data.polygons))
    data.update()
    return link(name, data)


class Work:
    """Batch details by material. Each assembly can be moved as one empty."""

    def __init__(self, name):
        self.name = name
        self.parts = {}

    def put(self, mat, vertices, faces, smooth=False):
        v, f = self.parts.setdefault((mat, smooth), ([], []))
        offset = len(v)
        v.extend(vertices)
        f.extend(tuple(i + offset for i in face) for face in faces)

    def finish(self, loc=(0, 0, 0), yaw=0, scale=1, bevel=0):
        parent = link(self.name, None, loc)
        parent.empty_display_size = 0.22
        parent.rotation_euler.z = yaw
        parent.scale = (scale,) * 3
        for (mat, smooth), (v, f) in self.parts.items():
            ob = mesh(self.name + " · " + mat, v, f, mat, smooth)
            ob.parent = parent
            if bevel and not smooth:
                mod = ob.modifiers.new("Worn arrises", "BEVEL")
                mod.width = bevel
                mod.segments = 2
                mod.harden_normals = True
        self.parts.clear()
        return parent

    def loft(self, mat, rings, smooth=True, closed=False, cap=True):
        n = len(rings[0])
        h = len(rings)
        faces = []
        for j in range(h if closed else h - 1):
            a, b = j * n, (j + 1) % h * n
            for i in range(n):
                k = (i + 1) % n
                faces.append((a + i, a + k, b + k, b + i))
        if cap and not closed:
            faces.extend([tuple(reversed(range(n))), tuple(range((h - 1) * n, h * n))])
        self.put(mat, [p for row in rings for p in row], faces, smooth)

    def box(self, mat, x, y, z, w, d, h, ang=0):
        c, s = cos(ang), sin(ang)
        self.loft(
            mat,
            [
                [
                    (x + c * i * w / 2 - s * j * d / 2, y + c * j * d / 2 + s * i * w / 2, z + k * h)
                    for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))
                ]
                for k in (0, 1)
            ],
            False,
        )

    def rod(self, mat, path, r, n=9, closed=False, smooth=True):
        pts = list(map(Vector, path))
        rings = []
        u = None
        for j, p in enumerate(pts):
            t = (
                pts[(j + 1) % len(pts) if closed else min(j + 1, len(pts) - 1)]
                - pts[j - 1 if closed else max(0, j - 1)]
            ).normalized()
            if u is None or abs(u.dot(t)) > 0.995:
                u = Vector((0, 0, 1)) if abs(t.z) < 0.92 else Vector((1, 0, 0))
            v = t.cross(u).normalized()
            u = v.cross(t)
            a = r[j] if type(r) == list else r
            h, w = a if type(a) == tuple else (a, a)
            rings.append(
                [tuple(p + u * (h * cos(i * tau / n)) + v * (w * sin(i * tau / n))) for i in range(n)]
            )
        self.loft(mat, rings, smooth, closed)

    def ball(self, mat, p, r, n=16, tilt=0):
        x, y, z = p
        rx, ry, rz = r if type(r) == tuple else (r,) * 3
        rings = []
        for j in range(n // 2 + 1):
            a = 3.139 * (j / (n // 2) - 0.5)
            ring = []
            for i in range(n):
                b = tau * i / n
                u = ry * cos(a) * sin(b)
                v = rz * sin(a)
                ring.append(
                    (
                        x + rx * cos(a) * cos(b),
                        y + u * cos(tilt) - v * sin(tilt),
                        z + v * cos(tilt) + u * sin(tilt),
                    )
                )
            rings.append(ring)
        self.loft(mat, rings)

    def ring(self, mat, p, r, width, vertical=False, n=64, arc=(0, tau), stretch=1):
        x, y, z = p
        closed = arc == (0, tau)
        pts = []
        for i in range(n if closed else n + 1):
            a = arc[0] + (arc[1] - arc[0]) * i / n
            q = r * sin(a) * stretch
            pts.append((x + r * cos(a), y if vertical else y + q, z + q if vertical else z))
        self.rod(mat, pts, width, 7, closed)

    def disc(self, mat, p, r, h, vertical=False, n=64):
        x, y, z = p
        self.rod(mat, [p, (x, y + h, z) if vertical else (x, y, z + h)], r, n, smooth=False)


def place(name, x, y, z=0, yaw=0, scale=1, kit=KIT):
    if name not in cache:
        bpy.ops.object.select_all(action="DESELECT")
        bpy.ops.import_scene.gltf(filepath=str(kit / (name + ".gltf")))
        cache[name] = [o.data for o in bpy.context.selected_objects if o.type == "MESH"]
        for ob in list(bpy.context.selected_objects):
            bpy.data.objects.remove(ob, do_unlink=True)
    root = link(name, None, (x, y, z))
    root.rotation_euler.z = yaw
    root.scale = (scale,) * 3
    root.empty_display_size = 0.4
    for data in cache[name]:
        ob = link(data.name, data)
        ob.parent = root
    return root


def aim(ob, target):
    ob.rotation_euler = (Vector(target) - ob.location).to_track_quat("-Z", "Y").to_euler()


def camera(name, eye, target, lens=36, ortho=None):
    group("90 · Sightlines")
    ob = link("View · " + name, bpy.data.cameras.new(name), eye)
    aim(ob, target)
    ob.data.clip_end = 20000
    ob.data.lens = lens
    if ortho:
        ob.data.type = "ORTHO"
        ob.data.ortho_scale = ortho
    cameras[name] = ob
    return ob


def light(name, p, color, power, size, target=None, sun=False):
    kind = "SUN" if sun else "AREA" if target else "POINT"
    data = bpy.data.lights.new(name, kind)
    ob = link(name, data, p)
    data.color = color
    data.energy = power
    if target:
        aim(ob, target)
    if sun:
        data.angle = size
    elif target:
        data.size = size
    else:
        data.shadow_soft_size = size
    return ob


def sky(color):
    scene.world = bpy.data.worlds.new("Vault")
    scene.world.use_nodes = True
    graph = scene.world.node_tree
    bg = graph.nodes.get("Background")
    bg.inputs[0].default_value = (*color, 1)
    return graph, bg
