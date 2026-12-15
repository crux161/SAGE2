#!/usr/bin/env python3
"""Check the actual reference checkout against recorded upstream provenance."""

import hashlib
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def git(directory, *args):
    return subprocess.check_output(["git", "-C", str(directory), *args], text=True).strip()


def check():
    record = json.loads((ROOT / "docs/migration/sage1-baseline.json").read_text())
    legacy = ROOT / record["path"]
    for args, expected in [(("rev-parse", "HEAD"), record["commit"]),
                           (("rev-parse", "HEAD^{tree}"), record["tree"]),
                           (("remote", "get-url", "origin"), record["url"])]:
        actual = git(legacy, *args)
        if actual != expected:
            raise ValueError(f"Legacy provenance mismatch for {args}: {actual}")
    if git(legacy, "status", "--porcelain", "--untracked-files=all"):
        raise ValueError("Legacy checkout or its submodules have local changes")
    for path, expected in record["submodules"].items():
        if git(legacy / path, "rev-parse", "HEAD") != expected:
            raise ValueError(f"Wrong or uninitialized legacy submodule: {path}")
    for path, expected in record["files_sha256"].items():
        actual = hashlib.sha256((legacy / path).read_bytes()).hexdigest()
        if actual != expected:
            raise ValueError(f"Legacy reference file changed: {path}")
    print(f"OK legacy SAGE {record['commit']} with both pinned submodules")
    print("Bootstrap provenance verified; no SAGE2 M0 implementation tests were run.")


if __name__ == "__main__":
    try:
        check()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"bootstrap: {error}", file=sys.stderr)
        sys.exit(1)
