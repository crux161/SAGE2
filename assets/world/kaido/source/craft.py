"""Build individual Y-up glTF assets from metre-scale Z-up recipes. No world bake."""
import json
from math import cos, sin
from pathlib import Path
import struct
import subprocess
import sys

KIT = Path(__file__).resolve().parents[1]
ROOT = KIT.parents[2]
TEMP = ROOT / 'build/kaido'
sys.path.insert(0, str(ROOT / 'tools'))
from bake_world_props import cross, grain_axes, read_glb, sub, unit

# Map, scale (m per repeat), linear base colour multiplier, normal amplitude
SURFACES = {
    'stone': ('rock_surface', 1.55, (0.55, 0.74, 1), 0.48),
    'fieldstone': ('rock_surface', 2, (0.58, 0.78, 1), 0.84),
    'hearting': ('rock_surface', 1.1, (0.27, 0.26, 0.22), 0.82),
    'timber': ('rough_wood', 0.79, (0.65, 0.37, 0.21), 0.56),
    'tile': ('rock_surface', 0.82, (0.17, 0.30, 0.61), 0.12),
    'bark': ('japanese_hackberry_bark', 1.889, (0.86, 0.78, 0.68), 0.88),
    'turf': ('leafy_grass', 2, (0.55, 0.94, 0.59), 0.86),
    'bronze': (None, 1, (0.145, 0.116, 0.091), 0),
    'paper': (None, 1, (1, 0.79, 0.43), 0),
    'foliage': (None, 1, (1, 1, 1), 0),
}
XYZ = [(1, 0, 0), (0, 1, 0), (0, 0, 1)]


def rgb(c, k):
    return tuple(x * k for x in c)


def byte(x):
    return max(0, min(255, round(255 * x)))


def yup(p):
    return (p[0], p[2], -p[1])


def zup(p):
    return (p[0], -p[2], p[1])


