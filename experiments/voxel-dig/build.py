#!/usr/bin/env python3
"""Fetch the pinned Svet source, build the voxel_dig library, and run the trial's steps 1 to 3. Needs cargo, clang, cmake and ninja.

Nothing else in SAGE2 runs this. Everything it writes goes to .cache/svet and build/voxel-dig."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SOURCE = ROOT / '.cache/svet'
BUILD = ROOT / 'build/voxel-dig'
MAC = platform.system() == 'Darwin'

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--archive', type=Path, help='use this downloaded archive; it must still match the pin')
parser.add_argument('--cc', default=os.environ.get('CC', 'clang'))
parser.add_argument('--deep', action='store_true',
                    help='also run the Rust code (needs a nightly toolchain) and the mesh and collision test under '
                         'AddressSanitizer, and on an Apple silicon Mac replay the digs as x86-64 code')
parser.add_argument('--measure', action='store_true', help='step 4, after everything else: speed and memory, about a minute')
args = parser.parse_args()


def run(name, command, **options):
    done = subprocess.run([str(c) for c in command], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **options)
    if done.returncode:
        raise SystemExit(f'{name} failed ({done.returncode}):\n{done.stdout}')
    return done.stdout


def fetch():
    pin = json.loads((HERE / 'pin.json').read_text())
    stamp = SOURCE / '.sage2-pin'
    if stamp.is_file():
        if stamp.read_text() != pin['commit']:
            raise SystemExit(f'{SOURCE} holds another version; remove it and run again')
        return
    if SOURCE.exists() and any(SOURCE.iterdir()):
        raise SystemExit(f'Refusing to replace a nonempty directory: {SOURCE}')
    SOURCE.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='svet-', dir=SOURCE.parent) as temp:
        archive = args.archive
        if archive is None:
            archive = Path(temp) / 'svet.tar.gz'
            url = f'https://codeload.github.com/{pin["repository"]}/tar.gz/{pin["commit"]}'
            print(f'Downloading {url} ({pin["archive_bytes"] / 1e6:.0f} MB)')
            with urllib.request.urlopen(url, timeout=120) as response, archive.open('wb') as output:
                shutil.copyfileobj(response, output)
        if hashlib.sha256(archive.read_bytes()).hexdigest() != pin['archive_sha256']:
            raise SystemExit(f'{archive} does not match the pinned hash')
        staged = Path(temp) / 'source'
        with tarfile.open(archive) as tar:
            tar.extractall(staged, filter='data')
        (tree,) = staged.iterdir()
        (tree / '.sage2-pin').write_text(pin['commit'])
        if SOURCE.exists():
            SOURCE.rmdir()
        tree.rename(SOURCE)


def replays(library, name='repeat', flags=()):
    # Step 2: one log of 10,000 digs, replayed twice in each of two processes.
    program, log = BUILD / name, BUILD / f'{name}.log'
    run(f'compile {name}', [args.cc, '-std=c11', '-Wall', '-Wextra', '-Wpedantic', '-Werror', '-O2', *flags, f'-I{HERE / "include"}',
                            HERE / 'tests/repeat_test.c', library, f'-Wl,-rpath,{library.parent}', '-o', program])
    run(name, [program, 'write', log])
    first, second = (run(name, [program, 'replay', log]) for _ in range(2))
    if first != second:
        raise SystemExit(f'Two processes replayed the same digs differently:\n{first}{second}')
    return f'{name}: {first.strip()}'


def x86_64():
    built = cargo('x86_64', (), [f'-Clink-arg=-Wl,-install_name,@rpath/{name}'], triple='x86_64-apple-darwin')
    return replays(built / name, 'repeat-x86-64', ['-arch', 'x86_64'])


def wire_size():
    env = dict(os.environ, CARGO_TARGET_DIR=str(BUILD / 'wire'))
    out = run('wire size', ['cargo', 'test', '--release', '--offline', '--locked', '--test', 'wire', '--', '--nocapture'], cwd=HERE, env=env)
    return next(line for line in out.splitlines() if 'bytes per dig' in line)


def scene(library, folder, sanitize=False):
    # Step 3: the chunks as SAGE2 triangles and Jolt colliders, with the engine's own sources.
    build = BUILD / folder
    run(f'configure {folder}', ['cmake', '-S', HERE / 'scene', '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', f'-DCMAKE_C_COMPILER={args.cc}',
                                f'-DCMAKE_CXX_COMPILER={args.cc.replace("gcc", "g++") if "gcc" in args.cc else args.cc + "++"}',
                                f'-DVOXEL_DIG_LIBRARY={library}', f'-DDIG_SANITIZE={"ON" if sanitize else "OFF"}'])
    run(f'build {folder}', ['cmake', '--build', build])
    return f'{folder}:\n' + run(folder, [build / 'show_test', build / 'block.tri']).rstrip()


def cargo(target, features=(), flags=(), toolchain=(), triple=None):
    # Run outside Svet's folder, so its own toolchain pin and cargo settings do not apply.
    env = dict(os.environ, CARGO_TARGET_DIR=str(BUILD / target), RUSTFLAGS=' '.join(flags))
    command = ['cargo', *toolchain, 'build', '--release', '--offline', '--locked']
    if features:
        command += ['--features', ','.join(features)]
    if triple:
        command += ['--target', triple]
    run(f'cargo build ({target})', command, cwd=HERE, env=env)
    return BUILD / target / (triple or '') / 'release'


def c_test(name, library, flags=(), env=()):
    program = BUILD / name
    run(f'compile {name}', [args.cc, '-std=c11', '-Wall', '-Wextra', '-Wpedantic', '-Werror', '-DVX_TEST_PANIC', '-g', '-O1', *flags,
                            f'-I{HERE / "include"}', HERE / 'tests/voxel_dig_test.c', library,
                            f'-Wl,-rpath,{library.parent}', '-pthread', *([] if MAC else ['-ldl', '-lm']), '-o', program])
    out = run(name, [program], env=dict(os.environ, **dict(env)))
    return f'{name}: {out.strip().splitlines()[-1]}', out


def exports(library):
    if MAC:
        lines = run('dyld_info', ['xcrun', 'dyld_info', '-exports', library]).splitlines()
        found = {line.split()[1].removeprefix('_') for line in lines if line.strip().startswith('0x')}
    else:
        found = {line.split()[-1] for line in run('nm', ['nm', '-D', '--defined-only', library]).splitlines()}
    header = (HERE / 'include/voxel_dig.h').read_text()
    if not found or any(f'{name}(' not in header for name in found):
        raise SystemExit(f'{library} does not export what the header declares: {sorted(found)}')
    return f'exports: {len(found)} functions, all in the header'


def leaks():
    # AddressSanitizer finds no leaks on every Mac, so ask the system's own tool.
    run('leaks', ['leaks', '--atExit', '--', BUILD / 'plain'])
    return 'leaks: none'


def header_as_cpp():
    run('header as C++', [args.cc, '-x', 'c++', '-std=c++20', '-Wall', '-Wextra', '-Wpedantic', '-Werror', '-fsyntax-only',
                          HERE / 'include/voxel_dig.h', *(['-Wno-pragma-once-outside-header'] if 'clang' in args.cc else [])])
    return 'header compiles as C++'


def rust_asan():
    host = next(line.split()[1] for line in run('rustc', ['rustc', '+nightly', '-vV']).splitlines() if line.startswith('host:'))
    built = cargo('asan', ['test-panic'], ['-Zsanitizer=address'], ['+nightly'], host)
    return c_test('rust-asan', built / 'libvoxel_dig.a', ['-fsanitize=address'])[0]


fetch()
name = 'libvoxel_dig.dylib' if MAC else 'libvoxel_dig.so'
install_name = [f'-Clink-arg=-Wl,-install_name,@rpath/{name}'] if MAC else []
with ThreadPoolExecutor() as pool:
    # The library to use has no test hook; the tested one differs only by that hook.
    shipped = pool.submit(cargo, 'ship', (), install_name)
    tested = pool.submit(cargo, 'test', ['test-panic'], install_name)
    shipped, tested = shipped.result() / name, tested.result() / name
    jobs = [pool.submit(exports, shipped), pool.submit(header_as_cpp),
            pool.submit(lambda: c_test('sanitized', tested, ['-fsanitize=address,undefined', '-fno-sanitize-recover=all'])[0]),
            pool.submit(lambda: c_test('plain', tested)), pool.submit(replays, shipped), pool.submit(wire_size)]
    if args.deep:
        jobs.append(pool.submit(rust_asan))
        if MAC and platform.machine() == 'arm64':
            jobs.append(pool.submit(x86_64))
    for job in jobs:
        result = job.result()
        print(result if isinstance(result, str) else result[1] + result[0])
if MAC:
    print(leaks())
# Each of these compiles Jolt on every core, so one after the other.
print(scene(shipped, 'scene'))
if args.deep:
    print(scene(shipped, 'scene-asan', sanitize=True))
print(run('make_glb', [sys.executable, HERE / 'scene/make_glb.py', BUILD / 'scene/block.tri', BUILD / 'block.glb']).rstrip())
print(f'OK {shipped.relative_to(ROOT)} ({shipped.stat().st_size / 1024:.0f} KB)')
if args.measure:
    sys.stdout.flush()
    sys.exit(subprocess.run([str(BUILD / 'scene/measure')]).returncode)  # alone, or the times mean nothing
