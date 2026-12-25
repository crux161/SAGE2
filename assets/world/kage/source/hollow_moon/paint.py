"""Materials shared by several modules of the Hollow Moon. A module keeps the ones only it uses to itself.

Colours are linear albedo. The paintings show flat facets in two or three values with dark creases and thin bright
edges, so every surface here has a broad change of tone, darker hollows and slightly polished arrises.
"""
import bpy

from kit import LIBRARY, Nodes, material


def image(path, colour=False):
    im = bpy.data.images.load(str(path), check_existing=True)
    im.colorspace_settings.name = "sRGB" if colour else "Non-Color"
    return im


def box(n, path, size, colour=False, vec=None, blend=0.25):
    """Triplanar image lookup in world space (or along `vec`), one repeat every `size` metres. Returns colour."""
    t = n.new("ShaderNodeTexImage", projection="BOX", projection_blend=blend)
    t.image = image(path, colour)
    n.put(t.inputs["Vector"], n.scaled(1 / size, 1 / size, 1 / size, vec))
    return t.outputs["Color"]


def scan(n, name, size, vec=None):
    """(colour, roughness, height) of a CC0 surface scan in the library, e.g. scan(n, "dark_rock", 6)."""
    d = LIBRARY / "textures" / name
    pick = lambda *keys: next(p for p in sorted(d.iterdir()) if p.suffix in (".jpg", ".png") and any(k in p.name for k in keys))
    return (box(n, pick("_diff", "_Color"), size, True, vec), box(n, pick("_rough", "_Roughness"), size, vec=vec),
            box(n, pick("_disp", "_Displacement"), size, vec=vec))


def grey(n, colour):
    k = n.new("ShaderNodeRGBToBW")
    n.put(k.inputs[0], colour)
    return k.outputs[0]


def edges(n, radius=0.08):
    """1 on worn convex arrises, 0 on flats: the thin light line round every painted form."""
    p = n.new("ShaderNodeNewGeometry").outputs["Pointiness"]
    return n.ramp(p, 0.515, 0.56)


def crease(n, distance=0.6, samples=4):
    """0 in deep hollows, 1 in the open (ambient occlusion)."""
    a = n.new("ShaderNodeAmbientOcclusion", samples=samples)
    a.inputs["Distance"].default_value = distance
    return a.outputs["AO"]


def gilt(name, bright, dull, deep, rough=0.34, metal=1.0, bump=0.012, hollow=0.8):
    """Old gold leaf: warm worn metal, greener and duller in patches, brown in the hollows."""
    n = Nodes(name)
    broad, fine = n.noise(0.11, 5, 0.6, warp=0.6), n.noise(1.0, 5, 0.65, n.scaled(2.2, 2.2, 0.5))
    c = n.mix(n.ramp(broad, 0.36, 0.66), bright, dull)
    c = n.mix(n.ramp(fine, 0.50, 0.80, 0.0, 0.55), c, deep)
    c = n.mix(n.ramp(crease(n, hollow), 0.25, 0.85, 0.85, 0.0), c, deep)
    r = n.math("ADD", rough - 0.08, n.math("MULTIPLY", fine, 0.26))
    return n.done(c, r, n.bump(n.math("ADD", fine, n.math("MULTIPLY", n.noise(9.0, 3), 0.25)), bump), metal)


def stone(name, light, dark, joint=None, scale=0.35, rough=0.82, bump=0.05, wear=0.35):
    n = Nodes(name)
    broad, fine = n.noise(scale, 6, 0.62, warp=0.7), n.noise(scale * 9, 5, 0.65)
    c = n.mix(n.ramp(n.math("ADD", n.math("MULTIPLY", broad, 0.7), n.math("MULTIPLY", fine, 0.3)), 0.34, 0.66), light, dark)
    c = n.mix(n.ramp(crease(n, 0.5), 0.3, 0.9, 0.8, 0.0), c, joint or tuple(q * 0.25 for q in dark))
    c = n.mix(n.math("MULTIPLY", edges(n), wear), c, tuple(min(q * 1.6, 0.9) for q in light))
    return n.done(c, rough, n.bump(n.math("ADD", broad, n.math("MULTIPLY", fine, 0.5)), bump))


def lacquer(name, lit, deep, rough=0.30, grain=(1.4, 1.4, 0.10), bump=0.006, coat=0.25):
    """Old lacquered timber; the grain runs along local z unless told otherwise."""
    n = Nodes(name)
    q = n.noise(1.0, 5, 0.6, n.scaled(*(g * 3 for g in grain)))
    c = n.mix(n.ramp(q, 0.32, 0.72), lit, deep)
    c = n.mix(n.ramp(crease(n, 0.4), 0.25, 0.85, 0.85, 0.0), c, tuple(v * 0.15 for v in deep))
    c = n.mix(n.math("MULTIPLY", edges(n), 0.35), c, tuple(min(v * 1.9 + 0.01, 0.9) for v in lit))
    n.bsdf.inputs["Coat Weight"].default_value = coat
    n.bsdf.inputs["Coat Roughness"].default_value = 0.18
    return n.done(c, n.math("ADD", rough, n.math("MULTIPLY", q, 0.18)), n.bump(q, bump))


