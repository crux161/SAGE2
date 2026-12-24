"""Trees grown with ProcThreeTree (TreeGen Studio, MIT licence, reference/ProcThreeTree).

tree(name) returns one mesh with bark and leaf materials, origin at the root collar, true height in metres.
The models come from grow_trees.py, which asks the local Studio page for them and stores its TGE1 packs in
build/citadel/cinema/trees. Textures are shared by every tree of a species, so memory stays small.
"""
import json
import struct

import bpy
import numpy as np

import core
import materials

PACKS = core.OUT / "trees"
_trees = {}
# Fresh foliage tone per species: brightness, and a tint mixed in. The packs are matched to a neutral viewer and
# read almost black in low sun; evergreen woods in late spring are anything but one green.
TONE = {
    "Camphor Tree": (2.5, (0.36, 0.42, 0.07)), "Japanese Blue Oak": (2.1, (0.17, 0.27, 0.10)),
    "Japanese Evergreen Oak": (2.0, (0.13, 0.23, 0.06)), "Japanese Zelkova": (1.7, (0.27, 0.38, 0.07)),
    "Katsura": (1.6, (0.30, 0.42, 0.11)), "Japanese Cedar": (1.9, (0.08, 0.17, 0.06)),
    "Hinoki Cypress": (1.9, (0.11, 0.20, 0.07)), "Japanese Black Pine": (2.1, (0.15, 0.22, 0.07)),
    "Japanese Camellia": (1.7, (0.09, 0.19, 0.05)), "Japanese Maple": (1.3, None), "Cherry Bloom": (1.25, None),
}


def available():
    return sorted(p.stem for p in PACKS.glob("*.tge"))


