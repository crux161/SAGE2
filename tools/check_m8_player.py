#!/usr/bin/env python3
"""Verify the M8 streamed world in the SDL3 player: 10 km traversal, five biomes, RT toggle, multi-focus and zero jitter."""
import argparse
import csv
import json
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--player", type=Path, required=True)
parser.add_argument("--source", type=Path, required=True)
parser.add_argument("--shader-dir", type=Path, required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()

BIOMES = ("coast", "forest", "mountain", "city", "islands")
STREAMING_P99_MS = 1.0     # the M8 exit criterion
TRAVERSAL_M = 10_000.0
# Measured on an M4 Pro at 1280x720. Single frames of a still camera differ by TAA jitter phase and SVGF
# noise (43-46 dB), and by about as much across an origin rebase (39-42 dB), so single frames cannot tell an
# origin error from noise. Means over whole jitter periods can: 65 dB for later frames of the same origin,
# 60 dB for another origin. A shadow edge moved by one pixel already costs more than 20 dB.
STATIC_PSNR_DB = 38.0
MEAN_PSNR_DB = 50.0

failures: list[str] = []


def expect(ok: bool, message: str) -> None:
    if not ok:
        failures.append(message)


for spv in args.shader_dir.glob("*.spv"):
    if any(word in spv.name.lower() for word in ("tesc", "tese", "tess", "hull", "domain")):
        raise SystemExit(f"Forbidden fixed-function tessellation shader found: {spv}")
if not list(args.shader_dir.glob("world_*.spv")):
    raise SystemExit(f"No M8 world shaders in {args.shader_dir}")

args.output.mkdir(parents=True, exist_ok=True)
names = [f"m8_{b}{s}.ppm" for b in BIOMES for s in ("", "_rt")] + [
    "m8_traversal_end.ppm", "m8_origin_a.ppm", "m8_origin_b.ppm", "m8_static_next.ppm"]
result_json, timeline_csv = args.output / "m8_player_result.json", args.output / "m8_timeline.csv"
for stale in [result_json, timeline_csv, *(args.output / n for n in names)]:
    stale.unlink(missing_ok=True)  # evidence must come from this run

res = subprocess.run([str(args.player), "--m8-self-test", "--capture-dir", str(args.output)],
                     capture_output=True, text=True, check=False)
print(res.stdout)
if res.stderr:
    print(res.stderr)
if res.returncode != 0:
    raise SystemExit(f"M8 SDL3 player failed with exit {res.returncode}")


def check_picture(path: Path) -> None:
    if not path.is_file() or path.stat().st_size < 1024:
        return expect(False, f"missing or empty capture {path.name}")
    magic, size, depth, pixels = path.read_bytes().split(b"\n", 3)
    width, height = map(int, size.split())
    if magic != b"P6" or depth != b"255" or len(pixels) != width * height * 3:
        return expect(False, f"malformed capture {path.name}")
    sample = sorted(pixels[::97])
    spread = sample[len(sample) * 95 // 100] - sample[len(sample) * 5 // 100]
    expect(spread >= 40, f"{path.name} is nearly flat (5-95 % spread {spread})")
    expect(len(set(pixels[::97])) >= 64, f"{path.name} has too few distinct values")


for name in names:
    check_picture(args.output / name)

data = json.loads(result_json.read_text())
flight, world, foci, jitter, toggle = (data[k] for k in ("traversal", "world", "multi_focus", "zero_jitter", "rt_toggle"))
with timeline_csv.open(newline="") as file:
    timeline = list(csv.DictReader(file))

expect(data["settle_timeouts"] == 0, f"{data['settle_timeouts']} times streaming did not go idle within its limit")
expect(data["validation_enabled"], "validation layers were not active, so 0 messages prove nothing")
expect(data["validation_errors"] == 0 and data["validation_warnings"] == 0,
       f"validation errors/warnings {data['validation_errors']}/{data['validation_warnings']}")

# Traversal, judged on the per-frame record as well as the player's summary of it.
expect(flight["metres"] >= TRAVERSAL_M, f"traversal covered only {flight['metres']:.0f} m")
expect(len(timeline) == flight["frames"] > 0, f"timeline has {len(timeline)} rows for {flight['frames']} frames")
if timeline:
    at = [tuple(float(row[c]) for c in "xyz") for row in timeline]
    step = max((sum((q - p) ** 2 for p, q in zip(a, b)) ** 0.5 for a, b in zip(at, at[1:])), default=0.0)
    expect(step <= flight["speed_mps"] * flight["simulated_dt_s"] * 1.25, f"the camera jumped {step:.2f} m in one frame")
    expect(at[0][0] < 100.0 and at[-1][0] > 10_000.0, f"flight ran from x={at[0][0]:.0f} to x={at[-1][0]:.0f}")
    cost = sorted(float(row["streaming_main_ms"]) for row in timeline)
    p99 = cost[min(len(cost) - 1, int(0.99 * (len(cost) - 1) + 0.5))]
    expect(p99 <= STREAMING_P99_MS, f"streaming main-thread p99 {p99:.3f} ms > {STREAMING_P99_MS} ms")
    expect(abs(p99 - flight["streaming_main_ms"]["p99"]) < 0.01, "timeline and summary disagree on the streaming p99")
    expect(sum(float(row["gpu_ms"]) > 0.0 for row in timeline) > 0.9 * len(timeline), "GPU timings are missing")
expect(flight["min_clearance_m"] >= 2.0, f"flight path comes within {flight['min_clearance_m']:.2f} m of the world")
expect(flight["end_y"] > 300.0 and 1.0 <= flight["end_clearance_m"] <= 30.0, f"flight does not end on a floating island: {flight['end_y']}")

expect(world["nodes_streamed_in"] > 500 and world["nodes_evicted"] > 100 and world["bytes_read"] > 0, "the world was not streamed")
expect(world["peak_resident_pages"] <= world["page_budget"], f"pages {world['peak_resident_pages']} > budget {world['page_budget']}")
expect(world["decode_failures"] == 0, f"{world['decode_failures']} decode failures")

for name in BIOMES:
    biome = data["biomes"][name]
    expect(biome["drawn_nodes"] > 0 and biome["gpu_ms_rt_off"] > 0 and biome["gpu_ms_rt_on"] > 0, f"{name}: nothing measured")
    expect(biome["rt_delta_rmse"] >= 0.005, f"{name}: RT on and off look the same (rmse {biome['rt_delta_rmse']})")
expect(toggle["switches_measured"] == len(BIOMES), "RT was not toggled in every biome")
expect(toggle["allocation_delta"] == 0 and toggle["bytes_delta"] == 0, f"RT toggle changed GPU allocations: {toggle}")
expect(toggle["rays_k"] > 0, "no rays were traced with RT on")

expect(foci["idle"], "streaming never went idle with a parked focus")
expect(0 < foci["parked_level0"] == foci["parked_level0_resident_own_bit"], f"parked focus is not fully resident: {foci}")
expect(0 < foci["camera_level0"] == foci["camera_level0_resident_bit0"], f"camera lost its own nodes: {foci}")
expect(foci["level0_shared"] == 0, f"distant foci share fine nodes: {foci}")
expect(foci["parked_level0_after_removal"] == 0, f"nodes of a removed focus were never released: {foci}")

expect(jitter["origin_a_x"] != jitter["origin_b_x"], "both views used the same render origin")
expect(jitter["control_mean_psnr_db"] >= MEAN_PSNR_DB, f"a still view does not converge: {jitter['control_mean_psnr_db']:.2f} dB")
expect(jitter["origin_mean_psnr_db"] >= MEAN_PSNR_DB, f"the render origin changes the image: {jitter['origin_mean_psnr_db']:.2f} dB")
expect(jitter["static_psnr_db"] >= STATIC_PSNR_DB, f"static camera is unstable: {jitter['static_psnr_db']:.2f} dB")
expect(jitter["entity_error_mm"] < 1e-3, f"entity transform lost {jitter['entity_error_mm']} mm at 10 km")

if failures:
    raise SystemExit("m8.player-world failed:\n  " + "\n  ".join(failures))

stream, gpu = flight["streaming_main_ms"], flight["gpu_frame_ms"]
print(
    f"OK m8.player-world: device={data['device']} build={data['build_type']} {flight['metres']:.0f}m/{flight['frames']}f "
    f"streaming p50/p99/max={stream['p50']:.3f}/{stream['p99']:.3f}/{stream['max']:.3f}ms over1ms={flight['streaming_frames_over_1ms']} "
    f"gpu p50/p99={gpu['p50']:.2f}/{gpu['p99']:.2f}ms cpu_p99={flight['cpu_frame_ms']['p99']:.2f}ms hitches={flight['hitches_over_33ms']} "
    f"pages={world['peak_resident_pages']}/{world['page_budget']} read={world['bytes_read'] / 1048576:.0f}MiB io_p95={world['io_p95_ms']:.2f}ms "
    f"decode_failures=0 origin_mean_psnr={jitter['origin_mean_psnr_db']:.2f}dB control={jitter['control_mean_psnr_db']:.2f}dB static_psnr={jitter['static_psnr_db']:.2f}dB "
    f"foci={foci['parked_level0']}+{foci['camera_level0']} rss={data['peak_rss_mib']:.0f}MiB validation=0/0"
)
