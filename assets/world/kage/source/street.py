"""Repeatable bays run along X. Street datum is the top of the paving."""

from math import cos, sin
from functools import partial
from frame import Court, steps


def cap(m, width, depth, z, h):
    # Unflared end cuts share a profile across a run, leaving the skyline to the turrets.
    for s in (-1, 1):

        def path(x):
            return [(x, s * t * depth, z + h * (1 - t) ** 1.75) for t in steps(3 if m.far else 7)]

        a = path(-width / 2)
        b = path(width / 2)
        for i in range(len(a) - 1):
            points = [a[i], b[i], b[i + 1], a[i + 1]]
            m.face("tile", points if s == 1 else points[::-1])
            m.face("timber", [(x, y, z - 0.125) for x, y, z in (points[::-1] if s == 1 else points)])
        if not m.far:
            n = round(width / 0.25)
            for i in range(n):
                m.rod("tile", path(width * ((i + 0.5) / n - 0.5)), 0.057, 6, 1.6)
        m.box("patina", 0, s * depth, z - 0.17, width, 0.154, 0.191)
        m.box("bronze", 0, s * (depth + 0.081), z - 0.103, width, 0.028, 0.02)
        for x in [-width / 2 + 0.06, width / 2 - 0.06]:
            m.rod("timber", [(u, v, w - 0.075) for u, v, w in path(x)], 0.095, 6)
    m.box("patina", 0, 0, z + h - 0.08, width, 0.26, 0.22)


def gallery(m):
    m.box("stone", 0, 0, 0, 6, 3.7, 0.27, bevel=0.035)
    for s in [-1, 1]:
        for x in (-1.5, 1.5):
            m.post(x, s * 1.45, 0.27, 3.21, 0.151)
            m.bracket(x, s * 1.45, 2.96, 0.72)
            if s == 1:
                m.box("timber", x, 0, 3.45, 0.23, 4.21, 0.21)
                m.box("lacquer", x, 0, 3.64, 0.24, 0.24, 1.01)
        m.box("timber", 0, s * 1.45, 3.36, 6, 0.32, 0.23)
        if s == 1:
            for z in (0.55, 0.96, 1.15):
                m.box("lacquer", 0, s * 1.45, z, 6, 0.11, 0.105)
    cap(m, 6, 2.4, 3.67, 1.04)


def wall(m, earth):
    for j in range(2):
        n = 1 if m.far else 4 + j
        for i in range(n):
            m.box(
                "stone",
                6 * ((i + 0.5) / n - 0.5),
                0,
                j * 0.345,
                6 / n - 0.01,
                1.21 - 0.1 * j,
                0.345,
                0.72 + 0.16 * cos(i * 72 + j),
                0.028,
            )
    if earth:
        n = 3 if m.far else 16
        for i in range(n):
            m.box(
                "earth",
                0,
                0,
                0.69 + i * 2.58 / n,
                6,
                0.99 - i * 0.33 / n,
                2.58 / n,
                0.88 + 0.093 * cos(i * 2.41),
                0.006,
            )
    else:
        m.box("plaster", 0, 0, 0.69, 6, 0.61, 2.58)
        for x in (-2.25, -0.75, 0.75, 2.25):
            m.box("lacquer", x, 0, 0.69, 0.18, 0.75, 2.51)
        for z in (0.69, 2.81):
            m.box("timber", 0, 0, z, 6, 0.76, 0.21)
    m.box("timber", 0, 0, 3.03, 6, 0.9, 0.29)
    cap(m, 6, 0.79, 3.31, 0.42)


def inuyarai(m):
    for i in (-1.77, 0, 1.77):
        m.rod("timber", [(i, 0.22, 0), (i, 0.22, 0.94)], 0.046)
    for y, z in ((0.17, 0.86), (-0.095, 0.52), (-0.23, 0.095)):
        m.rod("bamboo", [(-2, y, z), (2, y, z)], 0.043)
    n = 19 if m.far else 39
    for j in range(n):
        x = 4 * ((j + 0.5) / n - 0.5)

        def at(t):
            return (x, -0.308 + 0.49 * t**2, t * 0.942)

        m.rod("bamboo", [at(t) for t in steps(4 if m.far else 11)], 0.029, 7, 0.81 + 0.14 * sin(j * 25.7))
        if not m.far:
            for t in (0.103, 0.55, 0.913):
                m.rod("timber", [at(t - 0.019), at(t + 0.019)], 0.034, 8)
                _, y, z = at(t)
                for s in (-1, 1):
                    m.rod(
                        "timber",
                        [
                            (x + 0.038 * s, y + 0.098, z - 0.053),
                            (x, y - 0.034, z),
                            (x - 0.038 * s, y + 0.098, z + 0.053),
                        ],
                        0.009,
                        5,
                    )


def drain(m, covered):
    m.box("stone", 0, 0, -0.49, 4, 0.78, 0.154, 0.48)
    for s in (-1, 1):
        for j in range(4):
            m.box("stone", j - 1.5, 0.307 * s, -0.35, 0.997, 0.19, 0.35, 0.88 + 0.1 * sin(j * 4), 0.016)
            if covered:
                m.box("stone", j - 1.5, 0.196 * s, -0.17, 0.992, 0.07, 0.073, 0.56)
    if covered:
        # Centre weep slots are physical openings. Caps have their own material group.
        for i in range(8):
            x = -1.75 + i * 0.5
            for s in (-1, 1):
                m.box("fieldstone", x, 0.116 * s, -0.095, 0.489, 0.182, 0.095, 0.96, 0.009)
                m.box("fieldstone", x + 0.16 * s, 0, -0.095, 0.169, 0.05, 0.095, 0.96, 0.004)


