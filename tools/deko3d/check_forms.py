#!/usr/bin/env python3
"""Do two forms of one of the port's full-screen shaders draw the same? Their compiled code on the same random inputs, bit for bit.

    python tools/deko3d/check_forms.py --uam uam.exe A.glsl B.glsl [--constants glow|mix|blur] [--lanes 65536] [--seeds 8]

The base's nvir_equiv.py runs the code (as check_passes.py). The inputs are a pass's: texels of 8 bits, read with a filter or not, or
depths, all from 0 to 1; texture coordinates from 0 to 1; finite constants. --constants shapes the ones that decide a branch as the game
has them: a projection, a focus, the mix's ramps, a velocity map in which most of the picture stands still. Prints how many of the
written words differ, and how many would in a target with 8 bits a channel; the exit code is 1 if any word differs.
"""
import argparse
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import host_shaders  # noqa: E402
import nvir_equiv as N  # noqa: E402

PIXEL, SHARED = 'c2', 'c3'  # the pixel constants and the shared ones in uam's code


class PassInputs(N.Inputs):
    shape = None

    def uniform(self, salt):
        """0 to 1 for each lane, another for each salt."""
        h = N._mix(self.lane * np.uint64(0x9E3779B97F4A7C15) + np.uint64((salt * 0x51ED2701 + self.salt * 7919) & 0xFFFFFFFF))
        return (h >> np.uint64(40)).astype(np.float64) / float(1 << 24)

    def __init__(self, lanes, seed):
        super().__init__(lanes, seed)
        self.salt = seed
        self.lane = np.arange(lanes, dtype=np.uint64)
        u, pick = self.uniform, lambda k, *values: np.array(values)[(self.uniform(k) * len(values)).astype(int)]
        c = {}
        if self.shape == 'glow':
            near, far = pick(1, .1, .5, 1., 3.), pick(2, 500., 5000., 30000.)
            turned = u(3) < .5  # the port's depth runs from 1 to 0
            for i, at in enumerate((4 * 16 + 8, 4 * 16 + 12, 5 * 16 + 8, 5 * 16 + 12)):
                c[at] = np.where(u(4) < .7, 0., u(40 + i) - .5)
            c[6 * 16 + 8] = np.where(u(6) < .8, 0., u(7) - .5)
            c[6 * 16 + 12] = np.where(turned, 1 / near - 1 / far, 1 / far - 1 / near)
            c[7 * 16 + 8] = pick(8, -1., -1., 1.)
            c[7 * 16 + 12] = np.where(turned, 1 / far, 1 / near)
            c[150 * 16] = near + u(9) ** 3 * 200
            c[150 * 16 + 4], c[150 * 16 + 8], c[150 * 16 + 12] = near + u(10) ** 3 * 100, near + u(11) ** 2 * 2000, u(12) ** 2 * 50
            # The ends exactly on the focus's own, whose difference is 0.
            c[150 * 16 + 4] = np.where(u(13) < .1, np.float32(c[150 * 16]) - np.float32(c[150 * 16 + 12]) * np.float32(.5), c[150 * 16 + 4])
            c[150 * 16 + 8] = np.where(u(14) < .1, np.float32(c[150 * 16]) + np.float32(c[150 * 16 + 12]) * np.float32(.5), c[150 * 16 + 8])
        elif self.shape == 'mix':
            real = u(1) < .5
            for i, (scale, bias) in enumerate(((-2., 1.), (-4., 3.), (-4., 4.), (4., -3.))):
                c[166 * 16 + 4 * i] = np.where(real, scale, (u(20 + i) - .5) * 12)
                c[167 * 16 + 4 * i] = np.where(real, bias, (u(30 + i) - .5) * 8)
        elif self.shape == 'blur':
            c[24 * 16], c[24 * 16 + 4] = pick(1, 1280., 640., 1920.), pick(2, 720., 360., 1080.)
            c[150 * 16] = pick(3, 1., .5, 1.04, 2., 8.)
        self.constants = {at: np.broadcast_to(np.asarray(v, np.float32), (lanes,)).copy() for at, v in c.items()}

    def word(self, space, addr, kind='const'):
        bits = super().word(space, addr, kind)
        if kind == 'raw':
            return bits
        at = np.broadcast_to(np.asarray(addr).astype(np.int64), self.lane.shape)
        if space == SHARED:  # words and whole handles, as the renderer uploads them
            handle = super().word(space, np.where(at < 192, at % 64 + 192, at), kind) & np.uint32(0xFFF00000)
            return np.where(at < 192, bits & np.uint32(0xFFFFF) | handle, bits).astype(np.uint32)
        if space == PIXEL:
            value = (N._mix(self.lane + at.astype(np.uint64) * np.uint64(977) + np.uint64(self.salt)) >> np.uint64(40)).astype(np.float64)
            out = ((value / (1 << 24) - .5) * 8).astype(np.float32)
            for k, v in self.constants.items():
                out = np.where(at == k, v, out)
            return out.view(np.uint32)
        out = N._mix(self.lane + at.astype(np.uint64) * np.uint64(131) + np.uint64(self.salt * 31)) >> np.uint64(40)
        out = np.where(at == 0x7C, 1., out.astype(np.float64) / (1 << 24))  # 1/w: a full-screen quad's is 1
        return out.astype(np.float32).view(np.uint32)

    def texel(self, key, coords, comp):
        h = super().texel(key, coords, comp).astype(np.uint64)
        h = N._mix(h + np.uint64(self.salt))
        value = np.where(h % np.uint64(4) == 0, (h >> np.uint64(8)) % np.uint64(256) / 255.,  # a texel, 0 and 1 more often
                         np.where(h % np.uint64(4) == 1, (h >> np.uint64(8) & np.uint64(1)).astype(np.float64),
                                  (h >> np.uint64(20)) % np.uint64(65281) / 65280.))  # between two, as the filter has them
        return value.astype(np.float32).view(np.uint32)


