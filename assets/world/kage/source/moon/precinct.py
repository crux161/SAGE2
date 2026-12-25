"""Hollow Moon survey. Main house faces south down the line of succession."""

from math import pi, cos, sin, tau
from random import Random
import sys
import numpy as np
from atelier import Work, group, place, link, light, sky, camera, paint, scene, materials, OUT, KIT, groups
import watershed as land


def court():
    group("10 · Court of recognition")
    m = Work("Processional axis")
    m.box("slate", 0, 4, -0.53, 84, 138, 1.01)
    m.box("ash", 0, -109, -0.38, 65, 90, 0.74)
    m.box("stone", 0, -82, 0.37, 12, 185, 0.128)
    for s in (-1, 1):
        m.box("ink", s * 5.4, -82, 0.503, 0.38, 185, 0.042)
        m.box("brass", s * 5.4, -82, 0.547, 0.051, 185, 0.014)
        for j in range(8):
            y = 13 - j * 8.4
            place("court_lantern_lod1", s * 8.4, y, 0.48, 0, 1.54)
            for i in range(4):
                m.box("ash" if (j + i) % 2 else "slate", s * (12.5 + i * 6.32), y, 0.48, 6.26, 8.32, 0.06)
    for j in range(4):
        m.box("stone", 0, 40, 0.44 + 0.41 * j, 69 - j, 42 - j, 0.42)
        m.box("ash", 0, 16 - j * 0.82, 0.46, 26, 0.84, 1.62 - 0.4 * j)
    # Approach steps meet the podium, leaving the hall's own axial stair above.
    m.box("stone", 0, 18, 0.44, 26, 3.5, 1.65)
    m.finish(bevel=0.03)
    place("audience_hall", 0, 42.6, 9.64, 0, 2.71)
    place("moon_gate", 0, -61, 0.48, 0, 1.47)
    place("moon_gate", 0, -140, 0.48, 0, 1.58)
    for s in (-1, 1):
        place("watch_corner", s * 36, -59, 0.48, 0, 1.2)
        for j in range(11):
            place("gallery", s * 37, -49 + 6 * j, 0.48, -s * pi / 2)
        for j in range(3):
            place("plaster_wall", s * (18 + 6 * j), -60, 0.48)
            if j == 1:
                place("inner_residence", s * 29, -114 + 24 * j, 0.36, -s * pi / 2, 1.1)
            place("earthen_wall", s * (18 + 6 * j), -140, 0.36)
        for j in range(2):
            place("inner_residence", s * 26.84, -28 + j * 22, 0.48, -s * pi / 2)
        place("bell_tower", s * 33, 74, 0, 0, 0.91)
        place("watch_corner_lod1", s * 29, -138, 0.36)
    group("11 · Privy court")
    place("bell_tower", 0, 86, 22.7, 0, 2.28)
    place("audience_hall", 0, 118, 0, 0, 1.44)
    for s in (-1, 1):
        for j in range(2):
            place("inner_residence_lod1", s * 25, 87 + 22 * j, 0, -s * pi / 2)
        for j in range(5):
            place("plaster_wall_lod1", s * (5 + 6 * j), 131)
    group("12 · Household courts")
    for x, y in [(-78, -56), (-78, 0), (-78, 56), (62, 35), (62, 96)]:
        east = x > 0
        step = 16 if east else 22
        m = Work("Four-sided precinct")
        m.box("ash", x, y, -0.18, 2 * step + 5, 48, 0.41)
        m.box("stone", x, y, 0.231, 5.1, 45, 0.05)
        for s in (-1, 1):
            place(
                "archive_lod1" if y % 3 else "inner_residence_lod1", x + s * (step - 2), y, 0.23, -s * pi / 2
            )
            for j in range(7):
                place("earthen_wall_lod1", x + s * (step + 2), y - 18 + j * 6, 0.16, pi / 2)
            for j in range(2 if east else 3):
                place("plaster_wall_lod1", x + s * (8 + 6 * j), y - 21, 0.23)
                place("plaster_wall_lod1", x + s * (3 + 6 * j), y + 23, 0.23)
        place("inner_residence_lod1" if east or y == -56 else "audience_hall_lod1", x, y + 14, 0.23)
        place("moon_gate_lod1", x, y - 20, 0.23, 0, 0.79)
        m.finish()
    group("13 · Black Tortoise rampart")
    m = Work("Northern citadel")
    m.box("slate", -8, 168, -0.7, 264, 9, 14)
    for j in range(44):
        x = -137 + 6 * j
        place("gallery_lod1", x, 168, 13.28)
        for s in (-1, 1):
            m.box("ash", x, 168 + 4.49 * s, 0, 5.88, 0.78, 12.31)
            m.box("stone", x, 168 + 4.56 * s, 11.83, 5.96, 1.2, 0.55)
    for x in (-132, -69, 0, 67, 118):
        place("watch_corner_lod1", x, 168, 13.27, 0, 1.37)
        m.box("ink", x, 168, -1, 12, 14, 14.31)
    for j in range(49):
        place("earthen_wall_lod1", -113, 154 - j * 6, 0, pi / 2, 1.005)
    for j in range(13):
        place("earthen_wall_lod1", -110 + j * 6, -140)
    for y in (-137, 10, 150):
        place("watch_corner_lod1", -113, y)
    m.finish()
    group("14 · White Tiger walk")
    m = Work("Striated dry path")
    rng = Random(246)
    for j in range(153):
        y = -148 + j * 1.93
        x = -131 + 7 * sin(y * 0.052) + 2 * cos(y * 0.14)
        yaw = -np.arctan(0.364 * cos(y * 0.052) - 0.28 * sin(y * 0.14))
        m.box("sand", x, y, -0.33, 8.95, 2.45, 0.67, yaw)
        m.box("bone", x, y, 0.342, rng.uniform(5, 7.3), 1.76, 0.116, yaw)
        if j % 3 == 0:
            m.box(
                "ink",
                x + (-1) ** j * 1.34,
                y,
                0.462,
                rng.uniform(2, 4.02),
                0.33,
                0.041,
                yaw + 0.15 * (-1) ** j,
            )
        if j % 15 == 4:
            place("court_lantern_lod1", x - 4.14, y, 0.29, 0, 1.4)
    m.finish()
    group("15 · River terraces")
    for y in (46, 117):
        x = land.axis(y)
        bridge = Work("Humpback crossing")
        for j in range(-16, 17):
            z = 0.27 + 2.28 * cos(pi * j / 33)
            bridge.box("stone", x + j, y, z - 0.83, 1.02, 5.15, 0.85)
            for s in (-1, 1):
                if not j % 2:
                    bridge.box("oxblood", x + j, y + 2.43 * s, z, 0.22, 0.22, 1.46)
        for s in (-1, 1):
            bridge.rod(
                "oxblood",
                [(x + j, y + s * 2.43, 1.52 + 2.28 * cos(pi * j / 33)) for j in range(-16, 17)],
                0.137,
            )
        bridge.finish()
    place("water_pavilion", 56, -62, -3.01, pi * 0.48, 1.24)
    place("water_pavilion", 149, 12, 0, pi / 2, 1.17)
    place("archive", 143, 117, 0, pi / 2, 1.3)
    place("kabata", 89, 143, 0, 0, 1.34)


