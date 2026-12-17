#!/usr/bin/env python3
"""Verify exported sage2_player has zero SQLite/Qt linkage and runs M2 MarbleCourse in Native AOT + CoreCLR reload from cooked manifest."""
import argparse
import os
import platform
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--player', type=Path, required=True)
parser.add_argument('--cooker', type=Path, required=True)
parser.add_argument('--source', type=Path, required=True)
parser.add_argument('--dotnet-root', type=Path, required=True)
parser.add_argument('--host-dll', type=Path, required=True)
parser.add_argument('--game-v1', type=Path, required=True)
parser.add_argument('--game-v2', type=Path, required=True)
parser.add_argument('--aot-lib', type=Path, required=True)
args = parser.parse_args()

system = platform.system()
if system == 'Darwin':
    imports = subprocess.check_output(['otool', '-L', str(args.player)], text=True)
elif system == 'Linux':
    imports = subprocess.check_output(['ldd', str(args.player)], text=True)
elif system == 'Windows' and shutil.which('dumpbin'):
    imports = subprocess.check_output(['dumpbin', '/dependents', str(args.player)], text=True)
else:
    raise SystemExit('Unsupported platform for binary dependency audit')

if re.search(r'sqlite|Qt[56]', imports, re.IGNORECASE):
    raise SystemExit('Exported sage2_player links forbidden SQLite or Qt dependency:\n' + imports)
print('OK: exported sage2_player has zero SQLite and zero Qt linkage')

with tempfile.TemporaryDirectory(prefix='sage2-m2-player-') as tmp:
    root = Path(tmp)
    db = root / 'editor_only.db'
    manifest = root / 'exported.sage2manifest'
    sample_mesh = args.source / 'reference/Ray-Tracing/Assets/Graphics/Dragon_80K.obj'
    if not sample_mesh.is_file():
        sample_mesh = args.source / 'CMakeLists.txt'

    subprocess.run([
        str(args.cooker),
        '--db', str(db),
        '--import', 'mesh', 'meshes/dragon_80k.obj', str(sample_mesh),
        '--cook', str(manifest),
    ], check=True)

    # Delete editor SQLite DB completely before booting exported player!
    db.unlink()
    assert not db.exists() and manifest.is_file()

    # 1. Native AOT exported run (no DOTNET_ROOT, no CoreCLR, no SQLite)
    aot_env = os.environ.copy()
    aot_env['DOTNET_ROOT'] = str(root / 'no-dotnet')
    aot_env['DOTNET_ROOT_ARM64'] = str(root / 'no-dotnet')
    aot_env['DOTNET_ROOT_X64'] = str(root / 'no-dotnet')
    subprocess.run([str(args.player), '--m2-aot', str(args.aot_lib), str(manifest)], env=aot_env, check=True)

    # 2. CoreCLR dev host run with live hot-reload v1 -> v2 + SourceGen property persistence
    subprocess.run([
        str(args.player), '--m2-coreclr',
        str(args.dotnet_root), str(args.host_dll),
        str(args.game_v1), str(args.game_v2), str(manifest),
    ], check=True)

print('PASS m2.player-policy: zero SQLite/Qt in player + Native AOT & CoreCLR reload M2 MarbleCourse verified')
