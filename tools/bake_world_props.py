#!/usr/bin/env python3
"""Bake the sculpted world props into assets/world/props.s2p.

Sources are assets/world/*.sculta and the pieces of the Kaidō, Mori, Machi and Citadel kits
listed in KIT. Alpha-masked parts of a kit piece are left out: the world has no alpha test.
Machi and Citadel paint from trim sheets; the band a face samples decides its material here.

Regenerate after editing a source (needs the `sculta` CLI, tested with v0.4.7):

    python3 tools/bake_world_props.py [--sculta PATH] [--glb-dir DIR]

The binary is committed, so a normal build never runs sculta; the build only turns it
into a header:

    python3 tools/bake_world_props.py --embed assets/world/props.s2p --header OUT.hpp

--check re-bakes in memory and fails if the committed binary is stale.

File layout, little-endian (engine/src/world/prop_blob.cpp is the reader):
    header  32  magic "S2PR", version, total bytes, mesh count, fnv1a64 of all that
                follows the header (one step per u32), two zero words
    record  64  name[16], min xyz, max xyz (f32), vertex byte offset, vertex count,
                index byte offset, index count, two zero words
    vertex  12  position u16x3 across min..max, octahedral normal s16x2,
                material u8, grain axis u8 (0 x, 1 y, 2 z)
    index    2  u16 triangle list, counter-clockwise seen from outside
Axes are the engine's (Y up); sculta's Z-up sources are converted by its GLB export.
"""
import argparse
import json
import math
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
SOURCES = ROOT / 'assets' / 'world'
VERSION = 1
# Order is the material id read by sculpted_material() in shaders/lighting_gbuffer.slang.
MATERIALS = ('paint', 'stone', 'timber', 'bronze', 'paper', 'plaster', 'tile', 'lacquer', 'rock', 'turf', 'hearting',
             'fieldstone_grey', 'fieldstone_warm', 'fieldstone_green', 'fieldstone_dark',
             'cedar_bark', 'heartwood', 'polypore', 'moss', 'mossy_stone',
             'masonry', 'whitewash', 'boards_dark', 'boards_pale', 'kawara', 'lattice', 'iron', 'crimson', 'gold', 'glow', 'windows', 'ashlar',
             'river_stone', 'driftwood')
# Used as they are, at the detail the running world can afford.
KIT = {'dohyo': 'kaido/source/dohyo.sculta', 'ishigaki': 'kaido/ishigaki_a_lod1.gltf', 'ishigaki_corner': 'kaido/ishigaki_corner_lod1.gltf',
       **{name: f'mori/{name}_lod1.gltf' for name in ('nurse_log', 'split_log', 'snag', 'erratic', 'shelf', 'scree')}}
# Buildings stand on the middle of their footprint: width and depth in metres. The front looks along +Z.
BUILDINGS = {
    'keep': ('machi/civic_archive_keep', 12, 12), 'water_tower': ('machi/water_tower_cistern', 8, 8), 'market': ('machi/covered_market_hall', 12, 8),
    'hoist_depot': ('machi/cliffside_hoist_depot', 10, 8), 'shopfront': ('machi/machiya_shopfront', 4, 8), 'granary': ('machi/warehouse_granary', 8, 6),
    'row_house': ('machi/narrow_row_house', 4, 6), 'tenement': ('machi/dense_tenement_block', 8, 6), 'courtyard': ('machi/courtyard_house', 10, 10),
    'slope_house': ('machi/vertical_slope_house', 6, 6), 'duplex': ('machi/stepped_duplex', 8, 8), 'stilt_house': ('machi/cliff_stilt_house', 6, 6),
    'curtain': ('citadel/citadel_curtain_wall', 32, 12), 'bastion': ('citadel/citadel_corner_bastion', 24, 24), 'spire_tower': ('citadel/citadel_twin_spire_tower', 16, 16),
    'palace': ('citadel/citadel_crown_palace', 32, 32), 'grand_stair': ('citadel/citadel_grand_stair', 16, 40), 'city_gate': ('citadel/citadel_harbor_gate', 32, 18)}
