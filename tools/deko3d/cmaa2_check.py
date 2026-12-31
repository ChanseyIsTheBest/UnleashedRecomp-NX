#!/usr/bin/env python3
"""CMAA2 on the console against Intel's algorithm, on saved frames of a still picture (SwitchFrameDumpEvery):

    python tools/deko3d/cmaa2_check.py <frame with SwitchCmaa2 = 0> <the same frame with SwitchCmaa2 = 2>

Intel's passes (CMAA2.hlsl at its "high" quality: EdgesColor2x2CS, ProcessCandidatesCS, DeferredColorApply2x2CS) written out a
pixel at a time, after the reference in the renut ultimate base's tools/tests/cmaa2_test.cpp. A few levels of 255 at a few
pixels are the texture unit's 8-bit weights and the rounding of the sums; other pixels changed, or more, are a mistake."""
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import frames


def edges_of(p):
    luma = p[..., 0] * 0.299 + p[..., 1] * 0.587 + p[..., 2] * 0.114
    l = np.pad(luma, 2, mode='edge')
    across = np.abs(l[:, 1:] - l[:, :-1])  # across[y, x]: the step from x to x + 1 (both with the border of 2)
    down = np.abs(l[1:, :] - l[:-1, :])
    h, w = luma.shape
    y, x = np.mgrid[2:h + 2, 2:w + 2]
    beside_a = np.maximum.reduce([down[y - 1, x], down[y, x], down[y - 1, x + 1], down[y, x + 1]])
    beside_d = np.maximum.reduce([across[y, x - 1], across[y, x], across[y + 1, x - 1], across[y + 1, x]])
    right = across[y, x] - 0.1 * beside_a > 0.07
    below = down[y, x] - 0.1 * beside_d > 0.07
    right[:, -1] = False
    below[-1, :] = False
    e = np.zeros((h, w, 4), bool)  # right, below, left, above
    e[..., 0], e[..., 1] = right, below
    e[:, 1:, 2], e[1:, :, 3] = right[:, :-1], below[:-1, :]
    return e


def score(e):
    turned = e(0, 0) * e(0, 1) * e(1, 3) * (2 + (e(-1, 1) + e(2, 3)) - (e(0, 3) + e(1, 1)) - 0.7 * (e(2, 1) + e(-1, 3) + e(0, 2) + e(1, 0)))
    plain = e(0, 0) * e(0, 3) * e(1, 1) * (2 + (e(-1, 3) + e(2, 1)) - (e(0, 1) + e(1, 3)) - 0.7 * (e(2, 3) + e(-1, 1) + e(0, 2) + e(1, 0)))
    return turned, plain


