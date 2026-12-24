"""Court timbers, turned work and pitched tile roofs. All building dimensions in metres."""

from math import sin, cos, tau
from pathlib import Path
import sys

KIT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(KIT.parent / "kaido/source"))
from craft import Model, SURFACES, cross, sub, unit

SURFACES.update(
    tile=("rock_surface", 1.2, (0.065, 0.16, 0.225), 0.18),
    lacquer=("rough_wood", 1.34, (0.84, 0.095, 0.054), 0.28),
    timber=("rough_wood", 1.18, (0.17, 0.118, 0.11), 0.37),
    plaster=("white_plaster_02", 2.4, (0.65, 0.71, 0.65), 0.53),
    earth=("white_plaster_02", 1.6, (0.56, 0.32, 0.18), 0.95),
    bamboo=("rough_wood", 0.47, (1, 0.92, 0.37), 0.35),
    bronze=(None, 1, (0.51, 0.29, 0.105), 0),
    patina=(None, 1, (0.034, 0.105, 0.095), 0),
    void=(None, 1, (0.005, 0.011, 0.014), 0),
    silk=(None, 1, (0.38, 0.008, 0.016), 0),
    ember=(None, 1, (1, 0.2, 0.05), 0),
    pearl=(None, 1, (0.43, 0.72, 0.63), 0),
    glass=(None, 1, (0.036, 0.087, 0.079), 0),
    spring=(None, 1, (0.042, 0.21, 0.17), 0),
)


def steps(n):
    return [i / n for i in range(n + 1)]


def shift(p, z):
    return (*p[:2], p[2] + z)


