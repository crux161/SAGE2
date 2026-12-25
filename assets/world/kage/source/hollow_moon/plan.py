"""Where everything stands, and from where it is seen. Numbers are read off the paintings; see SPEC.md.

Metres, x east, y north, z up; origin = court paving under the kirin.
"""
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
LAYOUT = json.loads((HERE / "layout.json").read_text())        # traced polylines: rim, walls, shore, river, red lines
FRETWORK = json.loads((HERE / "fretwork.json").read_text())    # cut-outs of the pierced screens

PALACE = (0.0, 149.0)                       # axis of the golden palace
GATE = (0.0, -82.0)                         # main gatehouse
COURT = [(-61.4, -85.1), (-61.4, 39.5), (-108.7, 39.5), (-108.7, 244.2), (108.7, 244.2), (108.7, 39.5), (61.4, 39.5), (61.4, -85.1)]

# The Four Symbols and the Kirin. at = centre of the statue's foot on its plinth; face = degrees, 0 looks south, 90 east;
# size = height of the figure in metres. The land is laid out for them: road in the west, river in the east,
# the open terrace in the south and the mountain wall in the north.
BEASTS = {
    "kirin": dict(at=(0.0, -5.2, 9.4), face=0, size=14.2),          # Huanglong's court: the centre, earth
    "phoenix": dict(at=(0.0, -106.4, 3.6), face=0, size=23.8),      # Zhuque, the Vermilion Bird: south, fire
    "dragon": dict(at=(126.0, 12.0, 4.2), face=70, size=17.0),      # Qinglong, the Azure Dragon: east, from the lake
    "tiger": dict(at=(-150.0, 12.0, 5.0), face=-70, size=15.0),     # Baihu, the White Tiger: west, on the dry road
    "tortoise": dict(at=(0.0, 312.0, 24.0), face=180, size=16.0),   # Xuanwu, tortoise and snake: north, under the wall
}

# In painting 2 the same buildings are massed differently: see SPEC.md section 0.
FRONT = dict(palace=19.0, gate=-5.3)


def front(view):
    """True while building for the silhouette of painting 2."""
    return VIEWS.get(view, {}).get("set") == "front"


def _level(eye, lens, shift, **more):
    return dict(eye=eye, at=(eye[0], eye[1] + 100.0, eye[2]), lens=lens, shift=shift, **more)


P4, P3 = (2304, 1728), (2688, 1512)
VIEWS = {
    # Matched to the paintings: level cameras with lens shift, checked to 1.5 px against the solved vanishing points.
    "silhouette": _level((0, -295, -9), 24.61, (-0.0007, 0.0590), res=P4, set="front", light="moon", painting="2.jpeg"),
    "survey": _level((0, -295.7, 130), 21.96, (0.0001, -0.2195), res=P3, set="island", light="day", painting="3.jpeg"),
    "grotto": _level((0, 0, 3.3), 23.31, (0, 0.1111), res=P4, set="grotto", light="grotto", painting="4.jpeg"),
    "phoenix_hall": _level((0, 0, 1.7), 19.38, (0.1680, 0.1133), res=P4, set="phoenix_hall", light="hall", painting="5.jpeg"),
    "gate_hall": _level((0, 0, 1.5), 18.17, (0.0095, 0.1688), res=P4, set="gate_hall", light="hall", painting="6.jpeg"),
    "throne_hall": _level((0, 0, 1.6), 23.55, (0.0004, 0.1523), res=P4, set="throne_hall", light="hall", painting="7.jpeg"),
    # Cinematic frames of our own.
    "kirin": dict(eye=(8, -50, 4.0), at=(2, 20, 27), lens=28, res=(2560, 1440), set="island", light="dusk"),
    "vermilion_bird": dict(eye=(7, -162, 3.0), at=(-1, -106, 19), lens=30, res=(2560, 1440), set="island", light="dusk"),
    "azure_dragon": dict(eye=(133, -40, 3.0), at=(122, 12, 17), lens=28, res=(2560, 1440), set="island", light="dusk"),
    "white_tiger": dict(eye=(-184, -14, 5.0), at=(-130, 32, 13), lens=30, res=(2560, 1440), set="island", light="dusk"),
    "black_tortoise": dict(eye=(26, 356, 40), at=(-4, 300, 32), lens=30, res=(2560, 1440), set="island", light="dusk"),
    "approach": dict(eye=(-300, -380, 60), at=(0, 60, 30), lens=32, res=(2560, 1097), set="island", light="dusk"),
    "horns": dict(eye=(92, 62, 6.0), at=(8, 149, 62), lens=24, res=(1728, 2304), set="island", light="dusk"),
    # From the ground: the moon is half a degree wide. At 50 mm and this size one pixel is about one minute of arc, the
    # limit of a good eye, so the first frame shows what an unaided watcher sees; the second looks through a long lens.
    "from_earth": dict(eye=(0, 0, 15.6), at=(0, 100, 26.4), lens=50, res=(2560, 1440), set="earth", light="earth"),
    "moonrise": dict(eye=(0, 0, 15.6), at=(0, 100, 31.6), lens=640, res=(2560, 1440), set="earth", light="earth"),
    # Painting 2 again, black on clear: the outline that earth.py (and later the engine's sky) lays over the moon.
    "outline": _level((0, -295, -9), 24.61, (-0.0007, 0.0590), res=(4096, 3072), set="front", light="outline"),
}

# Modules built for each set, in order; "module:function" calls that function instead of build().
SETS = {
    "island": ["land", "palace", "precinct", "pavilions", "beasts", "air"],
    "front": ["land", "palace", "precinct", "air"],
    "grotto": ["grotto", "air"],
    "phoenix_hall": ["halls:phoenix", "beasts:idol", "air"],
    "gate_hall": ["halls:gate", "beasts:gate_kirin", "air"],
    "throne_hall": ["halls:throne", "air"],
    "earth": ["earth"],
}