def by_intel(p):
    h, w, _ = p.shape
    grid = edges_of(p)
    total, weights = np.zeros((h, w, 3)), np.zeros((h, w))

    def E(x, y, bit):
        return int(grid[y, x, bit]) if 0 <= x < w and 0 <= y < h else 0

    def at(x, y):
        return p[min(max(y, 0), h - 1), min(max(x, 0), w - 1)]

    def add(x, y, colour, weight):
        if 0 <= x < w and 0 <= y < h:
            total[y, x] += colour * weight
            weights[y, x] += weight

    zs = 0
    ys, xs = np.nonzero((grid[..., 0] | grid[..., 2]) & (grid[..., 1] | grid[..., 3]))
    for y, x in zip(ys.tolist(), xs.tolist()):
        def e(dx, dy, bit):
            return E(x + dx, y + dy, bit)
        R, B, L, T = (e(0, 0, k) for k in range(4))
        fr, fb, fl, ft, blur = R, B, L, T, 0.10
        if R + B + L + T == 2:
            blur *= 0.75
            fr += 0.9 * (B * e(0, -1, 0) * (1 - e(-1, 0, 1)) + T * e(0, 1, 0) * (1 - e(-1, 0, 3)))
            fb += 0.9 * (L * e(1, 0, 1) * (1 - e(0, -1, 2)) + R * e(-1, 0, 1) * (1 - e(0, -1, 0)))
            fl += 0.9 * (T * e(0, 1, 2) * (1 - e(1, 0, 3)) + B * e(0, -1, 2) * (1 - e(1, 0, 1)))
            ft += 0.9 * (R * e(-1, 0, 3) * (1 - e(0, 1, 0)) + L * e(1, 0, 3) * (1 - e(0, 1, 2)))
        around = (e(-1, 0, 2) + e(-1, 0, 1) + e(-1, 0, 3) + e(1, 0, 0) + e(1, 0, 1) + e(1, 0, 3) +
                  e(0, -1, 0) + e(0, -1, 2) + e(0, -1, 3) + e(0, 1, 0) + e(0, 1, 1) + e(0, 1, 2))
        blur *= min(max(1.30 - around / 10, 0), 1)
        fr, fb, fl, ft = fr * blur, fb * blur, fl * blur, ft * blur
        add(x, y, at(x, y) * (1 - fr - fb - fl - ft) + at(x + 1, y) * fr + at(x, y + 1) * fb + at(x - 1, y) * fl + at(x, y - 1) * ft, 0.8)

        ht, hp = score(lambda a, bit: e(a, 0, bit))
        vt, vp = score(lambda a, bit: e(0, -a, (bit + 3) & 3))  # a quarter turn: along is up, "below" is right
        best = max(0, ht, hp)
        lying, turned = True, best > 0 and ht > hp
        if max(vt, vp) > best:
            best, lying, turned = max(vt, vp), False, vt > vp
        if best <= 0:
            continue
        doubt = int(min(max(4 - best, 0), 3))
        sx, sy = (1, 0) if lying else (0, -1)
        kinds = (3, 1) if lying else (2, 0)
        if turned:
            kinds = kinds[::-1]
        left = right = 1
        on_left = on_right = True
        while True:
            on_left = on_left and bool(E(x - sx * left, y - sy * left, kinds[0]))
            on_right = on_right and bool(E(x + sx * (right + 1), y + sy * (right + 1), kinds[1]))
            left, right = left + on_left, right + on_right
            longer = max(left, right) if on_left or on_right else 86
            if longer >= min(86, 1.25 * min(left, right) - 0.25):
                break
        left, right = left - doubt, right - doubt
        if left + right < 5:
            continue
        zs += 1
        dx, dy = (0, -1) if lying else (-1, 0)
        if turned:
            dx, dy = -dx, -dy
        odd_left, odd_right = 0.22 * (left & 1), 0.22 * (right & 1)
        damp = min(max((left + right - doubt) * 0.15, 0), 1)
        first, last = 1 - (left + 1) // 2, (right + 1) // 2
        step = 1 / (last - first + 1 - odd_left - odd_right)
        k = (0.5 - odd_left - first) * step
        for i in range(first, last + 1):
            second = int(i > 0)
            side = 1 - 2 * second
            part = ((step * i + k) * side + second) * damp
            px, py = x + sx * i, y + sy * i
            add(px, py, at(px, py) * (1 - part) + at(px + dx * side, py + dy * side) * part, 1.8)
    out, changed = p.copy(), weights > 0
    out[changed] = total[changed] / weights[changed][:, None]
    return out, changed, len(ys), zs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('off')
    ap.add_argument('on')
    ap.add_argument('--most', type=int, default=3, help='levels of 255 a pixel may differ by')
    a = ap.parse_args()
    off, on = frames.load(a.off)[..., :3].astype(float), frames.load(a.on)[..., :3].astype(int)
    if off.shape != on.shape:
        sys.exit('the two frames differ in size')
    want, changed, corners, zs = by_intel(off / 255)
    want = np.rint(want * 255).astype(int)
    d = np.abs(want - on).max(2)
    own = np.abs(on - off).max(2)
    print(f'{corners} pixels with a corner, {zs} Zs; {changed.sum()} pixels given something, {(own > 0).sum()} changed on the console (by {int(own.max())} at most)')
    print('levels apart from Intel\'s: ' + ', '.join(f'{k}: {(d == k).sum()}' for k in range(int(d.max()) + 1) if (d == k).any()))
    stray = int(((own > 0) & ~changed).sum())
    print(f'pixels changed that the algorithm leaves alone: {stray}')
    if stray or d.max() > a.most:
        y, x = np.unravel_index(d.argmax(), d.shape)
        sys.exit(f'NOT the same: {(d > a.most).sum()} pixels past {a.most}, the worst at {x}, {y}: {want[y, x]} wanted, {on[y, x]} there, {off[y, x].astype(int)} before')
    print('the same')


if __name__ == '__main__':
    main()
