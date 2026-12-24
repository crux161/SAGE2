"""Build selected base names or the complete paired Iso collection."""

import sys
from functools import partial
from coast import Coast, KIT
from geology import FORMS, sculpt, surface

from beach import basalt, boulders, shingle, ribs
from flora import pine, grass, bindweed, daisy
from tide import pool, shellbed, star, wrack, anemone

DETAILS = {"colonnade": basalt, "storm_blocks": boulders, "shingle": shingle, "tilted_ribs": ribs}
DETAILS.update(
    flag_pine=partial(pine, flag=True),
    black_pine=partial(pine, flag=False),
    dune_grass=grass,
    bindweed=bindweed,
    seaside_daisy=daisy,
)
DETAILS.update(
    round_pool=partial(pool, elongated=False),
    rift_pool=partial(pool, elongated=True),
    mussels=shellbed,
    ochre_star=star,
    wrack=wrack,
    anemone=partial(anemone, root=(0, 0, 0), r=0.123, seed=841),
)


def build(name):
    if name in FORMS:
        form = FORMS[name]
        raw = surface(form)
    for suffix in ("", "_lod1"):
        mesh = Coast(name + suffix)
        if name in FORMS:
            sculpt(mesh, raw, form)
        else:
            DETAILS[name](mesh)
        mesh.write(KIT, "Meiro Iso")


if __name__ == "__main__":
    for name in sys.argv[1:] or [*FORMS, *DETAILS]:
        build(name)
