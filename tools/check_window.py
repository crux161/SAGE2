#!/usr/bin/env python3
"""Run a real window gate, retain logs, and check GPU readbacks and lifecycle counters."""
import argparse
import json
from pathlib import Path
import subprocess
p=argparse.ArgumentParser();p.add_argument('--program',required=True);p.add_argument('--kind',choices=['sdl','qt'],required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
a.output.mkdir(parents=True,exist_ok=True)
for path in a.output.glob('*.ppm'):path.unlink()
args=[a.program]+(['--window'] if a.kind=='sdl' else [])+['--self-test','--capture-dir',str(a.output.resolve())]
r=subprocess.run(args,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=50)
(a.output/'run.log').write_text(r.stdout)
print(r.stdout)
if r.returncode:raise SystemExit(f'{a.kind} window exited {r.returncode}')
if '[Vulkan validation]' in r.stdout or 'Validation Error' in r.stdout or 'VUID-' in r.stdout:raise SystemExit('Vulkan validation output must be clean, including teardown')
paths=sorted(a.output.glob('*.ppm'))
if len(paths)!=3:raise SystemExit('Three actual GPU readbacks required')
sizes=[];readbacks=[]
for path in paths:
 with path.open('rb') as f:
  assert f.readline()==b'P6\n';w,h=map(int,f.readline().split());assert f.readline()==b'255\n';data=f.read()
 assert w>=200 and h>=150 and len(data)==w*h*3
 def pixel(x,y):return tuple(data[(y*w+x)*3:(y*w+x)*3+3])
 corner=pixel(4,4);center=pixel(w//2,h//2);top=pixel(w//2,h//4);left=pixel(w//3,h*2//3)
 # Far triangle is drawn last with 3% tint. A broken depth test makes the center dark.
 assert corner[2]>corner[0] and max(corner)<100,(path,corner)
 assert min(center)>140 and max(center)>180,(path,center)
 assert top[0]>top[1]+50 and left[2]>left[0]+30,(path,top,left)
 sizes.append((w,h));readbacks.append(dict(file=path.name,size=[w,h],center=center,corner=corner,top=top,left=left))
assert len(set(sizes))>=2,'Resize must change actual swapchain dimensions'
s=json.loads((a.output/'result.json').read_text())
assert s['frames']>=70 and s['draws']==2*s['frames'] and s['rebuilds']>=3 and s['attaches']>=2 and s['suspended']>=1
assert s['validation_errors']==s['validation_warnings']==0 and s['entities']==2 and s['assets']==5
(a.output/'pixels.json').write_text(json.dumps(readbacks,indent=2)+'\n')
print(f'PASS {a.kind}: live presentation, GPU clear/gradient/Reverse-Z, resize, suspend, surface replacement and teardown')
