"""Weathered outcrops and decomposing wood. Positive Z is the exposed side."""

from math import cos, pi, sin, tau
from random import Random

from mesh import UP, X, add, cross, cushion, lerp, mul, ray, sub, tube, unit
from trees import roots, spray, stem


def join(mesh, mat, a, b):
    for i in range(len(a) - 1):
        mesh.poly(mat, [a[i], a[i + 1], b[i + 1], b[i]])


def moss_tips(mesh, rng, p, size):
    u = rng.uniform
    for _ in range(12):
        a = u(0, tau)
        q = add(p, ray(a, -0.2), size * u(0.05, 0.75))
        tip = add(q, ray(a, u(0.7, 2)), size * u(0.14, 0.42))
        side = mul(ray(a + pi / 2), size * 0.068)
        mesh.face(
            "tuft",
            [sub(q, side), add(q, side), tip],
            (0.15, 0.26, 0.05),
            wind=0.1,
            moss=1,
            colors=[(0.058, 0.094, 0.013)] * 2 + [(0.28, 0.42, 0.051)],
        )


def rock(mesh, center, size, seed, cover):
    rng = Random(seed)
    u = rng.uniform
    rx, ry, rz = size
    n, rows = (19, 8) if mesh.far else (53, 23)
    shape = u(0.54, 0.93)
    slope = u(-0.37, 0.32)
    phi = u(0, tau)

    def position(a, v, mantle):
        # v travels from the buried skirt to the sloping top.
        if mantle:
            limit = cover + 0.076 * sin(4 * a + phi) + 0.038 * cos(7 * a) + 0.018 * sin(13 * a + 2)
            f = limit + (1 - limit) * v
        else:
            f = v
        lat = (f - 0.32) * pi / 1.36
        c = cos(lat)
        x, y = c * cos(a), c * sin(a)
        z = sin(lat)

        def power(t):
            return t * max(abs(t), 0.0001) ** (shape - 1)

        ridge = 0.065 * sin(4 * a + phi + z) + 0.035 * cos(7 * a - 3 * z)
        ripple = sin(9 * x + 4 * y + phi) * cos(6 * y + 9 * z) + 0.37 * cos(19 * x - 7 * z + 9 * y)
        q = (power(x) * (1 + ridge), power(y) * (1 + ridge), power(z))
        d = 1 + 0.054 * ripple + 0.043 * cos(12 * z + 2 * x + phi)
        if mantle:
            d += 0.042 + 0.021 * sin(10 * x - 12 * y + phi) * cos(16 * y) - 0.077 * max(0, 1 - 8 * v)
        return add(
            center,
            (rx * (q[0] * d + 0.14 * z), ry * (q[1] * d + 0.09 * x), rz * (q[2] * d + slope * x + 0.12 * y)),
        )

    for mantle in (False, True):
        mat = "moss" if mantle else "stone"
        tint = (0.74, 0.76, 0.73) if mantle else (0.72, 0.78, 0.87)
        steps = (rows + 1) // 2 if mantle else rows
        top_x, top_y, _ = position(0, 1, mantle)
        prev = None
        for j in range(steps):
            v = j / steps
            ring = []
            for i in range(n + 1):
                a = tau * (i % n) / n
                p = position(a, v, mantle)
                du = sub(position(a + 0.042, v, mantle), position(a - 0.042, v, mantle))
                dv = sub(position(a, v + 0.021, mantle), position(a, v - 0.021, mantle))
                normal = unit(cross(du, dv))
                if mantle:
                    uv = ((top_x + rx * (1 - v) * cos(a)) * 1.45, -(top_y + ry * (1 - v) * sin(a)) * 1.45)
                    tangent = X
                else:
                    uv = (i / n * max(1, round(2.3 * rx)), -v * rz * 1.3)
                    tangent = du
                ring.append(
                    mesh.vert(
                        mat,
                        p,
                        normal,
                        mul(tint, 0.71 + 0.26 * v),
                        moss=1 if mantle else 0.26,
                        uv=uv,
                        tangent=tangent,
                    )
                )
            if prev:
                join(mesh, mat, prev, ring)
            prev = ring
        top = position(0, 1, mantle)
        for i in range(n):
            uv = (
                (top[0] * 1.45, -top[1] * 1.45)
                if mantle
                else ((i + 0.5) / n * max(1, round(2.3 * rx)), -rz * 1.3)
            )
            idx = mesh.vert(mat, top, UP, tint, moss=int(mantle), uv=uv, tangent=X)
            mesh.poly(mat, [prev[i], prev[i + 1], idx])

    if mesh.far:
        return
    for j in range(round(46 * rx)):
        a, v = u(0, tau), u(0.34, 0.86)
        p = position(a, v, True)
        size = u(0.029, 0.113) * min(1, rx)
        cushion(mesh, add(p, UP, -0.13 * size), (size, size * u(0.61, 1.24), size * 0.35), j)
        moss_tips(mesh, rng, add(p, UP, size * 0.19), size)


