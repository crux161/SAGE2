"""Blender 5.3 offline build and review, see README for command line."""

import sys
from pathlib import Path
import bpy

sys.path.insert(0, str(Path(__file__).resolve().parent))
args = sys.argv[sys.argv.index("--") + 1 :]
mode = args[0]
final = "--final" in args
bpy.ops.wm.read_factory_settings(use_empty=True)
from atelier import scene, palette, OUT, cameras
import chambers, ritual, grotto

bpy.context.preferences.filepaths.save_version = 0
palette()
scene.name = {
    "audience": "The vacant seat",
    "veils": "Passage of veils",
    "mirror": "Mirror of the spring",
    "grotto": "Grotto of the shore",
    "threshold": "Southern threshold",
    "vigil": "Chamber of the ordeal",
    "island": "Court of the Hollow Moon",
}[mode]
if mode == "island":
    import precinct

    precinct.build()
else:
    {
        "grotto": grotto.build,
        "threshold": ritual.gallery,
        "vigil": ritual.chamber,
        "audience": chambers.hall,
        "veils": chambers.passage,
        "mirror": chambers.basin,
    }[mode]()
scene.render.engine = "CYCLES"
scene.render.image_settings.file_format = "JPEG"
scene.render.image_settings.quality = 95
scene.render.resolution_percentage = 100
scene.render.resolution_x = 2048 if final else 800
scene.render.resolution_y = 1200 if final else 470
scene.cycles.samples = (18 if mode == "island" else 32) if final else 5
scene.cycles.use_denoising = True
scene.cycles.max_bounces = 5
scene.cycles.transparent_max_bounces = 16
scene.view_settings.look = "AgX - Medium High Contrast"
scene.camera = cameras["earth"] if mode == "island" else next(iter(cameras.values()))
scene.render.filepath = "//" + scene.camera.name + ".jpg"
if final or "--save" in args:
    bpy.ops.file.pack_all()
    for area in bpy.context.screen.areas:
        if area.type == "VIEW_3D":
            area.spaces.active.region_3d.view_perspective = "CAMERA"
            area.spaces.active.overlay.show_overlays = False
            area.spaces.active.clip_end = 20000
    bpy.ops.wm.save_as_mainfile(filepath=str(OUT / (mode + ".blend")), compress=True)
for name in [a for a in args[1:] if not a.startswith("--")] or list(cameras):
    if final and mode == "island" and name not in ("earth", "sovereign", "survey", "recognition", "lagoon"):
        scene.render.resolution_x = 1440
        scene.render.resolution_y = 844
        scene.cycles.samples = 12
    elif final and mode == "island":
        scene.render.resolution_x = 2048
        scene.render.resolution_y = 1200
        scene.cycles.samples = 16
    scene.camera = cameras[name]
    scene.render.filepath = str(OUT / (name + ".jpg"))
    bpy.ops.render.render(write_still=True)
