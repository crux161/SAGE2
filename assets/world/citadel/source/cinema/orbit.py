"""The circling shot: one seamless turn around the island, rendered as numbered frames.

Blender -b --factory-startup --python-exit-code 1 -P orbit.py -- \
    [--frames 1-960] [--step 1] [--res 1920x1080] [--spp 48] [--out DIR] [--mods ...]
Frames that already exist are skipped, so an interrupted render simply resumes.
Then: ffmpeg -framerate 24 -i DIR/%04d.png -c:v libx264 -pix_fmt yuv420p -crf 16 orbit.mp4
"""
import argparse
import math
import sys
import time
from pathlib import Path

import bpy
import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import core  # noqa: E402
import stage  # noqa: E402

TURN = 960                       # frames in one full circle: 40 s at 24 frames a second
# bearing of the camera (degrees counter-clockwise from south), radius, height, target height, lens
KEYS = [
    (0, 560, 96, 70, 30),        # harbour, stair and guardians, as in the pen elevation
    (45, 600, 120, 84, 34),      # overlook, truss bridge
    (90, 640, 92, 74, 33),       # sea gate and lagoon
    (135, 690, 150, 80, 35),
    (180, 840, 210, 46, 30),     # plains and the north bridge, open sea behind
    (225, 670, 150, 86, 35),
    (270, 620, 112, 88, 35),     # west cliffs against the sun side
    (315, 570, 84, 92, 34),      # waterfall and twin spires
]


def camera(frame):
    """Eye, target and lens for a frame; periodic, so the last frame runs into the first."""
    k = np.array(KEYS, float)
    a = (frame - 1) / TURN * 360.0
    n = len(k)
    s = (a % 360) / (360 / n)
    i, t = int(s) % n, s - int(s)
    p0, p1, p2, p3 = (k[(i + q) % n, 1:] for q in (-1, 0, 1, 2))
    r, h, th, lens = 0.5 * ((2 * p1) + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t ** 2 + (3 * p1 - p0 - 3 * p2 + p3) * t ** 3)
    b = math.radians(a)
    eye = np.array([r * math.sin(b), -r * math.cos(b)])
    h = max(h, float(clearance(eye[0], eye[1])) + 36)   # above the tallest trees
    return (eye[0], eye[1], h), (0.0, 0.0, th), lens


def clearance(x, y):
    q = np.linspace(-40, 40, 9)
    X, Y = np.meshgrid(x + q, y + q)
    return core.ground(X, Y).max()


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--frames", default=f"1-{TURN}")
    a.add_argument("--step", type=int, default=1)
    a.add_argument("--mods", default=",".join(stage.MODULES))
    a.add_argument("--res", default="1920x1080")
    a.add_argument("--spp", type=int, default=48)
    a.add_argument("--out", default=str(core.OUT / "orbit"))
    o = a.parse_args(sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
    first, last = (int(q) for q in (o.frames.split("-") * 2)[:2])
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    stage.build(o.mods.split(","), False)
    cam = bpy.data.objects.new("camera", bpy.data.cameras.new("camera"))
    scene.collection.objects.link(cam)
    scene.camera = cam
    cam.data.clip_start, cam.data.clip_end = 1.0, 60000
    stage.setup(scene, *map(int, o.res.split("x")), o.spp)
    scene.render.fps, scene.frame_end = 24, TURN
    # The camera covers 4 m a frame, so near things strobe without blur. Only the camera is blurred: it is keyed for the
    # shutter to see it move, and everything else is slow enough to be left sharp, which saves memory.
    turn = None
    for q in range(first - 1, last + 2):
        stage.aim(cam, *camera(q), turn)
        turn = cam.rotation_euler.copy()
        cam.keyframe_insert("location", frame=q)
        cam.keyframe_insert("rotation_euler", frame=q)
        cam.data.keyframe_insert("lens", frame=q)
    scene.render.use_motion_blur, scene.render.motion_blur_shutter = True, 0.4
    for q in bpy.data.objects:
        if q is not cam:
            q.cycles.use_motion_blur = False
    out = Path(o.out)
    out.mkdir(parents=True, exist_ok=True)
    for f in range(first, last + 1, o.step):
        path = out / f"{f:04d}.png"
        if path.exists():
            continue
        t = time.time()
        scene.frame_set(f)
        part = out / f".{f:04d}.part.png"
        scene.render.filepath = str(part)
        bpy.ops.render.render(write_still=True)
        part.rename(path)
        print(f"RENDERED {f} {time.time() - t:.1f}s", flush=True)


if __name__ == "__main__":
    main()
