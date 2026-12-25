#!/usr/bin/env python3
"""Build the SAGE2 SDK folder that new projects are made from.

  packages/   Sage2.Bindings and Sage2.SourceGen as NuGet packages
  template/   the starter project, with package locks for this machine's runtime
  sdk.json    version and SHA-256 of every package

The same sources give the same bytes, whatever folder they are built in. The version ends in a
hash of the package contents, so a changed package never hides behind a cached one.
"""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import tempfile
from xml.sax.saxutils import escape
import zipfile

ROOT = Path(__file__).resolve().parents[1]
PLACEHOLDER = '0.0.0-sdk'
# Description, folder inside the package, extra nuspec lines, and the projects whose output goes in.
PACKAGES = {
    'Sage2.Bindings': ('C# view of the SAGE2 engine: C ABI structs, function tables and script attributes.',
                       'lib/net10.0', '', ('Sage2.Bindings',)),
    'Sage2.SourceGen': ('Compile-time registration of SAGE2 scripts, constants for assets and scenes, checks and quick fixes.',
                        'analyzers/dotnet/cs', '<developmentDependency>true</developmentDependency>',
                        ('Sage2.SourceGen', 'Sage2.CodeFixes')),
}
parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument('--dotnet', type=Path, required=True)
parser.add_argument('--output', type=Path, required=True)
parser.add_argument('--rid', required=True, help='runtime to make a Native AOT lock for')
parser.add_argument('--packages-only', action='store_true', help='skip the template and its locks')
args = parser.parse_args()
dotnet, target = args.dotnet.resolve(), args.output.resolve()
if target.exists() and any(target.iterdir()) and not (target / 'sdk.json').is_file():
    raise SystemExit(f'Refusing to replace a folder that is not a SAGE2 SDK: {target}')
env = os.environ.copy()
env.update(DOTNET_CLI_TELEMETRY_OPTOUT='1', DOTNET_SKIP_FIRST_TIME_EXPERIENCE='1', DOTNET_NOLOGO='1')
if platform.system() == 'Darwin':
    env['PATH'] = '/usr/bin:' + env.get('PATH', '')  # see build_managed.py