def _read(path):
    d = path.read_bytes()
    magic, size = struct.unpack_from("<4sI", d)
    if magic != b"TGE1":
        raise ValueError(f"{path} is not a TGE1 tree")
    info, at = json.loads(d[8:8 + size]), 8 + size

    def take(n, k, dtype):
        nonlocal at
        a = np.frombuffer(d, dtype, n * k, at).reshape(n, k)
        at += a.nbytes
        return a
    maps = {m["name"]: [take(q["width"] * q["height"], 4, "u1").reshape(q["height"], q["width"], 4) for q in m["maps"]]
            for m in info["materials"]}
    parts = []
    for p in info["levels"][0]["parts"]:
        n = p["n"]
        pos, nor, tint, uv = (take(n, k, "<f4") for k in (3, 3, 3, 2))
        take(n, 4, "u1")                                   # wind weights: the shot holds the trees still
        parts.append((p["name"], pos, nor, tint, uv, take(p["i"] // 3, 3, "<i4")))
    return info, maps, parts


def _image(name, pixels, colour):
    im = bpy.data.images.new(name, pixels.shape[1], pixels.shape[0], alpha=True)
    im.colorspace_settings.name = "sRGB" if colour else "Non-Color"
    im.alpha_mode = "CHANNEL_PACKED"
    im.pixels.foreach_set((pixels.astype(np.float32) / 255).ravel())
    im.pack()
    return im


def _material(species, part, maps):
    name = f"tree.{species}.{part}"
    if name in bpy.data.materials:
        return bpy.data.materials[name]
    n = materials.Nodes(name)
    tex = []
    for k, q in enumerate(("albedo", "normal", "orm")):
        t = n.new("ShaderNodeTexImage")
        t.image = _image(f"{name}.{q}", maps[k], k == 0)
        tex.append(t)
    c = n.mix(1.0, tex[0].outputs["Color"], n.new("ShaderNodeVertexColor", layer_name="tint").outputs["Color"], "MULTIPLY")
    # Every individual a little different in hue and value; no two crowns side by side should match.
    hsv = n.new("ShaderNodeHueSaturation")
    r = n.random()
    n.put(hsv.inputs["Hue"], n.math("ADD", 0.478, n.math("MULTIPLY", r, 0.034)))
    n.put(hsv.inputs["Value"], n.math("ADD", 0.80, n.math("MULTIPLY", n.math("FRACT", n.math("MULTIPLY", r, 7.31)), 0.50)))
    gain, tone = TONE.get(species, (1.5, None)) if part == "leaf" else (1.2, None)
    if tone:
        c = n.mix(0.30, c, tuple(q / gain for q in tone))
    n.put(hsv.inputs["Color"], n.mix(1.0, c, (gain, gain, gain), "MULTIPLY"))
    normal = n.new("ShaderNodeNormalMap")
    n.put(normal.inputs["Color"], tex[1].outputs["Color"])
    if part != "leaf":
        return n.done(hsv.outputs[0], 0.9, normal.outputs[0])
    n.done(hsv.outputs[0], 0.62, normal.outputs[0])
    n.bsdf.inputs["Specular IOR Level"].default_value = 0.3
    # Light through the leaf, then the cut-out silhouette as an explicit transparent mix.
    thin, both, cut = n.new("ShaderNodeBsdfTranslucent"), n.new("ShaderNodeMixShader"), n.new("ShaderNodeMixShader")
    n.put(thin.inputs["Color"], n.mix(0.5, hsv.outputs[0], (0.42, 0.55, 0.10)))
    both.inputs[0].default_value = 0.38
    n.t.links.new(n.bsdf.outputs[0], both.inputs[1])
    n.t.links.new(thin.outputs[0], both.inputs[2])
    n.put(cut.inputs[0], n.math("GREATER_THAN", tex[0].outputs["Alpha"], 0.43))
    n.t.links.new(n.new("ShaderNodeBsdfTransparent").outputs[0], cut.inputs[1])
    n.t.links.new(both.outputs[0], cut.inputs[2])
    out = next(q for q in n.t.nodes if q.type == "OUTPUT_MATERIAL")
    n.t.links.new(cut.outputs[0], out.inputs["Surface"])
    return n.mat


def tree(name):
    if name in _trees:
        return _trees[name]
    info, maps, parts = _read(PACKS / f"{name}.tge")
    parts = [p for p in parts if len(p[5])]
    v = np.concatenate([p[1] for p in parts])[:, [0, 2, 1]] * (1, -1, 1)
    nor = np.concatenate([p[2] for p in parts])[:, [0, 2, 1]] * (1, -1, 1)
    base = np.cumsum([0] + [len(p[1]) for p in parts])
    f = np.concatenate([p[5] + b for p, b in zip(parts, base)])
    me = bpy.data.meshes.new(f"tree.{name}")
    me.vertices.add(len(v))
    me.vertices.foreach_set("co", v.astype(np.float32).ravel())
    me.loops.add(f.size)
    me.loops.foreach_set("vertex_index", f.astype(np.int32).ravel())
    me.polygons.add(len(f))
    me.polygons.foreach_set("loop_start", np.arange(0, f.size, 3, dtype=np.int32))
    me.polygons.foreach_set("material_index", np.concatenate([np.full(len(p[5]), k, np.int32) for k, p in enumerate(parts)]))
    me.polygons.foreach_set("use_smooth", np.ones(len(f), bool))
    for p in parts:
        me.materials.append(_material(info["recipe"]["species"], p[0], maps[p[0]]))
    me.uv_layers.new(name="uv").data.foreach_set("uv", np.concatenate([p[4] for p in parts])[f.ravel()].astype(np.float32).ravel())
    tint = np.ones((len(v), 4), np.float32)
    tint[:, :3] = np.concatenate([p[3] for p in parts])
    me.color_attributes.new("tint", "FLOAT_COLOR", "POINT").data.foreach_set("color", tint.ravel())
    me.update()
    me.normals_split_custom_set_from_vertices(nor.astype(np.float32).tolist())
    _trees[name] = me
    return me


def crown(name):
    """(height, crown radius) of a model, for spacing and competition."""
    me = tree(name)
    co = np.empty(len(me.vertices) * 3, np.float32)
    me.vertices.foreach_get("co", co)
    co = co.reshape(-1, 3)
    return float(co[:, 2].max()), float(np.percentile(np.hypot(co[:, 0], co[:, 1]), 97))