def stones(mesh, form):
    if form == "erratic":
        rock(mesh, (0, 0, 0.28), (1.59, 1.13, 1.48), 733, 0.52)
    elif form == "shelf":
        rock(mesh, (0, 0, 0.11), (1.98, 0.91, 0.59), 481, 0.47)
        rock(mesh, (0.66, -0.73, 0.05), (0.69, 0.56, 0.36), 79, 0.45)
    else:
        for j, (x, y, r) in enumerate(
            [
                (0, 0.12, 0.56),
                (0.56, -0.16, 0.31),
                (-0.4, -0.25, 0.23),
                (-0.68, 0.11, 0.19),
                (0.19, -0.43, 0.14),
                (0.81, 0.19, 0.12),
            ]
        ):
            rock(mesh, (x, y, 0), (r, 0.81 * r, 0.76 * r), 411 + j, 0.43 + 0.05 * j)


def brackets(mesh, center, a, size, seed):
    """Scalloped brackets with concentric growth zones and a pale underside."""
    colors = [
        (0.20, 0.09, 0.041),
        (0.086, 0.048, 0.025),
        (0.37, 0.176, 0.063),
        (0.16, 0.083, 0.042),
        (0.49, 0.31, 0.146),
        (0.28, 0.138, 0.061),
        (0.72, 0.58, 0.38),
        (0.59, 0.43, 0.23),
    ]
    n = 9 if mesh.far else 21
    prev = None
    for j, (r, h) in enumerate(
        (
            (0, 0.11),
            (0.25, 0.21),
            (0.48, 0.13),
            (0.59, 0.104),
            (0.71, 0.121),
            (0.87, 0.067),
            (0.95, 0.051),
            (1, 0.026),
            (0.94, -0.04),
            (0, -0.093),
        )
    ):
        if mesh.far and j in (1, 3, 5):
            continue
        row = []
        for i in range(n + 1):
            yaw = a + 2.97 * (i / n - 0.5)
            d = size * r * (1 + 0.11 * sin(4 * yaw + seed) + 0.043 * cos(11 * yaw))
            p = add(add(center, ray(yaw), d), UP, size * h + d * 0.112 * cos(5 * yaw + seed))
            row.append(p)
        if prev:
            for i in range(n):
                pts = [prev[i], row[i], row[i + 1], prev[i + 1]]
                if j == 1 or mesh.far and j == 2:
                    pts.pop()
                if j == 9:
                    pts.pop(1)
                mesh.face("polypore", pts, colors[min(j - 1, 7)])
        prev = row


def fracture(mesh, ring, center, axis, radius, seed):
    """Torn sapwood, inset checks and an irregular dark heart."""
    rng = Random(seed)
    n = len(ring)
    prev = ring
    for r, dark in [
        (0.92, 0.78),
        (0.89, 1.31),
        (0.79, 1),
        (0.75, 0.81),
        (0.69, 0.91),
        (0.42, 0.61),
        (0.39, 0.84),
        (0.15, 0.51),
        (0, 0.41),
    ]:
        row = [add(lerp(center, p, r), axis, radius * r * rng.uniform(-0.078, 0.049)) for p in ring]
        for i in range(n):
            shade = 0.29 if (i + seed) % 9 == 1 and r > 0.4 else 1
            color = mul((0.38, 0.192, 0.078), dark * shade)
            mesh.face("heartwood", [prev[i - 1], prev[i], row[i]], color)
            if r:
                mesh.face("heartwood", [prev[i - 1], row[i], row[i - 1]], color)
        prev = row


