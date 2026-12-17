#!/usr/bin/env python3
"""Compare actual native C11 and managed sizeof/alignment/field offset values."""
import argparse
import subprocess
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--native', required=True)
parser.add_argument('--dotnet', required=True)
parser.add_argument('--managed', required=True)
parser.add_argument('--aot', required=True)
args = parser.parse_args()

def measure(command):
    output = subprocess.check_output(command, text=True)
    result = {}
    for line in output.splitlines():
        key, value = line.split('\t')
        if key in result: raise SystemExit('Duplicate ABI key: ' + key)
        result[key] = int(value)
    return result

native = measure([args.native])
managed = measure([args.dotnet, args.managed])
aot = measure([args.aot])
if not native or native != managed or native != aot:
    for key in sorted(native.keys() | managed.keys()):
        if native.get(key) != managed.get(key) or native.get(key) != aot.get(key):
            print(f'{key}: native={native.get(key)}, CoreCLR={managed.get(key)}, NativeAOT={aot.get(key)}')
    raise SystemExit('Native/managed ABI mismatch')
print(f'PASS C11/CoreCLR/Native AOT ABI parity: {len(native)} measured sizes/alignments/field offsets/constants; '
      f'{sum(k.startswith("size.") for k in native)} POD records including both API tables and host extension')
