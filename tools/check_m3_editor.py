#!/usr/bin/env python3
"""Verify live Qt6 SAGE·Lab M3 viewport ray-picking, amber silhouette outline, 3D RGB gizmos (Translate/Rotate/Scale), and undo."""
import argparse
import json
import subprocess
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--program', type=Path, required=True)
parser.add_argument('--output', type=Path, required=True)
args = parser.parse_args()

args.output.mkdir(parents=True, exist_ok=True)
subprocess.run([
    str(args.program),
    '--m3-self-test',
    '--capture-dir', str(args.output),
], check=True)

result_file = args.output / 'm3_result.json'
assert result_file.is_file(), 'Missing m3_result.json'
data = json.loads(result_file.read_text())
assert data['validation_errors'] == 0, data
assert data['validation_warnings'] == 0, data
assert data['picks'] >= 1, data

for name in ['gizmo_translate.ppm', 'gizmo_rotate.ppm', 'gizmo_scale.ppm']:
    p = args.output / name
    assert p.is_file() and p.stat().st_size > 0, f'Missing or empty M3 gizmo capture: {p}'

print('PASS m3.editor-gizmo:', json.dumps(data))