def path(m):
    for j in range(6):
        n = 3 + j % 2
        for i in range(n):
            m.box(
                "stone",
                4 * ((i + 0.5) / n - 0.5),
                (j - 2.5) * 2 / 3,
                -0.19,
                4 / n - 0.01,
                2 / 3 - 0.01,
                0.19,
                0.65 + 0.18 * cos(i * 7 + j * 4),
                0.012,
            )


def rill(m):
    m.box("timber", 0, 0, 0.32, 4, 0.46, 0.081)
    m.box("spring", 0, 0, 0.403, 4, 0.35, 0.079)
    for s in (-1, 1):
        m.box("timber", 0, 0.204 * s, 0.401, 4, 0.067, 0.19)
        m.box("stone", 1.34 * s, 0, 0, 0.35, 0.55, 0.32, bevel=0.036)
        if not m.far:
            m.box("patina", 1.34 * s, 0, 0.29, 0.08, 0.51, 0.135)


def kabata(m):
    # Raised source, washing trough, then settling pond. Stone partitions have lower spill lips.
    for s in (-1, 1):
        for x in (-2.31, 2.31):
            m.post(x, 1.47 * s, 0, 2.98, 0.14)
            m.bracket(x, 1.47 * s, 2.55, 0.62)
        m.box("timber", 0, 1.47 * s, 2.91, 5.41, 0.23, 0.19)
    m.roof(3.28, 2.37, 3.08, 1.45, 0.99)
    m.box("stone", 0, 0, 0, 4.26, 2.34, 0.15, 0.51, 0.027)
    for i in range(3):
        x = 1.36 * (i - 1)
        level = 0.86 - i * 0.22
        m.box("spring", x, 0, 0.15, 1.24, 1.98, level - 0.15)
        for s in (-1, 1):
            m.box("stone", x, s * 1.073, 0.15, 1.36, 0.17, level + 0.016, 0.94, 0.021)
            m.box("stone", x + 0.68, s * 0.595, 0.15, 0.123, 0.81, level + 0.016, 0.84, 0.021)
        m.box("stone", x + 0.68, 0, 0.15, 0.123, 0.38, level - 0.182, 0.67, 0.008)
        m.box("spring", x + 0.69, 0, level - 0.024, 0.167, 0.36, 0.023)
        m.box("spring", x + 0.762, 0, level - 0.224, 0.023, 0.36, 0.219)
    m.box("stone", -2.04, 0, 0.15, 0.124, 1.98, 0.86, 0.87, 0.01)
    m.box("timber", -2.11, 0, 0.98, 0.18, 0.23, 0.41)
    m.rod("bamboo", [(-2.88, 0, 1.54), (-1.41, 0, 1.29)], 0.082, 14)
    m.rod("void", [(-1.405, 0, 1.29), (-1.398, 0, 1.289)], 0.064, 14)
    m.rod("spring", [(-1.4, 0, 1.24), (-1.34, 0, 1.16), (-1.29, 0, 0.85)], [0.032, 0.025, 0.017], 8)
    for j in range(8):
        m.box("timber", -1.13 + 0.31 * j, -1.45, 0.12, 0.296, 0.61, 0.107, 0.96 + 0.21 * cos(j), 0.009)
    for i in (-0.92, 0.92):
        m.box("stone", i, -1.45, 0, 0.29, 0.55, 0.12)


def lantern(m):
    m.box("stone", 0, 0, 0, 0.58, 0.58, 0.14, 0.75, 0.023)
    m.box("timber", 0, 0, 0.14, 0.32, 0.32, 0.61)
    m.box("patina", 0, 0, 0.71, 0.46, 0.46, 0.09)
    m.box("ember", 0, 0, 0.79, 0.338, 0.338, 0.54)
    for x in (-0.174, 0.174):
        for y in (-0.174, 0.174):
            m.box("timber", x, y, 0.79, 0.046, 0.046, 0.55)
    if not m.far:
        for h in (0.87, 1.21):
            m.box("bronze", 0, 0, h, 0.37, 0.37, 0.022)
        for s in (-1, 1):
            m.ring("patina", 0, 0.176 * s, 1.05, 0.122, 0.016)
    m.box("lacquer", 0, 0, 1.32, 0.43, 0.43, 0.085)

    class Hood(Court):
        # One-tenth scale tilework with the same world-space texel density.
        def face(self, mat, pts, *args, **kwargs):
            m.face(mat, [(x / 10, y / 10, 1.41 + z / 10) for x, y, z in pts], *args, **kwargs)

    Hood(m.name).roof(3.6, 3.6, 0, 2.35, 1.78, 0.65)


STREET = dict(
    court_lantern=lantern,
    gallery=gallery,
    earthen_wall=partial(wall, earth=True),
    plaster_wall=partial(wall, earth=False),
    inuyarai=inuyarai,
    sokko_open=partial(drain, covered=False),
    sokko_crossing=partial(drain, covered=True),
    court_paving=path,
    spring_rill=rill,
    kabata=kabata,
)
