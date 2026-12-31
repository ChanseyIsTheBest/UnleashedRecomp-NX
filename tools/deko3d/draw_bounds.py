#!/usr/bin/env python3
"""The vertex shaders whose position is known: the vertex's own through the object's, the view's and the projection's matrix, with or
without bones (SwitchSkipUnseenShadowDraws, SwitchSkipUnseenSceneDraws: gpu/draw_bounds.h tests a mesh's box with the same matrices).

    python tools/deko3d/draw_bounds.py --uam uam.exe [--root <tree with the game's data>] [--glsl folder] [--jobs 2] [--lanes 1024] [--shader HASH ...]

The final code of uam of each vertex shader, with every combination of the constants its position depends on, runs on random inputs
(nvir_equiv.py) and has to put each vertex where the model below puts it. Everything the model does not read (the other constants, booleans
and attributes) has any value there is, not-a-numbers and huge ones too: a shader whose position depends on one of them does not hold.
A shader that reads a texture is out before that. The largest difference is written too, in roundings of the sum of the terms' sizes: the
margin of draw_bounds.h (ROUNDINGS) has to be well above it.

The model (c: the vertex constants, columns first; a: the vertex's attributes; half: the shared constants' half pixel offset):
    p = a[position].xyz, 1 (a declaration with another type than FLOAT3 is not tested at run time)
    with bones: p.i = the sum over the weights x, y, z and 1 - x - y - z of dot(c[28 + 3 * bone + i], p); a bone from 76 on has a weight of
    0 (the game's models have 255 in the places a vertex does not use) and adds nothing, whatever the registers hold
    q = P * (V * (W * p)), P = c0..c3, V = c4..c7, W = c8..c11; with REVERSE_Z q.z = q.w - q.z
    q.xy += half * q.w
Writes UnleashedRecomp/gpu/draw_bounds_shaders.inl: { hash, 1 if it takes bones }, sorted.
"""
import argparse
import concurrent.futures
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import numpy as np  # noqa: E402
import check_passes as C  # noqa: E402
import nvir_equiv as N  # noqa: E402
import pack_shaders  # noqa: E402
import shader_stats as S  # noqa: E402
import variants as V  # noqa: E402

FILE = ('UnleashedRecomp', 'gpu', 'draw_bounds_shaders.inl')
POSITION, BONES, WEIGHTS = 0, 9, 10  # attributes, by the numbers in a text's first comment ("vin=": the one at each location)
PALETTE = 28
SMALL = 2.0 ** -24


class Inputs(N.Inputs):
    """What the model reads: tame; the rest: anything."""

    def __init__(self, lanes, seed, attributes):
        super().__init__(lanes, seed)
        self.attributes = attributes
        self.scale = (2.0, 300.0)[seed & 1]

    def unit(self, space, addr):
        return (self.word(space + '!', addr, 'raw') & np.uint32(0xFFFFFF)).astype(np.float64) / (1 << 24)

    def spread(self, space, addr):  # sizes of all kinds, as a matrix with a translation has them
        size = self.scale ** (2 * self.unit(space + 'e', addr) - 1)
        return N.bits_of(((2 * self.unit(space, addr) - 1) * size).astype(np.float32))

    def weights(self):
        """Bytes as a mesh has them: none above 255 in all; many a zero."""
        a, b, c = (np.floor(self.unit('w', np.full(self.lanes, k)) * 255.99) for k in range(3))
        none = (self.unit('w', np.full(self.lanes, 3)) * 8).astype(int)
        a, b, c = (np.where(none >> k & 1, 0, x) for k, x in enumerate((a, b, c)))
        order = np.sort(np.stack([a, b, c]), 0)  # three parts of 255
        return order[0], order[1] - order[0], order[2] - order[1]

    def word(self, space, addr, kind='const'):
        if space.endswith('!') or kind == 'raw':
            return super().word(space, addr, 'raw')
        plain = super().word(space, addr, kind)
        at = np.broadcast_to(np.asarray(addr).astype(np.int64), (self.lanes,))
        if space == 'c1':
            register = at // 16
            return np.where((register < 12) | ((register >= PALETTE) & (register < PALETTE + 228)), self.spread(space, at), plain).astype(np.uint32)
        if space == C.SHARED:
            word = at // 4 - 64  # of float4 16: the booleans, the swapped texture coordinates, the offset
            return np.where((word == 2) | (word == 3), N.bits_of(((self.unit(space, at) - 0.5) * 0.02).astype(np.float32)), plain).astype(np.uint32)
        if space == 'va':
            location, k = at // 16 - 8, at // 4 % 4
            location = np.array(self.attributes + [-1] * 32)[np.clip(location, 0, 31)]
            out = plain
            out = np.where((location == POSITION) & (k < 3), self.spread(space, at), out)
            out = np.where((location == POSITION) & (k == 3), np.uint32(0x3F800000), out)
            weights = self.weights()
            for i, w in enumerate(weights):
                out = np.where((location == WEIGHTS) & (k == i), N.bits_of((w / 255.0).astype(np.float32)), out)
            unused = np.choose(k, [w == 0 for w in (*weights, 255 - sum(weights))])
            none = (self.unit('n', at) * 4).astype(int)  # in such a place: a bone, 255, or any number past the palette
            other = np.where(none == 2, 255, 76 + (self.unit('o', at) * 180).astype(int))
            out = np.where(location == BONES, np.where(unused & (none >= 2), other, (self.unit(space, at) * 76).astype(int)).astype(np.uint32), out)
            return out.astype(np.uint32)
        return plain


