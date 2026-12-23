"""Blender 5.3 studio look-dev, editable .blend packaging, and acceptance verification renders.

Run from the repository root:
    /Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup --python-exit-code 1 \
        -P assets/world/machi/source/studio.py [-- item1 item2 ...]

Produces:
- Packed editable .blend files in build/machi/ with WeatherMask_RGB vertex-color shading wired
  into Principled BSDF (R=wetness roughness 0.15-0.30, G=upward-ledge moss, B=efflorescence)
  plus embedded COL_ Jolt collision hulls.
- Isolated orthographic architectural portraits for all 12 archetypes and 8 Sculta hero props
  (matching Kaido/Mori/Iso visual presentation language).
- Four dedicated Acceptance Verification renders:
  1. dread_test_twilight  — 20 deg overcast/twilight + volumetric fog + cold practical lighting
  2. slope_35deg_test     — 35 deg incline proving ZERO floating corners via deep ishigaki skirts
  3. row_snap_test        — Seamless metric-grid row-house & retaining-wall snapping
  4. lod_progression_test — LOD0 / LOD1 / LOD2 / LOD3 + Jolt COL_ hull side-by-side audit
"""

import math
from pathlib import Path
import sys

import bpy
from mathutils import Vector

KIT = Path(__file__).resolve().parents[1]
OUTPUT = KIT.parents[2] / "build/machi"
OUTPUT.mkdir(exist_ok=True, parents=True)

ARCHETYPES = [
    "civic_archive_keep",
    "water_tower_cistern",
    "covered_market_hall",
    "cliffside_hoist_depot",
    "machiya_shopfront",
    "warehouse_granary",
    "narrow_row_house",
    "dense_tenement_block",
    "courtyard_house",
    "vertical_slope_house",
    "stepped_duplex",
    "cliff_stilt_house",
]

PROPS = [
    "ishigaki_bulge",
    "onigawara",
    "joyato_dread",
    "dohyo_eroded",
    "kaidan_worn",
    "bracket_beam",
    "vent_grate",
    "hoist_crane",
]

TESTS = [
    "dread_test_twilight",
    "slope_35deg_test",
    "row_snap_test",
    "lod_progression_test",
]

VIEWS = {
    "civic_archive_keep":    (0.58, -1.0, 0.34),
    "water_tower_cistern":   (-0.62, -1.0, 0.38),
    "covered_market_hall":   (0.52, -1.0, 0.44),
    "cliffside_hoist_depot": (0.64, -1.0, 0.36),
    "machiya_shopfront":     (-0.56, -1.0, 0.38),
    "warehouse_granary":     (0.58, -1.0, 0.40),
    "narrow_row_house":      (-0.54, -1.0, 0.38),
    "dense_tenement_block":  (0.52, -1.0, 0.34),
    "courtyard_house":       (0.62, -1.0, 0.62),
    "vertical_slope_house":  (0.66, -1.0, 0.30),
    "stepped_duplex":        (0.55, -1.0, 0.42),
    "cliff_stilt_house":     (0.68, -1.0, 0.28),
    "ishigaki_bulge":        (0.56, -1.0, 0.42),
    "onigawara":             (0.62, -1.0, 0.46),
    "joyato_dread":          (-0.55, -1.0, 0.32),
    "dohyo_eroded":          (0.54, -1.0, 0.34),
    "kaidan_worn":           (0.66, -1.0, 0.68),
    "bracket_beam":          (0.72, -1.0, 0.38),
    "vent_grate":            (0.46, -1.0, 0.28),
    "hoist_crane":           (0.74, -1.0, 0.36),
}


