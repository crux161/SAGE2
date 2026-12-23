#!/usr/bin/env python3
"""Validate every module the ReShade FX compiler test emitted against Vulkan 1.3."""
import argparse
import subprocess
from pathlib import Path
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--spirv-val', required=True)
parser.add_argument('--dir', required=True, type=Path)
args = parser.parse_args()
modules = sorted(args.dir.glob('*.spv'))
if len(modules) < 20:
    raise SystemExit(f'expected the compiler test to emit at least 20 modules, found {len(modules)}')
failed = 0
for module in modules:
    run = subprocess.run([args.spirv_val, '--target-env', 'vulkan1.3', str(module)], capture_output=True, text=True)
    if run.returncode:
        failed += 1
        print(f'{module.name}: {(run.stderr or run.stdout).strip()}')
if failed:
    raise SystemExit(f'{failed} of {len(modules)} modules are invalid')
print(f'PASS {len(modules)} SPIR-V modules valid for Vulkan 1.3')