def bole(mesh, length, radius, seed, upright=False):
    """Continuous bark UVs extend onto the irregular splintered perimeter."""
    rng = Random(seed)
    u = rng.uniform
    n = 18 if mesh.far else 48
    rows = 9 if mesh.far else 19
    axis = UP if upright else X

    def radial(a):
        return ray(a) if upright else (0, cos(a), sin(a))

    def center(t):
        if upright:
            return (0.13 * t, 0.14 * sin(t * 3), t * length - 0.18)
        return ((t - 0.5) * length, radius * 0.23 * sin(5 * t), radius * (0.68 + 0.25 * sin(3.6 * t)))

    def width(t):
        return radius * (1 - 0.27 * t + (0.68 * (1 - t) ** 8 if upright else 0))

    breaks = [[u(-0.18, 0.22) + (u(0.16, 0.72) if i % 5 == 2 else 0) for i in range(n)] for _ in range(2)]
    prev = None
    for j in range(rows + 1):
        t = j / rows
        row, pts = [], []
        for i in range(n + 1):
            a = tau * (i % n) / n
            d = radial(a)
            r = width(t) * (1 + 0.076 * sin(7 * a + 2 * t) + 0.044 * cos(11 * a - t))
            offset = radius * ((t**11) * breaks[1][i % n] - (1 - t) ** 11 * breaks[0][i % n])
            p = add(add(center(t), d, r), axis, offset)
            pts.append(p)
            uv = (i / n * round(tau * radius), -(t * length + offset) / 2)
            row.append(mesh.vert("sugi", p, d, (0.87, 0.74, 0.59), moss=0.35, uv=uv, tangent=cross(axis, d)))
        if prev:
            join(mesh, "sugi", prev, row)
        if j == 0 and not upright:
            fracture(mesh, pts[-2::-1], center(0), mul(axis, -1), radius, seed)
        if j == rows:
            fracture(mesh, pts[:-1], center(1), axis, radius, seed + 1)
        prev = row

    if upright:
        roots(mesh, rng, "sugi", radius, 9)
    for j in range(10 if upright else 5):
        t = u(0.29, 0.87)
        a = j * 2.39 if upright else u(0.4, 2.75)
        path = stem(rng, center(t), add(radial(a), axis, u(-0.48, 0.58)), radius * u(1.56, 2.83), 4, 0.29)
        tube(
            mesh, "sugi", path, [radius * k for k in (0.28, 0.22, 0.14, 0.092, 0.054)], 6 if mesh.far else 11
        )

    if seed == 712:
        # One intact fork lies beside the short section of windthrow.
        path = [
            center(0.49),
            (0.29, -0.32, 0.26),
            (0.57, -0.54, 0.18),
            (1.15, -0.77, 0.112),
            (1.43, -1.14, 0.069),
            (1.96, -1.28, 0.043),
        ]
        tube(mesh, "sugi", path, (0.24, 0.205, 0.162, 0.124, 0.083, 0.044), 7 if mesh.far else 14)
        tube(mesh, "sugi", [path[3], (1.27, -0.78, 0.37), (1.41, -0.74, 0.56)], (0.093, 0.056, 0.021), 6)
    for j in range(5 if mesh.far else 13):
        if j in (2, 6, 7, 11):
            continue
        t = (0.14 + 0.038 * j) if upright else (0.15 if seed == 712 else 0.29) + 0.038 * j
        a = 4.2 + 0.61 * sin(1.32 * j) if upright else 2.87 + 0.37 * sin(2 * j)
        p = add(center(t), radial(a), width(t) * 0.926)
        brackets(mesh, p, a if upright else -1.61, radius * u(0.176, 0.39), j)
    if not upright:
        # A continuous velvet mat hugs the bark. Sink the margins into the ridges.
        prev = None
        steps, width_steps = (19, 8) if mesh.far else (54, 21)
        for k in range(steps + 1):
            row = []
            f = k / steps
            for i in range(width_steps + 1):
                v = i / width_steps
                a = 0.71 + v * 1.88 + 0.19 * cos(21 * f + seed) + 0.115 * sin(42 * f + 5 * v)
                t = 0.045 + 0.87 * f + 0.003 * sin(11 * v + seed)
                d = radial(a)
                h = 0.103 + 0.05 * sin(47 * t + 5 * a) + 0.023 * cos(18 * a - 20 * t)
                h -= 0.22 * max(0, 1 - min(i, k, steps - k, width_steps - i) / 1.62)
                r = width(t) * (1 + 0.076 * sin(7 * a + 2 * t) + 0.044 * cos(11 * a - t) + h)
                p = add(center(t), d, r)
                row.append(
                    mesh.vert(
                        "moss",
                        p,
                        d,
                        (0.72, 0.78, 0.61),
                        moss=1,
                        uv=(radius * a * 1.4, -length * t * 1.4),
                        tangent=cross(axis, d),
                    )
                )
            if prev:
                join(mesh, "moss", prev, row)
            prev = row
        for j in range(0 if mesh.far else 85):
            t, a = u(0.11, 0.86), u(1, 2.14)
            p = add(
                center(t), radial(a), width(t) * (1.07 + 0.076 * sin(7 * a + 2 * t) + 0.044 * cos(11 * a - t))
            )
            s = u(0.128, 0.28) * radius
            cushion(mesh, p, (s * 1.48, s, s * 0.52), j)
            if not mesh.far and j % 2:
                moss_tips(mesh, rng, add(p, UP, s * 0.46), s)
    if seed == 418:
        for j, t in enumerate((0.27, 0.61, 0.73)):
            p = add(center(t), UP, 1.78 * radius / 2)
            height = (0.57, 1.09, 0.32)[j]
            path = [p, add(p, ray(j, 6), height / 6)]
            tube(mesh, "sugi", path, (0.018, 0.004), 5)
            for k in range(0, 33, 3 if mesh.far else 1):
                s = k / 33
                spray(
                    mesh,
                    rng,
                    0,
                    lerp(*path, s),
                    ray(2.39 * k, 0.34 + s),
                    height * (0.39 - 0.25 * s) * (1.36 if mesh.far else 1),
                    0.42,
                )
