#!/usr/bin/env python3
"""Verify live SDL3 M4 showcase: Hillaire physical sky LUTs (midday & sunset), triangular dithering,
extruded RMF spline road/tube meshes in SAH BVH, and GPU vector text + 2D SDF HUD overlay."""
import argparse
import json
import subprocess
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--player', type=Path, required=True)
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
    str(args.player),
    '--window',
    '--m4-self-test',
    '--capture-dir', str(args.output),
]
cmd += ['--font', str(font)]

proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=90)
(args.output / 'run.log').write_text(proc.stdout)
print(proc.stdout)
if proc.returncode != 0:
    raise SystemExit(f'SDL3 M4 showcase exited {proc.returncode}')
if '[Vulkan validation]' in proc.stdout or 'Validation Error' in proc.stdout or 'VUID-' in proc.stdout:
    raise SystemExit('Vulkan validation output must be clean during M4 showcase')

result_file = args.output / 'm4_player_result.json'
assert result_file.is_file(), 'Missing m4_player_result.json'
data = json.loads(result_file.read_text())
assert data['validation_errors'] == 0 and data['validation_warnings'] == 0, data
assert data['spline_length'] > 10.0 and data['hud_shapes'] >= 4 and data['hud_glyphs'] >= 20, data

def load_ppm(path: Path):
    with path.open('rb') as f:
        assert f.readline() == b'P6\n'
        w, h = map(int, f.readline().split())
        assert f.readline() == b'255\n'
        raw = f.read()
    assert w >= 200 and h >= 150 and len(raw) == w * h * 3
    return w, h, raw

def diff_ratio(d1: bytes, d2: bytes, region_rows=None, width=0) -> float:
    end = len(d1) if region_rows is None else min(len(d1), width * region_rows * 3)
    step = max(3, (end // 4000) * 3)
    changed = 0
    total = 0
    for i in range(0, end, step):
        total += 1
        if abs(d1[i] - d2[i]) + abs(d1[i + 1] - d2[i + 1]) + abs(d1[i + 2] - d2[i + 2]) > 18:
            changed += 1
    return changed / max(1, total)

w1, h1, midday = load_ppm(args.output / 'm4_midday_hud.ppm')
w2, h2, sunset_hud = load_ppm(args.output / 'm4_sunset_hud.ppm')
w3, h3, sunset_clean = load_ppm(args.output / 'm4_sunset_clean.ppm')
assert (w1, h1) == (w2, h2) == (w3, h3)

# Midday physical sky must differ substantially from golden-hour sunset sky
sky_diff = diff_ratio(midday, sunset_hud)
assert sky_diff > 0.20, f'Midday and sunset physical sky captures look too similar (diff={sky_diff:.3f})'

# Top HUD band must differ clearly between HUD-enabled and HUD-cleared sunset frames
hud_diff = diff_ratio(sunset_hud, sunset_clean, region_rows=min(h2, 140), width=w2)
assert hud_diff > 0.05, f'GPU Vector HUD overlay had no visible effect in top band (diff={hud_diff:.3f})'

print(f'PASS m4.player-showcase: sky_diff={sky_diff:.2%}, hud_diff={hud_diff:.2%}, ' + json.dumps(data))
