"""Three unoccupied rooms on the palace axis and by the northeast spring."""

from math import pi, tau, cos, sin
from atelier import Work, group, light, camera, sky
from random import Random


def lantern(m, x, y, z, size=1):
    m.rod("ink", [(x, y, z), (x, y, z + 0.62 * size)], [0.24 * size, 0.096 * size], 8)
    for h in (0.12, 0.57, 1.16):
        m.disc("gilt", (x, y, z + h * size), (0.18 if h < 0.5 else 0.255) * size, 0.035 * size, n=8)
    m.disc("flame", (x, y, z + 0.60 * size), 0.136 * size, 0.55 * size, n=8)
    for i in range(6):
        a = i * pi / 3
        u, v = x + 0.15 * size * cos(a), y + 0.15 * size * sin(a)
        m.rod("brass", [(u, v, z + 0.59 * size), (u, v, z + 1.18 * size)], 0.013 * size, 5)
    m.rod("ink", [(x, y, z + 1.19 * size), (x, y, z + 1.42 * size)], [0.28 * size, 0.009 * size], 8)
    light("Oil", (x, y, z + 0.89 * size), (1, 0.31, 0.063), 36 * size**2, 0.32 * size)


def shell(w, d, h, bays, well=False):
    group("01 · Timber and brass")
    m = Work("Lacquered bays")
    m.box("blackwood", 0, 0, h, w * 2 + 0.5, d * 2 + 0.5, 0.25)
    n = round(w / 1.2)
    if not well:
        for i in range(-n, n):
            for j in range(-bays, bays):
                m.box(
                    "ink",
                    (i + 0.5) * w / n,
                    (j + 0.5) * d / bays,
                    -0.18,
                    w / n - 0.012,
                    d / bays - 0.013,
                    0.18,
                )
    for i in range(-n, n + 1):
        x = i * w / n
        m.box("oxblood", x, 0, h - 0.16, 0.16, d * 2, 0.22)
        m.box("brass", x, 0, h - 0.181, 0.037, d * 2, 0.03)
    for i in range(bays + 1):
        y = d * (2 * i / bays - 1)
        m.box("blackwood", 0, y, h - 0.58, 2 * w, 0.39, 0.49)
        m.box("gilt", 0, y, h - 0.583, 2 * w, 0.095, 0.029)
        for s in (-1, 1):
            x = s * (w - 1.17)
            m.rod("oxblood", [(x, y, 0), (x, y, h - 0.46)], [0.27, 0.224], 20)
            for z, r in ((0, 0.42), (0.23, 0.331), (h - 1.4, 0.32), (h - 1.11, 0.37)):
                m.disc("ink", (x, y, z), r, 0.21, n=12)
                m.disc("gilt", (x, y, z + 0.156), r + 0.018, 0.041, n=12)
            for j in range(3):
                m.box("oxblood", x, y, h - 1.02 + j * 0.18, 0.72 + j * 0.52, 0.63, 0.16)
                m.box("brass", x, y, h - 0.886 + j * 0.18, 0.77 + j * 0.52, 0.68, 0.041)
            if i == bays:
                continue
            step = d * 2 / bays
            mid = y + step / 2
            m.box("blackwood", s * w, mid, 0, 0.19, step, h)
            m.box("jade" if well else "oxblood", s * (w - 0.11), mid, 0.8, 0.09, step - 0.24, h - 1.84)
            for j in range(1, 12):
                m.box("ink", s * (w - 0.188), y + j * step / 12, 0.84, 0.08, 0.069, h - 1.91)
            for z in (0.3, 0.78, h - 1.1, h - 1.54):
                m.box("brass", s * (w - 0.2), mid, z, 0.098, step, 0.053)
    m.box("ink", 0, -d - 0.23, 0, w * 2, 0.31, h)
    m.box("ink", 0, d + 0.15, 0, w * 2, 0.2, h)
    m.finish(bevel=0.014)


def runner(m, start, end, w):
    y = (start + end) / 2
    m.box("silk", 0, y, 0.006, w, end - start, 0.022)
    for s in (-1, 1):
        for x, r in ((w * 0.48, 0.023), (w * 0.448, 0.058)):
            m.box("gilt", s * x, y, 0.03, r, end - start, 0.009)
    for j in range(int((end - start) / 0.57)):
        for s in (-1, 1):
            m.box("gilt", s * w * 0.465, start + 0.25 + j * 0.57, 0.034, 0.06, 0.06, 0.008, pi / 4)


