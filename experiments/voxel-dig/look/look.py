#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Trial step 5: draw dug voxel ground beside SAGE2's own terrain, in SAGE2's own renderer (macOS).

Makes a private copy of the engine in build/voxel-dig/look, adds engine.patch to the copy, and lets its player
photograph each version of one patch of the streamed world. The repository's engine is not touched.
Run ../build.py first. Needs what a graphics build of SAGE2 needs, and ImageMagick for the comparison pictures."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
WORK = ROOT / 'build/voxel-dig/look'
SRC, BUILD, SHOTS = WORK / 'src', WORK / 'build', WORK / 'shots'
LIBRARY = ROOT / 'build/voxel-dig/ship/release/libvoxel_dig.dylib'
WORLD = WORK / 'world.sage2world'
ICD = ROOT / '.cache/vulkan/MoltenVK/MoltenVK/dynamic/dylib/macOS/MoltenVK_icd.json'
COPIED = ('engine', 'shaders')  # the rest is linked
FONT = next((ROOT / 'vendor').rglob('Inter*.ttf'), None)


def run(command, **options):
    done = subprocess.run([str(c) for c in command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace', **options)
    if done.returncode:
        sys.exit(f'{command[0]} failed ({done.returncode}):\n{done.stdout[-3000:]}')
    return done.stdout


def private_engine():
    SRC.mkdir(parents=True, exist_ok=True)
    for item in ROOT.iterdir():
        if item.name not in (*COPIED, '.git', 'build') and not (SRC / item.name).exists():
            (SRC / item.name).symlink_to(item)
    with tempfile.TemporaryDirectory() as temporary:
        fresh = Path(temporary)
        for name in COPIED:
            shutil.copytree(ROOT / name, fresh / name)
        run(['patch', '-p1', '-i', HERE / 'engine.patch'], cwd=fresh)
        for file in fresh.rglob('*'):  # write only what differs, so that little is compiled again
            target = SRC / file.relative_to(fresh)
            if file.is_file() and file.suffix != '.orig' and not (target.exists() and target.read_bytes() == file.read_bytes()):
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(file, target)
    run(['cmake', '-S', SRC, '-B', BUILD, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=RelWithDebInfo', '-DSAGE2_BUILD_GRAPHICS=ON', '-DSAGE2_BUILD_SCRIPTING=OFF',
         '-DSAGE2_BUILD_EDITOR=OFF', '-DBUILD_TESTING=OFF', f'-DDIG_ROOT={HERE.parent}', f'-DVOXEL_DIG_LIBRARY={LIBRARY}'])
    run(['cmake', '--build', BUILD, '--target', 'sage2_player'])


def photograph(name, kind, cm=10, views='views.txt', **more):
    out = SHOTS / name
    out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, MVK_CONFIG_LOG_LEVEL='1', SAGE2_PRESENT_IMMEDIATE='1', VK_DRIVER_FILES=str(ICD), VK_ICD_FILENAMES=str(ICD), DIG_LOOK=kind, DIG_CM=str(cm), **more)
    log = run([BUILD / 'runtime/player/sage2_player.app/Contents/MacOS/sage2_player', '--world-shots', HERE / views, '--capture-dir', out, '--world-file', WORLD], env=env, timeout=150)
    lines = [line[4:] for line in log.splitlines() if line.startswith('DIG ')]
    if not lines or re.search(r'errors=[1-9]', log):
        sys.exit(f'{name}: the patch was not drawn cleanly:\n{log[-2000:]}')
    return name, lines


def picture(name, *panels):
    command = ['magick', 'montage']
    for label, shot in panels:
        command += ['-label', label, SHOTS / f'{shot}.ppm']
    run([*command, '-tile', '2x', '-geometry', '960x540+4+4', '-font', FONT, '-pointsize', '22', '-quality', '86', SHOTS / f'{name}.jpg'])


if not LIBRARY.exists():
    sys.exit('Run experiments/voxel-dig/build.py first')
private_engine()
check = {'DIG_CHECK': '1'}
results = [photograph('ground', 'ground', **check)]  # alone, because the first run may have to cook the world
with ThreadPoolExecutor(4) as pool:  # stills do not depend on speed, so four at a time
    jobs = [pool.submit(photograph, *a, **k) for a, k in (
        (('crater', 'crater'), check), (('cubes', 'cubes'), check), (('split', 'split'), check), (('smooth', 'smooth'), check),
        (('hybrid', 'hybrid'), check), (('density', 'density'), check), (('cubes5', 'cubes', 5), check), (('hybrid5', 'hybrid', 5), check),
        (('extra', 'hybrid', 10, 'extra.txt'), {}), (('grass', 'hybrid'), {'DIG_GRASS': '1'}))]
    results += [job.result() for job in jobs]
bad = []
for name, lines in results:
    print(f'{name}: ' + '\n'.join(lines))
    text = '\n'.join(lines)
    if any(int(n) for n in re.findall(r'; (\d+) of 200 rays', text)):
        bad.append(f'{name}: a gap away from the edge of the patch')
    if name.startswith('hybrid') and float(re.search(r'undug ground: off by ([\d.]+)', text)[1]) > 5:
        bad.append(f'{name}: the undug ground moved')
picture('pit', ('What a height map can do', 'crater/pit'), ('10 cm cubes', 'cubes/pit'), ('10 cm voxels, smoothed', 'hybrid/pit'), ('Reference: exact distances', 'density/pit'))
picture('edge', ('SAGE2 terrain', 'ground/edge'), ('10 cm cubes from the diagonal line on', 'cubes/edge'), ('Smoothed, whole patch', 'smooth/edge'), ('Smoothed, only where dug', 'hybrid/edge'))
picture('small', ('5 cm cubes', 'cubes5/small'), ('10 cm smoothed', 'hybrid/small'), ('5 cm smoothed', 'hybrid5/small'), ('Reference: exact distances', 'density/small'))
picture('light', ('Ray tracing off', 'hybrid/pit'), ('Ray tracing on', 'extra/pit_rt'), ('With the grass left standing', 'grass/pit'), ('From 45 m', 'extra/far45'))
print('Pictures in', SHOTS)
if bad:
    sys.exit('FAIL ' + '; '.join(bad))
print('PASS look')
