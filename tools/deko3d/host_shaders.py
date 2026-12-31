#!/usr/bin/env python3
"""The deko3d build's own GLSL shaders (UnleashedRecomp/gpu/shader/deko3d/*.glsl) compiled with uam into headers beside them.

A shader's stage is the end of its name (_vs, _ps, _cs). A line //#include "name.glsli" takes that file's text (uam has no
includes). The header holds g_<name>: "BDK3", the stage, the sizes, the GLSL, the DKSH (as tools/deko3d/app_shaders.py's).

    python tools/deko3d/host_shaders.py --uam <uam.exe> [--order] [--hand-out] [--share] [--check] [names ...]

--order, --hand-out and --share are uam's patches 44 to 46 (thirdparty/uam/PATCHES.md), off until the console has timed them;
"--order=post_glow_dof_sky_ps,mako_ps" is for those shaders only, and a shader with the line "// uam: order hand-out share" has always
those that it names. A header's second line says what it was made from: the text's hash, the
compiler's, and its flags. --check compiles nothing: it lists the headers that this command would make otherwise, and fails if there is one.
"""
import argparse
import hashlib
import os
import re
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

FOLDER = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'UnleashedRecomp', 'gpu', 'shader', 'deko3d')
PATCHES = {'order': 16777216, 'hand_out': 33554432, 'share': 67108864 | 134217728}
STAGES = {'vs': (0, 'vert'), 'ps': (4, 'frag'), 'cs': (5, 'comp')}


def text_of(name):
    with open(os.path.join(FOLDER, name + '.glsl'), encoding='utf-8') as f:
        text = f.read()

    def include(m):
        with open(os.path.join(FOLDER, m.group(1)), encoding='utf-8') as f:
            return f.read().rstrip('\n')
    text = re.sub(r'^//#include "([\w.]+)"$', include, text, flags=re.M)
    if re.search(r'^\s*(//)?\s*#include\b', text, flags=re.M):
        sys.exit(f'{name}: an #include is left')
    return text


def flags_of(name, a):
    """The two words of uam's flags for a shader ('' where the environment has none); the order is a pixel shader's only."""
    more = 0
    own = re.search(r'^// uam: ([a-z -]+)$', text_of(name), flags=re.M)
    own = own.group(1).replace('-', '_').split() if own else []
    if set(own) - set(PATCHES):
        sys.exit(f'{name}: no such option of uam: {" ".join(own)}')
    for option, bits in PATCHES.items():
        wanted = getattr(a, option)
        asked = option in own or (wanted is not None and (wanted == '' or name in wanted.split(',')))
        if asked and (option != 'order' or name.endswith('_ps')):
            more |= bits
    second = os.environ.get('UAM_BANJO_FLAGS2', '')
    return os.environ.get('UAM_BANJO_FLAGS', ''), str(int(second or '0', 0) | more) if more else second


def record_of(glsl, compiler, flags):
    return f'// glsl {hashlib.sha1(glsl).hexdigest()[:16]} uam {compiler} flags {flags[0] or "-"} {flags[1] or "-"}'


def is_present(name, record):
    try:
        with open(os.path.join(FOLDER, name + '.h'), encoding='utf-8') as f:
            f.readline()
            return f.readline().rstrip('\n') == record
    except FileNotFoundError:
        return False


def build(name, uam, folder, flags, compiler):
    number, stage = STAGES[name.rsplit('_', 1)[1]]
    glsl = text_of(name).encode()
    environment = dict(os.environ)
    for key, value in zip(('UAM_BANJO_FLAGS', 'UAM_BANJO_FLAGS2'), flags):
        if value:
            environment[key] = value
    base = os.path.join(folder, name)
    with open(base + '.glsl', 'wb') as f:
        f.write(glsl)
    r = subprocess.run([uam, '-s', stage, '-o', base + '.dksh', base + '.glsl'], capture_output=True, text=True,
                       env=environment)
    if r.returncode or not os.path.exists(base + '.dksh'):
        sys.exit(f'{name}: uam failed\n{r.stdout}{r.stderr}')
    with open(base + '.dksh', 'rb') as f:
        dksh = f.read()
    blob = struct.pack('<4I', 0x334B4442, number, len(glsl), len(dksh)) + glsl + dksh
    lines = [','.join(map(str, blob[i:i + 32])) + ',' for i in range(0, len(blob), 32)]
    body = (f'// Made by tools/deko3d/host_shaders.py from {name}.glsl.\n{record_of(glsl, compiler, flags)}\n#pragma once\n'
            f'alignas(16) static const unsigned char g_{name}[] = {{\n' + '\n'.join(lines) + '\n};\n')
    with open(os.path.join(FOLDER, name + '.h'), 'w', newline='\n') as f:
        f.write(body)
    return f'{name:28} glsl {len(glsl):6}  dksh {len(dksh):6}  {(r.stdout + r.stderr).strip()}'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--uam', required=True)
    ap.add_argument('--jobs', type=int, default=8)
    for option, text in (('--order', "the instructions in the order that needs fewer registers (patch 44)"),
                         ('--hand-out', "the barriers given out by what the waits cost (patch 45)"),
                         ('--share', "reads at one place share its registers (patch 46)")):
        ap.add_argument(option, nargs='?', const='', metavar='NAMES', help=text + '; =a,b: only for those')
    ap.add_argument('--check', action='store_true', help='which headers are not what this command would make')
    ap.add_argument('names', nargs='*')
    a = ap.parse_args()
    known = sorted(n[:-5] for n in os.listdir(FOLDER) if n.endswith('.glsl'))
    asked = a.names + [n for option in PATCHES for n in (getattr(a, option) or '').split(',') if n]
    if set(asked) - set(known):
        ap.error(f'no such shader: {", ".join(sorted(set(asked) - set(known)))} (an option without names goes last, or as --order=)')
    names = a.names or known
    with open(a.uam, 'rb') as f:
        compiler = hashlib.sha1(f.read()).hexdigest()[:12]
    if a.check:
        old = [n for n in names if not is_present(n, record_of(text_of(n).encode(), compiler, flags_of(n, a)))]
        print(f'{len(names)} shaders, {len(old)} to be made anew: {" ".join(old)}')
        sys.exit(1 if old else 0)
    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor(a.jobs) as pool:
        for line in pool.map(lambda n: build(n, a.uam, folder, flags_of(n, a), compiler), names):
            print(line)


if __name__ == '__main__':
    main()
