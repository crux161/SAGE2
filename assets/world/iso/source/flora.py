"""Wind-trained black pine, dune blades, prostrate bindweed and seaside daisies."""

from math import cos, sin, pi, tau
from random import Random

from mesh import UP, add, along, lerp, mul, ray, tube, unit
from trees import spray, stem
from understory import blade


def pine(mesh, flag):
    # The seaward face loses branches and the surviving leaders turn inland (+X).
    rng = Random(194 if flag else 614)
    tips = Random(157)
    u = rng.uniform
    if flag:
        trunk = [
            (0, 0, -0.24),
            (0, 0, 0.05),
            (0.09, 0.03, 0.59),
            (0.46, 0, 1.05),
            (1.24, -0.09, 1.36),
            (1.67, -0.22, 1.72),
            (1.66, -0.12, 2.02),
            (2.32, 0, 2.57),
            (3.05, -0.13, 2.72),
            (3.41, 0, 2.96),
        ]
    else:
        trunk = [
            (0, 0, -0.31),
            (0, 0, 0.11),
            (0.04, 0.14, 1.06),
            (-0.22, 0.17, 1.61),
            (-0.26, 0, 2.46),
            (0.23, -0.14, 3.35),
            (0.91, -0.23, 4.02),
            (0.87, -0.11, 4.81),
            (1.15, 0.11, 5.27),
            (1.83, 0.18, 5.68),
        ]
    r = 0.207 if flag else 0.294
    tube(
        mesh,
        "pine",
        trunk,
        [r * k for k in (1.72, 1.5, 1, 0.92, 0.83, 0.73, 0.66, 0.46, 0.33, 0.13)],
        8 if mesh.far else 22,
        flare=0.85,
    )
    for j in range(9):
        a = 2.4 * j
        root = [(0, 0, 0.24)]
        for t, h in [(1.2, 0.47), (2.56, 0.16), (3.68, 0.05), (5.63, -0.38)]:
            a += u(-0.36, 0.29)
            root.append(mul(ray(a, h / t), t * r))
        tube(mesh, "pine", root, [r * v for v in (0.63, 0.45, 0.29, 0.17, 0.036)], 5 if mesh.far else 10)
    for j in range(5):
        dry = stem(rng, along(trunk, 0.3 + 0.117 * j), ray(2.31 + j * 0.84, 0.03), u(0.36, 0.96), 4, 0.51)
        tube(mesh, "pine", dry, [r * v for v in (0.42, 0.29, 0.23, 0.089, 0.031)], 6, tint=(0.94, 0.88, 0.72))
    for j in range(12):
        f = j / 11
        a = (-1) ** j * u(0.61, 1.83) if flag else j * 2.39996
        p = along(trunk, 0.39 + 0.61 * f)
        d = add(ray(a, u(-0.24, 0.26)), (1, 0, 0), 0.68 if flag else 0.17)
        reach = u(0.94, 2.23) * (0.88 if flag else 1.42) * (1.1 - 0.39 * f)
        main = stem(rng, p, unit(d), reach, 5, 0.28)
        main = [add(q, UP, 0.46 * (i / 5) ** 3) for i, q in enumerate(main)]
        tube(mesh, "pine", main, [r * (0.45 - 0.08 * k) for k in range(6)], 5 if mesh.far else 9, wind=0.12)
        for k in range(6):
            yaw = a + (-1) ** k * u(0.68, 1.41)
            direction = add(ray(yaw, u(0.18, 0.92)), (1, 0, 0), 0.52 if flag else 0)
            length = u(0.38, 0.83) * (0.84 if flag else 1.2)
            fork = stem(rng, along(main, 0.28 + 0.144 * k), unit(direction), length, 3, 0.37)
            tube(
                mesh,
                "pine",
                fork,
                [r * v for v in (0.155, 0.125, 0.081, 0.016)],
                4 if mesh.far else 7,
                wind=0.37,
            )
            for i in range(24):
                t = i / 23
                angle = yaw + 2.4 * i
                direction = add(ray(angle, u(0.22, 1.48)), (1, 0, 0), 0.61 if flag else 0.14)
                size = u(0.31, 0.54) * (0.9 if flag else 1.22)
                tilt = u(-1.33, 1.33)
                if not mesh.far or i % 3 == 0:
                    spray(
                        mesh,
                        tips,
                        0,
                        along(fork, 0.36 + 0.64 * t),
                        direction,
                        size * (1.57 if mesh.far else 1),
                        tilt,
                        0.82 + 0.24 * f + 0.13 * t,
                    )


