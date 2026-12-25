"""The second castle studies. Gilt roof crowns, chalk battlements and a cataract."""

from math import tau, pi, cos, sin, atan2, hypot
from random import Random
from atelier import Work, group, paint, place, materials


def needle(m, u, x, y, z, w, h, material="crag"):
    # Uneven joints run down the entire length of a spire.
    n = 11
    radius = [u(0.68, 1.21) for _ in range(n)]
    dx, dy = u(-0.35, 0.35), u(-0.35, 0.35)
    levels = (0, 0.17, 0.28, 0.41, 0.6, 0.68, 0.79, 0.88, 0.97, 1)
    rows = []
    for j, t in enumerate(levels):
        row = []
        for i, k in enumerate(radius):
            a = i * tau / n
            r = k * (1 - t**1.55) ** 0.74 * u(0.86, 1.12) + 0.026
            row.append(
                (x + w * (r * cos(a) + dx * t), y + w * (r * sin(a) + dy * t), z + h * (t + u(-0.029, 0.029)))
            )
        rows.append(row)
    m.loft(material, rows[::-1] if h < 0 else rows, False)


def cliffs():
    group("04 · Torn foundations")
    paint("crag", (0.084, 0.095, 0.151), 0.78, grain=0.32, bump=0.93)
    paint("violet", (0.129, 0.136, 0.224), 0.74, grain=0.43, bump=0.85)
    m = Work("Suspended teeth")
    u = Random(771).uniform
    for i in range(538):
        a = i * 2.4
        t = u(0.12, 1) ** 0.53
        r = t / (abs(cos(a)) ** 3 + abs(sin(a)) ** 3) ** (1 / 3)
        needle(
            m,
            u,
            169 * r * cos(a),
            190 * r * sin(a),
            -6 - 48 * (1 - t),
            u(6, 19),
            -u(47, 114) * (1.35 - 0.71 * t),
        )
    for j in range(19):
        needle(m, u, u(-27, 27), u(-25, 25), -90, u(13, 33), -u(55, 102))
    m.finish()
    group("05 · Northern peaks and dry hills")
    m = Work("Mountain garden")
    for x, y, w, h in [
        (-103, 120, 25, 67),
        (-78, 138, 15, 58),
        (-53, 143, 14, 41),
        (82, 147, 19, 51),
        (107, 162, 14, 67),
        (126, 151, 14, 81),
        (144, 138, 17, 66),
        (157, 92, 12, 49),
        (-154, 53, 11, 24),
        (-151, -92, 10, 29),
        (-96, -113, 9, 16),
    ]:
        for j in range(28):
            a = j * 2.4
            r = u(0, 1.18)
            xx, yy = x + w * r * cos(a), y + w * r * sin(a)
            if yy > 119 and 101 < xx < 128 and yy < 155:
                continue
            needle(
                m,
                u,
                xx,
                yy,
                -3,
                u(0.14, 0.64) * w,
                h * u(0.55, 1.22) * (1 - 0.57 * r),
                "violet" if j % 3 else "crag",
            )
    for s in (-1, 1):
        for j in range(53):
            x = u(9.4, 36) * s
            y = u(21, 64) if abs(x) > 31 else u(17, 23)
            needle(m, u, x, y, -0.7, u(2.3, 6), u(5, 12), "violet")
    needle(m, u, 108, 158, -2, 11.6, 63, "crag")
    m.finish()
    group("06 · Cascade")
    paint("foam", (0.56, 0.89, 0.87), 0.17, emit=0.55)
    m = Work("Veil of the Dragon")
    for i in range(65):
        x = 107 + u(-2.82, 2.82)
        y = u(-0.5, 0.4)
        path = [
            (x + 0.18 * sin(j * 0.54 + i), 151 + y - 9 * t**0.63, 52.8 - 52.91 * t**1.48)
            for j, t in enumerate([k / 21 for k in range(22)])
        ]
        m.rod("foam" if i % 4 == 1 else "cascade", path, [u(0.033, 0.203) for _ in path], 5)
    for i in range(152):
        r = u(0.11, 0.64)
        m.ball(
            "foam", (107 + u(-3, 3), 141 + u(-1.8, 1.8), u(-0.5, 0.45)), (r, 1.1 * r, r * u(0.52, 1.72)), 8
        )
    m.finish()


