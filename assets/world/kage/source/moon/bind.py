"""Assemble one portable Blender document. All seven scenes remain independent."""

from pathlib import Path

import bpy

OUT = Path(__file__).resolve().parents[5] / "build/kage/moon"
bpy.ops.wm.open_mainfile(filepath=str(OUT / "island.blend"))
bpy.context.preferences.filepaths.save_version = 0
main = bpy.context.scene
main.name = "01   Court of the Hollow Moon"
names = {
    "threshold": "Door of recognition",
    "veils": "Passage of veils",
    "audience": "The vacant seat",
    "vigil": "Chamber of the ordeal",
    "grotto": "Gallery of the shallows",
    "mirror": "Mirror of the spring",
}
for i, (key, name) in enumerate(names.items(), 2):
    with bpy.data.libraries.load(str(OUT / (key + ".blend")), link=False) as (src, dst):
        assert len(src.scenes) == 1
        dst.scenes = list(src.scenes)
    scene = dst.scenes[0]
    scene.name = f"{i:02d}   {name}"
    scene.use_fake_user = True
    scene.render.filepath = "//" + key + ".jpg"
for area in bpy.context.screen.areas:
    if area.type == "VIEW_3D":
        space = area.spaces.active
        space.shading.color_type = "MATERIAL"
        space.clip_end = 20000
        space.overlay.show_overlays = False
        space.region_3d.view_perspective = "CAMERA"
bpy.data.texts.new("READ ME").write("""COURT OF THE HOLLOW MOON    /    KAGE

Use the Scene menu for six independent room and pavilion studies, plus the entire island.
Render the active camera with F12. The default viewport uses solid material colours.
The North axis is +Y. The Kirin faces the high hall from (0,0).
Scene 01 opens at the Earth camera. Scrub frames 1–480 to raise the island with the moon.
To see another view, expand 90 · Sightlines, select a View camera and set it active.
Try sovereign for the city, survey for the plan, recognition for the great stair and
strand for the beach. The active Earth camera and the moon are separate from the city.
The island and the interiors are art sets. There is no gameplay, collision or fluid solver.

Architecture and custom statuary by the Meiro project. Models from Kage, Iso and Mori.
Exterior woods grown with Citadel and ProcThreeTree. See the accompanying guide for sources.
""")
lic = Path(__file__).resolve().parents[5] / "reference/ProcThreeTree/LICENSE"
if lic.exists():
    bpy.data.texts.new("ProcThreeTree MIT").write(lic.read_text())
bpy.ops.file.pack_all()
target = OUT / "Court-of-the-Hollow-Moon.blend"
bpy.ops.wm.save_as_mainfile(filepath=str(target), compress=True)
bpy.ops.wm.open_mainfile(filepath=str(target))
assert len(bpy.data.scenes) == 7 and not bpy.data.libraries
for scene in bpy.data.scenes:
    assert scene.camera and scene.camera.name in scene.objects
    print(scene.name, len(scene.objects), scene.camera.name)
for image in bpy.data.images:
    assert image.source != "FILE" or image.packed_file, image.name
assert bpy.context.scene.camera.data.name == "earth"
bpy.context.scene.frame_set(480)
assert bpy.data.objects["Palace · level carriage"].matrix_world.translation.z > 300
print("Verified", target.stat().st_size)