def grass(mesh):
    rng = Random(52)
    u = rng.uniform
    for i in range(247):
        a = i * 2.4
        r = u(0.02, 0.22)
        h = u(0.42, 0.92) * (1 - 1.5 * r)
        w = u(0.0035, 0.0097)
        b = u(0.07, 0.31)
        tint = rng.choice(
            [(0.24, 0.324, 0.121), (0.36, 0.421, 0.2), (0.125, 0.241, 0.115), (0.51, 0.37, 0.132)]
        )
        if mesh.far and i % 3:
            continue
        steps = 4 if mesh.far else 10
        prev = None
        for k in range(steps + 1):
            t = k / steps
            p = add(mul(ray(a), r + b * t), (h * 0.76 * t * t, 0, h * (t - 0.54 * t**4) - 0.019))
            axis = ray(a + pi / 2 + 1.36 * t, 0.47 * t)
            width = w * (1 - t**4) * (1.95 if mesh.far else 1)
            row = [add(p, axis, -width), add(p, axis, width)]
            if prev:
                mesh.face(
                    "leaf",
                    [prev[0], *row, prev[1]] if width else [prev[0], p, prev[1]],
                    mul(tint, 0.62 + 0.45 * t),
                    wind=t,
                )
            prev = row
    for j in range(12):
        p = mul(ray(j * 2.4), u(0.03, 0.17))
        h = u(0.38, 0.71)
        path = [add(p, (0.49 * t * t * h, 0, t * h)) for t in (0, 0.27, 0.53, 0.78, 1)]
        tube(mesh, "leaf", path, [0.0028] * 5, 3, tint=(0.47, 0.4, 0.118), wind=0.66, cap=False)
        end = add(path[-1], (0.093, 0, 0.067))
        tube(
            mesh,
            "leaf",
            [path[-1], lerp(path[-1], end, 0.48), end],
            (0.008, 0.012, 0.002),
            5,
            tint=(0.68, 0.51, 0.24),
            wind=0.95,
            cap=False,
        )


def bindweed(mesh):
    rng = Random(804)
    for j in range(8):
        yaw = j * 2.39996
        vine = [(0, 0, 0.006)]
        for k in range(10):
            yaw += rng.uniform(-0.47, 0.47)
            p = add(vine[-1], ray(yaw), 0.063)
            vine.append(p)
            a = yaw + (-1) ** k * 1.35
            q = add(p, ray(a, 0.93), rng.uniform(0.027, 0.063))
            tube(mesh, "leaf", [p, q], (0.0027, 0.0016), 3, tint=(0.19, 0.23, 0.043), cap=False)
            leaves = []
            n = 7 if mesh.far else 14
            for i in range(n + 1):
                t = -2.88 + 5.76 * i / n
                d = 0.039 * (1 + 0.47 * cos(t))
                leaves.append(add(q, ray(a + t, 0.5 * abs(sin(t)) - 0.18 * cos(t)), d))
            for i in range(n):
                mesh.face(
                    "leaf",
                    [q, leaves[i], leaves[i + 1]],
                    (0.103, 0.26, 0.048),
                    0.5,
                    colors=[(0.26, 0.4, 0.079), (0.06, 0.201, 0.038), (0.12, 0.23, 0.056)],
                )
            if k == j + 1:
                base = add(q, UP, 0.034)
                tube(mesh, "leaf", [q, base], (0.0022, 0.0021), 4, tint=(0.27, 0.25, 0.03), cap=False)
                rows = []
                for h, w in [(0, 0.003), (0.021, 0.007), (0.041, 0.018), (0.048, 0.033), (0.047, 0.038)]:
                    row = []
                    for i in range(30 if not mesh.far else 15):
                        b = tau * i / (30 if not mesh.far else 15)
                        point = add(base, ray(a, 3.3), h / 3.3)
                        row.append(add(point, ray(b, 0.073 * cos(5 * b)), w * (1 + 0.091 * cos(5 * b))))
                    rows.append(row)
                for m in range(1, len(rows)):
                    for i in range(len(rows[m])):
                        color = (0.94, 0.66, 0.78) if i % (3 if mesh.far else 6) == 0 else (0.95, 0.184, 0.44)
                        mesh.face(
                            "petal",
                            [rows[m - 1][i - 1], rows[m - 1][i], rows[m][i], rows[m][i - 1]],
                            color,
                            0.73,
                            colors=[(1, 0.79, 0.91)] * 2 + [color] * 2 if m < 3 else None,
                        )
        tube(mesh, "leaf", vine, [0.003] * len(vine), 4, cap=False, tint=(0.27, 0.22, 0.083))


def daisy(mesh):
    rng = Random(44)
    u = rng.uniform
    for j in range(23):
        a = j * 2.4
        p = mul(ray(a), u(0.016, 0.26))
        q = add(p, ray(a, u(1.2, 2.34)), u(0.068, 0.14))
        tube(
            mesh,
            "leaf",
            [p, lerp(p, q, 0.5), q],
            (0.0041, 0.0026, 0.0019),
            4,
            tint=(0.136, 0.241, 0.05),
            wind=0.62,
            cap=False,
        )
        for i in range(12):
            angle = 2.4 * i + j
            length = u(0.047, 0.108)
            if not mesh.far or i % 2:
                blade(
                    mesh,
                    lerp(p, q, i / 19),
                    ray(angle, 0.78),
                    0.017,
                    length,
                    0.034,
                    (0.096, 0.22, 0.07),
                    tip=0.36,
                )
        if j % 4 == 0:
            continue
        n = 13 if mesh.far else 34
        for i in range(n):
            blade(
                mesh,
                q,
                ray(i * tau / n, 0.26 + 0.15 * sin(i * 2)),
                0.0056 if mesh.far else 0.0025,
                0.024 + 0.004 * cos(2 * i),
                0.004,
                (0.82, 0.61, 0.94) if j % 3 else (0.97, 0.89, 0.88),
                mat="petal",
            )
        tube(
            mesh,
            "petal",
            [q, add(q, UP, 0.006), add(q, UP, 0.008)],
            (0.008, 0.009, 0.001),
            10,
            tint=(0.97, 0.45, 0.024),
            cap=False,
        )
