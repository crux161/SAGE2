"""Timber buildings and ceremonial fittings for the Court of the Hollow Moon."""

from math import pi, cos, tau
from frame import steps


def plinth(m, w, d, h, stairs=0):
    m.box("stone", 0, 0, -0.09, w + 0.26, d + 0.26, 0.24, 0.68, 0.045)
    m.box("stone", 0, 0, 0.14, w, d, h - 0.32, 0.7)
    m.box("stone", 0, 0, h - 0.2, w + 0.32, d + 0.32, 0.2, 1, 0.032)
    if not m.far:
        for s in [-1, 1]:
            for side, span in enumerate([w, d]):
                n = round(span / 1.5)
                for j in range(n):
                    u = span * ((j + 0.5) / n - 0.5)
                    t = (w if side else d) / 2 * s
                    a = span / n - 0.017
                    m.box(
                        "stone",
                        t if side else u,
                        u if side else t,
                        0.14,
                        0.08 if side else a,
                        a if side else 0.08,
                        h - 0.32,
                        0.81 + 0.12 * cos(j * 31.52),
                        0.014,
                    )
    if stairs:
        n = round(h / 0.17)
        for i in range(n):
            y = -d / 2 - 0.32 * (n - i)
            m.box("stone", 0, y, 0, stairs, 0.36, h * (i + 1) / n, 1, 0.023)
        for s in (-1, 1):
            x = s * (stairs / 2 + 0.095)
            m.rod("stone", [(x, -d / 2 - n * 0.32 - 0.09, 0.21), (x, -d / 2, h + 0.18)], 0.205, 8)
            for j in range(3):
                m.box("stone", x, -d / 2 - 0.16 * j * n, 0, 0.32, 0.34, h * (1 - j / 2) + 0.48, 0.88, 0.025)


def rail(m, x, y, z, length, side=False, shared=()):
    n = max(1, round(length / 1.55))
    for t in steps(n):
        if t in shared:
            continue
        a = (t - 0.5) * length
        u, v = (x, y + a) if side else (x + a, y)
        m.box("lacquer", u, v, z, 0.12, 0.12, 1.04)
        if not m.far:
            m.box("bronze", u, v, z + 0.99, 0.15, 0.15, 0.1, bevel=0.025)
    for level in [0.82] if m.far else [0.25, 0.67, 0.85]:
        m.box(
            "lacquer" if level > 0.7 else "timber",
            x,
            y,
            z + level,
            0.1 if side else length,
            length if side else 0.1,
            0.093,
        )


