"""Native mixed woods grown by the Miyawaki method, as a small forest simulation.

Akira Miyawaki planted the potential natural vegetation of a site: many native species of every layer, mixed at
random and set two to four to the square metre, then left alone. Competition for light does the rest. The saplings
race upwards, most die, and within a few decades a closed, many-layered evergreen wood stands there with a skirt
of shrubs (the mantle) along its edges. This module does the same on the island's ground:

  1. plant()   draws a random native mix, each species weighted by how well the spot suits it;
  2. grow()    runs yearly steps in which taller crowns shade shorter ones, and the shaded slow down or die;
  3. the survivors (place, species, height) go to flora.py as instances of the ProcThreeTree models.

Heights and rates are plausible round figures for warm-temperate coastal Japan, not a calibrated yield model.
"""
from dataclasses import dataclass

import numpy as np

from core import fbm, smooth


@dataclass(frozen=True)
class Species:
    layer: str            # canopy, middle or shrub
    top: float            # greatest height here, metres
    rate: float           # height growth in full light, metres a year when young
    shade: float          # light (0..1) at which growth stops; low means shade tolerant
    crown: float          # crown radius as a share of height
    leaf: float           # leaf area index inside the crown
    weight: float         # share in the planting mix
    salt: float           # tolerance of sea wind, 0..1
    damp: float           # preferred moisture, 0 dry ridge .. 1 wet ravine
    models: tuple         # tree packs, tallest first


MIX = {
    "camphor":   Species("canopy", 21, 0.95, 0.24, 0.40, 3.2, 1.0, 0.50, 0.50, ("camphor_a", "camphor_c", "camphor_b")),
    "blue oak":  Species("canopy", 17, 0.85, 0.16, 0.34, 3.6, 1.5, 0.55, 0.35, ("blueoak_a", "blueoak_c", "blueoak_b")),
    "evergreen oak": Species("canopy", 18, 0.85, 0.15, 0.28, 3.8, 1.5, 0.45, 0.50, ("evoak_a", "evoak_c", "evoak_b")),
    "zelkova":   Species("canopy", 19, 1.05, 0.34, 0.42, 2.4, 0.5, 0.25, 0.55, ("zelkova_a", "zelkova_b")),
    "katsura":   Species("canopy", 18, 1.00, 0.34, 0.30, 2.4, 0.4, 0.10, 0.85, ("katsura_a",)),
    "cedar":     Species("canopy", 27, 0.90, 0.22, 0.20, 4.0, 0.8, 0.15, 0.90, ("cedar_a", "cedar_b")),
    "hinoki":    Species("canopy", 19, 0.70, 0.18, 0.23, 4.0, 0.5, 0.25, 0.30, ("hinoki_a", "hinoki_b")),
    "black pine": Species("canopy", 11, 0.80, 0.42, 0.55, 1.6, 0.9, 1.00, 0.10, ("blackpine_a", "blackpine_b", "blackpine_c")),
    "maple":     Species("middle", 8, 0.55, 0.13, 0.42, 1.8, 0.5, 0.25, 0.65, ("maple_a", "maple_b")),
    "cherry":    Species("middle", 9, 0.75, 0.38, 0.40, 1.8, 0.25, 0.35, 0.45, ("cherry_a", "cherry_b")),
    "camellia":  Species("middle", 6, 0.35, 0.05, 0.28, 3.0, 1.6, 0.85, 0.45, ("camellia_a", "camellia_b")),
    "azalea":    Species("shrub", 1.7, 0.22, 0.20, 0.62, 2.0, 1.2, 0.70, 0.35, ("azalea",)),
    "sasa":      Species("shrub", 1.3, 0.35, 0.06, 0.75, 2.0, 1.4, 0.45, 0.60, ("sasa",)),
}
NAMES = list(MIX)
FIELDS = {k: np.array([getattr(s, k) for s in MIX.values()], float) for k in ("top", "rate", "shade", "crown", "leaf", "weight", "salt", "damp")}


