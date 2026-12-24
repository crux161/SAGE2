"""Bake the sky once: real volumetric cumulus over a physical atmosphere, as an equirectangular EXR.

The clouds stand 4 to 26 km away, so a 620 m orbit hardly shifts them and one panorama serves every frame.
Blender -b --factory-startup --python-exit-code 1 -P sky_bake.py -- [WIDTH] [SAMPLES] [OUT.exr]
"""
import math
import sys
import time
from pathlib import Path

import bpy
from mathutils import Vector

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import look  # noqa: E402
import materials  # noqa: E402
import stage  # noqa: E402

TALL = 1.9          # kilometres from the base to the highest domes

STEP = 0.01             # marching step, relative to a tenth of the cloud layer's size: about 60 m; 0.01 is the least allowed


def cloud_material():
    n = materials.Nodes("cumulus")
    n.t.nodes.remove(n.bsdf)
    km = n.scaled(0.001, 0.001, 0.001)
    s = n.new("ShaderNodeSeparateXYZ")
    n.put(s.inputs[0], km)
    x, y, z = s.outputs
    flat = n.new("ShaderNodeCombineXYZ")
    n.put(flat.inputs[0], x)
    n.put(flat.inputs[1], y)
    dist = n.math("SQRT", n.math("ADD", n.math("MULTIPLY", x, x), n.math("MULTIPLY", y, y)))
    # Where clouds stand, and how tall each may grow.
    cover = n.noise(0.42, 3.0, 0.55, flat.outputs[0])
    ring = n.math("MULTIPLY", n.ramp(dist, 5.0, 9.5), n.ramp(dist, 24.0, 15.0))
    cell = n.math("MULTIPLY", n.ramp(cover, 0.545, 0.80), ring)
    # A cloud is a dome standing on a flat base; billows push its surface in and out.
    base = 0.95
    dome = n.math("MULTIPLY", n.math("SUBTRACT", 1.0, n.math("POWER", n.math("SUBTRACT", 1.0, cell), 2.4)), TALL * 0.72)      # full shoulders, no horn

    def billow(scale):
        v = n.new("ShaderNodeTexVoronoi", feature="F1")
        n.put(v.inputs["Vector"], bent)
        v.inputs["Scale"].default_value = scale
        return n.math("SUBTRACT", 0.42, v.outputs["Distance"])
    warp = n.new("ShaderNodeTexNoise")
    n.put(warp.inputs["Vector"], km)
    warp.inputs["Scale"].default_value = 1.6
    k = n.new("ShaderNodeVectorMath", operation="SCALE")
    n.put(k.inputs[0], warp.outputs["Color"])
    k.inputs["Scale"].default_value = 0.45
    add = n.new("ShaderNodeVectorMath", operation="ADD")
    n.put(add.inputs[0], km)
    n.put(add.inputs[1], k.outputs[0])
    bent = add.outputs[0]
    # Each size of head bulges in proportion to its width; more than that would tear the tops into loose scraps.
    # Broad swellings from smooth noise, then ever smaller cauliflower heads, then fraying.
    puff = n.math("ADD", n.math("MULTIPLY", n.math("SUBTRACT", n.noise(1.3, 2, 0.5, km), 0.5), 0.8), n.math("MULTIPLY", billow(2.0), 0.60))
    puff = n.math("ADD", puff, n.math("ADD", n.math("MULTIPLY", billow(4.6), 0.36), n.math("ADD", n.math("MULTIPLY", billow(10.0), 0.20), n.math("MULTIPLY", billow(23.0), 0.10))))
    puff = n.math("ADD", puff, n.math("MULTIPLY", n.math("SUBTRACT", n.noise(16.0, 5, 0.68, km), 0.5), 0.12))
    above = n.math("SUBTRACT", z, base)
    d = n.math("ADD", n.math("SUBTRACT", dome, above), n.math("SUBTRACT", puff, 0.16))
    d = n.math("MULTIPLY", n.ramp(d, 0.0, 0.05), n.ramp(cell, 0.01, 0.10))
    d = n.math("MULTIPLY", d, n.ramp(n.math("ADD", above, n.math("MULTIPLY", puff, 0.12)), 0.0, 0.10))
    v = n.new("ShaderNodeVolumeScatter")
    v.inputs["Color"].default_value = (0.995, 0.995, 0.995, 1)
    v.inputs["Anisotropy"].default_value = 0.35
    n.put(v.inputs["Density"], n.math("MULTIPLY", d, 0.020))
    out = next(q for q in n.t.nodes if q.type == "OUTPUT_MATERIAL")
    n.t.links.new(v.outputs[0], out.inputs["Volume"])
    return n.mat


def main():
    a = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    width, spp = int(a[0]) if a else 4096, int(a[1]) if len(a) > 1 else 96
    out = Path(a[2]) if len(a) > 2 else look.SKY
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    look.sun(sc, 11.0, (1.0, 0.88, 0.74))
    look.atmosphere(sc)
    bpy.ops.mesh.primitive_cube_add(size=1, location=(0, 0, 2200))
    o = bpy.context.object
    o.scale = (56000, 56000, 2700)
    o.data.materials.append(cloud_material())
    cam = bpy.data.objects.new("c", bpy.data.cameras.new("c"))
    sc.collection.objects.link(cam)
    sc.camera = cam
    cam.data.type = "PANO"
    cam.data.panorama_type = "EQUIRECTANGULAR"
    cam.data.clip_end = 1e6
    cam.location, cam.rotation_euler = (0, 0, 130), (math.pi / 2, 0, -math.pi / 2)     # +X at the image centre
    stage.setup(sc, width, width // 2, spp)
    c = sc.cycles
    c.max_bounces, c.volume_bounces, c.sample_clamp_direct, c.sample_clamp_indirect = 24, 24, 0, 0
    # March through the clouds in small steps. The default, faster method sorts space into cells and takes some cloudy
    # ones for empty, which cuts square corners and loose slabs into the clouds.
    c.volume_biased, c.volume_max_steps = True, 1024
    o.data.materials[0].cycles.volume_step_rate = STEP
    c.use_auto_tile, c.tile_size = True, 512      # volumes need little memory this way
    sc.render.image_settings.file_format = "OPEN_EXR"
    sc.render.image_settings.color_depth = "16"
    sc.render.filepath = str(out)
    # Above 42 degrees and under the horizon there are no clouds: bake the band, the rest stays plain sky.
    sc.render.use_border, sc.render.use_crop_to_border = True, False
    sc.render.border_min_x, sc.render.border_max_x = 0, 1
    sc.render.border_min_y, sc.render.border_max_y = 0.49, 0.5 + 42 / 180
    if len(a) > 4:                                 # try-out: only this part of the circle, 0 to 1
        sc.render.border_min_x, sc.render.border_max_x, sc.render.use_crop_to_border = float(a[3]), float(a[4]), True
    t = time.time()
    bpy.ops.render.render(write_still=True)
    print(f"RENDERED sky {time.time() - t:.1f}s -> {out}", flush=True)


if __name__ == "__main__":
    main()
