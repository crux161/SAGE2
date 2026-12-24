"""Planting: what grows where on the island, round the lagoon and on the mainland's foothills.

Plants are placed on the triangles of the terrain's skin, so that ledges, overhangs and the cave roof can carry
them as well as level ground. Palms, ferns, shrubs, broadleaves and vines are modelled here from leaf blades;
pines, cedars, zelkova and maples come from the coast and forest kits.
"""
import math
import sys

import bpy
import numpy as np

import core
import materials
import miyawaki
import terrain
import trees
from core import fbm, noise, smooth

EYE = (150.0, -430.0, 78.0)                       # the owner's drawing is seen from here (view "sketch")
WIND = math.radians(38)                           # the wind blows towards the north-east


# ---- Leaves -----------------------------------------------------------------------------------------------------------
def leaf(name, dark, light, spread=0.05, thin=0.35, tip=None):
    """Thin leaf that lets light through. `shade` runs from the inside of a plant (0) to its sunlit rim (1)."""
    n = materials.Nodes(name)
    shade = n.attr("shade")
    c = n.mix(shade, dark, light)
    if tip:                                       # dry or young leaves, marked above 1
        c = n.mix(n.ramp(shade, 1.2, 1.6), c, tip)
    hsv = n.new("ShaderNodeHueSaturation")
    r = n.random()
    patch = n.noise(0.045, 3, 0.6)
    n.put(hsv.inputs["Hue"], n.math("ADD", 0.5 - spread / 2, n.math("MULTIPLY", r, spread)))
    n.put(hsv.inputs["Saturation"], n.ramp(patch, 0.3, 0.7, 0.85, 1.12))
    n.put(hsv.inputs["Value"], n.math("MULTIPLY", n.math("ADD", 0.72, n.math("MULTIPLY", n.math("FRACT", n.math("MULTIPLY", r, 17.3)), 0.6)), n.ramp(patch, 0.3, 0.7, 0.8, 1.2)))
    n.put(hsv.inputs["Color"], c)
    c = hsv.outputs[0]
    n.done(c, 0.62, None)
    n.bsdf.inputs["Specular IOR Level"].default_value = 0.2
    t, mix = n.new("ShaderNodeBsdfTranslucent"), n.new("ShaderNodeMixShader")
    n.put(t.inputs[0], n.mix(0.5, c, (0.30, 0.36, 0.05), "SOFT_LIGHT"))
    mix.inputs[0].default_value = thin
    n.t.links.new(n.bsdf.outputs[0], mix.inputs[1])
    n.t.links.new(t.outputs[0], mix.inputs[2])
    n.t.links.new(mix.outputs[0], n.t.nodes["Material Output"].inputs["Surface"])
    return n.mat


M = materials.MAKERS
M.setdefault("leaf_broad", lambda: leaf("leaf_broad", (0.022, 0.046, 0.009), (0.150, 0.230, 0.034), 0.07))
M.setdefault("leaf_shrub", lambda: leaf("leaf_shrub", (0.026, 0.050, 0.012), (0.165, 0.230, 0.044), 0.08))
M.setdefault("leaf_palm", lambda: leaf("leaf_palm", (0.050, 0.095, 0.014), (0.225, 0.310, 0.045), 0.04, 0.4, (0.30, 0.19, 0.075)))
M.setdefault("leaf_fern", lambda: leaf("leaf_fern", (0.045, 0.095, 0.016), (0.200, 0.320, 0.045), 0.04, 0.45, (0.24, 0.14, 0.05)))
M.setdefault("leaf_big", lambda: leaf("leaf_big", (0.040, 0.105, 0.020), (0.130, 0.280, 0.050), 0.03, 0.4))
M.setdefault("leaf_vine", lambda: leaf("leaf_vine", (0.030, 0.070, 0.012), (0.150, 0.260, 0.040), 0.04, 0.45))
M.setdefault("leaf_far", lambda: leaf("leaf_far", (0.012, 0.027, 0.010), (0.052, 0.088, 0.024), 0.06, 0.15))
M.setdefault("blade", lambda: leaf("blade", (0.050, 0.075, 0.018), (0.200, 0.215, 0.070), 0.05, 0.35, (0.42, 0.33, 0.15)))
M.setdefault("bloom", lambda: leaf("bloom", (0.45, 0.030, 0.085), (0.86, 0.115, 0.22), 0.08, 0.3))
M.setdefault("bloom_pale", lambda: leaf("bloom_pale", (0.62, 0.44, 0.34), (0.82, 0.74, 0.60), 0.12, 0.3))
M.setdefault("bark", lambda: materials.plain("bark", (0.150, 0.118, 0.088), (0.062, 0.050, 0.040), 0.9, 3.0, 0, 0.05, (1, 1, 0.3)))
M.setdefault("bark_palm", lambda: materials.plain("bark_palm", (0.300, 0.255, 0.200), (0.150, 0.122, 0.095), 0.9, 2.4, 0, 0.04, (0.4, 0.4, 5.0)))