def run(*command, cwd=ROOT):
    result = subprocess.run([str(c) for c in command], cwd=cwd, env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.returncode:
        raise SystemExit(f'{result.stdout}\nFailed: {" ".join(map(str, command))}')


def package(output, name, version, files):
    """A NuGet package written by hand: `dotnet pack` puts times and random names into it."""
    description, _, extra, _ = PACKAGES[name]
    nuspec = f'''<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://schemas.microsoft.com/packaging/2013/05/nuspec.xsd">
  <metadata>
    <id>{name}</id>
    <version>{version}</version>
    <authors>SAGE2 contributors</authors>
    <license type="expression">Apache-2.0</license>
    <description>{escape(description)}</description>
    {extra}
    <dependencies><group targetFramework="net10.0" /></dependencies>
  </metadata>
</package>
'''
    relationships = f'''<?xml version="1.0" encoding="utf-8"?>
<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Type="http://schemas.microsoft.com/packaging/2010/07/manifest" Target="/{name}.nuspec" Id="R1" /></Relationships>
'''
    types = '''<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml" /><Default Extension="nuspec" ContentType="application/octet" /><Default Extension="dll" ContentType="application/octet" /><Default Extension="xml" ContentType="application/octet" /></Types>
'''
    entries = {'_rels/.rels': relationships, '[Content_Types].xml': types, f'{name}.nuspec': nuspec, **files}
    path = output / 'packages' / f'{name}.{version}.nupkg'
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for entry in sorted(entries):
            info = zipfile.ZipInfo(entry, (1980, 1, 1, 0, 0, 0))
            info.create_system, info.external_attr, info.compress_type = 3, 0o644 << 16, zipfile.ZIP_DEFLATED
            data = entries[entry]
            archive.writestr(info, data.encode() if isinstance(data, str) else data)
    return path


with tempfile.TemporaryDirectory(prefix='sage2-sdk-') as temporary:
    work = Path(temporary).resolve()
    # Compiler output must not mention where it was built.
    properties = [f'-p:Sage2Artifacts={work}/artifacts', '-p:Sage2Flavor=sdk', f'-p:PathMap={work}=/sage2-build%2C{ROOT}=/sage2',
                  '-p:DebugType=none', '-p:IncludeSourceRevisionInInformationalVersion=false', '-p:ContinuousIntegrationBuild=true',
                  '-p:GenerateDocumentationFile=true', '-p:NoWarn=1701%3B1702%3B1591']
    contents = {}
    for name, (_, folder, _, projects) in PACKAGES.items():
        contents[name] = {}
        for part in projects:
            project = ROOT / 'sdk/csharp' / part / f'{part}.csproj'
            run(dotnet, 'restore', project, '--locked-mode', *properties)
            run(dotnet, 'build', project, '-c', 'Release', '--no-restore', '-o', work / part, *properties)
            contents[name].update({f'{folder}/{part}.{kind}': (work / part / f'{part}.{kind}').read_bytes() for kind in ('dll', 'xml')})

    digest = hashlib.sha256()
    for name in sorted(contents):
        digest.update(package.__doc__.encode() + name.encode() + PACKAGES[name][0].encode())
        for path, data in sorted(contents[name].items()):
            digest.update(path.encode() + len(data).to_bytes(8, 'little') + data)
    base = re.search(r'project\(SAGE2 VERSION ([0-9.]+)', (ROOT / 'CMakeLists.txt').read_text()).group(1)
    version = f'{base}-dev.h{digest.hexdigest()[:16]}'

    output = work / 'sdk'
    (output / 'packages').mkdir(parents=True)
    records = []
    for name in sorted(contents):
        path = package(output, name, version, contents[name])
        records.append({'id': name, 'file': path.name, 'sha256': hashlib.sha256(path.read_bytes()).hexdigest()})

    if not args.packages_only:
        template = ROOT / 'templates/core-blank'
        # Restore the template once for real. NuGet writes the locks, new projects start with them.
        trial = work / 'trial'
        shutil.copytree(template, trial)
        for path in trial.rglob('*'):
            if path.is_file(): path.write_text(path.read_text().replace(PLACEHOLDER, version))
        shutil.copytree(output / 'packages', trial / 'Packages')
        project = trial / 'Scripts/Sage2Starter.Scripts.csproj'
        # The repository's own cache already holds the pinned compiler packages.
        env['NUGET_PACKAGES'] = str(work / 'nuget')
        cache = ROOT / '.cache/nuget/packages'
        config = work / 'offline.config'
        config.write_text('<?xml version="1.0" encoding="utf-8"?>\n<configuration><packageSources><clear/>'
                          f'<add key="sage2" value="{escape(str(trial / "Packages"))}"/><add key="cache" value="{escape(str(cache))}"/>'
                          '</packageSources></configuration>\n')
        for rid in ([], [f'-p:RuntimeIdentifier={args.rid}']):
            run(dotnet, 'restore', project, *rid, f'-p:RestoreConfigFile={config}', cwd=trial)
        shutil.copytree(template, output / 'template')
        locks = sorted((trial / 'Scripts').glob('packages*.lock.json'))
        expected = {'packages.lock.json', f'packages.{args.rid}.lock.json'}
        if {p.name for p in locks} != expected: raise SystemExit(f'Expected locks {expected}, found {locks}')
        for lock in locks:
            data = json.loads(lock.read_text())
            for framework in data['dependencies'].values():
                for record in records:
                    entry = framework.get(record['id'])
                    if entry is None: continue
                    actual = base64.b64encode(hashlib.sha512((output / 'packages' / record['file']).read_bytes()).digest()).decode()
                    if entry['contentHash'] != actual: raise SystemExit(f'{lock.name} does not lock {record["file"]}')
            shutil.copyfile(lock, output / 'template/Scripts' / lock.name)
    (output / 'sdk.json').write_text(json.dumps({'schemaVersion': 1, 'version': version, 'packages': records}, indent=2) + '\n')
    # Replaced only now, so a failed build keeps the previous SDK.
    shutil.rmtree(target, ignore_errors=True)
    shutil.copytree(output, target)
print(f'SAGE2 SDK {version}: {target}')
