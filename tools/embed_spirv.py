#!/usr/bin/env python3
"""Embed validated shader binaries as aligned uint32 arrays, without runtime I/O."""
import argparse
from pathlib import Path
import struct
p=argparse.ArgumentParser();p.add_argument('--vertex',type=Path,required=True);p.add_argument('--fragment',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--vertex-entry',default='vertex_main');p.add_argument('--fragment-entry',default='fragment_main');a=p.parse_args()
text=['// Generated from the selected shader compiler. Do not edit.','#pragma once','#include <cstdint>','namespace sage2 {']
for name,path in [('triangle_vertex',a.vertex),('triangle_fragment',a.fragment)]:
 data=path.read_bytes()
 if len(data)%4 or data[:4]!=b'\x03\x02\x23\x07':raise SystemExit('Invalid SPIR-V: '+str(path))
 words=struct.unpack('<'+'I'*(len(data)//4),data)
 text.append('inline constexpr std::uint32_t '+name+'[] = {'+', '.join(f'0x{x:08x}' for x in words)+'};')
text += [f'inline constexpr const char* triangle_vertex_entry = "{a.vertex_entry}";',f'inline constexpr const char* triangle_fragment_entry = "{a.fragment_entry}";','}']
a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_text('\n'.join(text)+'\n')
