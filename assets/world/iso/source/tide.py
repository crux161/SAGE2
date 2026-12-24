"""Intertidal communities and pools with fitted, independently removable water."""

from math import sin, cos, tau, pi
from random import Random
from mesh import sub, cross, add, mul, ray, UP, lerp, unit
from beach import block


def loft(mesh, mat, rows, colors):
    prev = None
    for j, points in enumerate(rows):
        ring = []
        for i, p in enumerate(points):
            du = sub(points[(i + 1) % len(points)], points[i - 1])
            dv = sub(rows[min(j + 1, len(rows) - 1)][i], rows[max(0, j - 1)][i])
            normal = unit(cross(du, dv))
            tone = colors[min(j, len(colors) - 1)]
            ring.append(mesh.vert(mat, p, normal, mul(tone, 0.92 + 0.08 * cos(2.37 * i))))
        if prev:
            for i in range(len(ring)):
                mesh.poly(mat, [prev[i - 1], prev[i], ring[i], ring[i - 1]])
        prev = ring
    center = tuple(sum(a) / len(points) for a in zip(*points))
    top = mesh.vert(mat, center, UP, colors[-1])
    for i in range(len(ring)):
        mesh.poly(mat, [ring[i - 1], ring[i], top])


def shellbed(mesh, center=(0, 0, 0), seed=59, count=98, span=0.212):
    rng = Random(seed)
    u = rng.uniform
    for j in range(count):
        a = j * 2.39996
        root = add(center, ray(a), span * (j / count) ** 0.62)
        r = u(0.012, 0.024)
        yaw = u(-0.8, 0.8) + a * 0.31
        tilt = u(0.19, 0.88)
        n = 6 if mesh.far else 14
        if j % 4:
            # Narrow hinges and iridescent valve lips.
            profile = [(-0.54, 0.36), (0.45, 0.64), (2.04, 1), (2.73, 0.85), (3.07, 0.43), (3.18, 0.035)]
            colors = [
                (0.018, 0.021, 0.036),
                (0.03, 0.045, 0.094),
                (0.066, 0.096, 0.137),
                (0.041, 0.042, 0.046),
                (0.12, 0.145, 0.164),
            ]
        else:
            # Fluted barnacles with a recessed aperture.
            profile = [(-0.26, 1.32), (0.18, 1.26), (0.88, 0.7), (0.92, 0.42), (0.53, 0.32), (0.48, 0.03)]
            colors = [
                (0.25, 0.21, 0.14),
                (0.61, 0.55, 0.44),
                (0.78, 0.73, 0.64),
                (0.41, 0.35, 0.24),
                (0.057, 0.047, 0.03),
            ]
            tilt = 0
        if mesh.far:
            profile = profile[::2] + profile[-1:]
            colors = colors[::2]
        rows = []
        for h, w in profile:
            row = []
            for k in range(n):
                s = k * tau / n
                p = add(root, UP, h * r)
                p = add(p, ray(yaw), r * (w * cos(s) + tilt * h))
                p = add(p, ray(yaw + pi / 2), r * w * sin(s) * (0.56 if j % 4 else 1))
                row.append(p)
            rows.append(row)
        loft(mesh, "shell", rows, colors)