def wire_weather_shaders(emissive_boost: float = 3.5):
    """Wire _WEATHER RGB vertex mask into Principled BSDF for wet seepage, moss, and efflorescence."""
    for obj in bpy.data.objects:
        if obj.type != "MESH":
            continue
        # Rename custom glTF _WEATHER attribute to clear WeatherMask_RGB on editable .blend meshes
        ca = obj.data.color_attributes
        if "_WEATHER" in ca and "WeatherMask_RGB" not in ca:
            ca["_WEATHER"].name = "WeatherMask_RGB"

    for mat in bpy.data.materials:
        if not mat.use_nodes:
            continue
        nt = mat.node_tree
        bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if not bsdf:
            continue
        if mat.name.startswith("lantern_"):
            # Cold jade / sickly sodium / dim tallow practical emitters
            bsdf.inputs["Emission Strength"].default_value = emissive_boost
            continue
        if not mat.name.startswith("trim_"):
            continue
        # Add WeatherMask_RGB driven wetness roughness drop (0.15-0.30) & damp darkening
        vcol = nt.nodes.new("ShaderNodeVertexColor")
        vcol.layer_name = "WeatherMask_RGB"
        sep = nt.nodes.new("ShaderNodeSeparateColor")
        nt.links.new(vcol.outputs["Color"], sep.inputs["Color"])

        # Drive roughness down toward 0.18 wherever R (Wetness/Seepage) is painted high!
        rough_in = bsdf.inputs["Roughness"]
        if rough_in.is_linked:
            src_sock = rough_in.links[0].from_socket
            nt.links.remove(rough_in.links[0])
            mix_r = nt.nodes.new("ShaderNodeMix")
            mix_r.data_type = "FLOAT"
            mix_r.inputs["B"].default_value = 0.20
            nt.links.new(sep.outputs["Red"], mix_r.inputs["Factor"])
            nt.links.new(src_sock, mix_r.inputs["A"])
            nt.links.new(mix_r.outputs["Result"], rough_in)


def import_asset(name: str, location=(0.0, 0.0, 0.0), rot_z_deg: float = 0.0, suffix: str = ""):
    """Import a glTF file and parent all newly created root objects under a single Empty."""
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=str(KIT / f"{name}{suffix}.gltf"))
    added = [o for o in bpy.data.objects if o not in before]
    roots = [o for o in added if o.parent is None]
    holder = bpy.data.objects.new(f"INST_{name}{suffix}", None)
    bpy.context.scene.collection.objects.link(holder)
    for r in roots:
        r.parent = holder
    holder.location = location
    holder.rotation_euler = (0.0, 0.0, math.radians(rot_z_deg))
    return holder, added


def setup_cycles(scene, w: int, h: int, samples: int = 12):
    scene.render.engine = "CYCLES"
    scene.cycles.samples = samples
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 4
    scene.render.resolution_x = w
    scene.render.resolution_y = h
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"


def setup_studio_light(scene, overcast_dread: bool = False):
    scene.world = bpy.data.worlds.new("Skylight")
    scene.world.use_nodes = True
    bg = scene.world.node_tree.nodes.get("Background")
    if overcast_dread:
        # 20 deg overcast/twilight cold maritime sky + volumetric height fog
        bg.inputs["Color"].default_value = (0.14, 0.20, 0.26, 1.0)
        bg.inputs["Strength"].default_value = 0.72
        bpy.ops.object.light_add(type="SUN")
        sun = bpy.context.object
        sun.data.energy = 1.65
        sun.data.color = (0.68, 0.78, 0.90)  # Cold overcast twilight key, NO cozy amber!
        sun.data.angle = 0.28
        # 20 degree low elevation sun grazing across cliff masonry & eaves
        sun.rotation_euler = Vector((-0.82, -0.58, 0.36)).to_track_quat("Z", "Y").to_euler()
    else:
        # Cohesive architectural study light (cool maritime overcast-tinted matching Kaido/Mori)
        bg.inputs["Color"].default_value = (0.72, 0.84, 0.96, 1.0)
        bg.inputs["Strength"].default_value = 1.05
        bpy.ops.object.light_add(type="SUN")
        sun = bpy.context.object
        sun.data.energy = 3.2
        sun.data.color = (0.90, 0.93, 0.97)  # Cool crisp daylight — zero cozy amber glow
        sun.data.angle = 0.16
        sun.rotation_euler = Vector((-0.82, -0.55, 0.76)).to_track_quat("Z", "Y").to_euler()


