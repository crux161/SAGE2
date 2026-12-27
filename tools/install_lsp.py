#!/usr/bin/env python3
"""Install the pinned C# language server under .cache/lsp, checking its SHA512. SAGE·Lab reads the server.json it writes."""
import argparse
import hashlib
import json
from pathlib import Path
import platform
import shutil
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--root', type=Path, default=ROOT / '.cache/lsp')
parser.add_argument('--archive', type=Path, help='use this downloaded package; it must still match the pin')
args = parser.parse_args()
pin = json.loads((ROOT / 'sdk/lsp-tool.json').read_text())
system = {'Darwin': 'osx', 'Linux': 'linux', 'Windows': 'win'}[platform.system()]
arch = {'arm64': 'arm64', 'aarch64': 'arm64', 'x86_64': 'x64', 'amd64': 'x64'}[platform.machine().lower()]
rid = f'{system}-{arch}'
entry = pin['archives'][rid]
root = args.root.resolve()
target = root / 'server.json'
if target.exists():
    present = json.loads(target.read_text()).get('version')
    if present != pin['version']:
        raise SystemExit(f'{root} holds version {present}, not {pin["version"]}; remove it or choose another --root')
    print(f'Already installed: {pin["name"]} {present} ({root})')
    raise SystemExit(0)
if root.exists() and any(root.iterdir()):
    raise SystemExit(f'Refusing to replace a nonempty directory: {root}')
root.parent.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix='sage2-lsp-', dir=root.parent) as tmp:
    archive = args.archive
    if archive is None:
        archive = Path(tmp) / 'server.nupkg'
        with urllib.request.urlopen(entry['url'], timeout=60) as source, archive.open('wb') as output:
            shutil.copyfileobj(source, output)
    with archive.open('rb') as source:
        if archive.stat().st_size != entry['size'] or hashlib.file_digest(source, 'sha512').hexdigest() != entry['sha512']:
            raise SystemExit('Language server SHA512 mismatch')
    stage = Path(tmp) / 'stage'
    with zipfile.ZipFile(archive) as package:
        package.extractall(stage / 'package')
    server = {'name': pin['name'], 'version': pin['version'], **pin['server']}
    server['command'] = [part.replace('{rid}', rid) for part in server['command']]
    dll = stage / server['command'][1].removeprefix('{here}/')
    if not dll.is_file():
        raise SystemExit(f'The package does not hold {dll.name}')
    (stage / 'server.json').write_text(json.dumps(server, indent=2) + '\n')
    if root.exists():
        root.rmdir()
    stage.rename(root)
print(f'Installed verified {pin["name"]} {pin["version"]} for {rid} in {root}')