class Court(Model):
    def material(self, mat, texture):
        surf, tex = super().material(mat, texture)
        pbr = surf["pbrMetallicRoughness"]
        if mat == "patina":
            pbr.update(metallicFactor=0.58, roughnessFactor=0.38)
        if mat == "ember":
            surf["emissiveFactor"] = [1, 0.137, 0.021]
        if mat == "pearl":
            surf["emissiveFactor"] = [0.33, 0.75, 0.64]
        if mat == "glass":
            surf["emissiveFactor"] = [0.009, 0.028, 0.022]
        if mat == "spring":
            pbr.update(baseColorFactor=[1, 1, 1, 0.62], roughnessFactor=0.15)
            surf.update(alphaMode="BLEND", doubleSided=True)
        return surf, tex

    def solid(self, mat, rings, k=1, grain=2):
        tint = (k,) * 3
        self.face(mat, rings[0][::-1], tint, grain=grain)
        for a, b in zip(rings, rings[1:]):
            for i in range(len(a)):
                self.face(mat, [a[i - 1], a[i], b[i], b[i - 1]], tint, grain=grain)
        self.face(mat, rings[-1], tint, grain=grain)

    def box(self, mat, x, y, z, w, d, h, k=1, bevel=0):
        # Horizontal centre and bottom elevation, with optional eased stone edges.
        bevel = min(bevel, w / 4, d / 4, h / 4) if not self.far else 0
        profile = [(0, 0), (h, 0)] if not bevel else [(0, bevel), (bevel, 0), (h - bevel, 0), (h, bevel)]
        self.solid(
            mat,
            [
                [
                    (x + i * (w / 2 - b), y + j * (d / 2 - b), z + t)
                    for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))
                ]
                for t, b in profile
            ],
            k,
            max(range(3), key=(w, d, h).__getitem__),
        )

    def rod(self, mat, path, r, sides=8, k=1):
        # Parallel transport around the bends keeps each corner blade continuous.
        rings = []
        n = max(4, sides // 2) if self.far else sides
        u = None
        for j, p in enumerate(path):
            axis = unit(sub(path[min(j + 1, len(path) - 1)], path[max(0, j - 1)]))
            if u is None:
                u = (0, 0, 1) if abs(axis[2]) < 0.95 else (1, 0, 0)
            v = unit(cross(axis, u))
            u = cross(v, axis)
            radius = r[j] if isinstance(r, list) else r
            rings.append(
                [
                    tuple(
                        p[m] + radius * (cos(i * tau / n) * u[m] + sin(i * tau / n) * v[m]) for m in range(3)
                    )
                    for i in range(n)
                ]
            )
        self.solid(mat, rings, k, max(range(3), key=lambda i: abs(axis[i])))

    def ring(self, mat, x, y, z, radius, width, start=0, end=tau, depth=1):
        self.rod(
            mat,
            [
                (x + radius * cos(a), y, z + depth * radius * sin(a))
                for a in [start + t * (end - start) for t in steps(14 if self.far else 38)]
            ],
            width,
            6,
        )

    def bracket(self, x, y, z, s=1):
        # Stacked dou blocks, paired gong and stepped projecting arms.
        for i in range(2 if self.far else 3):
            h = z + s * i * 0.22
            a = (0.72 + i * 0.45) * s
            self.box("timber", x, y, h, a, 0.21 * s, 0.14 * s)
            self.box("lacquer", x, y, h + 0.075 * s, 0.22 * s, a, 0.14 * s)
            if not self.far:
                for t in (-1, 1):
                    for dx, dy in ((t, 0), (0, t)):
                        self.box(
                            "patina" if i == 2 else "lacquer",
                            x + dx * a * 0.39,
                            y + dy * a * 0.39,
                            h + 0.115 * s,
                            0.26 * s,
                            0.26 * s,
                            0.15 * s,
                            bevel=0.033 * s,
                        )
        self.box("timber", x, y, z + 0.37 * s, 0.46 * s, 0.46 * s, 0.33 * s)

    def post(self, x, y, z, h, r=0.21):
        self.rod("lacquer", [(x, y, z), (x, y, z + h)], [r, r * 0.91], 14)
        self.box("stone", x, y, z, r * 2.66, r * 2.66, r * 0.83, bevel=0.034)
        for a in (r * 0.79, h - r):
            self.rod("patina", [(x, y, z + a), (x, y, z + a + r)], [r * 1.17, r * 1.08], 12)
            if not self.far:
                self.rod("bronze", [(x, y, z + a + r * 0.68), (x, y, z + a + r * 0.83)], r * 1.19, 12)

    def horn(self, x, y, z, dx, dy, length):
        # The last two rings share XY exactly. The tangent is vertical at the tip.
        profile = [
            (0, 0, 0.105),
            (0.26, 0.089, 0.083),
            (0.47, 0.26, 0.059),
            (0.59, 0.48, 0.041),
            (0.625, 0.71, 0.022),
            (0.625, 1, 0.0012),
        ]
        if self.far:
            profile = profile[::2] + profile[-1:]
        path = [(x + dx * a * length, y + dy * a * length, z + b * length) for a, b, _ in profile]
        self.rod("patina", path, [r * length for _, _, r in profile], 8)
        if not self.far:
            self.rod(
                "bronze",
                [(p[0], p[1], p[2] + r * length * 0.96) for p, (_, _, r) in zip(path, profile)],
                [0.17 * r * length for _, _, r in profile],
                5,
            )
            # Inward curl on the underside of the blade.
            self.rod(
                "bronze",
                [
                    (x + dx * a * length, y + dy * a * length, z + b * length)
                    for a, b in (
                        (0, 0),
                        (0.17, -0.06),
                        (0.29, -0.031),
                        (0.32, 0.055),
                        (0.255, 0.092),
                        (0.21, 0.04),
                    )
                ],
                length * 0.021,
                6,
            )

    def roof(self, w, d, z, rise, hook, ridge=None):
        """Half spans. Fan the barrels out between a narrow ridge and a curled eave."""
        a = ridge if ridge is not None else max(0.22, w - d * 0.78)
        lift = 0.42 * hook
        thickness = min(0.23, 0.085 + 0.085 * rise)
        for side in range(4):
            sign = 1 if side < 2 else -1

            def at(s, t):
                u = a + (w - a) * t
                v = 0.06 + (d - 0.06) * t
                x, y = (u, s * v) if side % 2 else (s * u, -v)
                return (x * sign, y * sign, z + rise * max(0, 1 - t) ** 2.05 + lift * abs(s) ** 4 * t**3)

            span = d if side % 2 else w
            n = max(8, round(2 * span / (0.97 if self.far else 0.34)))
            ss = [2 * t - 1 for t in steps(n)]
            ts = steps(5 if self.far else 10)
            for j, s in enumerate(ss[:-1]):
                b = ss[j + 1]
                for l, t in enumerate(ts[:-1]):
                    v = ts[l + 1]
                    quad = [at(s, t), at(s, v), at(b, v), at(b, t)]
                    self.face("tile", quad, (0.87 + 0.10 * cos(j * 13.4 + l * 1.2),) * 3)
                    self.face("timber", [shift(p, -thickness) for p in reversed(quad)])
                p, q = at(s, 1), at(b, 1)
                self.face("patina", [p, shift(p, -thickness), shift(q, -thickness), q])
                if not self.far:
                    # Half-round rolls, end of each rafter and brass nail head.
                    self.rod("tile", [at(s, t) for t in ts], [0.015 + 0.055 * t for t in ts], 6, 1.45)
                    mid = (s + b) / 2
                    end = shift(at(mid, 1), -thickness)
                    self.rod(
                        "lacquer", [shift(at(mid, t), -thickness) for t in (0.64, 0.78, 0.9, 1)], 0.071, 5
                    )
                    self.rod("bronze", [end, shift(at(mid, 1.008), -thickness)], 0.048, 6)
            self.rod("bronze", [shift(at(s, 1), -thickness * 0.57) for s in ss], 0.031, 6)
            self.rod("patina", [shift(at(-1, t), 0.037) for t in ts], 0.14, 8)
            p = at(-1, 1)
            self.horn(*p, 0.707 if p[0] > 0 else -0.707, 0.707 if p[1] > 0 else -0.707, hook)
        self.box("patina", 0, 0, z + rise - thickness, 2 * a + 0.13, 0.33, thickness + 0.21)
        self.box("bronze", 0, 0, z + rise + 0.17, 2 * a + 0.23, 0.36, 0.045)
        for i in (-1, 1):
            self.horn(i * a, 0, z + rise + 0.15, i, 0, hook * 0.59)
