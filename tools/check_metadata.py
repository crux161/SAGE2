#!/usr/bin/env python3
"""LAB.2 exit check, with the real compiler: scripts name assets and scenes by constants, and a renamed
asset or scene is a compile error at each use. Also: the metadata file is stable, committed, and refreshed
by every build, and each of SAGE2004 to SAGE2006 stops a build.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
for name in ('cli', 'sdk', 'dotnet-root', 'cache'):
    parser.add_argument('--' + name, type=Path, required=True)
args = parser.parse_args()
dotnet = args.dotnet_root / ('dotnet.exe' if os.name == 'nt' else 'dotnet')

GLTF = {
    'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': [0]}],
    'nodes': [{'children': [1]}, {'mesh': 1}],
    'materials': [{'name': 'Bark'}, {'name': 'Leaf'}],
    # The first mesh is not in the scene, so the engine never makes it.
    'meshes': [{'name': 'Unused', 'primitives': [{}]}, {'name': 'Crown', 'primitives': [{}, {}]}],
}
USES = '''using Sage2.Bindings;
namespace Orbit;

public static class Uses
{
    public static ulong First => Sage2Assets.Tree_Mesh_Crown_1;
    public static readonly ulong Second = Sage2Assets.Tree_Mesh_Crown_1 + Sage2Assets.Tree_Material_Bark;
    public const string Level = Sage2Scenes.Main;
    public static bool Jumps(uint buttons) => (buttons & Sage2Inputs.Jump) != 0 && Sage2Biomes.Coast == 0;
}

[Sage2Script("Planter")]
public sealed unsafe partial class Planter
{
    [Sage2AssetRef("Tree/Mesh/Crown/2")] public ulong Crown;
    [Sage2SceneRef("Main")] public string Next = "";
}
'''

with tempfile.TemporaryDirectory(prefix='sage2-metadata-') as temporary:
    work = Path(temporary).resolve()
    project = work / 'Orbit'
    config = work / 'offline.config'
    config.write_text(f'''<?xml version="1.0" encoding="utf-8"?>
<configuration><packageSources><clear/><add key="sage2" value="{project / 'Packages'}"/>
<add key="microsoft" value="{args.cache.resolve()}"/></packageSources></configuration>
''')
    env = {**os.environ, 'NUGET_PACKAGES': str(work / 'nuget'), 'DOTNET_CLI_TELEMETRY_OPTOUT': '1', 'DOTNET_NOLOGO': '1',
           'DOTNET_SKIP_FIRST_TIME_EXPERIENCE': '1', 'MSBUILDDISABLENODEREUSE': '1'}

    def run(*command, fails=False):
        result = subprocess.run([str(c) for c in command], env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=170)
        if (result.returncode != 0) != fails:
            raise SystemExit(f'{result.stdout}\n{"Unexpected success" if fails else "Failed"}: {" ".join(map(str, command))}')
        return result.stdout

    def build(fails=False):
        return run(args.cli, 'build', project, '--dotnet', dotnet, '--nuget-config', config, fails=fails)

    def errors(output):
        """Every error once, as (file, line, number)."""
        return sorted(set(re.findall(r'(\w+\.cs)\((\d+),\d+\): error (\w+)', output)))

    run(args.cli, 'new', project, '--name', 'Orbit', '--sdk', args.sdk)
    metadata = project / '.sage2/project.meta.json'
    assert [s['id'] for s in json.loads(metadata.read_text())['scenes']] == ['Main']
    tree = project / 'Assets/Tree'
    tree.mkdir(parents=True)
    (tree / 'scene.gltf').write_text(json.dumps(GLTF))
    (tree / 'scene.sage_meta.json').write_text('{}')
    assert 'out of date' in run(args.cli, 'check', project)
    assert 'Updated' in run(args.cli, 'meta', project)
    first, stamp = metadata.read_bytes(), metadata.stat().st_mtime_ns
    assert 'Unchanged' in run(args.cli, 'meta', project) and metadata.stat().st_mtime_ns == stamp
    assert 'out of date' not in run(args.cli, 'check', project)
    assert [a['id'] for a in json.loads(first)['assets']] == ['Tree/Material/Bark', 'Tree/Material/Leaf', 'Tree/Mesh/Crown/1', 'Tree/Mesh/Crown/2']

    uses = project / 'Scripts/Uses.cs'
    uses.write_text(USES)
    built = Path(re.search(r'^Built (.+)$', build(), re.M).group(1))
    assert metadata.read_bytes() == first
    # Constants are compiled in: the numbers and the path are in the library itself.
    library = built.read_bytes()
    crown = int(next(a['guid'] for a in json.loads(first)['assets'] if a['id'] == 'Tree/Mesh/Crown/2'), 16)
    assert crown.to_bytes(8, 'little') in library and 'Scenes/Main.sage2scene'.encode('utf-16-le') in library
    print('Constants and references compile; the metadata is stable')

    if shutil.which('git'):
        run('git', 'init', '-q', project)
        run('git', '-C', project, 'add', '-A')
        listed = run('git', '-C', project, 'ls-files').splitlines()
        assert [f for f in listed if f.startswith('.sage2')] == ['.sage2/project.meta.json'], listed
        print('Git keeps the metadata and nothing else of .sage2')

    # Renaming needs no other step: the build itself refreshes the metadata.
    tree.rename(project / 'Assets/Oak')
    renamed = build(fails=True)
    assert errors(renamed) == [('Uses.cs', '15', 'SAGE2004'), ('Uses.cs', '6', 'CS0117'), ('Uses.cs', '7', 'CS0117')], renamed
    assert len(set(re.findall(r'Uses\.cs\((7,\d+)\): error', renamed))) == 2, renamed
    assert "Did you mean 'Oak/Mesh/Crown/2'?" in renamed, renamed
    (project / 'Assets/Oak').rename(tree)
    build()
    assert metadata.read_bytes() == first, 'the old name gives the old GUIDs'
    print('A renamed asset is an error at each of its 4 uses; undoing it restores every GUID')

    (project / 'Scenes/Main.sage2scene').rename(project / 'Scenes/Start.sage2scene')
    manifest = project / 'sage2.project.json'
    manifest.write_text(manifest.read_text().replace('Scenes/Main', 'Scenes/Start'))
    renamed = build(fails=True)
    # The C# compiler reports a wrong 'const' declaration before it looks at anything else.
    assert errors(renamed) == [('Uses.cs', '8', 'CS0117')], renamed
    uses.write_text(USES.replace('Sage2Scenes.Main', 'Sage2Scenes.Start'))
    renamed = build(fails=True)
    assert errors(renamed) == [('Uses.cs', '16', 'SAGE2004')], renamed
    uses.write_text(uses.read_text().replace('Ref("Main")', 'Ref("Start")'))
    build()
    print('So is a renamed scene')

    bad = project / 'Scripts/Bad.cs'
    bad.write_text('''using Sage2.Bindings;
namespace Orbit;

[Sage2Script("Bad")]
public sealed unsafe partial class Bad
{
    public static object? Make(Type type) => type.GetProperty("Name");
    public void FixedUpdate() => Console.ReadKey();
}
''')
    output = build(fails=True)
    assert ('Bad.cs', '7', 'SAGE2005') in errors(output) and ('Bad.cs', '8', 'SAGE2006') in errors(output), output
    bad.unlink()
    (tree / 'scene.gltf').write_text('{ damaged')
    output = build(fails=True)
    assert 'Assets/Tree/scene.gltf is not valid JSON' in output and ('Uses.cs', '15', 'SAGE2004') in errors(output), output
    print('SAGE2005, SAGE2006 and a damaged asset stop the build')
print('PASS lab.metadata')
