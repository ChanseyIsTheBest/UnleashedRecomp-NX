#!/usr/bin/env python3
"""The vertex shaders whose position-only form puts a vertex where the scene's own forms put it (SwitchDepthPrepassLeanVertices).

    python tools/deko3d/lean_positions.py --uam uam.exe --root <tree with the game's data> [--packed <folder>] [--jobs 3]
        [--log stderr.log ...] [--shader HASH ...] [--limit N]

A depth pre-pass may draw with a vertex shader that computes nothing but the position only if that position is the same to the last
bit: the scene's pass tests with "equal passes". The compiler may fuse a product and a sum when an output that shared the product is gone,
so each shader is checked: every variant its opaque pipelines draw with, and the position-only one, against the variant with all outputs
(check_passes.py: the final code run on thousands of inputs, tame ones and wild ones).
Adds the shaders that hold to UnleashedRecomp/gpu/scene_lean_shaders.inl, and takes out what no longer does. variants.py packs the
position-only variants of that list; the game uses one for a listed shader alone.
Run it again after a change to the vertex passes (pack_shaders.py) or to uam.
--log: only the shaders of the opaque scene draws of these frame logs (SwitchFrameLog). --shader: only these. --limit: at most N shaders
that are not in the list yet.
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
import check_passes as C  # noqa: E402
import nvir_equiv as N  # noqa: E402
import pack_shaders  # noqa: E402
import shader_stats as S  # noqa: E402
import variants as V  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--uam', required=True)
    ap.add_argument('--root', default=V.ROOT)
    ap.add_argument('--packed')
    ap.add_argument('--glsl')
    ap.add_argument('--log', action='append', default=[])
    ap.add_argument('--shader', action='append', default=[])
    ap.add_argument('--limit', type=int, default=0)
    ap.add_argument('--lanes', type=int, default=1024)
    ap.add_argument('--jobs', type=int, default=3)
    a = ap.parse_args()

    listed = set(V.lean_shaders())
    root = V.ROOT
    C.calm(N.Inputs)
    opaque = collections.defaultdict(set)  # shader: the variants its opaque depth-writing pipelines draw with

    class Opaque(S.Recorder):
        def add(self, vs, ps, state, blend, target, depth, zwrite, mask):
            before, self.variants = self.variants, collections.defaultdict(set)
            super().add(vs, ps, state, blend, target, depth, zwrite, mask)
            made, self.variants = self.variants, before
            for h, forms in made.items():
                before[h] |= forms
            if V.pre_pass(state, blend, target, depth, zwrite) and vs in made:
                opaque[vs] |= made[vs]

    S.Recorder, keep = Opaque, S.Recorder
    try:
        r = S.wanted(a.root, a.packed)
    finally:
        S.Recorder = keep
    texts = S.Texts(a.glsl or os.path.join(a.root, 'build', 'deko3d_shaders', 'glsl'), pack_shaders.PASSES)

    chosen = [int(x, 16) for x in a.shader]
    for name in a.log:
        for line in open(name, encoding='utf-8', errors='replace'):
            m = re.match(r'\[frame\] D \w+ \d+ vs (\w{16}) ps (\w{16}) .*? write', line)
            if m and ' alphatest' not in line and int(m[1], 16) not in chosen:
                chosen.append(int(m[1], 16))
    chosen = [h for h in chosen or sorted(opaque) if h in opaque]
    if a.limit:
        chosen = [h for h in chosen if h not in listed][:a.limit]

    def one(h):
        text, bits = texts.of(h, False), r.s.bits(h)

        def code(constants):
            use = tuple((i, v) for i, v in constants if b'SPIRV_CROSS_CONSTANT_ID_%d' % i in text)
            return N.ir_of(V.variant_text(text, use).decode(), 'vert', flags2=None, uam=a.uam)
        integers = [int(x) for x in re.findall(rb'^layout\(location = (\d+)\) in uvec4', text, re.M)]
        only, count = {f'o{C.POSITION + 4 * k:x}' for k in range(4)}, 0
        by_state = collections.defaultdict(set)
        for v in opaque[h]:
            by_state[dict(v)[0]].add(v)
        for state, forms in sorted(by_state.items()):
            whole = code(((0, state), (1, 0), (2, 0), (3, 0)))
            forms = forms | {V.lean_variant(state, bits)}
            for v in sorted(forms):
                current.integers = integers
                same, detail = C.compare(whole, code(v), a.lanes, frozenset(), only)
                count += 1
                if not same:
                    return h, False, f'{" ".join(f"{i}:{x:X}" for i, x in v if x)}: {detail}', count
        return h, True, '', count

    # Half of the vertices with bone numbers round the palette's end, as check_passes.py has them.
    current = threading.local()

    def bones(self, space, addr, kind='const', plain=N.Inputs.word):
        bits = plain(self, space, addr, kind)
        if space == 'va' and getattr(current, 'integers', None):
            at = N.np.asarray(addr).astype(N.np.int64)
            return N.np.where(N.np.isin(at // 16 - 8, current.integers) & (self.lane & N.np.uint64(1) == 0), (bits >> 7) % 90, bits).astype(N.np.uint32)
        return bits
    N.Inputs.word = bones

    good, bad, checks = set(), set(), 0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for h, same, detail, count in pool.map(one, chosen):
            checks += count
            (good if same else bad).add(h)
            if not same:
                print(f'{h:016X} {detail}', flush=True)
    listed = (listed | good) - bad
    V.write_lean_shaders(os.path.join(root, *V.LEAN_FILE), sorted(listed))
    print(f'{len(chosen)} shaders of {len(opaque)}, {checks} variants: {len(good)} hold, {len(bad)} do not; {len(listed)} listed')


if __name__ == '__main__':
    main()
