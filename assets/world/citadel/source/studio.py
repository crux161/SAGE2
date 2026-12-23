"""Blender 5.3 studio look-dev, editable .blend packaging, and Citadel Island Master vistas.

Run from repository root:
    /Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup --python-exit-code 1 \
        -P assets/world/citadel/source/studio.py [-- item1 item2 ...]
"""

import math
from pathlib import Path
import sys

import bpy
from mathutils import Vector

KIT = Path(__file__).resolve().parents[1]
OUTPUT = KIT.parents[2] / "build/citadel"
OUTPUT.mkdir(exist_ok=True, parents=True)

MODULES = [
    "citadel_curtain_wall",
    "citadel_corner_bastion",
    "citadel_twin_spire_tower",
    "citadel_crown_palace",
    "citadel_grand_stair",
    "citadel_harbor_gate",
    "citadel_underground_portal",
    "citadel_damaged_wing",
]

VISTAS = [
    "citadel_hero_vista",
    "citadel_topdown_map",
    "citadel_east_breach_vista",
]

VIEWS = {
    "citadel_curtain_wall":       (0.42, -1.0, 0.36),
    "citadel_corner_bastion":     (0.62, -1.0, 0.42),
    "citadel_twin_spire_tower":   (0.54, -1.0, 0.28),
    "citadel_crown_palace":       (0.62, -1.0, 0.38),
    "citadel_grand_stair":        (0.56, -1.0, 0.52),
    "citadel_harbor_gate":        (0.46, -1.0, 0.44),
    "citadel_underground_portal": (0.58, -1.0, 0.42),
    "citadel_damaged_wing":       (0.48, -1.0, 0.42),
}


def setup_cycles(scene, w: int, h: int, samples: int = 16):
    scene.render.engine = "CYCLES"
    scene.cycles.samples = samples
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 4
    scene.render.resolution_x = w
    scene.render.resolution_y = h
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"


def wire_materials(emissive_boost: float = 4.0):
    for obj in bpy.data.objects:
        if obj.type == "MESH":
            ca = obj.data.color_attributes
            if "_WEATHER" in ca and "WeatherMask_RGB" not in ca:
                ca["_WEATHER"].name = "WeatherMask_RGB"
    for mat in bpy.data.materials:
        if not mat.use_nodes:
            continue
        bsdf = next((n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if not bsdf:
            continue
        if mat.name == "accent_lantern":
            bsdf.inputs["Emission Strength"].default_value = emissive_boost
        elif mat.name == "accent_waterfall":
            bsdf.inputs["Emission Strength"].default_value = 0.65
        elif mat.name == "accent_ocean":
            bsdf.inputs["Coat Weight"].default_value = 0.65
            bsdf.inputs["Coat Roughness"].default_value = 0.08


def setup_maritime_sun(scene, sun_dir=(-0.72, -0.56, 0.42), energy=4.4):
    """20-24 deg crisp maritime coastal sun + cool sky fill (per OPEN_WORLD_LOOK.md Phase 1!)."""
    scene.world = bpy.data.worlds.new("MaritimeSky")
    scene.world.use_nodes = True
    nt = scene.world.node_tree
    bg = nt.nodes.get("Background")
    bg.inputs["Color"].default_value = (0.42, 0.62, 0.86, 1.0)
    bg.inputs["Strength"].default_value = 1.05

    bpy.ops.object.light_add(type="SUN")
    sun = bpy.context.object
    sun.data.energy = energy
    sun.data.color = (1.0, 0.93, 0.84)  # Crisp low-angle coastal key against cool sky fill
    sun.data.angle = 0.09
    sun.rotation_euler = Vector(sun_dir).to_track_quat("Z", "Y").to_euler()


def portrait(name: str):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    bpy.ops.import_scene.gltf(filepath=str(KIT / f"{name}.gltf"))

    col_path = KIT / f"{name}_col.gltf"
    if col_path.exists():
        col_coll = bpy.data.collections.new("Collision_Jolt")
        scene.collection.children.link(col_coll)
        before = set(bpy.data.objects)
        bpy.ops.import_scene.gltf(filepath=str(col_path))
        for o in bpy.data.objects:
            if o not in before:
                for c in list(o.users_collection):
                    c.objects.unlink(o)
                col_coll.objects.link(o)
                o.hide_render = True
                o.display_type = "WIRE"

    wire_materials(emissive_boost=3.5)
    bpy.ops.file.pack_all()
    bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT / f"{name}.blend"))

    points = [
        obj.matrix_world @ v.co
        for obj in scene.objects
        if obj.type == "MESH" and not obj.hide_render
        for v in obj.data.vertices
    ]
    min_z = min(p.z for p in points)

    setup_cycles(scene, 1024, 1024, samples=14)
    setup_maritime_sun(scene, sun_dir=(-0.78, -0.58, 0.68), energy=3.8)

    bpy.ops.mesh.primitive_plane_add(size=600, location=(0, 0, min_z - 0.05))
    fl = bpy.context.object
    fmat = bpy.data.materials.new("Studio")
    fmat.use_nodes = True
    fmat.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.28, 0.30, 0.32, 1.0)
    fmat.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.85
    fl.data.materials.append(fmat)

    bpy.ops.object.camera_add()
    cam = scene.camera = bpy.context.object
    cam.data.type = "ORTHO"
    cam.data.clip_end = 900
    view = Vector(VIEWS[name]).normalized()
    rot = view.to_track_quat("Z", "Y")
    cam.rotation_euler = rot.to_euler()
    local = [rot.inverted() @ p for p in points]
    lower = Vector(map(min, zip(*local)))
    upper = Vector(map(max, zip(*local)))
    cam.location = rot @ ((lower + upper) / 2) + 180 * view
    size = upper - lower
    cam.data.ortho_scale = 1.14 * max(size.x, size.y * scene.render.resolution_x / scene.render.resolution_y)
    scene.render.filepath = str(OUTPUT / f"{name}.png")
    bpy.ops.render.render(write_still=True)


