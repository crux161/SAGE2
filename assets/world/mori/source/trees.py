"""Branch architecture for sugi, keyaki and trident maple."""

from math import cos, pi, sin, tau
from random import Random

from mesh import BARK, UP, add, along, cross, cushion, lerp, mul, ray, side, tube, unit


def spray(mesh, rng, species, origin, direction, length, tilt=0, value=1):
    """Fold a textured shoot about its rachis and curl the tip."""
    d = unit(direction)
    u = side(d)
    u = add(mul(u, cos(tilt)), cross(d, u), sin(tilt))
    n = cross(d, u)
    atlas_row = rng.randrange(2)
    slot = 3 if species == 0 and (length < 0.4 or atlas_row == 1) else species
    width = length * rng.uniform(0.38, 0.54)
    light = value * rng.uniform(0.65, 1.07)
    color = mul(((0.79, 0.96, 0.86), (0.90, 1, 0.74), (0.79, 0.99, 0.94))[species], light)
    rows = [0, 1] if mesh.far else [0, 0.53, 1]
    prev = None
    for f in rows:
        center = add(add(origin, d, length * (f - 0.016)), n, length * 0.125 * f * f)
        row = []
        for s in [-1, 1] if mesh.far else [-1, 0, 1]:
            p = add(add(center, u, s * width), n, -length * 0.087 * abs(s) * (1 - f * 0.4))
            normal = unit(add(add(n, u, 0.25 * s), d, -0.24 * f))
            uv = ((slot + 0.5 + 0.495 * s) / 4, (atlas_row + 0.994 - f * 0.988) / 2)
            row.append(
                mesh.vert("spray", p, normal, mul(color, 0.66 + 0.38 * f), 0.67 + 0.32 * f, 0, uv, u, 1)
            )
        if prev:
            for k in range(len(row) - 1):
                mesh.poly("spray", [prev[k], row[k], row[k + 1], prev[k + 1]])
        prev = row


def roots(mesh, rng, mat, radius, count, hollow=False):
    u = rng.uniform
    for j in range(count):
        a = j * tau / count + u(-0.2, 0.2)
        r = radius * u(0.78, 1.25)
        path = [add((0, 0, r * (0.48 if hollow else 1.36)), ray(a), r * (0.52 if hollow else 0.45))]
        for t, z in ((1.05, 0.31 if hollow else 0.53), (1.67, 0.24), (2.45, 0.12), (3.3, -0.01), (4, -0.19)):
            a += u(-0.25, 0.25)
            path.append(mul(ray(a, z / t), t * r))
        tube(
            mesh,
            mat,
            path,
            [r * k for k in (0.56, 0.48, 0.39, 0.26, 0.14, 0.052)],
            5 if mesh.far else 11,
            flare=0.82,
        )
        if not mesh.far:
            start = path[3]
            tip = add(start, ray(a + 1.12, -0.21), r * 1.42)
            tube(
                mesh,
                mat,
                [start, add(lerp(start, tip, 0.47), ray(a), r * 0.27), tip],
                (0.159 * r, 0.107 * r, 0.05 * r),
                6,
            )
        if r > 0.12 and j % 4 != 3:
            # One tapering mantle follows the upper ridge and disappears into the root.
            mantle, radii = [], []
            steps = 5 if mesh.far else 12
            for k in range(steps + 1):
                t = k / steps
                f = 0.23 + (0.55 + 0.09 * sin(j)) * t
                p = along(path, f)
                rad = r * (0.60 - 0.563 * f)
                spread = 0.82 + 0.12 * sin(12 * t + j) + 0.06 * cos(18 * t)
                d = add(p, ray(a + pi / 2), rad * 0.14 * sin(8 * t + j))
                mantle.append(add(d, UP, rad * (0.25 + 0.12 * sin(5 * t + j))))
                radii.append(rad * spread * (0.32 + 0.69 * sin(pi * t) ** 0.38))
            tube(mesh, "moss", mantle, radii, 6 if mesh.far else 12, tint=(0.65, 0.74, 0.59), cap=False)
            if not mesh.far:
                for k in (4, 5, 8):
                    p = add(mantle[k], UP, radii[k] * 0.89)
                    cushion(mesh, p, mul((0.19, 0.14, 0.063), r), j + k)


def stem(rng, p, d, length, count, wobble):
    result = [p]
    for _ in range(count):
        drift = ray(rng.uniform(0, tau), rng.uniform(-1, 1))
        result.append(add(result[-1], unit(add(d, drift, wobble)), length / count))
    return result


