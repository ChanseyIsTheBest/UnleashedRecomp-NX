#!/usr/bin/env python3
"""The Post-Process Anti-Aliasing's FXAA and SMAA and the Upscaler's nearest, bilinear and FSR 1 as the game drew them, against the same shaders
(gpu/shader/deko3d) on a PC's GPU, on what SwitchFrameDumpEvery saves:

    py -3.11 tools/deko3d/scene_copy_check.py <folder> [--aa fxaa|smaa] [--upscaler nearest|bilinear|fsr1] [--sharpness 0.8] [--limit 1]

before_<n>.bmp is the scene and after_<n>.bmp the smoothed one, small_<n>.bmp what is enlarged and large_<n>.bmp the back buffer after it, before
the interface. (MAKO: mako_check.py. CMAA2: cmaa2_check.py.) The shaders themselves came out as the renut ultimate base's, pixel for pixel, on
pictures of the hub (30 December 2026). Needs numpy, PyOpenGL and,
for SMAA, zstandard or the program zstd. Exit 1 when a pixel differs by more than --limit levels of 255."""
import argparse
import glob
import os
import re
import struct
import subprocess
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gl_run
import host_shaders
from gl_run import draw, program, sampler, texture

SMAA = os.path.join(HERE, '..', '..', 'thirdparty', 'smaa')