def text(path):
    return host_shaders.text_of(path) if not os.path.isfile(path) else open(path, encoding='utf-8').read()


def compare(ir_a, ir_b, lanes, seeds):
    """(words compared, words that differ, that differ in 8 bits, an example)"""
    N.Inputs, kept = PassInputs, N.Inputs
    total = other = coarse = 0
    example = ''
    try:
        a, b = N.prepare(ir_a), N.prepare(ir_b)
        with np.errstate(all='ignore'):
            for seed in range(1, seeds + 1):
                (la, oa), (lb, ob) = N.outputs(a, lanes, seed), N.outputs(b, lanes, seed)
                if not np.array_equal(la, lb) or set(oa) != set(ob):
                    return 1, 1, 1, 'other pixels or outputs are written'
                for name in sorted(oa):
                    x, y = N.f32(oa[name][la]), N.f32(ob[name][lb])
                    wrong = (oa[name][la] != ob[name][lb]) & ~(np.isnan(x) & np.isnan(y)) & ~((x == 0) & (y == 0))
                    total += len(x)
                    other += int(wrong.sum())
                    coarse += int((np.rint(np.clip(np.nan_to_num(x), 0, 1) * 255.) != np.rint(np.clip(np.nan_to_num(y), 0, 1) * 255.)).sum())
                    if wrong.any() and not example:
                        k = int(np.nonzero(wrong)[0][0])
                        example = f'{name}, seed {seed}: {x[k]!r} against {y[k]!r}'
    finally:
        N.Inputs = kept
    return total, other, coarse, example


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--uam', required=True)
    ap.add_argument('--constants', choices=['glow', 'mix', 'blur'])
    ap.add_argument('--lanes', type=int, default=65536)
    ap.add_argument('--seeds', type=int, default=8)
    ap.add_argument('a')
    ap.add_argument('b')
    a = ap.parse_args()
    PassInputs.shape = a.constants
    total, other, coarse, example = compare(*(N.ir_of(text(x), uam=a.uam) for x in (a.a, a.b)), a.lanes, a.seeds)
    print(f'{total} words, {other} differ, {coarse} of them in 8 bits {example}')
    sys.exit(1 if other else 0)


if __name__ == '__main__':
    main()