class Plant:
    """Collects leaf blades (four-point kites) and round stems, each with its material, shade and normal."""

    def __init__(self):
        self.v, self.f, self.m, self.s, self.n, self.mats, self.k = [], [], [], [], [], [], 0

    def _put(self, v, f, n, shade, mat):
        if mat not in self.mats:
            self.mats.append(mat)
        # A face must be wound the way its shading normal points, or it renders black.
        q = v[f]
        out = np.einsum("ij,ij->i", np.cross(q[:, 2] - q[:, 0], q[:, 3] - q[:, 1]), n[f].mean(1)) < 0
        f = np.where(out[:, None], f[:, ::-1], f)
        self.v.append(v), self.n.append(n), self.s.append(np.broadcast_to(shade, len(v)))
        self.f.append(f + self.k), self.m.append(np.full(len(f), self.mats.index(mat)))
        self.k += len(v)

    def blades(self, base, along, side, mat, shade=0.7, normal=None, belly=0.45, sag=0.0):
        """Kites from `base` reaching `along`, with half width `side`; sag bends the tips down."""
        base, along, side = np.atleast_2d(base), np.atleast_2d(along), np.atleast_2d(side)
        q = len(base)
        mid, tip = base + along * belly, base + along
        tip = tip - np.array([0, 0, 1.0]) * np.reshape(sag, (-1, 1)) * np.linalg.norm(along, axis=1, keepdims=True)
        v = np.stack([base, mid + side, tip, mid - side], 1).reshape(-1, 3)
        if normal is None:
            normal = np.cross(side, along)
            normal = normal * np.where(normal[:, 2:3] < 0, -1, 1)
        normal = normal / (np.linalg.norm(normal, axis=1, keepdims=True) + 1e-9)
        self._put(v, np.arange(q * 4).reshape(q, 4), np.repeat(normal, 4, 0), np.repeat(np.broadcast_to(shade, q), 4), mat)

    def stem(self, path, radius, mat, segs=6, shade=0.5):
        p = np.asarray(path, float)
        r = np.broadcast_to(radius, len(p))
        t = np.gradient(p, axis=0)
        t /= np.linalg.norm(t, axis=1, keepdims=True) + 1e-9
        u = np.cross(np.where(np.abs(t[:, 2:3]) > 0.9, [[1.0, 0, 0]], [[0, 0, 1.0]]), t)
        u /= np.linalg.norm(u, axis=1, keepdims=True) + 1e-9
        w = np.cross(t, u)
        a = np.arange(segs) * 2 * math.pi / segs
        n = u[:, None] * np.cos(a)[None, :, None] + w[:, None] * np.sin(a)[None, :, None]
        i, k = np.meshgrid(np.arange(len(p) - 1), np.arange(segs), indexing="ij")
        f = np.stack([i * segs + k, i * segs + (k + 1) % segs, (i + 1) * segs + (k + 1) % segs, (i + 1) * segs + k], -1).reshape(-1, 4)
        self._put((p[:, None] + n * r[:, None, None]).reshape(-1, 3), f, n.reshape(-1, 3), shade, mat)

    def frond(self, root, azimuth, rise, length, droop, pairs, reach, width, mat, rng, shade=0.7, stalk=0.12, rib="leaf_palm", hang=0.5):
        """Feather leaf: an arching rib with leaflets on both sides, longest in its middle."""
        t = np.linspace(0, 1, 9)
        pitch = rise - droop * t ** 1.3
        step = length / 8
        out = np.concatenate([[0], np.cumsum(np.cos(pitch[:-1]) * step)])
        up = np.concatenate([[0], np.cumsum(np.sin(pitch[:-1]) * step)])
        bend = 0.10 * length * t ** 2 * rng.uniform(-1, 1)
        ca, sa = math.cos(azimuth), math.sin(azimuth)
        rib_p = np.stack([ca * out - sa * bend, sa * out + ca * bend, up], 1) + np.asarray(root)
        self.stem(rib_p, np.linspace(0.022, 0.005, 9) * length / 3 + 0.004, rib, 3, shade * 0.8)
        q = np.linspace(stalk, 0.995, pairs)
        pos = np.stack([np.interp(q, t, rib_p[:, k]) for k in range(3)], 1)
        tan = np.gradient(pos, axis=0)
        tan /= np.linalg.norm(tan, axis=1, keepdims=True)
        flat = np.cross(tan, [0, 0, 1.0])
        flat /= np.linalg.norm(flat, axis=1, keepdims=True) + 1e-9
        size = reach * np.sin(np.pi * np.clip(0.10 + 0.86 * (q - stalk) / (1 - stalk), 0, 1)) ** 0.6
        for s in (-1, 1):
            lean = 0.45 + 0.55 * q[:, None] + rng.uniform(-0.1, 0.1, (pairs, 1))
            d = flat * s + tan * lean - np.array([0, 0, 1.0]) * (hang * rng.uniform(0.6, 1.3, (pairs, 1)))
            d *= (size * rng.uniform(0.85, 1.1, pairs))[:, None] / np.linalg.norm(d, axis=1, keepdims=True)
            w = np.cross(d, np.cross(tan, flat))
            w *= width / (np.linalg.norm(w, axis=1, keepdims=True) + 1e-9)
            self.blades(pos, d, w, mat, shade * rng.uniform(0.8, 1.15, pairs), None, 0.35, 0.18)

    def cloud(self, centre, radii, count, size, mat, rng, shade=(0.05, 1.0), flat=0.55, low=-0.35, whole=(0, 0, 0)):
        """Leaves on the rim of a lumpy ball. Their normals follow the ball, which gives soft foliage."""
        d = rng.normal(size=(count, 3))
        d /= np.linalg.norm(d, axis=1, keepdims=True)
        d = d[d[:, 2] > low]
        q = len(d)
        depth = rng.uniform(0.55, 1.08, q) ** 0.6
        p = np.asarray(centre) + d * np.asarray(radii) * depth[:, None]
        a = np.cross(d, rng.normal(size=(q, 3)))
        a /= np.linalg.norm(a, axis=1, keepdims=True) + 1e-9
        a = a + d * rng.uniform(-0.2, flat, (q, 1))
        b = np.cross(a, d)
        s = size * rng.uniform(0.65, 1.3, (q, 1))
        light = shade[0] + (shade[1] - shade[0]) * np.clip(0.30 + 0.45 * d[:, 2] + 1.0 * (depth - 0.80) + rng.uniform(-0.12, 0.12, q), 0, 1)
        n = d + 0.35 * rng.normal(size=(q, 3)) + np.array([0, 0, 0.25])
        self.blades(p - a * s / 2, a * s, b * s * 0.36, mat, light, n)

    def mesh(self, name):
        v, f = np.concatenate(self.v), np.concatenate(self.f)
        me = bpy.data.meshes.new(name)
        me.vertices.add(len(v)); me.vertices.foreach_set("co", v.astype(np.float32).ravel())
        me.loops.add(f.size); me.loops.foreach_set("vertex_index", f.astype(np.int32).ravel())
        me.polygons.add(len(f)); me.polygons.foreach_set("loop_start", np.arange(0, f.size, 4, dtype=np.int32))
        me.polygons.foreach_set("use_smooth", np.ones(len(f), bool))
        me.polygons.foreach_set("material_index", np.concatenate(self.m).astype(np.int32))
        for m in self.mats:
            me.materials.append(materials.get(m))
        me.attributes.new("shade", "FLOAT", "POINT").data.foreach_set("value", np.concatenate(self.s).astype(np.float32))
        me.update()
        me.normals_split_custom_set_from_vertices(np.concatenate(self.n).tolist())
        return me


