#!/usr/bin/env python3
"""Verify M7 Toggleable Hybrid Lighting & Live RT Toggle in Qt6 SAGE·Lab strictly via C11 Sage2LightingApi."""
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
cmd = [str(args.program), "--m7-self-test", "--capture-dir", str(args.output)]
res = subprocess.run(cmd, capture_output=True, text=True, check=False)
print(res.stdout)
if res.stderr:
    print(res.stderr)
if res.returncode != 0:
    raise SystemExit(f"M7 Qt6 SAGE Lab failed with exit {res.returncode}")

result_json = args.output / "m7_editor_result.json"
captures = [
    args.output / "editor_m7_rtoff.ppm",
    args.output / "editor_m7_rton.ppm",
    args.output / "editor_m7_pbr_validator.ppm",
]
if not result_json.is_file() or result_json.stat().st_size < 64:
    raise SystemExit(f"Missing M7 editor result JSON: {result_json}")
for p in captures:
    if not p.is_file() or p.stat().st_size < 1024:
        raise SystemExit(f"Missing M7 editor artifact: {p}")

data = json.loads(result_json.read_text())
if data["validation_errors"] != 0 or data["validation_warnings"] != 0:
    raise SystemExit(f"M7 editor Vulkan validation errors/warnings: {data}")
if data["rt_switch_reallocs"] != 0 or data["rt_mode_switches"] < 1 or data["active_lights"] < 30:
    raise SystemExit(f"M7 editor Hybrid Lighting assertions failed: {data}")

print(
    f"OK m7.editor-hybrid-rt: device={data['device']} switches={data['rt_mode_switches']} "
    f"reallocs={data['rt_switch_reallocs']} lights={data['active_lights']} probes={data['active_probes']} "
    f"gpu_p50={data['gpu_p50_ms']:.2f}ms validation=0/0"
)
