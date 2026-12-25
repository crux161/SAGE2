"""Clay: sculpting with signed distance fields, meshed by OpenVDB.

    c = Clay()
    c.ball((0, 0, 1), 1)
    c.limb([(0, 0, 1), (0, 0.5, 2.4)], [0.7, 0.3], k=0.25)       # k metres of soft blend with what is there
    c.cut.ball((0, 0.9, 1.2), 0.3, k=0.05)
    c.detail(lambda x, y, z: 0.02 * noise3(x * 8, y * 8, z * 8))   # metres pushed outwards
    points, quads = c.mesh(0.02)

Shapes are evaluated in float32, tile by tile, and only where their bounds reach, so a few hundred shapes at a few
hundred voxels across take seconds. `mirror=True` adds the shape's twin across x = 0.
"""
import hashlib
import os

import numpy as np
import openvdb as vdb

import core

F = np.float32


def noise3(x, y, z, seed=0):
    """Smooth value noise in space, -1..1."""
    ix, iy, iz = np.floor(x), np.floor(y), np.floor(z)
    fx, fy, fz = (F(1) * (q * q * (3 - 2 * q)) for q in (x - ix, y - iy, z - iz))
    ix, iy, iz = (q.astype(np.int64) for q in (ix, iy, iz))
    c = lambda i, j, k: core._hash(ix + i + (iz + k) * 7919, iy + j, seed).astype(F)
    lo = (c(0, 0, 0) * (1 - fx) + c(1, 0, 0) * fx) * (1 - fy) + (c(0, 1, 0) * (1 - fx) + c(1, 1, 0) * fx) * fy
    hi = (c(0, 0, 1) * (1 - fx) + c(1, 0, 1) * fx) * (1 - fy) + (c(0, 1, 1) * (1 - fx) + c(1, 1, 1) * fx) * fy
    return (lo + (hi - lo) * fz) * 2 - 1


def fbm3(x, y, z, octaves=4, seed=0, gain=0.5):
    total, amp, norm = 0, 1.0, 0.0
    for i in range(octaves):
        total = total + noise3(x, y, z, seed + 13 * i) * F(amp)
        norm += amp
        amp *= gain
        x, y, z = F(1.62) * x + F(1.17) * y + 3, F(-1.17) * x + F(1.62) * y - 7, F(2.0) * z + 11
    return total / F(norm)


def cells(x, y, z, seed=0, jitter=0.9):
    """Worley cells: distance to the nearest and second nearest site, and a random number per nearest cell."""
    ix, iy, iz = (np.floor(q).astype(np.int64) for q in (x, y, z))
    d1, d2, who = np.full(x.shape, 9, F), np.full(x.shape, 9, F), np.zeros(x.shape, F)
    for i in (-1, 0, 1):
        for j in (-1, 0, 1):
            for k in (-1, 0, 1):
                a, b, c = ix + i, iy + j, iz + k
                h = [core._hash(a + c * 7919, b, seed + s).astype(F) for s in (0, 101, 202, 303)]
                d = (a + F(0.5) + jitter * (h[0] - F(0.5)) - x) ** 2 + (b + F(0.5) + jitter * (h[1] - F(0.5)) - y) ** 2 + (c + F(0.5) + jitter * (h[2] - F(0.5)) - z) ** 2
                near = d < d1
                d2 = np.where(near, d1, np.minimum(d2, d))
                d1, who = np.where(near, d, d1), np.where(near, h[3], who)
    return np.sqrt(d1), np.sqrt(d2), who


def smin(a, b, k):
    if k <= 0:
        return np.minimum(a, b)
    h = np.maximum(k - np.abs(a - b), 0) / F(k)
    return np.minimum(a, b) - h * h * F(k * 0.25)


