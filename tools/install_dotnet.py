#!/usr/bin/env python3
"""Install the pinned .NET SDK locally, validating Microsoft's SHA512 archive."""
import argparse
import hashlib
import json
from pathlib import Path
import platform
import shutil
import subprocess
import tarfile
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--root', type=Path, default=ROOT / '.cache/dotnet')
args = parser.parse_args()
args.root = args.root.resolve()
manifest = json.loads((ROOT / 'sdk/dotnet-sdk.json').read_text())
system = {'Darwin': 'osx', 'Linux': 'linux', 'Windows': 'win'}[platform.system()]
arch = {'arm64': 'arm64', 'aarch64': 'arm64', 'x86_64': 'x64', 'amd64': 'x64'}[platform.machine().lower()]
rid = f'{system}-{arch}'
entry = manifest['archives'][rid]
executable = args.root / ('dotnet.exe' if system == 'win' else 'dotnet')
if executable.exists():
    version = subprocess.check_output([str(executable), '--version'], cwd=ROOT, text=True).strip()
    if version != manifest['sdk_version']:
        raise SystemExit('Existing SDK differs from pin; choose a separate --root')
    print(f'Already installed: .NET {version} ({args.root})')
else:
    args.root.parent.mkdir(parents=True, exist_ok=True)
    if args.root.exists() and any(args.root.iterdir()):
        raise SystemExit('Refusing to replace a nonempty SDK directory')
    with tempfile.TemporaryDirectory(prefix='sage2-sdk-', dir=args.root.parent) as tmp:
        tmp = Path(tmp)
        archive = tmp / ('sdk.zip' if system == 'win' else 'sdk.tar.gz')
        with urllib.request.urlopen(entry['url'], timeout=60) as source, archive.open('wb') as output:
            shutil.copyfileobj(source, output)
        with archive.open('rb') as source:
            if hashlib.file_digest(source, 'sha512').hexdigest() != entry['sha512']:
                raise SystemExit('SDK archive SHA512 mismatch')
        stage = tmp / 'sdk'; stage.mkdir()
        if system == 'win':
            with zipfile.ZipFile(archive) as package: package.extractall(stage)
        else:
            with tarfile.open(archive) as package: package.extractall(stage, filter='data')
        if args.root.exists(): args.root.rmdir()
        stage.rename(args.root)
    print(f'Installed verified .NET {manifest["sdk_version"]} for {rid} in {args.root}')
