#!/usr/bin/env python3
"""Gives a movie NAME.hevc (made by sfd_hevc.py) its sound as Opus: CRI Sofdec's ADX streams, a fifth of the game's movies.

A movie has none, one or two sound streams (one a language), each a stereo ADX or an AIX: 5.1 as three ADX layers of two channels. Each stream
becomes one stereo Opus; a 5.1 one is folded as the port's own stereo output folds the game's six channels (UnleashedRecomp/apu/driver/
sdl2_driver.cpp): LAYERS below. The game sees the same file as before: the packs, the AIX packets and the ADX headers are kept, the first
layer's blocks are tags (adx_opus.py), and the other layers are silence. How it is written down: UnleashedRecomp/media/movie_file.h, and for
other tools docs/SWITCH-DEKO3D.md, "The movies' sound".

  python tools/media/sfd_sound.py IN.sfd IN.sfd.hevc OUT.sfd.hevc [--stereo 128] [--mono 64] [--ffmpeg ffmpeg]     (kbit/s)
      IN.sfd.hevc may be a file with or without Opus: its pictures are taken over as they are
  python tools/media/sfd_sound.py GAME HEVC OUT
      the same for every NAME.sfd below GAME whose NAME.sfd.hevc is in HEVC, in the same folders; what is in OUT already stays
  python tools/media/sfd_sound.py --check IN.sfd OUT.sfd.hevc
      every table and check sum, what the game will see against IN.sfd, and the tags' places
  python tools/media/sfd_sound.py --compare IN.sfd OUT.sfd.hevc
      the Opus against the fold of the game's own sound: delay, level, difference, and the peaks

  python tools/media/sfd_sound.py --dump IN.sfd audio_dump.f32 [C0]
      what the port's mixer gave (SwitchAudioDump), folded as the port's stereo output does, against the fold of the game's own sound

It works in pieces: 0.5 GB of memory at most for the longest movie (6 minutes, two streams of 5.1), and that movie's size once more on the disk for the
check.
Needs ffmpeg with libopus, and Python's numpy and lz4. Never commit or share what it writes.
"""
import argparse
import mmap
import os
import shutil
import struct
import sys
import tempfile
import time
import zlib

os.environ.setdefault('OPENBLAS_NUM_THREADS', '1')  # (its buffers for every thread are half a gigabyte, and nothing here uses them)
import lz4.block
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import adx_opus  # noqa: E402
import sfd_hevc  # noqa: E402

VERSION = 4
HEADER = struct.Struct('<IIQ')  # sounds, runs, the sounds' table: at 96 in the header
HEADER_AT = 96
RUN = struct.Struct('<QIHH')
REST = 0x8000
REST_CHANNEL = 2
SECTOR = 2048
FRAME = 2 * adx_opus.BLOCK_BYTES
PIECE = 1 << 15  # blocks in one go: 22 s
NEAR = 0.97  # of full scale: from here on a frame gets the third set of tags (the port's decoder may give a little more than this one)

# What each layer's two channels are, and what goes into the left and the right one.
# (front left and right; back left and right; centre and bass)
LAYERS = (((1, 0), (0, 1)), ((1, 0), (0, 1)), ((0.75, 0), (0.75, 0)))
REST_LAYER = 1  # the one that is heard as the first is: what is beyond full scale goes there


# ---- the game's sound streams ---------------------------------------------------------------------------------------------------------------

def coefficients(cutoff, rate):
    """ADXT's own (sub_8313E638): cut off where the other decoder of this game rounds."""
    f = np.float32
    a = f(f(np.sqrt(2.0)) - f(np.cos(np.float64(f(cutoff) * f(6.2831854820251465) / f(rate)))))
    b = f(f(np.sqrt(2.0)) - f(1.0))
    c = f((a - f(np.sqrt(f((a - b) * (a + b))))) / b)
    return int(f(c * f(8192))), int(f(f(c * c) * f(-4096)))


