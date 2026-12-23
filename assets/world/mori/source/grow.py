"""Rebuild individual Mori glTF assets. Optional arguments select base names."""

import sys
from functools import partial

from decay import caps, stump
from floor import bole, stones
from mesh import KIT, Forest
from trees import cedar, deciduous
from understory import fern, litter, sedge, shrub, sorrel

ASSETS = {
    "hollow_stump": stump,
    "amber_caps": caps,
    "rhododendron": shrub,
    "sword_fern": fern,
    "sedge": sedge,
    "sorrel": sorrel,
    "litter": litter,
    "nurse_log": partial(bole, length=5.4, radius=0.46, seed=418),
    "split_log": partial(bole, length=2.85, radius=0.32, seed=712),
    "snag": partial(bole, length=4.63, radius=0.62, seed=518, upright=True),
    "erratic": partial(stones, form="erratic"),
    "shelf": partial(stones, form="shelf"),
    "scree": partial(stones, form="scree"),
    "sugi_young": partial(cedar, stage=0),
    "sugi_canopy": partial(cedar, stage=1),
    "sugi_veteran": partial(cedar, stage=2),
    "keyaki_sapling": partial(deciduous, species=1, mature=False),
    "keyaki_vase": partial(deciduous, species=1, mature=True),
    "kaede_coppice": partial(deciduous, species=2, mature=False),
    "kaede_lean": partial(deciduous, species=2, mature=True),
}

if __name__ == "__main__":
    for name in sys.argv[1:] or ASSETS:
        for suffix in ("", "_lod1"):
            mesh = Forest(name + suffix)
            ASSETS[name](mesh)
            mesh.write(KIT, "Meiro Mori")