def model(inputs, reverse, bones):
    """(position, size of its terms): 4 x lanes each. bones: None (never), or an array of who has them."""
    n = inputs.lanes

    def get(space, address):
        return N.f32(inputs.word(space, np.full(n, address, np.int64)) if np.isscalar(address) else inputs.word(space, address)).astype(np.float64)

    def attribute(which, k):
        return 0x80 + 16 * inputs.attributes.index(which) + 4 * k

    def matrix(first):
        return np.array([[get('c1', (first + k) * 16 + 4 * i) for k in range(4)] for i in range(4)])

    p = np.array([get('va', attribute(POSITION, k)) for k in range(4)])
    size = np.abs(p)
    if bones is not None:
        w = [get('va', attribute(WEIGHTS, k)) for k in range(3)]
        w.append(1 - w[0] - w[1] - w[2])
        to, large = np.zeros_like(p), np.zeros_like(p)
        for k in range(4):
            bone = inputs.word('va', np.full(n, attribute(BONES, k), np.int64)).astype(np.int64)
            for i in range(3):
                row = np.array([np.where(bone < 76, get('c1', (PALETTE + 3 * np.minimum(bone, 75) + i) * 16 + 4 * j), 0.0) for j in range(4)])
                to[i] += w[k] * (row * p).sum(0)
                large[i] += (np.abs(row) * np.abs(p)).sum(0)  # (as draw_bounds.h has it: no weight in it)
        to[3], large[3] = p[3], np.abs(p[3])
        p, size = np.where(bones, to, p), np.where(bones, large, size)
    for first in (8, 4, 0):
        m = matrix(first)
        p, size = np.einsum('ijn,jn->in', m, p), np.einsum('ijn,jn->in', np.abs(m), size)
    if reverse:
        p[2] = p[3] - p[2]
    size[2] += size[3]
    for i in range(2):
        half = get(C.SHARED, 0x108 + 4 * i)
        p[i] += half * p[3]
        size[i] += np.abs(half) * size[3]
    return p, size


