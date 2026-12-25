"""One continuous hanging landform, from submerged shelves to the basalt keel."""

from math import tau, pi, sin, cos
from random import Random
import numpy as np
import bpy
from atelier import Work, group, link, paint, materials, place, KIT

LEVEL = -0.68
CX, CY = 96, -78
SPRING = (114, 139)


def bank(a):
    return 1 + 0.071 * np.sin(3 * a + 0.8) + 0.047 * np.sin(5 * a - 0.85) + 0.021 * np.cos(9 * a)


def shore(a, t):
    return CX + 48 * t * bank(a) * cos(a), CY + 53 * t * bank(a) * sin(a)


def axis(y):
    t = (139 - y) / 181
    return 114 + 19 * np.sin(t * 4 * pi) - 11 * np.sin(t * 2.5 * pi)


def width(y):
    return 8.2 + 1.6 * np.sin(y * 0.151) + 4.6 * np.exp(-(((y - 139) / 11) ** 2))


def water(x, y):
    u, v = (x - CX) / 48, (y - CY) / 53
    a = np.arctan2(v, u)
    pool = (np.hypot(u, v) / bank(a) - 1) * 48
    yp = np.clip(y, -46, 139)
    river = np.hypot(x - axis(yp), y - yp) - width(yp)
    return np.minimum(pool, river), pool, a


def ground(x, y):
    edge, _, _ = water(x, y)
    return np.minimum(0, LEVEL + np.maximum(-4, edge * 0.168))


def geom(name, pts, faces, material, smooth=True):
    data = bpy.data.meshes.new(name)
    data.vertices.add(len(pts))
    data.vertices.foreach_set("co", np.ascontiguousarray(pts, dtype=np.float32).ravel())
    data.loops.add(faces.size)
    data.loops.foreach_set("vertex_index", np.ascontiguousarray(faces, dtype=np.int32).ravel())
    data.polygons.add(len(faces))
    data.polygons.foreach_set("loop_start", np.arange(len(faces), dtype=np.int32) * faces.shape[1])
    data.polygons.foreach_set("use_smooth", np.full(len(faces), smooth))
    data.materials.append(materials[material])
    data.update()
    return link(name, data)


def grid(n, h):
    i = np.arange(n * (h - 1))
    j = (i + 1) % n + i // n * n
    return np.column_stack((i, i + n, j + n, j))