def passage():
    sky((0.027, 0.044, 0.061))
    shell(4.9, 18, 7.2, 9)
    group("02 · Hanging gates")
    m = Work("Veils of office")
    runner(m, -18, 17, 2.73)
    for i, y in enumerate((-10, -2, 6, 14)):
        # A succession of higher openings leading to an impossibly bright disc.
        for s in (-1, 1):
            m.box("ink", s * 3.4, y, 0, 2.69, 0.38, 6.7)
            m.box("gilt", s * 2.048, y, 0, 0.051, 0.405, 6.38)
            m.box("brass", s * 3.4, y - 0.199, 0.86, 2.71, 0.041, 0.042)
            for j in range(3):
                x = s * (2.34 + 0.43 * j)
                m.ring("brass", (x, y - 0.22, 3.11), 0.28, 0.034, True, 36, stretch=6.1)
            m.rod(
                "gilt",
                [(s * (1.59 + 0.39 * cos(t * tau / 28)), y - 0.22, 3.41 + t * 0.109) for t in range(29)],
                0.055,
            )
            for z in (4.15, 5.98):
                m.ring("brass", (s * 1.45, y - 0.19, z), 0.55, 0.08, True, 32, stretch=1.32)
        m.box("blackwood", 0, y, 6.21, 8.25, 0.46, 0.52)
        m.box("brass", 0, y, 6.15, 8.25, 0.51, 0.073)
        m.ring("gilt", (0, y - 0.22, 5.31), 1.08, 0.087, True, stretch=1.09)
        m.ring("brass", (0, y - 0.22, 5.31), 0.84, 0.041, True)
        m.disc("void", (0, y - 0.26, 5.31), 0.52, 0.16, True)
        m.ring("gilt", (0, y - 0.305, 5.31), 0.531, 0.043, True)
        m.rod("gilt", [(0, y - 0.31, 4.77), (0, y - 0.31, 3.41)], [0.047, 0.003])
        for s in (-1, 1):
            lantern(m, s * 1.81, y - 0.58, 0, 0.83)
        light("Reflected cinnabar", (0, y - 0.73, 5.6), (1, 0.31, 0.12), 175, 3, (0, y - 1, 0))
    m.box("paper", 0, 17.85, 0, 9, 0.16, 6.91)
    m.disc("moon", (0, 17.61, 3.26), 2.79, 0.12, True)
    m.disc("void", (0, 17.41, 3.26), 0.75, 0.13, True)
    m.finish(bevel=0.012)
    light("White threshold", (0, 17.22, 3.9), (0.58, 1, 0.93), 1850, 4, (0, 1, 1))
    light("Blue hour", (0, -15, 5.3), (0.35, 0.67, 0.93), 450, 4, (0, -8, 3.3))
    camera("veils", (0.03, -16.6, 1.43), (0, 3, 6.11), 19)