def packets(d):
    """The sound streams' packets: {stream: [(offset of the bytes in the file, how many)]}. None: they do not lie one to a sector."""
    out = {}
    for at in range(0, len(d) - 16, SECTOR):
        if d[at:at + 4] == b'\0\0\1\xB9':
            break
        if d[at:at + 4] != b'\0\0\1\xBA':
            return None
        i = at + 12
        while i + 6 <= min(at + SECTOR, len(d)) and d[i:i + 3] == b'\0\0\1' and d[i + 3] >= 0xBB:
            sid, length = d[i + 3], struct.unpack('>H', d[i + 4:i + 6])[0] + 6
            if 0xC0 <= sid <= 0xDF:
                if i != at + 12 or i + length > at + SECTOR:
                    return None
                p = i + 6
                while d[p] == 0xFF:
                    p += 1
                if (d[p] >> 6) == 1:
                    p += 2
                kind = d[p] >> 4
                p += 5 if kind == 2 else 10 if kind == 3 else 1
                out.setdefault(sid, []).append((p, i + length - p))
            i += length
    return out


class Layer:
    """One ADX of a stream: `parts` where its bytes lie in the stream."""
    def __init__(self, stream, parts):
        self.parts = parts
        b = self.bytes = b''.join(stream[at:at + n] for at, n in parts)
        if b[:2] != b'\x80\0' or b[4:7] != b'\x03\x12\x04':
            raise SystemExit('a sound that is not plain ADX')
        self.start = struct.unpack('>H', b[2:4])[0] + 4
        self.channels = b[7]
        self.rate, self.samples = struct.unpack('>II', b[8:16])
        self.cutoff = struct.unpack('>H', b[16:18])[0]
        if b[18] != 4 or b[19] != 0 or self.channels not in (1, 2) or self.rate != 48000:
            raise SystemExit(f'an ADX of a kind that is not known: version {b[18]}, flags {b[19]}, {self.channels} channels, {self.rate} Hz')
        frame = self.channels * adx_opus.BLOCK_BYTES
        whole = (len(b) - self.start) // frame
        marks = np.frombuffer(b, np.uint8, whole * frame, self.start).reshape(whole, self.channels, -1)[:, :, 0]
        ends = np.flatnonzero((marks & 0x80).any(axis=1))
        self.blocks = int(ends[0]) if len(ends) else whole

    def decode(self, first=0, count=None):
        """The blocks [first, first + count) as the game's decoder gives them: float32 [channel][sample]."""
        count = self.blocks - first if count is None else count
        lead = min(first, 32)  # (the decoder has forgotten what was 1,024 samples ago: adx_opus.decode_adx)
        part = argparse.Namespace(blocks=count + lead, channels=self.channels, cutoff=self.cutoff, rate=self.rate,
                                  start=self.start + (first - lead) * self.channels * adx_opus.BLOCK_BYTES)
        return np.clip(adx_opus.decode_adx(self.bytes, part)[:, lead * adx_opus.BLOCK_SAMPLES:], -1, 32767 / 32768)


def layers_of(stream):
    if stream[:4] != b'AIXF':
        return [Layer(stream, [(0, len(stream))])]
    parts, at = {}, 8 + struct.unpack('>I', stream[4:8])[0]
    while stream[at:at + 4] == b'AIXP':
        length = struct.unpack('>I', stream[at + 4:at + 8])[0]
        layer, count, used = struct.unpack('>BBH', stream[at + 8:at + 12])
        if used > length - 8 or layer >= count or count != len(LAYERS):
            raise SystemExit(f'an AIX packet of a kind that is not known at {at}')
        parts.setdefault(layer, []).append((at + 16, used))
        at += 8 + length
    if stream[at:at + 4] != b'AIXE' or sorted(parts) != list(range(len(LAYERS))):
        raise SystemExit('an AIX without its end')
    out = [Layer(stream, parts[i]) for i in range(len(LAYERS))]
    if any(x.channels != 2 or (x.blocks, x.start) != (out[0].blocks, out[0].start) for x in out):
        raise SystemExit('an AIX whose layers differ')
    return out


