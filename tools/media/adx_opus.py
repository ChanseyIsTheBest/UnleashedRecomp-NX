#!/usr/bin/env python3
"""Makes NAME.adxo from a file NAME of the game that holds CRI ADX sounds (.csb: the music in memory and the voice banks; .cpk: the streamed
music and voices), with the sounds as Opus.

The game sees NAME as it was, byte for byte the same size: its tables, the ADX headers and the end marks are kept; each ADX block (18 bytes:
32 samples of a channel) is a tag that names the sound and the block's place in it. The port (UnleashedRecomp/media/sound_file.h,
patches/sound_opus_patches.cpp) finds the tags where the game's ADX decoder starts on them and gives the samples from the Opus instead.

The idea and the tag are from Sonic Adventure 2's port on the renut ultimate base (its tools/adx_opus_lib.mjs and rex/filesystem/adx_opus.h;
GPL-3.0; after Culdcept Saga's port), and so is the filter between 32 and 48 kHz. The container is this port's own, for sounds that are
decoded ahead of time and that loop: a piece that loops is encoded with the end of the loop before its start and its start after its
end, so that the decoder comes to the first sample as if it had played the loop before.

  python tools/media/adx_opus.py IN OUT.adxo [--stereo 128] [--mono 64] [--ffmpeg ffmpeg]     (kbit/s)
  python tools/media/adx_opus.py GAME OUT [the same options]
      every file below the folder GAME that holds ADX into the same place below OUT; the ones that are there already are left alone
  python tools/media/adx_opus.py --check IN OUT.adxo
      what the game will see against IN, and every check sum

While it encodes, every sound is decoded again and compared with the ADX's: its delay must be 0, and its level within 0.5 dB.
Needs ffmpeg with libopus, and Python's numpy. Never commit or share what it writes.
"""
import argparse
import functools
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
import numpy as np

MAGIC = b'URADXO01'
VERSION = 1
HEADER = struct.Struct('<8sIIQQQQQQII')  # magic, version, streams, size, total, streams at, stored at, stored bytes, data at, CRC, 0
HEADER_BYTES = 128
STREAM = struct.Struct('<QIHHIIQIIII')
STREAM_BYTES = 64
BLOCK_BYTES = 18
BLOCK_SAMPLES = 32
OPUS_RATE = 48000
PACKET = 960
LEAD = 3840  # 48 kHz samples of a loop's end before its start: 80 ms, by when Opus has forgotten where it started
MARGIN = 64  # samples at the sound's own rate beyond both ends, for the filter
SHORTEST = 0.25  # seconds: shorter pieces stay ADX

LOW = dict(creationflags=getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0)) if os.name == 'nt' else {}


# ---- the game's files ------------------------------------------------------------------------------------------------------------------

class Piece:
    """One ADX in the file."""
    def __init__(self, b, at, loops):
        self.at, self.loops = at, loops
        self.start = at + struct.unpack('>H', b[at + 2:at + 4])[0] + 4
        self.channels = b[at + 7]
        self.rate, self.samples = struct.unpack('>II', b[at + 8:at + 16])
        self.cutoff = struct.unpack('>H', b[at + 16:at + 18])[0]
        self.next = None  # the piece that follows at its end


