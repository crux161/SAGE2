#!/usr/bin/env python3
"""Verify M7 Toggleable Hybrid Lighting, Rain-Slicked Reflections, RT GI, SVGF, TAA & Reference PT Oracle in SDL3 Player."""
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

# Confirm ZERO fixed-function hardware tessellation shaders in pipeline.
for spv in args.shader_dir.glob("*.spv"):
    name = spv.name.lower()
    if "tesc" in name or "tese" in name or "tess" in name or "hull" in name or "domain" in name:
        raise SystemExit(f"Forbidden fixed-function tessellation shader found: {spv}")

args.output.mkdir(parents=True, exist_ok=True)
cmd = [str(args.player), "--m7-self-test", "--capture-dir", str(args.output)]
res = subprocess.run(cmd, capture_output=True, text=True, check=False)
print(res.stdout)
if res.stderr:
    print(res.stderr)
if res.returncode != 0:
    raise SystemExit(f"M7 SDL3 player failed with exit {res.returncode}")

result_json = args.output / "m7_player_result.json"
graph_json = args.output / "m7_player_graph.json"
captures = [
    args.output / "m7_rtoff_lit.ppm",
    args.output / "m7_rton_lit.ppm",
    args.output / "m7_rton_reflections.ppm",
    args.output / "m7_rton_gi.ppm",
    args.output / "m7_pbr_validator.ppm",
    args.output / "m7_reference_pt.ppm",
]
for p in [result_json, graph_json]:
    if not p.is_file() or p.stat().st_size < 64:
        raise SystemExit(f"Missing or empty M7 artifact: {p}")
for p in captures:
    if not p.is_file() or p.stat().st_size < 1024:
        raise SystemExit(f"Missing or empty M7 capture: {p}")

def check_ppm_non_flat(path: Path) -> None:
    raw = path.read_bytes()
    nl = raw.index(b"\n")
    nl2 = raw.index(b"\n", nl + 1)
    nl3 = raw.index(b"\n", nl2 + 1)
    pixels = raw[nl3 + 1:]
    if len(pixels) < 3000:
        raise SystemExit(f"PPM too small: {path}")
    sample = pixels[::97]
    if max(sample) - min(sample) < 20:
        raise SystemExit(f"PPM appears flat/blank: {path}")

for cap in captures:
    check_ppm_non_flat(cap)

data = json.loads(result_json.read_text())
graph = json.loads(graph_json.read_text())

if data["validation_errors"] != 0 or data["validation_warnings"] != 0:
    raise SystemExit(f"Vulkan validation errors/warnings: {data}")
if data["rt_switch_reallocs"] != 0:
    raise SystemExit(f"Expected ZERO GPU reallocations on RT mode switch, got {data['rt_switch_reallocs']}")
if data["rt_mode_switches"] < 2:
    raise SystemExit(f"Expected >= 2 live RT mode switches, got {data['rt_mode_switches']}")
if data["active_lights"] < 30 or data["active_probes"] < 100:
    raise SystemExit(f"Insufficient clustered firelights or DDGI probes: {data}")
if data["rt_delta_rmse"] < 0.005:
    raise SystemExit(f"RT-ON and RT-OFF images are too similar (delta_rmse={data['rt_delta_rmse']})")
if data["psnr_rtoff_vs_ref_db"] <= 5.0 or data["psnr_rton_vs_ref_db"] <= 5.0:
    raise SystemExit(f"Reference PT PSNR sanity failed: {data}")
if len(graph.get("order", [])) < 10:
    raise SystemExit(f"Expected >= 10 M7 RenderGraph passes, got {len(graph.get('order', []))}")

print(
    f"OK m7.player-hybrid-rt: device={data['device']} switches={data['rt_mode_switches']} "
    f"reallocs={data['rt_switch_reallocs']} lights={data['active_lights']} probes={data['active_probes']}/{data['probe_count']} "
    f"rtoff_gpu={data['rtoff_gpu_ms']:.2f}ms rton_gpu={data['rton_gpu_ms']:.2f}ms "
    f"delta_rmse={data['rt_delta_rmse']:.4f} psnr_off={data['psnr_rtoff_vs_ref_db']:.2f}dB "
    f"psnr_on={data['psnr_rton_vs_ref_db']:.2f}dB ssim_on={data['ssim_rton_vs_ref']:.3f} validation=0/0"
)
