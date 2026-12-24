"""Grow the tree models for trees.py with ProcThreeTree (TreeGen Studio, MIT, reference/ProcThreeTree).

Runs wholly on this machine and downloads nothing. In three steps:
  1. python3 grow_trees.py --serve          serves the bundled Studio page on 127.0.0.1:47831 (needs Node)
  2. open http://127.0.0.1:47831/blender    in one browser tab, and leave it open
  3. python3 grow_trees.py [name ...]       writes build/citadel/cinema/trees/*.tge
"""
import json
import subprocess
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[5]
OUT = ROOT / "build/citadel/cinema/trees"
STUDIO = ROOT / "reference/ProcThreeTree"
# pack name, catalogue id, seed, height in metres, recipe edits
TREES = [
    ("camphor_a", 870, 11, 19, {}),
    ("camphor_b", 870, 57, 14, {}),
    ("blueoak_a", 711, 21, 16, {}),
    ("blueoak_b", 711, 75, 11, {}),
    ("evoak_a", 710, 31, 17, {}),
    ("evoak_b", 710, 83, 12, {}),
    ("zelkova_a", 164, 14, 18, {"autumn": 0, "leaf": "#55752f", "tips": "#8fae4c"}),
    ("zelkova_b", 164, 62, 13, {"autumn": 0, "leaf": "#55752f", "tips": "#8fae4c"}),
    ("katsura_a", 330, 18, 17, {}),
    ("camellia_a", 949, 9, 5.5, {}),
    ("camellia_b", 949, 44, 3.6, {}),
    ("maple_a", 11, 23, 7.5, {}),
    ("maple_b", 11, 71, 5.5, {"autumn": 0.75}),
    ("cherry_a", 6, 17, 8, {}),
    ("cherry_b", 6, 52, 6.5, {}),
    ("cedar_a", 255, 12, 27, {}),
    ("cedar_b", 255, 48, 20, {}),
    ("hinoki_a", 331, 19, 18, {}),
    ("hinoki_b", 331, 66, 12, {}),
    ("blackpine_a", 40, 13, 12, {}),
    ("blackpine_b", 40, 37, 8.5, {"variant": "windswept"}),
    ("blackpine_c", 40, 88, 6.5, {"variant": "windswept"}),
    ("palm_a", 12, 15, 14, {}),
    ("palm_b", 12, 41, 10, {}),
    ("azalea", 105, 8, 1.1, {}),
    ("camphor_c", 870, 93, 16, {}),
    ("blueoak_c", 711, 140, 13, {}),
    ("evoak_c", 710, 151, 14, {}),
    ("sasa", 204, 5, 1.0, {}),
]


def call(name, **args):
    r = urllib.request.Request("http://127.0.0.1:47831/blender/call", json.dumps(dict(name=name, args=args)).encode(), {"X-TreeGen": "1"})
    d = urllib.request.build_opener(urllib.request.ProxyHandler({})).open(r, timeout=60).read()
    return d if name == "treegen_pack" else json.loads(d)


def serve():
    code = (f"import {{ bridge }} from {json.dumps((STUDIO / 'scripts/bridge.js').as_uri())};"
            f"import {{ readFileSync }} from 'node:fs';"
            f"bridge(readFileSync({json.dumps(str(STUDIO / 'index.html'))})).listen(47831, '127.0.0.1', () => console.log('ready'))")
    subprocess.run(["node", "--input-type=module", "-e", code], check=True)


def main():
    if "--serve" in sys.argv:
        return serve()
    OUT.mkdir(parents=True, exist_ok=True)
    call("treegen_lod", profile="game", count=1, collision="none")
    for name, asset, seed, height, edits in TREES:
        if sys.argv[1:] and name not in sys.argv[1:]:
            continue
        call("treegen_select", id=asset, seed=seed)
        call("treegen_edit", height=height, **edits)
        (OUT / f"{name}.tge").write_bytes(call("treegen_pack"))
        print("GREW", name)


if __name__ == "__main__":
    main()
