#!/usr/bin/env python3
"""Tests the port's readers of the smaller game files on a PC (tools/media/reader_test.cpp, built beforehand) against the game's own files:
whole, cut short, damaged at every kind of place, and gone.

  python tools/media/test_readers.py READER_TEST.exe WORK_FOLDER movie IN.sfd OUT.sfd.hevc
  python tools/media/test_readers.py READER_TEST.exe WORK_FOLDER packedmovie IN.sfd OUT.sfd.hevc.lz4b OUT.sfd.hevc
      (also for the ones that sfd_sound.py has given Opus)
  python tools/media/test_readers.py READER_TEST.exe WORK_FOLDER moviesound IN.sfd OUT.sfd.hevc[.lz4b] OUT.sfd.hevc
      the samples CRI's decoders get, folded as the port's output folds them, against the fold of the game's own
  python tools/media/test_readers.py READER_TEST.exe WORK_FOLDER sound IN OUT.adxo
  python tools/media/test_readers.py READER_TEST.exe WORK_FOLDER packed IN OUT.lz4b
  python tools/media/test_readers.py READER_TEST.exe WORK_FOLDER archive IN OUT.lz4a
"""
import os
import random
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

failures = 0


def run(exe, *args, **env):
    p = subprocess.run([exe, *args], capture_output=True, text=True, env={**os.environ, **env}, timeout=1200)  # (nothing here may stand still)
    return p.returncode, (p.stdout + p.stderr).strip()


def expect(what, good, text):
    global failures
    failures += not good
    print(f'{"ok  " if good else "FAIL"} {what}: {text}', flush=True)


def flip(src, dst, place):
    shutil.copyfile(src, dst)
    with open(dst, 'r+b') as f:
        f.seek(place)
        b = f.read(1)
        f.seek(place)
        f.write(bytes([b[0] ^ 0x41]))


