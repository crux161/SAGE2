#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Turn the triangles show_test writes into a .glb that sage2_player and SAGE·Lab can open."""
import json
from pathlib import Path
import struct
import sys
import zlib

source, target = map(Path, sys.argv[1:3])
raw = source.read_bytes()
count = len(raw) // 96
positions, normals, uvs = bytearray(), bytearray(), bytearray()
low, high = [1e9] * 3, [-1e9] * 3
for i in range(count):
    f = struct.unpack_from('<24f', raw, i * 96)
    for v in range(3):
        p, material, n = f[v * 4:v * 4 + 3], f[3], f[12 + v * 4:15 + v * 4]
        positions += struct.pack('<3f', *p)
        normals += struct.pack('<3f', *n)
        uvs += struct.pack('<2f', (material + 0.5) / 4, 0.5)
        low, high = [min(a, b) for a, b in zip(low, p)], [max(a, b) for a, b in zip(high, p)]


def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))


# One 32-pixel stripe per material: air, soil, rock, bedrock.
stripe = b''.join(bytes(c) * 32 for c in ((255, 0, 255), (134, 88, 52), (128, 126, 122), (58, 58, 66)))
png = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 128, 8, 8, 2, 0, 0, 0))
       + chunk(b'IDAT', zlib.compress((b'\0' + stripe) * 8)) + chunk(b'IEND', b''))
png += b'\0' * (-len(png) % 4)
views, blob = [], b''
for data in (positions, normals, uvs, png):
    views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': len(data)})
    blob += bytes(data)
accessor = lambda view, kind, **more: {'bufferView': view, 'componentType': 5126, 'count': count * 3, 'type': kind, **more}
document = json.dumps({
    'asset': {'version': '2.0', 'generator': 'SAGE2 voxel-dig trial'}, 'scene': 0, 'scenes': [{'nodes': [0]}], 'nodes': [{'mesh': 0}],
    'meshes': [{'primitives': [{'attributes': {'POSITION': 0, 'NORMAL': 1, 'TEXCOORD_0': 2}, 'material': 0}]}],
    'materials': [{'pbrMetallicRoughness': {'baseColorTexture': {'index': 0}, 'metallicFactor': 0, 'roughnessFactor': 0.9}}],
    'textures': [{'source': 0}], 'images': [{'bufferView': 3, 'mimeType': 'image/png'}],
    'accessors': [accessor(0, 'VEC3', min=low, max=high), accessor(1, 'VEC3'), accessor(2, 'VEC2')],
    'bufferViews': views, 'buffers': [{'byteLength': len(blob)}]}).encode()
document += b' ' * (-len(document) % 4)
target.write_bytes(struct.pack('<III', 0x46546C67, 2, 28 + len(document) + len(blob)) + struct.pack('<II', len(document), 0x4E4F534A)
                   + document + struct.pack('<II', len(blob), 0x004E4942) + blob)
print(f'{target}: {count} triangles')