def holds(text, bits, attributes, uam, lanes):
    """(kind or None, the largest difference in roundings, why not)"""
    if re.search(rb'texture|texelFetch|image|buffer ', text.split(b'void main', 1)[1]) or b'sampler' in text:
        return None, 0, 'reads textures or memory'
    if POSITION not in attributes:
        return None, 0, 'has no position'
    kinds, worst = {0, 1} if BONES in attributes and WEIGHTS in attributes else {0}, {0: 0.0, 1: 0.0}
    why = ''
    for reverse in (0, V.REVERSE_Z):
        for known in (0, V.BONES, V.BONES | V.HAS_BONES):
            state = reverse | known
            if known & ~bits[0]:
                continue
            constants = V.lean_variant(state, bits)
            use = tuple((i, v) for i, v in constants if b'SPIRV_CROSS_CONSTANT_ID_%d' % i in text)
            prog = N.prepare(N.ir_of(V.variant_text(text, use).decode(), 'vert', flags2=None, uam=uam))
            with np.errstate(all='ignore'):
                for seed in range(1, 5):
                    inputs = Inputs(lanes, seed, attributes)
                    written, out = N.Run(prog, inputs).run()
                    names = [f'o{C.POSITION + 4 * k:x}' for k in range(4)]
                    if not written.all() or any(x not in out for x in names):
                        return None, 0, 'no position'
                    got = np.array([N.f32(out[x]).astype(np.float64) for x in names])
                    has = (inputs.word(C.SHARED, np.full(lanes, 0x100, np.int64)) & 1) != 0 if not known else np.full(lanes, bool(known & V.HAS_BONES))
                    for kind in sorted(kinds):
                        p, size = model(inputs, reverse, has if kind else None)
                        off = np.abs(got - p) / (size * SMALL)
                        largest = np.nanmax(np.where(np.isfinite(off), off, np.inf))
                        if largest < 64:
                            worst[kind] = max(worst[kind], largest)
                        else:
                            kinds.discard(kind)
                            why = f'state {state:X} seed {seed}: {largest:.3g} roundings from the {"skinned" if kind else "rigid"} model'
            if not kinds:
                return None, 0, why
    kind = min(kinds)
    return kind, worst[kind], ''


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--uam', required=True)
    ap.add_argument('--root', default=V.ROOT)
    ap.add_argument('--glsl')
    ap.add_argument('--shader', action='append', default=[])
    ap.add_argument('--lanes', type=int, default=1024)
    ap.add_argument('--jobs', type=int, default=2)
    a = ap.parse_args()

    folder = a.glsl or os.path.join(a.root, 'build', 'deko3d_shaders', 'glsl')
    chosen = [int(x, 16) for x in a.shader] or sorted(int(x[3:19], 16) for x in os.listdir(folder) if re.fullmatch(r'vs_[0-9A-F]{16}\.glsl', x))
    texts = S.Texts(folder, pack_shaders.PASSES)

    def one(h):
        text = texts.of(h, False)
        bits = [0, 0, 0, 0]
        for i in range(4):  # what the text asks of each constant (variants.py has it from the packed file)
            if b'SPIRV_CROSS_CONSTANT_ID_%d ' % i in text:
                bits[i] = 0xFFFFFFFF
        with open(os.path.join(folder, f'vs_{h:016X}.glsl'), encoding='utf-8') as f:
            head = re.search(r'^// .*\bvin=([\d,]*)', f.read(400), re.M)
        attributes = [int(x) for x in head[1].split(',') if x] if head else list(range(32))
        try:
            return (h, *holds(text, bits, attributes, a.uam, a.lanes))
        except RuntimeError as e:
            return h, None, 0, str(e)[:120]

    good, most = {}, 0.0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for h, kind, worst, why in pool.map(one, chosen):
            if kind is None:
                print(f'{h:016X} no: {why}', flush=True)
            else:
                good[h] = kind
                most = max(most, worst)
                if a.shader:
                    print(f'{h:016X} {"bones" if kind else "rigid"}, at most {worst:.1f} roundings', flush=True)
    print(f'{len(chosen)} shaders: {len(good)} hold ({sum(good.values())} with bones), at most {most:.1f} roundings of the terms\' sizes from the model')
    if not a.shader:
        with open(os.path.join(V.ROOT, *FILE), 'w', encoding='utf-8', newline='\n') as f:
            f.write('// Made by tools/deko3d/draw_bounds.py: the vertex shaders whose position is the vertex\'s through c8 to c11, c4 to c7 and c0 to c3;\n'
                    '// 1: with the bones of c28 on where the boolean b0 says so. Sorted.\n')
            f.writelines(f'{{ 0x{h:016X}, {kind} }},\n' for h, kind in sorted(good.items()))


if __name__ == '__main__':
    main()