def anemone(mesh, root, r, seed):
    rng = Random(seed)
    n = 10 if mesh.far else 24
    rows = []
    profile = [
        (-0.19, 0.61),
        (0.18, 0.75),
        (0.55, 0.91),
        (0.66, 0.92),
        (0.59, 0.33),
        (0.53, 0.11),
        (0.48, 0.031),
    ]
    for z, w in profile:
        rows.append([add(add(root, UP, r * z), ray(k * tau / n), r * w) for k in range(n)])
    loft(
        mesh,
        "anemone",
        rows,
        [
            (0.087, 0.155, 0.043),
            (0.046, 0.205, 0.102),
            (0.055, 0.34, 0.194),
            (0.23, 0.50, 0.28),
            (0.34, 0.58, 0.25),
            (0.062, 0.12, 0.038),
        ],
    )
    for j in range(28 if mesh.far else 108):
        a = j * 2.4
        w = rng.uniform(0.36, 0.89)
        p = add(add(root, UP, 0.56 * r), ray(a), r * w)
        d = ray(a + 0.38, rng.uniform(1.11, 2.12))
        curl = ray(a + rng.uniform(-1.6, 1.6), rng.uniform(-0.7, 0.54))
        rows = []
        stages = 3 if mesh.far else 7
        for k in range(stages + 1):
            f = k / stages
            q = add(add(p, d, 0.32 * f * r), curl, 0.19 * f * f * r)
            thickness = r * (0.089 - 0.05 * f - 0.035 * f**7)
            rows.append([add(q, ray(tau * i / 5), thickness) for i in range(5)])
        palette = [
            lerp(
                (0.039, 0.20, 0.12), (0.23, 0.74, 0.48) if w > 0.61 else (0.48, 0.78, 0.23), k / (stages - 1)
            )
            for k in range(stages)
        ]
        loft(mesh, "anemone", rows, palette)


def star(mesh, root=(0, 0, 0), r=0.18):
    n = 40 if mesh.far else 140
    rows = []
    for z, w in [(-0.015, 0.84), (0.058, 1), (0.15, 0.76), (0.21, 0.35), (0.226, 0.03)]:
        row = []
        for i in range(n):
            a = tau * i / n
            d = (0.32 + 0.68 * ((1 + cos(5 * a)) * 0.5) ** 2.6) * (1 + 0.15 * cos(2 * a))
            p = add(root, ray(a + 0.12 * d * sin(3 * a)), r * d * w)
            row.append(add(p, UP, r * z * (1 - 0.59 * w * d)))
        rows.append(row)
    loft(
        mesh,
        "ochre",
        rows,
        [(0.61, 0.108, 0.022), (0.85, 0.225, 0.04), (0.87, 0.27, 0.063), (0.68, 0.16, 0.035)],
    )

    if not mesh.far:
        for k in range(n):
            for j in (1, 2, 3):
                if (k + j) % 2:
                    continue
                p = rows[j][k]
                b = [add(p, ray(i * tau / 4), 0.012 * r) for i in range(4)]
                for i in range(4):
                    mesh.face("ochre", [b[i - 1], b[i], add(p, UP, 0.019 * r)], (0.94, 0.59, 0.31))


def wrack(mesh, root=(0, 0, 0), length=1, seed=517):
    rng = Random(seed)
    for j in range(19):
        a = 2.39996 * j
        l = length * rng.uniform(0.27, 0.73)
        tint = rng.choice([(0.21, 0.21, 0.035), (0.185, 0.132, 0.027), (0.075, 0.157, 0.032)])
        steps = 8 if mesh.far else 22
        prev = None
        for i in range(steps + 1):
            f = i / steps
            b = a + 0.41 * sin(f * 5 + j)
            h = 0.012 + l * (0.053 + 0.18 * sin(pi * f) + 0.062 * sin(f * 11 + j)) * f
            p = add(add(root, ray(b), f * l), UP, h)
            w = l * (0.006 + 0.058 * sin(pi * f) ** 0.62) * (1 + 0.2 * cos(31 * f))
            across = ray(b + pi / 2, 0.74 * sin(18 * f + j))
            row = [add(p, across, -w), add(p, UP, 0.21 * w), add(p, across, w)]
            if prev:
                for k in (0, 1):
                    mesh.face(
                        "wrack",
                        [prev[k], row[k], row[k + 1], prev[k + 1]],
                        mul(tint, 0.72 + 0.41 * f),
                        0.13 + f * 0.43,
                    )
            prev = row


