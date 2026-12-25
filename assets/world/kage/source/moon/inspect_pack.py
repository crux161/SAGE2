"""Re-open the seven offline scenes and test packing, bearings and lunar motion."""

from pathlib import Path
from math import degrees
import bpy
from mathutils import Vector

OUT = Path(__file__).resolve().parents[5] / "build/kage/moon"
for name in ("threshold", "vigil", "grotto", "veils", "audience", "mirror", "island"):
    bpy.ops.wm.open_mainfile(filepath=str(OUT / (name + ".blend")))
    scene = bpy.context.scene
    assert scene.camera
    assert not bpy.data.libraries
    missing = [im.name for im in bpy.data.images if im.source == "FILE" and not im.packed_file]
    assert not missing, missing
    assert all(ob.data.polygons for ob in scene.objects if ob.type == "MESH")
    print(name, len(scene.objects), "objects", len(bpy.data.images), "images")
    if name != "island":
        continue

    def obj(label):
        return scene.objects[label]

    def pos(label):
        return obj(label).matrix_world.translation

    eye = scene.camera.matrix_world.translation.copy()
    assert scene.camera.data.name == "earth"
    start = None
    up = Vector((0, 0, 1))
    for frame in (1, 120, 240, 360, 480):
        scene.frame_set(frame)
        centre = pos("Palace · level carriage")
        moon = pos("Near side")
        delta = degrees((moon - eye).angle(centre - eye))
        if start is None:
            start = delta
        assert abs(delta - start) < 0.001
        assert (obj("Palace · level carriage").matrix_world.to_quaternion() @ up - up).length < 0.0001
        assert (pos("Compass") - centre - Vector((0, 0, 0.536))).length < 0.001
        print("Frame", frame, "separation", delta, "elevation", centre.z)
    assert centre.z > 300
    scene.frame_set(1)
    kirin = obj("Kirin · witness to the succession")
    toward = pos("audience_hall") - kirin.matrix_world.translation
    toward.z = 0
    assert toward.normalized().dot(kirin.matrix_world.to_quaternion() @ Vector((0, 1, 0))) > 0.9999
    assert pos("Source stone").x > 0 and pos("Source stone").y > 0
    assert pos("Southern threshold").y < -150 and pos("Shield terrace").y > 135
    assert pos("Dragon of the eastern waters").x > 100
    print("All bearings passed")
