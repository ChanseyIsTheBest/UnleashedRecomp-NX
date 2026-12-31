#!/usr/bin/env python3
"""MAKO Scaler on the console against its own filter, on what SwitchFrameDumpEvery saves with SwitchUpscaler = "MAKO":

    python tools/deko3d/mako_check.py <folder with small_<n>.bmp and large_<n>.bmp> [--sharpness 0.8] [--limit 6]
    python tools/deko3d/mako_check.py --self

small_<n> is the picture before the pass, large_<n> after it (before the interface). The filter is MAKO's
(github.com/eugeniosegala/MAKO, spatial_scaling.comp, GPL-3.0-or-later) read plainly: a 4x4 cubic of tension 0.8 kept within
the four texels around the place, then its bounded sharpening; four texels within 1/32 of each other are blended (the renut
ultimate base's fast form). A few levels of 255 are the texture unit's 8-bit weights and the 16-bit sums; --limit is the
largest difference let through, at up to one pixel in 10,000 more than that."""
import argparse
import glob
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

LUMA = np.array([0.2126, 0.7152, 0.0722])
FLAT = 1.0 / 32.0


def weights(f):
    t, f2, f3 = 0.8, f * f, f * f * f
    return [t * (-f + 2 * f2 - f3), 1 + (t - 3) * f2 + (2 - t) * f3, t * f + (3 - 2 * t) * f2 + (t - 2) * f3, t * (f3 - f2)]


def mako(small, width, height, sharpness):
    h, w = small.shape[:2]
    x = (np.arange(width) + 0.5) / width * w - 0.5
    y = (np.arange(height) + 0.5) / height * h - 0.5
    bx, by = np.floor(x).astype(int), np.floor(y).astype(int)
    fx, fy = x - bx, y - by
    column = [np.clip(bx + i, 0, w - 1) for i in range(-1, 3)]
    row = [np.clip(by + i, 0, h - 1) for i in range(-1, 3)]
    wx = [v[None, :, None] for v in weights(fx)]
    wy = [v[:, None, None] for v in weights(fy)]
    total = sum(small[row[j]][:, column[i]] * (wx[i] * wy[j]) for j in range(4) for i in range(4))
    t00, t10 = small[row[1]][:, column[1]], small[row[1]][:, column[2]]
    t01, t11 = small[row[2]][:, column[1]], small[row[2]][:, column[2]]
    fx, fy = fx[None, :, None], fy[:, None, None]
    plain = (t00 * (1 - fx) + t10 * fx) * (1 - fy) + (t01 * (1 - fx) + t11 * fx) * fy
    low, high = np.minimum.reduce([t00, t10, t01, t11]), np.maximum.reduce([t00, t10, t01, t11])
    total = np.clip(total, low, high)
    a, b, c, d = (t @ LUMA for t in (t00, t10, t01, t11))
    contrast = np.maximum.reduce([a, b, c, d]) - np.minimum.reduce([a, b, c, d])
    s = np.clip((contrast - 0.06) / 0.24, 0, 1)
    risk = s * s * (3 - 2 * s)
    base = total + (plain - total) * (risk * 0.22)[..., None]
    across, down = np.abs(b - a) + np.abs(d - c), np.abs(c - a) + np.abs(d - b)
    sure = np.abs(across - down) / (across + down + 0.0001)
    gain = 3 * sharpness * (0.18 + 0.14 * sure) * (1 - 0.45 * risk)
    sharp = base + (base - (t00 + t10 + t01 + t11) / 4) * gain[..., None]
    room = (3 * (0.02 + contrast * 0.08))[..., None]
    sharp = np.clip(np.clip(sharp, low - room, high + room), 0, 1)
    return np.where(((high - low).max(axis=-1) < FLAT)[..., None], plain, sharp)


def check(small, large, sharpness, limit, name):
    wanted = mako(small.astype(float) / 255, large.shape[1], large.shape[0], sharpness) * 255
    off = np.abs(wanted - large.astype(float)).max(axis=-1)
    # At the edge of the flat test both of its answers are right.
    many = int((off > limit).sum())
    good = many <= off.size // 10000
    print(f'{name}: {small.shape[1]}x{small.shape[0]} to {large.shape[1]}x{large.shape[0]}, largest difference {off.max():.1f}, '
          f'mean {off.mean():.3f}, {many} pixels over {limit}: {"right" if good else "WRONG"}')
    return good


def self_test():
    rng = np.random.default_rng(1)
    small = (rng.random((54, 96, 3)) * 255).astype(np.uint8)
    small[10:30, 20:60] = 128
    good = np.round(mako(small / 255, 128, 72, 0.8) * 255).astype(np.uint8)
    assert check(small, good, 0.8, 1, 'its own picture')
    assert not check(small, good, 0.2, 6, 'another sharpness (must be wrong)')
    plain = np.repeat(np.repeat(small, 4, 0), 4, 1)[::3, ::3][:72, :128]
    assert not check(small, plain, 0.8, 6, 'nearest texels (must be wrong)')
    flat = np.full((54, 96, 3), 77, np.uint8)
    assert check(flat, np.full((72, 128, 3), 77, np.uint8), 0.8, 0.5, 'one colour')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('folder', nargs='?')
    ap.add_argument('--sharpness', type=float, default=0.8)
    ap.add_argument('--limit', type=float, default=2)
    ap.add_argument('--self', action='store_true')
    a = ap.parse_args()
    if a.self or not a.folder:
        self_test()
        return
    import frames
    good = True
    pairs = sorted(glob.glob(os.path.join(a.folder, 'small_*.bmp')))
    if not pairs:
        sys.exit('no small_*.bmp there')
    for small in pairs:
        large = small.replace('small_', 'large_')
        if os.path.exists(large) and os.path.getsize(large) > 66:
            good &= check(frames.load(small), frames.load(large), a.sharpness, a.limit, os.path.basename(small)[6:-4])
    sys.exit(0 if good else 1)


if __name__ == '__main__':
    main()