KIT |= {name: path + '_lod1.gltf' for name, (path, _, _) in BUILDINGS.items()}
# Bottom edge of each band of the two trim sheets in glTF v, from their source/kit.py.
TRIMS = {'machi': ((0.750, 'masonry'), (0.5625, 'plaster'), (0.375, 'boards'), (0.1875, 'kawara'), (0.125, 'timber'), (0.0625, 'lattice'), (0.0, 'iron')),
         'citadel': ((0.750, 'ashlar'), (0.500, 'whitewash'), (0.3125, 'windows'), (0.1875, 'crimson'), (0.0625, 'kawara'), (0.0, 'timber'))}
ACCENTS = {'accent_gold': 'gold', 'accent_bronze': 'bronze', 'accent_lantern': 'glow', 'lantern_jade': 'glow', 'lantern_tallow': 'glow', 'lantern_sodium': 'glow'}
# A kit's own material names, where they differ from or clash with ours.
RENAMED = {'mori': {'sugi': 'cedar_bark', 'stone': 'mossy_stone'}}
COMPONENTS = {5121: ('B', 1), 5123: ('H', 2), 5125: ('I', 4), 5126: ('f', 4)}
WIDTH = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def unit(a):
    n = math.sqrt(dot(a, a))
    return (a[0] / n, a[1] / n, a[2] / n) if n > 1e-12 else None