def grove():
    """Citadel's light competition runs before any decorative planting."""
    import csv
    from functools import lru_cache

    sys.path.insert(0, str(KIT.parent / "citadel/source/cinema"))
    import miyawaki, trees

    group("20 · Miyawaki gardens")
    sizes = lru_cache(None)(lambda m: trees.crown(m)[0])
    packs = set(trees.available())
    census = []
    sites = [
        (-93, 140, 49, 14),
        (-46, 136, 31, 22),
        (16, 138, 34, 21),
        (56, 142, 19, 13),
        (-163, -71, 14, 55),
        (-158, 36, 12, 58),
        (48, -9, 23, 11),
        (61, -152, 42, 8),
        (133, -29, 15, 12),
        (143, 47, 13, 41),
        (93, 74, 11, 21),
        (-99, -158, 34, 11),
        (39, -130, 10, 34),
        (147, -69, 13, 31),
        (81, -29, 12, 31),
        (68, -53, 14, 12),
        (94, 18, 11, 22),
        (115, -30, 21, 11),
        (-40, -175, 19, 20),
        (22, -172, 26, 13),
        (-41, 176, 94, 11),
        (-154, 95, 17, 22),
        (143, -3, 22, 12),
        (74, -151, 35, 9),
    ]
    for order, (x0, y0, w, d) in enumerate(sites):
        seed = 245 + order
        rng = np.random.default_rng(seed)
        x, y = rng.random((2, 3 * w * d))
        x, y = x0 + w * x, y0 + d * y
        edge, _, _ = land.water(x, y)
        ok = (edge > 5) & ((x / 183) ** 4 + (y / 210) ** 4 < 0.72)
        ok &= ((x - x0) / w - 0.5) ** 2 + ((y - y0) / d - 0.5) ** 2 < rng.uniform(0.14, 0.4, len(x))
        ok &= ~((x < 0) & (y < 100))
        ok &= ~((abs(x) < 50) & (y < -145))
        ok &= ~((x > 83) & (abs(y - 46) < 6))
        ok &= ~((x > 83) & (abs(y - 117) < 6))
        ok &= ~((abs(x - 86) < 4) & (y > 44))
        ok &= ~((abs(y - 132) < 4) & (x < 84))
        x, y, edge = x[ok], y[ok], edge[ok]
        if not len(x):
            continue
        damp = 0.46 + 0.37 * np.exp(-edge / 18) + 0.11 * np.sin(x / 6)
        salt = np.full(len(x), 0.12)
        soil = 0.7 + 0.19 * np.sin(y / 16)
        idx, kinds, heights = miyawaki.wood(x, y, soil, salt, damp, seed, 36)
        for i, k, h in zip(idx, kinds, heights):
            name = miyawaki.NAMES[k]
            models = miyawaki.MIX[name].models
            z = float(land.ground(x[i], y[i])) - 0.14
            yaw = rng.uniform(0, tau)
            rv = rng.normal(0, 0.19, len(models))
            if packs.issuperset(models):
                j = np.abs(np.log(h / np.array([sizes(m) for m in models])) + rv).argmin()
                model = models[j]
                ob = link(model, trees.tree(model), (x[i], y[i], z))
                ob.scale = (h / sizes(model),) * 3
                ob.rotation_euler.z = yaw
            else:
                model = "sedge_lod1" if h < 1.9 else "keyaki_vase_lod1"
                place(model, x[i], y[i], z, yaw, h / (0.7 if h < 1.9 else 15), KIT.parent / "mori")
            census.append([seed, name, model, *[round(v, 4) for v in (x[i], y[i], z, h, yaw, damp[i])]])
    with (OUT / "garden.csv").open("w", newline="") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow("patch species model x y z height yaw moisture".split())
        writer.writerows(census)
    print("Garden", len(census), "survivors", flush=True)


