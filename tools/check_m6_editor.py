#!/usr/bin/env python3
"""Verify M6 20M-poly GPU-Driven Visibility Buffer in Qt6 SAGE·Lab strictly via C11 Sage2VisBufApi."""
import argparse
import json
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--program", type=Path, required=True)
parser.add_argument("--source", type=Path, required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()

args.output.mkdir(parents=True, exist_ok=True)
cmd = [str(args.program), "--m6-self-test", "--capture-dir", str(args.output)]
res = subprocess.run(cmd, capture_output=True, text=True, check=False)
print(res.stdout)
if res.stderr:
    print(res.stderr)
if res.returncode != 0:
    raise SystemExit(f"M6 Qt6 SAGE Lab failed with exit {res.returncode}")

result_json = args.output / "m6_editor_result.json"
lit_ppm = args.output / "editor_m6_lit.ppm"
clus_ppm = args.output / "editor_m6_clusters.ppm"
if not result_json.is_file() or result_json.stat().st_size < 64:
    raise SystemExit(f"Missing M6 editor result JSON: {result_json}")
for p in (lit_ppm, clus_ppm):
    if not p.is_file() or p.stat().st_size < 1024:
        raise SystemExit(f"Missing M6 editor artifact: {p}")

data = json.loads(result_json.read_text())
if data["validation_errors"] != 0 or data["validation_warnings"] != 0:
    raise SystemExit(f"M6 editor Vulkan validation errors/warnings: {data}")
if data["virtual_tris"] < 20_000_000 or data["evicted"] < 1 or data["pass1_vis"] < 1 or data["load_continuations"] < 1:
    raise SystemExit(f"M6 editor VisBuf assertions failed: {data}")

print(
    f"OK m6.editor-visbuf: device={data['device']} virtual_tris={data['virtual_tris']:,} "
    f"pages={data['resident_pages']}/{data['total_pages']} (+{data['streamed_in']}/-{data['evicted']}) "
    f"hw={data['hw_clusters']} sw={data['sw_clusters']} gpu_p50={data['gpu_p50_ms']:.2f}ms validation=0/0"
)
