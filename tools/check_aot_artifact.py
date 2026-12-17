#!/usr/bin/env python3
"""Verify the published game has a native export and no CoreCLR/hostfxr link."""
import platform
import re
import subprocess
import sys
path = sys.argv[1]
if platform.system() == 'Darwin':
    exports = subprocess.check_output(['xcrun', 'dyld_info', '-exports', path], text=True)
    dependencies = subprocess.check_output(['otool', '-L', path], text=True)
elif platform.system() == 'Linux':
    exports = subprocess.check_output(['nm', '-D', '--defined-only', path], text=True)
    dependencies = subprocess.check_output(['ldd', path], text=True)
else:
    exports = subprocess.check_output(['dumpbin', '/exports', path], text=True)
    dependencies = subprocess.check_output(['dumpbin', '/dependents', path], text=True)
if not re.search(r'\b_?sage2_game_get_api\b', exports):
    raise SystemExit('Missing Native AOT C entry point')
if re.search(r'coreclr|hostfxr|hostpolicy|Qt[56]|sqlite', dependencies, re.I):
    raise SystemExit('Shipping game imports a forbidden runtime: ' + dependencies)
print('PASS Native AOT C export; no CoreCLR/hostfxr/Qt/SQLite link dependency')
print(dependencies)
