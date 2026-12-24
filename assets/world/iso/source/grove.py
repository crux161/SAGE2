"""Shared Blender planting study. Reuse Citadel's stand dynamics and ProcThreeTree packs."""

from pathlib import Path
import csv
import sys

import bpy
import numpy as np

WORLD = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(WORLD / "citadel/source/cinema"))
import miyawaki
import trees


def grove(name, bounds, seed, years, coast=False):
    # Three planting holes per square metre before cliff and slope rejection.
    x0, y0, w, d = bounds
    rng = np.random.default_rng(seed)
    x, y = rng.random((2, round(3 * w * d)))
    x, y = x0 + w * x, y0 + d * y
    z = np.zeros_like(x)
    if coast:
        scene = bpy.context.scene
        deps = bpy.context.evaluated_depsgraph_get()
        for i in range(len(x)):
            hit, p, n, _, obj, _ = scene.ray_cast(deps, (x[i], y[i], 60), (0, 0, -1))
            if hit and obj.name.startswith("dipping_bluff") and p.z > 15 and n.z > 0.84:
                z[i] = p.z
        ok = z > 0
        x, y, z = x[ok], y[ok], z[ok]
    # Dry seaward lip giving way to sheltered soil. The palace stand has a damp margin.
    inland = (y - y0) / d
    salt = 0.98 - 0.28 * inland if coast else 0.18 - 0.1 * inland
    damp = 0.12 + 0.24 * inland if coast else 0.88 - 0.44 * inland
    soil = 0.22 + 0.31 * inland if coast else 0.7 + 0.18 * inland
    idx, kinds, h = miyawaki.wood(x, y, soil, salt, damp, seed, years)
    if not len(idx):
        raise RuntimeError("No surviving plants on " + name)
    rows = []
    available = set(trees.available())
    for i, k, height in zip(idx, kinds, h):
        species = miyawaki.NAMES[k]
        spec = miyawaki.MIX[species]
        yaw = rng.uniform(0, 2 * np.pi)
        choice = rng.normal(0, 0.22, len(spec.models))
        pack = ""
        if available.issuperset(spec.models):
            sizes = np.array([trees.crown(m)[0] for m in spec.models])
            j = np.abs(np.log(height / sizes) + choice).argmin()
            pack = spec.models[j]
            ob = bpy.data.objects.new(name + "." + pack, trees.tree(pack))
            bpy.context.scene.collection.objects.link(ob)
            ob.location = (x[i], y[i], z[i] - min(0.19, height * 0.05))
            ob.scale = (height / sizes[j],) * 3
            ob.rotation_euler.z = yaw
        rows.append(
            [
                species,
                spec.layer,
                pack,
                *[round(v, 4) for v in (x[i], y[i], z[i], height, yaw, salt[i], damp[i], soil[i])],
                seed,
                years,
            ]
        )
    out = WORLD.parents[1] / "build" / ("iso" if coast else "kage")
    with (out / (name + ".csv")).open("w", newline="") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow(
            "species layer pack x_m y_m ground_m height_m yaw_rad salt damp soil seed years".split()
        )
        writer.writerows(rows)
    print(name, len(x), "holes", len(rows), "survivors", len(set(kinds)), "species")
