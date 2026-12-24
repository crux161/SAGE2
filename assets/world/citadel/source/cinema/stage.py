"""Build the cinematic citadel, light it, and render stills or the orbit.

Blender -b --factory-startup --python-exit-code 1 -P assets/world/citadel/source/cinema/stage.py -- \
    --view sketch [--mods terrain,architecture] [--res 960x540] [--spp 24] [--out FILE.png] [--draft]
--view takes a comma-separated list; --cam "x,y,z,tx,ty,tz,lens" adds a free camera named "cam".
"""
import argparse
import importlib
import math
import sys
import time
from pathlib import Path

import bpy
from mathutils import Vector

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import core  # noqa: E402

MODULES = ["terrain", "water", "architecture", "landmarks", "flora", "life", "look"]
# eye, target, lens (mm)
VIEWS = {
    "sketch": ((150, -430, 78), (-22, 0, 84), 30),         # the pen elevation, from the overlook side
    "painting": ((60, -560, 120), (10, 10, 88), 34),
    "stair": ((34, -292, 14), (-10, -120, 52), 28),
    "spire": ((-330, -260, 60), (-110, -70, 92), 40),
    "crown": ((-120, -330, 190), (12, 14, 140), 60),
    "wall": ((-20, -205, 60), (60, -120, 72), 35),
    "east": ((430, -60, 60), (120, 0, 70), 32),
    "north": ((-120, 620, 150), (0, 20, 80), 32),
    "west": ((-620, 60, 130), (0, 0, 80), 34),
    "plan": ((0, 40, 1500), (0, 41, 0), 45),
    "cave": ((150, -39, 6), (330, -60, 12), 20),
}


def aim(cam, eye, target, lens, previous=None):
    """`previous` is the last frame's rotation, so that a turning camera never flips by 360 degrees."""
    cam.location = eye
    cam.rotation_euler = (Vector(target) - Vector(eye)).to_track_quat("-Z", "Y").to_euler("XYZ", *([previous] if previous else []))
    cam.data.lens = lens


def default_light(scene):
    """Neutral daylight for work in progress; look.py replaces it."""
    w = scene.world = bpy.data.worlds.new("draft")
    w.use_nodes = True
    w.node_tree.nodes["Background"].inputs[0].default_value = (0.42, 0.60, 0.88, 1)
    w.node_tree.nodes["Background"].inputs[1].default_value = 0.8
    sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", "SUN"))
    sun.data.energy, sun.data.angle, sun.data.color = 4.2, 0.01, (1.0, 0.86, 0.68)
    sun.rotation_euler = Vector((-0.80, -0.62, 0.42)).to_track_quat("Z", "Y").to_euler()
    scene.collection.objects.link(sun)
    bpy.ops.mesh.primitive_plane_add(size=9000)
    m = bpy.data.materials.new("draft_sea")
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"].inputs
    b["Base Color"].default_value, b["Roughness"].default_value = (0.012, 0.075, 0.10, 1), 0.12
    bpy.context.object.data.materials.append(m)


def setup(scene, w, h, spp):
    p = bpy.context.preferences.addons["cycles"].preferences
    p.compute_device_type = "METAL"
    p.get_devices()
    for d in p.devices:
        d.use = d.type == "METAL"
    scene.render.engine = "CYCLES"
    c = scene.cycles
    c.device, c.samples, c.use_denoising, c.denoising_use_gpu = "GPU", spp, True, True
    c.max_bounces, c.diffuse_bounces, c.glossy_bounces, c.transparent_max_bounces = 5, 3, 3, 24
    c.caustics_reflective = c.caustics_refractive = False
    c.sample_clamp_direct, c.sample_clamp_indirect = 9, 6      # holds the sun's glitter on water below burn-out
    scene.render.resolution_x, scene.render.resolution_y = w, h
    scene.render.use_persistent_data = True
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look, scene.view_settings.exposure = "AgX - High Contrast", 0.15


def build(mods, draft):
    for name in mods:
        if not (HERE / f"{name}.py").exists():
            print("SKIP", name)
            continue
        t = time.time()
        importlib.import_module(name).build(draft)
        print(f"BUILT {name} {time.time() - t:.1f}s", flush=True)


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--view", default="sketch")
    a.add_argument("--mods", default=",".join(MODULES))
    a.add_argument("--res", default="960x540")
    a.add_argument("--spp", type=int, default=24)
    a.add_argument("--out", default=str(core.OUT))
    a.add_argument("--cam")
    a.add_argument("--draft", action="store_true")
    a.add_argument("--save")
    o = a.parse_args(sys.argv[sys.argv.index("--") + 1:])
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    mods = o.mods.split(",")
    build(mods, o.draft)
    if "look" not in mods or not (HERE / "look.py").exists():
        default_light(scene)
    cam = scene.camera or bpy.data.objects.new("camera", bpy.data.cameras.new("camera"))
    if cam.name not in scene.collection.all_objects:
        scene.collection.objects.link(cam)
    scene.camera = cam
    cam.data.clip_start, cam.data.clip_end = 0.5, 60000
    if o.cam:
        q = [float(s) for s in o.cam.split(",")]
        VIEWS["cam"] = (tuple(q[:3]), tuple(q[3:6]), q[6])
    setup(scene, *map(int, o.res.split("x")), o.spp)
    if o.save:
        bpy.ops.wm.save_as_mainfile(filepath=o.save, compress=True)
    for v in filter(None, o.view.split(",")):
        aim(cam, *VIEWS[v])
        out = Path(o.out)
        scene.render.filepath = str(out if out.suffix == ".png" else out / f"{v}.png")
        t = time.time()
        bpy.ops.render.render(write_still=True)
        print(f"RENDERED {v} {time.time() - t:.1f}s -> {scene.render.filepath}", flush=True)


if __name__ == "__main__":
    main()
