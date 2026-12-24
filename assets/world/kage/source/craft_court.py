"""Build all parts or supply base names to make just those pairs."""

import sys
from frame import Court, KIT
from palace import BUILDINGS
from street import STREET

if __name__ == "__main__":
    roster = {**BUILDINGS, **STREET}
    for name in sys.argv[1:] or roster:
        for suffix in ("", "_lod1"):
            mesh = Court(name + suffix)
            roster[name](mesh)
            mesh.write(KIT, "Meiro Kage")
