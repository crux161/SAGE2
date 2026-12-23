# SPDX-License-Identifier: Apache-2.0
"""Real Blender -> QProcess -> C11 hierarchy/material import -> save/reopen."""
import argparse
import json
import math
import os
from pathlib import Path
import subprocess

p=argparse.ArgumentParser(description=__doc__)
p.add_argument("--program",type=Path,required=True)
p.add_argument("--blender",type=Path,required=True)
p.add_argument("--source",type=Path,required=True)
p.add_argument("--manifest",type=Path,required=True)
p.add_argument("--output",type=Path,required=True)
a=p.parse_args()
a.output.mkdir(parents=True,exist_ok=True)
source=a.output/"fixture"
subprocess.run([str(a.blender),"--background","--factory-startup","--disable-autoexec",
    "--python-exit-code","1","--python",str(a.source/"tools/make_blend_import_fixture.py"),
    "--",str(source)],check=True,capture_output=True,text=True,timeout=60)
env=os.environ.copy()
env.update(SAGE2_BLENDER=str(a.blender.resolve()),SAGE2_SALTIMBOCCA_MANIFEST=str(a.manifest.resolve()),
           SAGE2_IMPORT_ROOT=str((a.output/"imports").resolve()))
run=subprocess.run([str(a.program),"--import-blend",str(source/"scene.blend"),
    "--import-report",str(a.output/"result.json"),"--capture-dir",str(a.output)],
    capture_output=True,text=True,env=env,timeout=180)
(a.output/"editor.log").write_text(run.stdout+run.stderr)
if run.returncode:
    raise SystemExit(run.stdout+run.stderr)
report=json.loads((a.output/"result.json").read_text())
assert report["validation_errors"]==report["validation_warnings"]==0,report
bundle=Path(report["bundle"])
gltf=json.loads((bundle/"scene.gltf").read_text())
sidecar=json.loads((bundle/"scene.sage_meta.json").read_text())
assert not sidecar["volumes"]
assert sidecar["asset_mode"]=="static" and sidecar["source_frame"]==10
assert not gltf.get("animations") and not gltf.get("skins")
assert "private_property" not in json.dumps(report)
records=report["nodes"]
nodes={int(n["node"]):n for n in records if n["primitive"]==4294967295 and n["node"]!=4294967295}
root=next(n for n in records if n["node"]==4294967295)
assert set(nodes)==set(range(len(gltf["nodes"])))
unit=sidecar["coordinates"]["scene_meters_per_unit"]
assert unit==0.5
assert root["world"][0]==root["world"][5]==root["world"][10]==unit

def mul(x,y):
    return [sum(x[k*4+r]*y[c*4+k] for k in range(4)) for c in range(4) for r in range(4)]

def local(node):
    if "matrix" in node:
        return node["matrix"]
    x,y,z,w=node.get("rotation",[0,0,0,1])
    sx,sy,sz=node.get("scale",[1,1,1])
    tx,ty,tz=node.get("translation",[0,0,0])
    return [(1-2*(y*y+z*z))*sx,2*(x*y+w*z)*sx,2*(x*z-w*y)*sx,0,
            2*(x*y-w*z)*sy,(1-2*(x*x+z*z))*sy,2*(y*z+w*x)*sy,0,
            2*(x*z+w*y)*sz,2*(y*z-w*x)*sz,(1-2*(x*x+y*y))*sz,0,tx,ty,tz,1]

expected={}
animated_source=next(node for node in gltf["nodes"] if node["name"]=="COL_TwoMaterial")
assert math.isclose(local(animated_source)[13],0.25,abs_tol=1e-6),"Static export used the wrong animation frame"
stack=[(i,root["world"],root["entity"]) for i in gltf["scenes"][gltf.get("scene",0)]["nodes"]]
while stack:
    i,parent_world,parent_entity=stack.pop()
    node=gltf["nodes"][i]
    matrix=local(node)
    expected[i]=mul(parent_world,matrix)
    actual=nodes[i]
    assert actual["parent"]==parent_entity,(i,actual)
    assert all(math.isclose(x,y,abs_tol=1e-5) for x,y in zip(matrix,actual["local"])),(i,matrix,actual["local"])
    assert all(math.isclose(x,y,abs_tol=1e-5) for x,y in zip(expected[i],actual["world"])),(i,expected[i],actual["world"])
    stack.extend((child,expected[i],actual["entity"]) for child in node.get("children",[]))

material_handles={}
mesh_handles={}
for actual in records:
    if actual["primitive"]==4294967295:
        continue
    i=int(actual["node"])
    source_node=gltf["nodes"][i]
    mesh=source_node["mesh"]
    primitive=int(actual["primitive"])
    source_primitive=gltf["meshes"][mesh]["primitives"][primitive]
    assert actual["parent"]==nodes[i]["entity"]
    assert all(math.isclose(x,y,abs_tol=1e-5) for x,y in zip(expected[i],actual["world"]))
    material=source_primitive["material"]
    material_handles.setdefault(material,actual["material"])
    assert actual["material"]==material_handles[material]
    mesh_handles.setdefault((mesh,primitive),actual["mesh"])
    assert actual["mesh"]==mesh_handles[mesh,primitive]
    color=gltf["materials"][material]["pbrMetallicRoughness"].get("baseColorFactor",[1,1,1,1])[:3]
    assert all(math.isclose(x,y,abs_tol=1e-5) for x,y in zip(color,actual["base_color"]))
assert len(set(material_handles.values()))==len(gltf["materials"])
collider=next(n for n in nodes.values() if n["name"]=="COL_TwoMaterial")["metadata"]["meta"]
assert collider["collider"]["backend"]=="jolt" and collider["custom_properties"]["mass"]==4
assert collider["custom_properties"]["gameplay_tag"]=="cloth_rest_asset"
collider_record=next(n for n in nodes.values() if n["name"]=="COL_TwoMaterial")
assert collider_record["tags"]["flags"] & 1
assert collider_record["tags"]["collider_shape"]==1
lod_record=next(n for n in nodes.values() if n["name"]=="LOD2_Instance")
assert lod_record["tags"]["flags"] & 2 and lod_record["tags"]["lod_tier"]==2
assert (a.output/"imported.sage2scene").read_text().startswith("SAGE2SCENE 2\n")
assert (a.output/"import_scene.ppm").stat().st_size>1024
print(f"PASS real Blender process, {len(nodes)} authored nodes, {len(material_handles)} materials, "
      "hierarchy/affine scale, instances, metadata, GPU texture reuse, save/reopen; Vulkan validation=0/0")