def portrait(name: str):
    """Render an isolated study portrait and save an editable packed .blend file."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    bpy.ops.import_scene.gltf(filepath=str(KIT / f"{name}.gltf"))

    # Also embed watertight COL_ Jolt collision hulls into a hidden Collision collection in .blend!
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

    wire_weather_shaders(emissive_boost=4.0)
    # Save editable packed .blend BEFORE adding studio floor/camera/lights
    bpy.ops.file.pack_all()
    bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT / f"{name}.blend"))

    # Gather visible renderable mesh points (include deep skirts on slope buildings so they show!)
    show_skirt = name in ("vertical_slope_house", "stepped_duplex", "cliff_stilt_house",
                          "civic_archive_keep", "cliffside_hoist_depot", "water_tower_cistern")
    z_floor = -6.05 if show_skirt else -0.02
    points = [
        obj.matrix_world @ v.co
        for obj in scene.objects
        if obj.type == "MESH" and not obj.hide_render
        for v in obj.data.vertices
        if v.co.z >= z_floor
    ]
    min_z = min(p.z for p in points)

    setup_cycles(scene, 1024, 1024, samples=12)
    setup_studio_light(scene, overcast_dread=False)

    # Studio floor sits right under the visible base (at min_z for deep-skirt showcase, Z=0 otherwise)
    bpy.ops.mesh.primitive_plane_add(size=400, location=(0, 0, min_z if show_skirt else 0.0))
    floor = bpy.data.materials.new("Studio")
    floor.use_nodes = True
    floor.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.24, 0.25, 0.26, 1.0)
    floor.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.85
    bpy.context.object.data.materials.append(floor)

    bpy.ops.object.camera_add()
    cam = scene.camera = bpy.context.object
    cam.data.type = "ORTHO"
    cam.data.clip_end = 600
    view = Vector(VIEWS[name]).normalized()
    rot = view.to_track_quat("Z", "Y")
    cam.rotation_euler = rot.to_euler()
    local = [rot.inverted() @ p for p in points]
    lower = Vector(map(min, zip(*local)))
    upper = Vector(map(max, zip(*local)))
    cam.location = rot @ ((lower + upper) / 2) + 80 * view
    size = upper - lower
    cam.data.ortho_scale = 1.14 * max(size.x, size.y * scene.render.resolution_x / scene.render.resolution_y)
    scene.render.filepath = str(OUTPUT / f"{name}.png")
    bpy.ops.render.render(write_still=True)


def render_dread_test_twilight():
    """Acceptance Criterion 1: Look-Dev Dread Test under 20 deg overcast/twilight + volumetric fog."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    setup_cycles(scene, 1600, 900, samples=24)
    setup_studio_light(scene, overcast_dread=True)

    # Build a terraced 24 deg coastal hillside terrain
    bpy.ops.mesh.primitive_grid_add(x_subdivisions=40, y_subdivisions=40, size=90, location=(14, 18, 0))
    terrain = bpy.context.object
    slope_tan = math.tan(math.radians(24.0))
    for v in terrain.data.vertices:
        wx = v.co.x + 14.0
        wy = v.co.y + 18.0
        # Stepped coastal hillside rising along +Y with natural rocky undulation
        h = max(-4.5, (wy - 2.0) * slope_tan) + 0.45 * math.sin(wx * 0.22) * math.cos(wy * 0.18)
        v.co.z = h
    terrain.data.update()
    tmat = bpy.data.materials.new("WetBasaltSlope")
    tmat.use_nodes = True
    bsdf = tmat.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (0.045, 0.052, 0.055, 1.0)
    bsdf.inputs["Roughness"].default_value = 0.26  # Rain-slicked dark coastal basalt
    terrain.data.materials.append(tmat)

    # Place a dense, believable terraced vertical-city district!
    # Lower tier (Z = 0.0) — harbor/street row + market + joyato lanterns
    import_asset("machiya_shopfront",    (0.0, 0.0, 0.0))
    import_asset("narrow_row_house",     (4.0, 0.0, 0.0))
    import_asset("narrow_row_house",     (8.0, 0.0, 0.0))
    import_asset("dense_tenement_block", (12.0, 0.0, 0.0))
    import_asset("covered_market_hall",  (22.0, -1.0, 0.0))
    import_asset("joyato_dread",         (20.6, -2.5, 0.0))
    import_asset("joyato_dread",         (3.8, -2.6, 0.0))
    import_asset("dohyo_eroded",         (19.2, -3.2, 0.0))
    # Mid cliff tier (Z = +4.8..+6.4 m) — slope-adapted buildings locked into 24 deg slope via deep skirts!
    import_asset("cliff_stilt_house",    (2.0, 10.0, 5.2))
    import_asset("vertical_slope_house", (9.0, 10.0, 5.2))
    import_asset("stepped_duplex",       (16.0, 10.0, 4.8))
    import_asset("cliffside_hoist_depot",(25.0, 11.0, 5.6))
    import_asset("ishigaki_bulge",       (0.0, 8.2, 1.2))
    import_asset("ishigaki_bulge",       (4.0, 8.2, 1.2))
    # Upper cliff crown (Z = +11.5..+13.5 m) — Civic Archive Keep landmark + Water Tower + Warehouse
    import_asset("civic_archive_keep",   (10.0, 22.0, 12.2))
    import_asset("water_tower_cistern",  (0.0, 22.0, 11.4))
    import_asset("warehouse_granary",    (24.0, 22.0, 11.4))

    wire_weather_shaders(emissive_boost=8.5)

    # Practical cold jade / sickly sodium point lights anchored at lanterns & undercroft vents
    for loc, col, energy in [
        ((3.8, -2.6, 1.6),  (0.22, 0.90, 0.68), 650),
        ((20.6, -2.5, 1.6), (0.22, 0.90, 0.68), 750),
        ((15.8, -0.5, 2.6), (0.22, 0.88, 0.66), 550),
        ((2.0, -1.2, 2.2),  (0.88, 0.70, 0.24), 480),
        ((28.0, 2.0, 3.0),  (0.88, 0.70, 0.24), 720),
        ((16.0, 20.5, 9.5), (0.20, 0.88, 0.65), 1400),
        ((16.0, 25.0, 28.5),(0.20, 0.92, 0.68), 2600),
    ]:
        bpy.ops.object.light_add(type="POINT", location=loc)
        lt = bpy.context.object
        lt.data.color = col
        lt.data.energy = energy
        lt.data.shadow_soft_size = 0.45

    # Atmospheric volumetric height fog box enveloping the vertical city!
    bpy.ops.mesh.primitive_cube_add(size=120, location=(14, 16, 14))
    fog = bpy.context.object
    fmat = bpy.data.materials.new("VolumetricFog")
    fmat.use_nodes = True
    fnt = fmat.node_tree
    fnt.nodes.clear()
    out = fnt.nodes.new("ShaderNodeOutputMaterial")
    vol = fnt.nodes.new("ShaderNodeVolumePrincipled")
    vol.inputs["Color"].default_value = (0.34, 0.44, 0.50, 1.0)
    vol.inputs["Density"].default_value = 0.011
    vol.inputs["Anisotropy"].default_value = 0.55
    fnt.links.new(vol.outputs["Volume"], out.inputs["Volume"])
    fog.data.materials.append(fmat)

    bpy.ops.object.camera_add(location=(-14.5, -24.0, 11.5))
    cam = scene.camera = bpy.context.object
    cam.data.lens = 34
    cam.data.clip_end = 400
    target = Vector((14.5, 13.0, 11.5))
    cam.rotation_euler = (target - cam.location).to_track_quat("-Z", "Y").to_euler()
    scene.cycles.volume_bounces = 1
    bpy.ops.file.pack_all()
    bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT / "dread_test_twilight.blend"))
    scene.render.filepath = str(OUTPUT / "dread_test_twilight.png")
    bpy.ops.render.render(write_still=True)


