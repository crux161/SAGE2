"""Eye-level evergreen foliage, arching fronds, herb layer and dry litter."""

from math import cos, pi, sin, tau
from random import Random

from mesh import UP, add, along, cross, lerp, mul, ray, tube, unit
from trees import stem


def blade(mesh, base, direction, width, length, drop, color, roll=0, wind=0.5, mat="leaf", tip=0):
    """A folded lamina with a lighter midrib. Width is the half-span."""
    d = unit(direction)
    transverse = unit(cross(UP, d))
    edge = add(mul(transverse, cos(roll)), cross(d, transverse), sin(roll))
    prev = None
    steps = 2 if mesh.far else 5
    for i in range(steps + 1):
        f = i / steps
        p = add(add(base, d, length * f), UP, -drop * f * f)
        r = width * (sin(pi * f) ** 0.74 + tip * f) if 0 < i < steps else 0
        if mesh.far:
            rib = [add(p, edge, -r), add(p, edge, r)]
        else:
            mid = add(p, UP, r * 0.29)
            rib = [add(p, edge, -r), mid, add(p, edge, r)]
        if prev:
            for j in range(len(rib) - 1):
                pts = [prev[j], rib[j], rib[j + 1], prev[j + 1]]
                shades = [0.68, 0.81, 1.28, 1.13] if not j else [1.13, 1.28, 0.91, 0.79]
                if i == 1:
                    pts.pop()
                    shades.pop()
                if i == steps:
                    pts.pop(1)
                    shades.pop(1)
                mesh.face(mat, pts, color, wind, colors=[mul(color, v * (0.68 + 0.46 * f)) for v in shades])
        prev = rib


def shrub(mesh):
    rng = Random(3402)
    u = rng.uniform
    # Radiating woody stems, secondary forks and successive terminal rosettes.
    for j in range(15):
        a = 2.4 * j
        lift = 0.51 + j / 14
        path = stem(rng, (0, 0, -0.055), unit(ray(a, lift)), u(0.61, 0.84), 5, 0.35)
        tube(mesh, "kaede", path, (0.028, 0.021, 0.016, 0.011, 0.008, 0.005), 4 if mesh.far else 7)
        for k in range(5):
            az = a + (-1) ** k * u(0.2, 1.73)
            twig = stem(
                rng, along(path, 0.37 + 0.15 * k), unit(ray(az, u(0.54, 1.92))), u(0.15, 0.34), 3, 0.39
            )
            tube(mesh, "kaede", twig, (0.009, 0.006, 0.005, 0.003), 4, wind=0.3)
            for m in range(18):
                t = 0.46 + 0.53 * m / 17
                angle = az + 2.4 * m
                direction = ray(angle, u(-0.61, 0.08) + 0.86 * m / 17)
                tint = lerp((0.033, 0.107, 0.029), (0.156, 0.312, 0.058), (m / 17) ** 3)
                length = u(0.082, 0.139)
                roll = u(-0.78, 0.78)
                if mesh.far and m % 2:
                    continue
                blade(
                    mesh,
                    along(twig, t),
                    direction,
                    length * (0.27 if mesh.far else 0.165),
                    length * (1.17 if mesh.far else 1),
                    0.031,
                    tint,
                    roll,
                    0.56,
                    tip=0.24,
                )


def fern(mesh):
    rng = Random(107)
    u = rng.uniform
    for j in range(19):
        a = j * 2.39996
        reach = u(0.56, 1.06)
        elevation = j / 19
        scale = 1 - 0.48 * elevation
        tint = (0.31, 0.192, 0.048) if j < 3 else (0.056, 0.185, 0.031)

        def rib(t, a=a, reach=reach, elevation=elevation, scale=scale):
            yaw = a + 0.17 * sin(3 * t)
            z = (1.47 * t - (1.42 - 0.93 * elevation) * t * t) * reach - 0.041
            return add((0, 0, z), ray(yaw), reach * (0.05 + scale * t**1.3))

        path = [rib(k / 13) for k in range(14)]
        tube(
            mesh,
            "leaf",
            path,
            [reach * (0.0067 - 0.00047 * k) for k in range(14)],
            3,
            wind=0.4,
            tint=(0.26, 0.25, 0.044),
            cap=False,
        )
        for i in range(64):
            t = 0.18 + 0.81 * i / 63
            a2 = a + 0.17 * sin(3 * t)
            spread = (-1) ** i * (1.53 - 0.64 * t)
            direction = ray(a2 + spread, u(0.16, 0.62) - 0.63 * t + 0.36 * elevation)
            length = reach * (0.039 + 0.117 * sin(t * pi) ** 0.82) * (1 - 0.53 * t)
            tone = mul(tint, u(0.65, 1.45) * (0.89 + 0.25 * t))
            if mesh.far and i % 4 >= 2:
                continue
            blade(
                mesh,
                rib(t),
                direction,
                reach * (0.032 if mesh.far else 0.0154) * (1.14 - 0.52 * t),
                length,
                length * 0.29,
                tone,
                0.29 * sin(t * 5 + j),
                0.2 + 0.72 * t,
            )


