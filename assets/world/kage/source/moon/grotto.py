"""A closer, enclosed interpretation of the shore gallery under the western ledge."""

from math import sin, cos, pi, tau
from random import Random
from atelier import Work, group, sky, light, camera, paint, place, KIT
from ritual import candle
from crown import needle


def build():
    group("01 · Walled inlet")
    sky((0.024, 0.238, 0.218))
    paint("crag", (0.076, 0.078, 0.115), 0.77, grain=0.53, bump=0.9)
    paint("foam", (0.34, 0.69, 0.67), 0.19, emit=0.46, grain=4)
    paint("water", (0.042, 0.081, 0.064), 0.139, 0.34, grain=0.88, bump=0.15)
    paint("strand", (0.87, 0.794, 0.637), 0.82, grain=5, bump=0.64)
    m = Work("Chamber of water")
    u = Random(113).uniform
    for j in range(186):
        a = -0.8 + 3.99 * j / 186
        r = u(24, 37)
        x, y = r * cos(a), r * sin(a)
        if abs(x - 12) < 4 and y > 14:
            continue
        needle(m, u, x, y, -0.49, u(2.34, 7.5), u(15, 45))
        if j % 4 == 1:
            needle(m, u, x * 0.87, y * 0.87, 33, u(6, 17), -u(7, 20))
    for j in range(90):
        x, y = u(8, 19), u(6, 17)
        if abs(x - 12) < 2:
            continue
        needle(m, u, x, y, -1, u(1, 3.1), u(1.1, 5.2))
    needle(m, u, 12, 25, -1, 8, 19)
    # The upper fall turns into a short cascade at the shelf.
    for k in range(18):
        needle(m, u, 12 + u(-4, 4), 20 + u(-0.7, 1), 13, u(0.66, 2.36), u(1.6, 3.4))
    for j in range(70):
        x = 12 + u(-1.27, 1.27)
        z = u(-0.21, 0.21)
        m.rod(
            "foam",
            [
                (x, 19 + z, 15.04),
                (x, 17.3 + z, 14.51),
                (x + u(0, 0.19), 16.81 + z, 12),
                (x + u(-0.48, 0.29), 16 + z, 3.01),
                (x + u(-0.52, 0.58), 12 + z, 2.6),
                (x + u(-1.03, 0.28), 9 + z, 2.18),
                (x + u(-1.08, 0.37), 6 + z, 0.02),
            ],
            [u(0.015, 0.082) for _ in range(7)],
            5,
        )
    for i in range(83):
        m.ball("foam", (u(9.6, 14.3), u(5.6, 6.9), u(-0.05, 0.09)), (u(0.14, 0.37), 0.204, 0.146), 8)
    m.box("water", 0, 0, -0.27, 84, 79, 0.27)
    # Broad sloping rim. A continuous bevel keeps water under the sand.
    m.loft(
        "strand",
        [
            [(x, -14 + 2.04 * sin(0.135 * x) + dy, z) for x in range(-35, 36)]
            for dy, z in ((2, -0.47), (1, 0.024), (-1, 0.31), (-3, 0.48), (-22, 1.83))
        ],
        True,
        cap=False,
    )
    m.finish()
    group("02 · Trestle and pavilion")
    place("water_pavilion", -4.68, 0.38, -0.84, 0, 1.13)
    for j in range(3):
        place("gallery", -13.27 - j * 6, 0.4, 2.53)
    for j in range(3):
        place("gallery", -4.71, 7.42 + j * 6, 2.53, -pi / 2)
    m = Work("Pier timbers")
    for i in range(6):
        for s in (-1, 1):
            for x, y in ((-11.83 - 3 * i, 0.4 + s * 1.5), (-4.71 + s * 1.5, 6.02 + i * 3)):
                m.rod("oxblood", [(x, y, -0.42), (x, y, 2.62)], 0.17)
                m.disc("brass", (x, y, 1.96), 0.187, 0.181, n=10)
    for x in (-17, 6):
        m.rod("oxblood", [(x, 2, -1), (x, 2, 23)], 0.631, 16)
        for z in (2, 14.6, 18.93):
            m.disc("brass", (x, 2, z), 0.712, 0.17, n=12)
    for j in range(2):
        x0 = -5.5 + 23 * j
        path = [(x0 + 11.49 * cos(a * pi / 64), 2, 11.63 + 8.26 * sin(a * pi / 64)) for a in range(65)]
        m.rod("blackwood", path, 0.627, 12)
        m.rod("brass", [(x, y - 0.55, z - 0.268) for x, y, z in path], 0.073, 8)
        for k in range(9):
            x = x0 + 2.51 * (k - 4)
            m.ring("brass", (x, 2, 14.78), 1.19, 0.096, True, n=32, stretch=0.74)
            for s in (-1, 1):
                m.ring("blackwood", (x + s * 0.523, 2, 14.71), 0.66, 0.107, True, n=24, stretch=1.02)
        m.box("blackwood", x0, 2, 13.62, 23, 0.72, 0.43)
    m.finish()
    group("03 · Fire against the water")
    m = Work("Shore lights")
    for i in range(11):
        x = -18 + 3.22 * i
        y = -14 + 2.04 * sin(0.135 * x)
        candle(m, x, y, 0.14, 0.93)
        if i % 2:
            place("sedge", x - 0.49, y - 0.46, 0.17, u(0, tau), 1.32, KIT.parent / "mori")
    for k in range(18):
        needle(m, u, 12 + u(-4, 4), 20 + u(-0.7, 1), 13, u(0.66, 2.36), u(1.6, 3.4))
    for j in range(70):
        x = u(-12, 17)
        y = -16 + 2.04 * sin(0.135 * x) + u(-2, 0.24)
        if -4 < x < 6:
            continue
        place("sedge_lod1", x, y, 0.27, u(0, tau), u(1, 2.73), KIT.parent / "mori")
    m.finish()
    for x in (-8, -4, -1):
        light("Pavilion fire", (x, -2, 4), (1, 0.345, 0.072), 275, 0.68)
    light("Skylight", (5, 1, 22), (0.27, 1, 0.89), 5300, 11, (-1, 0, 4))
    light("Reflection", (11, 8, 4), (0.23, 0.87, 1), 750, 3)
    light("Late light", (-4, -12, 9), (1, 0.51, 0.27), 2300, 9, (-4, 0, 5))
    light("Shaft", (8, 16, 18), (0.23, 0.68, 1), 3600, 8, (12, 17, 10))
    light("Top light", (1, 6, 16), (0.1, 1, 0.77), 1200, 4.1)
    camera("grotto", (7.62, -26, 3.46), (0.2, 1, 6.89), 25)
