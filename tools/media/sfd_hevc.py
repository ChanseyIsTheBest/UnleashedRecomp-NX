#!/usr/bin/env python3
"""Makes NAME.hevc from a movie NAME of the game (.sfd: CRI Sofdec, an MPEG-1 program stream with MPEG-1 video and ADX sound).

The game sees NAME as it was, byte for byte the same size: the packs, the packet headers, the sound and the video's sequence, GOP
and picture headers are kept; each picture's slice data is a slice header, a 10-byte tag that names the movie and the picture's
place in display order, and zeros. The port (UnleashedRecomp/media/movie_file.cpp, patches/movie_hevc_patches.cpp) finds the tag
where the game's MPEG decoder starts on a picture and puts the H.265 picture into the game's frame buffer instead.

From rr6-nx's tools/hevc_sfd_pack.py (the renut ultimate base's NAME.hevc, version 1; docs/media-compression.md there; the idea is
Culdcept Saga's port's). This port's own container: the base's describes the kept bytes with a 32-byte record a run, 19 MB
of records for this game's opening; here they are LZ4 blocks of 128 KB. The tags, the tag's place and the H.265 stream are the same.

  python tools/media/sfd_hevc.py IN.sfd OUT.sfd.hevc [--encoder auto|libx265|hevc_nvenc] [--cq 24] [--fraction 0.35] [--gop 120]
      [--preset slow] [--threads 4] [--ffmpeg ffmpeg] [--tmp FOLDER]
      hevc_nvenc encodes for an even quality (--cq: lower is better and larger; 0: a bit rate like libx265), libx265 for a bit rate
      (--fraction of the MPEG-1 video's)
  python tools/media/sfd_hevc.py GAME OUT [the same options]
      every .sfd below the folder GAME into the same place below OUT, each one checked before it gets its name; the ones that are
      there already are left alone
  python tools/media/sfd_hevc.py --check IN.sfd OUT.sfd.hevc [--psnr-every 30]
      what the game will see against IN.sfd, every table and check sum, and the H.265 pictures against ffmpeg's decode of the
      MPEG-1 ones (every Nth: PSNR; the numbers of both)

Needs ffmpeg with libx265 (or an NVIDIA GPU for hevc_nvenc), and Python's numpy and lz4. Never commit or share what it writes.
"""
import argparse
import bisect
import math
import mmap
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib

os.environ.setdefault('OPENBLAS_NUM_THREADS', '1')  # (its buffers for every thread are half a gigabyte, and nothing here uses them)
import lz4.block
import numpy as np

MAGIC = b'URSFDH02'
VERSION = 3
HEADER = struct.Struct('<8sIIQQIIQQIIQQIIIII')
HEADER_BYTES = 128
VIEW_BLOCK = 128 * 1024
TAG_BYTES = 10
TAG_MAGIC = bytes([0xA5, 0x5A, 0xC3])
QUANT_BYTE = 0x08  # quantiser_scale 1, extra_bit_slice 0
KEYFRAME = 0x80000000


def make_tag(movie_id, index):
    t = bytearray(TAG_MAGIC)
    for v in (movie_id, index):
        t += bytes([0x80 | ((v >> 14) & 0x7F), 0x80 | ((v >> 7) & 0x7F), 0x80 | (v & 0x7F)])
    t.append(0x80 | (sum(t[3:9]) & 0x7F))
    return bytes(t)


# ---- the program stream -----------------------------------------------------------------------------------------------------

def demux(d, sink):
    """The video stream's bytes to `sink`; returns where they lie in the file: [(stream offset, file offset, length)]."""
    n, i, at, runs = len(d), 0, 0, []
    while i + 4 <= n:
        if d[i:i + 3] != b'\x00\x00\x01':
            j = d.find(b'\x00\x00\x01', i + 1)
            if j < 0:
                break
            i = j
            continue
        sid = d[i + 3]
        if sid == 0xBA:
            i += 14 + (d[i + 13] & 7) if (d[i + 4] >> 6) == 1 else 12
            continue
        if sid < 0xBB:
            i += 4
            continue
        length = struct.unpack('>H', d[i + 4:i + 6])[0] + 6
        if 0xE0 <= sid <= 0xEF:
            p = i + 6
            while d[p] == 0xFF:
                p += 1
            if (d[p] >> 6) == 1:
                p += 2
            f = d[p] >> 4
            if f == 2:
                p += 5
            elif f == 3:
                p += 10
            elif d[p] == 0x0F:
                p += 1
            else:
                raise SystemExit(f'a video packet header at {i} this tool does not read')
            if i + length > p:
                runs.append((at, p, i + length - p))
                sink.write(d[p:i + length])
                at += i + length - p
        i += length
    return runs, at


