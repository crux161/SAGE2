"""Inspect an approaching corner, the side elevation and the LOD silhouette."""

from pathlib import Path
import bpy
from mathutils import Vector

KIT = Path(__file__).resolve().parents[1]
OUTPUT = KIT.parents[2] / "build/kage"
OUTPUT.mkdir(exist_ok=True, parents=True)

for label, name, eye, target, scale in [
    ("joinery", "audience_hall", (19, -19, 3.1), (10, -6, 10.5), 16.5),
    ("profile", "water_pavilion", (28, -1.5, 6), (0, 0, 6), 15.8),
    ("reduced", "water_pavilion_lod1", (28, -1.5, 6), (0, 0, 6), 15.8),
]:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    bpy.ops.import_scene.gltf(filepath=str(KIT / (name + ".gltf")))
    scene.world = bpy.data.worlds.new("Overcast")
    scene.world.color = (0.52, 0.82, 0.93)
    scene.world.use_nodes = True
    scene.world.node_tree.nodes.get("Background").inputs[0].default_value = (0.58, 0.76, 0.81, 1)
    bpy.ops.object.light_add(type="SUN")
    light = bpy.context.object
    light.data.energy = 4.0
    light.data.color = (1, 0.7, 0.48)
    light.rotation_euler = Vector((1, -0.6, 0.17)).to_track_quat("Z", "Y").to_euler()
    bpy.ops.object.camera_add(location=eye)
    cam = scene.camera = bpy.context.object
    cam.rotation_euler = (Vector(target) - Vector(eye)).to_track_quat("-Z", "Y").to_euler()
    cam.data.type = "ORTHO"
    cam.data.ortho_scale = scale
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 12
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 1000
    scene.render.resolution_y = 1000
    scene.render.resolution_percentage = 100
    scene.render.filepath = str(OUTPUT / (label + ".png"))
    bpy.ops.render.render(write_still=True)