def fold(layers, first=0, count=None):
    """The stream's blocks [first, first + count) as the port's stereo output gives them, 1.0 for full scale (more is possible): float32
    [channel][sample]."""
    count = layers[0].blocks - first if count is None else count
    if len(layers) == 1:
        return layers[0].decode(first, count)
    out = np.zeros((2, count * adx_opus.BLOCK_SAMPLES), np.float32)
    for layer, ways in zip(layers, LAYERS):
        x = layer.decode(first, count)
        for side, way in enumerate(ways):
            for c, gain in enumerate(way):
                if gain:
                    out[side] += np.float32(gain) * x[c]
    return out


class Place:
    """From a layer's bytes to the file's."""
    def __init__(self, layer, stream_packets):
        starts = np.cumsum([0] + [n for _, n in stream_packets])
        cuts = []  # (in the layer, in the file, how many)
        own = k = 0
        for at, n in layer.parts:
            while n:
                while starts[k + 1] <= at:
                    k += 1
                take = min(n, int(starts[k + 1]) - at)
                cuts.append((own, stream_packets[k][0] + at - int(starts[k]), take))
                own, at, n = own + take, at + take, n - take
        self.cuts, self.keys = cuts, np.array([c[0] for c in cuts])

    def runs(self, first, count):
        """Where the bytes [first, first + count) of the layer lie: [(in the file, how many)]."""
        k = int(np.searchsorted(self.keys, first, 'right')) - 1
        while count > 0:
            own, at, n = self.cuts[k]
            skip = first - own
            take = min(count, n - skip)
            yield at + skip, take
            first, count, k = first + take, count - take, k + 1


# ---- the file --------------------------------------------------------------------------------------------------------------------------------

class Judge:
    """adx_opus.compare for sounds that are never in memory as a whole."""
    def __init__(self):
        self.x = self.y = self.noise = self.loudest = self.peak = self.peak_after = 0.0
        self.lag, self.over = 0, 0

    def add(self, x, y):
        self.x += float(np.sum(x.astype(np.float64) ** 2))
        self.y += float(np.sum(y.astype(np.float64) ** 2))
        self.noise += float(np.sum((x.astype(np.float64) - y) ** 2))
        self.over += int((np.abs(x) > 1).sum())
        self.peak, self.peak_after = max(self.peak, float(np.abs(x).max())), max(self.peak_after, float(np.abs(y).max()))
        # The loudest second's lag.
        for at in range(0, max(1, x.shape[1] - 47999), 48000):
            size = min(48000, x.shape[1])
            loud = float(np.sum(x[0, at:at + size] ** 2))
            if loud > self.loudest:
                self.loudest = loud
                fx, fy = np.fft.rfft(x[0, at:at + size], 2 * size), np.fft.rfft(y[0, at:at + size], 2 * size)
                lag = int(np.argmax(np.fft.irfft(fy * np.conj(fx))))
                self.lag = lag if lag < size else lag - 2 * size

    def result(self):
        if self.x < 1e-8:
            return 0, 0.0, 0.0
        return self.lag, 10 * np.log10(max(self.y, 1e-20) / self.x), 10 * np.log10(max(self.noise, 1e-20) / self.x)


def pieces(layers):
    for first in range(0, layers[0].blocks, PIECE):
        yield first, min(PIECE, layers[0].blocks - first)


def encode(a, layers, kbits):
    """The fold's packets, how many decoded samples come before it, how good it is, and the blocks near full scale or above."""
    channels = layers[0].channels
    with tempfile.TemporaryDirectory(dir=os.path.dirname(os.path.abspath(a.dst))) as tmp:
        raw, made, back = (os.path.join(tmp, n) for n in ('in', 'x.ogg', 'out'))
        with open(raw, 'wb') as f:
            for first, count in pieces(layers):
                np.ascontiguousarray(fold(layers, first, count).T).astype('<f4').tofile(f)
            f.write(bytes(2 * adx_opus.PACKET * 4 * channels))
        form = ['-f', 'f32le', '-ar', '48000']
        adx_opus.ffmpeg(a, [*form, '-ac', str(channels), '-i', raw, '-c:a', 'libopus', '-b:a', f'{kbits}k', '-vbr', 'on', '-compression_level', '10',
                            '-application', 'audio', '-frame_duration', '20', '-f', 'ogg', made])
        adx_opus.ffmpeg(a, ['-i', made, *form, back])
        with open(made, 'rb') as f:
            found = adx_opus.ogg_packets(f.read())
        if found[0][:8] != b'OpusHead' or found[0][9] != channels:
            raise SystemExit('ffmpeg gave no Opus')
        judge, loud = Judge(), []
        with open(raw, 'rb') as before, open(back, 'rb') as after:
            for first, count in pieces(layers):
                size = count * adx_opus.BLOCK_SAMPLES * channels
                x, y = (np.fromfile(f, '<f4', size) for f in (before, after))
                if len(y) != size:
                    raise SystemExit('the Opus is too short')
                x, y = x.reshape(-1, channels).T, y.reshape(-1, channels).T
                judge.add(x, y)
                loud.append(first + np.flatnonzero(np.maximum(np.abs(x), np.abs(y)).max(axis=0).reshape(-1, adx_opus.BLOCK_SAMPLES).max(axis=1) > NEAR))
    return found[2:], struct.unpack('<H', found[0][10:12])[0], judge, np.concatenate(loud)


