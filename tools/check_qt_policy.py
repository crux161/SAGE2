#!/usr/bin/env python3
"""Audit actual shared Qt imports, public ABI boundary and static-Qt rejection."""
import argparse
import json
from pathlib import Path
import platform
import re
import subprocess
import tempfile
p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--build',type=Path,required=True);p.add_argument('--program',type=Path,required=True);a=p.parse_args()
commands=json.loads((a.build/'compile_commands.json').read_text())
editor=[x for x in commands if any(name in x.get('command','') for name in ('sagelab.dir','sagelab_import.dir'))]
assert editor,'Missing editor compilation'
sources=''
for x in editor:
 c=x['command']
 assert '-fno-exceptions' not in c and '-fno-rtti' not in c
 assert '/engine/src' not in c and '/vendor/entt' not in c and '/vendor/unordered_dense' not in c
 text=Path(x['file']).read_text()
 assert not re.search(r'#include\s*[<"][^\n]*(?:engine/src|renderer\.hpp|scene\.hpp|assets\.hpp)',text)
 assert 'winId(' not in text
 sources+=text
# The editor spans several translation units; the surface must come from Qt.
assert 'QVulkanInstance::surfaceForWindow' in sources
if platform.system()=='Darwin':
 imports=subprocess.check_output(['otool','-L',str(a.program)],text=True)
 symbols=subprocess.check_output(['nm','-u',str(a.program)],text=True)
 modules=set(re.findall(r'/(Qt[A-Za-z0-9]+)\.framework/',imports))
 assert modules=={'QtCore','QtGui','QtWidgets'},modules
 assert '_sage2_get_engine_api' in symbols and '_sage2_get_graphics_api' in symbols
 assert '_sage2_get_scene_api' in symbols
 assert not re.search(r'__ZN\d*sage2',symbols),'Editor imports private engine C++ symbols'
 assert not re.search(r'_(?:Py_|PyImport|Py_Initialize)',symbols),'Editor imports Python runtime symbols'
elif platform.system()=='Linux':
 imports=subprocess.check_output(['ldd',str(a.program)],text=True)
 modules=set(re.findall(r'libQt6([A-Za-z0-9]+)\.so',imports))
 assert {'Core','Gui','Widgets'}<=modules and modules<={'Core','Gui','Widgets','DBus'},modules
else:
 imports=subprocess.check_output(['dumpbin','/dependents',str(a.program)],text=True)
 modules=set(re.findall(r'Qt6([A-Za-z0-9]+)\.dll',imports));assert modules=={'Core','Gui','Widgets'},modules
assert not re.search(r'(?i)(?:Blender|libpython|Python\.framework|bpy\.)',imports),'Blender/Python linked into editor'
assert not re.search(r'(?i)qscintilla|QsciScintilla', imports), 'QScintilla linked into editor'
if platform.system() == 'Darwin':
 assert not re.search(r'(?i)qscintilla|QsciScintilla', symbols), 'QScintilla imports in editor'
# Test the same production CMake guard against static, interface and shared mock targets.
with tempfile.TemporaryDirectory(prefix='sage2-qt-policy-') as directory:
 root=Path(directory)
 for kind in ['STATIC','INTERFACE','SHARED']:
  src=root/kind;src.mkdir();(src/'dummy.c').write_text('int qt_mock;\n')
  declaration='add_library(widgets INTERFACE)' if kind=='INTERFACE' else f'add_library(widgets {kind} dummy.c)'
  (src/'CMakeLists.txt').write_text(f'cmake_minimum_required(VERSION 3.25)\nproject(QtPolicy C)\n{declaration}\nadd_library(Qt6::Widgets ALIAS widgets)\ninclude("{a.source.resolve()}/cmake/Sage2QtPolicy.cmake")\nsage2_require_shared_qt()\n')
  r=subprocess.run(['cmake','-S',str(src),'-B',str(src/'build')],capture_output=True,text=True)
  assert (r.returncode==0)==(kind=='SHARED'),r.stdout+r.stderr
  if kind!='SHARED':assert 'requires shared Qt6::Widgets' in r.stderr
 fixture = root/'planted-qscintilla'
 (fixture/'include/Qsci').mkdir(parents=True)
 (fixture/'include/Qsci/qsciscintilla.h').write_text('// planted QScintilla header\n')
 (fixture/'CMakeLists.txt').write_text(
     f'cmake_minimum_required(VERSION 3.25)\nproject(QtPolicy NONE)\n'
     f'include("{a.source.resolve()}/cmake/Sage2QtPolicy.cmake")\n'
     f'sage2_reject_qscintilla("${{CMAKE_CURRENT_SOURCE_DIR}}/include")\n')
 result = subprocess.run(['cmake', '-S', str(fixture), '-B', str(fixture/'build')], capture_output=True, text=True)
 assert result.returncode != 0 and 'refuses QScintilla' in result.stderr, result.stdout + result.stderr
print('PASS actual shared Qt Core/Gui/Widgets linkage, public C11 engine imports and static/interface Qt rejection')
print(imports)