def pieces_of(b):
    """The ADX pieces of the file's sounds: CRI's 'AAX' tables hold one or two each (what plays first, what then loops)."""
    out = []
    p = b.find(b'@UTF')
    while p >= 0:
        base = p + 8
        size = struct.unpack('>I', b[p + 4:p + 8])[0]
        end = base + size
        if end > len(b):
            p = b.find(b'@UTF', p + 4)
            continue
        _, rows_at, strings_at, data_at, name_at, columns, row_bytes, rows = struct.unpack('>HHIIIHHI', b[base:base + 24])
        if b[base + strings_at + name_at:base + strings_at + name_at + 4] != b'AAX\0':
            p = b.find(b'@UTF', p + 4)
            continue
        # The columns are "data" (offset, length) and "lpflg", in the rows.
        kinds, q = [], base + 24
        for _ in range(columns):
            flag, name = b[q], struct.unpack('>I', b[q + 1:q + 5])[0]
            q += 5
            s = base + strings_at + name
            kinds.append((b[s:b.find(b'\0', s)].decode('ascii'), flag >> 4, flag & 15))
        width = {0: 1, 1: 1, 2: 2, 3: 2, 4: 4, 5: 4, 10: 4, 11: 8}
        if any(storage != 5 or kind not in width for _, storage, kind in kinds):
            raise SystemExit(f'an AAX table of another kind at {p}')
        table = []
        for r in range(rows):
            q, row = base + rows_at + r * row_bytes, {}
            for name, _, kind in kinds:
                row[name] = b[q:q + width[kind]]
                q += width[kind]
            at, length = struct.unpack('>II', row['data'])
            piece = Piece(b, base + data_at + at, int.from_bytes(row['lpflg'], 'big') != 0)
            head = b[piece.at:piece.at + 20]
            if head[:2] != b'\x80\0' or head[4:7] != b'\x03\x12\x04' or head[19] != 0 or piece.channels not in (1, 2):
                raise SystemExit(f'a sound that is not plain ADX at {piece.at}')
            piece.end = piece.at + length
            table.append(piece)
        for i, piece in enumerate(table):
            piece.next = piece if piece.loops else table[i + 1] if i + 1 < len(table) else None
        out += table
        p = b.find(b'@UTF', end)
    for piece in out:
        frame = BLOCK_BYTES * piece.channels
        whole = (min(piece.end, len(b)) - piece.start) // frame
        fields = np.frombuffer(b, np.uint8, whole * frame, piece.start).reshape(whole, piece.channels, BLOCK_BYTES)[:, :, 0]
        ends = np.flatnonzero((fields & 0x80).any(axis=1))
        piece.blocks = int(ends[0]) if len(ends) else whole
    return out


@functools.lru_cache(maxsize=None)
def coefficients(cutoff, rate):
    a = np.sqrt(2.0) - np.cos(2 * np.pi * cutoff / rate)
    b = np.sqrt(2.0) - 1
    c = (a - np.sqrt((a + b) * (a - b))) / b
    return int(np.rint(np.float32(c * 8192))), int(np.rint(np.float32(-(c * c) * 4096)))


def decode_adx(b, piece):
    """What the game's decoder gives for the piece's blocks (it does not round): float32 [channel][sample], 1.0 = 32768."""
    c1, c2 = (c / 4096 for c in coefficients(piece.cutoff, piece.rate))
    n = piece.blocks
    raw = np.frombuffer(b, np.uint8, n * piece.channels * BLOCK_BYTES, piece.start).reshape(n, piece.channels, BLOCK_BYTES)
    taps = np.zeros(1024)
    s1 = s2 = 0.0
    for i in range(len(taps)):
        s = (i == 0) + c1 * s1 + c2 * s2
        taps[i] = s
        s1, s2 = s, s1
    size = 1 << 17
    step = size - len(taps)
    taps_f = np.fft.rfft(taps, size)
    out = []
    for c in range(piece.channels):
        scale = (((raw[:, c, 0].astype(np.int32) << 8) | raw[:, c, 1]) & 0x1FFF) + 1
        data = raw[:, c, 2:]
        nibbles = np.empty((n, BLOCK_SAMPLES), np.int8)
        nibbles[:, 0::2] = data.astype(np.int8) >> 4
        nibbles[:, 1::2] = (data << 4).astype(np.int8) >> 4
        x = (nibbles * scale[:, None]).astype(np.float64).ravel()
        y = np.zeros(len(x) + size)
        for at in range(0, len(x), step):
            y[at:at + size] += np.fft.irfft(np.fft.rfft(x[at:at + step], size) * taps_f, size)
        out.append((y[:len(x)] / 32768).astype(np.float32))
    return np.stack(out) if n else np.zeros((piece.channels, 0), np.float32)


# ---- between the rates (the same filter as the port's, media/sound_player.cpp; Sonic Adventure 2's) -------------------------------------

