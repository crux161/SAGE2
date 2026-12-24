"""Shared foundation for the cinematic Meiro citadel (Blender 5.3, numpy).

World: metres, x east, y north, z up, sea level 0, citadel centred on the origin.
The architecture is at true scale: a storey is 4 m, a person 1.7 m, the walls 320 m across.
"""
import math
from pathlib import Path

import bpy
import numpy as np
from mathutils import Matrix, Vector

WORLD = Path(__file__).resolve().parents[3]          # assets/world
OUT = WORLD.parents[1] / "build/citadel/cinema"

# ---- Layout read off the hand-drawn plan (0.865 m per pixel, plan centre = origin) -------------------
HALF = 160.0                     # half width of the outer ring
COURT_Z = 46.0                   # south forecourt, top of the grand stair
QUAY_Z = 4.0                     # harbour quay
STAIR = dict(top=(0.0, -150.0, COURT_Z), landing=(-34.0, -186.0, 24.0), foot=(16.0, -214.0, QUAY_Z))
FALL = dict(lip=(-74.0, -164.0, 47.0), pool=(-78.0, -186.0, 0.0), width=13.0)
SPIRE = (-128.0, -96.0)          # twin-spired watchtower, on the south-west shoulder
CROWN = (12.0, 14.0)             # centre of the summit keep
SEA_GATE = (168.0, -39.0)        # mouth of the underground ocean, opening east
OVERLOOK = (112.0, -232.0, 34.0)  # terrace on the south-east headland (foreground of the sketch)
NORTH_BRIDGE = ((-82.0, 418.0), (-74.0, 476.0))
TRUSS = ((262.0, -112.0, 26.0), (318.0, -164.0, 26.0))
ISLETS = [(-346, 182, 74, 92, 40), (229, 363, 86, 62, 44), (506, 117, 78, 88, 52), (337, -186, 96, 92, 50)]


# ---- Noise --------------------------------------------------------------------------------------------
def _hash(ix, iy, seed):
    h = (ix.astype(np.int64) * 374761393 + iy.astype(np.int64) * 668265263 + seed * 1442695041) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFFFF) / 16777215.0


def noise(x, y, seed=0):
    """Smooth value noise, -1..1."""
    x, y = np.broadcast_arrays(np.asarray(x, float), np.asarray(y, float))
    ix, iy = np.floor(x), np.floor(y)
    fx, fy = x - ix, y - iy
    fx, fy = fx ** 3 * (fx * (fx * 6 - 15) + 10), fy ** 3 * (fy * (fy * 6 - 15) + 10)
    a, b = _hash(ix, iy, seed), _hash(ix + 1, iy, seed)
    c, d = _hash(ix, iy + 1, seed), _hash(ix + 1, iy + 1, seed)
    return (a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy) * 2 - 1


def fbm(x, y, octaves=5, seed=0, gain=0.5):
    total, amp, norm = 0.0, 1.0, 0.0
    x, y = np.asarray(x, float), np.asarray(y, float)
    for i in range(octaves):
        total = total + noise(x, y, seed + i * 17) * amp
        norm += amp
        amp *= gain
        x, y = 1.6 * x + 1.2 * y + 3.1, -1.2 * x + 1.6 * y - 7.7
    return total / norm


def ridged(x, y, octaves=5, seed=0):
    total, amp, prev, norm = 0.0, 1.0, 1.0, 0.0
    x, y = np.asarray(x, float), np.asarray(y, float)
    for i in range(octaves):
        r = (1 - np.abs(noise(x, y, seed + i * 31))) ** 2
        total = total + r * amp * prev
        norm += amp
        prev, amp = np.clip(r * 1.5, 0, 1), amp * 0.5
        x, y = 1.6 * x + 1.2 * y, -1.2 * x + 1.6 * y
    return total / norm


