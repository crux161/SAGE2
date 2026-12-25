#!/usr/bin/env python3
"""Build managed SDK/JIT variants and publish Native AOT, with locked restores."""
import argparse
import json
import os
import platform
import shutil
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--dotnet', type=Path, required=True)
parser.add_argument('--build', type=Path, required=True)
parser.add_argument('--rid', required=True)
parser.add_argument('--update-locks', action='store_true', help='Explicitly generate/update package locks for this RID')
args = parser.parse_args()
args.build = args.build.resolve()
args.dotnet = args.dotnet.resolve()
env = os.environ.copy()
env.update(DOTNET_CLI_TELEMETRY_OPTOUT='1', DOTNET_SKIP_FIRST_TIME_EXPERIENCE='1',
           DOTNET_NOLOGO='1', NUGET_XMLDOC_MODE='skip')
if platform.system() == 'Darwin':
    # Native AOT invokes strip/dsymutil by name. GNU binutils on PATH are not
    # substitutes for Apple's Mach-O tools. Restrict this change to the build.
    env['PATH'] = '/usr/bin:' + env.get('PATH', '')
manifest = json.loads((ROOT / 'sdk/dotnet-sdk.json').read_text())
version = subprocess.check_output([str(args.dotnet), '--version'], cwd=ROOT, env=env, text=True).strip()
if version != manifest['sdk_version']: raise SystemExit('SDK version does not match global.json')
outputs = args.build / 'managed'

def build(name, directory, revision='1', aot=False):
    project = ROOT / 'sdk/csharp' / name / (name + '.csproj')
    properties = [f'-p:Sage2Artifacts={outputs}', f'-p:Sage2GameRevision={revision}',
                  f'-p:Sage2Flavor={"aot" if aot else "jit"}']
    if aot: properties += [f'-p:RuntimeIdentifier={args.rid}', '-p:PublishAot=true']
    lock = project.parent / (f'packages.{args.rid}.lock.json' if aot else 'packages.lock.json')
    if not args.update_locks and not lock.is_file():
        raise SystemExit(f'Missing platform lock: {lock}. Generate it explicitly with --update-locks, then review/commit it.')
    restore = [str(args.dotnet), 'restore', str(project), *properties]
    restore += ['--force-evaluate'] if args.update_locks else ['--locked-mode']
    subprocess.run(restore, cwd=ROOT, env=env, check=True)
    command = [str(args.dotnet), 'publish' if aot else 'build', str(project), '-c', 'Release',
               '--no-restore', '--output', str(outputs / directory), *properties]
    subprocess.run(command, cwd=ROOT, env=env, check=True)

build('Sage2.Host', 'host')
build('Sage2.AbiProbe', 'abi-probe')
build('Sage2.SourceGen', 'sourcegen')
build('Sage2.SourceGen.Tests', 'sourcegen-tests')
build('Sage2.SampleGame', 'game-v1')
build('Sage2.SampleGame', 'game-v2', '2')
build('Sage2.SampleGame', 'game-bad-abi', '99')
build('Sage2.SampleGame', 'aot', aot=True)
build('Sage2.AbiProbe', 'abi-probe-aot', aot=True)
# Keep the selected SDK's hosting/runtime notices with the local build output.
notices = outputs / 'notices'; notices.mkdir(exist_ok=True)
for name in ['LICENSE.txt', 'ThirdPartyNotices.txt']:
    source = args.dotnet.parent / name
    if source.is_file(): shutil.copyfile(source, notices / name)
(outputs / 'complete.stamp').write_text(f'SDK {version}; RID {args.rid}; locked={not args.update_locks}\n')
print('Managed builds and Native AOT publish complete:', outputs)
