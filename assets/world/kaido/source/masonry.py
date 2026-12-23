"""Dry-laid breastwork, alternating corner bonds and a stepped lane with rills."""
from math import sin, pi
from random import Random

LEVELS = (-0.36, 0.48, 1.16, 1.83, 2.43, 3, 3.54, 4)
PALETTE = [(0.96, 0.88, 0.78), (0.68, 0.76, 0.83), (0.60, 0.56, 0.55),
           (0.88, 0.87, 0.87), (0.78, 0.80, 0.72), (0.67, 0.70, 0.79)]


def setback(z):
    # Steepen the batter from 55 degrees at the toe to vertical at the parapet.
    t = z / 4
    return 1.4 * t * (2 - t)


def solid(model, mat, rings, invert=False, **style):
    def emit(points):
        model.face(mat, points[::-1] if invert else points, **style)

    def cap(row):
        if len(row) == 4:
            emit(row)
            return
        # Fan from inside the slab so small chips cannot fold over the first diagonal.
        center = tuple(sum(axis)/len(row) for axis in zip(*row))
        for i in range(len(row)):
            emit([center, row[i-1], row[i]])

    cap(rings[0][::-1])
    for lower, upper in zip(rings, rings[1:]):
        for i in range(len(lower)):
            emit([lower[i-1], lower[i], upper[i], upper[i-1]])
    cap(rings[-1])


def ashlar(model, rng, x0, x1, y0, y1, z0, z1, wear, *, bend=False, swap=False,
           corner=False, key=False, lean=(0, 0), damp=0, soil=0, mat='fieldstone'):
    """Clip individual corners, flake the lips and bow the exposed face."""
    u = rng.uniform
    cuts = [u(0.49, 1.4)*wear for _ in range(8)]
    offset = (u(0, 2), u(0, 2))
    tint = rng.choice(PALETTE)
    rings, silhouettes = [], []
    for t, lip in [(0, 1), (u(0.08, 0.24), 0), (u(0.76, 0.93), 0), (1, 1)]:
        z = z0 + t*(z1-z0)
        shift = setback(z) if bend else 0
        retreat = wear * lip * u(0.19, 0.56)
        l = x0 + retreat + lean[0]*(t-0.5) + (shift if key else 0)
        r = x1 - retreat + lean[1]*(t-0.5) + (shift if corner else 0)
        f = y0 + retreat + shift
        b = y1 - retreat + shift
        a, c, d, e, g, h, j, k = [min(q*u(0.6, 1.22), 0.28*(r-l), 0.29*(b-f)) for q in cuts]
        path = [(l+a,f), (r-c,f), (r,f+d), (r,b-e), (r-g,b), (l+h,b), (l,b-j), (l,f+k)]
        row = []
        for i, (x, y) in enumerate(path):
            if i < 2:
                y += u(-0.36, 0.38)*min(wear, (z1-z0)*0.16)
            if key and i > 5:
                x += u(-0.36, 0.38)*wear
            uneven = u(-0.19, 0.19)*min(wear, (z1-z0)*0.16) if z != 4 else 0
            if bend and 0 < z < 3.9:
                uneven += 0.047*sin(2*x + z*0.4) * sin(pi*x/(4 if corner else 6))
            if not bend:
                y = max(y0, y)
            top = 4 if z >= 3.996 else z+uneven
            row.append((y, x, top) if swap else (x, y, top))
        rings.append(row)
        if model.far:
            # Keep the joints narrow. Collapse each clipped corner onto its original arris.
            corners = [(l, f), (r, f), (r, b), (l, b)]
            simplified = []
            for (x, y), i in zip(corners, (0, 1, 4, 5)):
                x = x + (0.5 if x == r else -0.5)*retreat
                y = y + (0.5 if y == b else -0.5)*retreat
                simplified.append((y, x, row[i][2]) if swap else (x, y, row[i][2]))
            silhouettes.append(simplified)
    if model.far:
        rings = [silhouettes[0], silhouettes[-1]]
    solid(model, mat, rings, swap, tint=tint, offset=offset, damp=damp, soil=soil)


