# SPDX-License-Identifier: Apache-2.0
"""GPU regression: same-primitive alpha layers, mirrored winding, >32 maps, camera clips.

Generates its own tiny PNG/glTF bundle; Blender is neither imported nor needed.
"""

import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import zlib

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--program", type=Path, required=True)
p.add_argument("--output", type=Path, required=True)
a = p.parse_args()
a.output.mkdir(parents=True, exist_ok=True)


def png(path):
    def chunk(kind, data):
        return (
            struct.pack(">I", len(data))
            + kind
            + data
            + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
        )

    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">2I5B", 2, 1, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(bytes((0, 255, 0, 0, 0, 0, 255, 0, 255))))
        + chunk(b"IEND", b"")
    )


for mode in ("MASK", "BLEND", "SCALE"):
    extent_scale = 1e-5 if mode == "SCALE" else 1.0
    alpha_mode = "MASK" if mode == "SCALE" else mode
    directory = a.output / mode
    directory.mkdir(parents=True, exist_ok=True)
    bundle = directory / "bundle"
    bundle.mkdir(exist_ok=True)
    png(bundle / "alpha.png")
    # Camera looks down -Z. One mesh primitive contains a rejected front layer
    # and an accepted back layer. Skipping an entire entity cannot pass this.
    positions = []
    uv = []
    for z, u in ((3, 0.25), (2, 0.75), (4.5, 0.75)):
        positions.extend((-4, -3, z, 4, -3, z, 0, 4, z))
        uv.extend((u, 0.5) * 3)
    positions = [value * extent_scale for value in positions]
    data = struct.pack("<27f18f", *positions, *uv)
    (bundle / "scene.bin").write_bytes(data)
    primitives = [
        {"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "material": 40},
        {"attributes": {"POSITION": 2, "TEXCOORD_0": 3}, "material": 41},
    ]
    materials = [
        {
            "pbrMetallicRoughness": {
                "baseColorTexture": {"index": 0},
                "metallicFactor": 0,
            }
        }
        for _ in range(41)
    ]
    materials[40].update(alphaMode=alpha_mode, alphaCutoff=0.5, doubleSided=False)
    materials.append(
        {"pbrMetallicRoughness": {"baseColorFactor": [1, 0, 1, 1], "metallicFactor": 0}}
    )
    gltf = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [
            {
                "name": "Mirrored layers",
                "mesh": 0,
                "scale": [-1 / extent_scale, 1 / extent_scale, 1 / extent_scale],
                "extras": {"sage2": {"object_key": "layers"}},
            }
        ],
        "meshes": [{"primitives": primitives}],
        "materials": materials,
        "textures": [{"source": 0}],
        "images": [{"uri": "alpha.png"}],
        "buffers": [{"uri": "scene.bin", "byteLength": len(data)}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": 108},
            {"buffer": 0, "byteOffset": 108, "byteLength": 72},
        ],
        "accessors": [
            {
                "bufferView": 0,
                "byteOffset": 0,
                "componentType": 5126,
                "count": 6,
                "type": "VEC3",
                "min": [v * extent_scale for v in [-4, -3, 2]],
                "max": [v * extent_scale for v in [4, 4, 3]],
            },
            {
                "bufferView": 1,
                "byteOffset": 0,
                "componentType": 5126,
                "count": 6,
                "type": "VEC2",
            },
            {
                "bufferView": 0,
                "byteOffset": 72,
                "componentType": 5126,
                "count": 3,
                "type": "VEC3",
                "min": [v * extent_scale for v in [-4, -3, 4.5]],
                "max": [v * extent_scale for v in [4, 4, 4.5]],
            },
            {
                "bufferView": 1,
                "byteOffset": 48,
                "componentType": 5126,
                "count": 3,
                "type": "VEC2",
            },
        ],
    }
    sidecar = {
        "schema_version": 1,
        "gltf": "scene.gltf",
        "source": "generated material layers",
        "coordinates": {"scene_meters_per_unit": 1},
        "custom_properties": {},
        "source_camera": {
            "type": "PERSP",
            "position_meters": [0, 0, 5],
            "forward_y_up": [0, 0, -1],
            "up_y_up": [0, 1, 0],
            "fov_y_degrees": 50,
            "near_meters": 1,
            "far_meters": 100,
        },
        "objects": [{"object_key": "layers", "node": 0, "meta": {}}],
    }
    (bundle / "scene.gltf").write_text(json.dumps(gltf))
    (bundle / "scene.sage_meta.json").write_text(json.dumps(sidecar))
    env = os.environ.copy()
    env["SAGE2_IMPORT_DEBUG"] = "4"
    run = subprocess.run(
        [
            str(a.program),
            "--import-bundle",
            str(bundle.resolve()),
            "--import-report",
            str((directory / "result.json").resolve()),
            "--capture-dir",
            str(directory.resolve()),
        ],
        capture_output=True,
        text=True,
        env=env,
        timeout=90,
    )
    (directory / "editor.log").write_text(run.stdout + run.stderr)
    assert run.returncode == 0, run.stdout + run.stderr
    report = json.loads((directory / "result.json").read_text())
    assert report["validation_errors"] == report["validation_warnings"] == 0, report
    assert abs(report["center_pick"]["distance"] - 3) < 1e-5, report["center_pick"]
    raw = (directory / "import_scene.ppm").read_bytes()
    magic, dimensions, maximum, pixels = raw.split(b"\n", 3)
    assert magic == b"P6" and maximum == b"255"
    width, height = map(int, dimensions.split())
    index = ((height // 2) * width + width // 2) * 3
    r, g, b = pixels[index : index + 3]
    assert g > 80 and g > r * 4 and g > b * 4, (mode, (r, g, b))
    print(
        f"PASS {mode}: alpha rejection within one primitive, mirrored single-sided material, descriptor >32, near plane; center={(r, g, b)}, validation=0/0"
    )
