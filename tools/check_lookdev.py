#!/usr/bin/env python3
"""Verify M1 Look-Dev live path-traced presentation, heatmaps, glTF/HDR ingest, and shader hot-reload."""
import argparse
import json
from pathlib import Path
import subprocess

p = argparse.ArgumentParser()
p.add_argument('--program', required=True)
p.add_argument('--kind', choices=['sdl', 'qt'], required=True)
p.add_argument('--output', type=Path, required=True)
p.add_argument('--source', type=Path, required=True)
a = p.parse_args()

a.output.mkdir(parents=True, exist_ok=True)
for path in a.output.glob('*.ppm'):
    path.unlink()

args = [a.program] + (['--window'] if a.kind == 'sdl' else []) + [
    '--lookdev-self-test', '--capture-dir', str(a.output.resolve())
]
bunny = a.source / 'reference/Laura/SampleModels/stanford_bunny_pbr.glb'
sky = a.source / 'reference/Laura/SampleSkyboxes/kloofendal_48d_partly_cloudy_puresky_4k.hdr'
if bunny.is_file():
    args += ['--gltf', str(bunny)]
if sky.is_file():
    args += ['--hdr', str(sky)]

r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
(a.output / 'run.log').write_text(r.stdout)
print(r.stdout)
if r.returncode:
    raise SystemExit(f'{a.kind} lookdev window exited {r.returncode}')
if '[Vulkan validation]' in r.stdout or 'Validation Error' in r.stdout or 'VUID-' in r.stdout:
    raise SystemExit('Vulkan validation output must be clean during M1 Look-Dev path tracing')

expected = ['lit.ppm', 'aabb_heatmap.ppm', 'tri_heatmap.ppm']
if a.kind == 'qt':
    expected += ['normals.ppm', 'albedo.ppm', 'reloaded_lit.ppm']
else:
    expected += ['accumulated.ppm', 'orbit_0.ppm', 'orbit_1.ppm', 'orbit_2.ppm']

def load_ppm(path: Path):
    with path.open('rb') as f:
        assert f.readline() == b'P6\n'
        w, h = map(int, f.readline().split())
        assert f.readline() == b'255\n'
        data = f.read()
    assert w >= 200 and h >= 150 and len(data) == w * h * 3
    return w, h, data

def stats(data: bytes):
    step = max(1, (len(data) // 3) // 4000)
    vals = []
    for i in range(0, len(data), step * 3):
        vals.append((data[i], data[i + 1], data[i + 2]))
    mean_r = sum(v[0] for v in vals) / len(vals)
    mean_g = sum(v[1] for v in vals) / len(vals)
    mean_b = sum(v[2] for v in vals) / len(vals)
    luma = [0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2] for v in vals]
    spread = max(luma) - min(luma)
    return mean_r, mean_g, mean_b, spread

frames = {}
for name in expected:
    path = a.output / name
    assert path.is_file(), f'Missing M1 capture: {path}'
    w, h, data = load_ppm(path)
    mr, mg, mb, spread = stats(data)
    assert spread > 25.0, f'Capture {name} appears flat/blank (spread={spread:.1f})'
    frames[name] = dict(size=[w, h], mean_rgb=[round(mr, 1), round(mg, 1), round(mb, 1)], spread=round(spread, 1), data=data)

# Verify debug modes produce genuinely distinct GPU images.
def diff_ratio(d1: bytes, d2: bytes) -> float:
    n = min(len(d1), len(d2))
    step = max(3, (n // 3000) * 3)
    diff = sum(1 for i in range(0, n, step) if abs(d1[i] - d2[i]) + abs(d1[i+1] - d2[i+1]) + abs(d1[i+2] - d2[i+2]) > 20)
    total = max(1, n // step)
    return diff / total

assert diff_ratio(frames['lit.ppm']['data'], frames['aabb_heatmap.ppm']['data']) > 0.25, 'AABB heatmap must differ from lit pass'
assert diff_ratio(frames['aabb_heatmap.ppm']['data'], frames['tri_heatmap.ppm']['data']) > 0.10, 'Triangle heatmap must differ from AABB heatmap'
if a.kind == 'sdl':
    assert diff_ratio(frames['orbit_0.ppm']['data'], frames['orbit_2.ppm']['data']) > 0.15, 'Moving camera orbit must change viewpoint'

res = json.loads((a.output / 'lookdev_result.json').read_text())
assert res['validation_errors'] == 0 and res['validation_warnings'] == 0
assert res['triangles'] >= 100 and res['bvh_nodes'] >= 20 and res['instances'] >= 5
if a.kind == 'qt':
    assert res['shader_reloads'] >= 1

summary = {k: {kk: vv for kk, vv in v.items() if kk != 'data'} for k, v in frames.items()}
(a.output / 'captures_summary.json').write_text(json.dumps(summary, indent=2) + '\n')
print(f'PASS {a.kind} M1 Look-Dev: {res["triangles"]} tris, {res["bvh_nodes"]} BVH nodes, 0 validation issues')
