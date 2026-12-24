"""Jointed lava columns, storm blocks and sorted beach cobbles."""

from math import cos, pi, sin, tau
from random import Random

import numpy as np
import trimesh


def basalt(mesh):
    """Linked corners keep the column tops in register across levels of detail."""
    vertices, faces = [], []
    for row in range(5):
        for i in range(13):
            rng = Random(183 + row * 25 + i)
            u = rng.uniform
            x = (i - 6 + 0.5 * (row % 2)) * 1.76
            y = (row - 2) * 1.527
            height = 4 + row * 2.14 + 2.2 * sin(0.51 * i) + u(-1.76, 1.43)
            height -= 2.3 * max(0, 1 - abs(i - 8) / 2)
            height = max(0.75, height)
            tilt = u(-0.21, 0.19)
            chips = [u(0.027, 0.38) for _ in range(6)]
            n = 6 if mesh.far else 12
            coarse = [(-1.85, 1), (0.42, 0.91), (height - 0.3, 0.97), (height, 0.78)]
            rings = (
                coarse
                if mesh.far
                else coarse[:2]
                + [(0.66, 0.92)]
                + [
                    (0.66 + (height - 1.3) * k / 5, 0.975 + u(-0.045, 0.035))
                    for k in range(1, 5)
                    if height > 2.3
                ]
                + [(height - 0.38, 0.985), (height - 0.095, 0.958), (height, 0.815)]
            )
            if height < 1.54:
                rings = [(-1.85, 0.97), (0.13, 0.92), (height - 0.21, 0.99), (height, 0.79)]
            start = len(vertices)
            for j, (z, r) in enumerate(rings):
                for q in range(n):
                    corner = q if mesh.far else q // 2
                    a = pi / 6 + tau * corner / 6
                    dx, dy = cos(a), sin(a)
                    if not mesh.far:
                        b = a + (1 if q % 2 else -1) * pi / 3
                        dx = 0.93 * dx + 0.07 * cos(b)
                        dy = 0.93 * dy + 0.07 * sin(b)
                    t = j / (len(rings) - 1)
                    zz = z + tilt * dx * t - (0.55 * chips[corner] if j == len(rings) - 1 else 0)
                    r0 = r * (1 + 0.037 * sin(1.17 * z + corner))
                    if j == len(rings) - 1:
                        r0 -= 0.54 * chips[corner]
                    vertices.append((x + dx * r0 + zz * 0.154, y + dy * r0 + zz * 0.052, zz))
                    if j:
                        k = start + n * j + q
                        h = start + n * j + (q + 1) % n
                        faces.extend([(k - n, h - n, h), (k - n, h, k)])
            for j in (0, len(rings) - 1):
                begin = start + j * n
                center = len(vertices)
                vertices.append(tuple(np.mean(vertices[begin : begin + n], axis=0)))
                for q in range(n):
                    tri = (center, begin + q, begin + (q + 1) % n)
                    faces.append(tri if j else tri[::-1])
    mesh.stone(vertices, faces, "lava", scale=3.1, color=(0.64, 0.79, 0.98), tide=1.12)


def block(mesh, center, axes, yaw, seed, *, detail=3, rough=0.07, tide=0.18, color=(1, 1, 1), kind="lava"):
    base = trimesh.creation.icosphere(subdivisions=detail - int(mesh.far))
    x, y, z = base.vertices.T

    def bevel(x):
        return np.sign(x) * abs(x) ** (0.72 if rough > 0.05 else 0.9)

    d = 1 + rough * (
        np.sin(5 * x + seed + 2 * z) * np.cos(5 * y - 3 * z)
        + 0.49 * np.sin(11 * z + 4 * x - 0.77 * seed)
        + 0.29 * np.cos(17 * x + 8 * y - z)
    )
    dx = axes[0] * (bevel(x) * d + z * 0.13)
    dy = axes[1] * (bevel(y) * d + x * 0.08)
    dz = axes[2] * (bevel(z) * d + x * 0.16 - y * 0.07)
    p = center + np.column_stack([dx * cos(yaw) - dy * sin(yaw), dx * sin(yaw) + dy * cos(yaw), dz])
    mesh.stone(p, base.faces, kind, scale=max(0.43, 1.9 * axes[0]), color=color, tide=tide)


def boulders(mesh):
    for i, (x, y, r, a) in enumerate(
        [
            (0, 0, 1.5, -0.55),
            (1.41, 0.32, 0.89, 0.6),
            (-1.26, -0.57, 0.61, 0.53),
            (0.92, -0.83, 0.52, 0.23),
            (1.49, -0.59, 0.22, 1.27),
            (-1.84, 0.45, 0.32, 1.8),
        ]
    ):
        block(
            mesh,
            (x, y, 0.17 * r),
            (r, r * 0.72, r * 0.69),
            a,
            i + 136,
            rough=0.115,
            tide=0.32,
            color=(0.71, 0.85, 1),
        )


def shingle(mesh):
    rng = Random(39)
    u = rng.uniform
    stones = []
    for _ in range(1050):
        x, y = u(-1.24, 1.24), u(-0.66, 0.66)
        r = u(0.038, 0.177) * (0.85 + 0.21 * y)
        if (x / 1.24) ** 2 + (y / 0.66) ** 2 > 1 or any(
            (x - a) ** 2 + (y - b) ** 2 < (0.86 * (r + s)) ** 2 for a, b, s in stones
        ):
            continue
        stones.append((x, y, r))
        tint = rng.choice([(0.76, 0.86, 0.93), (0.49, 0.48, 0.52), (0.84, 0.66, 0.45), (0.52, 0.59, 0.65)])
        kind = rng.choice(["shingle", "shingle", "tuff", "lava"])
        block(
            mesh,
            (x, y, 0.15 * r),
            (1.13 * r, 0.81 * r, u(0.36, 0.79) * r),
            u(0, pi),
            len(stones),
            detail=2,
            rough=0.031,
            tide=u(-0.06, 0.16),
            color=tint,
            kind=kind,
        )


def ribs(mesh):
    rng = Random(212)
    for i in range(9):
        r = rng.uniform(0.65, 1.24)
        block(
            mesh,
            ((i - 4) * 0.58, 0, 0.05),
            (0.36, 1.47 * r, r * 0.68),
            -0.21,
            172 + i,
            rough=0.088,
            tide=0.25,
            kind="tuff",
            color=(0.66, 0.75, 0.78),
        )
