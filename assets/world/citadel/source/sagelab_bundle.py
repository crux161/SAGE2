"""Export the Meiro Citadel Island Master bundle for real SAGE·Lab Vulkan 1.3 verification.

Produces build/citadel/sagelab_bundle/ (scene.gltf + scene.bin + scene.sage_meta.json + maps/)
with Saltimbocca schema v1 metadata, LOD/Jolt collider tags, and the hero harbor-approach camera.
"""

import json
import math
from pathlib import Path
import shutil
import sys

SRC = Path(__file__).resolve().parent
KIT = SRC.parent
ROOT = KIT.parents[2]
OUT = ROOT / "build/citadel/sagelab_bundle"
sys.path.insert(0, str(SRC))

from kit import CitadelMesh
from island_master import build_concentric_megastructure, build_harbor_stairs_bridges_and_landmarks, build_terrain_and_ocean


def main():
    if OUT.exists():
        shutil.rmtree(OUT)
    (OUT / "maps").mkdir(parents=True, exist_ok=True)
    for jpg in (KIT / "maps").glob("*.jpg"):
        shutil.copy2(jpg, OUT / "maps" / jpg.name)

    m = CitadelMesh("MeiroCitadelIsland", default_mat="citadel_white", lod=0, uv_scale=1.0)
    build_terrain_and_ocean(m)
    build_concentric_megastructure(m)
    build_harbor_stairs_bridges_and_landmarks(m)

    data, views, accessors, materials, textures, images, nodes, meshes, roots = m._build_gltf_doc(
        strip_vertex_colors=True, include_colliders=False, map_prefix="maps/"
    )

    sidecar_objects = []
    for idx, nd in enumerate(nodes):
        key = f"CitadelIsland/{nd['name']}_{idx}"
        nd["extras"] = {"sage2": {"object_key": key}}
        meta = {"lod": {"tier": 0}}
        if nd["name"].endswith(".OuterRing") or nd["name"].endswith(".CrownPalace"):
            meta["collider"] = {"backend": "jolt", "shape": "convex_hull"}
        sidecar_objects.append({"object_key": key, "node": idx, "meta": meta})

    # Hero perspective camera looking from SW-S Harbor toward the Citadel & Snowy Spine (Y-up glTF)
    # Z-up eye (-125, -405, 95) -> Y-up (-125, 95, 405)
    # Z-up tgt (10, 20, 100)    -> Y-up (10, 100, -20)
    eye = (-125.0, 95.0, 405.0)
    tgt = (10.0, 100.0, -20.0)
    fwd = [tgt[i] - eye[i] for i in range(3)]
    flen = math.sqrt(sum(c * c for c in fwd))
    z_ax = [-c / flen for c in fwd]
    up = (0.0, 1.0, 0.0)
    x_ax = [up[1] * z_ax[2] - up[2] * z_ax[1],
            up[2] * z_ax[0] - up[0] * z_ax[2],
            up[0] * z_ax[1] - up[1] * z_ax[0]]
    xlen = math.sqrt(sum(c * c for c in x_ax))
    x_ax = [c / xlen for c in x_ax]
    y_ax = [z_ax[1] * x_ax[2] - z_ax[2] * x_ax[1],
            z_ax[2] * x_ax[0] - z_ax[0] * x_ax[2],
            z_ax[0] * x_ax[1] - z_ax[1] * x_ax[0]]
    cam_mat = [
        x_ax[0], x_ax[1], x_ax[2], 0.0,
        y_ax[0], y_ax[1], y_ax[2], 0.0,
        z_ax[0], z_ax[1], z_ax[2], 0.0,
        eye[0],  eye[1],  eye[2],  1.0,
    ]
    cam_i = len(nodes)
    nodes.append({
        "name": "CitadelHeroCamera",
        "camera": 0,
        "matrix": cam_mat,
        "extras": {"sage2": {"object_key": "Camera/CitadelHeroCamera"}},
    })
    sidecar_objects.append({"object_key": "Camera/CitadelHeroCamera", "node": cam_i, "meta": {}})
    roots.append(cam_i)

    doc = {
        "asset": {"version": "2.0", "generator": "Meiro Citadel SAGE·Lab Look-Dev Bundle"},
        "scene": 0,
        "scenes": [{"name": "Meiro_Citadel_Island_Master", "nodes": roots}],
        "cameras": [{"name": "CitadelHeroCamera", "type": "perspective",
                     "perspective": {"yfov": math.radians(40.0), "znear": 1.0, "zfar": 3000.0}}],
        "nodes": nodes, "meshes": meshes, "materials": materials,
        "textures": textures, "images": images,
        "accessors": accessors, "bufferViews": views,
        "buffers": [{"uri": "scene.bin", "byteLength": len(data)}],
    }
    (OUT / "scene.bin").write_bytes(data)
    (OUT / "scene.gltf").write_text(json.dumps(doc, indent=2) + "\n")

    sidecar = {
        "schema_version": 1,
        "gltf": "scene.gltf",
        "source": "Meiro_Citadel_Island_18Zone_Master",
        "coordinates": {"scene_meters_per_unit": 1.0},
        "custom_properties": {"biome": "citadel_island", "zones": 18, "damaged_zones": 1},
        "scene_meta": {"lighting_preset": "maritime_sun_22deg"},
        "objects": sidecar_objects,
        "source_warnings": [],
    }
    (OUT / "scene.sage_meta.json").write_text(json.dumps(sidecar, indent=2) + "\n")
    print(f"Exported Citadel SAGE·Lab bundle -> {OUT} ({len(nodes)} nodes, {len(meshes)} meshes, {len(materials)} materials)")


if __name__ == "__main__":
    main()