def make_sound(a, sid, stream_packets, d, index):
    """A stream's Opus, what of the file turns to zeros, and its runs."""
    stream = b''.join(d[at:at + n] for at, n in stream_packets)
    layers = layers_of(stream)
    stream = len(stream)
    first = layers[0]
    kbits = a.stereo if first.channels == 2 else a.mono
    found, skip, judge, loud = encode(a, layers, kbits)
    needed = (skip + first.blocks * adx_opus.BLOCK_SAMPLES + 64 + adx_opus.PACKET - 1) // adx_opus.PACKET
    if len(found) < needed or max(len(p) for p in found) > 0xFFFF:
        raise SystemExit(f'{len(found)} packets, {needed} needed')
    judged = judge.result()
    if adx_opus.off(judged):
        raise SystemExit(f'stream {sid:02X}: delay {judged[0]}, level {judged[1]:+.2f} dB')

    zero, runs = [], []
    for i, layer in enumerate(layers):
        place = Place(layer, stream_packets)
        frame = layer.channels * adx_opus.BLOCK_BYTES
        body = layer.start, layer.blocks * frame
        zero += place.runs(*body)
        if i == 0:
            at = 0
            for offset, n in place.runs(*body):
                runs.append((offset, at, n, index))
                at += n
            continue
        # The first two samples of its decoder: without them zeros stay zeros.
        zero += place.runs(24, 8)
        if i == REST_LAYER:
            for block in loud:
                at = int(block) * frame
                for offset, n in place.runs(layer.start + at, frame):
                    if runs[-1][3] == index | REST and runs[-1][0] + runs[-1][2] == offset and runs[-1][1] + runs[-1][2] == at:
                        runs[-1] = (*runs[-1][:2], runs[-1][2] + n, index | REST)
                    else:
                        runs.append((offset, at, n, index | REST))
                    at += n
    entry = dict(blocks=first.blocks, channels=first.channels, skip=skip, rate=first.rate, packets=found[:needed], kbits=kbits, sid=sid,
                 layers=len(layers), judged=judged, peak=judge.peak, over=judge.over, bytes=stream)
    return entry, zero, runs


def view_blocks(o, own, zero):
    """The movie's blocks again, with `own`'s sound (IN.sfd) and zeros where the port puts tags or the game is to hear nothing."""
    zero = sorted(zero)
    zi, at, stored_at = 0, 0, o['blocks_at']
    for stored, crc in o['index']:
        length = min(o['block'], o['size'] - at)
        data = o['b'][stored_at:stored_at + stored]
        if zlib.crc32(data) != crc:
            raise SystemExit(f'the block at byte {stored_at} is damaged')
        b = bytearray(data if stored == length else lz4.block.decompress(data, uncompressed_size=length))
        stored_at += stored
        for sector in range(at, at + length, SECTOR):  # (at every multiple of the block's size there is one)
            if own[sector + 12:sector + 15] == b'\0\0\1' and 0xC0 <= own[sector + 15] <= 0xDF:
                end = min(sector + SECTOR, o['size'])
                b[sector - at:end - at] = own[sector:end]
        end = at + length
        while zi < len(zero) and zero[zi][0] < end:
            offset, n = zero[zi]
            a, z = max(offset, at), min(offset + n, end)
            b[a - at:z - at] = bytes(z - a)
            if offset + n > end:
                break
            zi += 1
        yield bytes(b)
        at = end


