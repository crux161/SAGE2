#!/usr/bin/env python3
"""Start the streamed world several times without validation layers and expect every start to draw its frames.

The layers give each Vulkan object a handle of its own. Without them a new buffer may get the handle of the one just freed,
and a stale descriptor then lets a shader read freed memory: about every third start never finished its first frame."""
import argparse
from pathlib import Path
import subprocess
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--player", type=Path, required=True)
parser.add_argument("--output", type=Path, required=True)
parser.add_argument("--starts", type=int, default=12)
parser.add_argument("--limit", type=float, default=20.0, help="seconds that a start may take")
args = parser.parse_args()

args.output.mkdir(parents=True, exist_ok=True)
world = args.output / "world.sage2world"
command = [str(args.player), "--world", "--no-validation", "--first-frames", "40", "--world-file", str(world), "--capture-dir", str(args.output)]
if not world.is_file():  # the first one also cooks the world, which takes its time
    subprocess.run([*command, "--cook"], check=True, timeout=240)
for i in range(args.starts):
    begin = time.monotonic()
    try:
        res = subprocess.run(command, capture_output=True, text=True, check=False, timeout=args.limit)
    except subprocess.TimeoutExpired:
        raise SystemExit(f"start {i + 1} of {args.starts} did not finish its first frames within {args.limit:.0f} s") from None
    if res.returncode != 0 or "FIRST 40 frames" not in res.stdout:
        raise SystemExit(f"start {i + 1} of {args.starts} failed with exit {res.returncode}: {res.stdout}{res.stderr}")
    print(f"start {i + 1}: {time.monotonic() - begin:.1f} s")
