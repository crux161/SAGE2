"""Cut coastal profiles through warped bedding and jointed rock volumes."""

from dataclasses import dataclass

import pymeshlab
import numpy as np
import trimesh
from scipy import ndimage
from skimage import measure
from skimage.draw import polygon2mask


@dataclass
class Headland:
    outline: list
    cuts: tuple
    depth: float
    seed: int
    dip: float
    grass: float | None
    rock: str = "tuff"


# Profiles in X,Z. Islands have submerged aprons down to -4 m.
FORMS = {
    "dragon_gate": Headland(
        [
            (-24, -4),
            (-23, 2),
            (-21, 5),
            (-22, 11),
            (-20, 16),
            (-18, 17),
            (-15, 23),
            (-11, 23),
            (-9, 26),
            (-4, 25),
            (-1, 23),
            (4, 22),
            (7, 20),
            (13, 19),
            (15, 16),
            (17, 12),
            (17, 8),
            (20, 6),
            (22, -4),
        ],
        (
            [
                (-10, -8),
                (-9, 2),
                (-7, 5),
                (-7.8, 8),
                (-5.8, 12),
                (-3, 14),
                (1.4, 15.7),
                (6, 14.9),
                (7.5, 12.2),
                (9.1, 11),
                (9.9, 6.8),
                (11, 4.8),
                (11, -8),
            ],
        ),
        7.6,
        41,
        0.136,
        17.3,
    ),
    "twin_windows": Headland(
        [
            (-18, -4),
            (-16, 2),
            (-16.7, 7),
            (-15, 12),
            (-8, 13.5),
            (-5, 13.3),
            (-3, 11.6),
            (4.3, 11.1),
            (6, 12),
            (11, 10.9),
            (14, 8),
            (14.3, 4),
            (16.6, 0),
            (17, -4),
        ],
        (
            [(-13, -7), (-11.6, 4), (-9, 7.5), (-6.8, 7.1), (-5.2, 5.7), (-4, 1), (-4, -7)],
            [(0, -7), (0.4, 2), (2.2, 5.1), (5.6, 6.8), (9.8, 6), (11.4, 3.1), (11, -7)],
        ),
        5.4,
        17,
        0.088,
        9.85,
    ),
    "oculus": Headland(
        [
            (-10, -4),
            (-8, 4),
            (-9, 10),
            (-6, 15),
            (-6, 22),
            (-4, 24),
            (0, 22),
            (2, 18),
            (5, 14),
            (5, 9),
            (9, 7),
            (9, 3),
            (11, -4),
        ],
        ([(-4.9, 7), (-5.2, 11), (-3.8, 15), (-2.1, 16.6), (0.4, 14.4), (1.1, 10), (0, 7.8), (-2.9, 6)],),
        4.1,
        112,
        -0.19,
        None,
        "lava",
    ),
    "razor": Headland(
        [
            (-10, -4),
            (-9, 3),
            (-6, 8),
            (-5.6, 14),
            (-2, 20),
            (0, 28),
            (2.5, 31),
            (3, 29),
            (3.2, 18),
            (4.8, 15),
            (5.4, 10),
            (7, 7),
            (7.4, 2),
            (10, -4),
        ],
        (),
        4.9,
        35,
        -0.42,
        None,
        "lava",
    ),
    "sentinel": Headland(
        [
            (-11, -4),
            (-8, 4),
            (-8, 8),
            (-6.8, 9),
            (-6.5, 18),
            (-4.2, 19),
            (-3.3, 23),
            (0.2, 21.6),
            (1, 19),
            (3.4, 17.6),
            (3.7, 13.7),
            (6.7, 12.7),
            (7, 5),
            (10, -4),
        ],
        (),
        6.5,
        18,
        0.26,
        17.7,
    ),
    "pine_table": Headland(
        [
            (-11, -4),
            (-9, 2),
            (-11, 4),
            (-10, 7.5),
            (-6, 8.1),
            (0, 8.4),
            (4, 7.9),
            (8, 8.2),
            (11, 6.7),
            (11.4, 4),
            (8.4, 2),
            (9, -4),
        ],
        (),
        6.8,
        79,
        0.036,
        6.3,
    ),
    "dipping_bluff": Headland(
        [
            (-19, -4),
            (-18, 5),
            (-19, 11),
            (-17, 15),
            (-16, 19),
            (-9, 18.5),
            (-4, 17),
            (4, 16.7),
            (7, 15),
            (13, 14.4),
            (14.1, 10),
            (17, 8.6),
            (17.6, 4),
            (20, -4),
        ],
        (),
        8.2,
        25,
        0.184,
        13.1,
    ),
    "smuggler_cove": Headland(
        [
            (-18, -4),
            (-17, 6),
            (-15, 7),
            (-15.5, 12),
            (-12, 14.1),
            (-5, 15.5),
            (4, 16),
            (8, 18),
            (14, 17),
            (16, 10),
            (18, -4),
        ],
        (),
        9.8,
        188,
        -0.095,
        13.3,
        "lava",
    ),
    "backbone": Headland(
        [
            (-12, -3),
            (-11, 1),
            (-7, 1.7),
            (-6, 3.1),
            (-4, 2.7),
            (-2, 4.1),
            (3, 3.2),
            (3.4, 2),
            (8, 1.75),
            (9.4, 0.6),
            (13, -3),
        ],
        (),
        3.3,
        74,
        0.29,
        None,
        "lava",
    ),
}


def noise(shape, rng, spacing):
    counts = tuple(int(s / spacing) + 2 for s in shape)
    field = rng.normal(size=counts).astype("f")
    return ndimage.zoom(field, np.array(shape) / counts, order=1, prefilter=False)


