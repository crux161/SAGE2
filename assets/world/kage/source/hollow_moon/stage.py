"""Build one set of the Castle of the Hollow Moon and render stills.

Blender -b --factory-startup --python-exit-code 1 -P assets/world/kage/source/hollow_moon/stage.py -- \
    --view survey [--mods palace,precinct] [--res 960x540] [--spp 48] [--out DIR|FILE.png] [--draft] [--clay]
--view takes a comma-separated list from plan.VIEWS (all of the same set). --cam "x,y,z,tx,ty,tz,lens" adds a view
named "cam". --mods builds only those modules under a neutral light, to look at work in progress. --clay renders
everything in one grey. --save FILE.blend keeps the scene. One render runs at a time on this machine (a lock directory).
"""
import argparse
import importlib
import math
import os
import sys
import time
from pathlib import Path

import bpy
from mathutils import Vector

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from kit import OUT, COLL, collection  # noqa: E402
import plan  # noqa: E402

LOCK = Path(os.environ.get("HOLLOW_MOON_LOCK", OUT / "render.lock"))


def aim(cam, view):
    eye, target, lens = view["eye"], view["at"], view["lens"]
    cam.location = eye
    cam.rotation_euler = (Vector(target) - Vector(eye)).to_track_quat("-Z", "Y").to_euler()
    cam.data.lens, cam.data.sensor_width, cam.data.sensor_fit = lens, 36, "HORIZONTAL"
    cam.data.shift_x, cam.data.shift_y = view.get("shift", (0, 0))
    cam.data.dof.use_dof = "focus" in view
    if "focus" in view:
        cam.data.dof.focus_distance, cam.data.dof.aperture_fstop = view["focus"]


def neutral(scene):
    """Plain light for work in progress."""
    w = scene.world = bpy.data.worlds.new("draft")
    w.use_nodes = True
    b = w.node_tree.nodes["Background"].inputs
    b[0].default_value, b[1].default_value = (0.36, 0.50, 0.60, 1), 0.55
    sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", "SUN"))
    sun.data.energy, sun.data.angle, sun.data.color = 3.6, 0.02, (1.0, 0.90, 0.76)
    sun.rotation_euler = Vector((-0.62, -0.58, 0.62)).to_track_quat("Z", "Y").to_euler()
    scene.collection.objects.link(sun)


def setup(scene, w, h, spp):
    p = bpy.context.preferences.addons["cycles"].preferences
    p.compute_device_type = "METAL"
    p.get_devices()
    for d in p.devices:
        d.use = d.type == "METAL"
    scene.render.engine = "CYCLES"
    c = scene.cycles
    c.device, c.samples, c.use_denoising, c.denoising_use_gpu = "GPU", spp, True, True
    c.max_bounces, c.diffuse_bounces, c.glossy_bounces, c.transparent_max_bounces, c.volume_bounces = 6, 3, 4, 24, 0
    c.caustics_reflective = c.caustics_refractive = False
    c.sample_clamp_direct, c.sample_clamp_indirect = 12, 5
    scene.render.resolution_x, scene.render.resolution_y = w, h
    scene.render.use_persistent_data = True
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"


class Turn:
    """Wait for the one render slot on this machine."""

    def __enter__(self):
        while True:
            try:
                LOCK.mkdir()
                return self
            except FileExistsError:
                time.sleep(1.5)

    def __exit__(self, *_):
        LOCK.rmdir()


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--view", default="survey")
    a.add_argument("--mods")
    a.add_argument("--res")
    a.add_argument("--spp", type=int, default=48)
    a.add_argument("--out", default=str(OUT / "stills"))
    a.add_argument("--cam")
    a.add_argument("--draft", action="store_true")
    a.add_argument("--clay", action="store_true")
    a.add_argument("--save")
    o = a.parse_args(sys.argv[sys.argv.index("--") + 1:])
    names = [v for v in o.view.split(",") if v]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    collection(COLL)
    if o.cam:
        q = [float(s) for s in o.cam.split(",")]
        base = dict(plan.VIEWS[names[0]])
        base.update(eye=tuple(q[:3]), at=tuple(q[3:6]), lens=q[6], shift=(0, 0))
        base.pop("focus", None)
        plan.VIEWS["cam"] = base
        names = ["cam"]
    kinds = {plan.VIEWS[v]["set"] for v in names}
    if len(kinds) != 1:
        raise SystemExit(f"these views need different sets: {kinds}")
    mods = o.mods.split(",") if o.mods else plan.SETS[kinds.pop()]
    for name in mods:
        t = time.time()
        fn = name.split(":")
        m = importlib.import_module(fn[0])
        getattr(m, fn[1] if len(fn) > 1 else "build")(draft=o.draft, view=names[0])
        print(f"BUILT {name} {time.time() - t:.1f}s", flush=True)
    if not scene.world:
        neutral(scene)
    cam = bpy.data.objects.new("camera", bpy.data.cameras.new("camera"))
    scene.collection.objects.link(cam)
    scene.camera = cam
    cam.data.clip_start, cam.data.clip_end = 0.05, 4e6
    if o.clay:
        m = bpy.data.materials.new("grey")
        m.use_nodes = True
        m.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.45, 0.45, 0.45, 1)
        scene.view_layers[0].material_override = m
    for v in names:
        view = plan.VIEWS[v]
        w, h = map(int, o.res.split("x")) if o.res else view.get("res", (1920, 1080))
        setup(scene, w, h, o.spp)
        scene.view_settings.exposure = view.get("exposure", 0.0)
        aim(cam, view)
        for m in list(sys.modules.values()):              # a set may adjust light or air for one view
            if getattr(m, "__file__", None) and Path(m.__file__).parent == HERE and hasattr(m, "before"):
                m.before(v, view, scene)
        if o.save:
            bpy.ops.wm.save_as_mainfile(filepath=str(Path(o.save).resolve()), compress=True)
        out = Path(o.out)
        out = out if out.suffix == ".png" else out / f"{v}.png"
        scene.render.filepath = str(out.resolve())
        with Turn():
            t = time.time()
            bpy.ops.render.render(write_still=True)
        print(f"RENDERED {v} {w}x{h} {time.time() - t:.1f}s -> {out}", flush=True)


if __name__ == "__main__":
    main()
