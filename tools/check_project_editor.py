#!/usr/bin/env python3
"""LAB.1: open a standalone project in SAGE·Lab, build, play, reload, save, close and reopen it."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
for name in ('source', 'program', 'cli', 'sdk', 'output'):
    parser.add_argument('--' + name, type=Path, required=True)
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=True)
shutil.rmtree(args.output / 'settings', ignore_errors=True)  # recent and trusted projects of an earlier run
result = args.output / 'project_result.json'
result.unlink(missing_ok=True)

with tempfile.TemporaryDirectory(prefix='sage2-editor-project-') as temporary:
    work = Path(temporary).resolve()
    project = work / 'my projects' / 'Orbit'
    subprocess.run([args.cli, 'new', project, '--name', 'Orbit', '--sdk', args.sdk], check=True)
    config = work / 'offline.config'
    config.write_text(f'''<?xml version="1.0" encoding="utf-8"?>
<configuration><packageSources><clear/><add key="sage2" value="{project / 'Packages'}"/>
<add key="microsoft" value="{args.source.resolve() / '.cache/nuget/packages'}"/></packageSources></configuration>
''')
    subprocess.run([args.program, '--project-self-test', project, '--nuget-config', config, '--capture-dir', args.output],
                   check=True, env={**os.environ, 'NUGET_PACKAGES': str(work / 'nuget')}, timeout=150)
    data = json.loads(result.read_text())
    assert data == {'builds': 4, 'reloads': 1, 'validation_errors': 0, 'validation_warnings': 0}, data
    left = list((project / '.sage2/play').glob('*'))
    assert not left, f'script copies left behind: {left}'
    assert (project / '.sage2/assetdb.sqlite').is_file()
    scene = (project / 'Scenes/Main.sage2scene').read_text()
    assert 'ENTITY Café%20100%25 0.1 0.5 0' in scene and 'SCRIPT_PROP GameMode Radius 1.25' in scene, scene
for name in ('project_play.ppm', 'project_scene.ppm', 'project_window.png'):
    assert (args.output / name).stat().st_size > 0, name
print('PASS lab.editor-project', json.dumps(data))
