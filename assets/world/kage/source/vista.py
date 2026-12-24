"""Offline moonlit silhouette study. No world bake or runtime dependencies."""

from math import pi
import sys
from pathlib import Path
import bpy
from mathutils import Vector

KIT = Path(__file__).resolve().parents[1]
OUTPUT = KIT.parents[2] / "build/kage"
OUTPUT.mkdir(exist_ok=True, parents=True)
sys.path.insert(0, str(KIT.parent / "iso/source"))
from grove import grove

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
cache = {}


def place(name, x, y, z=0, yaw=0):
    if name not in cache:
        bpy.ops.import_scene.gltf(filepath=str(KIT / (name + ".gltf")))
        cache[name] = [o.data for o in bpy.context.selected_objects if o.type == "MESH"]
        for o in list(bpy.context.selected_objects):
            bpy.data.objects.remove(o, do_unlink=True)
    for data in cache[name]:
        ob = bpy.data.objects.new(name, data)
        scene.collection.objects.link(ob)
        ob.location = x, y, z
        ob.rotation_euler.z = yaw


def surface(name, color, rough=0.4, emit=0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    bs = m.node_tree.nodes.get("Principled BSDF")
    bs.inputs["Base Color"].default_value = (*color, 1)
    bs.inputs["Roughness"].default_value = rough
    bs.inputs["Emission Color"].default_value = (*color, 1)
    bs.inputs["Emission Strength"].default_value = emit
    bpy.context.object.data.materials.append(m)


def block(p, s, *args):
    bpy.ops.mesh.primitive_cube_add(size=1, location=p)
    bpy.context.object.dimensions = s
    surface(*args)


def sun(direction, color, energy):
    bpy.ops.object.light_add(type="SUN")
    ob = bpy.context.object
    ob.rotation_euler = Vector(direction).to_track_quat("Z", "Y").to_euler()
    ob.data.angle = 0.16
    ob.data.energy = energy
    ob.data.color = color


place("audience_hall", 0, 22)
place("bell_tower", 0, 44)
place("moon_gate", -34, 26, 0, -pi / 10)
place("inner_residence", 35, 24, 0, -0.28)
for s in (-1, 1):
    place("watch_corner", s * 20, 15)
    place("water_pavilion", s * 24, -4, -3.08)
    place("bell_tower", s * 41, 52)
    for j in range(6):
        place("gallery", s * 14, -21 + j * 6, 0, s * -pi / 2)
        place("plaster_wall", s * (3 + 6 * j), 33)
    for j in range(3):
        place("earthen_wall", s * (23 + 6 * j), 11)
    for j in range(11):
        place("sokko_open", s * 10.4, -26 + 4 * j, 0, pi / 2)
for i in range(-2, 3):
    for j in range(11):
        place("court_paving", 4 * i, -26 + j * 4)
block((0, 0, -0.83), (32, 72, 1.28), "Causeway", (0.024, 0.026, 0.021))
block((0, 44, -0.51), (180, 65, 1), "Hillside", (0.025, 0.031, 0.029))
block((0, 0, -0.24), (300, 300, 0.08), "Moat", (0.013, 0.054, 0.058), 0.125)
block((0, -8, 0.01), (2.63, 42, 0.014), "Vermilion", (0.28, 0.006, 0.008), 0.52)
for s in (-1, 1):
    block((1.19 * s, -8, 0.019), (0.036, 42, 0.01), "Hem", (0.81, 0.39, 0.09))
    for j in range(6):
        # Hooded ground lights beside the processional walk.
        x, y = s * 3.9, -20 + 5.98 * j
        place("court_lantern", x, y)
        bpy.ops.object.light_add(type="POINT", location=(x - 0.29 * s, y, 1.08))
        light = bpy.context.object.data
        light.color = (1, 0.12, 0.032)
        light.energy = 49
        light.shadow_soft_size = 0.26
grove("outer_bank", (23, 14, 12, 4), 583, 36)
grove("west_bank", (-34, 14, 11, 5), 624, 31)
scene.world = bpy.data.worlds.new("Night")
scene.world.color = (0.021, 0.087, 0.118)
sun((-0.7, -0.4, 0.64), (1, 0.57, 0.34), 2.87)
sun((0.51, 0.73, 0.47), (0.23, 0.84, 1), 4.05)
bpy.ops.mesh.primitive_uv_sphere_add(radius=17, location=(30, 134, 57))
moon = bpy.context.object
surface("Moon", (0.63, 1, 0.77), 0.6, 4.7)
moon.visible_shadow = False
moon.visible_diffuse = False
bpy.ops.mesh.primitive_cube_add(size=2, location=(0, 28, 42))
air = bpy.context.object
air.scale = (160, 79, 46)
fog = bpy.data.materials.new("Mist")
fog.use_nodes = True
graph = fog.node_tree
graph.nodes.remove(graph.nodes.get("Principled BSDF"))
scatter = graph.nodes.new("ShaderNodeVolumeScatter")
scatter.inputs["Density"].default_value = 0.0047
scatter.inputs["Color"].default_value = (0.21, 0.68, 0.72, 1)
graph.links.new(scatter.outputs[0], graph.nodes.get("Material Output").inputs["Volume"])
air.data.materials.append(fog)

bpy.ops.object.camera_add(location=(-2.8, -25, 2.4))
cam = scene.camera = bpy.context.object
cam.rotation_euler = (Vector((0, 22, 11.4)) - cam.location).to_track_quat("-Z", "Y").to_euler()
cam.data.lens = 23
cam.data.clip_end = 900
scene.render.engine = "CYCLES"
final = "--final" in sys.argv
scene.cycles.samples = 32 if final else 6
scene.cycles.use_denoising = True
scene.cycles.max_bounces = 4
scene.cycles.volume_bounces = 1
scene.render.resolution_x = 2250 if final else 940
scene.render.resolution_y = 1320 if final else 551
scene.render.resolution_percentage = 100
scene.view_settings.look = "AgX - Medium High Contrast"
scene.render.filepath = str(OUTPUT / "vista.png")
bpy.ops.render.render(write_still=True)