def plant(x, y, salt, damp, rng):
    """A species for each planting hole: random, weighted by the mix and by how the spot suits it."""
    f = FIELDS
    fit = f["weight"][:, None] * np.exp(-(((damp - f["damp"][:, None]) / 0.38) ** 2))
    fit = fit * np.clip(1.15 - 2.4 * np.clip(salt - f["salt"][:, None], 0, 1), 0.0, 1.0)
    # Seed trees gather their own kind a little, so the canopy shows drifts of tone, not salt and pepper.
    fit = fit * np.stack([np.clip(1 + 1.5 * fbm(x / 34, y / 34, 2, 301 + 7 * k), 0.12, 3) for k in range(len(NAMES))])
    c = np.cumsum(fit, 0)
    return (rng.random(len(x)) * c[-1] > c).sum(0)


def grow(x, y, kind, soil, salt, rng, years=40, cell=1.5, slab=1.5):
    """Yearly growth with competition for light. Returns (alive, height, light at the crown)."""
    f = {k: v[kind] for k, v in FIELDS.items()}
    vigour = rng.normal(1, 0.16, len(x)).clip(0.55, 1.5) * (0.45 + 0.55 * soil)
    top = f["top"] * (0.45 + 0.55 * soil) * (1 - 0.45 * np.clip(salt - 0.55 * f["salt"], 0, 1)) * rng.normal(1, 0.08, len(x)).clip(0.8, 1.2)
    h, alive = rng.uniform(0.3, 0.7, len(x)), np.ones(len(x), bool)
    x0, y0 = x.min() - 12, y.min() - 12
    nx, ny = int((x.max() + 12 - x0) / cell) + 2, int((y.max() + 12 - y0) / cell) + 2
    gx, gy = ((x - x0) / cell).astype(int), ((y - y0) / cell).astype(int)
    light = np.ones(len(x))
    ring = np.array([(0, 0)] + [(r * np.cos(a), r * np.sin(a)) for r in (0.45, 0.85) for a in np.arange(6) * np.pi / 3 + r])
    for _ in range(years):
        i = np.flatnonzero(alive)
        # Leaf area sorted into slabs of height; what stands above a crown's middle takes its light away.
        n = int(h[i].max() / slab) + 2
        lai = np.zeros((n, ny, nx), np.float32)
        r = f["crown"][i] * h[i]
        level = np.minimum((h[i] * 0.78 / slab).astype(int), n - 1)
        load = f["leaf"][i] * np.pi * np.maximum(r, 0.3) ** 2 / (cell * cell) / len(ring)
        for dx, dy in ring:
            np.add.at(lai, (level, ((y[i] + dy * r - y0) / cell).astype(int), ((x[i] + dx * r - x0) / cell).astype(int)), load)
        above = np.cumsum(lai[::-1], 0)[::-1]
        over = np.where(level + 1 < n, above[np.minimum(level + 1, n - 1), gy[i], gx[i]], 0)
        own = above[level, gy[i], gx[i]] - over
        light[i] = np.exp(-0.45 * (over + 0.35 * np.maximum(own - load, 0)))
        drive = np.clip((light[i] - f["shade"][i]) / (1 - f["shade"][i]), -0.4, 1)
        h[i] += f["rate"][i] * vigour[i] * np.sqrt(np.maximum(drive, 0)) * np.clip(1 - h[i] / top[i], 0, 1) ** 0.6 * 1.25
        # Shaded plants fade within a few years; a little chance death besides.
        alive[i[rng.random(len(i)) < 0.006 + 0.45 * np.clip(-drive * 2.5, 0, 1) + 0.05 * (drive < 0.06)]] = False
    return alive, h, light


def wood(x, y, soil, salt, damp, seed=5, years=40):
    """Plant and grow on the given spots. Returns (index into the spots, species number, height)."""
    rng = np.random.default_rng(seed)
    kind = plant(x, y, salt, damp, rng)
    alive, h, _ = grow(x, y, kind, soil, salt, rng, years)
    k = np.flatnonzero(alive & (h > 0.7))
    return k, kind[k], h[k]


