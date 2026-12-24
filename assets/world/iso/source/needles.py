"""Draw four original sprays of paired pine needles into a cutout atlas."""

from math import sin, cos
from pathlib import Path
from random import Random
from PIL import Image, ImageDraw

S = 3
atlas = Image.new("RGBA", (1024 * S, 1024 * S), (45, 72, 32, 0))
pen = ImageDraw.Draw(atlas)


def shoot(slot):
    rng = Random(177 + slot)
    u = rng.uniform

    def step(p, a, d):
        return p[0] + sin(a) * d, p[1] - cos(a) * d

    def paint(pts, col, w=0):
        xy = [((x + 512 * (slot % 2)) * S, (y + 512 * (slot // 2)) * S) for x, y in pts]
        ink = tuple(int(x) for x in col)
        if w:
            pen.line(xy, ink, int(w * S))
        else:
            pen.polygon(xy, ink)

    def twig(start, a, l):
        end = step(start, a, l)
        paint([start, end], (107, 80, 46), 8)
        for k in range(96):
            t = 0.21 + 0.79 * k / 96
            base = step(start, a, l * t)
            phi = a + (-1) ** k * u(0.35, 1.63) * (1.25 - 0.63 * t)
            b = u(0.60, 1.29) * (0.65 + 0.42 * t)
            deflect = u(-0.19, 0.19)
            for da in (-0.051, 0.051):
                theta = phi + da
                d = u(56, 108)
                p = step(base, theta, d * 0.52)
                q = step(p, theta + deflect, d * 0.48)
                paint(
                    [base, step(p, theta + 1.57, 1.84), q, step(p, theta - 1.57, 1.84)],
                    [v * b for v in (75, 119, 57)],
                )
        paint([end, step(end, a, 21)], (204, 187, 129), 4)

    trunk = (256, 505)
    tip = step(trunk, 0, 310)
    paint([trunk, tip], (84, 62, 39), 12)
    for i in range(4 + slot % 2):
        twig(step(trunk, 0, 80 + 42 * i), (-1) ** i * u(0.51, 0.87), u(106, 140))
    twig((256, 244), u(-0.14, 0.14), 122)


for i in range(4):
    shoot(i)
atlas.resize((1024, 1024), Image.Resampling.LANCZOS).save(
    Path(__file__).resolve().parents[1] / "maps/shoots.png"
)
