"""Ritual furnishings, pierced lintels and a guardian carved from obsidian."""

from math import cos, sin, pi, tau
from random import Random
from atelier import Work, paint, light, group, camera, sky, place, groups


def candle(m, x, y, z, s=1, lit=True):
    m.rod(
        "brass",
        [(x, y, z + s * t) for t in (0, 0.05, 0.137, 0.179, 1.08, 1.13, 1.18, 1.32)],
        [s * r for r in (0.192, 0.194, 0.078, 0.024, 0.021, 0.12, 0.047, 0.052)],
        12,
    )
    m.ring("gilt", (x, y, z + 0.96 * s), 0.103 * s, 0.015 * s, True, 22, stretch=1.63)
    m.disc("brass", (x, y, z + 1.29 * s), 0.178 * s, 0.049 * s, n=14)
    m.disc("bone", (x, y, z + 1.34 * s), 0.036 * s, 0.259 * s, n=10)
    m.rod("flame", [(x, y, z + s * t) for t in (1.59, 1.65, 1.782)], [0.011 * s, 0.031 * s, 0.002 * s])
    if lit:
        light("Wick", (x, y, z + 1.68 * s), (1, 0.45, 0.129), 13 * s * s, 0.115 * s)


def fret(m, y, z, w):
    m.box("blackwood", 0, y, z + 1.24, 2 * w, 0.24, 0.37)
    for s in (-1, 1):
        pts = [(s * w * t, y, z + 1.26 - 1.94 * t**7) for t in [i / 24 for i in range(25)]]
        m.rod("brass", pts, 0.085)
        m.rod("gilt", [(x, y, z - 0.13) for x, y, z in pts], 0.031)
        for k in range(4):
            m.rod(
                "brass",
                [
                    (
                        s * w * (0.024 + j * 0.015),
                        y - 0.13,
                        z + 0.57 + 0.54 * cos(j * 0.197 + k * 0.72) - 0.87 * (j / 61) ** 7,
                    )
                    for j in range(61)
                ],
                0.026,
                6,
            )
        for i in range(5):
            a = i / 5
            x = s * (0.085 + a) * w
            h = z + 0.61 - 1.16 * a**6
            m.ring("brass", (x, y, h), w * 0.095, 0.053, True, 28, stretch=1.13 + 0.84 * a**3)
            m.ring("gilt", (x, y, h + 0.073), w * 0.067, 0.018, True, 24, stretch=1.05)
        m.rod("brass", [(s * w, y, z - 1.34), (s * w, y, z + 1.46)], 0.114)
        m.rod("gilt", [(s * w * 0.965, y, z - 0.63), (s * w * 0.965, y, z - 1.65)], [0.047, 0.008])
        m.rod("oxblood", [(s * w * 0.965, y, z - 1.49), (s * w * 0.965, y, z - 1.98)], [0.067, 0.121])