def sedge(mesh):
    rng = Random(481)
    u = rng.uniform
    for i in range(296):
        a = i * 2.39996
        radial = u(0.02, 0.185)
        base = mul(ray(a, -0.32), radial)
        h = u(0.32, 0.67) * (1 - 1.72 * radial)
        reach = u(0.16, 0.49)
        droop = u(0.19, 0.81)
        width = u(0.003, 0.008)
        color = rng.choice(
            [
                (0.15, 0.255, 0.048),
                (0.28, 0.37, 0.048),
                (0.053, 0.16, 0.024),
                (0.089, 0.23, 0.043),
                (0.38, 0.254, 0.067),
            ]
        )
        if mesh.far and i % 3:
            continue
        count = 3 if mesh.far else 10
        prev = None
        for k in range(count + 1):
            t = k / count
            p = add(base, ray(a + 0.31 * t), reach * t * t)
            p = add(p, UP, h * (1.44 * t - (0.47 + droop) * t**3))
            axis = ray(a + pi / 2, t * 0.78)
            w = width * (1 - t**3) * (2.3 if mesh.far else 1)
            row = [add(p, axis, -w), add(p, axis, w)]
            if prev:
                mesh.face(
                    "leaf",
                    [prev[0], *row, prev[1]] if w else [prev[0], p, prev[1]],
                    mul(color, 0.46 + t * 0.71),
                    0.12 + 0.78 * t,
                )
            prev = row


def sorrel(mesh):
    rng = Random(155)
    u = rng.uniform
    for i in range(106):
        a = i * 2.39996
        base = mul(ray(a), u(0.01, 0.245))
        h = u(0.055, 0.141)
        top = add(base, ray(a, 1.7), h / 1.7)
        color = mul((0.146, 0.342, 0.039), u(0.62, 1.28))
        r = u(0.026, 0.049)
        if mesh.far and i % 2:
            continue
        tube(
            mesh,
            "leaf",
            [add(base, UP, -0.012), top],
            (0.0014, 0.00075),
            3,
            wind=0.54,
            tint=(0.132, 0.16, 0.028),
            cap=False,
        )
        for j in range(3):
            yaw = a + tau * j / 3
            out = ray(yaw, 0.16)
            side = ray(yaw + tau / 4)
            # A shallow V and notched, rounded lobes on each of three leaflets.
            for s in (-1, 1):
                edge = [(0, 0.75), (0.24, 0.94), (0.44, 0.91), (0.55, 0.64), (0.38, 0.35)]
                if mesh.far:
                    edge = edge[::2]
                points = [add(add(add(top, out, r * y), side, s * x * r), UP, 0.51 * x * r) for x, y in edge]
                for k in range(1, len(points)):
                    tri = [top, points[k - 1], points[k]]
                    mesh.face(
                        "leaf",
                        tri if s > 0 else tri[::-1],
                        color,
                        0.61,
                        colors=[color, mul(color, 1.16), color],
                    )
        if i % 9 == 0:
            bud = add(top, UP, 0.047)
            tube(mesh, "leaf", [top, bud], (0.00094, 0.00071), 3, tint=color, wind=0.67)
            for j in range(5):
                blade(
                    mesh,
                    bud,
                    ray(a + tau * j / 5, 0.93),
                    0.0058,
                    0.016,
                    0.004,
                    (0.97, 0.81, 0.89),
                    wind=0.82,
                    tip=0.39,
                )


def litter(mesh):
    rng = Random(916)
    u = rng.uniform
    for i in range(7):
        p = mul(ray(i * 2.4), u(0.04, 0.53))
        path = [add(p, UP, 0.018)]
        for k in range(4):
            q = add(path[-1], ray(i + u(-0.48, 0.48)), u(0.074, 0.22))
            path.append((q[0], q[1], u(0.008, 0.042)))
        tube(mesh, "sugi", path, (0.014, 0.012, 0.009, 0.007, 0.004), 5 if mesh.far else 8)
    for i in range(222):
        a = i * 2.39996
        p = add(mul(ray(a), u(0.04, 0.67)), UP, u(0.001, 0.007))
        d = ray(u(0, tau), u(-0.05, 0.17))
        length = u(0.05, 0.133)
        tint = rng.choice(
            [
                (0.28, 0.084, 0.018),
                (0.153, 0.056, 0.017),
                (0.415, 0.204, 0.045),
                (0.18, 0.152, 0.029),
                (0.091, 0.046, 0.022),
            ]
        )
        roll = u(-0.53, 0.53)
        if mesh.far and i % 2:
            continue
        blade(mesh, p, d, length * 0.31, length, -0.007, tint, roll, 0, "litter")