def hall():
    from ritual import candle, fret
    from atelier import paint

    paint("night glass", (0.014, 0.139, 0.104), 0.38, emit=0.32, grain=0.23)

    sky((0.05, 0.055, 0.09))
    shell(11.8, 15, 10.5, 6)
    group("02 · Audience")
    m = Work("Unoccupied seat")
    runner(m, -15, 6, 5.43)
    for y in (-12, -8, -4, 0, 4):
        for a in (pi / 4, -pi / 4):
            m.box("gilt", 0, y, 0.042, 6.21, 0.046, 0.009, a)
        m.box("gilt", 0, y - 2, 0.039, 4.81, 0.044, 0.013)
    for j in range(6):
        m.box("ink", 0, 9.42, 0.235 * j, 13.2 - j * 0.65, 8.14 - j * 0.66, 0.237)
        m.box("brass", 0, 9.42, 0.235 * j + 0.175, 13.24 - j * 0.65, 8.18 - j * 0.66, 0.027)
        m.box("silk", 0, 7.84 + j * 0.163, 0.235 * j, 3.45, 5.05 - 0.33 * j, 0.249)
    # Tall sacrificial chair. Three asymmetric nested stelae grow through the back.
    for i in range(-3, 4):
        m.box("blackwood", i * 0.37, 10.1, 1.4, 0.344, 0.41, 3.56 - 0.32 * abs(i))
        m.box("gilt", i * 0.37, 9.886, 1.4, 0.051, 0.019, 3.56 - 0.32 * abs(i))
    m.box("oxblood", 0, 9.65, 1.44, 2.84, 1.48, 0.27)
    m.box("ink", 0, 9.43, 1.72, 2.62, 1.39, 0.42)
    m.box("gilt", 0, 9.43, 2.14, 2.93, 1.57, 0.064)
    m.box("oxblood", 0, 9.8, 2.29, 1.84, 0.21, 1.43)
    m.disc("ink", (0, 9.64, 3.21), 0.58, 0.091, True)
    m.ring("gilt", (0, 9.61, 3.21), 0.48, 0.043, True)
    m.box("silk", 0, 9.39, 2.2, 2.45, 0.99, 0.17)
    for s in (-1, 1):
        m.box("ink", s * 1.38, 9.4, 2.18, 0.25, 1.24, 0.53)
        m.ball("gilt", (s * 1.38, 8.86, 2.72), 0.166)
        m.rod(
            "ink",
            [
                (s * x, y, z)
                for x, y, z in ((1.34, 9, 2.68), (1.5, 9.45, 2.83), (1.75, 9.82, 3.32), (1.79, 9.84, 4.66))
            ],
            [0.17, 0.18, 0.12, 0.008],
        )
        m.box("brass", s * 1.21, 8.69, 1.42, 0.129, 0.133, 0.72)
        for j in range(5):
            x = s * (3.56 + 0.52 * j)
            m.box("brass", x, 11.46, 1.41, 0.15, 0.14, 4.88 - j * 0.6)
            m.ball("flame", (x, 11.46, 6.29 - j * 0.6), (0.081, 0.081, 0.22))
    group("03 · Eclipse")
    m.box("paper", 0, 14.8, 1.16, 20.4, 0.24, 8.59)
    # Layered mountain silhouettes behind the eclipse.
    rng = Random(452)
    for j in range(3):
        for i in range(102):
            x = (i - 51) * 0.20
            h = 3.85 - j * 0.78 + 0.52 * sin(i * 0.24 + j) + 0.29 * sin(i * 0.47) + rng.random() * 0.25
            m.box(("brass", "jade", "ink")[j], x, 14.59 - 0.06 * j, 1.21, 0.205, 0.09, h)
    for s in (-1, 1):
        x = s * 7.58
        m.disc("oxblood", (x, 14.01, 5.79), 2.09, 0.22, True)
        for r in (1.21, 1.83, 2.08):
            m.ring("gilt", (x, 13.96, 5.79), r, 0.057, True)
        for i in range(9):
            a = tau * i / 9
            m.ring("brass", (x + 0.81 * cos(a), 13.93, 5.79 + 0.81 * sin(a)), 0.76, 0.058, True, 32)
        for j in range(15):
            candle(m, s * 3.91, j * 1.27 - 13, 0, 1.15)
        for j in range(6):
            y = -12.5 + 5 * j
            m.box("night glass", s * 7.47, y, 1.14, 0.11, 4.88, 6.29)
            m.box("blackwood", s * 7.42, y, 0.01, 0.36, 5, 1.42)
            m.box("oxblood", s * 7.33, y, 7.39, 0.39, 5, 2.97)
            m.box("brass", s * 7.18, y, 1.42, 0.51, 5, 0.067)
            for t in (-2.5, 0):
                m.box("blackwood", s * 7.21, y + t, 0, 0.34, 0.23, 9.91)
        m.box("ink", s * 5.17, 9.28, 1.37, 0.44, 0.51, 7.72)
    fret(m, -1, 8.19, 7.01)
    for j in range(-6, 7):
        m.box("blackwood", 0, j * 2, 9.8, 15.02, 0.13, 0.21)
    for j in range(6):
        m.box("gilt", 0, 12.97, 8.24 + j * 0.22, 9.76 - j * 0.55, 0.23, 0.064)
    m.disc("moon", (0, 14.12, 6.11), 2.17, 0.11, True, n=128)
    m.disc("void", (0, 13.86, 6.11), 1.43, 0.16, True, n=128)
    for r in (1.49, 3.61, 3.84):
        m.ring("gilt", (0, 13.81, 6.11), r, 0.053, True, 128)
    m.finish(bevel=0.018)
    for y in (-10, 0, 9):
        light("Clerestory", (0, y, 9.54), (0.63, 0.76, 1), 215, 5, (0, y, 0))
        for s in (-1, 1):
            light("Sidelight", (s * 7, y, 4), (1, 0.245, 0.077), 125, 3, (s * 10, y + 1, 3))
    light("Eclipse", (0, 13.5, 6.1), (0.43, 1, 0.91), 1800, 5, (0, 4, 3))
    light("Audience", (0, 4.2, 6.88), (1, 0.48, 0.135), 1160, 4, (0, 11, 2))
    camera("audience", (0, -14.71, 1.44), (0, 8, 4.98), 21)