def room(m, w, d, z, h, bays, finish="glass", door=False):
    """Half spans to the column axis. Faces follow one winding around the hall."""
    for face in range(4):
        side = face % 2
        sign = 1 if face < 2 else -1
        span, depth = (d, w) if side else (w, d)
        count = max(1, round(d * 0.67)) if side else bays
        step = span * 2 / count

        def pos(u, v=0):
            return ((depth + v) * sign, u * sign) if side else (u * sign, -(depth + v) * sign)

        def beam(mat, u, v, a, width, deep, height):
            m.box(mat, *pos(u, v), z + a, deep if side else width, width if side else deep, height)

        for j in range(count):
            u = -span + step * j
            m.post(*pos(u), z, h - 0.32, min(0.245, 0.052 * h))
            m.bracket(*pos(u), z + h - 0.73, 0.9)
            if finish == "open":
                continue
            c = u + step / 2
            if door and not face and j == count // 2:
                # A deep empty recess, fitted with a circular transom.
                beam("void", c, -0.49, 0, step + 0.1, 0.16, h - 0.13)
                for s in (-1, 1):
                    beam("timber", c + s * (step / 2 - 0.12), -0.28, 0, 0.18, 0.48, h - 0.5)
                m.ring("bronze", c, -d + 0.38, z + h * 0.58, min(step * 0.32, h * 0.27), 0.047)
                continue
            beam(finish, c, -0.12, 0, step, 0.17, h - 0.21)
            if finish == "glass":
                beam("timber", c, 0, 0, step, 0.15, 0.85)
                for level in (0.84, h - 1.05):
                    beam("lacquer", c, 0.04, level, step, 0.14, 0.098)
                div = max(2, round(step / (0.61 if m.far else 0.185)))
                for i in range(1, div):
                    beam("timber", u + i * step / div, 0, 0.82, 0.062 if i % 4 else 0.101, 0.1, h - 1.39)
                if not m.far:
                    for level in (1.1, 1.31, h - 1.46, h - 1.27):
                        beam("timber", c, 0.048, level, step, 0.055, 0.047)
            elif not m.far:
                beam("timber", c, 0.01, h * 0.6, step * 0.44, 0.09, 0.83)
                for i in range(-2, 3):
                    beam("patina", c + i * step * 0.064, 0.07, h * 0.6, 0.079, 0.092, 0.83)
        for a, mat, width, height in [
            (0, "timber", 0.31, 0.14),
            (h - 0.91, "lacquer", 0.36, 0.19),
            (h - 0.72, "patina", 0.45, 0.13),
            (h - 0.36, "timber", 0.66, 0.26),
        ]:
            if a or finish != "open":
                beam(mat, 0, 0, a, span * 2 + 0.35, width, height)
        if not m.far:
            beam("bronze", 0, 0.25, h - 0.685, span * 2 + 0.42, 0.038, 0.026)
    m.box("timber", 0, 0, z + h - 0.23, 2 * w + 0.65, 2 * d + 0.65, 0.25)


def spire(m, z, h):
    m.rod(
        "patina", [(0, 0, z + h * u) for u in (0, 0.12, 0.24, 0.58, 1)], [0.33, 0.39, 0.17, 0.082, 0.005], 12
    )
    for j in range(2 if m.far else 6):
        t = z + h * (0.15 + 0.053 * j)
        m.rod("bronze", [(0, 0, t), (0, 0, t + 0.087)], [0.49 - 0.051 * j, 0.38 - 0.048 * j], 12)


def hall(m):
    plinth(m, 24, 14, 1.7, 5)
    room(m, 9, 4.8, 1.7, 5.7, 5, door=True)
    for s in (-1, 1):
        rail(m, 7.4 * s, -6.8, 1.7, 8.8)
        rail(m, s * 11.8, 0, 1.7, 13.6, True, (0,))
        for x in (3, 10):
            m.post(s * x, -6, 1.7, 5.44, 0.25)
            m.bracket(s * x, -6, 6.7)
    m.box("timber", 0, -6, 7.06, 21.3, 0.64, 0.31)
    m.roof(13.4, 8.3, 7.4, 3.5, 3.15)
    room(m, 7.4, 3.5, 7.56, 3.95, 5, "plaster")
    m.roof(10.5, 6, 11.51, 4.65, 3.8)
    # A dark medallion on a metal tablet above the stairs.
    m.box("patina", 0, -6.39, 5.79, 2.12, 0.21, 1.69, bevel=0.064)
    m.ring("bronze", 0, -6.52, 6.62, 0.63, 0.042)
    m.ring("bronze", 0, -6.52, 6.56, 0.37, 0.023, pi * 0.91, pi * 2.09)