def gallery():
    import guardians
    from crown import needle
    from chambers import runner

    group("01 · Southern door")
    skygraph, bg = sky((0.063, 0.33, 0.31))
    noise = skygraph.nodes.new("ShaderNodeTexNoise")
    noise.inputs["Scale"].default_value = 5.7
    noise.inputs["Distortion"].default_value = 1.36
    skygraph.links.new(skygraph.nodes.new("ShaderNodeTexCoord").outputs["Normal"], noise.inputs[0])
    ramp = skygraph.nodes.new("ShaderNodeValToRGB")
    ramp.color_ramp.elements[0].color = (0.013, 0.091, 0.124, 1)
    ramp.color_ramp.elements[0].position = 0.31
    ramp.color_ramp.elements[1].color = (0.22, 0.71, 0.48, 1)
    ramp.color_ramp.elements[1].position = 0.65
    skygraph.links.new(noise.outputs[0], ramp.inputs[0])
    skygraph.links.new(ramp.outputs[0], bg.inputs[0])
    m = Work("Threshold")
    for i in range(18):
        m.box("blackwood", (i - 8.5) * 0.55, 8, -0.13, 0.539, 16, 0.13)
    runner(m, 0, 16, 3.67)
    m.box("ink", 0, 8, 8.38, 10, 16, 0.29)
    m.box("blackwood", 0, 16, 0, 10, 0.24, 8.48)
    for j in range(11):
        m.box("blackwood", j - 5, 8, 8.19, 0.124, 16, 0.2)
    for j in range(16):
        m.box("blackwood", 0, j, 8.06, 10, 0.17, 0.2)
    for s in (-1, 1):
        x = s * 4.74
        m.box("ink", x, 8, 0, 0.17, 16, 8.31)
        for j in range(6):
            y = 0.07 + j * 3.04
            m.rod("oxblood", [(s * 3.91, y, 0), (s * 3.91, y, 8.21)], 0.218, 16)
            for z in (0.21, 6.51, 7.23):
                m.disc("brass", (s * 3.91, y, z), 0.258, 0.074, n=14)
            if j < 5:
                for k in range(11):
                    m.box("oxblood", s * 4.56, y + 0.26 * k, 0.52, 0.125, 0.054, 5.86)
                for k in range(10):
                    m.box("oxblood", s * 4.55, y + 1.45, 1.1 + k * 0.49, 0.145, 2.87, 0.037)
                m.box("brass", s * 4.51, y + 1.49, 5.98, 0.17, 2.91, 0.05)
                candle(m, 2.62 * s, y + 0.71, 0, 1.09)
        for y in (-2, -6, -11, -16):
            candle(m, s * 3, y, 0)
    fret(m, 0.09, 6.78, 3.88)
    m.finish(bevel=0.012)
    group("02 · Outer court")
    m = Work("Sightline study")
    m.box("stone", 0, -26, -0.42, 86, 52, 0.42)
    for s in (-1, 1):
        m.box("oxblood", s * 2.41, -23, 0.003, 0.187, 46, 0.012)
        for j in range(6):
            m.box("oxblood", s * 11, -j * 7 - 0.51, 0.003, 22, 0.146, 0.013)
    paint("crag", (0.062, 0.085, 0.112), grain=0.64)
    paint("verde", (0.042, 0.15, 0.128), 0.27, 0.62, grain=3)
    u = Random(67).uniform
    for j in range(109):
        x = u(-35, 35)
        needle(m, u, x, -46 + u(-3, 3), -0.28, u(1, 4), u(2.2, 9.65))
    m.box("ash", 0, -51, 0, 94, 4, 10)
    for i in range(-8, 9):
        place("plaster_wall_lod1", i * 6, -51, 10)
    for x in (-18, 18):
        place("watch_corner_lod1", x, -50, 10)
    m.finish()
    guardians.kirin()
    for ob in groups["31 · Kirin awaits"].objects:
        if not ob.parent:
            ob.location.y -= 17
            ob.location.z -= 0.53
    group("03 · Daylight")
    light("Morning", (12, 21, 28), (1, 0.81, 0.52), 4.3, 0.16, (0, -15, 0), True)
    light("Door", (0, -2, 4), (0.58, 0.92, 1), 670, 4, (0, 6, 1))
    light("Sconce reflection", (0, 5, 5), (1, 0.52, 0.26), 258, 4, (0, 0, 7))
    camera("threshold", (0, 12.8, 1.57), (0, -3, 4.98), 24)


def beast(m):
    # Wing vanes fold about a blank mask. The body is a stack of blade-like plates.
    for s in (-1, 1):

        def rib(pts, r, mat="ink"):
            m.rod(mat, [(s * x, y, z) for x, y, z in pts], r, 8, smooth=False)

        for i in range(10):
            t = i / 9
            rib(
                [
                    (0.52, 8.86, 5.61),
                    (1.72, 9.15, 7.66),
                    (2.1 + t * 1.42, 9, 6.47),
                    (2.27 + 1.47 * t, 8.84, 4.47),
                    (1.62 + 1.95 * t, 8.01, 1.91 + 1.34 * t),
                ],
                [0.226, 0.239, 0.323, 0.26, 0.009],
            )
            rib(
                [
                    (1.71, 8.88, 7.68),
                    (2.1 + t * 1.42, 8.68, 6.47),
                    (2.27 + 1.47 * t, 8.6, 4.47),
                    (1.62 + 1.95 * t, 8.01, 1.91 + 1.34 * t),
                ],
                [0.04, 0.051, 0.021, 0.007],
                "oxblood",
            )
        rib(
            [(0.12, 8.49, 6.42), (0.55, 8.48, 7.22), (0.58, 8.51, 7.89), (0.26, 8.53, 8.43)],
            [0.228, 0.19, 0.1, 0.008],
        )
        rib([(0.17, 8.36, 6.46), (0.77, 8.42, 6.93), (1, 8.47, 7.73)], [0.18, 0.12, 0.005])
        rib([(0.06, 7.978, 6.44), (0.329, 8.039, 6.57), (0.48, 8.1, 6.78)], [0.015, 0.041, 0.004], "ember")
        rib([(0.47, 8.51, 5.63), (1.31, 8.1, 5.73), (1.91, 7.71, 6.22)], [0.42, 0.4, 0.006])
        rib([(0.51, 8.58, 3.38), (1.3, 7.81, 3.84), (1.48, 7.48, 2.02)], [0.53, 0.55, 0.39])
        rib([(1.06, 8.62, 5.65), (1.63, 8.47, 4.69), (1.39, 7.69, 3.77)], [0.411, 0.274, 0.27])
        for i in range(4):
            x = 1.1 + 0.21 * i
            rib([(x, 7.48, 2.18), (x, 7.06, 2.02), (x, 6.76, 1.81)], [0.161, 0.122, 0.004], "brass")
        for i in range(6):
            z = 3.24 + i * 0.42
            rib(
                [(0, 7.72, z), (0.71, 8.03, z + 0.27), (0.85 + 0.083 * i, 8.48, z + 0.69)],
                [0.116, 0.251, 0.008],
            )
    m.rod(
        "ink",
        [(0, 8.69, z) for z in (1.71, 3.4, 4.51, 5.62, 6.27, 6.92)],
        [1.19, 0.64, 0.76, 1.07, 0.43, 0.231],
        10,
    )
    m.rod(
        "ink", [(0, 8.36, z) for z in (5.93, 6.45, 6.94, 7.32)], [0.049, 0.451, 0.353, 0.015], 7, smooth=False
    )