def firmament():
    group("80 · Moon and orbit")
    graph, bg = sky((0.12, 0.25, 0.33))

    # Cold stellar dust for camera rays, blue ambient light for the buildings.
    def node(kind, x, y):
        n = graph.nodes.new("ShaderNode" + kind)
        n.location = x, y
        return n

    coords = node("TexCoord", -1100, 200)
    noise = node("TexNoise", -870, 140)
    noise.inputs["Scale"].default_value = 5.2
    noise.inputs["Distortion"].default_value = 0.74
    noise.inputs["Detail"].default_value = 7
    graph.links.new(coords.outputs["Normal"], noise.inputs[0])
    ramp = node("ValToRGB", -620, 140)
    a, b = ramp.color_ramp.elements
    a.position = 0.324
    a.color = (0.003, 0.005, 0.021, 1)
    b.position = 0.68
    b.color = (0.058, 0.315, 0.268, 1)
    graph.links.new(noise.outputs[0], ramp.inputs[0])
    stars = node("TexVoronoi", -870, -300)
    stars.inputs["Scale"].default_value = 183
    graph.links.new(coords.outputs["Normal"], stars.inputs[0])
    threshold = node("Math", -620, -230)
    threshold.operation = "LESS_THAN"
    threshold.inputs[1].default_value = 0.049
    graph.links.new(stars.outputs[0], threshold.inputs[0])
    add = node("MixRGB", -370, 210)
    add.blend_type = "ADD"
    add.inputs[2].default_value = (3, 3.5, 4, 1)
    graph.links.new(threshold.outputs[0], add.inputs[0])
    graph.links.new(ramp.outputs[0], add.inputs[1])
    lp = node("LightPath", -380, -300)
    mix = node("MixRGB", -148, 270)
    mix.inputs[1].default_value = (0.26, 0.468, 0.61, 1)
    graph.links.new(lp.outputs[0], mix.inputs[0])
    graph.links.new(add.outputs[0], mix.inputs[2])
    graph.links.new(mix.outputs[0], bg.inputs[0])
    paint("lunar", (0.96, 0.808, 0.418), 0.97, grain=0.0051, bump=0.78)
    mat = materials["lunar"]
    shader = mat.node_tree.nodes.get("Principled BSDF")
    mat.node_tree.links.new(shader.inputs[0].links[0].from_socket, shader.inputs["Emission Color"])
    shader.inputs["Emission Strength"].default_value = 1.46
    rr = shader.inputs[0].links[0].from_node.color_ramp
    rr.elements[0].color = (0.093, 0.093, 0.066, 1)
    rr.elements[0].position = 0.39
    rr.elements[1].position = 0.601
    m = Work("Near side")
    m.ball("lunar", (0, 0, 0), 451, 144)
    moon = m.finish((0, 1380, 342))
    for ob in moon.children:
        ob.visible_shadow = False
        ob.visible_diffuse = False
    # Share a pivot at the observer. Keep the island's north upright in local space.
    eye = (0, -930, -48)
    pivot = link("Lunar arc · rotate X", None, eye)
    root = link("Palace · level carriage", None)
    root.parent = pivot
    root.location = (0, 930, 48)
    # Scrub from moonrise. Camera views local to the city ride on the level carriage.
    pivot["purpose"] = "Shared apparent motion from Earth, in degrees above the initial bearing"
    scene.frame_start = 1
    scene.frame_end = 480
    for frame, angle in ((1, 0), (480, pi / 8)):
        pivot.rotation_euler.x = angle
        pivot.keyframe_insert(data_path="rotation_euler", index=0, frame=frame)
    scene.frame_set(1)
    driver = root.driver_add("rotation_euler", 0).driver
    var = driver.variables.new()
    var.name = "arc"
    var.type = "SINGLE_PROP"
    var.targets[0].id = pivot
    var.targets[0].data_path = "rotation_euler[0]"
    driver.expression = "-arc"
    moon.parent = pivot
    moon.location.y += 930
    moon.location.z += 48
    for key, coll in groups.items():
        if int(key[:2]) >= 80:
            continue
        for ob in coll.objects:
            if not ob.parent:
                ob.parent = root
    light("Setting sun", (-310, -196, 389), (1, 0.636, 0.364), 3.48, 0.125, (0, 0, 0), True)
    light("Cold rim", (200, 410, 165), (0.31, 0.81, 1), 1.91, 0.28, (0, 0, 0), True)
    camera("sovereign", (7, -638, 336), (0, 0, 2), 41)
    camera("summit", (175, -433, 261), (0, 8, 22), 40)
    camera("pavilion", (102, -123, 3.9), (55, -70, 9.9), 37)
    camera("garden", (8, 133, 10.3), (0, 148, 5.95), 22)
    camera("tiger", (-137, -81, 6), (-126, -26, 8), 28)
    camera("shelf", (133, -52, 1.14), (71, -72, 5), 25)
    camera("survey", (0, -0.01, 652), (0, 0, 0), ortho=778)
    earth = camera("earth", eye, (0, 0, -43), 51)
    tracker = link("Earth framing", None, (0, 930, 37))
    tracker.parent = pivot
    tr = earth.constraints.new("TRACK_TO")
    tr.target = tracker
    tr.track_axis = "TRACK_NEGATIVE_Z"
    tr.up_axis = "UP_Y"
    camera("lagoon", (137, -137, 11), (80, -49, 13), 23)
    camera("strand", (166, -164, 43), (94, -81, 16), 24)
    camera("dragon", (200, 81, 133), (100, 46, 0), 21)
    camera("recognition", (12.5, -14.5, 4.39), (0, 6.36, 9.2), 20)
    camera("spring", (110, 103, 6), (111, 147, 19), 18)
    camera("witness", (13, 10, 6), (0, 0, 5.61), 25)
    camera("south", (-6, -215, 17), (0, -169, 12.6), 29)
    for name, ob in list(groups["90 · Sightlines"].objects.items()):
        if ob != earth and ob != tracker:
            ob.parent = root


def build():
    land.island()
    land.garden()
    court()
    import lanes

    lanes.build()
    import guardians

    guardians.create()
    if "--bare" not in sys.argv:
        grove()
    import crown

    crown.cliffs()
    crown.lacquer()
    crown.island_pavilion()
    firmament()
