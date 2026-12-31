#!/usr/bin/env python3
"""The pictures SwitchFrameDumpEvery saves (frames/*.bmp): as PNG, listed, or one run's against another's.

    python tools/deko3d/frames.py png <folder or file> [<out folder>]
    python tools/deko3d/frames.py list <folder>
    python tools/deko3d/frames.py compare <folder A> <folder B> [--diff <out folder>] [--limit 2]

compare: same file names; per picture the largest difference of a channel, the mean, and the share of pixels further apart
than --limit (of 255). --diff writes the difference (times 16) of those pictures. Needs numpy and Pillow.
"""
import argparse
import os
import struct

import numpy as np
from PIL import Image


def load(path):
    data = open(path, 'rb').read()
    offset, _, width, height = struct.unpack_from('<IIii', data, 10)
    red = struct.unpack_from('<I', data, 54)[0]
    rows = abs(height)
    a = np.frombuffer(data, np.uint8, width * rows * 4, offset).reshape(rows, width, 4)
    a = a[..., :3] if red == 0xFF else a[..., 2::-1]
    return a if height < 0 else a[::-1]


def names(folder):
    # (a run that is stopped leaves its last picture cut off)
    whole = [n for n in os.listdir(folder) if n.endswith('.bmp') and
             os.path.getsize(os.path.join(folder, n)) >= struct.unpack_from('<I', open(os.path.join(folder, n), 'rb').read(6) + bytes(6), 2)[0] > 0]
    return sorted(whole)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('what', choices=['png', 'list', 'compare'])
    p.add_argument('a')
    p.add_argument('b', nargs='?')
    p.add_argument('--diff')
    p.add_argument('--limit', type=int, default=2)
    o = p.parse_args()
    if o.what == 'png':
        files = [os.path.join(o.a, n) for n in names(o.a)] if os.path.isdir(o.a) else [o.a]
        out = o.b or os.path.dirname(files[0]) or '.'
        os.makedirs(out, exist_ok=True)
        for f in files:
            Image.fromarray(load(f)).save(os.path.join(out, os.path.basename(f)[:-4] + '.png'))
        print(len(files), 'pictures')
    elif o.what == 'list':
        for n in names(o.a):
            a = load(os.path.join(o.a, n))
            print(f'{n}: {a.shape[1]}x{a.shape[0]}, darkest {a.min()}, brightest {a.max()}, mean {a.mean():.2f}, '
                  f'{(a.max(axis=2) > 8).mean() * 100:.1f} % not black')
    else:
        both = [n for n in names(o.a) if os.path.exists(os.path.join(o.b, n))]
        for n in both:
            a, b = load(os.path.join(o.a, n)).astype(np.int16), load(os.path.join(o.b, n)).astype(np.int16)
            if a.shape != b.shape:
                print(f'{n}: sizes differ, {a.shape} and {b.shape}')
                continue
            d = np.abs(a - b)
            far = (d.max(axis=2) > o.limit).mean() * 100
            print(f'{n}: largest {d.max()}, mean {d.mean():.4f}, {far:.3f} % of pixels further than {o.limit}')
            if o.diff and far:
                os.makedirs(o.diff, exist_ok=True)
                Image.fromarray(np.minimum(d * 16, 255).astype(np.uint8)).save(os.path.join(o.diff, n[:-4] + '.png'))
        print(len(both), 'pictures in both')


if __name__ == '__main__':
    main()