# ---- Species ------------------------------------------------------------------------------------------------------------
def palm(seed, tall, lean, fronds=22):
    """Coconut palm: swollen foot, curved ringed trunk, drooping crown, a few dry fronds and nuts."""
    rng, p = np.random.default_rng(seed), Plant()
    t = np.linspace(0, 1, 34)
    x = lean * (1.25 * t ** 1.4 - 0.35 * t ** 3.2)                   # leans out, then lifts its head to the light
    path = np.stack([x, 0.25 * lean * 0.3 * np.sin(t * 3.0), tall * t - 0.4], 1)
    r = 0.13 + 0.16 * np.exp(-t * 11) + 0.035 * np.exp(-((t - 1) / 0.05) ** 2) + 0.012 * (np.arange(34) % 2)
    p.stem(path, r, "bark_palm", 8)
    top = path[-1]
    for k in range(fronds):
        a, q = k * 2.39996 + rng.uniform(-0.2, 0.2), k / (fronds - 1)       # spear leaves first, old ones last
        L = rng.uniform(3.7, 4.7) * (0.75 + 0.25 * smooth(0, 0.3, q))
        dry = 1.45 if q > 0.93 else 0.45 + 0.6 * (1 - q)
        p.frond(top + [0, 0, 0.05], a, 1.35 - 1.65 * q ** 0.9, L, 0.75 + 0.75 * q + (0.5 if q > 0.9 else 0), 42, 1.02, 0.045, "leaf_palm", rng, dry, 0.16, hang=0.35 + 0.75 * q)
    for k in range(7):
        a = k * 0.95
        c = top + np.array([math.cos(a) * 0.24, math.sin(a) * 0.24, -0.20 - 0.10 * (k % 2)])
        h = np.linspace(-1, 1, 6)
        p.stem(c + np.c_[h * 0, h * 0, h * 0.15], 0.13 * np.sqrt(np.clip(1.02 - h * h, 0.01, 1)), "bark", 6)
    return p.mesh(f"palm.{seed}")


def fern(seed, size=1.0, fronds=13):
    rng, p = np.random.default_rng(seed), Plant()
    for k in range(fronds):
        q = k / fronds
        p.frond((0, 0, 0), k * 2.39996, 1.25 - 0.75 * q, size * rng.uniform(0.8, 1.15), 1.3 + 0.5 * q, 19, 0.24 * size, 0.024 * size, "leaf_fern", rng,
                rng.uniform(0.35, 1.0), 0.14, "leaf_fern", 0.12)
    return p.mesh(f"fern.{seed}")


def bigleaf(seed, leaves=9, size=1.5, wide=0.30):
    """Banana-like plant: broad arching blades, torn along the veins."""
    rng, p = np.random.default_rng(seed), Plant()
    for k in range(leaves):
        a, q = k * 2.39996 + rng.uniform(-0.3, 0.3), k / leaves
        L = size * rng.uniform(0.8, 1.2)
        n = 13
        t = np.linspace(0, 1, n)
        pitch = 1.30 - 0.55 * q - (0.9 + 0.9 * q) * t ** 1.6
        rib = np.c_[np.cumsum(np.cos(pitch)) * L / n, t * 0, np.cumsum(np.sin(pitch)) * L / n]
        ca, sa = math.cos(a), math.sin(a)
        turn = np.array([[ca, sa, 0], [-sa, ca, 0], [0, 0, 1.0]])
        rib = rib @ turn
        p.stem(rib, np.linspace(0.028, 0.006, n) * size, "leaf_big", 4, 0.9)
        across = np.array([-sa, ca, 0.0])
        half = wide * L * np.sin(np.pi * np.clip((t - 0.20) / 0.82, 0, 1)) ** 0.6
        tan = np.gradient(rib, axis=0)
        for side in (-1, 1):
            edge = rib + across * side * half[:, None] + tan * 1.2 - np.array([0, 0, 1.0]) * (half * rng.uniform(0.25, 0.55, n))[:, None]
            for j in range(2, n - 1):
                tear = 0.28 if rng.random() < 0.35 else 0.0                # a rip along the vein
                e0, e1 = edge[j] + (edge[j + 1] - edge[j]) * tear, edge[j + 1] - np.array([0, 0, tear * 0.5 * half[j]])
                v = np.stack([rib[j], e0, e1, rib[j + 1]])
                m = np.cross(across * side, tan[j]) * -side
                m = m / (np.linalg.norm(m) + 1e-9) * (1 if m[2] > 0 else -1) + across * side * 0.35
                p._put(v, np.arange(4)[None], np.repeat(m[None] / np.linalg.norm(m), 4, 0), np.array([1.0, 0.55, 0.55, 1.0]) * rng.uniform(0.75, 1.0) - 0.25 * q, "leaf_big")
    return p.mesh(f"bigleaf.{seed}")


