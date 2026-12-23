"""Single enoki on a roadside earthwork. Crown, fluting and branch order share a seed."""
from math import cos, sin, tau, dist
from random import Random

from bake_world_props import cross, unit, sub

UP = (0, 0, 1)


def add(a, b, scale=1):
    return tuple(x + y*scale for x, y in zip(a, b))


def scale(a, k):
    return tuple(k*x for x in a)


def ray(a, h=0):
    return (cos(a), sin(a), h)


def along(points, t):
    f = t*(len(points)-1)
    k = min(int(f), len(points)-2)
    return add(points[k], sub(points[k+1], points[k]), f-k)


def ground(r, a):
    return 1.55 - 1.85*(r/4.55)**1.8 + min(1, r/2)*(
        0.08*sin(4*a+r) + 0.043*cos(8*a-r) + 0.018*sin(17*a+2*r))


def earth(model, far):
    steps, count = (9, 36) if far else (21, 80)
    prev = None
    for j in range(steps+1):
        radius = 4.55*j/steps
        ring = []
        for i in range(count):
            a = tau*i/count
            p = (*scale(ray(a), radius)[:2], ground(radius, a))
            n = unit(ray(a, 6/(radius+0.001)))
            ring.append((p, n))
        if prev:
            for i in range(count):
                corners = [prev[i-1], ring[i-1], ring[i]]
                if j > 1:
                    corners.append(prev[i])
                pts, normals = zip(*corners)
                model.face('turf', pts, normals=normals, damp=0.18)
        prev = ring
    if far:
        return
    rng = Random(392)
    u = rng.uniform
    for _ in range(540):
        a, r = u(0, tau), u(0.43, 4.13)
        p = (*scale(ray(a), r)[:2], ground(r, a)-0.035)
        for _ in range(7):
            yaw, h = u(0, tau), u(0.075, 0.24)
            b = add(p, ray(yaw), u(0, 0.08))
            t = add(b, ray(yaw, u(0.47, 1.27)), h)
            side = ray(yaw+tau/4)
            model.face('foliage', [add(b, side, -0.012), add(b, side, 0.012), t],
                       colors=[(0.065, 0.086, 0.016)]*2 + [(0.32, 0.40, 0.075)], wind=0.4)


def limb(model, path, radii, sides, weight):
    prev = None
    axis = (1, 0, 0)
    for j, (p, r) in enumerate(zip(path, radii)):
        tangent = unit(sub(path[min(len(path)-1, j+1)], path[max(j-1, 0)]))
        lateral = unit(cross(tangent, axis))
        axis = cross(lateral, tangent)
        ring = []
        for i in range(sides):
            a = tau*i/sides
            n = add(scale(axis, cos(a)), lateral, sin(a))
            relief = 1 + 0.068*sin(5*a+j*0.6) + 0.032*cos(7*a-0.45*j)
            ring.append((add(p, n, r*relief), n))
        if prev:
            for i in range(sides):
                pts, norms = zip(prev[i-1], prev[i], ring[i], ring[i-1])
                model.face('bark', pts, normals=norms, soil=1.49, wind=weight)
        prev = ring
    model.face('bark', [p for p, _ in ring], wind=weight)


def shoot(rng, origin, direction, length, steps, wiggle):
    path = [origin]
    for i in range(steps):
        delta = add(direction, ray(rng.uniform(0, tau), rng.uniform(-1, 1)), wiggle)
        path.append(add(path[-1], unit(delta), length/steps))
    return path