def basin():
    sky((0.03, 0.07, 0.10))
    shell(9, 9, 11.4, 5, True)
    group("02 · The spring mirror")
    m = Work("Inner sea")
    m.box("mirror", 0, 0, -0.51, 18, 18, 0.15)
    for i in range(48):
        a = i * tau / 48
        for j, r in enumerate((5.1, 6.26, 7.43)):
            m.box(
                "slate" if j != 1 else "ink", r * cos(a), r * sin(a), -0.71, 1.16, r * 0.13, 0.73 + 0.1 * j, a
            )
    for r in (4.4, 4.92, 5.61, 7.05, 7.9):
        m.ring("brass", (0, 0, 0.25 if r > 5.7 else 0.04), r, 0.04, False, 120)
    for i in range(12):
        a = i * tau / 12
        lantern(m, 5.79 * cos(a), 5.79 * sin(a), 0.12, 1.42)
        if i in (8, 9, 10):
            continue
        x, y = 7.1 * cos(a), 7.1 * sin(a)
        m.box("ink", x, y, 0.19, 0.82, 1.7, 7.93, a)
        m.box("jade", x * 0.938, y * 0.938, 0.47, 0.057, 1.41, 7.5, a)
        for j in range(3):
            m.box(
                "gilt",
                x * 0.927 - j * 0.14 * sin(a),
                y * 0.927 + j * 0.14 * cos(a),
                1.22,
                0.05,
                0.037,
                5.91 - j * 0.77,
                a,
            )
    for i in range(10):
        m.box("ink", 0, -8.49 + i * 0.718, -0.59, 2.78, 0.68, 0.868)
        m.box("silk", 0, -8.49 + i * 0.718, 0.278, 1.61, 0.68, 0.025)
    m.disc("ink", (0, 0, -0.52), 1.84, 0.84, n=96)
    for i in range(3):
        m.ring("gilt", (0, 0, 0.32), 1.68 - 0.37 * i, 0.031)
    # A dark ovoid hangs just above the spring. Rings surround the void.
    m.ball("void", (0, 0, 3.38), (1.09, 1.09, 1.78), 48)
    for r in (1.99, 2.07, 2.63, 2.81):
        m.ring("gilt" if r < 2.64 else "moon", (0, 0, 3.38), r, 0.044, True, 100)
    for i in range(58):
        a = tau * i / 58
        x, y = 3.4 * cos(a), 3.4 * sin(a)
        z = 6.9 + 1.51 * sin(3 * a + 0.17)
        m.rod("brass", [(x, y, z), (x, y, 10.95)], 0.029, 6)
        m.rod("gilt", [(x, y, z - 1.21), (x, y, z), (x, y, z + 0.19)], [0.003, 0.152, 0.032], 6)
    for r in (2.2, 2.6, 3.42, 4.38):
        m.ring("jade", (0, 0, 8.69), r, 0.114)
    for j in range(7):
        m.ring("celadon", (0, 0, -0.345), 2.03 + 0.343 * j, 0.011, n=96)
    m.finish(bevel=0.021)
    light("Lunar shaft", (0, 0, 9.21), (0.36, 0.83, 1), 2040, 4, (0, 0, 0))
    light("Spring", (0, 0.58, 1.5), (0.08, 0.88, 1), 376, 0.9)
    for x in (-5, 5):
        light("Raking light", (x, -1, 5.82), (1, 0.18, 0.053), 497, 3, (x, 5, 4))
    camera("mirror", (3.28, -8.24, 3.41), (0, 0, 3.45), 19)
