#!/usr/bin/env python3
"""Verify M6 20M-poly GPU-Driven Visibility Buffer, Two-Pass Hi-Z, Active VRAM Page Eviction & Clustered Decals in SDL3 Player."""
import argparse
import json
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--player", type=Path, required=True)
parser.add_argument("--source", type=Path, required=True)
parser.add_argument("--shader-dir", type=Path, required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()

# Confirm ZERO fixed-function hardware tessellation shaders (.tesc / .tese / tess) in M6 pipeline!
for spv in args.shader_dir.glob("*.spv"):
    name = spv.name.lower()
    if "tesc" in name or "tese" in name or "tess" in name or "hull" in name or "domain" in name:
        raise SystemExit(f"Forbidden fixed-function tessellation shader found in core pipeline: {spv}")

args.output.mkdir(parents=True, exist_ok=True)
cmd = [str(args.player), "--m6-self-test", "--capture-dir", str(args.output)]
res = subprocess.run(cmd, capture_output=True, text=True, check=False)
print(res.stdout)
if res.stderr:
    print(res.stderr)
if res.returncode != 0:
    raise SystemExit(f"M6 SDL3 player failed with exit {res.returncode}")

result_json = args.output / "m6_player_result.json"
graph_json = args.output / "m6_player_graph.json"
captures = [
    args.output / "m6_courtyard_lit.ppm",
    args.output / "m6_courtyard_clusters.ppm",
    args.output / "m6_courtyard_raster.ppm",
    args.output / "m6_courtyard_residency.ppm",
]
for p in [result_json, graph_json]:
    if not p.is_file() or p.stat().st_size < 64:
        raise SystemExit(f"Missing or empty M6 artifact: {p}")
for p in captures:
    if not p.is_file() or p.stat().st_size < 1024:
        raise SystemExit(f"Missing or empty M6 capture: {p}")

# Verify captured Lit PPM is non-flat (real rendered 3D geometry + sky).
def check_ppm_non_flat(path: Path) -> None:
    raw = path.read_bytes()
    nl = raw.index(b"\n")
    nl2 = raw.index(b"\n", nl + 1)
    nl3 = raw.index(b"\n", nl2 + 1)
    pixels = raw[nl3 + 1:]
    if len(pixels) < 3000:
        raise SystemExit(f"PPM too small: {path}")
    sample = pixels[::97]
    if max(sample) - min(sample) < 30:
        raise SystemExit(f"PPM appears flat/blank: {path}")

for cap in captures:
    check_ppm_non_flat(cap)

data = json.loads(result_json.read_text())
graph = json.loads(graph_json.read_text())

if data["validation_errors"] != 0 or data["validation_warnings"] != 0:
    raise SystemExit(f"Vulkan validation errors/warnings: {data}")
if data["virtual_tris"] < 20_000_000:
    raise SystemExit(f"Expected >= 20M virtual triangles, got {data['virtual_tris']}")
if data["resident_bytes"] > data["pool_bytes"]:
    raise SystemExit(f"VRAM page budget exceeded: {data['resident_bytes']} > {data['pool_bytes']}")
if data["evicted"] < 1 or data["streamed_in"] <= data["pinned_roots"]:
    raise SystemExit(f"Active VRAM page eviction/streaming not proven: {data}")
if data["pass1_vis"] < 1 or data["hiz_mips"] < 8 or data["load_continuations"] < 1 or data["decals"] < 20:
    raise SystemExit(f"Two-pass Hi-Z / VisBuf / Decal assertions failed: {data}")
if len(graph.get("order", [])) < 8:
    raise SystemExit(f"Expected >= 8 M6 RenderGraph passes, got {len(graph.get('order', []))}")

print(
    f"OK m6.player-visbuf: device={data['device']} virtual_tris={data['virtual_tris']:,} "
    f"inst={data['instances']} pages={data['resident_pages']}/{data['total_pages']} "
    f"(+{data['streamed_in']}/-{data['evicted']} evictions) "
    f"p1_vis={data['pass1_vis']} p2_disocc={data['pass2_disocc']} "
    f"hw={data['hw_clusters']} sw={data['sw_clusters']} disp={data['displaced']} "
    f"decals={data['decals']} gpu_p50={data['gpu_p50_ms']:.2f}ms validation=0/0"
)