def tower(m):
    plinth(m, 11, 11, 1.02, 3.1)
    z = 1.02
    for i, (r, h) in enumerate([(4.2, 5.7), (3.05, 6), (2.25, 6.4), (1.5, 5.5), (1.08, 7.1)]):
        finish = "open" if i == 4 else "plaster" if i in (1, 3) else "glass"
        room(m, r, r, z, h, 3 if i < 3 else 1, finish, i == 0)
        if i == 4:
            floor = z + 2.5
            # Bronze bell suspended from a transverse beam in the open belfry.
            m.box("timber", 0, 0, floor + 3.77, 2.42, 0.36, 0.32)
            m.rod("bronze", [(0, 0, floor + 3.09), (0, 0, floor + 3.82)], 0.083, 8)
            m.rod(
                "patina",
                [(0, 0, floor + a) for a in (1.32, 1.44, 1.58, 2.93, 3.17, 3.29)],
                [0.79, 0.78, 0.68, 0.56, 0.41, 0.16],
                24,
            )
            for a, r in ((1.36, 0.793), (1.64, 0.697), (2.71, 0.602), (2.82, 0.59)):
                m.rod("bronze", [(0, 0, floor + a), (0, 0, floor + a + 0.047)], r, 24)
        if i == 2:
            for s in (-1, 1):
                for k in range(-3, 4):
                    m.box("timber", k * 0.64, s * 2.41, z + 0.5, 0.17, 0.19, 5)
        z += h
        m.roof(r + 2.22 - i * 0.16, r + 2.22 - i * 0.16, z, 3.2 if i < 4 else 4, 2.75 - 0.22 * i, 0.22)
    spire(m, z + 4, 4.1)


def gate(m):
    for i in (-1, 1):
        x = 5 * i
        m.box("stone", x, 0, 0, 5.8, 7, 0.58, 0.81, 0.069)
        m.box("plaster", x, 0, 0.58, 5.26, 6.2, 5.17)
        for y in (-3.28, 3.28):
            for j in (-2.64, 0, 2.64):
                m.post(x + j, y, 0.57, 5.23, 0.29)
                m.bracket(x + j, y, 5.16)
            m.box("timber", x, y, 1.1, 5.49, 0.24, 0.23)
            m.box("lacquer", x, y, 4.6, 5.65, 0.29, 0.25)
            m.ring("patina", x, y * 1.067, 3, 1.24, 0.10)
        m.box("lacquer", x - i * 2.74, 0, 0.59, 0.19, 5.8, 4.78)
        if not m.far:
            for j in range(7):
                for k in range(6):
                    m.rod(
                        "bronze",
                        [(x - i * a, -2.4 + 0.8 * j, 1.1 + 0.69 * k) for a in [2.81, 2.93]],
                        [0.09, 0.054],
                    )
    m.box("timber", 0, 0, 5.23, 16.6, 7.4, 0.71)
    m.roof(10, 5.4, 5.92, 2.32, 2)
    room(m, 5.67, 2.66, 6, 4, 5)
    m.roof(8.3, 4.92, 10, 3.33, 2.72)


def residence(m):
    plinth(m, 16, 8, 0.68, 2.8)
    room(m, 6.4, 2.45, 0.68, 3.9, 5)
    for s in (-1, 1):
        rail(m, 4.9 * s, -3.73, 0.68, 5.56)
        m.post(7 * s, -3.52, 0.68, 3.8, 0.16)
        m.post(1.8 * s, -3.52, 0.68, 3.8, 0.16)
    m.box("lacquer", 0, -3.54, 4.22, 15, 0.25, 0.32)
    m.roof(9, 5.1, 4.58, 2.84, 1.65)


def archive(m):
    plinth(m, 7.4, 10, 1.19, 2.2)
    room(m, 3, 4.2, 1.19, 6.1, 3, "plaster", True)
    for z in (2.24, 4.5):
        m.box("timber", 0, 0, z, 6.15, 8.59, 0.16)
    m.roof(4.82, 5.89, 7.29, 3.35, 2.1, 0.65)


def pavilion(m):
    for i in (-1, 0, 1):
        for j in (-1, 0, 1):
            x, y = i * 3.6, j * 2.7
            m.post(x, y, -1.36, 4.39, 0.27)
            if not j:
                m.box("timber", x, 0, 2.6, 0.42, 7.3, 0.32)
        for z in (0.38, 2.25):
            m.box("lacquer", 0, i * 2.7, z, 8.61, 0.38, 0.32)
            m.box("lacquer", i * 3.6, 0, z + 0.26, 0.38, 6.62, 0.32)
    m.box("timber", 0, 0, 2.86, 10, 8, 0.36)
    room(m, 3.55, 2.63, 3.22, 3.89, 3, "open")
    rail(m, 0, 3.8, 3.22, 9.6)
    for s in (-1, 1):
        rail(m, s * 3.03, -3.8, 3.22, 3.54)
        rail(m, s * 4.8, 0, 3.22, 7.6, True, (0, 1))
    m.roof(5.95, 4.97, 7.11, 3.21, 2.42)
    spire(m, 10.32, 2.44)