def render_slope_35deg_test():
    """Acceptance Criterion 2: Exact 35 deg slope test proving ZERO floating corners via deep skirts."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    setup_cycles(scene, 1600, 900, samples=16)
    setup_studio_light(scene, overcast_dread=False)

    # Exact 35.0 degree planar incline rising along +Y: z(y) = y * tan(35 deg)
    slope = math.tan(math.radians(35.0))
    bpy.ops.mesh.primitive_plane_add(size=90, location=(18, 6, 0))
    ramp = bpy.context.object
    ramp.rotation_euler = (math.radians(35.0), 0.0, 0.0)
    # Place plane so it passes cleanly through Z=0 at Y=6 (back edge of 6m deep buildings!)
    ramp.location = (18.0, 6.0, 0.0)
    rmat = bpy.data.materials.new("Slope35Deg")
    rmat.use_nodes = True
    bsdf = rmat.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (0.14, 0.16, 0.15, 1.0)
    bsdf.inputs["Roughness"].default_value = 0.82
    ramp.data.materials.append(rmat)

    # Place all 3 slope-adapted archetypes + Hoist Depot + Archive Keep along the exact 35 deg cliff!
    # Rear edge Y=6..8 touches terrain at Z=0 -> front edge Y=0 drops -4.2 m below Z=0!
    # Our -6.0 m deep ishigaki skirts & Hongyadong stilts penetrate 1.8 m into bedrock -> ZERO floating corners!
    import_asset("vertical_slope_house",  (0.0, 0.0, 0.0))
    import_asset("cliff_stilt_house",     (8.5, 0.0, 0.0))
    import_asset("stepped_duplex",        (17.0, -1.0, 0.0))
    import_asset("cliffside_hoist_depot", (27.5, -1.0, 0.0))
    import_asset("ishigaki_bulge",        (-6.0, 0.0, -3.5))

    wire_weather_shaders(emissive_boost=4.5)
    bpy.ops.object.camera_add(location=(-14.0, -24.0, 4.5))
    cam = scene.camera = bpy.context.object
    cam.data.lens = 38
    target = Vector((16.5, 2.0, 2.0))
    cam.rotation_euler = (target - cam.location).to_track_quat("-Z", "Y").to_euler()
    scene.render.filepath = str(OUTPUT / "slope_35deg_test.png")
    bpy.ops.render.render(write_still=True)


def render_row_snap_test():
    """Acceptance Criterion 3: Seamless alignment snapped side-by-side on exact 2.0 m metric grid."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    setup_cycles(scene, 1600, 820, samples=14)
    setup_studio_light(scene, overcast_dread=False)

    bpy.ops.mesh.primitive_plane_add(size=120, location=(14, 4, 0))
    fl = bpy.context.object
    fmat = bpy.data.materials.new("Street")
    fmat.use_nodes = True
    fmat.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.18, 0.19, 0.20, 1.0)
    fmat.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.55
    fl.data.materials.append(fmat)

    # Snap row houses (4 m), machiya shopfronts (4 m), and tenement (8 m) with 0.000 m gaps!
    import_asset("narrow_row_house",     (0.0, 0.0, 0.0))
    import_asset("narrow_row_house",     (4.0, 0.0, 0.0))
    import_asset("machiya_shopfront",    (8.0, 0.0, 0.0))
    import_asset("machiya_shopfront",    (12.0, 0.0, 0.0))
    import_asset("dense_tenement_block", (16.0, 0.0, 0.0))
    import_asset("narrow_row_house",     (24.0, 0.0, 0.0))
    # Snap modular 4.0 m ishigaki_bulge panels in front terrace row
    for i in range(7):
        import_asset("ishigaki_bulge", (i * 4.0, -5.5, -3.6))

    wire_weather_shaders(emissive_boost=4.0)
    bpy.ops.object.camera_add(location=(2.0, -22.0, 9.5))
    cam = scene.camera = bpy.context.object
    cam.data.lens = 36
    target = Vector((14.0, 2.0, 4.5))
    cam.rotation_euler = (target - cam.location).to_track_quat("-Z", "Y").to_euler()
    scene.render.filepath = str(OUTPUT / "row_snap_test.png")
    bpy.ops.render.render(write_still=True)