def pictures(es):
    """The coded pictures, [(first slice start code, end of its slices, display index)], and the number of GOPs."""
    n = len(es)
    pics, gop_base, in_gop, gops, cur = [], 0, 0, 0, None

    def close(at):
        if cur and cur['slice0'] is not None and cur['end'] is None:
            cur['end'] = at

    s = es.find(b'\x00\x00\x01', 0)
    while s >= 0 and s + 3 < n:
        c = es[s + 3]
        if c == 0x00:
            close(s)
            cur = {'tref': (es[s + 4] << 2) | (es[s + 5] >> 6), 'base': gop_base, 'slice0': None, 'end': None}
            pics.append(cur)
            in_gop += 1
        elif c <= 0xAF:
            if cur and cur['slice0'] is None:
                cur['slice0'] = s
        else:
            close(s)
            if c == 0xB8:  # a GOP: its pictures' temporal references count from the pictures before it
                gop_base += in_gop
                in_gop = 0
                gops += 1
        s = es.find(b'\x00\x00\x01', s + 3)
    close(n)
    out = [(q['slice0'], q['end'], q['base'] + q['tref']) for q in pics]
    if any(a is None for a, _, _ in out):
        raise SystemExit('a picture without slices')
    if sorted(x[2] for x in out) != list(range(len(out))):
        raise SystemExit('the display indices are not 0..N-1 (an unexpected GOP structure)')
    return out, gops


class Runs:
    def __init__(self, runs):
        self.runs, self.keys = runs, [r[0] for r in runs]

    def to_file(self, off, length):
        """The file ranges of the stream's bytes [off, off + length)."""
        k, out = bisect.bisect_right(self.keys, off) - 1, []
        while length > 0 and k < len(self.runs):
            e0, f0, ln = self.runs[k]
            a, b = max(off, e0), min(off + length, e0 + ln)
            if a < b:
                out.append((f0 + a - e0, b - a))
                length -= b - a
                off = b
            k += 1
        return out


# ---- H.265 --------------------------------------------------------------------------------------------------------------------

def tool(ffmpeg, name):
    folder, base = os.path.split(ffmpeg)
    return os.path.join(folder, base.replace('ffmpeg', name))


def low_priority():
    return {'creationflags': subprocess.BELOW_NORMAL_PRIORITY_CLASS} if os.name == 'nt' else {'preexec_fn': lambda: os.nice(10)}


def probe(ffmpeg, path):
    out = subprocess.run([tool(ffmpeg, 'ffprobe'), '-v', 'error', '-select_streams', 'v:0', '-show_entries',
                          'stream=width,height,avg_frame_rate', '-of', 'csv=p=0', path],
                         capture_output=True, text=True, timeout=600).stdout.strip().split(',')
    num, den = out[2].split('/')
    return int(out[0]), int(out[1]), float(num) / float(den)


def has_nvenc(ffmpeg):
    """Whether this PC has a graphics chip that encodes H.265 (NVIDIA): 35 s of a movie in 10 s instead of minutes, 1 dB worse."""
    p = subprocess.run([ffmpeg, '-hide_banner', '-loglevel', 'error', '-nostdin', '-f', 'lavfi', '-i', 'color=black:s=1280x720:r=30:d=0.2',
                        '-c:v', 'hevc_nvenc', '-f', 'null', '-'], capture_output=True)
    return p.returncode == 0


