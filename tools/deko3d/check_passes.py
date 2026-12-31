#!/usr/bin/env python3
"""Do the passes of pack_shaders.py leave the picture alone? The compiled code of each variant, before and after, on random inputs.

    python tools/deko3d/check_passes.py --uam uam.exe [--passes a,b] [--base-passes sel,earlyz] [--set main|shadow|file|all]
        [--stage vert|frag] [--every N] [--shader HASH ...] [--packed <folder>] [--root <tree with the game's data>] [--lanes 1024]
        [--finite]
    ... --dark all      pixel shaders with the pass `dark`: black lights (eye: the eye light; 1 to 4: the last local lights; all) in a
                        plain variant (--base-passes) against the variant for them (--passes)
    ... --position      vertex shaders, one side: the position with the variant's outputs dropped against the position with all of them

With the base's nvir_equiv.py (beside this file, unchanged: the final code of uam run on thousands of inputs, compared bit for bit).
What may differ: a vertex output that the variant's constants 1-3 say nothing reads need not be written.
--position answers whether two pipelines of one vertex shader put a vertex in the same place whatever their pixel shaders read
(a depth pass and the pass that tests against its depth).
"""
import argparse
import collections
import concurrent.futures
import os
import re
import sys
import threading

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import nvir_equiv as N  # noqa: E402
import pack_shaders  # noqa: E402
import port_passes as P  # noqa: E402
import shader_stats as S  # noqa: E402
import variants as V  # noqa: E402

POSITION, OUTPUTS = 0x70, 0x80  # byte addresses of the vertex outputs; 16 bytes a location
SHARED, PIXEL = 'c3', 'c2'  # the shared and the pixel constants in uam's code


CALM = (3, 4)  # seeds whose floats all have a magnitude from 0.5 to 1: with any others a position is a NaN nearly always, and equal


def calm(cls):
    """nvir_equiv's inputs, tame for the seeds of CALM."""
    start, word = cls.__init__, cls.word

    def init(self, lanes, seed):
        start(self, lanes, seed)
        self.seed = seed

    def tame(self, space, addr, kind='const'):
        bits = word(self, space, addr, kind)
        if self.seed not in CALM or kind == 'raw':
            return bits
        size = bits & 0x7FFFFFFF
        return N.np.where((size < 0x3F000000) | (size >= 0x3F800000), bits & 0x807FFFFF | 0x3F000000, bits).astype(N.np.uint32)
    cls.__init__, cls.word = init, tame


