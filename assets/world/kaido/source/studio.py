"""Blender background stills of the actual exported files, in isolation."""
from pathlib import Path
import sys

import bpy
from mathutils import Vector

KIT = Path(__file__).resolve().parents[1]
OUTPUT = KIT.parents[2] / 'build/kaido'
OUTPUT.mkdir(exist_ok=True, parents=True)
VIEWS = {
    'yabusotetsu': (0.46, -1, 0.55),
    'dohyo': (0.54, -1, 0.33),
    'joyato': (-0.55, -1, 0.31),
    'sekisho': (-1, -0.48, 0.36),
    'sekisho_back': (1, -0.75, 0.48),
    'ishigaki_a': (0.56, -1, 0.45),
    'ishigaki_b': (-0.35, -1, 0.41),
    'ishigaki_corner': (-0.75, -1, 0.48),
    'kaidan': (0.69, -1, 0.74),
    'ichirizuka': (0.24, -1, 0.25),
}


def portrait(label):
    name = label.removesuffix('_back')
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    bpy.ops.import_scene.gltf(filepath=str(KIT / (name + '.gltf')))
    points = [obj.matrix_world @ v.co for obj in scene.objects if obj.type == 'MESH'
              for v in obj.data.vertices if v.co.z >= -0.01]
    if not label.endswith('_back'):
        bpy.ops.file.pack_all()
        bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT / (name + '.blend')))
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 12
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 4
    scene.render.resolution_x = 1728 if name == 'sekisho' else 1152
    scene.render.resolution_y = 864 if name == 'sekisho' else 1152
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.look = 'AgX - Medium High Contrast'
    scene.world = bpy.data.worlds.new('Skylight')
    scene.world.color = (1.14, 1.32, 1.64)
    bpy.ops.object.light_add(type='SUN')
    sun = bpy.context.object
    sun.data.energy = 4.1
    sun.data.color = (1, 0.91, 0.795)
    sun.data.angle = 0.115
    sun.rotation_euler = Vector((-0.87, -0.53, 0.92)).to_track_quat('Z', 'Y').to_euler()
    bpy.ops.mesh.primitive_plane_add(size=400)
    floor = bpy.data.materials.new('Studio')
    floor.diffuse_color = (0.285, 0.29, 0.285, 1)
    bpy.context.object.data.materials.append(floor)
    bpy.ops.object.camera_add()
    cam = scene.camera = bpy.context.object
    cam.data.type = 'ORTHO'
    view = Vector(VIEWS[label]).normalized()
    rot = view.to_track_quat('Z', 'Y')
    cam.rotation_euler = rot.to_euler()
    local = [rot.inverted() @ p for p in points]
    lower = Vector(map(min, zip(*local)))
    upper = Vector(map(max, zip(*local)))
    cam.location = rot @ ((lower + upper) / 2) + 40 * view
    size = upper - lower
    cam.data.ortho_scale = 1.13 * max(size.x, size.y * scene.render.resolution_x / scene.render.resolution_y)
    scene.render.filepath = str(OUTPUT / (label + '.png'))
    bpy.ops.render.render(write_still=True)


for asset in KIT.glob('*_lod1.gltf'):
    VIEWS[asset.stem] = VIEWS[asset.stem.removesuffix('_lod1')]

for view in sys.argv[sys.argv.index('--')+1:] if '--' in sys.argv else VIEWS:
    portrait(view)