def make(a):
    started = time.time()
    with open(a.src, 'rb') as f:
        d = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    o = sfd_hevc.read(a.hevc)
    if o['size'] != len(d) or o['block'] % SECTOR:
        raise SystemExit(f'{a.hevc} is not {a.src}\'s')
    streams = packets(d)
    if streams is None:
        raise SystemExit('its sound does not lie one packet to a sector (not handled)')
    if not streams:
        return False
    sounds, zero, runs = [], [], []
    for i, sid in enumerate(sorted(streams)):
        entry, z, r = make_sound(a, sid, streams[sid], d, i)
        sounds.append(entry)
        zero += z
        runs += r
    runs.sort()

    n, blocks, frames = len(d), len(o['index']), o['frames']
    index_at = sfd_hevc.HEADER_BYTES
    tags_at = index_at + 8 * blocks
    frames_at = tags_at + 16 * len(o['tags'])
    sounds_at = frames_at + 16 * len(frames)
    blocks_at = sounds_at + adx_opus.STREAM_BYTES * len(sounds) + RUN.size * len(runs)
    index, at = [], blocks_at
    os.makedirs(os.path.dirname(os.path.abspath(a.dst)), exist_ok=True)
    part = a.dst + '.part'
    with open(part, 'wb') as f:
        f.write(bytes(blocks_at))
        for b in view_blocks(o, d, zero):
            packed = lz4.block.compress(b, mode='high_compression', compression=12, store_size=False)
            data = packed if len(packed) < len(b) else b
            f.write(data)
            index += (len(data), zlib.crc32(data))
            at += len(data)
        frame_table = bytearray()
        for offset, size, crc in frames:
            data = o['b'][offset:offset + (size & 0x7FFFFFFF)]
            if zlib.crc32(data) != crc:
                raise SystemExit(f'the picture at byte {offset} is damaged')
            f.write(data)
            frame_table += struct.pack('<QII', at, size, crc)
            at += len(data)
        table = b''
        for s in sounds:
            packet_table = b''.join(struct.pack('<HH', len(p), zlib.crc32(p) & 0xFFFF) for p in s['packets'])
            length = sum(len(p) for p in s['packets'])
            table += (adx_opus.STREAM.pack(0, s['blocks'], s['channels'], s['skip'], s['rate'], len(s['packets']), at, length, zlib.crc32(packet_table),
                                           s['kbits'], 0) + struct.pack('<II', s['sid'], s['layers'])).ljust(adx_opus.STREAM_BYTES, b'\0')
            f.write(packet_table)
            f.writelines(s['packets'])
            s['stored'] = len(packet_table) + length
            at += s['stored']
        tables = b''.join((struct.pack(f'<{2 * blocks}I', *index), *(struct.pack('<QIHH', *t) for t in o['tags']), bytes(frame_table), table,
                           *(RUN.pack(*r) for r in runs)))
        head = sfd_hevc.HEADER.pack(sfd_hevc.MAGIC, VERSION, 1, n, at, o['block'], blocks, index_at, blocks_at, len(o['tags']), len(frames), tags_at,
                                    frames_at, o['w'], o['h'], int(round(o['fps'] * 1000)), zlib.crc32(tables), 0)
        head = (head[:HEADER_AT] + HEADER.pack(len(sounds), len(runs), sounds_at)).ljust(sfd_hevc.HEADER_BYTES - 4, b'\0')
        f.seek(0)
        f.write(head + struct.pack('<I', zlib.crc32(head)) + tables)
    before = len(o['b'])
    d.close()
    if not check(argparse.Namespace(src=a.src, dst=part, quiet=True)):
        os.remove(part)
        raise SystemExit(f'{a.src}: the file made from it is not good')
    os.replace(part, a.dst)
    for s in sounds:
        print(f'  {os.path.basename(a.src)} {s["sid"]:02X}: {s["blocks"] * 32 / s["rate"]:.1f} s, {"5.1" if s["layers"] == 3 else s["channels"]}; {s["bytes"]} -> '
              f'{s["stored"]} bytes; level {s["judged"][1]:+.2f} dB, difference {s["judged"][2]:.1f} dB; peak {s["peak"]:.3f}, {s["over"]} samples beyond full scale')
    print(f'{os.path.basename(a.src)}: {before} -> {at} bytes, {len(runs)} runs ({sum(1 for r in runs if r[3] & REST)} beyond full scale); {time.time() - started:.0f} s',
          flush=True)
    return True