def archive(exe, work, src, made):
    root = os.path.join(work, 'root').replace('\\', '/')
    os.makedirs(root, exist_ok=True)
    plain, stand = f'{root}/File.bin', f'{root}/File.bin.lz4a'
    for p in (plain, stand):
        if os.path.exists(p):
            os.remove(p)
    total = os.path.getsize(made)
    shutil.copyfile(made, stand)
    code, text = run(exe, root, 'File.bin', 'archive', src)
    expect('whole, NAME gone', code == 0 and ' 0 still LZX' in text, text)
    code, text = run(exe, root, 'File.bin', 'archive', src, NO_PACKED='1')
    expect('whole, NAME gone, key off', code == 0 and ' 0 still LZX' in text, text)
    shutil.copyfile(src, plain)
    code, text = run(exe, root, 'File.bin', 'archive', src)
    expect('both there: the LZ4 one is used', code == 0 and ' 0 still LZX' in text, text)
    code, text = run(exe, root, 'File.bin', 'archive', src, NO_PACKED='1')
    expect('both there, key off: NAME is used', code == 3, text)
    for keep in (0, 10, 100, 1000, total // 2, total - 1):
        shutil.copyfile(made, stand)
        with open(stand, 'r+b') as f:
            f.truncate(keep)
        code, text = run(exe, root, 'File.bin', 'archive', src)
        expect(f'cut off after {keep} of {total} bytes', code == 3, text.replace('\n', ' | '))
    places = [0, 9, 13, 20, 30, 40, 100, 130, 200, total - 1] + [random.Random(5).randrange(total) for _ in range(30)]
    for there in (True, False):
        if not there:
            os.remove(plain)
        seen = {'refused': 0, 'all right': 0, 'zeros for one piece, said in the log': 0, 'WRONG': 0}
        for place in places:
            flip(made, stand, place)
            code, text = run(exe, root, 'File.bin', 'archive', src)
            what = {0: 'all right', 3: 'refused', 5: 'zeros for one piece, said in the log'}.get(code, 'WRONG')
            if code == 5 and (there or 'ZEROS' not in text) or code == 0 and there and 'damaged' not in text:
                what = 'WRONG'
            seen[what] += 1
            if what == 'WRONG':
                print('   ', place, code, text)
        expect(f'one wrong byte in 40 places, NAME {"there" if there else "gone"}', seen['WRONG'] == 0, ', '.join(f'{k}: {v}' for k, v in seen.items()))
    for p in (plain, stand):
        if os.path.exists(p):
            os.remove(p)
    print('all good' if not failures else f'{failures} FAILED')
    return failures != 0


def movie_view(src, loose, own_sound=False):
    """What the game is to see of a movie, the first one of the run: with its Opus, or with the game's own sound."""
    import io
    import sfd_hevc
    import sfd_sound
    o = sfd_sound.read(loose)
    f = io.BytesIO()
    sfd_hevc.synthesize(o, 1, f)
    view = f.getbuffer()
    if o['sounds'] and not own_sound:
        sfd_sound.put_tags(o, 1, view)
    elif o['sounds']:
        with open(src, 'rb') as own:
            own = own.read()
        for at in range(0, len(own), sfd_sound.SECTOR):
            if own[at:at + 4] == b'\0\0\1\xBA' and own[at + 12:at + 15] == b'\0\0\1' and own[at + 15] & 0xE0 == 0xC0:
                view[at:at + sfd_sound.SECTOR] = own[at:at + sfd_sound.SECTOR]
    return bytes(view)


def movie_sound(exe, work, src, made, loose):
    """The movies' sound to the last step: the 16-bit samples of each layer, folded as the port's stereo output does."""
    import numpy as np
    import adx_opus
    import sfd_sound
    adx_opus.coefficients = sfd_sound.coefficients
    root = os.path.join(work, 'root').replace('\\', '/')
    os.makedirs(root, exist_ok=True)
    plain, stand = f'{root}/File.bin', f'{root}/File.bin.hevc' + ('.lz4b' if made.endswith('.lz4b') else '')
    out = os.path.join(work, 'out').replace('\\', '/')
    for p in (plain, stand, f'{root}/File.bin.hevc'):
        if os.path.exists(p):
            os.remove(p)
    with open(src, 'rb') as f:
        d = f.read()
    streams, o = sfd_sound.packets(d), sfd_sound.read(loose)
    layers = {s['sid']: sfd_sound.layers_of(b''.join(d[at:at + n] for at, n in streams[s['sid']])) for s in o['sounds']}
    folds = {sid: sfd_sound.fold(x) for sid, x in layers.items()}

    def heard():
        got = {}
        for s in o['sounds']:
            parts = []
            for i in range(s['layers']):
                name = f'{out}.{s["sid"] & 31}.{i}'
                parts.append(np.fromfile(name, '<i2').reshape(-1, s['channels']).T.astype(np.float32) / 32768)
                os.remove(name)
            y = parts[0].copy()
            if len(parts) == 3:
                n = min(p.shape[1] for p in parts)
                y = np.zeros((2, n), np.float32)
                for p, ways in zip(parts, sfd_sound.LAYERS):
                    for side, way in enumerate(ways):
                        for c, gain in enumerate(way):
                            y[side] += np.float32(gain) * p[c][:n]
            got[s['sid']] = y
        return got

    def judge(what, got, code, text, silent=0):
        for s in o['sounds']:
            x, y = folds[s['sid']], got[s['sid']]
            if y.shape != x.shape:
                expect(f'{what}, {s["sid"]:02X}', False, f'{y.shape} instead of {x.shape}: {text}')
                continue
            quiet = np.abs(y).max(axis=0).reshape(-1, 32).max(axis=1) == 0
            quiet &= np.abs(x).max(axis=0).reshape(-1, 32).max(axis=1) > 0.001
            keep = ~np.repeat(quiet, 32)
            lag, level, noise = adx_opus.compare(x[:, keep], y[:, keep], 0, int(keep.sum())) if keep.any() else (0, 0, 0)
            good = (lag, code == 0) == (0, silent == 0) and abs(level) < 0.5 and (quiet.sum() * 32 / 48000 <= silent)
            expect(f'{what}, {s["sid"]:02X}', good, f'delay {lag}, level {level:+.3f} dB, difference {noise:.1f} dB, peak {np.abs(y).max():.3f} of {np.abs(x).max():.3f}, '
                   f'{quiet.sum() * 32 / 48000:.2f} s silent; {text}')

    shutil.copyfile(made, stand)
    for speed, piece in ((4, 14), (1000, 256), (16, 1)):
        code, text = run(exe, root, 'File.bin', 'moviesound', out, str(speed), str(piece))
        judge(f'{speed} times as fast, {piece} frames a call', heard(), code, text)
    if o['sounds'][0]['blocks'] >= 26000:
        code, text = run(exe, root, 'File.bin', 'moviegap')
        expect('pieces that go on beyond what is decoded', code == 0, text)

    # Some damage in the Opus of the first sound: 20 ms each at most, and the rest as before; in its table: silence.
    s = o['sounds'][0]
    stand = f'{root}/File.bin.hevc'
    for p in (stand, stand + '.lz4b'):
        if os.path.exists(p):
            os.remove(p)
    shutil.copyfile(loose, stand)
    packets = s['at'] + 4 * s['packets']
    for i in range(8):
        flip(stand, stand + '.new', packets + s['length'] * (2 * i + 1) // 16)
        os.replace(stand + '.new', stand)
    code, text = run(exe, root, 'File.bin', 'moviesound', out, '4')
    judge('8 damaged packets', heard(), code, text, 8 * 0.0205)
    shutil.copyfile(src, plain)
    code, text = run(exe, root, 'File.bin', 'moviesound', out, '4', NO_MOVIE_OPUS='1')
    heard()
    expect('key off: the game\'s own blocks', f' {sum(x.blocks for y in layers.values() for x in y)} frames of the game\'s own' in text or 'NO_MOVIE_OPUS' in text, text)
    os.remove(plain)
    flip(loose, stand, s['at'] + 5)
    code, text = run(exe, root, 'File.bin', 'moviesound', out, '1000')
    got = heard()
    expect('a damaged table of packets: silence', code != 0 and np.abs(got[s['sid']]).max() == 0 and all(np.abs(got[k['sid']]).max() > 0 for k in o['sounds'][1:]), text)
    os.remove(stand)
    print('all good' if not failures else f'{failures} FAILED')
    return failures != 0


def main():
    exe, work, kind, src, made = sys.argv[1:6]
    exe, work = os.path.abspath(exe), os.path.abspath(work)
    if kind == 'moviesound':
        return movie_sound(exe, work, src, made, sys.argv[6])
    if kind == 'archive':
        return archive(exe, work, src, made)
    suffix = {'movie': '.hevc', 'packedmovie': '.hevc.lz4b', 'sound': '.adxo', 'packed': '.lz4b'}[kind]
    loose = sys.argv[6] if kind == 'packedmovie' else made
    root = os.path.join(work, 'root').replace('\\', '/')
    os.makedirs(root, exist_ok=True)
    name = 'File.bin'
    plain, stand = f'{root}/{name}', f'{root}/{name}{suffix}'
    for p in (plain, stand):
        if os.path.exists(p):
            os.remove(p)
    reference = os.path.join(work, 'reference')
    if kind == 'packed':
        shutil.copyfile(src, reference)
    elif 'movie' in kind:
        with open(reference, 'wb') as f:
            f.write(movie_view(src, loose))
    else:
        import adx_opus
        with open(reference, 'wb') as f:
            adx_opus.synthesize(adx_opus.read(made), 1, f)
    size = os.path.getsize(src)
    shutil.copyfile(made, stand)

    # Without NAME: the smaller file answers, whatever its key says.
    code, text = run(exe, root, name, 'same', reference)
    expect('whole, NAME gone', code == 0, text)
    code, text = run(exe, root, name, 'same', reference, NO_MOVIES='1', NO_SOUNDS='1', NO_PACKED='1')
    expect('whole, NAME gone, keys off', code == 0, text)
    code, text = run(exe, root, name.lower(), 'size')
    expect('found by a name in small letters', text.startswith(f'exists 1 size {size}\n'), text)
    code, text = run(exe, root, 'Other.bin', 'size')
    expect('a file that is not there', text == 'exists 0 size -1', text)
    if 'movie' in kind:
        code, text = run(exe, root, name, 'frames')
        expect('H.265 frames', code == 0, text)

    # With NAME.
    shutil.copyfile(src, plain)
    if kind == 'packed':
        code, text = run(exe, root, name, 'same', reference)
        expect('both there: NAME is used', code == 3, text)
        os.remove(plain)
    else:
        code, text = run(exe, root, name, 'same', reference)
        expect('both there: the smaller one is used', code == 0, text)
        code, text = run(exe, root, name, 'same', reference, NO_MOVIES='1', NO_SOUNDS='1')
        expect('both there, key off: NAME is used', code == 3, text)
        if 'movie' in kind:
            with open(reference + '.own', 'wb') as f:
                f.write(movie_view(src, loose, True))
            code, text = run(exe, root, name, 'same', reference + '.own', NO_MOVIE_OPUS='1')
            expect("both there, no Opus wanted: NAME's sound", code == 0, text)
            os.remove(plain)
            code, text = run(exe, root, name, 'same', reference, NO_MOVIE_OPUS='1')
            expect('no Opus wanted, but NAME gone', code == 0, text)
            shutil.copyfile(src, plain)
            os.remove(reference + '.own')

    total = os.path.getsize(made)
    for keep in (0, 10, 100, 1000, total // 2, total - 1):
        shutil.copyfile(made, stand)
        with open(stand, 'r+b') as f:
            f.truncate(keep)
        code, text = run(exe, root, name, 'same', src)
        expect(f'cut off after {keep} of {total} bytes', code == 3, text.replace('\n', ' | '))

    # One wrong byte: never wrong bytes for the game. It gets NAME's own, or (a packed file, NAME gone) a read that fails.
    random.seed(5)
    out = os.path.join(work, 'out')
    seen = {'refused': 0, 'as made': 0, "NAME's own from the damage on": 0, 'failed read': 0, 'WRONG': 0}
    with open(src, 'rb') as f:
        own = f.read()
    with open(reference, 'rb') as f:
        wanted = f.read()
    places = [0, 9, 13, 20, 30, 40, 100, 130, total - 1, total - 9, total - 17, total - 40] + [random.randrange(total) for _ in range(28)]
    for place in places:
        flip(made, stand, max(place, 0))
        if os.path.exists(out):
            os.remove(out)
        code, text = run(exe, root, name, 'dump', out)
        if code == 3:
            seen['refused'] += 1
        elif code == 1 and 'failed' in text and kind == 'packed':
            seen['failed read'] += 1
        elif code == 0:
            with open(out, 'rb') as f:
                got = f.read()
            if got == wanted:
                seen['as made'] += 1  # (damage in what the game's thread does not read: an H.265 frame, an Opus packet)
            else:
                # Every 2 KB is the smaller file's or NAME's.
                good = len(got) == len(own) and all(got[i:i + 2048] in (own[i:i + 2048], wanted[i:i + 2048]) or
                                                   all(g in (o, w) for g, o, w in zip(got[i:i + 2048], own[i:i + 2048], wanted[i:i + 2048]))
                                                   for i in range(0, len(got), 2048))
                seen["NAME's own from the damage on" if good and kind != 'packed' else 'WRONG'] += 1
        else:
            seen['WRONG'] += 1
            print('   ', place, code, text)
    expect('one wrong byte in 40 places', seen['WRONG'] == 0, ', '.join(f'{k}: {v}' for k, v in seen.items()))
    if 'movie' in kind:
        # NAME gone: a hole of zeros where the damage is, never a read that fails; a file whose head is damaged cannot be opened.
        os.remove(plain)
        holes = {'refused': 0, 'as made': 0, 'zeros in one place': 0, 'WRONG': 0}
        for place in places:
            flip(made, stand, place)
            if os.path.exists(out):
                os.remove(out)
            code, text = run(exe, root, name, 'dump', out)
            got = open(out, 'rb').read() if code == 0 else b''
            block = 128 * 1024
            wrong = [i for i in range(0, len(wanted), block) if got[i:i + block] != wanted[i:i + block]]
            empty = [i for i in wrong if got[i:i + block].strip(b'\0') == b'' or sum(b != 0 for b in got[i:i + block]) <= 10 * 80]  # (the pictures' tags stay in it)
            what = 'refused' if code == 3 else 'WRONG' if code or len(got) != len(wanted) or wrong != empty else 'zeros in one place' if wrong else 'as made'
            holes[what] += 1
            if what == 'WRONG' or what == 'zeros in one place' and 'a hole in the movie' not in text:
                print('   ', place, code, text, len(wrong), len(empty))
                holes['WRONG'] += what != 'WRONG'
        expect('one wrong byte in 40 places, NAME gone', holes['WRONG'] == 0, ', '.join(f'{k}: {v}' for k, v in holes.items()))
        shutil.copyfile(src, plain)
    if kind == 'packedmovie':
        # With the plain .hevc beside it: nothing of the damage is left, and H.265 it stays.
        shutil.copyfile(loose, f'{root}/{name}.hevc')
        good = 0
        for place in places:
            flip(made, stand, place)
            # (One opening of the file: the next one has the .hevc from its start, as a movie of its own with a number of its own in the tags.)
            code, text = run(exe, root, name, 'dump', out)
            code = code or open(out, 'rb').read() != wanted
            code2, text2 = run(exe, root, name, 'frames')
            good += code == 0 and code2 == 0
            if code or code2:
                print('   ', place, code, text, code2, text2)
        expect('one wrong byte in 40 places, the plain .hevc there', good == len(places), f'{good} right')
        os.remove(f'{root}/{name}.hevc')
        # A damaged block costs its own pictures only.
        flip(made, stand, total // 2)
        code, text = run(exe, root, name, 'frames')
        expect('a damaged block of pictures', code == 1 and 'bad' in text, text.replace('\n', ' | '))
    for p in (plain, stand, reference, out):
        if os.path.exists(p):
            os.remove(p)
    print('all good' if not failures else f'{failures} FAILED')
    return failures != 0


if __name__ == '__main__':
    sys.exit(main())
