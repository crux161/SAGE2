"""Cyrtomium falcatum. Arching stipes with staggered, sickle-shaped pinnae."""
from math import pi, sin, tau
from random import Random

from enoki import UP, add, ray, scale
from bake_world_props import cross, unit


def fern(model, anchor=(0, 0, 0), size=1, seed=231):
    rng = Random(seed)
    u = rng.uniform
    wall = anchor != (0, 0, 0)
    for j in range(15):
        angle = u(-2.84, -0.28) if wall else j*2.4 + u(-0.23, 0.23)
        out, side = ray(angle), ray(angle+tau/4)
        length = size*u(0.42, 0.74)
        spread = u(0.43, 0.91)
        height = 1.34 - spread
        arc = u(0.32, 0.72)
        base = add(add(anchor, out, 0.032*size), UP, -0.04*size)
        tint = rng.choice([(0.052, 0.182, 0.033), (0.092, 0.231, 0.037), (0.074, 0.195, 0.043)])
        tint = scale(tint, u(0.73, 1.24))

        if j >= 12:
            length *= 0.73
            height, spread, arc = 0.13, 0.86, 0.41
            tint = (0.27, 0.18, 0.064)

        def stem(t):
            return add(add(base, out, length*spread*t), UP, length*t*(height+arc*(1-t)))

        def blade(t, sign):
            start = stem(t)
            d = unit(add(out, UP, (height + arc*(1-2*t))/spread))
            aim = unit(add(scale(side, sign), d, u(0.35, 0.64))) if sign else d
            across = unit(cross(aim, UP))
            across = unit(add(across, UP, u(-0.55, 0.55)))
            span = length*u(0.142, 0.215)*(0.61+0.49*sin(pi*t))
            if not sign:
                span = 0.21*length
            prev = [start]*3
            for f, w in ((0.23, 0.168), (0.5, 0.179), (0.82, 0.075), (1, 0)):
                mid = add(add(start, aim, span*f), d, span*f*f*0.29)
                mid = add(mid, UP, -span*f*f*0.29)
                edge = add(mid, UP, -span*w*0.26)
                row = [add(edge, across, span*w), mid, add(edge, across, -span*w)]
                for k in (0, 1):
                    pts = [prev[k], row[k], row[k+1], prev[k+1]]
                    colors = [scale(tint, a*(0.68+0.52*f)) for a in
                              ((0.73, 0.88, 1.43, 1.32) if k == 0 else (1.32, 1.43, 0.92, 0.69))]
                    if not w:
                        pts.pop(1)
                        colors.pop(1)
                    elif f == 0.23:
                        pts.pop()
                        colors.pop()
                    model.face('foliage', pts, colors=colors, wind=t*0.83)
                prev = row

        # Crossed ribbons keep the stalk visible in profile.
        for k in range(12):
            lo, hi = k/12, (k+1)/12
            for axis in (side, unit(cross(side, add(out, UP, (height+arc*(1-2*lo))/spread)))):
                a, b = [(1-t*0.81)*0.0034*size for t in (lo, hi)]
                model.face('foliage', [add(stem(lo), axis, -a), add(stem(hi), axis, -b),
                                       add(stem(hi), axis, b), add(stem(lo), axis, a)],
                           (0.17, 0.201, 0.039), wind=lo*0.73)
        for k in range(17):
            blade(0.24+0.043*k, (-1)**k)
        blade(1, 0)