def read(path):
    """A movie's tables as sfd_hevc.py reads them, and its sounds and runs."""
    o = sfd_hevc.read(path)
    count, nruns, sounds_at = HEADER.unpack(o['b'][HEADER_AT:HEADER_AT + HEADER.size])
    names = ('start', 'blocks', 'channels', 'skip', 'rate', 'packets', 'at', 'length', 'crc', 'kbits', 'next', 'sid', 'layers')
    entry = struct.Struct(adx_opus.STREAM.format + 'II')
    o['sounds'] = [dict(zip(names, entry.unpack(o['b'][at:at + entry.size]))) for at in range(sounds_at, sounds_at + 64 * count, 64)]
    at = sounds_at + 64 * count
    o['runs'] = list(RUN.iter_unpack(o['b'][at:at + RUN.size * nruns]))
    return o


def packets_of(o, s):
    table = o['b'][s['at']:s['at'] + 4 * s['packets']]
    if zlib.crc32(table) != s['crc']:
        raise SystemExit('a table of Opus packets is damaged')
    out, p = [], s['at'] + len(table)
    for length, crc in struct.iter_unpack('<HH', table):
        out.append(o['b'][p:p + length])
        if zlib.crc32(out[-1]) & 0xFFFF != crc:
            raise SystemExit('an Opus packet is damaged')
        p += length
    if p != s['at'] + len(table) + s['length']:
        raise SystemExit('the Opus packets are not as long as their table says')
    return out


def put_tags(o, first_id, view):
    """The sounds' tags into the file as the port shows it to the game, the sounds numbered from first_id on."""
    made = {}
    for offset, place, n, sound in o['runs']:
        if sound not in made:
            s = o['sounds'][sound & ~REST]
            t = adx_opus.make_tags(first_id + (sound & ~REST), s['channels'], s['blocks'])
            if sound & REST:
                t[:, :, 9] += REST_CHANNEL
                t[:, :, 10] = 0x80 | (t[:, :, 3:10].astype(np.uint32).sum(axis=2) & 0x7F)
            made[sound] = memoryview(t.reshape(-1))
        view[offset:offset + n] = made[sound][place:place + n]


def check(a):
    # (the port's view of the file goes to the disk, not into memory)
    with tempfile.TemporaryDirectory(dir=os.path.dirname(os.path.abspath(a.dst))) as tmp:
        o = read(a.dst)
        with open(os.path.join(tmp, 'view'), 'w+b') as f:
            sfd_hevc.synthesize(o, 5, f)
            f.flush()
            with mmap.mmap(f.fileno(), 0) as view, open(a.src, 'rb') as g, mmap.mmap(g.fileno(), 0, access=mmap.ACCESS_READ) as own:
                put_tags(o, 7, view)
                good = same(o, view, own)
    if not a.quiet:
        print(f'{os.path.basename(a.dst)}: {len(o["sounds"])} sounds, {len(o["runs"])} runs: {"good" if good else "BAD"}', flush=True)
    return good