def chamber():
    from chambers import shell

    sky((0.011, 0.028, 0.026))
    shell(8, 13, 11.6, 7)
    group("02 · The ordeal")
    m = Work("Votive circle")
    m.box("silk", 0, -3, 0.013, 11, 19, 0.029)
    for i in range(12):
        a = tau * i / 12
        for j in range(5):
            r = 0.91 + j * 1.067
            m.rod(
                "bone",
                [
                    (r * cos(a), -2 + r * sin(a), 0.056),
                    ((r - 0.27) * cos(a + pi / 12), -2 + (r - 0.27) * sin(a + pi / 12), 0.056),
                    (r * cos(a + pi / 6), -2 + r * sin(a + pi / 6), 0.056),
                ],
                0.031,
                5,
            )
        m.rod("bone", [(0, -2, 0.055), (5.28 * cos(a), -2 + 5.28 * sin(a), 0.055)], 0.024, 5)
    for j in range(7):
        m.box("ink", 0, 8.43, j * 0.265, 10.64 - j * 0.74, 7.77 - 0.668 * j, 0.268)
        m.box("oxblood", 0, 6.58 + j * 0.17, 0.02 + j * 0.265, 2.35, 4.17 - 0.34 * j, 0.261)
    m.disc("oxblood", (0, 11.93, 5.73), 4.86, 0.22, True, n=96)
    for i in range(5):
        m.ring("ink", (0, 11.89, 5.73), 2.5 + 0.52 * i, 0.21, True, 96)
    beast(m)
    for s in (-1, 1):
        for j in range(10):
            candle(m, s * 5.16, -10 + j * 1.63, 0.05, 1.19)
        for j in range(8):
            x = (3.52 + 0.38 * j) * s
            m.rod(
                "oxblood",
                [
                    (x, 11.46, 0),
                    (x + 0.42, 11.37, 2.31),
                    (x - 0.33, 11.32, 3.72),
                    (x + 0.26, 11.3, 5.28),
                    (x - 0.23, 11.28, 7 + 1.54 * cos(j * 2.7)),
                ],
                [0.45, 0.4, 0.33, 0.166, 0.009],
            )
    m.box("slate", 0, -2, 0.06, 2.32, 2.32, 0.29)
    m.box("ink", 0, -2, 0.35, 1.98, 1.98, 0.16)
    for i in range(21):
        a = i * 2.41
        r = 0.69 * sin(i * 1.72)
        m.ball("ember", (0.71 * r * cos(a), -2 + 0.71 * r * sin(a), 0.5), (0.061, 0.083, 0.048), 8)
    fret(m, -1, 9.18, 6.76)
    # Incense threads split as the curls rise from the censer.
    fog = paint("incense", (0.71, 0.72, 0.69), emit=0.48)
    fog.node_tree.nodes.get("Principled BSDF").inputs["Alpha"].default_value = 0.086
    for j in range(6):
        m.rod(
            "incense",
            [
                (
                    0.22 * cos(j * 1.44) + 0.137 * sin(0.27 * i + j * 0.66) + 0.00039 * i * i,
                    -2 + 0.15 * sin(j + 0.18 * i),
                    0.54 + 0.063 * i,
                )
                for i in range(48)
            ],
            [0.009 + 0.0011 * i for i in range(48)],
            7,
        )
    m.finish(bevel=0.009)
    light("Incense", (0, -2, 0.79), (1, 0.17, 0.037), 118, 0.69)
    for s in (-1, 1):
        light("Hot edge", (3.12 * s, 9.82, 4.42), (1, 0.065, 0.009), 970, 3, (0, 8, 4.8))
        light("Clerestory", (s * 6, -0.28, 9.4), (0.14, 0.68, 0.6), 781, 4, (0, -2, 1.52))
    light("Steel", (1, 4, 8.81), (0.275, 0.56, 1), 715, 3, (0, 8, 5))
    camera("vigil", (-3.11, -11.55, 3.41), (0.35, 5.81, 4.88), 23)