def encode(ffmpeg, src, dst, encoder, preset, bitrate, gop, threads, cq, most):
    if encoder == 'libx265':
        pool = f':pools={threads}:frame-threads={max(1, min(threads, 3))}' if threads else ''
        enc = ['-c:v', 'libx265', '-preset', preset, '-b:v', str(bitrate), '-x265-params',
               f'bframes=0:keyint={gop}:min-keyint={gop}:scenecut=0:open-gop=0:repeat-headers=1:aud=1:info=0:log-level=error' + pool]
    else:
        # An even quality: with a bit rate alone, this game's opening had 2 dB less in its hardest scenes at the same size.
        rate = ['-cq', str(cq), '-b:v', '0', '-maxrate', str(most), '-bufsize', str(most * 2)] if cq else ['-b:v', str(bitrate), '-maxrate', str(bitrate * 2)]
        enc = ['-c:v', 'hevc_nvenc', '-preset', 'p7', '-tune', 'hq', '-rc', 'vbr', *rate, '-multipass', 'fullres', '-rc-lookahead', '32',
               '-spatial_aq', '1', '-temporal_aq', '1', '-bf', '0', '-g', str(gop), '-forced-idr', '1', '-no-scenecut', '1',
               '-bsf:v', 'hevc_metadata=aud=insert']
    cmd = [ffmpeg, '-hide_banner', '-loglevel', 'error', '-nostdin', '-y', '-threads', str(max(1, threads // 2) if threads else 0),
           '-i', src, '-map', '0:v:0', '-an', '-fps_mode', 'passthrough', '-pix_fmt', 'yuv420p', *enc, '-f', 'hevc', dst]
    p = subprocess.run(cmd, capture_output=True, text=True, **low_priority())
    if p.returncode:
        raise SystemExit('ffmpeg failed: ' + p.stderr[-2000:])


def access_units(stream):
    """An Annex B H.265 stream cut at its access unit delimiters: [(start, end, keyframe)]."""
    aus, start, key = [], None, False
    p = stream.find(b'\x00\x00\x01', 0)
    while p >= 0:
        kind = (stream[p + 3] >> 1) & 0x3F
        if kind == 35:  # the delimiter
            s = p - 1 if p > 0 and stream[p - 1] == 0 else p
            if start is not None:
                aus.append((start, s, key))
            start, key = s, False
        elif 16 <= kind <= 21:
            key = True
        p = stream.find(b'\x00\x00\x01', p + 3)
    if start is not None:
        aus.append((start, len(stream), key))
    return aus


# ---- the .hevc file ------------------------------------------------------------------------------------------------------------

def view_plan(runs, pics):
    """What changes in the file the game sees: `zero` ranges, `quant` bytes and the tags (file offset, picture, parts)."""
    zero, quant, tags = [], [], []
    for s0, end, disp in pics:
        if end - (s0 + 4) < 1 + TAG_BYTES:
            raise SystemExit('a picture too small for a tag (not handled)')
        quant.append(runs.to_file(s0 + 4, 1)[0][0])
        parts = runs.to_file(s0 + 5, TAG_BYTES)
        if len(parts) > 2:
            raise SystemExit('a tag in more than two packets (not handled)')
        second = parts[1][0] - parts[0][0] if len(parts) == 2 else 0
        if second > 0xFFFF:
            raise SystemExit('a tag whose halves lie too far apart (not handled)')
        tags.append((parts[0][0], disp, parts[0][1], second))
        zero += runs.to_file(s0 + 5, end - (s0 + 5))
    return zero, quant, tags


def view_blocks(d, zero, quant):
    """The game's view of the file without the tags, block by block."""
    zi = qi = 0
    for at in range(0, len(d), VIEW_BLOCK):
        end = min(at + VIEW_BLOCK, len(d))
        b = bytearray(d[at:end])
        while zi < len(zero):
            off, ln = zero[zi]
            if off >= end:
                break
            a, z = max(off, at), min(off + ln, end)
            if a < z:
                b[a - at:z - at] = bytes(z - a)
            if off + ln > end:
                break
            zi += 1
        while qi < len(quant) and quant[qi] < end:
            b[quant[qi] - at] = QUANT_BYTE
            qi += 1
        yield bytes(b)


def write(dst, d, zero, quant, tags, stream, aus, width, height, fps):
    n = len(d)
    blocks = (n + VIEW_BLOCK - 1) // VIEW_BLOCK
    index_at = HEADER_BYTES
    tags_at = index_at + 8 * blocks
    frames_at = tags_at + 16 * len(tags)
    blocks_at = frames_at + 16 * len(aus)
    index, at = [], blocks_at
    part = dst + '.part'
    with open(part, 'wb') as f:
        f.write(bytes(blocks_at))
        for b in view_blocks(d, zero, quant):
            packed = lz4.block.compress(b, mode='high_compression', compression=12, store_size=False)
            data = packed if len(packed) < len(b) else b
            f.write(data)
            index += (len(data), zlib.crc32(data))
            at += len(data)
        view_bytes = at - blocks_at
        frames = bytearray()
        for a, z, key in aus:
            data = stream[a:z]
            f.write(data)
            frames += struct.pack('<QII', at, len(data) | (KEYFRAME if key else 0), zlib.crc32(data))
            at += len(data)
        tables = struct.pack(f'<{2 * blocks}I', *index) + b''.join(struct.pack('<QIHH', *t) for t in tags) + bytes(frames)
        head = HEADER.pack(MAGIC, VERSION, 1, n, at, VIEW_BLOCK, blocks, index_at, blocks_at, len(tags), len(aus), tags_at,
                           frames_at, width, height, int(round(fps * 1000)), zlib.crc32(tables), 0)
        head = head + bytes(HEADER_BYTES - 4 - len(head))
        f.seek(0)
        f.write(head + struct.pack('<I', zlib.crc32(head)) + tables)
    os.replace(part, dst)
    return at, view_bytes, len(tables)


def read(path):
    with open(path, 'rb') as f:
        b = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    head = b[:HEADER_BYTES]
    if head[:8] != MAGIC or zlib.crc32(head[:-4]) != struct.unpack('<I', head[-4:])[0]:
        raise SystemExit('not a .hevc movie of this port, or a damaged one')
    (_, version, codec, size, total, block, blocks, index_at, blocks_at, ntags, nframes, tags_at, frames_at, w, h, fps, crc,
     _) = HEADER.unpack(head[:HEADER.size])
    if version not in (VERSION, 4) or codec != 1 or total != len(b):
        raise SystemExit('an unknown version, or a file cut short')
    if zlib.crc32(b[index_at:blocks_at]) != crc:
        raise SystemExit('its tables are damaged')
    index = list(struct.iter_unpack('<II', b[index_at:tags_at]))
    tags = [struct.unpack('<QIHH', b[tags_at + 16 * i:tags_at + 16 * i + 16]) for i in range(ntags)]
    frames = [struct.unpack('<QII', b[frames_at + 16 * i:frames_at + 16 * i + 16]) for i in range(nframes)]
    return dict(b=b, size=size, block=block, blocks_at=blocks_at, index=index, tags=tags, frames=frames, w=w, h=h, fps=fps / 1000)


def synthesize(o, movie_id, sink):
    """The file as the port shows it to the game."""
    at, pos, ti = o['blocks_at'], 0, 0
    pieces = []  # the tags' pieces: (file offset, bytes)
    for off, disp, first, second in o['tags']:
        t = make_tag(movie_id, disp)
        pieces.append((off, t[:first]))
        if first < TAG_BYTES:
            pieces.append((off + second, t[first:]))
    pieces.sort()
    carry = []
    for stored, crc in o['index']:
        length = min(o['block'], o['size'] - pos)
        data = o['b'][at:at + stored]
        if zlib.crc32(data) != crc:
            raise SystemExit(f'the block at byte {at} is damaged')
        b = bytearray(data if stored == length else lz4.block.decompress(data, uncompressed_size=length))
        for off, t in carry:
            b[off - pos:off - pos + len(t)] = t
        carry = []
        while ti < len(pieces) and pieces[ti][0] < pos + length:
            off, t = pieces[ti]
            keep = min(len(t), pos + length - off)
            b[off - pos:off - pos + keep] = t[:keep]
            if keep < len(t):
                carry.append((off + keep, t[keep:]))
            ti += 1
        sink.write(b)
        at += stored
        pos += length


# ---- comparing pictures ----------------------------------------------------------------------------------------------------------

def yuv_frames(ffmpeg, path, w, h, fmt=None):
    cmd = [ffmpeg, '-hide_banner', '-loglevel', 'error', '-nostdin', '-threads', '2']
    if fmt:
        cmd += ['-f', fmt]
    cmd += ['-i', path, '-map', '0:v:0', '-fps_mode', 'passthrough', '-pix_fmt', 'yuv420p', '-f', 'rawvideo', '-']
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, **low_priority())
    fs = w * h * 3 // 2
    try:
        while True:
            b = p.stdout.read(fs)
            if len(b) < fs:
                break
            yield b
    finally:
        p.stdout.close()
        p.kill()
        p.wait()


def psnr(a, b):
    e = np.mean((a.astype(np.float32) - b.astype(np.float32)) ** 2)
    return 99.0 if e == 0 else 10 * math.log10(255.0 ** 2 / e)


def check(a, d, es, runs, pics):
    o = read(a.dst)
    bad_frames = sum(1 for off, size, crc in o['frames'] if zlib.crc32(o['b'][off:off + (size & ~KEYFRAME)]) != crc)
    with tempfile.TemporaryDirectory(dir=a.tmp) as tmp:
        view_path = os.path.join(tmp, 'view')
        with open(view_path, 'wb') as f:
            synthesize(o, 77, f)
        view = np.memmap(view_path, np.uint8, 'r')
        if len(view) != len(d):
            raise SystemExit('the size differs')
        dv, outside, at = np.frombuffer(d, np.uint8), 0, 0
        zero, quant, _ = view_plan(runs, pics)
        for off, ln in sorted(zero + [(q, 1) for q in quant]):  # everything between the slice data must be the file's own
            outside += int(np.count_nonzero(dv[at:off] != view[at:off]))
            at = off + ln
        outside += int(np.count_nonzero(dv[at:] != view[at:]))
        with open(os.path.join(tmp, 'es'), 'wb') as f, open(view_path, 'rb') as v:
            m = mmap.mmap(v.fileno(), 0, access=mmap.ACCESS_READ)
            demux(m, f)
        with open(os.path.join(tmp, 'es'), 'rb') as f:
            es_v = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
            bad = sum(1 for s0, end, disp in pics if es_v[s0:s0 + 5] != es[s0:s0 + 4] + bytes([QUANT_BYTE]) or
                      es_v[s0 + 5:s0 + 5 + TAG_BYTES] != make_tag(77, disp) or any(es_v[s0 + 5 + TAG_BYTES:end]))
            es_v.close()
        m.close()
        del view
        print(f'  the game\'s view: {len(d)} bytes, {outside} outside the pictures differ; {len(pics)} pictures, {bad} tags wrong; '
              f'H.265 frames with a wrong check sum: {bad_frames}')
        hv = os.path.join(tmp, 'v.hevc')
        with open(hv, 'wb') as f:
            for off, size, _ in o['frames']:
                f.write(o['b'][off:off + (size & ~KEYFRAME)])
        vals, both = [], 0
        ref, got = yuv_frames(a.ffmpeg, a.src, o['w'], o['h']), yuv_frames(a.ffmpeg, hv, o['w'], o['h'], 'hevc')
        for r, g in zip(ref, got):
            if both % a.psnr_every == 0:
                y = o['w'] * o['h']
                vals.append((psnr(np.frombuffer(r[:y], np.uint8), np.frombuffer(g[:y], np.uint8)), both))
            both += 1
        more = (sum(1 for _ in ref), sum(1 for _ in got))
    v = [x for x, _ in vals]
    print(f'  pictures: {both} in both, {more[0]} more in the MPEG-1, {more[1]} more in the H.265, {len(o["frames"])} in the table; '
          f'PSNR (Y) of every {a.psnr_every}th: mean {np.mean(v):.2f} dB, lowest {min(vals)[0]:.2f} dB (picture {min(vals)[1]})')
    return outside == 0 and bad == 0 and bad_frames == 0 and more == (0, 0) and both == len(pics) == len(o['frames'])


def folder(a):
    names = sorted(os.path.relpath(os.path.join(at, n), a.src) for at, _, files in os.walk(a.src) for n in files if n.lower().endswith('.sfd'))
    before = after = 0
    failed = []
    for i, name in enumerate(names):
        src, dst = os.path.join(a.src, name), os.path.join(a.dst, name) + '.hevc'
        if not os.path.exists(dst):
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            part = dst + '.part'
            tool = [sys.executable, os.path.abspath(__file__), src, part, '--ffmpeg', a.ffmpeg]
            if a.tmp:
                tool += ['--tmp', a.tmp]
            make = tool + ['--cq', str(a.cq), '--fraction', str(a.fraction), '--gop', str(a.gop), '--encoder', a.encoder, '--preset', a.preset, '--threads', str(a.threads)]
            if subprocess.run(make).returncode or subprocess.run(tool + ['--check', '--psnr-every', str(a.psnr_every)]).returncode:
                failed.append(name)
                if os.path.exists(part):
                    os.remove(part)
                continue
            os.replace(part, dst)
        before += os.path.getsize(src)
        after += os.path.getsize(dst)
    print(f'{len(names) - len(failed)} of {len(names)} movies: {before / 1e6:.1f} MB -> {after / 1e6:.1f} MB' +
          (f'; not made: {", ".join(failed)}' if failed else ''))
    return 1 if failed else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('src')
    ap.add_argument('dst')
    ap.add_argument('--fraction', type=float, default=0.35, help='the H.265 bit rate as a part of the MPEG-1 video\'s')
    ap.add_argument('--cq', type=int, default=24, help='the constant quality of hevc_nvenc, 0: --fraction instead')
    ap.add_argument('--gop', type=int, default=120)
    ap.add_argument('--encoder', default='auto', choices=['auto', 'libx265', 'hevc_nvenc'],
                    help='auto: hevc_nvenc where there is one, else libx265')
    ap.add_argument('--preset', default='slow')
    ap.add_argument('--threads', type=int, default=4, help='0: as many as the encoder likes')
    ap.add_argument('--ffmpeg', default=shutil.which('ffmpeg') or 'C:/ffmpeg/ffmpeg.exe')
    ap.add_argument('--tmp', default=None, help='a folder with room for the video stream')
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--psnr-every', type=int, default=30)
    a = ap.parse_args()
    if a.encoder == 'auto' and not a.check:
        a.encoder = 'hevc_nvenc' if has_nvenc(a.ffmpeg) else 'libx265'
    if os.path.isdir(a.src):
        sys.exit(folder(a))
    a.tmp = a.tmp or os.path.dirname(os.path.abspath(a.dst))
    started = time.time()
    with tempfile.TemporaryDirectory(dir=a.tmp) as tmp, open(a.src, 'rb') as sf:
        d = mmap.mmap(sf.fileno(), 0, access=mmap.ACCESS_READ)
        es_path = os.path.join(tmp, 'es')
        with open(es_path, 'wb') as f:
            runs, video_bytes = demux(d, f)
        runs = Runs(runs)
        with open(es_path, 'rb') as ef:
            es = mmap.mmap(ef.fileno(), 0, access=mmap.ACCESS_READ)
            pics, gops = pictures(es)
            if a.check:
                ok = check(a, d, es, runs, pics)
                es.close()
                print(f'{os.path.basename(a.dst)}: {"good" if ok else "BAD"} ({time.time() - started:.0f} s)', flush=True)
                sys.exit(0 if ok else 1)
            es.close()
        zero, quant, tags = view_plan(runs, pics)
        width, height, fps = probe(a.ffmpeg, a.src)
        seconds = len(pics) / fps
        bitrate = int(video_bytes * 8 / seconds * a.fraction)
        h265 = os.path.join(tmp, 'v.hevc')
        encode(a.ffmpeg, a.src, h265, a.encoder, a.preset, bitrate, a.gop, a.threads, a.cq, int(video_bytes * 8 / seconds * 0.9))
        with open(h265, 'rb') as hf:
            stream = mmap.mmap(hf.fileno(), 0, access=mmap.ACCESS_READ)
            aus = access_units(stream)
            if len(aus) != len(pics):
                raise SystemExit(f'{len(aus)} H.265 frames for {len(pics)} pictures')
            if not aus[0][2]:
                raise SystemExit('the first H.265 frame is not a keyframe')
            total, view_bytes, table_bytes = write(a.dst, d, zero, quant, tags, stream, aus, width, height, fps)
            h265_bytes = len(stream)
            stream.close()
        size = len(d)
        d.close()
    print(f'{os.path.basename(a.src)}: {width}x{height}, {len(pics)} pictures, {gops} GOPs, {seconds:.1f} s; {size / 1e6:.2f} MB -> '
          f'{total / 1e6:.2f} MB ({100 * total / size:.1f} %): H.265 {h265_bytes / 1e6:.2f} MB at '
          f'{h265_bytes * 8 / seconds / 1e6:.2f} Mbit/s (MPEG-1 {video_bytes * 8 / seconds / 1e6:.2f}), the rest of the file '
          f'{view_bytes / 1e6:.2f} MB, tables {table_bytes / 1e3:.0f} KB; {a.encoder}, {time.time() - started:.0f} s', flush=True)


if __name__ == '__main__':
    main()