def same(o, view, own):
    streams = packets(own)
    good = len(view) == len(own) and [s['sid'] for s in o['sounds']] == sorted(streams)
    # The sound streams' packets, headers and all, are the game's own but for the blocks.
    for i, s in enumerate(o['sounds']):
        packets_of(o, s)
        seen = b''.join(view[at:at + n] for at, n in streams[s['sid']])
        theirs = b''.join(own[at:at + n] for at, n in streams[s['sid']])
        layers = layers_of(theirs)
        want = bytearray(theirs)
        for k, layer in enumerate(layers):
            b = bytearray(layer.bytes)
            size = layer.blocks * layer.channels * adx_opus.BLOCK_BYTES
            if k == 0:
                b[layer.start:layer.start + size] = adx_opus.make_tags(7 + i, layer.channels, layer.blocks).tobytes()
            else:
                b[24:32] = bytes(8)
                mine = np.frombuffer(b''.join(seen[at:at + n] for at, n in layer.parts), np.uint8)[layer.start:layer.start + size].reshape(layer.blocks, -1)
                tagged = mine.any(axis=1)
                rest = adx_opus.make_tags(7 + i, layer.channels, layer.blocks)
                rest[:, :, 9] += REST_CHANNEL
                rest[:, :, 10] = 0x80 | (rest[:, :, 3:10].astype(np.uint32).sum(axis=2) & 0x7F)
                rest = rest.reshape(layer.blocks, -1)
                rest[~tagged] = 0
                if k != REST_LAYER and tagged.any():
                    good = False
                b[layer.start:layer.start + size] = rest.tobytes()
            own_at = 0
            for at, n in layer.parts:
                want[at:at + n] = b[own_at:own_at + n]
                own_at += n
        good = good and bytes(want) == seen
    # And nothing else in their packs has changed.
    sectors = len(own) // SECTOR
    for at in range(0, sectors * SECTOR, SECTOR):
        if own[at + 15] & 0xE0 == 0xC0 and own[at + 14] == 1 and view[at:at + 25] != own[at:at + 25]:
            good = False
    return good


def compare(a):
    """The file's Opus, decoded by ffmpeg, against the fold of the game's own sound."""
    with open(a.src, 'rb') as f:
        data = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    streams, o = packets(data), read(a.dst)
    good = True
    for s in o['sounds']:
        layers, judge = layers_of(b''.join(data[at:at + n] for at, n in streams[s['sid']])), Judge()
        with tempfile.TemporaryDirectory(dir=os.path.dirname(os.path.abspath(a.dst))) as tmp:
            name = os.path.join(tmp, 'x.ogg')
            with open(name, 'wb') as f:
                f.write(ogg(packets_of(o, s), s['channels'], s['skip']))
            adx_opus.ffmpeg(a, ['-i', name, '-f', 'f32le', '-ar', '48000', os.path.join(tmp, 'out')])
            with open(os.path.join(tmp, 'out'), 'rb') as f:
                for first, count in pieces(layers):
                    y = np.fromfile(f, '<f4', count * adx_opus.BLOCK_SAMPLES * s['channels']).reshape(-1, s['channels']).T
                    judge.add(fold(layers, first, count), y)
        lag, level, noise = judge.result()
        good = good and not adx_opus.off((lag, level))
        print(f'{os.path.basename(a.src)} {s["sid"]:02X}: delay {lag} samples, level {level:+.3f} dB, difference {noise:.1f} dB; peak {judge.peak:.3f} against {judge.peak_after:.3f}')
    return good


