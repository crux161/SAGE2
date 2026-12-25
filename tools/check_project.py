#!/usr/bin/env python3
"""LAB.1 exit check: a standalone project, outside this repository, without a network.

Creates a project with sage2_cli, builds it for CoreCLR and for Native AOT, runs 60 ticks of each and
compares what the game did. Also shows that the project's guards work: locked packages, warnings as
errors and the AOT analyzers.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import math
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tempfile

parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
for name in ('source', 'cli', 'player', 'sdk', 'dotnet-root', 'host-dll'):
    parser.add_argument('--' + name, type=Path, required=True)
parser.add_argument('--rid', required=True)
args = parser.parse_args()
source = args.source.resolve()
dotnet = args.dotnet_root / ('dotnet.exe' if platform.system() == 'Windows' else 'dotnet')

NO_NETWORK = []
if platform.system() == 'Darwin' and shutil.which('sandbox-exec'):
    NO_NETWORK = ['sandbox-exec', '-p', '(version 1)(allow default)(deny network-outbound (remote ip))'
                  '(allow network-outbound (remote ip "localhost:*"))']
elif platform.system() == 'Linux' and shutil.which('unshare') and \
        subprocess.run(['unshare', '-rn', 'true'], capture_output=True).returncode == 0:
    NO_NETWORK = ['unshare', '-rn']


def run(*command, env=None, fails=False, cwd=None):
    result = subprocess.run([str(c) for c in command], env=env, cwd=cwd, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
    if (result.returncode != 0) != fails:
        raise SystemExit(f'{result.stdout}\n{"Unexpected success" if fails else "Failed"}: {" ".join(map(str, command))}')
    return result.stdout


with tempfile.TemporaryDirectory(prefix='sage2-project-') as temporary:
    # The space is deliberate. NuGet's own folder has none: .NET 10's Native AOT link step cannot handle one there.
    work = Path(temporary).resolve() / 'my projects'
    work.mkdir()
    assert source not in work.parents, work
    project = work / 'Orbit'
    run(args.cli, 'new', project, '--name', 'Orbit', '--sdk', args.sdk)
    assert 'OK Orbit' in run(args.cli, 'check', project)
    run(args.cli, 'new', project, '--name', 'Orbit', '--sdk', args.sdk, fails=True)
    files = {p.relative_to(project): p.read_bytes() for p in project.rglob('*') if p.is_file()}
    for path, data in files.items():
        for forbidden in (source, args.sdk.resolve()):
            assert str(forbidden).encode() not in data, f'{path} names {forbidden}'
    version = json.loads((args.sdk / 'sdk.json').read_text())['version']
    print(f'Created {len(files)} files with packages {version}; none names this repository')

    # An empty package folder, no user settings and no network: only the project's packages and the pinned
    # Microsoft packages that this repository's own build restored before.
    config = work / 'offline.config'
    config.write_text(f'''<?xml version="1.0" encoding="utf-8"?>
<configuration><packageSources><clear/><add key="sage2" value="{project / 'Packages'}"/>
<add key="microsoft" value="{source / '.cache/nuget/packages'}"/></packageSources></configuration>
''')
    env = os.environ.copy()
    env.update(NUGET_PACKAGES=str(work.parent / 'nuget'), DOTNET_CLI_TELEMETRY_OPTOUT='1', DOTNET_NOLOGO='1',
               DOTNET_SKIP_FIRST_TIME_EXPERIENCE='1', MSBUILDDISABLENODEREUSE='1')
    if platform.system() == 'Darwin': env['PATH'] = '/usr/bin:' + env['PATH']  # Apple's strip, see build_managed.py
    if NO_NETWORK:
        probe = 'import socket; socket.create_connection(("192.0.2.1", 443), 2)'
        assert 'not permitted' in (blocked := run(*NO_NETWORK, sys.executable, '-c', probe, fails=True)) or 'unreachable' in blocked, blocked

    def build(folder, *extra, fails=False):
        return run(*NO_NETWORK, args.cli, 'build', folder, '--dotnet', dotnet, '--nuget-config', config, *extra, env=env, fails=fails)

    with ThreadPoolExecutor() as pool:
        jit, aot = pool.submit(build, project), pool.submit(build, project, '--aot', args.rid)
        jit, aot = (Path(re.search(r'^Built (.+)$', j.result(), re.M).group(1)) for j in (jit, aot))
    for path, data in files.items():
        assert (project / path).read_bytes() == data, f'the build changed {path}'
    print('Built for CoreCLR and Native AOT', 'with the network blocked' if NO_NETWORK else '(network NOT blocked on this system)')

    nowhere = {**os.environ, **{k: str(work / 'no-dotnet') for k in ('DOTNET_ROOT', 'DOTNET_ROOT_ARM64', 'DOTNET_ROOT_X64')}}
    outputs = {'CoreCLR': run(args.player, '--run-coreclr', args.dotnet_root, args.host_dll, jit, 60),
               'Native AOT': run(args.player, '--run-aot', aot, 60, env=nowhere)}
    poses = {}
    for mode, text in outputs.items():
        assert f'PASS project ({mode}): 60 ticks' in text and 'left entity' not in text, text
        assert text.count('game: Orbit: started') == text.count('game: Orbit: stopped') == (2 if mode == 'CoreCLR' else 1), text
        poses[mode] = {tuple(map(float, m)) for m in re.findall(r'^entity \d+ at (\S+) (\S+) (\S+)$', text, re.M)}
        # One radian per second on a circle of 1.5 m, for one second.
        (x, y, z), = poses[mode]
        assert math.dist((x, y, z), (1.5 * math.cos(1), 0.5, 1.5 * math.sin(1))) < 0.001, text
    assert poses['CoreCLR'] == poses['Native AOT'], poses
    print('60 ticks in each mode, same result:', *poses['CoreCLR'])
    print(run(sys.executable, source / 'tools/check_aot_artifact.py', aot).splitlines()[0])

    # Each guard gets its own copy, so all of them can run at once.
    def guard(name, expected, change):
        folder = work / f'guard-{name}'
        shutil.copytree(project, folder, ignore=shutil.ignore_patterns('.sage2'))
        change(folder)
        output = build(folder, fails=True)
        assert re.search(expected, output), f'{name}: expected {expected}\n{output}'
        return f'{name} ({re.search(expected, output).group(0)})'

    def tamper(folder):
        lock = folder / 'Scripts/packages.lock.json'
        data = json.loads(lock.read_text())
        entry = data['dependencies']['net10.0']['Sage2.Bindings']
        entry['contentHash'] = entry['contentHash'][::-1]
        lock.write_text(json.dumps(data))

    def script(code):
        return lambda folder: (folder / 'Scripts/Extra.cs').write_text(f'namespace Orbit; internal static class Extra {{ {code} }}')

    def loosen(folder):
        project_file = folder / 'Scripts/Orbit.Scripts.csproj'
        project_file.write_text(project_file.read_text().replace('</ItemGroup>', '<PackageReference Include="Microsoft.NET.ILLink.Tasks" Version="10.0.1" /></ItemGroup>'))

    with ThreadPoolExecutor(3) as pool:
        guards = [pool.submit(guard, *g) for g in (
            ('changed package', 'NU1403', tamper), ('unlocked package', 'NU1004', loosen),
            ('warning', 'error CS0219', script('static void F() { int unused = 1; }')),
            ('code unfit for AOT', 'error IL(2055|3050)', script('static object F(System.Type t) => typeof(System.Collections.Generic.List<>).MakeGenericType(t);')))]
        rebuilt = pool.submit(run, sys.executable, source / 'tools/build_sdk.py', '--dotnet', dotnet, '--output', work / 'sdk', '--rid', args.rid, '--packages-only')
        print('Refused:', '; '.join(g.result() for g in guards))
        rebuilt.result()
    for package in sorted((args.sdk / 'packages').iterdir()):
        assert (work / 'sdk/packages' / package.name).read_bytes() == package.read_bytes(), f'{package.name} is not repeatable'
    print('The packages build to the same bytes again')
print('PASS lab.standalone-project')