def render_island_vistas(which: list):
    """Load meiro_citadel_island once, save packed .blend, and render all requested island vistas."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    bpy.ops.import_scene.gltf(filepath=str(KIT / "meiro_citadel_island.gltf"))
    wire_materials(emissive_boost=5.0)
    bpy.ops.file.pack_all()
    bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT / "meiro_citadel_island.blend"))

    setup_cycles(scene, 1800, 1080, samples=20)
    setup_maritime_sun(scene, sun_dir=(-0.74, -0.54, 0.44), energy=4.8)

    bpy.ops.object.camera_add()
    cam = scene.camera = bpy.context.object
    cam.data.clip_start = 1.0
    cam.data.clip_end = 4000.0

    if "citadel_hero_vista" in which:
        # Match Image 1 & Image 3 camera framing: from SW-S harbor approach looking up past the
        # foreground overlook banner, sailboat, waterfall, guardian-flanked Grand Stair, Twin-Spire
        # Watchtower on the left, Red Crown Palace in the center, and Snowy Mountain Spine behind!
        cam.data.type = "PERSP"
        cam.data.lens = 28.0
        cam.location = Vector((-138.0, -438.0, 86.0))
        target = Vector((10.0, 22.0, 108.0))
        cam.rotation_euler = (target - cam.location).to_track_quat("-Z", "Y").to_euler()
        scene.render.resolution_x = 1800
        scene.render.resolution_y = 1080
        scene.render.filepath = str(OUTPUT / "citadel_hero_vista.png")
        bpy.ops.render.render(write_still=True)

    if "citadel_topdown_map" in which:
        # Exact orthographic North-Up aerial map matching the user's hand-drawn map (Image 2)!
        cam.data.type = "ORTHO"
        cam.data.ortho_scale = 1240.0
        cam.location = Vector((10.0, 95.0, 1100.0))
        cam.rotation_euler = (0.0, 0.0, 0.0)
        scene.render.resolution_x = 1600
        scene.render.resolution_y = 1280
        scene.render.filepath = str(OUTPUT / "citadel_topdown_map.png")
        bpy.ops.render.render(write_still=True)

    if "citadel_east_breach_vista" in which:
        # Dedicated East/NE vista showcasing the Underground Ocean sea-cavern portal,
        # Eastern Lattice Truss Bridge to SE Islet, AND Zone 05 (sole damaged/breached wing)!
        cam.data.type = "PERSP"
        cam.data.lens = 34.0
        cam.location = Vector((365.0, -145.0, 148.0))
        target = Vector((82.0, 28.0, 74.0))
        cam.rotation_euler = (target - cam.location).to_track_quat("-Z", "Y").to_euler()
        scene.render.resolution_x = 1600
        scene.render.resolution_y = 1000
        scene.render.filepath = str(OUTPUT / "citadel_east_breach_vista.png")
        bpy.ops.render.render(write_still=True)


def main():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else (MODULES + VISTAS)
    island_req = [a for a in args if a in VISTAS]
    mod_req = [a for a in args if a in VIEWS]
    for name in mod_req:
        portrait(name)
    if island_req:
        render_island_vistas(island_req)


if __name__ == "__main__":
    main()
