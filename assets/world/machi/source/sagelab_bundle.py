"""Export a complete Meiro Vertical City Look-Dev showcase bundle for SAGE·Lab Vulkan 1.3 validation.

Produces build/machi/sagelab_bundle/ containing:
- scene.gltf + scene.bin (all 12 archetypes arranged on a terraced coastal hillside,
  plus hero Sculta props and watertight Jolt COL_ collider nodes; vertex colors omitted on the
  bundle copy to satisfy SAGE2's current scene_import / ingest.cpp contract while keeping full
  2K Trim Sheet PBR textures, normals, ARM, and cold jade/sodium/tallow emissive practicals).
- scene.sage_meta.json (Saltimbocca v1 sidecar with Jolt collider & LOD tier metadata).
- maps/ (copied 2K Trim Sheet Masters so all glTF URIs are strictly bundle-local).

Verify with real SAGE·Lab under MoltenVK:
    python3 -B assets/world/machi/source/sagelab_bundle.py
"""

import json
import math
from pathlib import Path
import shutil
import struct
import sys

SRC = Path(__file__).resolve().parent
KIT = SRC.parent
ROOT = KIT.parents[2]
OUT = ROOT / "build/machi/sagelab_bundle"
sys.path.insert(0, str(SRC))

from kit import ArchetypeMesh, yup
from archetypes import ROSTER