def spray(model, p, direction, rng, far):
    u = rng.uniform
    yaw = u(0, tau)
    tint = rng.choice([(0.125, 0.251, 0.038), (0.18, 0.305, 0.045), (0.092, 0.216, 0.042),
                       (0.116, 0.246, 0.052), (0.215, 0.344, 0.064)])
    end = add(p, direction, u(0.32, 0.54))
    if not far:
        limb(model, [p, end], [0.005, 0.001], 3, 0.73)
    count = 4 if far else 13
    for i in range(count):
        f = (i+0.55)/count
        b = along([p, end], f)
        yaw += u(2.82, 3.3)
        h = u(-0.62, 0.54)
        vein = unit(add(ray(yaw, h), direction, 0.62))
        edge = unit(cross(UP, vein))
        edge = unit(add(edge, UP, u(-0.74, 0.74)))
        n = unit(add(unit(cross(vein, edge)), UP, 0.6))
        length = u(0.08, 0.125) * (2.05 if far else 1)
        width = length*u(0.235, 0.351)
        center = add(b, vein, length*0.38)
        tip = add(add(b, vein, length), UP, -0.016)
        color = scale(tint, u(0.63, 1.18)*(0.84+f*0.27))
        dark, bright = scale(color, 0.52), scale(color, 1.24)
        for s in (-1, 1):
            mid = add(add(center, edge, s*width), UP, 0.01)
            pts = [b, tip, mid] if far else [b, tip, add(mid, vein, length*0.18),
                                             add(add(mid, vein, -length*0.17), edge, -s*width*0.23)]
            colors = [dark, bright] + [color]*(len(pts)-2)
            if s < 0:
                pts.reverse()
                colors.reverse()
            model.face('foliage', pts, colors=colors, normals=[n]*len(pts), wind=0.94)


def tree(model, far):
    rng = Random(1293)
    leaf_rng = Random(207)
    u = rng.uniform
    trunk = [(0, 0, 1.15), (0, 0, 1.68), (0.045, 0.012, 2.09), (0.15, -0.05, 2.8),
             (0.11, -0.018, 3.24), (0.19, 0.039, 3.69), (0.11, 0.135, 4.25),
             (-0.11, 0.104, 4.8), (-0.25, 0.23, 5.19)]
    limb(model, trunk, (0.65, 0.495, 0.338, 0.308, 0.33, 0.26, 0.21, 0.14, 0.09),
         9 if far else 24, 0)
    for i in range(10):
        a = i*tau/10 + u(-0.22, 0.22)
        path = [(0.03, 0, u(1.71, 1.97))]
        for radius in (0.54, 0.92, 1.42, u(1.65, 2.15)):
            a += u(-0.23, 0.23)
            path.append((*scale(ray(a), radius)[:2], ground(radius, a)-radius*0.044))
        limb(model, path, (0.24, 0.19, 0.122, 0.063, 0.019), 5 if far else 11, 0)
    # Lower branches spread laterally. Successive forks turn upward into the light.
    for j in range(9):
        az = 2.39996*j + u(-0.21, 0.21)
        start = along(trunk, 0.43 + 0.57*j/8)
        direction = unit(ray(az, u(0.36, 0.82)+0.016*j*j))
        leader = shoot(rng, start, direction, u(2.0, 2.95), 6, 0.32)
        limb(model, leader, (0.185, 0.14, 0.113, 0.098, 0.081, 0.055, 0.025),
             6 if far else 13, 0.15)
        for k in range(5):
            angle = az + (-1)**k * u(0.42, 1.46)
            fork = unit(ray(angle, u(-0.18, 1.43)))
            bough = shoot(rng, along(leader, 0.32+0.17*k), fork, u(0.93, 1.68), 4, 0.43)
            limb(model, bough, (0.065, 0.047, 0.032, 0.023, 0.009), 4 if far else 8, 0.32)
            for m in range(5):
                aim = unit(add(fork, ray(angle + (-1)**m*u(0.5, 2.4), u(-0.82, 1.36)), 1.38))
                twig = shoot(rng, along(bough, 0.22+0.195*m), aim, u(0.58, 1.04), 3, 0.47)
                limb(model, twig, (0.019, 0.013, 0.008, 0.003), 3 if far else 5, 0.57)
                for s in range(9):
                    towards = unit(add(aim, ray(tau*s/3.7, u(-1, 1)), u(0.85, 1.78)))
                    spray(model, along(twig, 0.16+0.105*s), towards, leaf_rng, far)


def mound(Model):
    for far in (False, True):
        model = Model('ichirizuka_lod1' if far else 'ichirizuka')
        earth(model, far)
        tree(model, far)
        model.write()
