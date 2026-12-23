# SPDX-License-Identifier: Apache-2.0
"""Import locally exported sample bundles through the real SAGE·Lab/C11/GPU path."""

import argparse
import json
import math
import os
from pathlib import Path
import subprocess
import time

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--program", type=Path, required=True)
p.add_argument("--bundle-root", type=Path, action="append", required=True)
p.add_argument("--output", type=Path, required=True)
p.add_argument("--timeout", type=int, default=600)
p.add_argument("--exclude", action="append", default=[])
a = p.parse_args()
a.output.mkdir(parents=True, exist_ok=True)


def multiply(x, y):
    return [
        sum(x[k * 4 + r] * y[c * 4 + k] for k in range(4))
        for c in range(4)
        for r in range(4)
    ]


def local(n):
    if "matrix" in n:
        return n["matrix"]
    x, y, z, w = n.get("rotation", [0, 0, 0, 1])
    sx, sy, sz = n.get("scale", [1, 1, 1])
    tx, ty, tz = n.get("translation", [0, 0, 0])
    return [
        (1 - 2 * (y * y + z * z)) * sx,
        2 * (x * y + w * z) * sx,
        2 * (x * z - w * y) * sx,
        0,
        2 * (x * y - w * z) * sy,
        (1 - 2 * (x * x + z * z)) * sy,
        2 * (y * z + w * x) * sy,
        0,
        2 * (x * z + w * y) * sz,
        2 * (y * z - w * x) * sz,
        (1 - 2 * (x * x + y * y)) * sz,
        0,
        tx,
        ty,
        tz,
        1,
    ]


summary = []
for path in sorted(
    {
        p.resolve()
        for root in a.bundle_root
        for p in root.rglob("scene.gltf")
        if (p.parent / "scene.sage_meta.json").is_file()
    }
):
    name = path.parent.parent.name if path.parent.name == "export" else path.parent.name
    if any(Path(name).match(pattern) for pattern in a.exclude):
        continue
    directory = a.output / name
    directory.mkdir(parents=True, exist_ok=True)
    started = time.monotonic()
    env = os.environ.copy()
    env["SAGE2_IMPORT_STRESS"] = "0"
    record = {"sample": name, "bundle": str(path.parent)}
    try:
        with (directory / "editor.log").open("w") as log:
            run = subprocess.run(
                [
                    str(a.program),
                    "--import-bundle",
                    str(path.parent),
                    "--import-report",
                    str((directory / "result.json").resolve()),
                    "--capture-dir",
                    str(directory.resolve()),
                ],
                env=env,
                stdout=log,
                stderr=subprocess.STDOUT,
                timeout=a.timeout,
            )
        assert run.returncode == 0, f"Editor exit {run.returncode}; see editor.log"
        report = json.loads((directory / "result.json").read_text())
        gltf = json.loads(path.read_text())
        assert report["validation_errors"] == report["validation_warnings"] == 0, (
            "Vulkan validation failed"
        )
        nodes = {
            int(n["node"]): n
            for n in report["nodes"]
            if n["primitive"] == 4294967295 and n["node"] != 4294967295
        }
        root = next(n for n in report["nodes"] if n["node"] == 4294967295)
        source = json.loads((path.parent / "scene.sage_meta.json").read_text())
        unit = source["coordinates"]["scene_meters_per_unit"]
        assert all(
            math.isclose(root["world"][i], unit, rel_tol=1e-6) for i in (0, 5, 10)
        ), "Incorrect root scale"
        stack = [
            (i, root["world"], root["entity"])
            for i in gltf["scenes"][gltf.get("scene", 0)]["nodes"]
        ]
        while stack:
            i, parent, parent_entity = stack.pop()
            node = gltf["nodes"][i]
            world = multiply(parent, local(node))
            actual = nodes[i]
            assert actual["parent"] == parent_entity, (i, "parent")
            assert all(
                math.isclose(x, y, abs_tol=1e-4, rel_tol=2e-5)
                for x, y in zip(world, actual["world"])
            ), (i, "world matrix")
            stack.extend(
                (child, world, actual["entity"]) for child in node.get("children", [])
            )
        expected_primitives = sum(
            len(gltf["meshes"][n["mesh"]]["primitives"])
            for n in gltf["nodes"]
            if "mesh" in n
        )
        assert len(report["nodes"]) == len(nodes) + expected_primitives + 1, (
            "Missing primitive entities"
        )
        record.update(
            status="passed",
            nodes=len(nodes),
            primitives=expected_primitives,
            materials=len(gltf.get("materials", [])),
            images=len(gltf.get("images", [])),
            validation_errors=0,
            validation_warnings=0,
        )
    except (
        AssertionError,
        OSError,
        ValueError,
        KeyError,
        subprocess.TimeoutExpired,
    ) as error:
        record.update(status="failed", error=str(error))
    record["seconds"] = round(time.monotonic() - started, 2)
    summary.append(record)
    (a.output / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(json.dumps(record), flush=True)
raise SystemExit(any(r["status"] != "passed" for r in summary))