def island():
    group("01 · Hanging basalt")
    paint("basalt", (0.133, 0.165, 0.195), 0.78, grain=0.161, bump=0.95)
    paint("moss", (0.18, 0.245, 0.095), 0.8, grain=0.37, bump=0.72)
    paint("sand", (0.93, 0.841, 0.641), 0.77, grain=1.3, bump=0.48)
    paint("tuff", (0.21, 0.232, 0.23), 0.73, grain=0.42, bump=0.88)
    n = 1024
    a = np.arange(n) * tau / n
    r = 1 / (np.abs(np.cos(a)) ** 3 + np.abs(np.sin(a)) ** 3) ** (1 / 3)
    rag = 0.025 * np.sin(13 * a) + 0.021 * np.sin(21 * a) + 0.009 * np.sin(65 * a) + 0.006 * np.cos(113 * a)
    xx, yy = 183 * r * np.cos(a), 210 * r * np.sin(a)
    t = np.linspace(0.001, 1, 321)[:, None]
    xy = t * (1 + rag * t**6)
    x, y = xx * xy, yy * xy
    edge, pool, ang = water(x, y)
    coast = np.clip((t - 0.896) * 10, 0, 1)
    z = ground(x, y) - coast**2 * (4 + 2 * np.sin(36 * a) + np.sin(x * 0.8) + np.cos(y * 0.67))
    # The inner shore remains level enough for the planted gravel shelf.
    z += (
        np.clip(edge / 8, 0, 1)
        * np.clip((np.abs(x) - 73) / 11, 0, 1)
        * (0.26 * np.sin(x * 0.21) * np.sin(y * 0.3) + 0.08 * np.cos(x * 0.98))
    )
    bottom = np.linspace(0.001, 1, 126)[:, None]
    flutes = np.sin(57 * a) + 0.41 * np.sin(168 * a) + 0.25 * np.cos(331 * a)
    ribs = np.sin(5 * a) + 0.7 * np.cos(11 * a) + 0.321 * flutes
    scale = (1 - bottom**1.16) ** 0.86
    q = scale * (
        1
        + rag
        + np.sin(pi * bottom) ** 0.65
        * (0.056 * ribs + 0.012 * np.sin(bottom * 52 + 17 * a) + 0.011 * np.cos(211 * a + bottom * 51))
    )
    b = z[-1:] + bottom * (-153 - z[-1:]) + np.sin(pi * bottom) * (7 * ribs + np.sin(11 * a + bottom * 48))
    pts = np.stack([np.vstack([top, low]) for top, low in ((x, xx * q), (y, yy * q), (z, b))], 2).reshape(
        -1, 3
    )
    faces = grid(n, len(t) + len(bottom))
    ob = geom("Escarpment and carved basin", pts, faces, "basalt")
    for mat in ("moss", "sand", "tuff"):
        ob.data.materials.append(materials[mat])
    mat = np.zeros(len(faces), np.int32)
    # A long white strand wraps the entire southeastern lobe.
    # Blend fine sand into grass over a few metres so the strand has no polygonal border.
    edge_sand = 17 + 2.8 * np.sin(13 * ang) + 1.2 * np.sin(27 * ang) - pool
    extent = np.minimum((ang + 2.29) * 51, (-0.23 - ang) * 51)
    sand_weight = np.clip(np.minimum(np.minimum(edge_sand, extent), pool + 12) / 5 + 0.45, 0, 1)
    sand_weight = sand_weight**2 * (3 - 2 * sand_weight)
    attr = ob.data.attributes.new("strand", type="FLOAT", domain="POINT")
    attr.data.foreach_set("value", np.pad(sand_weight.ravel().astype(np.float32), (0, len(pts) - x.size)))
    graph = materials["moss"].node_tree
    sh = graph.nodes.get("Principled BSDF")
    ramp = sh.inputs[0].links[0].from_socket
    value = graph.nodes.new("ShaderNodeAttribute")
    value.attribute_name = "strand"
    mix = graph.nodes.new("ShaderNodeMixRGB")
    mix.inputs[2].default_value = (0.94, 0.85, 0.7, 1)
    graph.links.new(value.outputs["Fac"], mix.inputs[0])
    graph.links.new(ramp, mix.inputs[1])
    graph.links.new(mix.outputs[0], sh.inputs[0])
    mat[: x.size] = np.where(t > 0.964, 0, np.where((edge < 0.72) & (sand_weight < 0.02), 3, 1)).ravel()
    mat[: x.size][((x < -59) & (t < 0.964)).ravel()] = 2
    ob.data.polygons.foreach_set("material_index", mat)
    # Close the small central aperture at grade.
    cap = Work("Crown")
    cap.disc("moss", (0, 0, -0.28), 0.36, 0.28)
    cap.finish()
    m = Work("Dislocated columns")
    rng = Random(519)
    u = rng.uniform
    for i in range(284):
        j = rng.randrange(n)
        s = u(0.52, 1)
        length = u(26, 89) * (1.4 - 0.47 * s)
        start = -56 * (1 - s) - u(0, 26)
        rad = u(3, 12)
        m.rod(
            "basalt" if i % 4 else "tuff",
            [
                (xx[j] * s * k, yy[j] * s * k, start - length * l)
                for k, l in [(1, 0), (0.985, 0.37), (0.89, 0.87), (0.84, 1)]
            ],
            [rad, rad * 0.95, rad * 0.55, rad * 0.18],
            6,
            smooth=False,
        )
    m.finish()
    pool_surface()


