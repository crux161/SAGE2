"""Blender background stills of the actual exported files, in isolation."""

import sys
from pathlib import Path

import bpy
from mathutils import Vector

KIT = Path(__file__).resolve().parents[1]
OUTPUT = KIT.parents[2] / "build/kage"
OUTPUT.mkdir(exist_ok=True, parents=True)
VIEWS = {}
for asset in sorted(KIT.glob("*.gltf")):
    name = asset.stem.removesuffix("_lod1")
    view = (0.41, -1, 0.29)
    if name in ("bell_tower", "moon_screen", "moon_gate"):
        view = (0.23, -1, 0.135)
    if name.startswith("sokko") or name in ("court_paving", "inuyarai", "spring_rill", "kabata"):
        view = (0.55, -1, 0.72)
    if name == "kabata":
        view = (0.44, -1, 0.245)
    VIEWS[asset.stem] = view


def portrait(label):
    name = label
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    bpy.ops.import_scene.gltf(filepath=str(KIT / (name + ".gltf")))
    points = [
        obj.matrix_world @ v.co for obj in scene.objects if obj.type == "MESH" for v in obj.data.vertices
    ]
    bpy.ops.file.pack_all()
    bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT / (name + ".blend")))
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 7
    scene.cycles.transparent_max_bounces = 48
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 4
    scene.render.resolution_x = 1120
    scene.render.resolution_y = 960
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"
    scene.world = bpy.data.worlds.new("Skylight")
    scene.world.color = (0.86, 1.11, 1.42)
    bpy.ops.object.light_add(type="SUN")
    sun = bpy.context.object
    sun.data.energy = 4.1
    sun.data.color = (1, 0.91, 0.795)
    sun.data.angle = 0.115
    sun.rotation_euler = Vector((-0.83, -0.65, 0.87)).to_track_quat("Z", "Y").to_euler()
    bpy.ops.mesh.primitive_plane_add(size=900)
    bpy.context.object.location.z = min(p.z for p in points) - 0.001
    floor = bpy.data.materials.new("Studio")
    floor.diffuse_color = (0.125, 0.15, 0.16, 1)
    bpy.context.object.data.materials.append(floor)
    bpy.ops.object.camera_add()
    cam = scene.camera = bpy.context.object
    cam.data.type = "ORTHO"
    cam.data.clip_end = 1200
    view = Vector(VIEWS[label]).normalized()
    rot = view.to_track_quat("Z", "Y")
    cam.rotation_euler = rot.to_euler()
    local = [rot.inverted() @ p for p in points]
    lower = Vector(map(min, zip(*local)))
    upper = Vector(map(max, zip(*local)))
    cam.location = rot @ ((lower + upper) / 2) + 70 * view
    size = upper - lower
    cam.data.ortho_scale = (
        1.09
        * max(size.x / scene.render.resolution_x, size.y / scene.render.resolution_y)
        * max(scene.render.resolution_x, scene.render.resolution_y)
    )
    scene.render.filepath = str(OUTPUT / (label + ".png"))
    bpy.ops.render.render(write_still=True)


for view in sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else VIEWS:
    portrait(view)