def cedar(mesh, stage):
    rng = Random(412 + stage)
    leaves = Random(771 + stage)
    u = rng.uniform
    height, radius, foot, breadth, count = [
        (2.35, 0.043, 0.08, 0.66, 34),
        (16.8, 0.31, 0.39, 2.95, 93),
        (22.8, 1.08, 0.45, 4.95, 78),
    ][stage]
    veteran = stage == 2
    path, radii = [], []
    for j in range(25):
        t = j / 24
        lean = (0.036, -0.025, 0.067)[stage]
        path.append((height * t * (lean + 0.015 * sin(8 * t)), height * t * 0.022 * cos(5 * t), height * t))
        radii.append(radius * (1 + 0.62 * (1 - t) ** 25 - t ** (1.37 if veteran else 1.12) * 0.97))
    path.insert(0, (0, 0, -min(radius, 0.36)))
    radii.insert(0, radius * 1.65)
    tube(mesh, "sugi", path, radii, 9 if mesh.far else (12, 21, 35)[stage], flare=1.25)
    roots(mesh, rng, "sugi", radius, 11 if veteran else 7)

    def trunk(f):
        return along(path, (1 + 24 * f) / 25)

    # The shaded lower bole sheds old limbs, leaving irregular broken pegs.
    for j in range(stage * 10):
        t = u(0.115, foot + 0.04)
        length = radius * u(1.2, 2.86)
        stub = stem(rng, trunk(t), ray(2.4 * j, u(-0.57, 0.26)), length, 3, 0.19)
        tube(mesh, "sugi", stub, [radius * k for k in (0.25, 0.17, 0.12, 0.074)], 5)
        if j % 3 == 1:
            tip = stem(rng, stub[2], ray(2.4 * j + 0.83, 0.53), length * 0.42, 2, 0.35)
            tube(mesh, "sugi", tip, [radius * k for k in (0.075, 0.048, 0.027)], 5)
    for j in range(count):
        f = (j + u(0, 0.7)) / count
        z = foot + (0.994 - foot) * f
        a = 2.39996 * j + u(-0.32, 0.32)
        spread = (1 - f) ** (0.28 if veteran else 0.74)
        span = breadth * (0.08 + spread) * u(0.67, 1.22)
        if veteran:
            span *= 0.9 + 0.24 * sin(11 * f + 0.34 * a)
        droop = u(-0.51, -0.13) + 0.51 * f
        offset = u(-0.22, 0.22)
        bough = []
        for k in range(7):
            s = k / 6
            rise = droop * s + 0.32 * s**3 + 0.09 * sin(s * pi)
            p = add(trunk(z), ray(a + offset * s), span * s)
            bough.append(add(p, UP, span * rise))
        girth = min(radius * (1.06 - z) * 0.58, 0.047 * span)
        tube(
            mesh,
            "sugi",
            bough,
            [girth * (1 - 0.95 * k / 6) for k in range(7)],
            4 if mesh.far else 7,
            wind=0.3,
        )
        tips = 6 if stage == 0 else 10
        for k in range(tips):
            s = 0.21 + 0.79 * k / (tips - 1)
            sign = (-1) ** k
            az = a + sign * u(0.64, 1.34) * (1 - 0.49 * s)
            length = span * (1.23 - s) * u(0.30, 0.65)
            p = along(bough, s)
            q = add(p, ray(az, u(-0.26, 0.44)), length)
            if not mesh.far and length > 0.19:
                tube(mesh, "sugi", [p, q], (0.016 * span, 0.003 * span), 4, wind=0.53)
            n = 3 if stage == 0 else 6
            for m in range(n):
                v = m / (n - 1)
                yaw = az + (-1) ** m * u(0.1, 0.94)
                d = ray(yaw, u(-0.49, 0.64) + 0.85 * f**3 + 0.39 * v)
                size = (0.235, 0.73, 0.95)[stage] * u(0.74, 1.28) * (1 - 0.38 * f**5)
                tilt = u(-1.08, 1.08)
                if mesh.far and m % 2 == 0:
                    continue
                spray(
                    mesh,
                    leaves,
                    0,
                    lerp(p, q, v),
                    d,
                    size * (1.38 if mesh.far else 1),
                    tilt,
                    0.83 + 0.22 * f + 0.12 * v,
                )
    if veteran:
        # One competing leader survives below the damaged crown.
        start = trunk(0.48)
        leader = [add(start, (-0.48 - 0.68 * (1 - t), -0.138, 1), t * 8.35) for t in (0, 0.18, 0.41, 0.68, 1)]
        tube(mesh, "sugi", leader, (0.48, 0.38, 0.29, 0.23, 0.095), 8 if mesh.far else 16)
        for i in range(25):
            s = 0.38 + 0.62 * i / 24
            a = 2.4 * i
            twig = stem(rng, along(leader, s), ray(a, 0.29), u(1.3, 2.85) * (1.3 - 0.6 * s), 4, 0.25)
            tube(mesh, "sugi", twig, (0.099, 0.075, 0.048, 0.029, 0.009), 5)
            for j in range(0, 25, 3 if mesh.far else 1):
                spray(
                    mesh,
                    leaves,
                    0,
                    along(twig, 0.24 + 0.76 * j / 24),
                    ray(a + leaves.uniform(-1.18, 1.18), leaves.uniform(-0.5, 0.72)),
                    1.32 if mesh.far else 0.94,
                    leaves.uniform(-1, 1),
                )