class Model:
    def __init__(self, name):
        self.name = name
        self.groups = {}
        self.far = name.endswith("_lod1")

    def face(self, mat, pts, tint=(1, 1, 1), *, normals=None, grain=2,
             offset=(0, 0), soil=0, damp=0, wind=0, colors=None, uv=None):
        # Sum the fan normals. The first three points of a chipped cap can be collinear.
        fan = [cross(sub(pts[i], pts[0]), sub(pts[i+1], pts[0])) for i in range(1, len(pts)-1)]
        face = unit(tuple(map(sum, zip(*fan))))
        if not face:
            return
        table, indices = self.groups.setdefault(mat, ({}, []))
        _, scale, base, _ = SURFACES[mat]
        # Project along the dominant axis. The long dimension follows the grain.
        d = max(range(3), key=lambda k: abs(face[k]))
        v = grain if d != grain else (d + 2) % 3
        u = 3 - v - d
        ids = []
        for i, point in enumerate(pts):
            x, y, z = point
            n = (unit(normals[i]) if normals else None) or face
            tex = uv[i] if uv else (point[u] / scale + offset[0], -point[v] / scale + offset[1])
            # Orient the tangent in increasing U, including mirrored faces.
            tangent = unit(cross(n, XYZ[v])) or XYZ[u]
            if tangent[u] < 0:
                tangent = rgb(tangent, -1)
            hand = -1 if cross(n, tangent)[v] > 0 else 1
            contact = max(0, min(1, 1 - (z - soil) / 0.41))
            fleck = 0.53 + 0.22*sin(7*x + 3*z) + 0.23*cos(4*y - 6*z + x)
            moisture = min(1, contact*0.8 + damp)
            moss = moisture * fleck if mat in ('stone', 'fieldstone', 'bark') else 0
            mask = tuple(map(byte, (contact, moss, moisture, wind)))
            shade = (1 - 0.20*moisture) * (1 - 0.18*contact)
            albedo = colors[i] if colors else tint
            colour = tuple(byte(a*b*shade*(1-moss*k)) for a, b, k in
                           zip(albedo, base, (0.60, 0.19, 0.77)))
            frame = (*yup(tangent), hand, *tex) if SURFACES[mat][0] else ()
            key = (*yup(point), *yup(n), *frame, *colour, 255, *mask)
            ids.append(table.setdefault(key, len(table)))
        for i in range(2, len(ids)):
            indices.extend((ids[0], ids[i-1], ids[i]))

    def material(self, mat, texture):
        slug, _, _, strength = SURFACES[mat]
        pbr = dict(metallicFactor=0.82 if mat == 'bronze' else 0,
                   roughnessFactor={'bronze': 0.43, 'tile': 0.57, 'foliage': 0.64}.get(mat, 1))
        surface = dict(name=mat, pbrMetallicRoughness=pbr)
        if slug:
            pbr['baseColorTexture'] = texture(slug, 'diff')
            pbr['metallicRoughnessTexture'] = texture(slug, 'arm')
            surface['occlusionTexture'] = dict(**texture(slug, 'arm'), strength=0.5)
            surface['normalTexture'] = dict(**texture(slug, 'nor_gl'), scale=strength)
        if mat == 'paper':
            surface['emissiveFactor'] = [1, 0.51, 0.16]
        if mat == 'foliage':
            surface['doubleSided'] = True
        return surface, bool(slug)

    def write(self, folder=KIT, generator="Meiro Kaido"):
        name = self.name
        data = bytearray()
        views, accessors, materials, textures, images, nodes, meshes = [], [], [], [], [], [], []

        def texture(slug, channel=None):
            image = dict(uri=f'maps/{slug}_{channel}_1k.jpg' if channel else f'maps/{slug}')
            if image not in images:
                textures.append(dict(source=len(images)))
                images.append(image)
            return dict(index=images.index(image))

        def view(payload, target, **kwargs):
            data.extend(bytes(-len(data) % 4))
            views.append(dict(buffer=0, byteLength=len(payload), byteOffset=len(data),
                              target=target, **kwargs))
            data.extend(payload)
            return len(views) - 1

        def access(buffer, count, kind, offset=0, component=5126, **kwargs):
            accessors.append(dict(bufferView=buffer, byteOffset=offset, componentType=component,
                                  type=kind, count=count, **kwargs))
            return len(accessors) - 1

        for mat, (verts, idx) in self.groups.items():
            surface, textured = self.material(mat, texture)
            materials.append(surface)
            tangents = 'normalTexture' in surface
            vertex = struct.Struct('<12f8B' if tangents else '<8f8B' if textured else '<6f8B')
            n = len(verts)
            buf = view(b''.join(vertex.pack(*v) for v in verts), 34962, byteStride=vertex.size)
            attr = dict(POSITION=access(buf, n, 'VEC3', min=[min(v[k] for v in verts) for k in range(3)],
                                       max=[max(v[k] for v in verts) for k in range(3)]),
                        NORMAL=access(buf, n, 'VEC3', 12),
                        COLOR_0=access(buf, n, 'VEC4', vertex.size-8, 5121, normalized=True),
                        _WEATHER=access(buf, n, 'VEC4', vertex.size-4, 5121, normalized=True))
            if tangents:
                attr['TANGENT'] = access(buf, n, 'VEC4', 24)
            if textured:
                attr['TEXCOORD_0'] = access(buf, n, 'VEC2', 40 if tangents else 24)
            code, component = ('H', 5123) if n < 65536 else ('I', 5125)
            ib = view(struct.pack(f'<{len(idx)}{code}', *idx), 34963)
            prim = dict(attributes=attr, indices=access(ib, len(idx), 'SCALAR', component=component),
                        material=len(materials) - 1)
            nodes.append(dict(mesh=len(meshes), name=f'{name}.{mat}'))
            meshes.append(dict(name=mat, primitives=[prim]))
        binary = name + '.bin'
        doc = dict(asset=dict(version='2.0', generator=generator), scene=0,
                   scenes=[dict(name=name, nodes=list(range(len(nodes))))], nodes=nodes,
                   meshes=meshes, materials=materials,
                   accessors=accessors, bufferViews=views, buffers=[dict(uri=binary, byteLength=len(data))])
        if images:
            doc.update(images=images, textures=textures)
        (folder / binary).write_bytes(data)
        (folder / (name + '.gltf')).write_text(json.dumps(doc, indent=2) + '\n')
        print(name, sum(len(t)//3 for _, t in self.groups.values()), 'triangles')


def sculpt(name):
    path = TEMP / (name + '.glb')
    subprocess.run(['sculta', 'eval', '--scene', KIT / 'source' / (name + '.sculta'),
                    '--out', path], check=True, stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    model = Model(name)
    for j, (mat, pos, nrm, tris) in enumerate(read_glb(path)):
        axes = grain_axes(pos, tris) if mat == 'timber' else None
        for tri in tris:
            model.face(mat, [zup(pos[i]) for i in tri], normals=[zup(nrm[i]) for i in tri],
                       grain=(0, 2, 1)[axes[tri[0]]] if axes else 2,
                       offset=(j*0.37, j*0.83))
    model.write()


if __name__ == '__main__':
    TEMP.mkdir(exist_ok=True, parents=True)
    for name in ('dohyo', 'joyato', 'sekisho'):
        sculpt(name)
    from masonry import terraces
    from enoki import mound
    from fern import fern
    terraces(Model)
    mound(Model)
    plant = Model("yabusotetsu")
    fern(plant)
    plant.write()