def pool(mesh, elongated):
    # One ring at exactly the water level is shared with the edge of the fluid surface.
    rx, ry = (3.33, 1.38) if elongated else (2.16, 1.87)
    n = 40 if mesh.far else 120
    seed = 33 if elongated else 105
    level = 0.287
    count = 16 if mesh.far else 40
    water_index = count // 2

    def point(a, f):
        warp = 1 + 0.078 * sin(5 * a + seed) + 0.043 * sin(9 * a) + 0.077 * cos(3 * a + 0.7 * f)
        if elongated:
            warp += 0.164 * cos(2 * a)
        x = rx * f * cos(a) * warp
        y = ry * f * sin(a) * warp
        h = (
            0.052 * sin(7 * x + 3 * y)
            + 0.041 * sin(2 * x - 7 * y)
            + 0.025 * sin(15 * x + 6 * y)
            + 0.061 * cos(3 * a)
        )
        if f <= 0.5:
            z = 0.047 + 0.24 * (2 * f) ** 5 + h * min(1, f * 4) * (1 - (2 * f) ** 5) * 0.38
        else:
            z = (
                level
                + min(1, (f - 0.5) * 8) * (0.205 + h + 0.075 * sin(5 * a + 2))
                - max(0, (f - 0.78) / 0.22) ** 1.2 * 0.79
            )
        return (x, y, z)

    verts = [point(0, 0)]
    tris = []
    for j in range(1, count + 1):
        verts.extend(point(i * tau / n, j / count) for i in range(n))
        for i in range(n):
            k = 1 + (j - 1) * n + i
            h = 1 + (j - 1) * n + (i + 1) % n
            if j == 1:
                tris.append((0, k, h))
            else:
                tris.extend([(k - n, k, h), (k - n, h, h - n)])
    # Close the skirt below grade.
    last = len(verts) - n
    verts.extend((x, y, -0.68) for x, y, _ in verts[last : last + n])
    bottom = len(verts)
    verts.append((0, 0, -0.68))
    for i in range(n):
        k, h = last + i, last + (i + 1) % n
        tris.extend([(k, k + n, h + n), (k, h + n, h), (bottom, h + n, k + n)])
    bed = n * (2 * water_index - 1)
    mesh.stone(verts, tris[:bed], "tuff", tide=level, scale=0.96, color=(0.54, 0.73, 0.84))
    mesh.stone(verts, tris[bed:], "lava", tide=level + 0.064, scale=1.7, color=(0.74, 0.83, 1))
    center = mesh.vert("pool_water", (0, 0, level), UP)
    prev = None
    for k in range(1, water_index + 1):
        ring = []
        for i in range(n):
            x, y, _ = verts[1 + (k - 1) * n + i]
            # Subtle ripple normals. Geometry meets the wet rim exactly.
            normal = unit((0.045 * sin(24 * x + 9 * y) + 0.03 * cos(29 * y), 0.074 * cos(16 * y - 6 * x), 1))
            ring.append(mesh.vert("pool_water", (x, y, level), normal))
        for i in range(n):
            mesh.poly(
                "pool_water",
                [prev[i - 1], ring[i - 1], ring[i], prev[i]] if prev else [center, ring[i - 1], ring[i]],
            )
        prev = ring
    rng = Random(seed)
    for i in range(27):
        p = point(i * 2.39996, rng.uniform(0.11, 0.415))
        r = rng.uniform(0.045, 0.14)
        block(
            mesh,
            p,
            (r, 0.84 * r, r * 0.48),
            i,
            seed + i,
            detail=2,
            rough=0.033,
            color=(0.61, 0.77, 0.86),
            kind="tuff" if i % 3 == 0 else "shingle",
        )
    for k in range(23):
        a = rng.uniform(0, tau)
        p = point(a, rng.uniform(0.59, 0.89))
        r = rng.uniform(0.082, 0.31)
        block(
            mesh,
            add(p, UP, -0.079),
            (1.46 * r, r, r * 0.66),
            a + 1.57,
            k + 63,
            detail=2,
            rough=0.093,
            tide=level + 0.08,
            color=(0.7, 0.81, 0.98),
        )
    for j in range(5):
        anemone(mesh, point(0.69 + j * 0.22, 0.32 + 0.036 * cos(j)), 0.086 + 0.019 * sin(j), 304 + j)
    star(mesh, point(-1.47 if elongated else 3.1, 0.28), 0.169)
    wrack(mesh, point(-0.62, 0.19), 0.57, seed)
    for j in range(5):
        shellbed(mesh, point(1.33 + j * 0.31, 0.547), seed + j, 14, 0.069)
