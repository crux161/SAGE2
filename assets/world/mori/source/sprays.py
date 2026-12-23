"""Bake original twig cutouts. Each 512 px tile grows from bottom centre."""

from math import cos, pi, sin
from pathlib import Path
from random import Random

from PIL import Image, ImageDraw

S = 3
atlas = Image.new("RGBA", (2048 * S, 1024 * S), (61, 92, 38, 0))
pen = ImageDraw.Draw(atlas)


def tile(col, row):
    slot = col
    rng = Random(398 * col + 93 * row + 38)
    col %= 3
    u = rng.uniform

    def ink(points, rgb, width=0):
        coords = [((512 * slot + x) * S, (512 * row + y) * S) for x, y in points]
        shade = tuple(min(255, max(0, int(c))) for c in rgb)
        if width:
            pen.line(coords, shade, max(1, int(width * S)))
        else:
            pen.polygon(coords, shade)

    def step(p, a, d):
        return p[0] + sin(a) * d, p[1] - cos(a) * d

    def leaf(p, a, length, light):
        width = u(0.21, 0.31) if col == 1 else u(0.38, 0.5)

        def v(x, y):
            return step(step(p, a, length * y), a + pi / 2, width * length * x)

        hue = (85, 137, 57) if col == 1 else (125, 161, 56)
        for side in (-1, 1):
            tint = light * (0.85 if side < 0 else 1.08)
            if col == 1:
                edge = []
                for k in range(10):
                    y = 0.05 + k * 0.09
                    x = sin(pi * y**0.81) ** 0.80
                    edge.extend([(x, y + 0.061), (x * 0.82, y + 0.054)])
            else:
                edge = [(0.43, 0.056), (0.76, 0.20), (1, 0.76), (0.45, 0.52), (0.36, 0.73)]
            ink([p] + [v(x * side, y) for x, y in edge] + [v(0, 1)], [c * tint for c in hue])
            for j in (1, 2, 3, 4):
                ink(
                    [v(0, 0.135 * j), v(side * (1 - 0.071 * j), 0.135 * j + 0.19)],
                    [c * tint * 1.18 for c in hue],
                    0.65,
                )
        ink([p, v(0, 0.96)], [c * light * 1.23 for c in hue], 1.1)

    def twig(p, angle, length, width, light, depth):
        count = (15 if depth else 18) if col == 0 else (7 if depth else 5)
        q = p
        for j in range(count):
            t = (j + 1) / count
            angle += u(-0.085, 0.085)
            r = step(q, angle, length / count)
            ink([q, r], (103, 95, 47) if col else (67, 103, 65), width * (1.1 - 0.76 * t))
            q = r
            if depth:
                for sign in (-1, 1):
                    span = length * u(0.29, 0.45) * (1 - 0.63 * t)
                    twig(q, angle + sign * u(0.58, 1.27), span, width * 0.51, light * u(0.72, 1.2), depth - 1)
            elif col == 0:
                for sign in (-1, 1):
                    a = angle + sign * u(0.52, 1.36)
                    needle = u(12, 29) * (0.96 - 0.42 * t)
                    tip = step(step(q, a, needle * 0.54), a - sign * 0.48, needle * 0.63)
                    ink(
                        [q, step(q, a + 0.19, needle * 0.5), tip, step(q, a - 0.22, needle * 0.5)],
                        [c * light * (0.7 + 0.53 * t) * u(0.9, 1.07) for c in (66, 128, 79)],
                    )
            else:
                for sign in (-1, 1) if col == 2 else ((-1) ** j,):
                    a = angle + sign * u(0.65, 1.27)
                    b = step(q, a, 7)
                    ink([q, b], (105, 119, 46), 1.6)
                    leaf(b, a, u(30, 55) * (1.12 - 0.24 * t), light * u(0.72, 1.16))
        if not depth and col:
            leaf(q, angle, u(34, 51), light * 1.15)

    if slot == 3:
        for k in (-1, 1):
            twig((256, 505), k * 0.37, 303, 5, 0.86, 1)
    twig((256, 505), -0.08 if row else 0.04, 409 if col == 0 else 385, 8, 1, 1)


for y in range(2):
    for x in range(4):
        tile(x, y)
atlas.resize((2048, 1024), Image.Resampling.LANCZOS).save(
    Path(__file__).resolve().parents[1] / "maps" / "shoots.png"
)