def shrub(seed, flower=None, count=640, petal=0.12, size=0.185):
    rng, p = np.random.default_rng(seed), Plant()
    for k in range(5):
        c = np.array([rng.normal(0, 0.42), rng.normal(0, 0.42), rng.uniform(0.30, 0.75)])
        r = np.array([1, 1, 0.8]) * rng.uniform(0.42, 0.72)
        p.cloud(c, r, count // 5, size, "leaf_shrub", rng, low=-0.6)
        if flower:
            p.cloud(c + [0, 0, 0.03], r * 1.06, int(count // 7 * (0.12 / petal) ** 1.5), petal, flower, rng, (0.2, 1.0), 0.2, -0.1)
    return p.mesh(f"shrub.{seed}")


def broadleaf(seed, tall=10.0, spread=4.2, count=4600, leafy=0.36, mat="leaf_broad"):
    """Round-headed tree built from a handful of leaf clouds on forked limbs."""
    rng, p = np.random.default_rng(seed), Plant()
    bend = rng.uniform(-0.6, 0.6, 2)
    fork = np.array([bend[0], bend[1], tall * rng.uniform(0.30, 0.40)])
    p.stem([(0, 0, -0.5), (bend[0] * 0.2, bend[1] * 0.2, tall * 0.15), fork], [0.042 * tall, 0.027 * tall, 0.022 * tall], "bark", 7)
    heads = 11
    for k in range(heads):
        a, q = k * 2.39996, (k + 0.5) / heads
        out = spread * 0.62 * math.sqrt(q)
        c = np.array([math.cos(a) * out, math.sin(a) * out, tall * (0.80 - 0.26 * q) + rng.uniform(-0.5, 0.5)]) + [*bend, 0]
        r = np.array([1, 1, 0.72]) * spread * rng.uniform(0.30, 0.52)
        p.cloud(c, r, count // heads, leafy, mat, rng, (0.0, 0.75 + 0.35 * (1 - q)), low=-0.55)
        p.stem([fork, (fork + c) / 2 + [0, 0, -0.3], c], [0.016 * tall, 0.011 * tall, 0.004 * tall], "bark", 5)
    return p.mesh(f"broadleaf.{seed}")


def conifer(p, x, y, z, tall, rng, mat="leaf_far", tiers=7, ring=8):
    """Distant fir made of whorls of drooping sprays."""
    for k in range(tiers):
        q = (k + 0.4) / tiers
        r = tall * 0.21 * (1 - q) ** 0.8 * rng.uniform(0.8, 1.15) + 0.15
        a = np.arange(ring) * 2 * math.pi / ring + k * 0.4 + rng.uniform(-0.2, 0.2, ring)
        d = np.stack([np.cos(a), np.sin(a), 0 * a - 0.55], 1) * r * rng.uniform(0.75, 1.2, (ring, 1))
        w = np.stack([-np.sin(a), np.cos(a), 0 * a], 1) * r * 0.52
        b = np.broadcast_to([x, y, z + tall * (0.12 + 0.88 * q)], d.shape)
        nrm = np.stack([np.cos(a), np.sin(a), 0 * a + 0.9], 1)
        p.blades(b, d, w, mat, 0.25 + 0.7 * q * rng.uniform(0.7, 1.1, ring), nrm, 0.62)


def grove(seed, trees=11, across=17.0, leafy=False):
    """A patch of far forest as one prototype."""
    rng, p = np.random.default_rng(seed), Plant()
    for k in range(trees):
        a, r = k * 2.39996, across * math.sqrt((k + 0.5) / trees) * rng.uniform(0.8, 1.1)
        x, y, h = math.cos(a) * r, math.sin(a) * r, rng.uniform(9, 17)
        if leafy and rng.random() < 0.6:
            p.cloud((x, y, h * 0.42), (h * 0.33, h * 0.33, h * 0.36), 64, h * 0.17, "leaf_far", rng, (0.3, 1.5), low=-0.3)
        else:
            conifer(p, x, y, -1.0, h, rng, tiers=6, ring=7)
    return p.mesh(f"grove.{seed}")


def tussock(seed, blades=80, across=0.55, tall=0.55):
    rng, p = np.random.default_rng(seed), Plant()
    a, r = rng.uniform(0, 6.28, blades), across * np.sqrt(rng.random(blades))
    lean = rng.uniform(0.15, 0.75, blades)
    h = tall * rng.uniform(0.6, 1.25, blades)
    base = np.stack([np.cos(a) * r, np.sin(a) * r, 0 * a - 0.05], 1)
    b = a + rng.normal(0, 0.9, blades)
    along = np.stack([np.cos(b) * lean, np.sin(b) * lean, 0 * a + 1], 1) * h[:, None]
    side = np.stack([-np.sin(b), np.cos(b), 0 * a], 1) * 0.030
    p.blades(base, along, side, "blade", rng.uniform(0.2, 1.0, blades) + (rng.random(blades) < 0.14) * 0.8, np.c_[np.cos(b) * 0.4, np.sin(b) * 0.4, 0 * a + 1], 0.4, 0.22)
    return p.mesh(f"tussock.{seed}")


def vine(seed, length, strands=3):
    """Hanging creepers with paired leaves, thinning towards the tip."""
    rng, p = np.random.default_rng(seed), Plant()
    for s in range(strands):
        L = length * rng.uniform(0.55, 1.0)
        n = max(int(L / 0.35), 5)
        z = np.linspace(0.3, -L, n)
        x0 = rng.normal(0, 0.45, 2)
        path = np.stack([x0[0] + 0.10 * np.cumsum(rng.normal(0, 0.4, n)), x0[1] + 0.10 * np.cumsum(rng.normal(0, 0.4, n)), z], 1)
        p.stem(path, np.linspace(0.022, 0.007, n), "bark", 4)
        q = int(L * 9)
        t = rng.random(q) ** 1.15
        c = np.stack([np.interp(t, np.linspace(0, 1, n), path[:, k]) for k in range(3)], 1)
        a = rng.uniform(0, 6.28, q)
        d = np.stack([np.cos(a), np.sin(a), rng.uniform(-1.4, -0.4, q)], 1) * rng.uniform(0.11, 0.21, (q, 1))
        w = np.stack([-np.sin(a), np.cos(a), 0 * a], 1) * 0.075
        p.blades(c, d, w, "leaf_vine", rng.uniform(0.2, 1.0, q), np.c_[np.cos(a), np.sin(a), 0 * a + 0.8], 0.4)
    return p.mesh(f"vine.{seed}")


def _single(me):
    """Kit leaves are doubled back to back for the game engine; ray tracing wants one face, or they shade themselves black."""
    import bmesh
    leafy = {k for k, m in enumerate(me.materials) if m.name.startswith("spray")}
    bm = bmesh.new()
    bm.from_mesh(me)
    seen, twins = set(), []
    for f in bm.faces:
        if f.material_index in leafy:
            c = f.calc_center_median()
            key = (round(c.x, 3), round(c.y, 3), round(c.z, 3))
            twins.append(f) if key in seen else seen.add(key)
    bmesh.ops.delete(bm, geom=twins, context="FACES")
    bm.to_mesh(me)
    bm.free()
    return me


def kit(path, spread=0.05, value=(0.8, 1.35), hue=0.5, sat=0.95):
    """Kit tree whose needles or leaves vary from one tree to the next."""
    me = _single(core.kit(path).copy())
    for k, m in enumerate(me.materials):
        if not m.name.startswith("spray"):
            continue
        name = f"spray.{path}"
        m = bpy.data.materials.get(name) or m.copy()
        if m.name != name:
            m.name = name
            t = m.node_tree
            b = next(q for q in t.nodes if q.type == "BSDF_PRINCIPLED")
            src = b.inputs["Base Color"].links[0].from_socket
            hsv, info, a, v = (t.nodes.new(q) for q in ("ShaderNodeHueSaturation", "ShaderNodeObjectInfo", "ShaderNodeMapRange", "ShaderNodeMapRange"))
            a.inputs[3].default_value, a.inputs[4].default_value = hue - spread, hue + spread * 0.4
            v.inputs[3].default_value, v.inputs[4].default_value = value
            hsv.inputs["Saturation"].default_value = sat
            f = t.nodes.new("ShaderNodeMath")
            f.operation, f.inputs[1].default_value = "PINGPONG", 0.13
            g = t.nodes.new("ShaderNodeMath")
            g.operation, g.inputs[1].default_value = "MULTIPLY", 1 / 0.13
            t.links.new(info.outputs["Random"], a.inputs[0])
            t.links.new(info.outputs["Random"], f.inputs[0])
            t.links.new(f.outputs[0], g.inputs[0])
            t.links.new(g.outputs[0], v.inputs[0])
            t.links.new(a.outputs[0], hsv.inputs["Hue"])
            t.links.new(v.outputs[0], hsv.inputs["Value"])
            t.links.new(src, hsv.inputs["Color"])
            t.links.new(hsv.outputs[0], b.inputs["Base Color"])
            b.inputs["Specular IOR Level"].default_value = 0.25
        me.materials[k] = m
    return me


# ---- Where ------------------------------------------------------------------------------------------------------------------
def grown(*names):
    """ProcThreeTree models by name, or an empty list when the packs have not been grown."""
    return [trees.tree(q) for q in names] if trees.available() else []


class Site:
    """Random points spread evenly over the rock's real surface, with everything a plant cares about."""

    def __init__(self, count, seed):
        rng = np.random.default_rng(seed)
        P, N, A = [], [], []
        for p, t in terrain.skin():
            a, b, c = p[t[:, 0]].astype(float), p[t[:, 1]].astype(float), p[t[:, 2]].astype(float)
            n = np.cross(b - a, c - a)
            area = np.linalg.norm(n, axis=1)
            r = np.sqrt(rng.random((len(t), 1)))
            s = rng.random((len(t), 1))
            P.append(a * (1 - r) + b * r * (1 - s) + c * r * s), N.append(n / (area[:, None] + 1e-9)), A.append(area / 2)
        P, N, A = map(np.concatenate, (P, N, A))
        if terrain.skin_flipped():
            N = -N
        pick = rng.choice(len(P), count, p=A / A.sum())
        self.area = A.sum() / count                                  # square metres each point stands for
        P, N = P[pick], N[pick]
        ok = P[:, 2] > 0.5
        self.p, self.n = P[ok], N[ok]
        x, y = self.p[:, 0], self.p[:, 1]
        self.rng = rng
        self.fill(x, y)

    def fill(self, x, y):
        self.x, self.y, self.z, self.up = x, y, self.p[:, 2], self.n[:, 2]
        self.shore = terrain.island()[1](x, y)
        m = terrain.marks(x, y)
        self.path, self.field, self.sand, self.spray = 8 - m["path"], m["field"], m["sand"], m["spray"]
        self.ground = core.ground(x, y)
        self.cave = (x > terrain.CAVE_W - 2) & (x < 170) & (np.abs(y + 39) < 24) & (self.z < 23)
        self.free = _free(x, y) & ~self.cave
        self.clump = 0.5 + 0.5 * fbm(x / 31, y / 31, 4, 201)
        self.glade = 0.5 + 0.5 * fbm(x / 70, y / 70, 3, 202)
        self.used = np.zeros(len(x), bool)

    def take(self, density, apart, limit=99999):
        """Choose points with `density` plants a square metre, at least `apart` metres from each other."""
        ok = np.flatnonzero(self.rng.random(len(self.x)) < np.clip(density, 0, None) * self.area)
        ok = ok[~self.used[ok]]
        # Two offset hash grids are enough to keep neighbours apart.
        for o in (0.0, 0.5):
            cell = np.floor(self.p[ok] / apart + o).astype(np.int64) @ np.array([1, 100003, 10000019037])
            ok = ok[np.unique(cell, return_index=True)[1]]
        ok = self.rng.permutation(ok)[:limit]
        self.used[ok] = True
        return ok

    def feet(self, k, sink):
        """Standing points, following ground that others have cut lower."""
        z = np.where((self.up[k] > 0.55) & (self.z[k] - self.ground[k] < 14), np.minimum(self.z[k], self.ground[k] + 0.6), self.z[k])
        return np.c_[self.x[k], self.y[k], z - sink]


def _free(x, y):
    """True where nothing is built, walked on or sailed on."""
    ok = np.maximum(np.abs(x), np.abs(y)) > 163.5
    ok &= terrain._line(x, y, terrain.STAIR)[0] > 14
    ok &= ~((x > -62) & (x < 62) & (y > -262) & (y < -194))
    ok &= np.hypot(x - core.OVERLOOK[0], y - core.OVERLOOK[1]) > 24
    for q in core.TRUSS + core.NORTH_BRIDGE:
        ok &= np.hypot(x - q[0], y - q[1]) > 9
    marks = sys.modules.get("landmarks")
    if marks is not None:
        ok &= ~marks.keep_out(x, y)
    return ok


def _plant(name, sources, pos, rng, size, yaw=None, tilt=0.06):
    if not len(pos):
        return
    n = len(pos)
    sources = sources if isinstance(sources, list) else [sources]
    yaw = rng.uniform(0, 6.283, n) if yaw is None else yaw
    s = rng.uniform(*size, n) if isinstance(size, tuple) else size
    terrain.scatter(name, sources, pos, yaw, s, rng.integers(0, len(sources), n), rng.normal(0, tilt, n), rng.normal(0, tilt, n), coll="flora")
    print(f"  FLORA {name} {n}")


def _plain_woods(s, off, thin, wood, ravine, west, windy, lagoon):
    """Scattered woods from the older kits, for a checkout without the ProcThreeTree packs."""
    rng, x, y, z, up, clump = s.rng, s.x, s.y, s.z, s.up, s.clump
    # Cedars in the ravine by the fall, on the west slope and the north bank.
    k = s.take(off * thin * 0.055 * np.clip(ravine * 1.5 + west * smooth(0.42, 0.62, clump), 0, 1) * smooth(0.50, 0.72, up) * smooth(3, 7, z), 3.6, 700)
    _plant("cedars", kit("mori/sugi_canopy_lod1", 0.05, (0.9, 1.8), 0.468, 0.80), s.feet(k, 0.5), rng, (0.55, 1.05), tilt=0.03)

    # Pines hold the exposed edges, combed by the wind.
    k = s.take(off * thin * 0.030 * windy * smooth(0.40, 0.62, up) * smooth(0.46, 0.66, clump) * (1 - 0.8 * lagoon) * (1 - s.field), 3.6, 1300)
    half = rng.random(len(k)) < 0.45
    comb = WIND + rng.normal(0, 0.45, len(k))
    _plant("pines", kit("iso/black_pine_lod1", 0.03, (0.9, 1.5)), s.feet(k[~half], 0.25), rng, (0.8, 1.55), comb[~half], 0.08)
    _plant("flag_pines", kit("iso/flag_pine_lod1", 0.03, (0.9, 1.5)), s.feet(k[half], 0.2), rng, (0.9, 1.7), comb[half], 0.08)

    # Woods of broad leaves with glades between them.
    k = s.take(off * thin * 0.030 * wood, 4.2, 2600)
    kind = rng.random(len(k))
    a, b, c = k[kind < 0.72], k[(kind >= 0.72) & (kind < 0.88)], k[kind >= 0.88]
    _plant("broadleaves", [broadleaf(1), broadleaf(2, 8.0, 4.6), broadleaf(3, 11.5, 4.0), broadleaf(4, 6.5, 3.4, 3200)], s.feet(a, 0.2), rng, (0.62, 1.2))
    _plant("zelkova", kit("mori/keyaki_vase_lod1", 0.05, (0.75, 1.15), 0.475, 0.82), s.feet(b, 0.3), rng, (0.6, 1.0))
    _plant("maples", kit("mori/kaede_lean_lod1", 0.10, (0.9, 1.6), 0.47), s.feet(c, 0.2), rng, (0.9, 1.5))


def island(draft):
    thin = 0.4 if draft else 1.0
    s = Site(150000 if draft else 420000, 41)
    rng = s.rng
    x, y, z, up, clump, glade = s.x, s.y, s.z, s.up, s.clump, s.glade
    off = s.free & (s.path > 2.6)
    level = smooth(0.62, 0.82, up)
    lagoon = smooth(210, 130, np.hypot(x - 255, (y + 4) * 1.5))
    south = smooth(120, 40, np.hypot((x + 20) * 0.45, y + 235))
    windy = np.clip(smooth(42, 14, s.shore) * smooth(6, 16, z) + smooth(30, 46, z) * 0.6, 0, 1)
    ravine = np.exp(-(((x + 104) / 26) ** 2 + ((y + 196) / 34) ** 2)) + np.exp(-(((x + 54) / 8) ** 2 + ((y + 186) / 14) ** 2)) * 0.6
    west = smooth(-160, -176, x) * smooth(-150, -120, y) * smooth(160, 130, y) + smooth(164, 172, y) * smooth(196, 176, y) * smooth(110, 60, x) * 0.7

    # Palms lean out over warm, low ground.
    k = s.take(off * thin * 0.040 * np.clip(1.3 * lagoon * smooth(13, 5, z) + 0.55 * smooth(0.3, 0.7, s.sand) * smooth(9, 4, z) * (y < 90) + 0.35 * south * smooth(12, 5, z), 0, 1)
               * smooth(1.5, 2.2, z) * smooth(0.70, 0.88, up) * smooth(0.30, 0.55, clump), 3.4, 420)
    sea = np.arctan2(*(terrain.island()[1](x[k] + e[0], y[k] + e[1]) - terrain.island()[1](x[k] - e[0], y[k] - e[1]) for e in ((0, 6), (6, 0))))
    _plant("palms", [palm(1, 9.5, 3.4), palm(2, 7.2, 4.2), palm(3, 11.5, 2.0)] + grown("palm_a", "palm_b", "palm_b"), s.feet(k, 0.1), rng, (0.72, 1.15), sea + math.pi + rng.normal(0, 0.7, len(k)), 0.05)
    k = s.take(off * thin * 0.10 * np.clip(lagoon + 0.5 * south + 0.4 * smooth(0.3, 0.7, s.sand) * (y < 90), 0, 1) * smooth(16, 6, z) * smooth(1.8, 2.6, z) * level * smooth(0.40, 0.60, clump), 1.5, 1500)
    _plant("bigleaf", [bigleaf(1, 9, 1.9), bigleaf(2, 11, 1.4, 0.36), bigleaf(3, 7, 2.6, 0.26)], s.feet(k, 0.05), rng, (0.7, 1.35))

    # The woods themselves: a native mixed forest grown by simulation.
    wood = level * smooth(3.5, 8, z) * (1 - 0.95 * s.field) * smooth(0.45, 0.60, 0.55 * clump + 0.45 * glade) * smooth(5, 14, s.shore)
    if trees.available():
        def put(name, models, pick, feet, size):
            n = len(pick)
            yaw = WIND + rng.normal(0, 0.5, n) if name == "black_pine" else rng.uniform(0, 6.283, n)
            terrain.scatter("wood_" + name, models, feet, yaw, size, pick, rng.normal(0, 0.035, n), rng.normal(0, 0.035, n), coll="flora")
        miyawaki.plant_island(s, put, WIND, thin)
    else:
        _plain_woods(s, off, thin, wood, ravine, west, windy, lagoon)
    # Single trees and rows along the lanes and field edges.
    k = s.take(s.free * thin * 0.02 * smooth(2.8, 3.6, s.path) * smooth(6.5, 5.0, s.path) * level * smooth(4, 8, z), 7.0, 160)
    _plant("lane_trees", grown("cherry_a", "cherry_b", "zelkova_b", "maple_a") or [broadleaf(5, 7.5, 3.4), broadleaf(6, 9.0, 3.6)], s.feet(k, 0.2), rng, (0.6, 1.0))

    # Shrubs: a skirt round the woods, and tufts on every ledge of the cliffs.
    ledge = smooth(0.50, 0.75, up) * smooth(0.9, 0.7, terrain.normal_z(x, y))
    k = s.take(off * thin * (0.060 * wood + 0.045 * smooth(0.44, 0.62, clump) * level * (1 - s.field) + 0.20 * ledge * smooth(0.34, 0.56, clump)) * smooth(2.8, 6, z), 1.25, 11000)
    bright = rng.random(len(k)) < 0.05 + 0.40 * smooth(110, 40, np.hypot(x[k] - 60, y[k] + 210)) + 0.25 * lagoon[k]
    _plant("shrubs", [shrub(j) for j in range(1, 5)], s.feet(k[~bright], 0.12), rng, (0.55, 1.75), tilt=0.15)
    _plant("flowers", [shrub(11, "bloom"), shrub(12, "bloom_pale"), shrub(13, "bloom")], s.feet(k[bright], 0.10), rng, (0.55, 1.3), tilt=0.12)

    # Creepers over the lips of the cliffs.
    n = s.n
    k = s.take(s.free * thin * 0.10 * smooth(0.55, 0.15, up) * smooth(-0.8, -0.1, up) * smooth(0.52, 0.66, clump) * smooth(7, 14, z) * (0.35 + lagoon + south), 1.3, 2200)
    out = np.c_[n[k, 0], n[k, 1], 0 * k] * 0.25
    _plant("creepers", [vine(j, q) for j, q in ((1, 3.2), (2, 5.0), (3, 7.0))], s.p[k] + out, rng, (0.7, 1.2), tilt=0.03)

    # Ferns and grass only where a camera comes close: the south front, the lagoon, the lanes.
    near = np.clip(smooth(170, 60, np.hypot(x - 20, y + 205)) + 0.8 * lagoon, 0, 1)
    k = s.take(off * thin * (0.05 * near * (0.3 + clump) + 0.25 * ravine) * smooth(0.45, 0.7, up) * smooth(2.4, 4, z), 0.8, 3500)
    _plant("ferns", [fern(1), fern(2, 0.8), fern(3, 1.25, 11)], s.feet(k, 0.03), rng, (0.7, 1.7), tilt=0.12)
    k = s.take(off * thin * 0.30 * (near * 0.8 + 0.5 * smooth(6, 3, s.path)) * smooth(0.70, 0.85, up) * smooth(2.2, 3.4, z) * smooth(0.25, 0.5, clump), 0.5, 12000)
    _plant("grass", [tussock(1), tussock(2, 110, 0.8, 0.85), tussock(3, 70, 0.6, 0.4)], s.feet(k, 0.02), rng, (0.8, 1.7), tilt=0.1)


def mainland(draft):
    """Forest on the foothills: whole groves as instances, with single trees where the camera passes."""
    rng = np.random.default_rng(77)
    step = 44.0 if draft else 27.0
    X, Y = np.meshgrid(np.arange(-3000, 700, step), np.arange(-700, 2900, step))
    x, y = (q.ravel() + rng.uniform(-0.5, 0.5, q.size) * step for q in (X, Y))
    h, up, r = terrain.mainland()[0](x, y), terrain.normal_z(x, y, 8.0), np.hypot(x, y)
    patch = 0.5 + 0.5 * fbm(x / 210, y / 210, 4, 211)
    line = 330 + 120 * fbm(x / 300, y / 300, 3, 212)
    ok = (h > 5) & (y > -400) & (rng.random(len(x)) < smooth(0.78, 0.89, up) * smooth(line + 60, line - 60, h) * smooth(0.36, 0.52, patch + 0.35 * smooth(40, 140, h)))
    ok &= np.hypot(x - core.NORTH_BRIDGE[1][0], y - core.NORTH_BRIDGE[1][1]) > 45
    ok &= _free(x, y)
    far = ok & (r > 760)
    _plant("groves", [grove(j, leafy=j < 3) for j in range(6)], np.c_[x, y, h - 1.2][far], rng, (0.8, 1.25), tilt=0.02)
    # Nearer woods, tree by tree.
    n = 5200
    x, y = rng.uniform(-1000, 260, n), rng.uniform(60, 1000, n)
    h, up, r = terrain.mainland()[0](x, y), terrain.normal_z(x, y, 4.0), np.hypot(x, y)
    patch = 0.5 + 0.5 * fbm(x / 90, y / 90, 4, 213)
    ok = (h > 4) & (r < 790) & (up > 0.7) & (rng.random(n) < smooth(0.44, 0.58, patch)) & _free(x, y) & (np.hypot(x + 74, y - 476) > 26)
    kind = rng.random(n)
    p = np.c_[x, y, h - 0.3]
    _plant("shore_woods", grown("camphor_a", "blueoak_a", "evoak_a", "zelkova_a", "camphor_c", "katsura_a", "blackpine_a") or [broadleaf(7), broadleaf(8, 12.0, 4.6)], p[ok & (kind < 0.55)], rng, (0.75, 1.35))
    _plant("shore_cedars", grown("cedar_a", "cedar_b", "hinoki_a") or kit("mori/sugi_canopy_lod1", 0.05, (0.9, 1.8), 0.468, 0.80), p[ok & (kind >= 0.55)], rng, (0.6, 1.1), tilt=0.02)


def cave(draft):
    """Roots, creepers and stone teeth in the mouth of the sea cave, and the plants that reach for its light."""
    rng = np.random.default_rng(61)
    p, t = terrain.skin()[terrain.GATE]
    c = p[t].mean(1).astype(float)
    n = np.cross(p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]]).astype(float)
    n /= np.linalg.norm(n, axis=1, keepdims=True) + 1e-9
    n = -n if terrain.skin_flipped() else n
    room = (c[:, 0] > terrain.CAVE_W) & (c[:, 0] < 166) & (np.abs(c[:, 1] + 38) < 20) & (c[:, 2] < 22)

    def spots(ok, count):
        ok = np.flatnonzero(room & ok)
        return ok[rng.integers(0, len(ok), count)] if len(ok) else ok
    roof = (n[:, 2] < -0.72) & (c[:, 2] > 7)
    k = spots(roof & (c[:, 0] > 133), 34)
    _plant("cave_creepers", [vine(21, 4.5, 4), vine(22, 2.6, 5), vine(23, 6.0, 2)], c[k] + [0, 0, 0.2], rng, (0.6, 1.1), tilt=0.02)
    k = spots((c[:, 0] > 138) & (n[:, 2] > -0.6) & (n[:, 2] < 0.3) & (c[:, 2] > 6), 60)
    _plant("cave_curtain", [vine(24, 3.0, 4), vine(25, 1.8, 5)], c[k] + n[k] * 0.12, rng, (0.7, 1.2), tilt=0.02)
    floor = (n[:, 2] > 0.65) & (c[:, 2] > 0.7) & (c[:, 2] < 7)
    k = spots(floor & (c[:, 0] > 122), 130)
    _plant("cave_ferns", [fern(21, 1.2), fern(22, 0.9), fern(23, 1.5, 10)], c[k], rng, (0.8, 1.6), tilt=0.15)
    k = spots(floor & (c[:, 0] > 124) & (c[:, 0] < 152), 34)
    _plant("cave_bigleaf", [bigleaf(21, 8, 1.5, 0.36), bigleaf(22, 7, 1.9, 0.3)], c[k], rng, (0.8, 1.2), tilt=0.1)
    # Stone teeth in groups, longest in the middle of each group.
    g = core.Geo()
    for a in spots(roof & (c[:, 0] > 137) & (c[:, 0] < 158), 11):
        for j in range(rng.integers(2, 6)):
            away = rng.normal(0, 1.1, 2) * (j > 0)
            L = rng.uniform(1.6, 4.4) * (1.0 if j == 0 else 0.5)
            w = L * rng.uniform(0.13, 0.19) + 0.12
            top = c[a] + [*away, 1.0]
            q = np.linspace(0, 1, 9)
            prof = [(w * (0.10 + 0.90 * t ** 1.25) * (1 + 0.14 * math.sin(t * 23 + a)) if t > 0 else 0.02, -L * (1 - t)) for t in q]
            g.lathe(prof, "rock", 9, core.Matrix.Translation(top) @ core.Matrix.Rotation(rng.uniform(-0.06, 0.06), 4, "X"))
    g.obj("cave_teeth", "flora")
    # Roots slung between points of the roof.
    g = Plant()
    k = spots(roof & (c[:, 0] > 140), 44)
    for a, b in zip(k[::2], k[1::2]):
        A, B = c[a], c[b]
        L = np.linalg.norm(A - B)
        if 2 < L < 13:
            q = np.linspace(0, 1, 16)[:, None]
            sag = rng.uniform(0.12, 0.34) * L
            line = A + (B - A) * q - np.array([0, 0, 1.0]) * sag * 4 * q * (1 - q) + 0.12 * np.stack([noise(q[:, 0] * 5 + a, e * 1.0, 3) for e in (0, 1, 2)], 1)
            line[[0, -1], 2] += 0.4
            g.stem(line, rng.uniform(0.03, 0.09), "bark", 5)
    if g.k:
        o = bpy.data.objects.new("cave_roots", g.mesh("cave_roots"))
        core.collection("flora").objects.link(o)


def gardens():
    """Courtyard planting, if the architecture sets space aside: x0, y0, x1, y1, z."""
    beds = getattr(sys.modules.get("architecture"), "GARDENS", [])
    rng = np.random.default_rng(88)
    spots, low = [], []
    for x0, y0, x1, y1, z in beds:
        w, d = x1 - x0, y1 - y0
        for _ in range(max(int(w * d / 90), 2)):
            spots.append((rng.uniform(x0 + 4, x1 - 4), rng.uniform(y0 + 4, y1 - 4), z))
        for _ in range(int(w * d / 9)):
            low.append((rng.uniform(x0 + 1.2, x1 - 1.2), rng.uniform(y0 + 1.2, y1 - 1.2), z))
    if spots:
        t = np.array(spots)
        pick = rng.random(len(t)) < 0.5
        _plant("garden_maples", grown("maple_a", "maple_b", "cherry_a") or kit("mori/kaede_lean_lod1", 0.10, (0.9, 1.6), 0.47), t[pick], rng, (0.8, 1.2))
        _plant("garden_pines", grown("blackpine_b", "blackpine_c", "camellia_a") or kit("iso/black_pine_lod1", 0.03, (0.9, 1.5)), t[~pick], rng, (0.8, 1.2))
        _plant("garden_shrubs", [shrub(31), shrub(32, "bloom"), shrub(33), shrub(34, "bloom_pale")] + grown("azalea", "camellia_b"), np.array(low), rng, (0.45, 0.95))


def ledges():
    """Camellias, small pines and azaleas on the planted step of the overlook's sea wall, spilling over its edge."""
    beds = getattr(sys.modules.get("landmarks"), "ANCHOR", {}).get("ledge", [])
    if not len(beds) or not trees.available():
        return
    rng, p = np.random.default_rng(91), np.array(beds)
    part = rng.random(len(p))
    _plant("ledge_trees", grown("camellia_a", "blackpine_c", "maple_b", "camellia_b"), p[part < 0.45], rng, (0.7, 1.15))
    _plant("ledge_shrubs", grown("azalea", "sasa", "camellia_b"), p[part >= 0.45], rng, (0.8, 1.5))


def foreground():
    """The palms and ferns at the lower left of the owner's drawing, shown only when the camera stands there."""
    f = np.array([-172.0, 430.0, 6.0])
    f /= np.linalg.norm(f)
    side = np.cross(f, [0, 0, 1.0])
    side /= np.linalg.norm(side)
    up = np.cross(side, f)
    rng = np.random.default_rng(99)
    at = lambda u, v, d: np.array(EYE) + f * d + side * u + up * v
    before = set(bpy.data.objects)
    _plant("fg_palms", [palm(4, 5.0, 1.2, 20), palm(5, 5.0, -1.0, 18)], np.array([at(-12.6, -10.6, 18.0), at(-15.0, -9.6, 23.0), at(-9.7, -11.6, 17.0)]), rng, np.array([1.0, 0.9, 0.85]))
    q = []
    for _ in range(40):                                        # a bank that falls away from the left edge of the picture
        d, u = rng.uniform(7.5, 11.0), rng.uniform(-0.64, -0.24)
        q.append(at(u * d, (-0.335 + 0.11 * smooth(-0.36, -0.62, u) + rng.uniform(-0.05, 0.0)) * d, d))
    q = np.array(q)
    _plant("fg_ferns", [fern(41, 1.3), fern(42, 1.0)], q[:24] - [0, 0, 0.30], rng, (0.8, 1.2))
    _plant("fg_flowers", [shrub(43, "bloom", 2600, 0.10, 0.095), shrub(44, None, 2600, size=0.095), shrub(46, "bloom_pale", 2600, 0.09, 0.095)], q[24:] - [0, 0, 0.85], rng, (0.6, 0.95))
    new = [o for o in bpy.data.objects if o not in before and o.name in ("fg_palms", "fg_ferns", "fg_flowers")]
    for o in new:
        o.hide_render = o.hide_viewport = True
        core.collection("flora").objects.unlink(o)
        core.collection("foreground").objects.link(o)

    def show(scene, *_):
        cam = scene.camera
        near = cam is not None and np.linalg.norm(np.array(cam.matrix_world.translation) - EYE) < 6
        for o in bpy.data.collections["foreground"].objects:
            o.hide_render = o.hide_viewport = not near
    show.__name__ = "foreground_only_for_the_drawing"
    bpy.app.handlers.render_pre.append(show)


def build(draft=False):
    island(draft)
    mainland(draft)
    cave(draft)
    gardens()
    ledges()
    foreground()