def picture(path):
    data = open(path, 'rb').read()
    offset, (width, height) = struct.unpack_from('<I', data, 10)[0], struct.unpack_from('<ii', data, 18)
    pixels = np.frombuffer(data, np.uint32, width * abs(height), offset).reshape(abs(height), width)
    pixels = pixels[::-1] if height > 0 else pixels
    channels = [((pixels & mask) // (mask & -mask)).astype(np.uint8) for mask in struct.unpack_from('<III', data, 54)]
    return np.dstack(channels + [np.full_like(channels[0], 255)])


def shader(name, depth_as_colour=False):
    source = host_shaders.text_of(name)
    if depth_as_colour:
        source = source.replace('gl_FragDepth = ', 'out_var_SV_Target0.z = ')
    start = source.index('\n') + 1
    head, rest = source[:start], source[start:]
    extensions = ''.join(m.group(0) for m in re.finditer(r'^#extension.*\n', rest, re.M))
    rest = re.sub(r'^#extension.*\n', '', rest, flags=re.M)
    return program(head + extensions + (gl_run.H2 if 'dk_h2op' in source else '') + rest)


def constants(scale, translate, param0=0.0, param1=0.0):
    return {5: np.frombuffer(struct.pack('<4f2I2f', *scale, *translate, 0, 0, param0, param1), np.float32)}


def unpack(data):
    try:
        import zstandard
        return zstandard.ZstdDecompressor().decompress(data, 160 * 560 * 2)
    except ImportError: # The program, as devkitPro's msys2 has it: name it in ZSTD, or have it in the PATH.
        return subprocess.run([os.environ.get('ZSTD', 'zstd'), '-dcq'], input=data, stdout=subprocess.PIPE, check=True).stdout


def tables():
    packed = open(os.path.join(SMAA, 'AreaTexPacked.h')).read()
    packed = bytes(map(int, re.findall(r'\d+', packed[packed.index('{'):packed.index('}')])))
    area = np.frombuffer(unpack(packed), np.uint8).reshape(560, 160, 2)
    search = re.sub(r'/\*.*?\*/', '', open(os.path.join(SMAA, 'SearchTex.h')).read(), flags=re.S)
    search = search[search.index('searchTexBytes'):]
    search = bytes(int(v, 16) for v in re.findall(r'0x[0-9a-f]{2}', search[:search.index('}')]))
    return texture(area, 'rg8'), texture(np.frombuffer(search, np.uint8).reshape(16, 64, 1), 'r8')


def smooth(how, before, state={}):
    height, width = before.shape[:2]
    size, source = (width, height), texture(before, 'rgba8')
    linear, nearest = state.setdefault('samplers', None) or (sampler(True), sampler(False))
    state['samplers'] = linear, nearest
    whole = (1 / width, 1 / height), (width, height)
    if how == 'fxaa':
        ps = state.setdefault('fxaa', None) or shader('fxaa_ps')
        state['fxaa'] = ps
        return draw(ps, size, ['rgba8'], [(source, linear)], ubos=constants(*whole, 0.125, 0.0625))[0][0]
    if 'smaa' not in state:
        state['smaa'] = shader('smaa_edges_ps', True), shader('smaa_weights_ps'), shader('smaa_blend_ps'), *tables()
    edges_ps, weights_ps, blend_ps, area, search = state['smaa']
    edges = draw(edges_ps, size, ['rgba8'], [(source, nearest)], ubos=constants(*whole, 0.1))[0][0]
    mask = edges[..., 2:3]
    found = texture(edges[..., :2].copy(), 'rg8')
    weights = draw(weights_ps, size, ['rgba8'], [(found, linear), (area, linear), (search, linear)], ubos=constants(*whole))[0][0]
    weights = texture(np.where(mask == 255, weights, 0).astype(np.uint8), 'rgba8')
    blended = draw(blend_ps, size, ['rgba8'], [(source, linear), (weights, linear)], ubos=constants(*whole))[0][0]
    return np.where(mask > 0, blended, before)


def enlarge(how, small, size, sharpness, state={}):
    height, width = small.shape[:2]
    source, linear = texture(small, 'rgba8'), sampler(True)
    if how != 'fsr1':
        ps = state.setdefault('copy', None) or shader('copy_scene_ps')
        state['copy'] = ps
        return draw(ps, size, ['rgba8'], [(source, sampler(how == 'bilinear'))], ubos=constants((1 / width, 1 / height), (width, height)))[0][0]
    if 'fsr1' not in state:
        state['fsr1'] = shader('fsr1_easu_ps'), shader('fsr1_rcas_ps')
    easu, rcas = state['fsr1']
    picture, textures = draw(easu, size, ['rgba8'], [(source, linear)],
                             ubos=constants((1 / width, 1 / height), (width / size[0], height / size[1]), 1 / 32))
    if sharpness < 0.01:
        return picture[0]
    return draw(rcas, size, ['rgba8'], [(textures[0], linear)], ubos=constants((0, 0), (0, 0), 2 ** (1 - 1 / min(sharpness, 1)), 1 / 32))[0][0]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('folder')
    parser.add_argument('--aa', choices=['fxaa', 'smaa'])
    parser.add_argument('--upscaler', choices=['nearest', 'bilinear', 'fsr1'])
    parser.add_argument('--sharpness', type=float, default=0.8)
    parser.add_argument('--limit', type=int, default=1)
    options = parser.parse_args()

    wrong = checked = 0
    for what, first, second, how in (('aa', 'before', 'after', options.aa), ('upscaler', 'small', 'large', options.upscaler)):
        if how is None:
            continue
        for path in sorted(glob.glob(os.path.join(options.folder, first + '_*.bmp'))):
            other = path.replace(first + '_', second + '_')
            if not os.path.exists(other):
                continue
            source, game = picture(path), picture(other)
            here = smooth(how, source) if what == 'aa' else enlarge(how, source, (game.shape[1], game.shape[0]), options.sharpness)
            off = np.abs(here[..., :3].astype(int) - game[..., :3]).max(axis=-1)
            line = f'{os.path.basename(other)}: {how}, {source.shape[1]}x{source.shape[0]} to {game.shape[1]}x{game.shape[0]}, ' \
                   f'{(off > 0).sum()} of {off.size} pixels differ, the most by {off.max()}'
            if what == 'aa':
                line += f'; {(source[..., :3] != game[..., :3]).any(axis=-1).mean() * 100:.1f} % smoothed'
            print(line)
            checked += 1
            wrong += off.max() > options.limit
    print(f'{checked} pictures, {wrong} beyond the limit')
    sys.exit(wrong != 0 or checked == 0)


if __name__ == '__main__':
    main()
