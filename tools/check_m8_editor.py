#!/usr/bin/env python3
"""Verify the M8 World panel in Qt6 SAGE·Lab: cook, biomes, 64-bit camera, map, overrides, undo and streaming statistics."""
import argparse
import json
from pathlib import Path
import struct
import subprocess

BIOMES = ("Coast", "Forest", "Mountain", "City", "Islands")
CHECKS = (
    "controls are locked while cooking",
    "each station lies in its biome",
    "position field moves the 64-bit camera",
    "0.1 mm camera steps survive drawing at 10 km",
    "right mouse and W fly the camera",
    "map click teleports",
    "wheel zooms about the cursor",
    "extra focus keeps nodes of its own",
    "undo restores the exact height",
    "redo raises it again",
    "undoing a removal keeps the override order",
    "clear all restores the cooked terrain",
    "clearing removes foliage",
    "planting adds foliage",
    "painting blends towards the biome",
    "a viewport click applies the armed brush",
    "a map click applies the armed brush",
    "settings reach the engine",
    "the RT switch reaches the renderer",
    "residency stays inside the budget",
    "closing restores the scene camera and renderer",
    "world docks belong to the World workspace",
    "reopening layers the overrides again",
    "the override layer is saved beside the world",
)
EFFECT_CHECKS = (  # absent only when the engine was built without vendor/reshade
    "bundled effects compile in the editor",
    "a missing effect is reported",
    "added effects run",
    "a panel slider reaches the effect",
    "a parameter resets to its default",
    "techniques can be reordered",
    "a technique can be switched off",
    "effects can be unloaded",
)


def ppm(path: Path) -> tuple[int, int, bytes]:
    magic, size, _, pixels = path.read_bytes().split(b"\n", 3)
    width, height = map(int, size.split())
    if magic != b"P6" or len(pixels) != width * height * 3:
        raise SystemExit(f"Malformed capture: {path}")
    return width, height, pixels


def spread(pixels: bytes) -> int:
    """Luma range between the 2nd and 98th percentile; a blank frame has none."""
    luma = sorted(pixels[1::3 * 97])
    return luma[len(luma) * 98 // 100] - luma[len(luma) * 2 // 100]


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--program", type=Path, required=True)
parser.add_argument("--source", type=Path, required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()

args.output.mkdir(parents=True, exist_ok=True)
result_json = args.output / "m8_editor_result.json"
for stale in (result_json, *args.output.glob("*.ppm"), *args.output.glob("*.png")):
    stale.unlink(missing_ok=True)
res = subprocess.run([str(args.program), "--m8-self-test", "--capture-dir", str(args.output)], capture_output=True, text=True, check=False)
print(res.stdout)
if res.stderr:
    print(res.stderr)
if res.returncode != 0:
    raise SystemExit(f"M8 Qt6 SAGE Lab failed with exit {res.returncode}")
if not result_json.is_file():
    raise SystemExit(f"Missing M8 editor result JSON: {result_json}")
data = json.loads(result_json.read_text())

if data["validation_errors"] or data["validation_warnings"]:
    raise SystemExit(f"M8 editor Vulkan validation errors/warnings: {data['validation_errors']}/{data['validation_warnings']}")
if missing := [c for c in CHECKS + (EFFECT_CHECKS if data["effects"] == "tested" else ()) if not data["checks"].get(c)]:
    raise SystemExit(f"M8 editor checks did not run: {missing}")
if set(data["biomes"]) != set(BIOMES):
    raise SystemExit(f"M8 editor did not visit every biome: {sorted(data['biomes'])}")

frames = {name: ppm(args.output / f"editor_{name}.ppm") for name in (*map(str.lower, BIOMES), "overrides", "small", "scene_after")}
for name, (_, _, pixels) in frames.items():
    if spread(pixels) < 12:
        raise SystemExit(f"M8 editor capture looks blank: {name}")
if len({frames[b.lower()][2] for b in BIOMES}) != len(BIOMES):
    raise SystemExit("M8 editor biome captures are identical")

for name in ("window_1440x900", "window_1120x720"):
    png = (args.output / f"{name}.png").read_bytes()
    if png[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit(f"Malformed window grab: {name}")
    width, height = struct.unpack(">II", png[16:24])
    logical = data["windows"][name]
    # A display smaller than the request clamps the window; the grab must still match it.
    if width < logical[0] or height < logical[1] or width * logical[1] != height * logical[0]:
        raise SystemExit(f"Window grab {name} is {width}x{height}, window was {logical}")

s = data["streaming"]
if not 0 < s["resident_pages"] <= s["page_budget"] or s["decode_failures"] or not s["nodes_generated"] or not s["origin_rebases"]:
    raise SystemExit(f"M8 editor streaming statistics failed: {s}")
if data["camera_step_error_m"] > 1e-7 or data["nodes_for_extra_focus"] < 1:
    raise SystemExit(f"M8 editor 64-bit camera or focus assertions failed: {data}")

# Streaming time is reported, not gated: this is usually a debug build under validation.
print(
    f"OK m8.editor-world: device={data['device']} nodes={s['total_nodes']:.0f} pages={s['resident_pages']:.0f}/{s['page_budget']:.0f} "
    f"peak={s['peak_resident_pages']:.0f} main_p50/95/99={s['main_ms_p50']:.2f}/{s['main_ms_p95']:.2f}/{s['main_ms_p99']:.2f}ms "
    f"io_p95={s['io_p95_ms']:.1f}ms ui_mean={data['ui']['refresh_ms_mean']:.2f}ms windows={data['windows']} validation=0/0"
)
