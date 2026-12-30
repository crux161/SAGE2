#!/usr/bin/env python3
"""Verify offline, or restore absent unmodified snapshots from pinned archives."""

import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import shutil
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "vendor/manifest.json"


def tree_digest(directory):
    """SHA256 of sorted UTF-8 paths + NUL + each file's SHA256 + LF.

    Byte contents and paths are portable across host filesystems. File modes,
    directories and timestamps are deliberately excluded. Symlinks are forbidden.
    """
    digest = hashlib.sha256()
    files = sorted(directory.rglob("*"), key=lambda p: p.relative_to(directory).as_posix())
    count = 0
    for path in files:
        if path.is_symlink():
            raise ValueError(f"Symlink not permitted in snapshot: {path}")
        if path.is_file():
            relative = path.relative_to(directory).as_posix()
            file_hash = hashlib.sha256(path.read_bytes()).hexdigest()
            digest.update((relative + "\0" + file_hash + "\n").encode("utf-8"))
            count += 1
    return digest.hexdigest(), count


def extract_snapshot(archive, destination, includes):
    """Copy allowlisted regular files; never execute archive content."""
    matched = set()
    with tarfile.open(archive, "r:gz") as source:
        for member in source:
            path = PurePosixPath(member.name)
            if path.is_absolute() or ".." in path.parts:
                raise ValueError(f"Unsafe archive path: {member.name}")
            relative = PurePosixPath(*path.parts[1:])
            name = relative.as_posix()
            selected = [p for p in includes if name == p or name.startswith(p + "/")]
            if not selected:
                continue
            if member.isdir():
                continue
            if not member.isfile():
                raise ValueError(f"Non-regular archive entry: {member.name}")
            target = destination.joinpath(*relative.parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            with source.extractfile(member) as stream, target.open("wb") as output:
                shutil.copyfileobj(stream, output)
            target.chmod(0o755 if member.mode & 0o111 else 0o644)
            matched.update(selected)
    missing = set(includes) - matched
    if missing:
        raise ValueError(f"Archive does not contain selections: {sorted(missing)}")


def verify(entry, destination):
    if destination.is_symlink():
        raise ValueError(f"Snapshot directory must not be a symlink: {destination}")
    if not destination.is_dir():
        raise ValueError(f"Missing {entry['path']}; restore with tools/vendor.py sync")
    actual, count = tree_digest(destination)
    if actual != entry["tree_sha256"] or count != entry["file_count"]:
        raise ValueError(f"Modified/incomplete {entry['path']}; refusing to trust or overwrite it")
    for license_path in entry["license_files"]:
        if not (destination / license_path).is_file():
            raise ValueError(f"Missing license: {entry['path']}/{license_path}")


def download(url, output, sha256):
    request = urllib.request.Request(url, headers={"User-Agent": "SAGE2-bootstrap"})
    with urllib.request.urlopen(request, timeout=120) as response, output.open("wb") as file:
        shutil.copyfileobj(response, file)
    if hashlib.sha256(output.read_bytes()).hexdigest() != sha256:
        raise ValueError(f"Download hash mismatch: {url}")


def sync(entry, destination):
    if destination.exists():
        verify(entry, destination)
        return
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".sage2-vendor-", dir=destination.parent) as temp:
        temp = Path(temp)
        staged = temp / "source"
        staged.mkdir()
        if "files" in entry:
            for name, source in entry["files"].items():
                path = PurePosixPath(name)
                if path.is_absolute() or ".." in path.parts:
                    raise ValueError(f"Unsafe snapshot path: {name}")
                output = staged.joinpath(*path.parts)
                output.parent.mkdir(parents=True, exist_ok=True)
                download(source["url"], output, source["sha256"])
        else:
            archive = temp / "archive"
            url = entry.get("archive_url")
            if url is None:
                url = f"https://codeload.github.com/{entry['repository']}/tar.gz/{entry['commit']}"
            download(url, archive, entry["archive_sha256"])
            if url.endswith(".zip"):
                with zipfile.ZipFile(archive) as source:
                    for name in entry["include_paths"]:
                        if PurePosixPath(name).name != name:
                            raise ValueError(f"Expected a flat release file: {name}")
                        (staged / name).write_bytes(source.read(name))
            else:
                extract_snapshot(archive, staged, entry["include_paths"])
        verify(entry, staged)
        staged.rename(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["verify", "sync"])
    parser.add_argument("names", nargs="*", help="Optional dependency names from the manifest")
    args = parser.parse_args()
    manifest = json.loads(MANIFEST.read_text())
    if manifest["schema_version"] != 1:
        parser.error("Unsupported manifest schema")
    entries = manifest["dependencies"]
    unknown = set(args.names) - {entry["name"] for entry in entries}
    if unknown:
        parser.error(f"Unknown dependencies: {sorted(unknown)}")
    for entry in entries:
        if args.names and entry["name"] not in args.names:
            continue
        destination = ROOT / entry["path"]
        if args.command == "sync":
            sync(entry, destination)
        verify(entry, destination)
        pin = entry.get("commit") or entry["archive_sha256"]
        print(f"OK {entry['name']} {entry['revision']} {pin[:12]} ({entry['file_count']} files)")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, tarfile.TarError, zipfile.BadZipFile) as error:
        print(f"vendor: {error}", file=sys.stderr)
        sys.exit(1)