def dump(a):
    with open(a.src, 'rb') as f:
        data = f.read()
    x = fold(layers_of(b''.join(data[at:at + n] for at, n in packets(data)[int(a.dst or 'C0', 16)])))
    d = np.fromfile(a.hevc, '<f4')
    d = d[:len(d) // 6 * 6].reshape(-1, 6).T
    y = np.stack([d[0] + 0.75 * d[2] + d[4], d[1] + 0.75 * d[2] + d[5]])
    print('the six channels\' rms:', ' '.join(f'{np.sqrt(np.mean(c.astype(np.float64) ** 2)):.4f}' for c in d))
    # Where the loudest three seconds of the dump lie in the movie.
    size = min(144000, y.shape[1], x.shape[1])
    at = int(np.argmax([np.sum(y[0, i:i + size] ** 2) for i in range(0, y.shape[1] - size + 1, size)])) * size
    n = 1 << int(np.ceil(np.log2(x.shape[1] + size)))
    corr = np.fft.irfft(np.fft.rfft(x[0], n) * np.conj(np.fft.rfft(y[0, at:at + size], n)), n)
    start = int(np.argmax(np.abs(corr[:x.shape[1]])))
    size = min(size, x.shape[1] - start)
    p, q = x[:, start:start + size].astype(np.float64), y[:, at:at + size].astype(np.float64)
    for side in (0, 1):
        gain = np.sum(p[side] * q[side]) / max(np.sum(p[side] ** 2), 1e-12)
        rest = np.sqrt(np.mean((q[side] - gain * p[side]) ** 2) / max(np.mean((gain * p[side]) ** 2), 1e-24))
        print(f'{"left" if side == 0 else "right"}: second {at / 48000:.2f} of the dump is second {start / 48000:.4f} of the movie; volume {gain:+.4f}, difference {20 * np.log10(max(rest, 1e-9)):.1f} dB')
    return True


def ogg(packets, channels, skip):
    """The packets as an Ogg Opus file."""
    crcs = []
    for i in range(256):
        c = i << 24
        for _ in range(8):
            c = ((c << 1) ^ 0x04C11DB7 if c & 0x80000000 else c << 1) & 0xFFFFFFFF
        crcs.append(c)

    def page(kind, position, number, body, lacing):
        p = bytearray(struct.pack('<4sBBqIIIB', b'OggS', 0, kind, position, 1, number, 0, len(lacing)) + bytes(lacing) + body)
        c = 0
        for v in p:
            c = ((c << 8) & 0xFFFFFFFF) ^ crcs[(c >> 24) ^ v]
        p[22:26] = struct.pack('<I', c)
        return bytes(p)

    def lace(p):
        return [255] * (len(p) // 255) + [len(p) % 255]
    head = struct.pack('<8sBBHIhB', b'OpusHead', 1, channels, skip, 48000, 0, 0)
    tags = struct.pack('<8sI', b'OpusTags', 0) + struct.pack('<I', 0)
    out, number = [page(2, 0, 0, head, lace(head)), page(0, 0, 1, tags, lace(tags))], 2
    for i, p in enumerate(packets):
        out.append(page(4 if i == len(packets) - 1 else 0, (i + 1) * 960, number, p, lace(p)))
        number += 1
    return b''.join(out)


def folder(a):
    bad = 0
    for place, _, names in os.walk(a.src):
        for name in sorted(names):
            src = os.path.join(place, name)
            hevc, dst = (os.path.join(x, os.path.relpath(src, a.src) + '.hevc') for x in (a.hevc, a.dst))
            if not name.lower().endswith('.sfd') or not os.path.exists(hevc) or os.path.exists(dst):
                continue
            try:
                if not make(argparse.Namespace(**{**vars(a), 'src': src, 'hevc': hevc, 'dst': dst})):
                    shutil.copyfile(hevc, dst)
                    print(f'{name}: no sound, copied', flush=True)
            except SystemExit as e:
                bad += 1
                print(f'{name}: FAILED: {e}', flush=True)
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('src')
    ap.add_argument('hevc')
    ap.add_argument('dst', nargs='?')
    ap.add_argument('--stereo', type=int, default=128, help='kbit/s')
    ap.add_argument('--mono', type=int, default=64, help='kbit/s')
    ap.add_argument('--ffmpeg', default=shutil.which('ffmpeg') or 'C:/ffmpeg/ffmpeg.exe')
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--compare', action='store_true')
    ap.add_argument('--dump', action='store_true')
    ap.add_argument('--idle', action='store_true', help='only with what the PC has left')
    a = ap.parse_args()
    a.quiet = False
    if os.name == 'nt':
        import ctypes
        ctypes.windll.kernel32.SetPriorityClass(ctypes.c_void_p(-1), 0x40 if a.idle else 0x4000)
        if a.idle:
            adx_opus.LOW['creationflags'] = 0x40
    adx_opus.coefficients = coefficients
    if a.dump:
        sys.exit(0 if dump(a) else 1)
    if a.check or a.compare:
        a.dst = a.hevc
        sys.exit(0 if (check if a.check else compare)(a) else 1)
    if a.dst is None:
        ap.error('OUT.sfd.hevc is missing')
    if os.path.isdir(a.src):
        sys.exit(1 if folder(a) else 0)
    if not make(a):
        print(f'{os.path.basename(a.src)}: no sound')
        sys.exit(3)


if __name__ == '__main__':
    main()