def glow(name, colour, power):
    n = Nodes(name)
    n.bsdf.inputs["Emission Color"].default_value = (*colour, 1)
    n.bsdf.inputs["Emission Strength"].default_value = power
    return n.done(colour, 0.6)


GOLD, DULL, DEEP = (0.83, 0.55, 0.155), (0.60, 0.41, 0.115), (0.10, 0.058, 0.016)
RECIPES = {
    # gold of the palace, walls and gates
    "gold_tile": lambda: gilt("gold_tile", GOLD, DULL, DEEP, 0.36, 0.9, 0.02, 0.5),
    "gold_ridge": lambda: gilt("gold_ridge", (0.95, 0.68, 0.22), GOLD, DEEP, 0.26, 1.0, 0.008),
    "gold_plank": lambda: gilt("gold_plank", (0.72, 0.49, 0.14), DULL, DEEP, 0.40, 0.85, 0.02),
    "gold_plaster": lambda: stone("gold_plaster", (0.50, 0.33, 0.085), (0.32, 0.20, 0.048), (0.05, 0.03, 0.01), 0.12, 0.62, 0.03),
    "soffit": lambda: lacquer("soffit", (0.085, 0.050, 0.022), (0.035, 0.020, 0.011), 0.6, coat=0.0),
    # timber
    "vermilion": lambda: lacquer("vermilion", (0.46, 0.062, 0.030), (0.24, 0.026, 0.016)),
    "oxblood": lambda: lacquer("oxblood", (0.150, 0.020, 0.014), (0.058, 0.009, 0.008)),
    "blackwood": lambda: lacquer("blackwood", (0.030, 0.018, 0.015), (0.010, 0.007, 0.007), 0.28),
    "void": lambda: stone("void", (0.004, 0.004, 0.005), (0.002, 0.002, 0.003), wear=0.0),
    # stone
    "pale_stone": lambda: stone("pale_stone", (0.62, 0.60, 0.53), (0.44, 0.43, 0.39), (0.10, 0.10, 0.10)),
    "red_inlay": lambda: stone("red_inlay", (0.40, 0.042, 0.038), (0.27, 0.028, 0.026), (0.08, 0.01, 0.01), 0.5, 0.55, 0.01),
    "black_stone": lambda: stone("black_stone", (0.050, 0.050, 0.062), (0.020, 0.021, 0.028), (0.003, 0.003, 0.004), 0.3, 0.34, 0.02, 0.6),
    "slate_blue": lambda: stone("slate_blue", (0.16, 0.20, 0.25), (0.085, 0.11, 0.145), (0.02, 0.025, 0.03)),
    "render_grey": lambda: stone("render_grey", (0.42, 0.44, 0.43), (0.24, 0.255, 0.25), (0.06, 0.06, 0.06), 0.10, 0.85, 0.04),
    "coping": lambda: stone("coping", (0.66, 0.67, 0.62), (0.48, 0.50, 0.47), (0.12, 0.12, 0.12), 0.2),
    # pavilions
    "tile_dark": lambda: stone("tile_dark", (0.055, 0.082, 0.110), (0.026, 0.036, 0.048), (0.004, 0.005, 0.007), 0.8, 0.42, 0.02, 0.5),
    "tile_pale": lambda: stone("tile_pale", (0.46, 0.49, 0.50), (0.28, 0.31, 0.33), (0.06, 0.06, 0.07), 0.8, 0.5, 0.02),
    "plaster_white": lambda: stone("plaster_white", (0.66, 0.60, 0.49), (0.50, 0.44, 0.35), (0.12, 0.09, 0.07), 0.5, 0.8, 0.01),
    # metal, cloth, flame
    "bronze_dark": lambda: gilt("bronze_dark", (0.120, 0.105, 0.075), (0.050, 0.070, 0.062), (0.010, 0.011, 0.010), 0.36, 0.9, 0.006, 0.4),
    "brass": lambda: gilt("brass", (0.62, 0.40, 0.14), (0.36, 0.23, 0.085), (0.05, 0.03, 0.012), 0.30, 1.0, 0.004, 0.2),
    "silk_red": lambda: stone("silk_red", (0.42, 0.022, 0.024), (0.27, 0.012, 0.015), wear=0.0, scale=1.2, rough=0.92, bump=0.004),
    "wax": lambda: stone("wax", (0.80, 0.72, 0.52), (0.68, 0.58, 0.38), wear=0.0, scale=4, rough=0.45, bump=0.002),
    "flame": lambda: glow("flame", (1.0, 0.55, 0.13), 28.0),
}
for _name, _make in RECIPES.items():
    material(_name)(_make)