def smooth(a, b, x):
    t = np.clip((np.asarray(x, float) - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


# ---- Mesh building --------------------------------------------------------------------------------------
class Geo:
    """Collects polygons with a material name and two wall attributes, then makes one object.

    `below` is metres under the top edge of a wall and `above` metres over its foot; the plaster and
    stone shaders use them for rain streaks and rising damp. Use 99 where they do not apply.
    """

    def __init__(self):
        self.v, self.f, self.m, self.s, self.at = [], [], [], [], []
        self.mats = []
        self.n = 0

    def _mat(self, name):
        if name not in self.mats:
            self.mats.append(name)
        return self.mats.index(name)

    def add(self, verts, faces, mat, smooth_shade=False, below=99.0, above=99.0, xf=None):
        verts = np.asarray(verts, float).reshape(-1, 3)
        if xf is not None:
            m = np.array(xf)
            verts = verts @ m[:3, :3].T + m[:3, 3]
        k = self._mat(mat)
        self.v.append(verts)
        self.at.append(np.stack([np.broadcast_to(below, len(verts)), np.broadcast_to(above, len(verts))], 1).astype(float))
        for f in faces:
            self.f.append([int(i) + self.n for i in f])
            self.m.append(k)
            self.s.append(smooth_shade)
        self.n += len(verts)

    def box(self, lo, hi, mat, xf=None, taper=0.0):
        """Axis-aligned box; `taper` shrinks the top on each side by that many metres."""
        (x0, y0, z0), (x1, y1, z1), t = lo, hi, taper
        self.add([(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
                  (x0 + t, y0 + t, z1), (x1 - t, y0 + t, z1), (x1 - t, y1 - t, z1), (x0 + t, y1 - t, z1)],
                 [(3, 2, 1, 0), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)], mat, xf=xf)

    def prism(self, poly, z0, z1, mat, cap=True, cap_mat=None, xf=None):
        p = np.asarray(poly, float)
        n = len(p)
        v = np.concatenate([np.c_[p, np.full(n, z0)], np.c_[p, np.full(n, z1)]])
        self.add(v, [(i, (i + 1) % n, n + (i + 1) % n, n + i) for i in range(n)], mat, xf=xf)
        if cap:
            self.add(v[n:], [tuple(range(n))], cap_mat or mat, xf=xf)

    def lathe(self, profile, mat, segs=16, xf=None, smooth_shade=True):
        """Revolve (r, z) points, bottom to top, about the z axis."""
        a = np.arange(segs) * 2 * math.pi / segs
        rows = [np.c_[r * np.cos(a), r * np.sin(a), np.full(segs, z)] for r, z in profile]
        f = [(i * segs + k, i * segs + (k + 1) % segs, (i + 1) * segs + (k + 1) % segs, (i + 1) * segs + k)
             for i in range(len(rows) - 1) for k in range(segs)]
        self.add(np.concatenate(rows), f, mat, smooth_shade, xf=xf)

    def tube(self, path, radius, mat, segs=6):
        """Round bar along a polyline; radius may be a number or one value per point."""
        p = np.asarray(path, float)
        r = np.broadcast_to(radius, len(p))
        t = np.gradient(p, axis=0)
        t /= np.linalg.norm(t, axis=1, keepdims=True) + 1e-9
        ref = np.where(np.abs(t[:, 2:3]) > 0.9, [[1.0, 0, 0]], [[0, 0, 1.0]])
        u = np.cross(ref, t)
        u /= np.linalg.norm(u, axis=1, keepdims=True) + 1e-9
        w = np.cross(t, u)
        a = np.arange(segs) * 2 * math.pi / segs
        v = p[:, None] + (u[:, None] * np.cos(a)[None, :, None] + w[:, None] * np.sin(a)[None, :, None]) * r[:, None, None]
        f = [(i * segs + k, i * segs + (k + 1) % segs, (i + 1) * segs + (k + 1) % segs, (i + 1) * segs + k)
             for i in range(len(p) - 1) for k in range(segs)]
        self.add(v.reshape(-1, 3), f, mat, True)

    def grid(self, pts, mat, smooth_shade=True, below=99.0, above=99.0):
        """Quad sheet from an array of shape (rows, columns, 3)."""
        pts = np.asarray(pts, float)
        r, c = pts.shape[:2]
        f = [(j * c + i, j * c + i + 1, (j + 1) * c + i + 1, (j + 1) * c + i) for j in range(r - 1) for i in range(c - 1)]
        self.add(pts.reshape(-1, 3), f, mat, smooth_shade, np.asarray(below).reshape(-1) if np.ndim(below) else below,
                 np.asarray(above).reshape(-1) if np.ndim(above) else above)

    def mesh(self, name):
        import materials
        me = bpy.data.meshes.new(name)
        v = np.concatenate(self.v) if self.v else np.zeros((0, 3))
        me.from_pydata(v.tolist(), [], self.f)
        for m in self.mats:
            me.materials.append(materials.get(m))
        me.polygons.foreach_set("material_index", self.m)
        me.polygons.foreach_set("use_smooth", self.s)
        if self.at:
            a = np.concatenate(self.at).astype(np.float32)
            for k, key in enumerate(("below", "above")):
                me.attributes.new(key, "FLOAT", "POINT").data.foreach_set("value", a[:, k])
        me.update()
        return me

    def obj(self, name, coll="citadel"):
        o = bpy.data.objects.new(name, self.mesh(name))
        collection(coll).objects.link(o)
        return o


def collection(name):
    c = bpy.data.collections.get(name)
    if not c:
        c = bpy.data.collections.new(name)
        bpy.context.scene.collection.children.link(c)
    return c


# ---- Battered walls ---------------------------------------------------------------------------------------
class Wall:
    """One face of a battered block. `at(u, z)` gives a point u metres from the left (seen from outside)."""

    def __init__(self, a, b, a1, b1, z0, z1):
        self.a, self.b, self.a1, self.b1, self.z0, self.z1 = map(lambda q: np.asarray(q, float), (a, b, a1, b1, z0, z1))
        d = self.b - self.a
        self.length = float(np.hypot(*d))
        self.dir = d / self.length
        self.out = np.array([self.dir[1], -self.dir[0]])      # outward normal in plan
        self.yaw = math.atan2(self.out[1], self.out[0]) + math.pi / 2  # turns a -Y facing prototype outward
        run = float(np.dot(self.a - self.a1, self.out))
        self.tilt = math.atan2(run, float(self.z1 - self.z0))  # lean back from vertical

    def span(self, z):
        """Usable (u_left, u_right) at height z, measured from the foot's left end."""
        t = float((z - self.z0) / (self.z1 - self.z0))
        return (float(np.dot((self.a1 - self.a) * t, self.dir)), self.length + float(np.dot((self.b1 - self.b) * t, self.dir)))

    def at(self, u, z, off=0.0):
        t = float((z - self.z0) / (self.z1 - self.z0))
        back = float(np.dot(self.a - self.a1, self.out)) * t
        p = self.a + self.dir * u + self.out * (off - back)
        return (p[0], p[1], z)

    def matrix(self, u, z, off=0.0):
        return Matrix.Translation(self.at(u, z, off)) @ Matrix.Rotation(self.yaw, 4, "Z") @ Matrix.Rotation(-self.tilt, 4, "X")


def offset_poly(poly, d):
    """Move every edge of a counter-clockwise polygon inwards by d."""
    p = np.asarray(poly, float)
    out = []
    for i in range(len(p)):
        a, b, c = p[i - 1], p[i], p[(i + 1) % len(p)]
        e0, e1 = (b - a) / np.hypot(*(b - a)), (c - b) / np.hypot(*(c - b))
        n0, n1 = np.array([-e0[1], e0[0]]), np.array([-e1[1], e1[0]])
        k = 1 + float(np.dot(n0, n1))
        out.append(b + (n0 + n1) * d / max(k, 0.2))
    return np.array(out)


def rect(x0, y0, x1, y1, yaw=0.0):
    p = np.array([(x0, y0), (x1, y0), (x1, y1), (x0, y1)], float)
    if yaw:
        c, a = p.mean(0), yaw
        p = (p - c) @ np.array([[math.cos(a), math.sin(a)], [-math.sin(a), math.cos(a)]]) + c
    return p


def battered(geo, poly, z0, z1, mat, batter=0.12, cap=None, wobble=0.10, cell=2.5):
    """Leaning wall on a counter-clockwise footprint. Returns (walls, top polygon).

    The faces are gridded and wander by `wobble` metres, so raking light shows hand-built walls.
    """
    poly = np.asarray(poly, float)
    top = offset_poly(poly, batter * (z1 - z0))
    walls = []
    for i in range(len(poly)):
        j = (i + 1) % len(poly)
        w = Wall(poly[i], poly[j], top[i], top[j], z0, z1)
        walls.append(w)
        nu, nz = max(int(w.length / cell), 1), max(int((z1 - z0) / cell), 1)
        s, t = np.meshgrid(np.linspace(0, 1, nu + 1), np.linspace(0, 1, nz + 1))
        lo = poly[i] + (poly[j] - poly[i]) * s[..., None]
        hi = top[i] + (top[j] - top[i]) * s[..., None]
        xy = lo + (hi - lo) * t[..., None]
        z = z0 + (z1 - z0) * t
        edge = np.minimum(1, np.minimum(s, 1 - s) * w.length / 3) * np.minimum(1, (1 - t) * (z1 - z0) / 2)
        q = fbm((xy @ w.dir) / 9.0, z / 7.0, 3, 5 + i) * wobble * edge
        pts = np.concatenate([xy + w.out * q[..., None], z[..., None]], -1)
        geo.grid(pts, mat, True, z1 - z, z - z0)
    if cap:
        geo.add(np.c_[top, np.full(len(top), z1)], [tuple(range(len(top)))], cap)
    return walls, top


# ---- Instancing ---------------------------------------------------------------------------------------------
def _instancer():
    name = "scatter"
    if name in bpy.data.node_groups:
        return bpy.data.node_groups[name]
    g = bpy.data.node_groups.new(name, "GeometryNodeTree")
    g.interface.new_socket("Geometry", in_out="INPUT", socket_type="NodeSocketGeometry")
    g.interface.new_socket("Source", in_out="INPUT", socket_type="NodeSocketCollection")
    g.interface.new_socket("Geometry", in_out="OUTPUT", socket_type="NodeSocketGeometry")
    N, L = g.nodes, g.links
    i, o = N.new("NodeGroupInput"), N.new("NodeGroupOutput")
    ci, inst = N.new("GeometryNodeCollectionInfo"), N.new("GeometryNodeInstanceOnPoints")
    ci.inputs["Separate Children"].default_value = True
    ci.inputs["Reset Children"].default_value = True
    inst.inputs["Pick Instance"].default_value = True

    def attr(key, kind):
        a = N.new("GeometryNodeInputNamedAttribute")
        a.data_type = kind
        a.inputs["Name"].default_value = key
        return a.outputs["Attribute"]
    L.new(i.outputs["Geometry"], inst.inputs["Points"])
    L.new(i.outputs["Source"], ci.inputs["Collection"])
    L.new(ci.outputs["Instances"], inst.inputs["Instance"])
    L.new(attr("pick", "INT"), inst.inputs["Instance Index"])
    e = N.new("FunctionNodeEulerToRotation")
    L.new(attr("rot", "FLOAT_VECTOR"), e.inputs[0])
    L.new(e.outputs[0], inst.inputs["Rotation"])
    L.new(attr("size", "FLOAT_VECTOR"), inst.inputs["Scale"])
    L.new(inst.outputs["Instances"], o.inputs["Geometry"])
    return g


def scatter(name, sources, pos, yaw=0.0, size=1.0, pick=None, tilt=0.0, roll=0.0, coll="citadel"):
    """Instance prototype meshes (a mesh or a list of meshes) on points, tens of thousands at a time.

    tilt leans about local x (positive tips the prototype's top towards -Y before the yaw), roll about y.
    """
    pos = np.asarray(pos, np.float32).reshape(-1, 3)
    n = len(pos)
    if not n:
        return None
    sources = sources if isinstance(sources, (list, tuple)) else [sources]
    lib = bpy.data.collections.new(f"{name}.src")
    for k, me in enumerate(sources):
        lib.objects.link(bpy.data.objects.new(f"{name}.{k:03d}", me))
    me = bpy.data.meshes.new(name)
    me.vertices.add(n)
    me.vertices.foreach_set("co", pos.ravel())
    rot = np.stack([np.broadcast_to(np.asarray(q, np.float32), n) for q in (tilt, roll, yaw)], 1)
    sz = np.asarray(size, np.float32)
    sz = np.repeat(np.broadcast_to(sz, n)[:, None], 3, 1) if sz.ndim < 2 else sz
    me.attributes.new("rot", "FLOAT_VECTOR", "POINT").data.foreach_set("vector", rot.astype(np.float32).ravel())
    me.attributes.new("size", "FLOAT_VECTOR", "POINT").data.foreach_set("vector", np.ascontiguousarray(sz, np.float32).ravel())
    pk = np.zeros(n, np.int32) if pick is None else np.asarray(pick, np.int32)
    me.attributes.new("pick", "INT", "POINT").data.foreach_set("value", pk)
    o = bpy.data.objects.new(name, me)
    collection(coll).objects.link(o)
    mod = o.modifiers.new("scatter", "NODES")
    mod.node_group = _instancer()
    key = next(s.identifier for s in mod.node_group.interface.items_tree if s.name == "Source")
    getattr(mod.properties.inputs, key).value = lib      # Blender 5.3 keeps node inputs here, not as id properties
    return o


_kits = {}


def kit(path):
    """One joined mesh from an existing kit asset, e.g. kit("mori/sugi_canopy_lod1"). Origin and scale kept."""
    if path in _kits:
        return _kits[path]
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=str(WORLD / f"{path}.gltf"))
    new = [o for o in bpy.data.objects if o not in before]
    bpy.context.view_layer.update()
    parts = [o for o in new if o.type == "MESH"]
    for o in parts:
        o.data = o.data.copy()
        o.data.transform(o.matrix_world)
        o.parent = None
        o.matrix_world = Matrix.Identity(4)
    with bpy.context.temp_override(active_object=parts[0], selected_editable_objects=parts, object=parts[0]):
        if len(parts) > 1:
            bpy.ops.object.join()
    me = parts[0].data
    me.name = path.replace("/", ".")
    for o in new:
        try:
            bpy.data.objects.remove(o)
        except ReferenceError:
            pass
    _kits[path] = me
    return me


# ---- Ground ----------------------------------------------------------------------------------------------------
def _blob(x, y, cx, cy, rx, ry, rot=0.0):
    """1 at the centre, 0 on the ellipse, negative outside."""
    c, s = math.cos(math.radians(rot)), math.sin(math.radians(rot))
    dx, dy = x - cx, y - cy
    return 1 - np.sqrt(((dx * c + dy * s) / rx) ** 2 + ((-dx * s + dy * c) / ry) ** 2)


def ground(x, y):
    """Ground height of the island, islets and mainland. terrain.py owns the detail added on top."""
    import terrain
    return terrain.height(np.asarray(x, float), np.asarray(y, float))
