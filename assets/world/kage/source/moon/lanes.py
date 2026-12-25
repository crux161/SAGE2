"""Open lanes, terraces, a raised observatory and a planted outer shore."""

from math import sin, cos, pi, tau, atan2, hypot
from random import Random
from atelier import Work, group, KIT, place
from watershed import ground, shore, axis, width


def build():
    group("16 · Garden lanes")
    rng = Random(659)
    u = rng.uniform
    m = Work("Pale lanes")

    def lane(a, b, w, h=0.19):
        x, y = a
        dx, dy = b[0] - x, b[1] - y
        angle = atan2(dy, dx)
        m.box("stone", x + dx / 2, y + dy / 2, -0.45, hypot(dx, dy) + 0.45, w, h + 0.45, angle)
        for s in (-1, 1):
            m.box(
                "slate",
                x + dx / 2 - 0.47 * w * s * sin(angle),
                y + dy / 2 + 0.47 * w * s * cos(angle),
                h,
                hypot(dx, dy),
                0.19,
                0.038,
                angle,
            )

    lane((-48, -147), (-48, 145), 6)
    lane((-106, -141), (-106, 142), 5)
    for j in range(6):
        y = -140 + 56 * j
        lane((-111, y), (-38, y), 4, 0.15 + 0.003 * j)
        if j < 5:
            lane((-78, y), (-78, y + 7), 5, 0.2)
        if j in (1, 2, 3):
            lane((-48, y), (-14, y), 5, 0.53)
    for y in (-149, 144):
        lane((-131, y), (-105, y), 4.5, 0.32)
    lane((-107, -147), (0, -147), 4.6, 0.25)
    lane((35, -141), (35, 131), 5, 0.25)
    for y in (7, 68):
        lane((36, y), (78, y), 5)
        lane((62, y), (62, y + 8), 4, 0.24)
    lane((-105, 132), (85, 132), 4, 0.18)
    lane((0, 130), (0, 143), 5, 0.21)
    lane((86, 68), (86, 129), 4, 0.181)
    lane((78, 68), (86, 68), 4)
    for y in (46, 117):
        x = axis(y)
        lane((86, y), (x - 16, y), 4, 0.29)
        lane((x + 16, y), (144, y), 4, 0.31)
    lane((86, 45), (86, 68), 4, 0.18)
    lane((145, 105), (145, 117), 4, 0.35)
    lane((144, 46), (147, 17), 4, 0.36)
    lane((38, -63), (51, -63), 4, 0.53)
    for j in range(23):
        lane((-8, -119 + 2 * j), (-14, -119 + 2 * j), 1.37, 0.41)
        lane((8, -119 + 2 * j), (14, -119 + 2 * j), 1.37, 0.41)
    for s in (-1, 1):
        for j in range(9):
            place("court_lantern_lod1", s * 7, -128 + 6 * j, 0.36, 0, 1.68)
        for j in range(6):
            place("gallery_lod1", s * 19, -119 + 6 * j, 0.36, -s * pi / 2)
        for y in (-124, -76):
            x = s * 14.5
            m.box("ink", x, y, 0.36, 3.1, 3.1, 13)
            m.box("gilt", x, y, 13.35, 3.47, 3.47, 0.23)
            m.rod("brass", [(x, y, 13.53), (x, y, 27.31)], [1.34, 0.037], 5, smooth=False)
            m.ring("gilt", (x, y - 1.61, 10.74), 0.88, 0.051, True, 36)
    m.finish()
    group("17 · The vacant observatory")
    m = Work("Stack of seals")
    for j in range(5):
        m.box("ink", 0, 86, j * 4.54, 31 - j, 30 - j, 4.55)
        m.box("jade", 0, 86, j * 4.54 + 3.8, 31.65 - j, 30.65 - j, 0.74)
        m.box("brass", 0, 86, j * 4.54 + 4.35, 31.83 - j, 30.83 - j, 0.14)
        for s in (-1, 1):
            for i in range(9):
                m.box("gilt", (i - 4) * 2.68, 86 + s * (15 - j * 0.5), j * 4.54 + 0.54, 0.067, 0.29, 2.78)
    for s in (-1, 1):
        for t in (-1, 1):
            x, y = s * 12, 86 + t * 12
            m.rod("ink", [(x, y, 22.6), (x * 1.17, y, 38), (x * 1.21, y, 62)], [1.48, 0.87, 0.034], 7)
            m.ring("gilt", (x * 1.11, y, 33), 1.29, 0.11, True, 36)
    m.finish()
    group("18 · Shore garden")
    m = Work("River stones")
    for i in range(360):
        y = u(-42, 132)
        x = axis(y) + (1 if i % 2 else -1) * (width(y) + u(0.14, 2.14))
        z = float(ground(x, y))
        s = u(0.16, 1.01)
        m.ball("slate" if i % 4 else "stone", (x, y, z), (0.86 * s, 1.3 * s, 0.77 * s), 8)
    for j in range(68):
        a = tau * j / 68
        if (-2.26 < a - tau < -0.27) or 1.2 < a < 2.1:
            continue
        x, y = shore(a, u(1.02, 1.13))
        z = float(ground(x, y))
        size = u(0.5, 2.16)
        m.ball("tuff", (x, y, z), (size, 1.22 * size, 0.68 * size), 10)
        if j % 3 == 1:
            place("rhododendron_lod1", x, y, z + 0.15, a, 2.97, KIT.parent / "mori")
    for i in range(17):
        x = -156 + u(-3, 3)
        y = -116 + i * 14
        if i % 3 == 0:
            place("tilted_ribs_lod1", x, y, -0.37, u(-0.32, 0.32), 1.2, KIT.parent / "iso")
        else:
            place("flag_pine_lod1", x, y, -0.31, 0.26, 1.85, KIT.parent / "iso")
    # A walk and garden seats leave the white strand open to the south.
    for x, y in (
        (50, -97),
        (138, -37),
        (151, -87),
        (44, -119),
        (128, -9),
        (53, -32),
        (85, 15),
        (102, 114),
        (81, 142),
    ):
        place(
            "black_pine_lod1", x, y, float(ground(x, y)) - 0.14, u(0, tau), u(1.04, 1.81), KIT.parent / "iso"
        )
    for x, y in ((72, -156), (114, -152), (139, -119)):
        for j in range(4):
            place(
                "flag_pine_lod1",
                x + u(-4, 4),
                y + u(-3, 3),
                -0.37,
                u(-0.4, 0.4),
                u(1.13, 2.11),
                KIT.parent / "iso",
            )
    m.finish()
