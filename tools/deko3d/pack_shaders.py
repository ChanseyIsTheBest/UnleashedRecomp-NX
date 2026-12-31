#!/usr/bin/env python3
"""The game's shaders for the deko3d build, in one file that the NRO embeds.

    python tools/deko3d/pack_shaders.py --glsl <folder> --spirv <folder>
        --out-bin UnleashedRecompLib/shader/deko3d_shaders.bin --out-cpp UnleashedRecompLib/shader/shader_cache_deko3d.cpp

<vs|ps>_<HASH>.glsl (HASH: 16 hex digits, the shader container's), <HASH>.<vs|ps>.spv and <HASH>.<vs|ps>.row, the shader's
row of the renderer's table (shader_cache.h: the constants it has, registers, gather slots, flags, texture slots), as
XenosRecomp writes them. Needs Python 3.14 (compression.zstd).

deko3d_shaders.bin, little endian:
  header, 32 bytes: "URDK", version 3, count, dictionary size, table offset, data offset, 2 x 0
  dictionary (zstd), over the GLSL
  table, sorted by hash, 64 bytes an entry: u64 hash, u32 offset (from the data offset), u32 GLSL frame bytes, u32 DKSH frame bytes,
    u32 GLSL bytes, u32 DKSH bytes, u32 stage (0 vertex, 4 fragment), u32 facts,
    u32 x 3 a pixel shader's input components read (4 bits a location, from location 0),
    u32 x 4 the bits of specialization constants 0-3 that the shader tests
  data: each shader's GLSL frame (made with the dictionary), then its DKSH frame (without)
facts: bit 0 the constants come from the uniform buffers; bit 1 the shader writes depth, the sample mask or memory; bits
8-15 its kill instructions (255: more). Read out of the SPIR-V here, once.
A pixel shader's constant 0 is constant 4 in its GLSL here: a pipeline gives each stage its own value, only with the bits
that stage tests, so that pipelines which differ in the other stage's bits share the stage's compiled variant.
--passes: the passes that each text goes through. From the base's deko3d_glsl_opt.py, `negabs` (`-abs(r) > 0` is false), `sel` (a ?:
as a select instead of a branch) and `earlyz` (constant 909: depth is tested before a shader that discards, for draws that write no
depth); from port_passes.py, `twice` (the vertex shaders' loop written out), `vsdrop` (outputs that nothing reads are not exported),
`swapsel` (swapped texture coordinates without a branch), `revz` (the reversed depth's matrix written out), `bones` (a bone's index and
range test once for its three rows), `texelpart` (a filter's weights without a test for NaN), `halftexel` (the shadow map's half texel from
the renderer), `oneway` (the way to the eye is the way from it, negated), `logtop` (no upper clamp on the logarithm of a cosine), `handle`
(a texture's handle from one word) and `dark` (variants for black lights). `halftexel`, `handle` and `dark` need the renderer's half (NEEDS).
Left out because they are not bit for bit the same: `onepart` (the shadow filter's four taps share one fraction) and `rsqtop`.
No compiled code: tools/deko3d/variants.py makes that from this file. The output is game data: never commit or share it.
"""
import argparse
import concurrent.futures as cf
import os
import re
import struct
import subprocess
import sys
import tempfile
from compression import zstd

import deko3d_glsl_opt
import port_passes

OP = dict(DECORATE=71, KILL=252, TERMINATE=4416, DEMOTE=5380, IMAGE_WRITE=99, CAPABILITY=17, VARIABLE=59)


def instructions(words):
    i = 5
    while i < len(words):
        n, op = words[i] >> 16, words[i] & 0xFFFF
        if n == 0 or i + n > len(words):
            raise ValueError('broken SPIR-V')
        yield op, words[i + 1:i + n]
        i += n


def facts_of(data):
    """(writes depth / mask / memory, kills, input locations read)."""
    words = struct.unpack(f'<{len(data) // 4}I', data)
    if words[0] != 0x07230203:
        raise ValueError('not SPIR-V')
    other, kills, locations, inputs, everything = False, 0, {}, set(), False
    code = list(instructions(words))
    for op, a in code:
        if op == OP['DECORATE'] and len(a) >= 3:
            if a[1] == 11 and a[2] in (20, 22):  # BuiltIn SampleMask, FragDepth
                other = True
            if a[1] == 30:
                locations[a[0]] = a[2]
        elif op == OP['IMAGE_WRITE'] or 227 <= op <= 242:
            other = True
        elif op in (OP['KILL'], OP['TERMINATE'], OP['DEMOTE']):
            kills += 1
        elif op == OP['CAPABILITY'] and a[0] in (4441, 4442):
            everything = True
        elif op == OP['VARIABLE'] and a[2] == 1:
            inputs.add(a[1])
    read = 0
    for op, a in code:
        if op in (61, 65, 66, 67, 70, 83):
            ids = a[2:3]
        elif op in (63, 64):
            ids = a[1:2]
        elif op == 57:
            ids = a[3:]
        elif op == 12:
            ids = a[4:]
        else:
            continue
        for v in ids:
            if v in inputs and locations.get(v, 32) < 32:
                read |= 1 << locations[v]
    return other, kills, 0xFFFFFFFF if everything else read


