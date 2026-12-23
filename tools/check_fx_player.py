#!/usr/bin/env python3
"""Run the ReShade FX self-test in the SDL3 player and verify its report and pictures."""
import argparse
import json
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--player", type=Path, required=True)
parser.add_argument("--source", type=Path, required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()

args.output.mkdir(parents=True, exist_ok=True)
report = args.output / "fx_result.json"
report.unlink(missing_ok=True)
for old in args.output.glob("fx_*.ppm"):
    old.unlink()
run = subprocess.run([str(args.player), "--fx-self-test", "--capture-dir", str(args.output),
                      "--cases", str(args.source / "tests/fx/effects")], capture_output=True, text=True, check=False)
print(run.stdout)
print(run.stderr)
if run.returncode != 0:
    raise SystemExit(f"FX self-test failed with exit {run.returncode}")
if not report.is_file():
    raise SystemExit("FX self-test wrote no report")
result = json.loads(report.read_text())
if result["validation_errors"] or result["validation_warnings"]:
    raise SystemExit(f"Vulkan validation messages: {result}")


def picture(name: str) -> tuple[bytes, bytes]:
    header, size, _, pixels = (args.output / f"{name}.ppm").read_bytes().split(b"\n", 3)
    if header != b"P6" or len(pixels) != byte_count(size):
        raise SystemExit(f"Malformed capture: {name}")
    sample = pixels[::97]
    if max(sample) - min(sample) < 20:
        raise SystemExit(f"Capture is flat: {name}")
    return size, pixels


def byte_count(size: bytes) -> int:
    width, height = map(int, size.split())
    return width * height * 3


bundled = sorted(p.stem for p in (args.source / "shaders/fx").glob("*.fx"))
timed = {(t["route"], t["technique"]): t for t in result["timings"]}
for route in ("trace", "visbuf", "hybrid"):
    _, off = picture(f"fx_{route}_off")
    for name in (*bundled, "all"):
        if picture(f"fx_{route}_{name}")[1] == off:
            raise SystemExit(f"{name} did not change the {route} picture")
        entry = timed.get((route, name))
        if not entry or entry["passes"] < 1 or entry["gpu_ms"] <= 0:
            raise SystemExit(f"No timing for {name} on {route}")
for view in ("forest", "mountain", "coast"):
    if picture(f"fx_world_{view}_off")[1] == picture(f"fx_world_{view}_all")[1]:
        raise SystemExit(f"Effects did not change the {view} view")
if picture("fx_trace_off") != picture("fx_trace_restored"):
    raise SystemExit("Switching effects off did not restore the exact picture")
print(f"PASS ReShade FX player: {len(bundled)} effects, {len(result['timings'])} timings, exact restore, 0 validation messages from effects")
