#!/usr/bin/env python3
"""LAB.1 and LAB.2: open a standalone project in SAGE·Lab, build, play, reload, import, save, close and reopen it."""
import argparse
import base64
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
for name in ('source', 'program', 'cli', 'sdk', 'output'):
    parser.add_argument('--' + name, type=Path, required=True)
parser.add_argument('--code', action='store_true', help='Run the LAB.4 code editor scenario')
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=True)
shutil.rmtree(args.output / 'settings', ignore_errors=True)  # recent and trusted projects of an earlier run
result = args.output / ('code_result.json' if args.code else 'project_result.json')
result.unlink(missing_ok=True)



def bundle(folder):
    """What a Blender import leaves behind: one triangle with one material."""
    folder.mkdir()
    (folder / 'scene.bin').write_bytes(struct.pack('<9f', 0, 0, 0, 1, 0, 0, 0, 1, 0))
    (folder / 'scene.gltf').write_text(json.dumps({
        'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': [0]}],
        'nodes': [{'name': 'Tree', 'mesh': 0, 'extras': {'sage2': {'object_key': 'tree'}}}],
        'meshes': [{'name': 'Crown', 'primitives': [{'attributes': {'POSITION': 0}, 'material': 0}]}],
        'materials': [{'name': 'Leaf', 'pbrMetallicRoughness': {'baseColorFactor': [0, 1, 0, 1]}}],
        'buffers': [{'uri': 'scene.bin', 'byteLength': 36}], 'bufferViews': [{'buffer': 0, 'byteLength': 36}],
        'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': 3, 'type': 'VEC3', 'min': [0, 0, 0], 'max': [1, 1, 0]}]}))
    (folder / 'scene.sage_meta.json').write_text(json.dumps({
        'schema_version': 1, 'gltf': 'scene.gltf', 'source': 'Tree.blend', 'coordinates': {'scene_meters_per_unit': 1},
        'custom_properties': {}, 'objects': [{'object_key': 'tree', 'node': 0, 'meta': {}}]}))


with tempfile.TemporaryDirectory(prefix='sage2-editor-project-') as temporary:
    work = Path(temporary).resolve()
    project = work / 'my projects' / 'Orbit'
    subprocess.run([args.cli, 'new', project, '--name', 'Orbit', '--sdk', args.sdk], check=True)
    bundle(project.parent / 'Bundle')
    config = work / 'offline.config'
    config.write_text(f'''<?xml version="1.0" encoding="utf-8"?>
<configuration><packageSources><clear/><add key="sage2" value="{project / 'Packages'}"/>
<add key="microsoft" value="{args.source.resolve() / '.cache/nuget/packages'}"/></packageSources></configuration>
''')
    extra = ['--code-self-test'] if args.code else []
    subprocess.run([args.program, '--project-self-test', project, '--nuget-config', config, '--capture-dir', args.output, *extra],
                   check=True, env={**os.environ, 'NUGET_PACKAGES': str(work / 'nuget')}, timeout=150)
    data = json.loads(result.read_text())
    if args.code:
        assert data == {'builds': 3, 'reloads': 1, 'validation_errors': 0, 'validation_warnings': 0}, data
        for name in ('code_range_error.png', 'code_quick_fix.png', 'code_reloaded.png'):
            assert (args.output / name).stat().st_size > 0, name
        assert 'Min = 1f, Max = 4f' in (project / 'Scripts/GameMode.cs').read_text()
        assert not (project / '.sage2/editor.lock').exists()
        assert not list((project / '.sage2/play').glob('*'))
        print('PASS lab.editor-code', json.dumps(data))
        raise SystemExit(0)
    assert data == {'builds': 4, 'reloads': 1, 'validation_errors': 0, 'validation_warnings': 0}, data
    left = list((project / '.sage2/play').glob('*'))
    assert not left, f'script copies left behind: {left}'
    assert (project / '.sage2/assetdb.sqlite').is_file()
    scene = (project / 'Scenes/Main.sage2scene').read_text()
    assert 'ENTITY Café%20100%25 0.1 0.5 0' in scene and 'SCRIPT_PROP GameMode Radius 1.25' in scene, scene
    state = [json.loads(base64.b64decode(line.split()[1])) for line in scene.splitlines() if line.startswith('BUNDLE ')]
    assert [s['bundle'] for s in state] == ['Assets/Tree'], state
    assert (project / 'Assets/Tree/scene.bin').is_file() and (project.parent / 'Bundle/scene.bin').is_file()
for name in ('project_play.ppm', 'project_scene.ppm', 'project_window.png'):
    assert (args.output / name).stat().st_size > 0, name
print('PASS lab.editor-project', json.dumps(data))
