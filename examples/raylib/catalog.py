"""Maintain the frozen raylib inventory and check port credits without fetching anything."""

import argparse
from hashlib import sha256
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parent
REV = "914034f1880b53e8c861a7dc68762e7655f2192d"
NOTICE = "882a5a819cf562aa3583aae3af3f2211dda15c63de9fc8cc4b399a2f9e78d799"
CATALOG = ROOT / "CATALOG.md"


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def inventory(upstream):
    revision = subprocess.check_output(
        ["git", "-C", upstream, "rev-parse", "HEAD"], text=True
    ).strip()
    require(revision == REV, f"Expected raylib {REV}, found {revision}")
    require((upstream / "LICENSE").read_bytes() == (ROOT / "LICENSE").read_bytes(),
            "Original raylib notice differs")
    sources = upstream / "examples"
    return sorted(p.relative_to(sources) for p in sources.glob("*/*.c"))


def check_port(path, source, upstream):
    port = path.read_text()
    for credit in ("SPDX-License-Identifier: Zlib",
                   f"Altered SAGE2 port of raylib examples/{source.as_posix()} ({REV[:12]})",
                   "Copyright (c)", "../../LICENSE"):
        require(credit in port, f"{path} lacks {credit}")
    if upstream:
        original = (upstream / "examples" / source).read_text()
        for line in original.splitlines():
            if "Copyright (c)" in line or "contributed by" in line:
                require(line.lstrip("* ").strip() in port, f"Missing original credit in {path}")


def render(sources, upstream):
    require(len(set(sources)) == len(sources) == 227, "Expected 227 unique example paths")
    ports = {p.parent.relative_to(ROOT).with_suffix(".c"): p for p in ROOT.glob("*/*/main.cpp")}
    require(ports.keys() <= set(sources), "Unknown example project")
    require({p.parent for p in ports.values()} ==
            {p.parent for p in ROOT.glob("*/*/CMakeLists.txt")}, "Missing source or CMake file")
    lines = [
        "# raylib example inventory", "",
        f"{len(ports)} ported · {len(sources) - len(ports)} pending · {len(sources)} total", "",
        f"[Pinned upstream examples](https://github.com/raysan5/raylib/tree/{REV}/examples) · "
        "[Build and controls](README.md)", "",
        "Checked entries link to independent SAGE2 projects. Unchecked entries record upstream "
        "source paths only. Review media and auxiliary code separately before porting. In particular, "
        "the car credited in `shaders_basic_pbr.c` has a noncommercial restriction.", "",
    ]
    for category in sorted({p.parent for p in sources}):
        group = [p for p in sources if p.parent == category]
        count = sum(p in ports for p in group)
        lines.extend([f"## {category} ({count}/{len(group)})", ""])
        for source in group:
            name = source.as_posix()
            if source in ports:
                check_port(ports[source], source, upstream)
                lines.append(f"- [x] [`{name}`]({ports[source].relative_to(ROOT).as_posix()})")
            else:
                lines.append(f"- [ ] `{name}`")
        lines.append("")
    return "\n".join(lines)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--upstream", type=Path, help="Optional pinned raylib checkout for full audit")
    parser.add_argument("--write", action="store_true", help="Refresh inventory from --upstream")
    args = parser.parse_args()
    require(sha256((ROOT / "LICENSE").read_bytes()).hexdigest() == NOTICE,
            "The pinned raylib notice changed")
    if args.upstream:
        paths = inventory(args.upstream)
    else:
        require(not args.write, "--write requires --upstream")
        paths = [Path(line.split("`")[1]) for line in CATALOG.read_text().splitlines()
                 if line.startswith("- [")]
    expected = render(paths, args.upstream)
    if args.write:
        CATALOG.write_text(expected)
    require(CATALOG.read_text() == expected, "Stale catalog. Run catalog.py --upstream PATH --write")
    print(expected.splitlines()[2])