def corner(m):
    plinth(m, 6.1, 6.1, 0.69, 0)
    room(m, 2.6, 2.6, 0.69, 4.16, 3, "plaster", True)
    m.box("timber", 0, 0, 4.83, 6.14, 6.14, 0.23)
    room(m, 2.6, 2.6, 5.06, 3.45, 3, "open")
    for s in (-1, 1):
        rail(m, 0, s * 2.92, 5.06, 5.84)
        rail(m, s * 2.92, 0, 5.06, 5.84, True, (0, 1))
    m.roof(4.58, 4.58, 8.51, 3.66, 2.62, 0.18)
    spire(m, 12.17, 2.82)


def screen(m):
    for s in (-1, 1):
        m.box("timber", 3.1 * s, 0, 0, 0.24, 0.31, 5.14)
        m.box("stone", 3.1 * s, 0, 0, 0.53, 0.84, 0.22, bevel=0.035)
        for j in range(2):
            x = s * (1.93 - 0.48 * j)
            m.ring("patina", x, 0, 2.45, 1.04 - 0.16 * j, 0.079, depth=2.1)
        for k in (1, -1):
            m.ring("bronze", s * 2.32, -0.07, 2.43 + 1.45 * k, 0.63, 0.041, depth=1.27)
        m.rod(
            "bronze",
            [(s * (0.68 + 0.44 * cos(t * tau)), 0, 0.21 + 4.53 * t) for t in steps(10 if m.far else 24)],
            0.055,
        )
    for z in (0.16, 4.76):
        m.box("lacquer", 0, 0, z, 6.36, 0.31, 0.22)
    m.ring("bronze", 0, -0.082, 2.49, 0.83, 0.083)
    m.ring("patina", 0, -0.083, 2.49, 0.54, 0.093)
    m.rod("patina", [(0, 0, 0.33), (0, 0, 4.77)], 0.071)


def dais(m):
    for j in range(4):
        m.box("timber", 0, 0, 0.19 * j, 6 - j * 0.64, 4 - j * 0.51, 0.19, 0.56, 0.033)
        m.box("silk", 0, -1 + 0.128 * j, 0.19 * j, 1.66, 2.04 - 0.252 * j, 0.195)
    m.box("silk", 0, -5.5, 0, 1.66, 7.04, 0.017)
    for s in (-1, 1):
        m.box("bronze", s * 0.78, -5.5, 0.017, 0.029, 7, 0.005)
        m.box("timber", s * 2.76, 1.41, 0.17, 0.19, 0.23, 5.43)
    m.box("void", 0, 1.49, 0.77, 5.42, 0.18, 4.59)
    m.rod("pearl", [(0, 1.4, 3.21), (0, 1.34, 3.21)], 1.53, 64)
    m.rod("void", [(0, 1.31, 3.21), (0, 1.36, 3.21)], 0.74, 56)
    m.ring("bronze", 0, 1.32, 3.21, 1.68, 0.039)


def brackets(m):
    m.box("lacquer", 0, 0, 0, 0.44, 0.44, 0.69)
    m.bracket(0, 0, 0.67, 1.61)
    m.box("timber", 0, 0, 1.75, 2.91, 0.47, 0.22)
    if not m.far:
        for s in (-1, 1):
            m.rod("bamboo", [(s * 1.09, -0.26, 1.84), (s * 1.09, 0.26, 1.84)], 0.053)


BUILDINGS = dict(
    audience_hall=hall,
    bell_tower=tower,
    moon_gate=gate,
    inner_residence=residence,
    water_pavilion=pavilion,
    archive=archive,
    watch_corner=corner,
    moon_screen=screen,
    empty_dais=dais,
    bracket_set=brackets,
)
