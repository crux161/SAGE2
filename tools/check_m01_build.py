#!/usr/bin/env python3
"""Inspect actual compiler commands, binary imports and C entry-point exports."""
import argparse
import json
from pathlib import Path
import platform
import re
import shutil
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build', type=Path, required=True)
parser.add_argument('--library', type=Path, required=True)
args = parser.parse_args()
commands = json.loads((args.build / 'compile_commands.json').read_text())
engine_commands = 0
consumer_commands = 0
for entry in commands:
    command = entry.get('command', ' '.join(entry.get('arguments', [])))
    engine = 'sage2_engine.dir' in command
    msvc = bool(re.search(r'[/\-]std:c', command)) or 'cl.exe' in command.lower()
    restrictions = ['-fno-exceptions', '-fno-rtti', '/EHs-c-', '/GR-', '_HAS_EXCEPTIONS=0']
    if engine:
        engine_commands += 1
        required = ['/EHs-c-', '/GR-', '_HAS_EXCEPTIONS=0'] if msvc else ['-fno-exceptions', '-fno-rtti']
        for flag in required:
            if flag not in command:
                raise SystemExit(f'Missing engine-private flag {flag}: {command}')
        standards = ['/std:c++latest', '/std:c++23'] if msvc else ['-std=c++23', '-std=c++2b']
        if not any(standard in command for standard in standards):
            raise SystemExit(f'Missing C++23 standard: {command}')
    else:
        consumer_commands += 1
        for flag in restrictions:
            if flag in command:
                raise SystemExit(f'Engine restriction leaked to another target: {command}')
    if entry['file'].endswith('abi_c_test.c'):
        if msvc and '/std:c11' not in command:
            raise SystemExit('Public consumer is not compiled as C11')
        if not msvc and ('-std=c11' not in command or '-pedantic-errors' not in command):
            raise SystemExit('Public consumer is not compiled as strict C11')
if not engine_commands or not consumer_commands:
    raise SystemExit('Expected engine and independent consumer compiler commands')

system = platform.system()
if system == 'Darwin':
    imports = subprocess.check_output(['otool', '-L', str(args.library)], text=True)
    # Mach-O's ordinary symbol table also contains private externals. Inspect
    # the actual dyld export trie rather than mistaking those for public ABI.
    exports = subprocess.check_output(['xcrun', 'dyld_info', '-exports', str(args.library)], text=True)
    undefined = subprocess.check_output(['/usr/bin/nm', '-u', str(args.library)], text=True)
elif system == 'Linux':
    imports = subprocess.check_output(['ldd', str(args.library)], text=True)
    exports = subprocess.check_output(['nm', '-D', '--defined-only', str(args.library)], text=True)
    undefined = subprocess.check_output(['nm', '-D', '--undefined-only', str(args.library)], text=True)
elif system == 'Windows' and shutil.which('dumpbin'):
    imports = subprocess.check_output(['dumpbin', '/dependents', str(args.library)], text=True)
    exports = subprocess.check_output(['dumpbin', '/exports', str(args.library)], text=True)
    undefined = ''
else:
    raise SystemExit('Binary policy audit requires otool/nm, ldd/nm, or Windows dumpbin')
if re.search(r'Qt[56]|sqlite', imports, re.IGNORECASE):
    raise SystemExit('Engine links forbidden Qt/SQLite dependency:\n' + imports)
for name in ['sage2_get_engine_api', 'sage2_validate_game_api', 'sage2_get_telemetry_api', 'sage2_get_visbuf_api', 'sage2_get_lighting_api', 'sage2_get_world_api', 'sage2_get_fields_api', 'sage2_get_fx_api']:
    if not re.search(r'\b_?' + name + r'\b', exports):
        raise SystemExit('Missing unmangled C export: ' + name)
if re.search(r'__cxa_throw|__dynamic_cast', undefined):
    raise SystemExit('Engine imports exception/RTTI machinery:\n' + undefined)
if re.search(r'\b_?__?Z|\?[A-Za-z_].*@@', exports):
    raise SystemExit('C++ implementation symbols leaked into dynamic exports:\n' + exports)
print(f'OK: {engine_commands} engine commands have private restrictions; '
      f'{consumer_commands} consumer commands retain independent flags')
print('OK: strict C11 consumer, unmangled C exports, no Qt/SQLite linkage or exception/RTTI imports')
print(imports.strip())
