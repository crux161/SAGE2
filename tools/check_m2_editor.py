#!/usr/bin/env python3
"""Verify live SAGE·Lab M2 authoring loop: SQLite AssetDB, deterministic cook, Glass Dragon OBJ, PIE, Roslyn Inspector, C# reload, save/reopen."""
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
    '--m2-self-test',
    '--capture-dir', str(args.output),
], check=True)

result_file = args.output / 'm2_result.json'
assert result_file.is_file(), 'Missing m2_result.json'
data = json.loads(result_file.read_text())
assert data['validation_errors'] == 0, data
assert data['validation_warnings'] == 0, data
assert data['script_reloads'] >= 1, data

for name in ['dragon_glass.ppm', 'marble_play.ppm', 'manifest_a.sage2manifest', 'manifest_b.sage2manifest', 'm2_showcase.sage2scene']:
    p = args.output / name
    assert p.is_file() and p.stat().st_size > 0, f'Missing or empty M2 artifact: {p}'

assert (args.output / 'manifest_a.sage2manifest').read_bytes() == (args.output / 'manifest_b.sage2manifest').read_bytes(), \
    'Cooked manifests are not deterministic'

print('PASS m2.editor-loop:', json.dumps(data))
