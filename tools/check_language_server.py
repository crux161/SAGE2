#!/usr/bin/env python3
"""LAB.3 exit check: the pinned language server with a new project, without a network, leaving no process behind."""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
for name in ('program', 'server', 'cli', 'sdk', 'dotnet-root', 'cache'):
    parser.add_argument('--' + name, type=Path, required=True)
args = parser.parse_args()
dotnet = args.dotnet_root.resolve() / ('dotnet.exe' if os.name == 'nt' else 'dotnet')
NO_NETWORK = []
if platform.system() == 'Darwin' and shutil.which('sandbox-exec'):
    NO_NETWORK = ['sandbox-exec', '-p', '(version 1)(allow default)(deny network-outbound (remote ip))'
                  '(allow network-outbound (remote ip "localhost:*"))']
elif platform.system() == 'Linux' and shutil.which('unshare') and \
        subprocess.run(['unshare', '-rn', 'true'], capture_output=True).returncode == 0:
    NO_NETWORK = ['unshare', '-rn']

with tempfile.TemporaryDirectory(prefix='sage2 lsp-') as temporary:  # a space, as in many real folders
    work = Path(temporary).resolve()
    project = work / 'Orbit'
    config = work / 'offline.config'
    config.write_text(f'''<?xml version="1.0" encoding="utf-8"?>
<configuration><packageSources><clear/><add key="sage2" value="{project / 'Packages'}"/>
<add key="microsoft" value="{args.cache.resolve()}"/></packageSources></configuration>
''')
    env = {**os.environ, 'NUGET_PACKAGES': str(work / 'nuget'), 'DOTNET_CLI_TELEMETRY_OPTOUT': '1', 'DOTNET_NOLOGO': '1',
           'DOTNET_SKIP_FIRST_TIME_EXPERIENCE': '1', 'MSBUILDDISABLENODEREUSE': '1', 'TMPDIR': str(work / 'tmp')}
    (work / 'tmp').mkdir()

    def run(*command, timeout=100):
        result = subprocess.run([str(c) for c in command], env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        if result.returncode:
            raise SystemExit(f'{result.stdout}\nFailed: {" ".join(map(str, command))}')
        return result.stdout

    run(args.cli, 'new', project, '--name', 'Orbit', '--sdk', args.sdk)
    tree = project / 'Assets/Tree'
    tree.mkdir(parents=True)
    (tree / 'scene.gltf').write_text(json.dumps({
        'asset': {'version': '2.0'}, 'scenes': [{'nodes': [0]}], 'nodes': [{'mesh': 0}],
        'materials': [{'name': 'Bark'}], 'meshes': [{'name': 'Leaves', 'primitives': [{}]}]}))
    (tree / 'scene.sage_meta.json').write_text('{}')
    run(args.cli, 'build', project, '--dotnet', dotnet, '--nuget-config', config)  # restores the packages, too
    print(run(*NO_NETWORK, args.program, project, args.server.resolve(), dotnet, work / 'logs'), end='')
    if os.name != 'nt':
        processes = subprocess.run(['ps', '-axo', 'pid,command'], capture_output=True, text=True).stdout.splitlines()
        left = [line for line in processes if str(work) in line and str(os.getpid()) not in line.split()[0]]
        if left:
            raise SystemExit('Left behind:\n' + '\n'.join(left))
print('PASS nothing left behind' + ('' if NO_NETWORK else ' (the network was not blocked: no tool for it here)'))
