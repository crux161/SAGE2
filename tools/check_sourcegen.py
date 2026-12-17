#!/usr/bin/env python3
"""Verify Roslyn SourceGen compile-time diagnostics (SAGE2001, SAGE2002, SAGE2003)."""
import argparse
import os
import subprocess
import tempfile
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--dotnet', type=Path, required=True)
parser.add_argument('--source', type=Path, required=True)
args = parser.parse_args()

env = os.environ.copy()
env.update(DOTNET_CLI_TELEMETRY_OPTOUT='1', DOTNET_SKIP_FIRST_TIME_EXPERIENCE='1', DOTNET_NOLOGO='1')

bindings = (args.source / 'sdk/csharp/Sage2.Bindings/Sage2.Bindings.csproj').resolve()
sourcegen = (args.source / 'sdk/csharp/Sage2.SourceGen/Sage2.SourceGen.csproj').resolve()

cases = [
    (
        'SAGE2001',
        """
using Sage2.Bindings;
[Sage2Script("BadNonPartial")]
public class BadNonPartial { }
""",
    ),
    (
        'SAGE2002',
        """
using Sage2.Bindings;
[Sage2Script("BadFieldType")]
public partial class BadFieldType {
    [Sage2Inspect("Label")] public string NotBlittable = "hi";
}
""",
    ),
    (
        'SAGE2003',
        """
using Sage2.Bindings;
[Sage2Script("BadRange")]
public partial class BadRange {
    [Sage2Inspect("Speed", Min = 50f, Max = 10f)] public float Speed = 20f;
}
""",
    ),
]

with tempfile.TemporaryDirectory(prefix='sage2-sourcegen-diag-') as tmp:
    root = Path(tmp)
    for diag_id, code in cases:
        proj_dir = root / diag_id
        proj_dir.mkdir()
        csproj = proj_dir / f'{diag_id}.csproj'
        csproj.write_text(f"""<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup>
    <TargetFramework>net10.0</TargetFramework>
    <AllowUnsafeBlocks>true</AllowUnsafeBlocks>
    <Nullable>enable</Nullable>
    <ImplicitUsings>enable</ImplicitUsings>
    <RestorePackagesWithLockFile>false</RestorePackagesWithLockFile>
  </PropertyGroup>
  <ItemGroup>
    <ProjectReference Include="{bindings}" />
    <ProjectReference Include="{sourcegen}" OutputItemType="Analyzer" ReferenceOutputAssembly="false" />
  </ItemGroup>
</Project>
""")
        (proj_dir / 'Case.cs').write_text(code)
        res = subprocess.run(
            [str(args.dotnet), 'build', str(csproj), '-c', 'Release', '--no-incremental'],
            cwd=args.source, env=env, capture_output=True, text=True
        )
        out = res.stdout + '\n' + res.stderr
        if res.returncode == 0 or diag_id not in out:
            raise SystemExit(f'Expected compile-time diagnostic {diag_id} to fail build:\n{out}')
        print(f'OK: Roslyn emitted compile-time diagnostic {diag_id}')

print('PASS m2.sourcegen-diagnostics: verified SAGE2001, SAGE2002, SAGE2003 compile-time diagnostics')