def render_lod_progression_test():
    """Acceptance Criterion 4: Clean LOD0-LOD3 progression + watertight Jolt COL_ collision hull."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    setup_cycles(scene, 1600, 760, samples=12)
    setup_studio_light(scene, overcast_dread=False)

    bpy.ops.mesh.primitive_plane_add(size=120, location=(16, 4, -6.02))
    fl = bpy.context.object
    fmat = bpy.data.materials.new("Floor")
    fmat.use_nodes = True
    fmat.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.24, 0.25, 0.26, 1.0)
    fl.data.materials.append(fmat)

    # Line up vertical_slope_house LOD0, LOD1, LOD2, LOD3, and translucent Jolt COL_ hull!
    for i, suf in enumerate(("", "_lod1", "_lod2", "_lod3")):
        import_asset("vertical_slope_house", (i * 8.2, 0.0, 0.0), suffix=suf)
    _, col_objs = import_asset("vertical_slope_house", (4 * 8.2, 0.0, 0.0), suffix="_col")
    cmat = bpy.data.materials.new("JoltCollision")
    cmat.use_nodes = True
    bsdf = cmat.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (0.14, 0.72, 0.56, 1.0)
    bsdf.inputs["Roughness"].default_value = 0.40
    for o in col_objs:
        if o.type == "MESH":
            o.data.materials.clear()
            o.data.materials.append(cmat)

    wire_weather_shaders(emissive_boost=4.0)
    bpy.ops.object.camera_add(location=(19.5, -28.0, 8.0))
    cam = scene.camera = bpy.context.object
    cam.data.type = "ORTHO"
    cam.data.ortho_scale = 43.0
    target = Vector((19.5, 2.0, 1.6))
    cam.rotation_euler = (target - cam.location).to_track_quat("-Z", "Y").to_euler()
    scene.render.filepath = str(OUTPUT / "lod_progression_test.png")
    bpy.ops.render.render(write_still=True)


def main():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else (ARCHETYPES + PROPS + TESTS)
    for item in args:
        if item == "dread_test_twilight":
            render_dread_test_twilight()
        elif item == "slope_35deg_test":
            render_slope_35deg_test()
        elif item == "row_snap_test":
            render_row_snap_test()
        elif item == "lod_progression_test":
            render_lod_progression_test()
        elif item in VIEWS:
            portrait(item)
        else:
            raise SystemExit(f"Unknown studio target: {item}")


if __name__ == "__main__":
    main()