def census(kind, h, hectares):
    lines = []
    for j, name in enumerate(NAMES):
        q = h[kind == j]
        if len(q):
            lines.append(f"{name} {len(q)} ({q.mean():.0f} m, top {q.max():.0f})")
    return f"{len(h)} plants on {hectares:.1f} ha: " + ", ".join(lines)


# ---- On the island ---------------------------------------------------------------------------------------
def site_conditions(s, wind):
    """How a flora.Site suits woodland: (where to plant 0..1, soil, salt, damp)."""
    import core
    import terrain
    x, y, z = s.x, s.y, s.z
    # Hollows gather soil and water, spurs lose both.
    g = lambda d: sum(core.ground(x + a, y + b) for a, b in ((d, 0), (-d, 0), (0, d), (0, -d))) / 4 - s.ground
    hollow = np.clip(g(16) / 5.0, -1, 1)
    fall = np.exp(-(np.hypot(x - core.FALL["pool"][0], y - core.FALL["pool"][1]) / 46) ** 2)
    damp = np.clip(0.42 + 0.38 * hollow + 0.7 * fall + 0.12 * (s.glade - 0.5), 0, 1)
    # Sea wind: worst near the shore, on high open ground, and on slopes that face it.
    facing = -(s.n[:, 0] * np.cos(wind) + s.n[:, 1] * np.sin(wind))
    salt = np.clip(smooth(75, 10, s.shore) * (0.65 + 0.6 * facing) + 0.35 * smooth(0.0, 0.6, facing), 0, 1)
    soil = np.clip(smooth(0.52, 0.86, s.up) * (0.75 + 0.35 * hollow), 0.12, 1)
    # Under the walls and beside the stair only low growth is let stand, as any garrison would keep it.
    wall = np.maximum(np.abs(x), np.abs(y))
    soil = soil * (0.12 + 0.88 * smooth(166, 196, wall)) * (0.2 + 0.8 * smooth(14, 40, terrain._line(x, y, terrain.STAIR)[0]))
    soil = soil * (0.25 + 0.75 * smooth(24, 52, np.hypot(x - core.OVERLOOK[0], y - core.OVERLOOK[1])))
    # The truss bridge keeps its view: only bushes near it and on the islet's near shore.
    a, b = (np.array(q[:2]) for q in core.TRUSS)
    t = np.clip(((x - a[0]) * (b - a)[0] + (y - a[1]) * (b - a)[1]) / ((b - a) @ (b - a)), -0.3, 1.5)
    soil = soil * (0.10 + 0.90 * smooth(24, 58, np.hypot(x - a[0] - t * (b - a)[0], y - a[1] - t * (b - a)[1])))
    where = s.free * (s.path > 3.2) * smooth(0.50, 0.62, s.up) * smooth(3.0, 6.5, z) * (1 - s.field) * (1 - s.sand)
    where = where * smooth(0.40, 0.47, 0.45 * s.clump + 0.55 * s.glade + 0.10 * hollow)
    return where, soil, salt, damp


def plant_island(s, put, wind, density=1.0, years=40):
    """Grow the island's woods on a flora.Site and hand each species to `put(name, meshes, pick, feet, size)`."""
    import trees
    where, soil, salt, damp = site_conditions(s, wind)
    hole = np.flatnonzero(s.rng.random(len(s.x)) < np.clip(where, 0, 1) * density * s.area)
    k, kind, h = wood(s.x[hole], s.y[hole], soil[hole], salt[hole], damp[hole], 5, years)
    k = hole[k]
    for j, name in enumerate(NAMES):
        q = np.flatnonzero(kind == j)
        if not len(q):
            continue
        models = MIX[name].models
        tall = np.array([trees.crown(m)[0] for m in models])
        # The model nearest in height, loosely, so that scale never strays far and forms still vary.
        pick = np.abs(np.log(h[q][:, None] / tall) + s.rng.normal(0, 0.22, (len(q), len(models)))).argmin(1)
        put(name.replace(" ", "_"), [trees.tree(m) for m in models], pick, s.feet(k[q], 0.25), h[q] / tall[pick])
    s.used[k] = True
    print("  MIYAWAKI", census(kind, h, len(hole) / density / 1e4), flush=True)
    return k