@functools.lru_cache(maxsize=None)
def filter_taps(rate, to):
    g = np.gcd(rate, to)
    num, den = int(rate // g), int(to // g)
    scale = min(1.0, to / rate)
    fc = 0.97 * scale
    half = int(np.ceil(16 / scale))
    first = half - 1
    d = np.arange(2 * half)[None, :] - first - np.arange(den)[:, None] / den
    x = d / (half + 1)
    w = np.where(np.abs(x) >= 1, 0, np.i0(8.0 * np.sqrt(np.maximum(0, 1 - x * x)))) / np.i0(8.0)
    rows = fc * np.sinc(fc * d) * w
    return num, den, first, (rows / rows.sum(axis=1, keepdims=True)).astype(np.float64)


def resample(x, rate, to):
    """[channel][sample] at `rate` -> at `to`, output sample n at the time of input sample n * rate / to."""
    if rate == to:
        return x
    num, den, first, rows = filter_taps(rate, to)
    count = x.shape[1] * den // num
    out = np.zeros((x.shape[0], count), np.float32)
    pad = rows.shape[1] + 2
    padded = np.pad(x.astype(np.float64), ((0, 0), (pad, pad)))
    for p in range(den):
        n = np.arange(p, count, den)
        # Output n = m * den + p is at input m * num + p * num / den.
        k = n * num // den
        phase = int(p * num % den)
        for c in range(x.shape[0]):
            acc = np.zeros(len(n))
            for j in range(rows.shape[1]):
                acc += rows[phase, j] * padded[c, k - first + j + pad]
            out[c, p::den] = acc
    return out


# ---- Opus ---------------------------------------------------------------------------------------------------------------------------------

def ogg_packets(o):
    packets, part, at = [], b'', 0
    while at + 27 <= len(o):
        if o[at:at + 4] != b'OggS':
            raise SystemExit('ffmpeg gave something that is not Ogg')
        n = o[at + 26]
        lacing = o[at + 27:at + 27 + n]
        p = at + 27 + n
        for v in lacing:
            part += o[p:p + v]
            p += v
            if v < 255:
                packets.append(part)
                part = b''
        at = p
    return packets


def ffmpeg(a, args):
    p = subprocess.run([a.ffmpeg, '-hide_banner', '-loglevel', 'error', '-nostdin', '-y', '-threads', '1', '-filter_threads', '1', *args],
                       capture_output=True, **LOW)
    if p.returncode:
        raise SystemExit('ffmpeg failed: ' + p.stderr.decode(errors='replace')[-2000:])


def encode(a, sounds):
    """sounds: [([channel][sample] at 48 kHz, how many of them come before the sound, kbit/s)], in one run of ffmpeg. For each its packets, how many
    decoded samples come before the sound, and what ffmpeg decodes them to again."""
    with tempfile.TemporaryDirectory(dir=os.path.dirname(os.path.abspath(a.dst))) as tmp:
        def name(i, kind):
            return os.path.join(tmp, f'{i}.{kind}')
        inputs, outputs, back_in, back_out = [], [], [], []
        for i, (x, _, kbits) in enumerate(sounds):
            np.ascontiguousarray(x.T).astype('<f4').tofile(name(i, 'in'))
            inputs += ['-f', 'f32le', '-ar', '48000', '-ac', str(x.shape[0]), '-i', name(i, 'in')]
            outputs += ['-map', f'{i}:a', '-c:a', 'libopus', '-b:a', f'{kbits}k', '-vbr', 'on', '-compression_level', '10', '-application', 'audio',
                        '-frame_duration', '20', '-f', 'ogg', name(i, 'ogg')]
            back_in += ['-i', name(i, 'ogg')]
            back_out += ['-map', f'{i}:a', '-f', 'f32le', '-ar', '48000', name(i, 'out')]
        ffmpeg(a, inputs + outputs)
        ffmpeg(a, back_in + back_out)
        made = []
        for i, (x, lead, _) in enumerate(sounds):
            with open(name(i, 'ogg'), 'rb') as f:
                packets = ogg_packets(f.read())
            if packets[0][:8] != b'OpusHead' or packets[0][9] != x.shape[0]:
                raise SystemExit('ffmpeg gave no Opus')
            made.append((packets[2:], struct.unpack('<H', packets[0][10:12])[0] + lead, np.fromfile(name(i, 'out'), '<f4').reshape(-1, x.shape[0]).T))
    return made


def compare(x, y, lead, count):
    """The decoded sound y against x: (delay in samples, level in dB, the difference below the sound in dB)."""
    y = y[:, lead:lead + count]
    x = x[:, lead:lead + count]
    if y.shape[1] != count:
        raise SystemExit(f'{y.shape[1]} of {count} samples decoded')
    level_x, level_y = np.sqrt(np.mean(x.astype(np.float64) ** 2)), np.sqrt(np.mean(y.astype(np.float64) ** 2))
    if level_x < 1e-4:
        return 0, 0.0, 0.0
    # The loudest second's lag.
    size = min(count, 48000)
    at = int(np.argmax([np.sum(x[0, i:i + size] ** 2) for i in range(0, max(1, count - size + 1), size)])) * size
    fx, fy = np.fft.rfft(x[0, at:at + size], 2 * size), np.fft.rfft(y[0, at:at + size], 2 * size)
    corr = np.fft.irfft(fy * np.conj(fx))
    lag = int(np.argmax(corr))
    noise = np.sqrt(np.mean((x.astype(np.float64) - y) ** 2))
    return lag if lag < size else lag - 2 * size, 20 * np.log10(level_y / level_x), 20 * np.log10(max(noise, 1e-9) / level_x)


def off(judged):
    return judged[0] != 0 or abs(judged[1]) > 0.5


def prepare(piece, sounds):
    """What the encoder gets for a piece, at 48 kHz: how much of it comes before the sound, and how long the sound is."""
    x = sounds(piece)
    n = x.shape[1]
    ratio = OPUS_RATE / piece.rate
    lead = LEAD if piece.loops else 0
    lead_own = int(round(lead / ratio))
    after = sounds(piece.next) if piece.next else None
    tail_own = int(np.ceil(2 * PACKET / ratio)) + MARGIN

    def cyclic(y, first, count):
        return y[:, np.arange(first, first + count) % y.shape[1]]
    before = cyclic(x, n - lead_own - MARGIN, lead_own + MARGIN) if piece.loops else np.zeros((x.shape[0], MARGIN), np.float32)
    if after is not None and after.shape[0] == x.shape[0] and after.shape[1] and piece.next.rate == piece.rate:
        tail = cyclic(after, 0, tail_own)
    else:
        tail = np.zeros((x.shape[0], tail_own), np.float32)
    whole = np.concatenate([before, x, tail], axis=1)
    if piece.rate != OPUS_RATE:
        # (the margin is a whole number of 48 kHz samples)
        whole = resample(whole, piece.rate, OPUS_RATE)
    whole = whole[:, int(round(MARGIN * ratio)):]
    count = int(np.ceil(n * ratio))
    return whole, lead, count


# ---- the tag and the container -------------------------------------------------------------------------------------------------------------

def make_tags(stream_id, channels, blocks):
    """All the tags of a sound: uint8 [blocks * channels][18]."""
    t = np.zeros((blocks, channels, BLOCK_BYTES), np.uint8)
    t[:, :, 0:3] = (0x7A, 0xD5, 0xC3)
    index = np.arange(blocks)[:, None]
    for i, shift in enumerate((14, 7, 0)):
        t[:, :, 3 + i] = 0x80 | ((stream_id >> shift) & 0x7F)
        t[:, :, 6 + i] = 0x80 | ((index >> shift) & 0x7F)
    t[:, :, 9] = 0x80 | np.arange(channels)[None, :]
    t[:, :, 10] = 0x80 | (t[:, :, 3:10].astype(np.uint32).sum(axis=2) & 0x7F)
    return t


def make(a):
    started = time.time()
    with open(a.src, 'rb') as f:
        b = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    every = sorted(pieces_of(b), key=lambda p: p.start)
    pieces = [p for p in every if p.blocks * BLOCK_SAMPLES >= SHORTEST * p.rate and p.blocks < 1 << 21]
    if not pieces:
        return None
    cache = {}

    def sounds(piece):
        if piece.at not in cache:
            while len(cache) > 1:
                cache.pop(next(iter(cache)))
            cache[piece.at] = decode_adx(b, piece)
        return cache[piece.at]
    index = {p.at: i for i, p in enumerate(pieces)}
    made, worst = [], [0, 0.0, -200.0]
    seconds = 0
    batch, results = [], []

    def flush():
        encoded = encode(a, [(x, lead, kbits) for x, lead, _, kbits in batch])
        for (x, lead, count, kbits), (packets, skip, y) in zip(batch, encoded):
            needed = (skip + count + 64 + PACKET - 1) // PACKET
            if len(packets) < needed or max(len(p) for p in packets) > 0xFFFF:
                raise SystemExit(f'{len(packets)} packets, {needed} needed')
            results.append((packets[:needed], skip, kbits, compare(x, y, lead, count)))
        batch.clear()
    for piece in pieces:
        kbits = a.stereo if piece.channels == 2 else a.mono if piece.rate > 32000 else a.mono * 3 // 4
        batch.append((*prepare(piece, sounds), kbits))
        if len(batch) == 32 or sum(x.size for x, *_ in batch) > 30_000_000:
            flush()
    if batch:
        flush()
    # Too quiet or too loud (short voices of 32 kHz, up to 1 dB): again with more bits. One that is no better stays ADX.
    again = [i for i, r in enumerate(results) if off(r[3])]
    if again:
        for i in again:
            batch.append((*prepare(pieces[i], sounds), min(256, results[i][2] * 2)))
        firsts, results = results, []
        flush()
        for i, r in zip(again, results):
            firsts[i] = None if off(r[3]) else r
        results = [r for r in firsts if r is not None]
        pieces = [p for p, r in zip(pieces, firsts) if r is not None]
        index = {p.at: i for i, p in enumerate(pieces)}
        if not pieces:
            return None
    for piece, (packets, skip, kbits, (lag, level, noise)) in zip(pieces, results):
        if off((lag, level)):
            print(f'  {os.path.basename(a.src)}, the sound at {piece.at} ({piece.blocks * 32 / piece.rate:.2f} s, {piece.channels} ch, {piece.rate} Hz): '
                  f'delay {lag}, level {level:+.2f} dB', flush=True)
        worst = [max(worst[0], abs(lag)), max(worst[1], abs(level)), max(worst[2], noise)]
        seconds += piece.blocks * 32 / piece.rate
        made.append((packets, skip, kbits))

    # What is not the blocks of a sound, as it is.
    stored, at = [], 0
    for piece in pieces:
        stored.append(b[at:piece.start])
        at = piece.start + piece.blocks * piece.channels * BLOCK_BYTES
    stored.append(b[at:])
    stored = b''.join(stored)
    streams_at = HEADER_BYTES
    stored_at = streams_at + STREAM_BYTES * len(pieces)
    data_at = stored_at + len(stored)
    streams, data, at = b'', [], data_at
    for piece, (packets, skip, kbits) in zip(pieces, made):
        table = b''.join(struct.pack('<HH', len(p), zlib.crc32(p) & 0xFFFF) for p in packets)
        follows = index.get(piece.next.at, -1) + 1 if piece.next else 0
        length = sum(len(p) for p in packets)
        streams += STREAM.pack(piece.start, piece.blocks, piece.channels, skip, piece.rate, len(packets), at, length, zlib.crc32(table), kbits,
                               follows).ljust(STREAM_BYTES, b'\0')
        data += [table, *packets]
        at += len(table) + length
    tables = streams + stored
    head = HEADER.pack(MAGIC, VERSION, len(pieces), len(b), at, streams_at, stored_at, len(stored), data_at, zlib.crc32(tables), 0)
    head = head.ljust(HEADER_BYTES - 4, b'\0')
    part = a.dst + '.part'
    with open(part, 'wb') as f:
        f.write(head + struct.pack('<I', zlib.crc32(head)) + tables)
        f.writelines(data)
    size = len(b)
    b.close()
    a.quiet = True
    if not check(argparse.Namespace(src=a.src, dst=part, quiet=True)):
        os.remove(part)
        raise SystemExit(f'{a.src}: the file made from it is not good')
    os.replace(part, a.dst)
    print(f'{os.path.basename(a.src)}: {len(pieces)} sounds of {len(every)}, {seconds:.1f} s; {size / 1e6:.3f} MB -> {at / 1e6:.3f} MB ({100 * at / size:.1f} %); '
          f'delay at most {worst[0]} samples, level within {worst[1]:.2f} dB, difference {worst[2]:.1f} dB at the most; {time.time() - started:.0f} s',
          flush=True)
    return worst[0] == 0 and worst[1] <= 0.5


def read(path):
    with open(path, 'rb') as f:
        b = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    head = b[:HEADER_BYTES]
    if head[:8] != MAGIC or zlib.crc32(head[:-4]) != struct.unpack('<I', head[-4:])[0]:
        raise SystemExit('not an .adxo of this port, or a damaged one')
    _, version, count, size, total, streams_at, stored_at, stored, data_at, crc, _ = HEADER.unpack(head[:HEADER.size])
    if version != VERSION or total != len(b):
        raise SystemExit('an unknown version, or a file cut short')
    if zlib.crc32(b[streams_at:data_at]) != crc:
        raise SystemExit('its tables are damaged')
    names = ('start', 'blocks', 'channels', 'skip', 'rate', 'packets', 'at', 'length', 'crc', 'kbits', 'next')
    streams = [dict(zip(names, STREAM.unpack(b[streams_at + i * STREAM_BYTES:streams_at + i * STREAM_BYTES + STREAM.size]))) for i in range(count)]
    return dict(b=b, size=size, streams=streams, stored=b[stored_at:stored_at + stored])


def synthesize(o, first_id, sink):
    """The file as the port shows it to the game, the sounds numbered from first_id on."""
    at = used = 0
    for i, s in enumerate(o['streams']):
        n = s['start'] - at
        sink.write(o['stored'][used:used + n])
        used += n
        sink.write(make_tags(first_id + i, s['channels'], s['blocks']).tobytes())
        at = s['start'] + s['blocks'] * s['channels'] * BLOCK_BYTES
    sink.write(o['stored'][used:])


def check(a):
    import io
    o = read(a.dst)
    with open(a.src, 'rb') as f:
        own = f.read()
    view = io.BytesIO()
    synthesize(o, 5, view)
    view = view.getbuffer()
    good, at, packets, bad = len(view) == len(own) == o['size'], 0, 0, 0
    for s in o['streams']:
        good = good and view[at:s['start']] == own[at:s['start']]
        at = s['start'] + s['blocks'] * s['channels'] * BLOCK_BYTES
        table = o['b'][s['at']:s['at'] + 4 * s['packets']]
        bad += zlib.crc32(table) != s['crc']
        p = s['at'] + len(table)
        for length, crc in struct.iter_unpack('<HH', table):
            bad += (zlib.crc32(o['b'][p:p + length]) & 0xFFFF) != crc
            p += length
        packets += s['packets']
        good = good and p == s['at'] + len(table) + s['length'] and s['packets'] * PACKET >= s['skip'] + s['blocks'] * 32 * OPUS_RATE // s['rate'] + 24
    good = good and view[at:] == own[at:] and bad == 0
    if not a.quiet:
        print(f'{os.path.basename(a.dst)}: {len(o["streams"])} sounds, {packets} packets, {bad} damaged; outside the sounds '
              f'{"the same bytes" if good else "NOT THE SAME"}: {"good" if good else "BAD"}', flush=True)
    return good


def folder(a):
    names = sorted(os.path.relpath(os.path.join(at, n), a.src) for at, _, files in os.walk(a.src) for n in files if n.lower().endswith(('.csb', '.cpk')))
    before = after = count = 0
    failed = []
    for name in names:
        src, dst = os.path.join(a.src, name), os.path.join(a.dst, name) + '.adxo'
        if not os.path.exists(dst):
            with open(src, 'rb') as f:
                if b'AAX\0' not in f.read():
                    continue
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            options = argparse.Namespace(**{**vars(a), 'src': src, 'dst': dst})
            try:
                made = make(options)
            except SystemExit as e:
                print(f'{name}: {e}', flush=True)
                made = False
            if made is None:
                continue
            if not made:
                failed.append(name)
        if os.path.exists(dst):
            count += 1
            before += os.path.getsize(src)
            after += os.path.getsize(dst)
    print(f'{count} files: {before / 1e6:.1f} MB -> {after / 1e6:.1f} MB' + (f'; look at: {", ".join(failed)}' if failed else ''))
    return 1 if failed else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('src')
    ap.add_argument('dst')
    ap.add_argument('--stereo', type=int, default=128, help='kbit/s')
    ap.add_argument('--mono', type=int, default=64, help='kbit/s at 48 kHz; three quarters of it at 32 kHz')
    ap.add_argument('--ffmpeg', default=shutil.which('ffmpeg') or 'C:/ffmpeg/ffmpeg.exe')
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    a.quiet = False
    if os.name == 'nt':
        import ctypes
        ctypes.windll.kernel32.SetPriorityClass(ctypes.c_void_p(-1), 0x4000)  # below normal
    if a.check:
        sys.exit(0 if check(a) else 1)
    if os.path.isdir(a.src):
        sys.exit(folder(a))
    made = make(a)
    if made is None:
        print(f'{os.path.basename(a.src)}: no ADX sounds')
    sys.exit(1 if made is False else 0)


if __name__ == '__main__':
    main()
