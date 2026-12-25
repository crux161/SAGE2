"""Shared foundation for the Castle of the Hollow Moon (Blender 5.3, Cycles).

Metres, x east, y north, z up. The kirin at the centre of the main court is the origin and the paving is z = 0.
Mesh building, instancing and node helpers come from the Citadel film kit; this file adds paths and roofs.
"""
import math
import os
import sys
from pathlib import Path

import bpy
import numpy as np
from mathutils import Matrix, Vector

HERE = Path(__file__).resolve().parent
WORLD = HERE.parents[2]                                   # assets/world
REPO = WORLD.parents[1]
sys.path[:0] = [str(HERE), str(WORLD / "citadel/source/cinema")]
import core  # noqa: E402
import materials  # noqa: E402
from core import Geo, collection, fbm, noise, offset_poly, rect, ridged, scatter, smooth  # noqa: E402,F401
from materials import Nodes, plain  # noqa: E402,F401

OUT = Path(os.environ.get("HOLLOW_MOON_OUT", REPO / "build/kage/hollow_moon"))
CACHE = OUT / "cache"
CACHE.mkdir(parents=True, exist_ok=True)
LIBRARY = Path(os.environ.get("HOLLOW_MOON_LIBRARY", OUT / "library"))   # downloaded, licensed sources; see CREDITS.md
COLL = "hollow moon"


def material(name):
    """Decorator: register a function that returns a material under `name`."""
    def keep(make):
        materials.MAKERS[name] = make
        return make
    return keep


def put(geo, name, coll=COLL, parent=None):
    o = geo.obj(name, coll)
    o.parent = parent
    return o


def bezier(points, n=24):
    """Smooth curve through the given points (centripetal Catmull-Rom), n samples a span."""
    p = np.asarray(points, float)
    p = np.concatenate([[2 * p[0] - p[1]], p, [2 * p[-1] - p[-2]]])
    out = []
    for a, b, c, d in zip(p, p[1:], p[2:], p[3:]):
        k = np.cumsum([0] + [max(np.linalg.norm(q), 1e-6) ** 0.5 for q in (b - a, c - b, d - c)])
        t = np.linspace(k[1], k[2], n, endpoint=False)[:, None]
        l = lambda u, v, i, j: (k[j] - t) / (k[j] - k[i]) * u + (t - k[i]) / (k[j] - k[i]) * v
        a1, a2, a3 = l(a, b, 0, 1), l(b, c, 1, 2), l(c, d, 2, 3)
        out.append(l(l(a1, a2, 0, 2), l(a2, a3, 1, 3), 1, 2))
    return np.concatenate(out + [p[-2:-1]])


def extrude(geo, outline, depth, mat, xf=None, bevel=0.0):
    """Plate from a closed outline in the x-z plane, `depth` thick about y = 0, with optional bevelled rims."""
    p = np.asarray(outline, float)
    area = np.sum(p[:, 0] * np.roll(p[:, 1], -1) - np.roll(p[:, 0], -1) * p[:, 1])
    p = p if area > 0 else p[::-1]
    n, h = len(p), depth / 2
    inner = offset_poly(p, bevel) if bevel else p
    rows = [(inner, -h), (p, -h + bevel), (p, h - bevel), (inner, h)] if bevel else [(p, -h), (p, h)]
    v = np.concatenate([np.c_[q[:, 0], np.full(n, y), q[:, 1]] for q, y in rows])
    f = [(r * n + i, r * n + (i + 1) % n, (r + 1) * n + (i + 1) % n, (r + 1) * n + i) for r in range(len(rows) - 1) for i in range(n)]
    f += [tuple(range(n))[::-1], tuple((len(rows) - 1) * n + i for i in range(n))]
    geo.add(v, [q[::-1] for q in f], mat, xf=xf)


def sweep(geo, path, width, height, mat, segs=12, power=2.0, up=(0, 0, 1), smooth_shade=True):
    """Flattened horn or ribbon along a 3-D path; width and height may vary per point. power 2 is an ellipse, 6 a slab."""
    p = np.asarray(path, float)
    n = len(p)
    w, h = np.broadcast_to(width, n) / 2, np.broadcast_to(height, n) / 2
    t = np.gradient(p, axis=0)
    t /= np.linalg.norm(t, axis=1, keepdims=True) + 1e-12
    side = np.cross(t, np.broadcast_to(np.asarray(up, float), t.shape))
    side /= np.linalg.norm(side, axis=1, keepdims=True) + 1e-12
    over = np.cross(side, t)
    a = np.arange(segs) * 2 * math.pi / segs
    c, s = (np.sign(q) * np.abs(q) ** (2 / power) for q in (np.cos(a), np.sin(a)))
    v = p[:, None] + side[:, None] * (c[None] * w[:, None])[..., None] + over[:, None] * (s[None] * h[:, None])[..., None]
    f = [(i * segs + k, i * segs + (k + 1) % segs, (i + 1) * segs + (k + 1) % segs, (i + 1) * segs + k)
         for i in range(n - 1) for k in range(segs)]
    f += [tuple(range(segs))[::-1], tuple((n - 1) * segs + k for k in range(segs))]
    geo.add(v.reshape(-1, 3), [q[::-1] for q in f], mat, smooth_shade)


def mesh_from(name, points, faces, mats, smooth_shade=True, slots=None, attrs=None):
    """Fast mesh from arrays: faces is (n, 3) or (n, 4), mats a list of material names, attrs per-point floats."""
    me = bpy.data.meshes.new(name)
    points, faces = np.asarray(points, np.float32), np.asarray(faces, np.int32)
    k = faces.shape[1]
    me.vertices.add(len(points))
    me.vertices.foreach_set("co", points.ravel())
    me.loops.add(faces.size)
    me.loops.foreach_set("vertex_index", faces.ravel())
    me.polygons.add(len(faces))
    me.polygons.foreach_set("loop_start", np.arange(0, faces.size, k, dtype=np.int32))
    me.polygons.foreach_set("use_smooth", np.full(len(faces), smooth_shade))
    for m in [mats] if isinstance(mats, str) else mats:
        me.materials.append(materials.get(m))
    if slots is not None:
        me.polygons.foreach_set("material_index", np.asarray(slots, np.int32))
    for key, value in (attrs or {}).items():
        me.attributes.new(key, "FLOAT", "POINT").data.foreach_set("value", np.asarray(value, np.float32))
    me.update()
    return me


def object_from(me, name=None, coll=COLL, xf=None):
    o = bpy.data.objects.new(name or me.name, me)
    if xf is not None:
        o.matrix_world = xf
    collection(coll).objects.link(o)
    return o


__all__ = [k for k in globals() if not k.startswith("_")]