def read_glb(path):
    """Yield (material name, positions, normals, triangles, colours, texture coordinates) per primitive, node transform applied."""
    data = path.read_bytes()
    if path.suffix == '.gltf':
        doc = json.loads(data)
        blob = (path.parent / doc['buffers'][0]['uri']).read_bytes()
    else:
        if data[:4] != b'glTF' or struct.unpack_from('<I', data, 4)[0] != 2:
            raise SystemExit(f'{path}: not a glTF 2 binary')
        size = struct.unpack_from('<I', data, 12)[0]
        doc = json.loads(data[20:20 + size])
        blob = data[20 + size + 8:]

    def accessor(i):
        a = doc['accessors'][i]
        v = doc['bufferViews'][a['bufferView']]
        code, width = COMPONENTS[a['componentType']]
        n = WIDTH[a['type']]
        stride = v.get('byteStride', width * n)
        at = v.get('byteOffset', 0) + a.get('byteOffset', 0)
        return [struct.unpack_from(f'<{n}{code}', blob, at + k * stride) for k in range(a['count'])]

    def matrix(node):
        if 'matrix' in node:
            m = node['matrix']
            return [[m[c * 4 + r] for c in range(4)] for r in range(3)]
        x, y, z, w = node.get('rotation', (0, 0, 0, 1))
        s, t = node.get('scale', (1, 1, 1)), node.get('translation', (0, 0, 0))
        r = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
             [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
             [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        return [[r[i][0] * s[0], r[i][1] * s[1], r[i][2] * s[2], t[i]] for i in range(3)]

    def compose(a, b):
        return [[sum(a[i][k] * b[k][j] for k in range(3)) + (a[i][3] if j == 3 else 0) for j in range(4)] for i in range(3)]

    stack = [(n, [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0]]) for n in reversed(doc['scenes'][doc.get('scene', 0)]['nodes'])]
    while stack:
        index, parent = stack.pop()
        node = doc['nodes'][index]
        m = compose(parent, matrix(node))
        stack += [(c, m) for c in reversed(node.get('children', []))]
        if 'mesh' not in node:
            continue
        rows = [r[:3] for r in m]
        # Cofactors: right for non-uniform scale, and their determinant shows a mirrored node.
        cof = (cross(rows[1], rows[2]), cross(rows[2], rows[0]), cross(rows[0], rows[1]))
        mirrored = dot(rows[0], cof[0]) < 0
        for prim in doc['meshes'][node['mesh']]['primitives']:
            if prim.get('mode', 4) != 4:
                raise SystemExit(f'{path}: only triangle lists are supported')
            material = doc['materials'][prim['material']]
            if material.get('alphaMode') == 'MASK':
                continue
            pos = [tuple(dot(r[:3], p) + r[3] for r in m) for p in accessor(prim['attributes']['POSITION'])]
            sign = -1 if mirrored else 1
            nrm = [tuple(sign * dot(c, n) for c in cof) for n in accessor(prim['attributes']['NORMAL'])]
            idx = [i[0] for i in accessor(prim['indices'])]
            tris = [tuple(idx[k:k + 3]) for k in range(0, len(idx), 3)]
            if mirrored:
                tris = [(a, c, b) for a, b, c in tris]
            colour = accessor(prim['attributes']['COLOR_0']) if 'COLOR_0' in prim['attributes'] else None
            uv = accessor(prim['attributes']['TEXCOORD_0']) if 'TEXCOORD_0' in prim['attributes'] else None
            yield material['name'], pos, nrm, tris, colour, uv


def solids(pos, tris):
    """Id of the connected solid each vertex belongs to."""
    ids = {}
    of = [ids.setdefault(tuple(round(c * 1e5) for c in p), len(ids)) for p in pos]
    root = list(range(len(ids)))

    def find(a):
        while root[a] != a:
            root[a] = root[root[a]]
            a = root[a]
        return a
    for t in tris:
        a = find(of[t[0]])
        root[find(of[t[1]])] = a
        root[find(of[t[2]])] = a
    return [find(i) for i in of]


def grain_axes(pos, of):
    """Longest axis of each vertex's solid: the way timber is sawn."""
    box = {}
    for p, i in zip(pos, of):
        lo, hi = box.setdefault(i, ([math.inf] * 3, [-math.inf] * 3))
        for k in range(3):
            lo[k], hi[k] = min(lo[k], p[k]), max(hi[k], p[k])
    axis = {r: max(range(3), key=lambda k: hi[k] - lo[k]) for r, (lo, hi) in box.items()}
    return [axis[i] for i in of]


def stone_shades(colour, of):
    """Fieldstone keeps the tint painted on each stone, as the nearest of four materials."""
    total = {}
    for c, i in zip(colour, of):
        s = total.setdefault(i, [0.0] * 4)
        for k in range(3):
            s[k] += c[k]
        s[3] += 1
    mean = {i: [s[k] / s[3] for k in range(3)] for i, s in total.items()}
    # A quarter each: the warmest, the greenest of the rest, then dark and light.
    left, shade, quarter = sorted(mean), {}, len(mean) // 4
    for name, score in (('warm', lambda m: (m[0] - m[2]) / sum(m)), ('green', lambda m: (2 * m[1] - m[0] - m[2]) / sum(m)), ('dark', lambda m: -sum(m))):
        picked = sorted(left, key=lambda i: -score(mean[i]))[:quarter]
        shade |= {i: name for i in picked}
        left = [i for i in left if i not in shade]
    shade |= {i: 'grey' for i in left}
    return ['fieldstone_' + shade[i] for i in of]


def trim_material(kit, sheet, v):
    """World material of a face that samples height v of a trim sheet."""
    if sheet in ACCENTS:
        return ACCENTS[sheet]
    if sheet == 'citadel_cliff':
        return 'ashlar'
    band = next(name for bottom, name in TRIMS[kit] if v >= bottom)
    if band == 'boards':
        return 'boards_dark' if sheet == 'trim_charred' else 'boards_pale'
    return 'crimson' if sheet == 'citadel_crimson' and band == 'whitewash' else band


def standing(name, parts):
    """A kit building moved onto the middle of its footprint. The gate leaves its quay behind and gets deeper footings: it stands on a causeway."""
    _, width, depth = BUILDINGS[name]
    for material, pos, nrm, tris, colour, uv in parts:
        if name == 'city_gate':
            of, front = solids(pos, tris), {}
            for p, i in zip(pos, of):
                box = front.setdefault(i, [p[2], p[2]])
                box[0], box[1] = min(box[0], p[2]), max(box[1], p[2])
            tris = [t for t in tris if sum(front[of[t[0]]]) < 0.6]
            pos = [(p[0], -16.0 if p[1] < -5.9 else p[1], p[2]) for p in pos]
        used = {i: k for k, i in enumerate(sorted({i for t in tris for i in t}))}
        if used:
            pick = lambda values: values and [values[i] for i in used]
            yield (material, [(p[0] - width / 2, p[1], p[2] + depth / 2) for p in pick(pos)], pick(nrm), [tuple(used[i] for i in t) for t in tris], pick(colour), pick(uv))


def octahedral(n):
    s = abs(n[0]) + abs(n[1]) + abs(n[2])
    x, y = n[0] / s, n[1] / s
    if n[2] < 0:
        x, y = (1 - abs(y)) * math.copysign(1, x), (1 - abs(x)) * math.copysign(1, y)
    return tuple(int(math.floor(max(-1.0, min(1.0, c)) * 32767 + 0.5)) for c in (x, y))


def bake_mesh(name, path):
    parts = list(standing(name, read_glb(path)) if name in BUILDINGS else read_glb(path))
    f32 = lambda v: struct.unpack('<f', struct.pack('<f', v))[0]
    lo = [f32(min(p[k] for part in parts for p in part[1])) for k in range(3)]
    hi = [f32(max(p[k] for part in parts for p in part[1])) for k in range(3)]
    step = [(hi[k] - lo[k]) / 65535 for k in range(3)]
    vertices, table, indices, dropped = [], {}, [], 0
    renamed = RENAMED.get(path.parent.name, {})
    for material, pos, nrm, tris, colour, uv in parts:
        material = renamed.get(material, material)
        of = solids(pos, tris)
        axes = grain_axes(pos, of)
        names = (stone_shades(colour, of) if material == 'fieldstone' else
                 [trim_material(path.parent.name, material, v) for _, v in uv or [(0.0, 0.0)] * len(pos)] if name in BUILDINGS else [material] * len(pos))
        for unknown in set(names) - set(MATERIALS):
            raise SystemExit(f'{name}: unknown material "{unknown}"')
        mats = [MATERIALS.index(m) for m in names]
        q = [tuple(max(0, min(65535, round((p[k] - lo[k]) / step[k]))) for k in range(3)) for p in pos]
        for t in tris:
            p = [tuple(lo[k] + q[i][k] * step[k] for k in range(3)) for i in t]
            face = cross(sub(p[1], p[0]), sub(p[2], p[0]))
            longest = max(dot(e, e) for e in (sub(p[1], p[0]), sub(p[2], p[1]), sub(p[0], p[2])))
            # Quantisation can flatten a sliver: twice its area against its longest edge.
            if longest == 0 or math.sqrt(dot(face, face)) < 1e-3 * longest and math.sqrt(dot(face, face)) < 1e-6:
                dropped += 1
                continue
            # A few faces of the kits are wound against their own normals.
            if name in BUILDINGS and dot(face, tuple(sum(nrm[i][k] for i in t) for k in range(3))) < 0:
                t, face = (t[0], t[2], t[1]), tuple(-v for v in face)
            for i in t:
                n = unit(nrm[i]) or unit(face)
                key = (*q[i], *octahedral(n), mats[i], axes[i])
                if key not in table:
                    table[key] = len(vertices)
                    vertices.append(key)
                indices.append(table[key])
    if len(vertices) > 65535:
        raise SystemExit(f'{name}: too many vertices')
    print(f'{name:14s} {len(indices) // 3:5d} triangles {len(vertices):5d} vertices  '
          f'min {lo[0]:7.3f} {lo[1]:7.3f} {lo[2]:7.3f}  max {hi[0]:7.3f} {hi[1]:7.3f} {hi[2]:7.3f}  slivers dropped {dropped}')
    return name, lo, hi, vertices, indices


def fnv1a64_words(data):
    h = 0xcbf29ce484222325
    for (w,) in struct.iter_unpack('<I', data):
        h = ((h ^ w) * 0x100000001b3) & 0xffffffffffffffff
    return h


def sources():
    return {p.stem: p for p in SOURCES.glob('*.sculta')} | {name: SOURCES / path for name, path in KIT.items()}


def bake(glb_dir):
    meshes = [bake_mesh(name, path if path.suffix == '.gltf' else glb_dir / (name + '.glb')) for name, path in sorted(sources().items())]
    at = 32 + 64 * len(meshes)
    records, payload = b'', b''
    for name, lo, hi, vertices, indices in meshes:
        vb = b''.join(struct.pack('<3H2h2B', *v) for v in vertices)
        ib = struct.pack(f'<{len(indices)}H', *indices)
        ib += b'\0' * (-len(ib) % 4)
        records += struct.pack('<16s6f6I', name.encode(), *lo, *hi, at + len(payload), len(vertices), at + len(payload) + len(vb), len(indices), 0, 0)
        payload += vb + ib
    body = records + payload
    return struct.pack('<4s3IQ2I', b'S2PR', VERSION, 32 + len(body), len(meshes), fnv1a64_words(body), 0, 0) + body


def embed(source, header):
    data = source.read_bytes()
    if data[:4] != b'S2PR' or len(data) % 4 or struct.unpack_from('<I', data, 8)[0] != len(data):
        raise SystemExit(f'{source}: not a world prop file')
    words = struct.unpack(f'<{len(data) // 4}I', data)
    lines = [', '.join(f'0x{w:08x}' for w in words[i:i + 12]) for i in range(0, len(words), 12)]
    header.parent.mkdir(parents=True, exist_ok=True)
    header.write_text('// Generated from assets/world/props.s2p. Do not edit.\n#pragma once\n#include <cstdint>\n'
                      'namespace sage2::world {\ninline constexpr std::uint32_t world_props_s2p[] = {\n' + ',\n'.join(lines) + '};\n}\n')


def main():
    p = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--sculta', default=shutil.which('sculta') or 'sculta', help='sculta executable')
    p.add_argument('--glb-dir', type=Path, help='keep the intermediate GLBs here')
    p.add_argument('--output', type=Path, default=SOURCES / 'props.s2p')
    p.add_argument('--check', action='store_true', help='compare with --output instead of writing it')
    p.add_argument('--embed', type=Path, help='only convert this .s2p into --header')
    p.add_argument('--header', type=Path)
    a = p.parse_args()
    if a.embed:
        if not a.header:
            p.error('--embed needs --header')
        embed(a.embed, a.header)
        return
    with tempfile.TemporaryDirectory() as temp:
        glb_dir = a.glb_dir or Path(temp)
        glb_dir.mkdir(parents=True, exist_ok=True)
        for name, source in sorted(sources().items()):
            if source.suffix == '.gltf':
                continue
            run = subprocess.run([a.sculta, 'eval', '--scene', str(source), '--out', str(glb_dir / (name + '.glb'))],
                                 stdin=subprocess.DEVNULL, capture_output=True, text=True)
            if run.returncode or not run.stdout.startswith('OK'):
                raise SystemExit(f'{source.name}: {run.stdout}{run.stderr}')
        data = bake(glb_dir)
    if a.check:
        if not a.output.exists() or a.output.read_bytes() != data:
            raise SystemExit(f'{a.output} is stale: run tools/bake_world_props.py')
        print(f'{a.output.name} is up to date ({len(data)} bytes)')
        return
    a.output.write_bytes(data)
    print(f'{a.output}: {len(data)} bytes')


if __name__ == '__main__':
    main()