def pool_surface():
    group("02 · Azure Dragon")
    mat = paint("lagoon", (0.06, 0.4, 0.36), 0.19, 0.16, grain=0.62, bump=0.128)
    graph = mat.node_tree
    col = graph.nodes.new("ShaderNodeVertexColor")
    col.layer_name = "Depth"
    col.location = (-300, 430)
    shader = graph.nodes.get("Principled BSDF")
    graph.links.new(col.outputs[0], shader.inputs["Base Color"])
    shader.inputs["Transmission Weight"].default_value = 0.22
    shader.inputs["IOR"].default_value = 1.333
    yy, xx = np.mgrid[-151:158:0.7, 29:159:0.7]
    x, y = xx.ravel(), yy.ravel()
    dist, pool, ang = water(x, y)
    ids = np.arange(len(x) - xx.shape[1])
    ids = ids[ids % xx.shape[1] != xx.shape[1] - 1]
    k = ids + xx.shape[1]
    faces = np.stack((ids, ids + 1, k + 1, k), 1)
    faces = faces[np.min(dist[faces], 1) < 1.5]
    z = LEVEL + 0.024 * np.sin(x * 1.4 + y * 1.2) * np.cos(y * 0.48 - x * 0.32)
    ob = geom("Connected spring, river and bathing pool", np.stack((x, y, z), 1), faces, "lagoon")
    colors = ob.data.color_attributes.new(name="Depth", type="FLOAT_COLOR", domain="POINT")
    t = np.clip(-dist[:, None] / np.where(pool[:, None] < -0.5, 17, 10), 0, 1)
    rgb = np.array([0.255, 0.718, 0.53]) * (1 - t) + np.array([0.011, 0.176, 0.204]) * t
    colors.data.foreach_set("color", np.column_stack((rgb, np.ones(len(x)))).astype(np.float32).ravel())
    m = Work("Current and lip")
    for i in range(103):
        y = 134 - i * 1.69
        s = sin(i * 7.952) * 0.63
        m.rod(
            "celadon",
            [(axis(v) + width(v) * s, v, LEVEL + 0.017) for v in [y - j * 0.33 for j in range(9)]],
            [0.007 + 0.05 * sin(j * pi / 8) for j in range(9)],
            4,
        )
    for i in range(4):
        m.ring(
            "celadon", (114, 139, LEVEL + 0.021), 1.63 + i * 0.96, 0.06, n=40, arc=(0.67 * i, 3.45 + 0.67 * i)
        )
    m.finish()
    for j in range(7):
        a = tau * j / 7
        place(
            "storm_blocks_lod1",
            114 + 11 * cos(a),
            144 + 5 * sin(a),
            -0.9,
            a,
            2 + (j % 3) * 0.6,
            KIT.parent / "iso",
        )


def garden():
    group("03 · Regeneration shelf")
    paint("leaf", (0.091, 0.31, 0.078), 0.45, grain=3)
    paint("reed", (0.39, 0.52, 0.116), 0.54, grain=2)
    paint("lotus", (0.93, 0.315, 0.39), 0.35, emit=0.12)
    rng = Random(218)
    u = rng.uniform
    m = Work("Submerged gravel sill")
    for i in range(365):
        a = tau * i / 365
        if -2.05 < a - tau < -0.61 or 1.32 < a < 1.98:
            continue
        x, y = shore(a, 0.816 + u(-0.012, 0.012))
        m.ball("ash", (x, y, LEVEL - 0.44), (u(0.39, 0.86), 0.68, u(0.31, 0.66)), 8)
    m.finish()
    # The ring is porous, with a break for the beach and another for the inflow.
    m = Work("Rush crowns")
    for i in range(916):
        a = u(-pi, pi)
        if -2.2 < a < -0.34 or 1.29 < a < 1.86:
            continue
        x, y = shore(a, u(0.83, 1.08))
        z = float(ground(x, y)) - 0.11
        for j in range(8):
            b = u(0, tau)
            h = u(0.45, 1.97) + max(0, LEVEL - z)
            r = u(0.12, 0.91)
            m.rod(
                "reed" if j % 3 == 0 else "leaf",
                [(x + r * cos(b) * t * t, y + r * sin(b) * t * t, z + t * h) for t in (0, 0.72, 1)],
                [0.072, 0.057, 0.006],
                3,
            )
    m.finish()
    m = Work("Floating leaves and lotus")
    for i in range(115):
        a = u(-pi, pi)
        if -2.1 < a < -0.54:
            continue
        x, y = shore(a, u(0.64, 0.88))
        for j in range(12):
            xx, yy = x + u(-1.52, 1.52), y + u(-1.7, 1.7)
            z = LEVEL + u(0.028, 0.075)
            r = u(0.12, 0.37)
            m.ball("leaf" if j % 3 else "reed", (xx, yy, z), (r, r, 0.029), 10)
            if j == 0:
                m.rod("leaf", [(xx, yy, z - 0.55), (xx, yy, z + 0.21)], 0.019, 5)
                for k in range(10):
                    b = tau * k / 10
                    m.rod(
                        "lotus" if i % 2 else "bone",
                        [
                            (xx, yy, z + 0.16),
                            (xx + 0.14 * cos(b), yy + 0.14 * sin(b), z + 0.21),
                            (xx + 0.22 * cos(b), yy + 0.22 * sin(b), z + 0.37),
                        ],
                        [0.025, 0.085, 0.004],
                        6,
                    )
                m.ball("gilt", (xx, yy, z + 0.27), 0.071, 8)
    m.finish()
    for i in range(78):
        a = i * tau / 78
        if -2.19 < a - tau < -0.29 or 1.32 < a < 1.89:
            continue
        x, y = shore(a, u(1.06, 1.14))
        place("sedge_lod1", x, y, float(ground(x, y)) - 0.07, u(0, tau), u(1, 2.4), KIT.parent / "mori")