def run_time_states(text):
    """The text with its specialization constants from a uniform: no path of it folds away."""
    line = text.index(b'\n') + 1
    at = max([m.end() for m in re.finditer(rb'^#extension.*\n', text, re.M)] or [line])
    numbers = sorted(set(re.findall(rb'^#ifndef SPIRV_CROSS_CONSTANT_ID_(\d+)', text, re.M)))
    states = b'layout(binding = 5, std140) uniform dkStates { uvec4 dkState[4]; };\n' + b''.join(
        b'#define SPIRV_CROSS_CONSTANT_ID_%s dkState[%d].%c\n' % (n, i // 4, b'xyzw'[i % 4]) for i, n in enumerate(numbers))
    return re.sub(rb'^const (uint|bool|int) (\w+ = )', rb'\1 \2', text[:at] + states + text[at:], flags=re.M)


def components_read(dksh):
    """[u32 x 3] the generic input components that a compiled pixel shader's header says it reads, 4 bits a location."""
    control, _, programs = struct.unpack_from('<3I', dksh, 8)
    header = control + struct.unpack_from('<I', dksh, programs + 4)[0]
    masks = [0, 0, 0]
    for location in range(18):
        for k in range(4):
            if dksh[header + 24 + location] >> 2 * k & 3:
                masks[location // 8] |= 1 << location % 8 * 4 + k
    return masks


def input_components(uam, text, locations):
    """[u32 x 3] what any variant of a pixel shader reads: the compiler's answer for the shader with its constants open. Without a
    compiler, or if it fails: every component of the locations that the SPIR-V loads."""
    whole = [sum(15 << i * 4 for i in range(8) if locations >> n * 8 + i & 1) for n in range(3)]
    if not uam:
        return whole
    with tempfile.TemporaryDirectory() as folder:
        source, out = os.path.join(folder, 'ps.glsl'), os.path.join(folder, 'ps.dksh')
        with open(source, 'wb') as f:
            f.write(run_time_states(text))
        r = subprocess.run([uam, '-s', 'frag', '-o', out, source], capture_output=True)
        if r.returncode or not os.path.isfile(out):
            print(f'pack_shaders: no components for a pixel shader: {r.stderr.decode(errors="replace").strip()[:200]}')
            return whole
        with open(out, 'rb') as f:
            return [a & b for a, b in zip(components_read(f.read()), whole)]


PASSES = 'negabs,sel,earlyz,twice,vsdrop,swapsel,revz,bones,texelpart,halftexel,oneway,logtop,handle,dark'  # the default of --passes
# What the renderer must do for a pass (a name in gpu/video.cpp); without it the pass is left out.
NEEDS = {'halftexel': 'HalfTexel', 'handle': 'WholeHandles', 'dark': 'DarkLightBits'}
CONSTANT = re.compile(r'const uint (\w+) = SPIRV_CROSS_CONSTANT_ID_(\d+);')


def stage_text(text, pixel):
    """(the GLSL as packed, the bits of constants 0-3 it tests)."""
    bits = [0] * 4
    for m in CONSTANT.finditer(text):
        name, number = m.group(1), int(m.group(2))
        for use in re.finditer(r'(.?)\b' + name + r'\b( & (\d+)u\))?', text):
            if text[max(0, use.start(1) - 10):use.start(1) + 1].endswith('const uint '):
                continue
            if use.group(1) != '(' or not use.group(2):
                sys.exit(f'pack_shaders: specialization constant {number} is used in a way this does not know')
            bits[number] |= int(use.group(3))
    if pixel:
        if any(bits[1:]):
            sys.exit('pack_shaders: a pixel shader with constants 1-3')
        text = text.replace('SPIRV_CROSS_CONSTANT_ID_0', 'SPIRV_CROSS_CONSTANT_ID_4')
    return text, bits


def read_text(item):
    path, passes = item
    name = os.path.basename(path)
    text = open(path, encoding='utf-8', newline='').read()
    if passes:
        text = port_passes.optimise(text, passes, 'frag' if name[:2] == 'ps' else 'vert', name[3:19])
    return stage_text(text, name[:2] == 'ps')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--glsl', required=True)
    ap.add_argument('--passes', default=PASSES)
    ap.add_argument('--spirv', required=True)
    ap.add_argument('--uam', help="for the pixel shaders' input components; without it whole locations count as read")
    ap.add_argument('--out-bin', required=True)
    ap.add_argument('--out-cpp', required=True)
    ap.add_argument('--level', type=int, default=19)
    ap.add_argument('--jobs', type=int, default=8)
    a = ap.parse_args()
    unknown = set(filter(None, a.passes.split(','))) - {n for n, _ in deko3d_glsl_opt.PASSES + port_passes.PASSES}
    if unknown:
        sys.exit(f'pack_shaders: no pass {", ".join(sorted(unknown))}')
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'UnleashedRecomp', 'gpu', 'video.cpp'), encoding='utf-8') as f:
        renderer = f.read()
    for name in [p for p in a.passes.split(',') if NEEDS.get(p, '') not in renderer]:
        print(f'pack_shaders: pass {name} left out: gpu/video.cpp has no {NEEDS[name]}')
        a.passes = ','.join(p for p in a.passes.split(',') if p != name)

    names = sorted((n for n in os.listdir(a.glsl) if re.fullmatch(r'(vs|ps)_[0-9A-F]{16}\.glsl', n)), key=lambda n: int(n[3:19], 16))
    with cf.ProcessPoolExecutor(a.jobs) as ex:
        texts = list(ex.map(read_text, ((os.path.join(a.glsl, n), a.passes) for n in names), chunksize=16))
    glsl = [t.encode() for t, _ in texts]
    # The dictionary from every fourth shader's start and middle: training over 88 MB takes minutes.
    samples = [g[k:k + 16384] for g in glsl[::4] for k in (0, max(0, len(g) // 2 - 8192))]
    dictionary = zstd.train_dict(samples, 256 << 10)

    def one(k):
        n, text = names[k], glsl[k]
        with open(os.path.join(a.spirv, f'{n[3:19]}.{n[:2]}.spv'), 'rb') as f:
            other, kills, read = facts_of(f.read())
        return (int(n[3:19], 16), zstd.compress(text, a.level, zstd_dict=dictionary), b'', len(text), 0, 0 if n[:2] == 'vs' else 4,
                1 | (2 if other else 0) | min(kills, 255) << 8,
                *(input_components(a.uam, text, read) if n[:2] == 'ps' else (0, 0, 0)), *texts[k][1])

    with cf.ThreadPoolExecutor(a.jobs) as ex:
        rows = list(ex.map(one, range(len(names))))

    entries_of = {}
    for n in os.listdir(a.spirv):
        if n.endswith('.row'):
            with open(os.path.join(a.spirv, n)) as f:
                entries_of[int(n[:16], 16)] = [int(x) for x in f.read().split()]
    for (h, *_), (_, bits) in zip(rows, texts):  # The renderer asks a shader's mask for the lights it has (video.cpp, SpecializationBits).
        if h in entries_of:
            entries_of[h][0] |= bits[0] & port_passes.DARK_BITS
    packed = {r[0] for r in rows}
    if set(entries_of) != packed or any(len(v) != 5 for v in entries_of.values()):
        sys.exit(f'pack_shaders: {len(set(entries_of) - packed)} shaders of the table are not packed, {len(packed - set(entries_of))} packed are not in the table')

    table_at = 32 + len(dictionary.dict_content)
    table_at += -table_at % 8
    data_at = table_at + 64 * len(rows)
    entries, data = b'', []
    at = 0
    for h, g, d, *numbers in rows:
        entries += struct.pack('<Q14I', h, at, len(g), len(d), *numbers)
        data += [g, d]
        at += len(g) + len(d)
    head = struct.pack('<4s7I', b'URDK', 3, len(rows), len(dictionary.dict_content), table_at, data_at, 0, 0)
    blob = (head + dictionary.dict_content).ljust(table_at, b'\0') + entries + b''.join(data)
    with open(a.out_bin, 'wb') as f:
        f.write(blob)

    path = os.path.basename(a.out_bin)  # beside the C++ file: UnleashedRecompLib/CMakeLists.txt gives the assembler the folder
    with open(a.out_cpp, 'w', newline='\n') as f:
        f.write('// Made by tools/deko3d/pack_shaders.py.\n')
        f.write('#include <cstddef>\n#include <cstdint>\n#include "shader_cache.h"\nShaderCacheEntry g_shaderCacheEntries[] = {\n')
        for h in sorted(entries_of):
            f.write(f'\t{{ 0x{h:X}, {", ".join(map(str, entries_of[h]))} }},\n')
        f.write(f'}};\nconst size_t g_shaderCacheEntryCount = {len(entries_of)};\n')
        for symbol, name in (('g_deko3dShaders', path), ('g_deko3dVariants', 'deko3d_variants.bin')):
            f.write(f'asm(".section .rodata.{symbol},\\"a\\",%progbits\\n.balign 16\\n.global {symbol}\\n.hidden {symbol}\\n"\n'
                    f'    "{symbol}:\\n.incbin \\"{name}\\"\\n"\n'
                    f'    ".global {symbol}End\\n.hidden {symbol}End\\n{symbol}End:\\n.byte 0\\n.previous\\n");\n')
    variants = os.path.join(os.path.dirname(os.path.abspath(a.out_bin)), 'deko3d_variants.bin')
    if not os.path.isfile(variants):  # None compiled yet (variants.py): the console compiles them.
        open(variants, 'wb').write(struct.pack('<4s7I', b'URDV', 1, 0, 0, 32, 32, 0, 0))
    print(f'{len(rows)} shaders, {len(blob) / 1e6:.1f} MB: dictionary {len(dictionary.dict_content) >> 10} KB, GLSL '
          f'{sum(len(r[1]) for r in rows) / 1e6:.1f} of {sum(r[3] for r in rows) / 1e6:.1f} MB')


if __name__ == '__main__':
    main()
