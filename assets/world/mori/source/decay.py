"""A hollow remnant cedar and a separate cluster of amber woodland fungi."""

from math import cos, sin, tau
from random import Random

from floor import brackets, join, moss_tips
from mesh import UP, add, cushion, lerp, mul, ray, tube, unit
from trees import roots


def stump(mesh):
    n = 36 if mesh.far else 112
    rng = Random(811)
    # Trace continuous rings up the fluted outside, over the rim and down the cavity.
    rings = [
        (1.46, -0.31),
        (1.28, 0.21),
        (1, 0.55),
        (0.89, 0.89),
        (0.85, 0.99),
        (0.78, 1.01),
        (0.65, 0.98),
        (0.56, 0.89),
        (0.52, 0.51),
        (0.42, 0.08),
    ]
    rows = []
    heights = []
    for i in range(n):
        a = tau * i / n
        height = (
            1.28 + 0.23 * sin(3 * a) + 0.11 * sin(11 * a) + 0.054 * cos(24 * a) + rng.uniform(-0.081, 0.081)
        )
        heights.append(height + 0.78 * max(0, cos(a - 0.63)) ** 6 - 0.77 * max(0, cos(a + 1.89)) ** 6)
    for j, (radius, level) in enumerate(rings):
        row = []
        for i in range(n):
            a = tau * i / n
            r = radius * (1 + 0.106 * sin(7 * a + level * 0.68) + 0.058 * cos(11 * a) + 0.041 * sin(17 * a))
            z = level * heights[i]
            row.append(add((0, 0, z), ray(a), r))
        rows.append(row)
    for j in range(len(rows) - 1):
        mat = "sugi" if j < 4 or j >= 7 else "moss"
        for i in range(n):
            ids = []
            for v, k in [(j, i), (j, i + 1), (j + 1, i + 1), (j + 1, i)]:
                a = tau * k / n
                p = rows[v][k % n]
                normal = unit(ray(a, 0.37)) if mat == "sugi" else UP
                if j >= 7:
                    normal = mul(normal, -1)
                uv = (k / n * 5, -p[2] * 0.54) if mat == "sugi" else (p[0], -p[1])
                tangent = ray(a + tau / 4) if mat == "sugi" else (1, 0, 0)
                color = (0.66, 0.75, 0.44) if mat == "moss" else mul((1, 0.92, 0.73), 0.39 if j >= 7 else 1)
                ids.append(
                    mesh.vert(
                        mat,
                        p,
                        normal,
                        color,
                        moss=1 if mat == "moss" else 0.28,
                        uv=uv,
                        tangent=tangent,
                        hand=1 if j >= 7 else -1,
                    )
                )
            mesh.poly(mat, ids)
    for i, p in enumerate(rows[-1]):
        mesh.face("litter", [(0, 0, 0.035), rows[-1][i - 1], p], (0.053, 0.03, 0.015))
    roots(mesh, Random(75), "sugi", 0.68, 11, hollow=True)
    rng = Random(130)
    for i, p in enumerate(rows[5]):
        size = rng.uniform(0.065, 0.154)
        cushion(mesh, p, (size, size, size * 0.54), i)
        if not mesh.far:
            moss_tips(mesh, rng, add(p, UP, size * 0.52), size)
    for i in range(10):
        a = -0.93 + 0.31 * sin(i)
        k = round(a * n / tau) % n
        p = lerp(rows[1][k], rows[3][k], 0.13 + i * 0.08)
        brackets(mesh, p, a, rng.uniform(0.093, 0.196), i)


def caps(mesh):
    """Smooth bell to shallow dome profiles with fluted gills and fading margins."""
    rng = Random(133)
    for j in range(13):
        a = 2.4 * j
        f = j / 13
        root = mul(ray(a), (0.021 + f * 0.112))
        height = (1 - 0.66 * f) * rng.uniform(0.106, 0.154)
        radius = height * rng.uniform(0.203, 0.31)
        top = add(add(root, ray(a), 0.026 * f), UP, height)
        count = 4 if mesh.far else 10
        path = []
        for k in range(count + 1):
            t = k / count
            p = lerp(add(root, UP, -0.005), top, t)
            path.append(add(p, ray(a), 0.057 * height * sin(t * tau + 1.4) * sin(t * tau / 2)))
        tube(
            mesh,
            "stipe",
            path,
            [radius * (0.15 + 0.083 * (1 - k / count) ** 3) for k in range(count + 1)],
            5 if mesh.far else 10,
            tint=(0.81, 0.61, 0.38),
            cap=False,
        )
        tilt = rng.uniform(-0.28, 0.24)
        n = 12 if mesh.far else 44
        prev = None
        for k, (width, h, color) in enumerate(
            [
                (0.09, -0.12, (0.37, 0.21, 0.092)),
                (0.67, -0.182, (0.74, 0.54, 0.34)),
                (0.92, -0.23, (0.92, 0.71, 0.51)),
                (1, -0.17, (0.88, 0.51, 0.21)),
                (0.87, 0.22, (0.58, 0.224, 0.038)),
                (0.53, 0.44, (0.37, 0.103, 0.018)),
                (0.22, 0.55, (0.265, 0.062, 0.011)),
            ]
        ):
            row = []
            for i in range(n + 1):
                b = tau * (i % n) / n
                r = radius * width * (1 + 0.054 * cos(5 * b + j))
                z = radius * (h + 0.13 * f * k) + r * (tilt * sin(b) + 0.047 * cos(b * 4))
                if k in (1, 2):
                    z += radius * 0.062 * (i % 2)
                p = add(add(top, UP, z), ray(b), r)
                normal = unit(ray(b, (-1, -1, -0.65, 0.07, 0.55, 1.5, 3.6)[k]))
                row.append(mesh.vert("cap", p, normal, mul(color, 0.72 if i % 2 and k < 3 else 1)))
            if prev:
                join(mesh, "cap", prev, row)
            prev = row
        point = mesh.vert("cap", add(top, UP, radius * (0.59 + 0.78 * f)), UP, (0.26, 0.058, 0.012))
        for i in range(n):
            mesh.poly("cap", [prev[i], prev[i + 1], point])