def deciduous(mesh, species, mature):
    mat = BARK[species]
    rng = Random(282 + 13 * species + int(mature))
    leaves = Random(981 + species)
    u = rng.uniform
    maple = species == 2
    h = (6.5 if mature else 2.9) if maple else (13.3 if mature else 4.8)
    r = h * (0.033 if mature else 0.019)
    lean = (-0.142 if mature else 0.17) if maple else 0.038
    path = [(0, 0, -r), (0, 0, 0)]
    for j in range(1, 10):
        t = j / 9
        path.append(mul((t * (lean + 0.027 * sin(t * 6)), t * 0.045 * cos(t * 6), t * 0.59), h))
    tube(
        mesh,
        mat,
        path,
        [r * k for k in (1.55, 1.49, 1.14, 1, 0.91, 0.84, 0.78, 0.59, 0.42, 0.32, 0.16)],
        8 if mesh.far else 21,
        flare=1,
    )
    roots(mesh, rng, mat, r, 7)
    arms = 10 if mature else 7
    for j in range(arms):
        t = j / (arms - 1)
        a = j * 2.39996 + u(-0.19, 0.19)
        start = along(
            path,
            (0.12 if maple and not mature else 0.25 if maple else 0.44)
            + (0.88 if maple and not mature else 0.75 if maple else 0.56) * t,
        )
        slope = (0.43 + 0.97 * t if maple else 0.78 + 1.15 * t) + u(-0.22, 0.31)
        axis = unit(ray(a, slope))
        fork = stem(rng, start, axis, h * (0.40 - 0.164 * t) * u(0.78, 1.17), 6, 0.34)
        tube(
            mesh,
            mat,
            fork,
            [r * (0.56 - 0.28 * t) * (1 - k * 0.148) for k in range(7)],
            5 if mesh.far else 10,
            wind=0.17,
        )
        for k in range(6):
            f = 0.21 + 0.158 * k
            az = a + (-1) ** k * u(0.37, 1.55)
            bough = stem(rng, along(fork, f), unit(ray(az, u(0.09, 1.89))), h * u(0.11, 0.23), 4, 0.48)
            tube(
                mesh,
                mat,
                bough,
                [r * x for x in (0.164, 0.119, 0.085, 0.051, 0.019)],
                3 if mesh.far else 6,
                wind=0.38,
            )
            for m in range(5 if mature else 3):
                yaw = az + u(-1.9, 1.9)
                p = along(bough, 0.28 + (0.18 if mature else 0.36) * m)
                q = add(p, unit(ray(yaw, u(-0.59, 1.46))), h * u(0.062, 0.117))
                if not mesh.far:
                    tube(mesh, mat, [p, q], (0.044 * r, 0.009 * r), 4, wind=0.54)
                n = 15 if mature else 8
                for k2 in range(n):
                    az2 = yaw + (-1) ** k2 * u(0, 1.74)
                    v = k2 / (n - 1)
                    d = ray(az2, u(-0.92, 1.32))
                    length = h * u(0.045, 0.086) * (1 if mature else 1.46)
                    tilt = u(-1.18, 1.18)
                    if mesh.far and k2 % 3 != 1:
                        continue
                    spray(
                        mesh,
                        leaves,
                        species,
                        lerp(p, q, v),
                        d,
                        length * (1.65 if mesh.far else 1),
                        tilt,
                        0.79 + 0.21 * t + 0.13 * v,
                    )