def lacquer():
    group("07 · Axis of tribute")
    paint("porcelain", (0.77, 0.716, 0.583), 0.48, grain=0.94, bump=0.15)
    paint("terrace", (0.61, 0.584, 0.53), 0.67, grain=0.32, bump=0.41)
    paint("cinnabar", (0.56, 0.023, 0.019), 0.39)
    m = Work("Sanctuary inlay")
    for i in range(-10, 10):
        for j in range(-35, 5):
            m.box("porcelain", (i + 0.5) * 4, (j + 0.5) * 4, 0.26, 3.974, 3.974, 0.31)
    for s in (-1, 1):
        for x in (4.1, 25):
            m.box("cinnabar", x * s, -65, 0.57, 0.58, 148, 0.022)
        for y in (-115, -50, -32, 0, 11):
            m.box("cinnabar", s * 21, y, 0.57, 33.96, 0.62, 0.025)
        for x, y in [(25, -32), (25, -115), (4.1, -50)]:
            m.box("cinnabar", s * x, y, 0.6, 5, 5, 0.026)
            m.box("porcelain", s * x, y, 0.628, 3.63, 3.63, 0.021)
    for j in range(26):
        m.box("ash", 0, 5.51 + j * 0.409, 0.54, 10.7, 0.59, 0.34 + j * 0.337)
        for s in (-1, 1):
            m.box("stone", s * 5.52, 5.51 + j * 0.409, 0.53, 0.54, 0.61, 0.71 + j * 0.337)
    m.box("ash", 0, 18.05, 0, 16.1, 5.7, 9.631)
    m.box("slate", 0, 42, 0, 64, 43, 9.32)
    m.box("porcelain", 0, 42, 9.32, 64.36, 43.42, 0.31)
    m.box("cinnabar", 0, -160, 0.56, 5, 42, 0.028)
    m.box("terrace", 0, -170, -1, 95, 59, 1.47)
    for s in (-1, 1):
        m.box("cinnabar", s * 26, -169, 0.48, 41.6, 1.01, 0.025)
        for y in (-180, -156):
            m.box("ink", s * 22, y, 0.48, 5, 5, 2.58)
            m.rod("oxblood", [(s * 22, y, 2.95), (s * 22, y, 12.25)], [1.9, 0.81], 5, smooth=False)
            m.disc("brass", (s * 22, y, 12.22), 1.04, 0.23, n=6)
    m.finish()
    m = Work("Stone curtain")
    west = [
        (-142, 140),
        (-163, 100),
        (-163, 71),
        (-173, 64),
        (-173, 24),
        (-154, 15),
        (-154, -23),
        (-167, -39),
        (-167, -66),
        (-148, -83),
        (-148, -113),
        (-127, -140),
        (-99, -140),
        (-99, -161),
        (-56, -161),
        (-56, -187),
        (-29, -187),
        (-20, -198),
        (-6, -198),
    ]
    for path in (west, [(6, -198), (20, -198), (29, -187), (48, -187), (48, -148), (42, -148), (42, -52)]):
        for (x, y), (a, b) in zip(path, path[1:]):
            l = hypot(a - x, b - y)
            angle = atan2(b - y, a - x)
            for z, w, h, mat in [(-4, 3.31, 10, "terrace"), (5.97, 3.88, 0.51, "porcelain")]:
                m.box(mat, (x + a) / 2, (y + b) / 2, z, l + 1.21, w, h, angle)
            for j in range(round(l / 3)):
                t = (j + 0.5) / round(l / 3)
                m.box("ash", x + t * (a - x), y + t * (b - y), 6.47, 1.62, 3.71, 0.67, angle)
    for j in range(20):
        m.box("stone", 0, -198 - j * 0.56, -10, 12, 0.58, 10.46 - j * 0.43)
    m.finish()
    # Tall curved standards enclose the crown like an open pair of mandibles.
    m = Work("Scrolls of the throne")
    for s in (-1, 1):
        for y in (34, 54):
            path = [
                (s * x, y, z)
                for x, z in [
                    (17, 32),
                    (23, 36),
                    (26, 44),
                    (26, 47),
                    (30, 49),
                    (31, 51),
                    (29, 53),
                    (25, 54),
                    (25, 56),
                    (30, 58),
                    (31, 62),
                    (31, 86),
                ]
            ]
            m.rod("gilt", path, [1.28, 1.24, 1.06, 1.13, 1.01, 0.79, 0.81, 1.21, 1.08, 0.92, 0.74, 0.009], 10)
            m.ring("gilt", (s * 28, y, 46.5), 2.41, 0.6, True, 40, (0, pi * 1.79))
            m.ring("brass", (s * 29, y, 34), 3.6, 0.61, True, 40, (0, pi * 1.86))
    m.rod("gilt", [(0, 86, 93), (0, 86, 108), (0, 86, 134)], [1, 0.51, 0.009], 12)
    m.finish()
    for s in (-1, 1):
        place("watch_corner", s * 56, -179, 0, 0, 1.73)
        place("watch_corner", s * 101, -138, 0, 0, 1.46)
        place("watch_corner", s * 42, -145, 0, 0, 1.32)
    paint("gold tile", (0.86, 0.475, 0.093), 0.35, 0.52, grain=2.7, bump=0.11)
    paint("gold roll", (0.95, 0.68, 0.19), 0.266, 0.62)
    from atelier import cache

    for name, parts in cache.items():
        if name.startswith(
            (
                "audience_hall",
                "bell_tower",
                "gallery",
                "moon_gate",
                "plaster_wall",
                "earthen_wall",
                "watch_corner",
            )
        ):
            for part in parts:
                mat = part.materials[0].name.split(".")[0]
                if mat in ("tile", "patina"):
                    part.materials[0] = materials["gold tile" if mat == "tile" else "gold roll"]


def island_pavilion():
    group("19 · Gallery of the shallows")
    m = Work("Raised galleries")
    for i in range(3):
        y = -83 + 6 * i
        place("gallery", 56, y, 0.72, pi / 2)
        for s in (-1, 1):
            x = 56 + s * 1.51
            m.rod("oxblood", [(x, y, -4), (x, y, 0.82)], 0.22, 10)
    m.finish()
    place("water_pavilion", 56, -91, -2.85, pi / 2, 1.19)
    place("gallery", 56, -100, 0.72, pi / 2)
    place("water_pavilion", 56, -109, -2.85, pi / 2, 1.19)
    m = Work("Spurs above the eastern pool")
    u = Random(718).uniform
    for i in range(35):
        a = u(0, 1)
        x, y = 45 + a * 8, -38 + u(-7, 7)
        needle(m, u, x, y, -1, u(2, 6), u(5, 23), "crag")
    m.finish()