class _Pen:
    """Adds shapes to a Clay with one operation (add, cut or keep)."""

    def __init__(self, clay, op):
        self.clay, self.op = clay, op

    def shape(self, f, lo, hi, k=0.0, mirror=False):
        """f(x, y, z) -> distance; lo, hi bound the surface."""
        self.clay.ops.append((self.op, f, np.minimum(lo, hi).astype(float), np.maximum(lo, hi).astype(float), float(k)))
        if mirror:
            l, h = np.array(lo, float), np.array(hi, float)
            l[0], h[0] = -h[0], -l[0]
            self.clay.ops.append((self.op, lambda x, y, z: f(-x, y, z), np.minimum(l, h), np.maximum(l, h), float(k)))
        return self

    def ball(self, at, r, k=0.0, mirror=False, turn=None):
        """Sphere, or ellipsoid when r is (rx, ry, rz); `turn` is a 3x3 rotation (columns are its axes)."""
        at, q = np.asarray(at, float), np.broadcast_to(np.asarray(r, float), 3)
        m = np.eye(3) if turn is None else np.array(turn, float)[:3, :3]
        big = float(q.max())

        def f(x, y, z):
            d = [x - F(at[0]), y - F(at[1]), z - F(at[2])]
            u = [d[0] * F(m[0, i]) + d[1] * F(m[1, i]) + d[2] * F(m[2, i]) for i in range(3)]
            if np.ptp(q) == 0:
                return np.sqrt(u[0] ** 2 + u[1] ** 2 + u[2] ** 2) - F(big)
            a = np.sqrt(sum((v / F(s)) ** 2 for v, s in zip(u, q)))
            b = np.sqrt(sum((v / F(s * s)) ** 2 for v, s in zip(u, q)))
            return a * (a - 1) / np.maximum(b, F(1e-9))
        return self.shape(f, at - big, at + big, k, mirror)

    def limb(self, path, radius, k=0.0, mirror=False, flat=None):
        """Chain of round cones along a polyline. `flat` = (axis, factor) squashes the section along a direction."""
        p = np.asarray(path, float)
        r = np.broadcast_to(np.asarray(radius, float), len(p)).astype(float)
        if flat is not None:
            n = np.asarray(flat[0], float) / np.linalg.norm(flat[0])
            g = 1 / flat[1] - 1

        def f(x, y, z):
            best = None
            for a, b, ra, rb in zip(p, p[1:], r, r[1:]):
                ba = b - a
                pa = [x - F(a[0]), y - F(a[1]), z - F(a[2])]
                h = np.clip((pa[0] * F(ba[0]) + pa[1] * F(ba[1]) + pa[2] * F(ba[2])) / F(max(ba @ ba, 1e-12)), 0, 1)
                e = [pa[i] - h * F(ba[i]) for i in range(3)]
                if flat is not None:
                    s = (e[0] * F(n[0]) + e[1] * F(n[1]) + e[2] * F(n[2])) * F(g)
                    e = [e[i] + s * F(n[i]) for i in range(3)]
                d = np.sqrt(e[0] ** 2 + e[1] ** 2 + e[2] ** 2) - (F(ra) + h * F(rb - ra))
                best = d if best is None else np.minimum(best, d)
            return best * F(1 if flat is None else flat[1] ** 0.5)
        return self.shape(f, (p - r[:, None]).min(0), (p + r[:, None]).max(0), k, mirror)

    def box(self, at, half, r=0.0, k=0.0, mirror=False, turn=None):
        at, q = np.asarray(at, float), np.asarray(half, float)
        m = np.eye(3) if turn is None else np.array(turn, float)[:3, :3]
        reach = np.abs(m) @ q

        def f(x, y, z):
            d = [x - F(at[0]), y - F(at[1]), z - F(at[2])]
            u = [np.abs(d[0] * F(m[0, i]) + d[1] * F(m[1, i]) + d[2] * F(m[2, i])) - F(q[i] - r) for i in range(3)]
            out = np.sqrt(sum(np.maximum(v, 0) ** 2 for v in u))
            return out + np.minimum(np.maximum(np.maximum(u[0], u[1]), u[2]), 0) - F(r)
        return self.shape(f, at - reach, at + reach, k, mirror)


class Clay(_Pen):
    def __init__(self):
        super().__init__(self, "add")
        self.ops, self.details = [], []
        self.cut, self.keep = _Pen(self, "cut"), _Pen(self, "keep")

    def detail(self, f, reach=0.1):
        """Relief applied last, near the surface only: f(x, y, z) -> metres outwards, at most `reach`."""
        self.details.append((f, float(reach)))
        return self

    def field(self, x, y, z, pad, lo, hi):
        d = np.full(x.shape, F(pad * 4))
        for op, f, l, h, k in self.ops:
            if op != "keep" and (np.any(l - k - pad > hi) or np.any(h + k + pad < lo)):
                continue
            q = f(x, y, z).astype(F)
            d = smin(d, q, k) if op == "add" else -smin(-d, q, k) if op == "cut" else -smin(-d, -q, k)
        for f, reach in self.details:
            near = np.abs(d) < reach + pad
            if near.any():
                d[near] -= f(x[near], y[near], z[near]).astype(F)
        return d

    def mesh(self, voxel, adapt=0.0, tile=64):
        """Points and faces of the surface. With adapt > 0 flat areas get larger faces, returned as triangles."""
        adds = [o for o in self.ops if o[0] == "add"]
        slack = 3 * voxel + sum(r for _, r in self.details)
        lo = np.min([o[2] - o[4] * 0.3 for o in adds], 0) - slack
        hi = np.max([o[3] + o[4] * 0.3 for o in adds], 0) + slack
        n = np.ceil((hi - lo) / voxel).astype(int) + 1
        pad = 4 * voxel
        grid = vdb.FloatGrid(3 * voxel)
        for i in range(0, n[0], tile):
            for j in range(0, n[1], tile):
                for k in range(0, n[2], tile):
                    at = np.array([i, j, k])
                    m = np.minimum(tile, n - at)
                    a, b = lo + at * voxel, lo + (at + m) * voxel
                    grow = slack + max(o[4] for o in adds)
                    if not any(np.all(o[2] - grow <= b) and np.all(o[3] + grow >= a) for o in adds):
                        continue
                    ax = [(F(a[q]) + np.arange(m[q], dtype=F) * F(voxel)) for q in range(3)]
                    x, y, z = np.meshgrid(*ax, indexing="ij")
                    d = np.clip(self.field(x, y, z, pad, a, b), -3 * voxel, 3 * voxel)
                    if d.min() < 3 * voxel:
                        grid.copyFromArray(np.ascontiguousarray(d), ijk=tuple(int(q) for q in at), tolerance=0.0)
        if adapt > 0:
            p, t, q = grid.convertToPolygons(0.0, adapt)
            faces = np.concatenate([t, q[:, [0, 1, 2]], q[:, [0, 2, 3]]]) if len(q) else t
        else:
            p, faces = grid.convertToQuads(0.0)
        return np.asarray(p, np.float64) * voxel + lo, np.asarray(faces).astype(np.int32)


def cached(name, make, *key):
    """Run make() -> tuple of arrays once and keep it under build/; pass the source text and settings as key."""
    from kit import CACHE
    tag = hashlib.sha1(repr(key).encode()).hexdigest()[:12]
    path = CACHE / f"{name}_{tag}.npz"
    if path.exists():
        with np.load(path) as z:
            return tuple(z[k] for k in z.files)
    out = tuple(np.asarray(a) for a in make())
    part = path.with_name(f"{path.stem}.{os.getpid()}.npz")         # renamed when whole: another Blender may be reading
    np.savez_compressed(part, *out)
    os.replace(part, path)
    return out