def wall(model, seed, corner=False):
    rng = Random(seed)
    u = rng.uniform
    end = 4 if corner else 6
    # Recessed rubble core carries the joint shadow continuously across module seams.
    core = []
    for z in LEVELS:
        f = setback(z) + 0.142
        l = f if corner else 0
        b = end if corner else 2.31
        if z == 4:
            z -= 0.04
        core.append([(l, f, z), (end, f, z), (end, b, z), (l, b, z)])
    solid(model, 'hearting', core)

    for row, (z0, z1) in enumerate(zip(LEVELS, LEVELS[1:])):
        mid = (z0 + z1)/2
        long = 1.6 - row*0.055
        short = 0.81 - row*0.026
        if corner:
            ashlar(model, rng, -0.024, long, -0.024, short, z0, z1, 0.081,
                   bend=True, corner=True, key=True, swap=row % 2 == 1)
        for side in range(2 if corner else 1):
            start = (long if side == row % 2 else short) if corner else 0
            length = end - start - (setback(mid) if corner else 0)
            count = max(1, round(length/(1.32 - row*0.079) + u(-0.6, 0.6)))
            widths = [u(0.68, 1.32) for _ in range(count)]
            x, left = start, 0
            for i, width in enumerate(widths):
                last = i == count-1
                xr = end if last else x + width*length/sum(widths) + (setback(mid) if corner and not i else 0)
                right = 0 if last else u(-0.22, 0.22)
                gap = u(0.004, 0.019)
                style = dict(bend=True, swap=bool(side), corner=False, damp=u(0, 0.38))
                ashlar(model, rng, x+gap, xr-0.012, u(-0.078, 0.044), 0.49,
                       z0+0.006, z1-0.003, u(0.072, 0.158), key=corner and i == 0,
                       lean=(left, right), **style)
                if not last:
                    # Pinnings pack the V between the chamfered lower corners.
                    cx = xr - 0.42*right
                    ashlar(model, rng, cx-0.124, cx+0.125, u(0.012, 0.10), 0.31,
                           z0, z0+u(0.118, 0.236), 0.06, **style)
                x, left = xr, right


def stairs(model):
    rng = Random(713)
    # Sloping bedding plugs the seams when the flight is seen from below.
    solid(model, 'hearting', [[(-1.48, 0, z), (1.48, 0, z), (1.48, 2.6, z+2),
                               (-1.48, 2.6, z+2)] for z in (-0.42, -0.19)])
    for i in range(12):
        y = i * 2.6/12
        z = i / 6
        # Offset slab joints, worn leading arrises and flush landings.
        split = rng.uniform(-0.31, 0.31) + (0.29 if i % 2 else -0.29)
        for l, r in ((-1, split-0.003), (split+0.003, 1)):
            ashlar(model, rng, l, r, y, y+2.6/12, z-0.21, z+1/6, rng.uniform(0.014, 0.037),
                   mat='stone', soil=z-0.28 if i else 0, damp=0.05)
        for s in (-1, 1):
            # Two raised cheeks, a lower wet bed and periodic stone drain covers.
            for x, w, height, damp in ((1.08, 0.16, 0.236, 0.32), (1.27, 0.22, 0.021, 0.93),
                                       (1.47, 0.18, 0.285, 0.39)):
                ashlar(model, rng, x*s-w/2, x*s+w/2, y, y+2.6/12, z-0.31, z+height,
                       0.022, damp=damp)
            if i in (0, 5, 11):
                ashlar(model, rng, 1.27*s-0.127, 1.27*s+0.127, y, y+0.21, z+0.115, z+0.204,
                       0.012, mat='stone', damp=0.23)


def terraces(Model):
    for name, seed in [('ishigaki_a', 730), ('ishigaki_b', 68), ('ishigaki_corner', 226)]:
        for suffix in ('', '_lod1'):
            model = Model(name+suffix)
            wall(model, seed, name.endswith('corner'))
            if name == 'ishigaki_b' and not suffix:
                from fern import fern
                for x, z, size in [(0.78, 0.48, 0.72), (1.18, 0, 0.96), (1.52, 0, 0.48),
                                   (4.56, 1.83, 0.64), (4.76, 1.83, 0.33), (5.64, 1.16, 0.38)]:
                    fern(model, (x, setback(z)+0.032, z), size, int(100*x))
            model.write()
    for suffix in ('', '_lod1'):
        model = Model('kaidan'+suffix)
        stairs(model)
        model.write()