def field(form):
    """Sample a sealed negative-inside field, using the same relief for both LODs."""
    elev = max(p[1] for p in form.outline)
    step = 0.205 if elev > 16 else 0.151 if elev > 6 else 0.105
    extent = max(abs(p[0]) for p in form.outline)
    origin = np.array([-extent - 5, -form.depth - 5, -8])
    stop = np.array([extent + 5, form.depth + 5, elev + 5])
    shape = tuple(np.ceil((stop - origin) / step).astype(int))
    x, y, z = np.ogrid[tuple(slice(0, s) for s in shape)]
    x, y, z = [(v * step + b).astype("f") for v, b in zip((x, y, z), origin)]
    rng = np.random.default_rng(form.seed)

    def section(contour):
        uv = (np.array(contour) - origin[[0, 2]]) / step
        inside = polygon2mask((shape[0], shape[2]), uv)
        sdf = ndimage.distance_transform_edt(~inside) - ndimage.distance_transform_edt(inside)
        return ndimage.gaussian_filter(sdf.astype("f"), 1.5)[:, None, :] * step

    edge = section(form.outline)
    for cut in form.cuts:
        edge = np.maximum(edge, -section(cut))

    # Vary the tunnel mouth in depth and shift the lee face down-dip.
    gain = min(1, form.depth / 7)
    phase = form.seed * 0.91
    breadth = form.depth * (
        0.83
        + 0.116 * np.sin(0.41 * x + 0.08 * z + phase)
        + 0.063 * np.cos(0.66 * x + 0.14 * z)
        - 0.116 * z / elev
    )
    depth = abs(y - 0.48 * np.cos(0.31 * x + phase) - 0.029 * z) - breadth
    profile = edge + 0.061 * y + 0.012 * y * y
    rock = np.maximum(profile, depth)
    rock += np.maximum(0, 1.8 * gain - abs(profile - depth)) ** 2 / (7.2 * gain)
    if form is FORMS["smuggler_cove"]:
        cave = (
            np.sqrt(((x + 1.6 + 0.19 * z) / 6.1) ** 2 + ((z - 1) / 6.89) ** 2 + ((y + 8.3) / 10.6) ** 2) - 1
        ) * 6
        rock = np.maximum(rock, -cave)

    # Dipping beds intersect two families of oblique tension joints.
    bed = z + form.dip * x + 0.046 * y + 0.18 * np.sin(0.41 * x + phase)
    band = 0.18 * np.sin(3.9 * bed) + 0.305 * np.sin(1.71 * bed) + 0.115 * np.sin(8.1 * bed)
    joint = x - 0.22 * z + 0.16 * y + phase
    groove = np.maximum(0, 1 - abs(np.sin(0.82 * joint + 0.42 * np.cos(0.29 * joint))) * 4.2)
    groove += np.maximum(0, 1 - abs(np.sin(1.4 * y - 0.16 * z - 0.27 * x)) * 3)
    volcanic = form.rock == "lava"
    rock += gain * ((0.23 if volcanic else 0.73) * band + (0.68 if volcanic else 0.40) * groove)
    rock += gain * (1.03 * np.exp(-(((z - 0.98) / 0.94) ** 2)) - 0.45 * np.exp(-(((z + 0.47) / 0.54) ** 2)))
    for size, amp in [(5.2, 0.79), (2.4, 0.55), (1.08, 0.35), (0.48, 0.21), (0.23, 0.121)]:
        rock += noise(shape, rng, size / step) * amp * gain * 0.76
    return rock, origin, step


def surface(form):
    samples, origin, step = field(form)
    # Retain just the designed openings. Preserve topology during subsequent decimation.
    for sigma in (0.94, 1.38, 1.87, 2.33, 2.91, 3.52):
        soup = extract(ndimage.gaussian_filter(samples, sigma), origin, step)
        if (
            soup.euler_number == 2 - 2 * sum(min(z for _, z in hole) > 0 for hole in form.cuts)
            and soup.is_watertight
            and soup.body_count == 1
        ):
            return soup.vertices.copy(), soup.faces.copy()
    raise ValueError(f"Check profile at seed {form.seed}")


def extract(field, origin, step):
    # Discard detached spray-sized voxels and internal sealed voids before extraction.
    binary = field < 0
    labels, count = ndimage.label(binary)
    if count > 1:
        main = np.bincount(labels.ravel())[1:].argmax() + 1
        field[(labels != main) & binary] = step
    field[ndimage.binary_fill_holes(field < 0) & (field >= 0)] = -step
    assert all(np.min(field.take([0, -1], axis=j)) > 0 for j in range(3))
    v, t, _, _ = measure.marching_cubes(field, 0, allow_degenerate=False)
    v = v.astype(float) * step + origin
    soup = trimesh.Trimesh(v, t, process=False)
    if soup.volume < 0:
        soup.invert()
    return soup


def reduce_rock(raw, target):
    v, t = raw
    if len(t) > target:
        scene = pymeshlab.MeshSet()
        scene.add_mesh(pymeshlab.Mesh(v, t))
        scene.meshing_decimation_quadric_edge_collapse(
            targetfacenum=target,
            preservetopology=True,
            preservenormal=True,
            qualitythr=0.3,
            optimalplacement=True,
        )
        v, t = scene.current_mesh().vertex_matrix(), scene.current_mesh().face_matrix()
    return v, t


def sculpt(mesh, raw, form):
    scale = 6.7 if form.depth > 5 else 4.2
    target = int(52000 * min(1, form.depth / 7))
    v, t = reduce_rock(raw, target // 6 if mesh.far else target)
    color = (0.59, 0.78, 0.96) if form.rock == "lava" else (0.91, 0.93, 0.99)
    mesh.stone(v, t, form.rock, scale=scale, grass=form.grass, dip=form.dip, color=color)
    return v, t
