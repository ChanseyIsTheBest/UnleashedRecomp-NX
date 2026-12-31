#!/usr/bin/env python3
"""unleashed_shaders.bin: the game's shaders in one file beside an NRO that has none (UNLEASHED_RECOMP_SWITCH_EXTERNAL_SHADERS).

    python tools/deko3d/shader_file.py [--shaders deko3d_shaders.bin] [--variants deko3d_variants.bin] [--table shader_cache_deko3d.cpp]
        [--sources <a tree with the submodules>] --out unleashed_shaders.bin
    python tools/deko3d/shader_file.py --id            only the number of the tools, as CMakeLists.txt works it out
    python tools/deko3d/shader_file.py --check <file>  whether a file is whole, and what is in it

The web installer makes the same file from the player's game in the browser; this makes it from what a normal build embeds. The format is
UnleashedRecomp/gpu/shader_file.h's. The output is game data: never commit or share it. Needs Python's xxhash.
"""
import argparse
import hashlib
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LIB = os.path.join('UnleashedRecompLib', 'shader')
# The files of CMakeLists.txt's list, in its order.
CHAIN = ['tools/deko3d/deko3d_glsl.py', 'tools/deko3d/deko3d_glsl_opt.py', 'tools/deko3d/port_passes.py', 'tools/deko3d/pack_shaders.py',
         'tools/XenosRecomp/XenosRecomp/shader_common.h', 'tools/XenosRecomp/XenosRecomp/shader_recompiler.cpp']
HEADER = struct.Struct('<4sI16sQQ6IQ')  # and a u64, the hash of it


def chain_id(roots):
    lines = ''
    for name in CHAIN:
        path = next((p for p in (os.path.join(r, name) for r in roots) if os.path.isfile(p)), None)
        if path is None:
            sys.exit(f'shader_file: no {name} (a submodule? --sources <a tree that has it>)')
        with open(path, 'rb') as f:
            lines += hashlib.sha256(f.read().replace(b'\r\n', b'\n')).hexdigest() + '\n'
    return int(hashlib.sha256(lines.encode()).hexdigest()[:16], 16)


def pad(blob):
    return blob + b'\0' * (-len(blob) % 16)


def build(rows, shaders, variants, chain, compiler):
    """rows: [(hash, five numbers)]"""
    import xxhash
    table = b''.join(struct.pack('<Q6I', h, *numbers, 0) for h, numbers in sorted(rows))
    rows_at = HEADER.size + 8
    shaders_at = rows_at + len(table)
    variants_at = shaders_at + len(pad(shaders))
    body = table + pad(shaders) + variants
    head = HEADER.pack(b'URSF', 1, compiler, chain, rows_at + len(body), len(rows), rows_at, shaders_at, len(shaders), variants_at, len(variants),
                       xxhash.xxh3_64_intdigest(body))
    return head + struct.pack('<Q', xxhash.xxh3_64_intdigest(head)) + body


def check(path):
    import xxhash
    d = open(path, 'rb').read()
    magic, version, compiler, chain, size, count, rows_at, shaders_at, shaders, variants_at, variants, body = HEADER.unpack_from(d)
    head, = struct.unpack_from('<Q', d, HEADER.size)
    good = (magic == b'URSF' and head == xxhash.xxh3_64_intdigest(d[:HEADER.size]) and size == len(d) and body == xxhash.xxh3_64_intdigest(d[HEADER.size + 8:]))
    texts, = struct.unpack_from('<I', d, shaders_at + 8)
    compiled, = struct.unpack_from('<I', d, variants_at + 8)
    print(f'{path}: {"whole" if good else "DAMAGED"}, version {version}, compiler {compiler.rstrip(bytes(1)).decode()}, tools {chain:016x}, {count} rows, '
          f'{texts} shaders ({shaders / 1e6:.1f} MB), {compiled} variants ({variants / 1e6:.1f} MB)')
    return good


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--sources', action='append', default=[], help='another tree to look in for what this one does not have')
    ap.add_argument('--shaders')
    ap.add_argument('--variants')
    ap.add_argument('--table')
    ap.add_argument('--out')
    ap.add_argument('--id', action='store_true')
    ap.add_argument('--check')
    a = ap.parse_args()
    if a.check:
        return 0 if check(a.check) else 1
    roots = [ROOT, *a.sources]
    chain = chain_id(roots)
    if a.id:
        print(f'{chain:016x}')
        return 0
    if not a.out:
        ap.error('--out')

    def read(given, name):
        path = given or next((p for p in (os.path.join(r, LIB, name) for r in roots) if os.path.isfile(p)), None)
        if path is None:
            sys.exit(f'shader_file: no {name}: run tools/deko3d/game_shaders.py')
        with open(path, 'rb') as f:
            return f.read()
    table = read(a.table, 'shader_cache_deko3d.cpp').decode()
    rows = [(int(h, 16), [int(x) for x in rest.split(',')]) for h, rest in re.findall(r'\{ (0x\w+), ([\d, ]+) \}', table)]
    with open(os.path.join(HERE, 'variants.py'), encoding='utf-8') as f:
        compiler = re.search(r"^COMPILER_TAG = b'([^'\\]*)", f.read(), re.M).group(1).encode()
    blob = build(rows, read(a.shaders, 'deko3d_shaders.bin'), read(a.variants, 'deko3d_variants.bin'), chain, compiler)
    with open(a.out, 'wb') as f:
        f.write(blob)
    return 0 if check(a.out) else 1


if __name__ == '__main__':
    sys.exit(main())