def unread(constants):
    """The names nvir_equiv gives the output words that constants 1-3 call unused."""
    values = dict(constants)
    return {f'o{OUTPUTS + 4 * n:x}' for n in range(72) if values.get(1 + n // 32, 0) >> n % 32 & 1}


def compare(ir_a, ir_b, lanes, may_differ=frozenset(), only=None):
    """(same, detail): nvir_equiv's comparison, without the outputs in may_differ, or of the outputs in only."""
    if ir_a == ir_b:
        return True, 'the same code'
    a, b = N.prepare(ir_a), N.prepare(ir_b)
    with N.np.errstate(all='ignore'):
        for seed in (1, 2) + CALM:
            (la, oa), (lb, ob) = N.outputs(a, lanes, seed), N.outputs(b, lanes, seed)
            if not N.np.array_equal(la, lb):
                return False, 'other pixels or vertices are written'
            names = (set(oa) | set(ob)) - set(may_differ)
            for name in sorted(names if only is None else names & only):
                if name not in oa or name not in ob:
                    return False, f'{name} is only written {"before" if name in oa else "after"}'
                x, y = oa[name][la], ob[name][lb]
                wrong = (x != y) & ~(N.np.isnan(N.f32(x)) & N.np.isnan(N.f32(y)))
                if wrong.any():
                    k = int(N.np.nonzero(wrong)[0][0])
                    return False, f'{name} differs on {int(wrong.sum())} of {int(la.sum())}: {N.f32(x)[k]!r} against {N.f32(y)[k]!r}'
    return True, 'the same results'


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--uam', required=True)
    ap.add_argument('--uam-b')
    ap.add_argument('--root', default=V.ROOT)
    ap.add_argument('--packed')
    ap.add_argument('--glsl')
    ap.add_argument('--passes', default=pack_shaders.PASSES)
    ap.add_argument('--base-passes', default='sel,earlyz')
    ap.add_argument('--flags2-a', type=int)
    ap.add_argument('--flags2-b', type=int)
    ap.add_argument('--set', default='file', choices=['main', 'shadow', 'file', 'all'])
    ap.add_argument('--stage', choices=['vert', 'frag'])
    ap.add_argument('--every', type=int, default=1)
    ap.add_argument('--shader', action='append', default=[])
    ap.add_argument('--position', action='store_true')
    ap.add_argument('--dark', choices=['eye', '1', '2', '3', '4', 'all'])
    ap.add_argument('--lanes', type=int, default=1024)
    ap.add_argument('--finite', action='store_true', help='no NaN and no infinity among the inputs')
    ap.add_argument('--jobs', type=int, default=3)
    a = ap.parse_args()
    calm(N.Inputs)
    plain, current = N.Inputs.word, threading.local()  # current.integers: the shader's unsigned inputs, the bone numbers among them

    def handles(self, space, addr, kind='const'):
        """The shared block's texture words with their slot's sampler, as the renderer uploads them (video.cpp, WholeHandles)."""
        bits = plain(self, space, addr, kind)
        if space == 'va' and getattr(current, 'integers', None):  # half of the vertices with numbers round the palette's end (76 bones)
            at = N.np.asarray(addr).astype(N.np.int64)
            return N.np.where(N.np.isin(at // 16 - 8, current.integers) & (self.lane & N.np.uint64(1) == 0), (bits >> 7) % 90, bits).astype(N.np.uint32)
        if space != SHARED:
            return bits
        at = N.np.asarray(addr).astype(N.np.uint64)

        def size(at):  # of a unit's texture (float4 18 on): a power of two, as a shadow map's
            return N.np.exp2((plain(self, space, at, kind) >> 9) % 8 + 6).astype(N.np.float32)
        half = N.np.float32(0.5) / size(at % N.np.uint64(8) + N.np.uint64(18 * 16 + 8 * P.SHADOW_SLOT))
        bits = N.np.where(at >= 288, size(at).view(N.np.uint32), N.np.where(at // 8 == 35, half.view(N.np.uint32), bits))
        sampler = plain(self, space, at % N.np.uint64(64) + N.np.uint64(192), kind) & N.np.uint32(0xFFF00000)
        return N.np.where(at < 192, bits & N.np.uint32(0xFFFFF) | sampler, bits).astype(N.np.uint32)
    N.Inputs.word = handles
    dark, colours = 0, []
    if a.dark:  # the pass `dark`: black lights without the variant's bits against the same with them
        lights = {'eye': 0, 'all': 4}.get(a.dark) if a.dark in ('eye', 'all') else int(a.dark)
        colours = list(P.EYE_COLOURS) * (a.dark in ('eye', 'all')) + list(P.LOCAL_COLOURS[4 - lights:])
        dark = P.EYE_DARK * (a.dark in ('eye', 'all')) | lights << P.LOCAL_DARK_SHIFT
        lit = N.Inputs.word

        def black(self, space, addr, kind='const'):
            bits = lit(self, space, addr, kind)
            at = N.np.asarray(addr).astype(N.np.int64)
            return N.np.where(N.np.isin(at // 16, colours) & (at % 16 < 12), N.np.uint32(0), bits).astype(N.np.uint32) if space == PIXEL else bits
        N.Inputs.word = black
    if a.finite:
        word = N.Inputs.word

        def finite(self, *args, **more):
            bits = word(self, *args, **more)
            return N.np.where((bits & 0x7F800000) == 0x7F800000, bits & 0xFF7FFFFF, bits).astype(bits.dtype)
        N.Inputs.word = finite
    glsl = a.glsl or os.path.join(a.root, 'build', 'deko3d_shaders', 'glsl')
    r = S.wanted(a.root, a.packed)
    chosen = r.sets['all' if a.shader else a.set]
    hashes = [int(x, 16) for x in a.shader] or sorted(chosen)[::a.every]
    stage = 'vert' if a.position else a.stage
    if stage:
        hashes = [h for h in hashes if (r.s.stage(h) == 4) == (stage == 'frag')]
    new, old = S.Texts(glsl, a.passes), S.Texts(glsl, a.passes if a.position else a.base_passes)

    def one(item):
        h, constants = item
        pixel, irs = r.s.stage(h) == 4, []
        other = tuple((i, 0 if i in (1, 2, 3) else v) for i, v in constants) if a.position else constants
        lit_or_dark = tuple((i, v | dark if i == 4 else v) for i, v in constants)
        for texts, values, flags2, uam in ((old, other, a.flags2_a, a.uam), (new, lit_or_dark, a.flags2_b, a.uam_b or a.uam)):
            text = texts.of(h, pixel)
            use = tuple((i, v) for i, v in values if b'SPIRV_CROSS_CONSTANT_ID_%d' % i in text)
            irs.append(N.ir_of(V.variant_text(text, use).decode(), 'frag' if pixel else 'vert', flags2=flags2, uam=uam))
        current.integers = [] if pixel else [int(x) for x in re.findall(rb'^layout\(location = (\d+)\) in uvec4', old.of(h, pixel), re.M)]
        only = {f'o{POSITION + 4 * k:x}' for k in range(4)} if a.position else None
        return h, constants, compare(*irs, a.lanes, set() if pixel else unread(constants), only)

    # (The dark forms are the same only for lights that are black, which --dark sees to: the states here are the lit ones.)
    work = [(h, v) for h in hashes for v in sorted({tuple((i, x & ~P.DARK_BITS if i == 4 else x) for i, x in v) for v in chosen[h]})]
    how, failed = collections.Counter(), 0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for h, constants, (same, detail) in pool.map(one, work):
            how[detail if same else 'DIFFERENT'] += 1
            if not same:
                failed += 1
                if failed <= 20:
                    print(f'{h:016X} {" ".join(f"{i}:{v:X}" for i, v in constants if v)}: {detail}')
    print(f'{len(hashes)} shaders, {len(work)} variants: ' + ', '.join(f'{n} {k}' for k, n in how.items()))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