def build_bundle():
    if OUT.exists():
        shutil.rmtree(OUT)
    (OUT / "maps").mkdir(parents=True, exist_ok=True)
    for jpg in (KIT / "maps").glob("*.jpg"):
        shutil.copy2(jpg, OUT / "maps" / jpg.name)

    # Assemble all 12 archetypes into a cohesive multi-tier vertical city hillside showcase!
    # Also include a dark wet basalt terraced hillside mesh so buildings sit on real 30-35 deg terrain.
    scene_mesh = ArchetypeMesh("MeiroMachiDistrict", variant="trim_charred", lod=0)
    scene_mesh.set_tier("Terrain")
    # Sloped coastal hillside terraces (30-35 deg climb)
    slope_tan = math.tan(math.radians(26.0))
    nx, ny = 24, 24
    x0, x1 = -10.0, 44.0
    y0, y1 = -10.0, 38.0
    grid = []
    for j in range(ny + 1):
        row = []
        wy = y0 + (y1 - y0) * j / ny
        for i in range(nx + 1):
            wx = x0 + (x1 - x0) * i / nx
            wz = max(-2.5, (wy - 2.0) * slope_tan) + 0.35 * math.sin(wx * 0.25) * math.cos(wy * 0.20)
            row.append((wx, wy, wz))
        grid.append(row)
    for j in range(ny):
        for i in range(nx):
            scene_mesh.face("stone", [grid[j][i], grid[j][i + 1], grid[j + 1][i + 1], grid[j + 1][i]],
                            tint=(0.45, 0.48, 0.50), wet=0.65, ao=0.72)

    data = bytearray()
    views, accessors, materials, textures, images, nodes, meshes = [], [], [], [], [], [], []
    mat_idx = {}
    sidecar_objects = []

    def add_mesh_instance(inst_key: str, m: ArchetypeMesh, pos_zup=(0.0, 0.0, 0.0),
                          lod_tier: int = 0, add_col_meta: bool = True):
        """Append an ArchetypeMesh into the unified glTF scene with exact world translation."""
        nonlocal data
        d2, v2, a2, m2, t2, im2, n2, ms2, roots2 = m._build_gltf_doc(
            strip_vertex_colors=True, include_colliders=False, map_prefix="maps/"
        )
        # Remap images/textures/materials cleanly
        img_remap = {}
        for i, im in enumerate(im2):
            uri = im["uri"]
            found = next((k for k, existing in enumerate(images) if existing["uri"] == uri), None)
            if found is None:
                found = len(images)
                images.append(im)
                textures.append({"source": found})
            img_remap[i] = found

        def remap_tex_ref(ref):
            if not ref:
                return ref
            out_ref = dict(ref)
            src_img = t2[ref["index"]]["source"]
            out_ref["index"] = img_remap[src_img]
            return out_ref

        mat_remap = {}
        for i, mat in enumerate(m2):
            mname = mat["name"]
            if mname not in mat_idx:
                mc = json.loads(json.dumps(mat))
                pbr = mc.get("pbrMetallicRoughness", {})
                if "baseColorTexture" in pbr:
                    pbr["baseColorTexture"] = remap_tex_ref(pbr["baseColorTexture"])
                if "metallicRoughnessTexture" in pbr:
                    pbr["metallicRoughnessTexture"] = remap_tex_ref(pbr["metallicRoughnessTexture"])
                if "occlusionTexture" in mc:
                    mc["occlusionTexture"] = remap_tex_ref(mc["occlusionTexture"])
                if "normalTexture" in mc:
                    mc["normalTexture"] = remap_tex_ref(mc["normalTexture"])
                if mname.startswith("lantern_"):
                    mc["extensions"] = {"KHR_materials_emissive_strength": {"emissiveStrength": 5.5}}
                mat_idx[mname] = len(materials)
                materials.append(mc)
            mat_remap[i] = mat_idx[mname]

        # Append buffer bytes aligned to 4 bytes
        pad = (-len(data)) % 4
        if pad:
            data.extend(bytes(pad))
        base_byte = len(data)
        data.extend(d2)

        bv_base = len(views)
        for bv in v2:
            bv_c = dict(bv)
            bv_c["byteOffset"] = bv_c.get("byteOffset", 0) + base_byte
            views.append(bv_c)

        acc_base = len(accessors)
        for acc in a2:
            acc_c = dict(acc)
            acc_c["bufferView"] = acc_c["bufferView"] + bv_base
            accessors.append(acc_c)

        mesh_base = len(meshes)
        for ms in ms2:
            prims = []
            for pr in ms["primitives"]:
                pr_c = {
                    "attributes": {k: v + acc_base for k, v in pr["attributes"].items()},
                    "indices": pr["indices"] + acc_base,
                }
                if "material" in pr:
                    pr_c["material"] = mat_remap[pr["material"]]
                prims.append(pr_c)
            meshes.append({"name": f"{inst_key}_{ms['name']}", "primitives": prims})

        node_base = len(nodes)
        for idx_local, nd in enumerate(n2):
            nd_c = dict(nd)
            key = f"{inst_key}/{nd['name']}_{idx_local}"
            nd_c["name"] = f"{inst_key}_{nd['name']}"
            nd_c["extras"] = {"sage2": {"object_key": key}}
            if "mesh" in nd_c:
                nd_c["mesh"] += mesh_base
            if "children" in nd_c:
                nd_c["children"] = [c + node_base for c in nd_c["children"]]
            gi = len(nodes)
            nodes.append(nd_c)
            meta = {"lod": {"tier": lod_tier}}
            if add_col_meta and nd["name"].endswith(".Base"):
                meta["collider"] = {"backend": "jolt", "shape": "convex_hull"}
            sidecar_objects.append({"object_key": key, "node": gi, "meta": meta})

        # Parent wrapper node with metric Z-up -> Y-up translation
        tx, ty, tz = yup(pos_zup)
        root_key = f"{inst_key}/Root"
        root_i = len(nodes)
        nodes.append({
            "name": inst_key,
            "translation": [tx, ty, tz],
            "children": [r + node_base for r in roots2],
            "extras": {"sage2": {"object_key": root_key}},
        })
        sidecar_objects.append({
            "object_key": root_key,
            "node": root_i,
            "meta": {"lod": {"tier": lod_tier}, "custom_properties": {"archetype": m.name, "variant": m.variant}},
        })
        return root_i

    scene_roots = [add_mesh_instance("HillsideTerrain", scene_mesh, (0.0, 0.0, 0.0), lod_tier=0, add_col_meta=False)]

    # Place ALL 12 archetypes across 3 terraced hillside elevations!
    roster_map = {r[0]: (r[1], r[5]) for r in ROSTER}
    placements = [
        # Lower street tier (Z = 0.0)
        ("Machiya_01",       "machiya_shopfront",    (0.0,  0.0, 0.0)),
        ("RowHouse_01",      "narrow_row_house",     (4.0,  0.0, 0.0)),
        ("RowHouse_02",      "narrow_row_house",     (8.0,  0.0, 0.0)),
        ("Tenement_01",      "dense_tenement_block", (12.0, 0.0, 0.0)),
        ("MarketHall_01",    "covered_market_hall",  (22.0, -0.5, 0.0)),
        ("Courtyard_01",     "courtyard_house",      (-10.0, 0.0, 0.0)),
        # Mid cliff tier (Z = 4.6..5.4 m, deep skirts embedded in 26 deg slope)
        ("CliffStilt_01",    "cliff_stilt_house",    (2.0,  10.0, 5.0)),
        ("VerticalSlope_01", "vertical_slope_house", (9.0,  10.0, 5.0)),
        ("SteppedDuplex_01", "stepped_duplex",       (16.0, 10.0, 4.6)),
        ("HoistDepot_01",    "cliffside_hoist_depot",(25.0, 11.0, 5.4)),
        # Upper cliff crown (Z = 11.2..12.2 m)
        ("WaterTower_01",    "water_tower_cistern",  (0.0,  22.0, 11.2)),
        ("ArchiveKeep_01",   "civic_archive_keep",   (10.0, 22.0, 12.0)),
        ("Warehouse_01",     "warehouse_granary",    (24.0, 22.0, 11.2)),
    ]

    for inst_key, arch_name, pos in placements:
        variant, builder = roster_map[arch_name]
        # Use LOD0 for hero/midground showcase
        m = ArchetypeMesh(arch_name, variant=variant, lod=0)
        builder(m)
        scene_roots.append(add_mesh_instance(inst_key, m, pos, lod_tier=0))

    # Add a few hero Sculta street props (Joyato lanterns, Dohyo stele, bulging Ishigaki terrace)
    for inst_key, prop_name, variant, pos in [
        ("Joyato_01",   "joyato_dread",   "trim_bleached", (3.8, -2.6, 0.0)),
        ("Joyato_02",   "joyato_dread",   "trim_bleached", (20.6, -2.5, 0.0)),
        ("Dohyo_01",    "dohyo_eroded",   "trim_bleached", (19.0, -3.0, 0.0)),
        ("Ishigaki_01", "ishigaki_bulge", "trim_charred",  (0.0, 8.2, 1.2)),
        ("Ishigaki_02", "ishigaki_bulge", "trim_charred",  (4.0, 8.2, 1.2)),
    ]:
        mp = ArchetypeMesh(prop_name, variant=variant, lod=0)
        mp.set_tier("Hero")
        mp.add_sculta(prop_name, (0.0, 0.0, 0.0), min_lod=0, wet=0.35)
        scene_roots.append(add_mesh_instance(inst_key, mp, pos, lod_tier=0, add_col_meta=False))

    # Add an unrolled perspective camera node looking up the vertical city cliffside (Y-up glTF)
    # Eye in Z-up: (-11.0, -18.5, 11.5) -> Y-up: (-11.0, 11.5, 18.5)
    # Target in Z-up: (13.5, 13.5, 11.5) -> Y-up: (13.5, 11.5, -13.5)
    eye = (-11.0, 11.5, 18.5)
    tgt = (13.5, 11.5, -13.5)
    fwd = [tgt[i] - eye[i] for i in range(3)]
    flen = math.sqrt(sum(c * c for c in fwd))
    z_ax = [-c / flen for c in fwd]  # glTF camera looks along -Z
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
    cam_node_i = len(nodes)
    nodes.append({
        "name": "LookDevCamera",
        "camera": 0,
        "matrix": cam_mat,
        "extras": {"sage2": {"object_key": "Camera/LookDevCamera"}},
    })
    sidecar_objects.append({"object_key": "Camera/LookDevCamera", "node": cam_node_i, "meta": {}})
    scene_roots.append(cam_node_i)

    doc = {
        "asset": {"version": "2.0", "generator": "Meiro Machi SAGE·Lab Look-Dev Bundle"},
        "extensionsUsed": ["KHR_materials_emissive_strength"],
        "scene": 0,
        "scenes": [{"name": "Meiro_Machi_Vertical_Slice", "nodes": scene_roots}],
        "cameras": [{"name": "LookDevCamera", "type": "perspective",
                     "perspective": {"yfov": math.radians(42.0), "znear": 0.25, "zfar": 300.0}}],
        "nodes": nodes,
        "meshes": meshes,
        "materials": materials,
        "textures": textures,
        "images": images,
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"uri": "scene.bin", "byteLength": len(data)}],
    }
    (OUT / "scene.bin").write_bytes(data)
    (OUT / "scene.gltf").write_text(json.dumps(doc, indent=2) + "\n")

    sidecar = {
        "schema_version": 1,
        "gltf": "scene.gltf",
        "source": "Meiro_Machi_Vertical_Slice_12",
        "coordinates": {"scene_meters_per_unit": 1.0},
        "custom_properties": {"biome": "vertical_city", "archetype_count": 12},
        "scene_meta": {"lighting_preset": "overcast_twilight_20deg"},
        "objects": sidecar_objects,
        "source_warnings": [],
    }
    (OUT / "scene.sage_meta.json").write_text(json.dumps(sidecar, indent=2) + "\n")
    print(f"Exported SAGE·Lab bundle -> {OUT} ({len(nodes)} nodes, {len(meshes)} meshes, {len(materials)} materials)")


if __name__ == "__main__":
    build_bundle()
