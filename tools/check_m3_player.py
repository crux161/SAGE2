#!/usr/bin/env python3
"""Verify live SDL3 standalone Native AOT playable MarbleCourse runtime (zero CoreCLR, zero SQLite, zero Qt)."""
import argparse
import json
import os
import subprocess
import tempfile
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--player', type=Path, required=True)
parser.add_argument('--cooker', type=Path, required=True)
parser.add_argument('--aot-lib', type=Path, required=True)
parser.add_argument('--source', type=Path, required=True)
parser.add_argument('--output', type=Path, required=True)
args = parser.parse_args()

args.output.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix='sage2-m3-play-') as tmp:
    root = Path(tmp)
    db = root / 'editor.db'
    manifest = root / 'marble_course.sage2manifest'
    dragon = args.source / 'reference/Ray-Tracing/Assets/Graphics/Dragon_80K.obj'
    sky = args.source / 'reference/Laura/SampleModels/kloofendal_48d_partly_cloudy_puresky_4k.hdr'
    sample = dragon if dragon.is_file() else (args.source / 'CMakeLists.txt')

    subprocess.run([
        str(args.cooker), '--db', str(db),
        '--import', 'mesh', 'meshes/dragon_80k.obj', str(sample),
        '--cook', str(manifest),
    ], check=True)
    db.unlink()
    assert not db.exists()

    env = os.environ.copy()
    env['DOTNET_ROOT'] = str(root / 'no-dotnet')
    env['DOTNET_ROOT_ARM64'] = str(root / 'no-dotnet')
    env['DOTNET_ROOT_X64'] = str(root / 'no-dotnet')

    cmd = [
        str(args.player), '--play-self-test',
        '--aot-lib', str(args.aot_lib),
        '--manifest', str(manifest),
        '--capture-dir', str(args.output),
    ]
    if dragon.is_file():
        cmd += ['--gltf', str(dragon)]
    if sky.is_file():
        cmd += ['--hdr', str(sky)]
    subprocess.run(cmd, env=env, check=True)

result_file = args.output / 'm3_play_result.json'
assert result_file.is_file(), 'Missing m3_play_result.json'
data = json.loads(result_file.read_text())
assert data['validation_errors'] == 0, data
assert data['validation_warnings'] == 0, data
assert data['goal_reached'] is True, data

for name in ['play_rolling.ppm', 'play_goal.ppm']:
    p = args.output / name
    assert p.is_file() and p.stat().st_size > 0, f'Missing or empty playable capture: {p}'

print('PASS m3.player-playable:', json.dumps(data))
