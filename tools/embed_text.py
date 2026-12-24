#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Write a text file as a constexpr byte array, so that its default travels inside the engine."""
import argparse
from pathlib import Path

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('source', type=Path)
p.add_argument('header', type=Path)
p.add_argument('--name', required=True)
a = p.parse_args()
data = a.source.read_bytes().replace(b'\r\n', b'\n')
lines = [', '.join(map(str, data[i:i + 32])) for i in range(0, len(data), 32)]
a.header.parent.mkdir(parents=True, exist_ok=True)
a.header.write_text(f'// Generated from {a.source.name}. Do not edit.\n#pragma once\nnamespace sage2::world {{\n'
                    f'inline constexpr unsigned char {a.name}[] = {{\n' + ',\n'.join(lines) + '};\n}\n')
