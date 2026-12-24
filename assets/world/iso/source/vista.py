"""Offline still from the exported Iso meshes. Sea, atmosphere and light are studio dressing."""

import math
import sys
from pathlib import Path

import bpy
from mathutils import Vector, kdtree

KIT = Path(__file__).resolve().parents[1]
OUTPUT = KIT.parents[2] / "build/iso"
OUTPUT.mkdir(exist_ok=True, parents=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
cache = {}
shore = []


def place(name, x, y, z, scale=1, yaw=0):
    if name not in cache:
        bpy.ops.import_scene.gltf(filepath=str(KIT / (name + ".gltf")))
        cache[name] = [ob.data for ob in bpy.context.selected_objects if ob.type == "MESH"]
        for ob in list(bpy.context.selected_objects):
            bpy.data.objects.remove(ob, do_unlink=True)
    for data in cache[name]:
        ob = bpy.data.objects.new(name, data)
        scene.collection.objects.link(ob)
        ob.location = (x, y, z)
        ob.rotation_euler.z = yaw
        ob.scale = (scale,) * 3
        if z < 0.1:
            for vertex in data.vertices:
                u, v, w = vertex.co
                if abs(z + w * scale) < 0.35:
                    shore.append(
                        (
                            x + scale * (math.cos(yaw) * u - math.sin(yaw) * v),
                            y + scale * (math.sin(yaw) * u + math.cos(yaw) * v),
                            0,
                        )
                    )


place("dragon_gate", 4, 19, -0.36, 1, -0.18)
place("razor", 41, 53, -0.4, 1.14, -0.31)
place("sentinel", 54, 50, -0.27, 0.59, 1.6)
place("backbone", 40, 41, -0.03, 0.85, 0.4)
place("dipping_bluff", -41, 11, -0.4, 1.39, -0.65)
place("pine_table", -24, 33, -0.2, 0.92)
place("colonnade", -24, -1, -0.23, 0.61, 1.2)
place("backbone", -5, -6, -0.18, 0.34, -0.29)
place("tilted_ribs", 20, -9, -0.12, 1.55, 0.35)
place("storm_blocks", 23, -8, 0.01, 1.74)
for i in range(9):
    place("storm_blocks", 14 + 1.35 * i, 8 + 0.4 * i, -0.35, 0.67 + (i % 3) * 0.34, i * 2.3)
for i in (0, 1, 2, 5, 6):
    place("smuggler_cove_lod1", -117 + 68 * i, 310 + 42 * math.cos(i), -2, 1.93 + math.sin(i * 2.2), 0.31 * i)
place("pine_table_lod1", -11, -38, 1.2, 0.63)
graph = bpy.context.evaluated_depsgraph_get()


def plant(name, x, y, s, angle=0):
    hit, p, *_ = scene.ray_cast(graph, (x, y, 50), (0, 0, -1))
    if hit:
        return name, x, y, p.z - 0.09 * s, s, angle


trees = [
    plant("flag_pine", x, y, s, a)
    for x, y, s, a in [
        (-12, 21, 1.15, 0),
        (-9, 21, 0.91, 0.4),
        (-6, 20, 0.6, -0.2),
        (12, 19, 0.72, 0),
        (15, 18, 0.89, 0.23),
        (-29, 9, 1.8, 0),
        (-34, 7, 1.32, -0.45),
        (-12, -38, 1.52, 0),
    ]
]
for k in range(55):
    x = -12 + 7 * math.sin(k * 7.73)
    y = -38 + math.cos(2.14 * k) * 1.4
    trees.append(plant("seaside_daisy" if k % 3 else "dune_grass", x, y, 1.3, k * 0.55))
sys.path.insert(0, str(KIT / "source"))
from grove import grove

grove("headland", (-44, 10, 16, 9), 175, 32, True)

for t in filter(None, trees):
    place(*t)

tree = kdtree.KDTree(len(shore))
for j, p in enumerate(shore):
    tree.insert(p, j)
tree.balance()
bpy.ops.mesh.primitive_grid_add(x_subdivisions=650, y_subdivisions=640, size=172, location=(0, 28, 0))
o = bpy.context.object
o.name = "Surf"
mesh = o.data
attr = mesh.attributes.new(name="shoal", type="FLOAT", domain="POINT")
for v in mesh.vertices:
    x, y, z = v.co
    _, _, d = tree.find((x, y + 28, 0))
    attr.data[v.index].value = math.exp(-d * 0.43)
    v.co.z = (
        0.038 * math.sin(y * 1.63 + x * 0.42)
        + 0.047 * math.cos(x * 0.72 + y)
        + 0.026 * math.sin(x * 2.9 - y * 2.5)
    )
for f in mesh.polygons:
    f.use_smooth = True
mat = bpy.data.materials.new("Breaker")
mat.use_nodes = True
o.data.materials.append(mat)
graph = mat.node_tree


def node(t):
    return graph.nodes.new("ShaderNode" + t)


def wire(a, b):
    graph.links.new(a, b)


def link_math(op, a, b):
    m = node("Math")
    m.operation = op
    for i, src in enumerate((a, b)):
        if isinstance(src, float):
            m.inputs[i].default_value = src
        else:
            wire(src, m.inputs[i])
    return m.outputs[0]


def noise(scale):
    n = node("TexNoise")
    n.inputs["Scale"].default_value = scale
    n.inputs["Detail"].default_value = 6
    n.inputs["Roughness"].default_value = 0.64
    wire(pos, n.inputs[0])
    return n.outputs[0]


pos = node("NewGeometry").outputs["Position"]
shore = node("Attribute")
shore.attribute_name = "shoal"
surf = link_math("ADD", link_math("MULTIPLY", shore.outputs["Fac"], 0.65), noise(0.89))
r = node("ValToRGB")
r.color_ramp.elements[0].position = 0.27
r.color_ramp.elements[0].color = (0.008, 0.054, 0.092, 1)
r.color_ramp.elements[1].position = 1
r.color_ramp.elements[1].color = (0.89, 1, 1, 1)
for f, c in [
    (0.60, (0.011, 0.158, 0.204, 1)),
    (0.79, (0.037, 0.393, 0.428, 1)),
    (0.89, (0.12, 0.48, 0.48, 1)),
    (0.955, (0.78, 0.94, 0.95, 1)),
]:
    r.color_ramp.elements.new(f).color = c
wire(surf, r.inputs[0])
shader = graph.nodes.get("Principled BSDF")
wire(r.outputs[0], shader.inputs[0])
shader.inputs["Roughness"].default_value = 0.196
bump = node("Bump")
bump.inputs["Distance"].default_value = 0.122
bump.inputs["Strength"].default_value = 0.43
wire(noise(2.05), bump.inputs["Height"])
wire(bump.outputs[0], shader.inputs["Normal"])
bpy.ops.mesh.primitive_plane_add(size=3500, location=(0, 0, -0.16))
bpy.context.object.data.materials.append(mat)

scene.world = bpy.data.worlds.new("Evening")
scene.world.use_nodes = True
graph = scene.world.node_tree
bg = graph.nodes.get("Background")
hdr = KIT.parents[2] / "resources/qwantani_dusk_2_puresky_4k.hdr"
if hdr.exists():
    env = node("TexEnvironment")
    env.image = bpy.data.images.load(str(hdr))
    wire(env.outputs[0], bg.inputs[0])
    bg.inputs[1].default_value = 0.51
else:
    bg.inputs[0].default_value = (0.55, 0.73, 1, 1)
bpy.ops.object.light_add(type="SUN")
sun = bpy.context.object
sun.rotation_euler = Vector((-0.84, -0.54, 0.53)).to_track_quat("Z", "Y").to_euler()
sun.data.energy = 5.8
sun.data.angle = 0.122
sun.data.color = (1, 0.71, 0.48)
bpy.ops.mesh.primitive_cube_add(size=2, location=(0, 121, 41))
air = bpy.context.object
air.scale = (320, 190, 55)
fog = bpy.data.materials.new("Sea haze")
fog.use_nodes = True
graph = fog.node_tree
graph.nodes.remove(graph.nodes.get("Principled BSDF"))
scatter = node("VolumeScatter")
scatter.inputs["Density"].default_value = 0.00157
scatter.inputs["Color"].default_value = (0.67, 0.81, 1, 1)
wire(scatter.outputs[0], graph.nodes.get("Material Output").inputs["Volume"])
air.data.materials.append(fog)
bpy.ops.object.camera_add(location=(0, -59, 13.1))
cam = scene.camera = bpy.context.object
cam.rotation_euler = (Vector((4, 16, 10.5)) - cam.location).to_track_quat("-Z", "Y").to_euler()
cam.data.lens = 29
cam.data.clip_end = 2600
scene.render.engine = "CYCLES"
final = "--final" in sys.argv
scene.cycles.samples = 28 if final else 8
scene.cycles.use_denoising = True
scene.cycles.max_bounces = 4
scene.cycles.volume_bounces = 1
scene.render.resolution_x = 2200 if final else 890
scene.render.resolution_y = 1150 if final else 465
scene.render.resolution_percentage = 100
scene.view_settings.look = "AgX - Medium High Contrast"
scene.render.filepath = str(OUTPUT / "vista.png")
bpy.ops.render.render(write_still=True)
