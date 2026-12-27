#!/usr/bin/env python3
"""Verify live Qt6 SAGE·Lab M4 showcase: Physical Sky LUTs, RMF spline road/tube spawning via C11 ABI,
selection outline + gizmo on extruded spline, GPU vector HUD overlay, and live shader hot-reload."""
import argparse
import json
import subprocess
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--program', type=Path, required=True)
parser.add_argument('--source', type=Path, required=True)
parser.add_argument('--output', type=Path, required=True)
args = parser.parse_args()

args.output.mkdir(parents=True, exist_ok=True)
for old in args.output.glob('*.ppm'):
    old.unlink()

font = args.source / 'vendor/Inter/docs/font-files/InterVariable.ttf'
if not font.is_file():
    raise SystemExit(f'Missing font {font}; restore it with: python3 tools/vendor.py sync inter')
cmd = [
    str(args.program),
    '--m4-self-test',
    '--capture-dir', str(args.output),
]
cmd += ['--font', str(font)]

proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=90)
(args.output / 'run.log').write_text(proc.stdout)
print(proc.stdout)
if proc.returncode != 0:
    raise SystemExit(f'Qt SAGE·Lab M4 showcase exited {proc.returncode}')
if '[Vulkan validation]' in proc.stdout or 'Validation Error' in proc.stdout or 'VUID-' in proc.stdout:
    raise SystemExit('Vulkan validation output must be clean during M4 editor showcase')

result_file = args.output / 'm4_editor_result.json'
assert result_file.is_file(), 'Missing m4_editor_result.json'
data = json.loads(result_file.read_text())
assert data['validation_errors'] == 0 and data['validation_warnings'] == 0, data
assert data['splines_spawned'] >= 2 and data['shader_reloads'] >= 1, data
assert data['hud_shapes'] >= 3 and data['hud_glyphs'] >= 20, data

def load_ppm(path: Path):
    with path.open('rb') as f:
        assert f.readline() == b'P6\n'
        w, h = map(int, f.readline().split())
        assert f.readline() == b'255\n'
        raw = f.read()
    assert w >= 200 and h >= 150 and len(raw) == w * h * 3
    return w, h, raw

w1, h1, day_px = load_ppm(args.output / 'editor_m4_day.ppm')
w2, h2, sunset_px = load_ppm(args.output / 'editor_m4_sunset.ppm')
assert (w1, h1) == (w2, h2)
step = max(3, (len(day_px) // 4000) * 3)
diff = sum(1 for i in range(0, len(day_px), step)
           if abs(day_px[i] - sunset_px[i]) + abs(day_px[i + 1] - sunset_px[i + 1]) + abs(day_px[i + 2] - sunset_px[i + 2]) > 18)
ratio = diff / max(1, len(day_px) // step)
assert ratio > 0.20, f'Day and sunset editor M4 captures look too similar (diff={ratio:.3f})'

print(f'PASS m4.editor-showcase: day_vs_sunset_diff={ratio:.2%}, ' + json.dumps(data))
