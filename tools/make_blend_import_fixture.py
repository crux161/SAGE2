# SPDX-License-Identifier: Apache-2.0
"""Run inside Blender; generate original static scene assets for import checks."""
from pathlib import Path
import sys
import bpy

directory=Path(sys.argv[sys.argv.index("--")+1]).resolve()
directory.mkdir(parents=True,exist_ok=True)
bpy.ops.object.select_all(action="SELECT")
bpy.ops.object.delete(use_global=False)
parent=bpy.data.objects.new("IslandRoot",None)
bpy.context.scene.collection.objects.link(parent)
parent.location=(2,1,0)
parent.rotation_euler=(0,0,0.4)
parent.scale=(2,1,0.5)
materials=[]
for name,color in (("Red",(0.8,0.1,0.05,1)),("Blue",(0.05,0.1,0.8,1))):
    material=bpy.data.materials.new(name)
    material.use_nodes=True
    material.node_tree.nodes.get("Principled BSDF").inputs["Base Color"].default_value=color
    materials.append(material)
bpy.ops.mesh.primitive_cube_add()
cube=bpy.context.object
cube.name="COL_TwoMaterial"
cube.parent=parent
cube.location=(1,0,0)
cube.scale=(0.7,1.2,0.8)
cube.keyframe_insert(data_path="location",frame=1)
cube.location.z=0.25
cube.keyframe_insert(data_path="location",frame=10)
bpy.context.scene.frame_set(10)
for material in materials: cube.data.materials.append(material)
for polygon in cube.data.polygons: polygon.material_index=polygon.index%2
cube["mass"]=4.0
cube["gameplay_tag"]="cloth_rest_asset"
cube["private_property"]="must not be hydrated"
instance=cube.copy()
instance.name="LOD2_Instance"
instance.animation_data_clear()
bpy.context.scene.collection.objects.link(instance)
instance.parent=parent
instance.location=(-1,2,0)
marker=bpy.data.objects.new("Marker",None)
bpy.context.scene.collection.objects.link(marker)
marker.parent=cube
marker.location=(0,0,2)
bpy.ops.mesh.primitive_cube_add(location=(-2,-2,0))
procedural=bpy.context.object
procedural.name="ProceduralProp"
material=bpy.data.materials.new("Procedural")
material.use_nodes=True
noise=material.node_tree.nodes.new("ShaderNodeTexNoise")
material.node_tree.links.new(noise.outputs["Color"],material.node_tree.nodes.get("Principled BSDF").inputs["Base Color"])
procedural.data.materials.append(material)
bpy.context.scene.unit_settings.scale_length=0.5
bpy.context.scene["biome"]="vertical_city"
(directory/"saltimbocca.toml").write_text('schema_version=1\ncustom_properties=["mass","gameplay_tag","biome"]\n[bake]\nresolution=16\nsamples=1\n')
bpy.ops.wm.save_as_mainfile(filepath=str(directory/"scene.blend"))
print("IMPORT_FIXTURE_CREATED")
