#!/usr/bin/env python3
"""Verify M5 Qt6 SAGE·Lab live Telemetry dock strictly via C11 ABI."""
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
cmd = [str(args.program), "--m5-self-test", "--capture-dir", str(args.output)]
res = subprocess.run(cmd, capture_output=True, text=True, check=False)
print(res.stdout)
if res.stderr:
    print(res.stderr)
if res.returncode != 0:
    raise SystemExit(f"M5 Qt6 editor failed with exit {res.returncode}")

result_json = args.output / "m5_editor_result.json"
graph_json = args.output / "m5_editor_graph.json"
trace_json = args.output / "m5_editor_trace.json"
for p in (result_json, graph_json, trace_json):
    if not p.is_file():
        raise SystemExit(f"Missing M5 editor artifact: {p}")

data = json.loads(result_json.read_text())
graph = json.loads(graph_json.read_text())
trace = json.loads(trace_json.read_text())

if data["validation_errors"] != 0 or data["validation_warnings"] != 0:
    raise SystemExit(f"M5 editor Vulkan validation errors/warnings: {data}")
if data["rg_passes"] < 3 or data["pass_timings"] < 3 or data["vma_bytes"] <= 0 or data["workers"] < 1:
    raise SystemExit(f"M5 editor telemetry check failed: {data}")
if len(graph.get("order", [])) < 3 or len(trace.get("traceEvents", [])) < 10:
    raise SystemExit("M5 editor exported graph/trace JSON missing expected entries")

print(f"OK m5.editor-telemetry: device={data['device']} passes={data['rg_passes']} "
      f"cpu_p50={data['cpu_p50_ms']:.2f}ms gpu_p50={data['gpu_p50_ms']:.2f}ms "
      f"vma={data['vma_bytes']}B workers={data['workers']} validation=0/0")
