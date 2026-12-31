#!/usr/bin/env python3
"""Is a shader still the same one with its instructions in another order (uam patch 44, flags2 16777216: pixel shaders) and its
barriers given out by what the waits cost (patch 45, 33554432)? And with --share, its fetches' registers shared (patch 46, 67108864 and
134217728) in all of that?

    python tools/deko3d/check_order.py --uam uam.exe [--uam-old uam_before.exe] [--root <tree with the game's data>] [--every N]
        [--share] [--shader HASH ...] [--glsl-files a.glsl ...] [--plans 3] [--jobs 3] [--out table.tsv]

For each shader (pixel: opaque and with the alpha test):
  off      without the flags the program is byte for byte that of --uam-old
  words    with patch 45 alone every instruction word and the registers are the same; only the scheduling words differ
  order    uam's code in the new order against the code in the source's order, on random inputs, bit for bit (nvir_equiv.py)
  same     and it has the very same instructions, each as often (their text without the numbers of the values)
  alloc    the code after register allocation against the code before it, in the new order
  share    the same without a plan (patch 46 works in the allocator: the code before it is the same)
  ssa      nothing is read before it is written (UAM_VERIFY), and the order after allocation keeps every dependency (UAM_SCHED_CHECK)
  waits    the finished code waits for every result it reads (uam_hazards.py)
  never    with both flags it needs no more registers (in steps of 8), no more scratch memory
The first plans on paper are checked (TryOrder compiles three), each with one of the flags left out that ChooseBest tries. A vertex
shader (--stage vert) has off, words, waits and never.
"""
import argparse
import collections
import concurrent.futures
import glob
import os
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_passes as C  # noqa: E402
import nvir_equiv as N  # noqa: E402
import pack_shaders  # noqa: E402
import shader_stats as S  # noqa: E402
import uam_hazards  # noqa: E402  (the base's, unchanged)
import variants as V  # noqa: E402

ORDER, HAND_OUT, SHARE = 16777216, 33554432, 67108864 | 134217728
BEST = 65536  # UAM_ORDER: every plan on paper, the best made
STATES = {'opaque': 0x300A00, 'alpha': 0x700A02}
FLAGS, CHOICES = 1050047 - 16, (0, 8, 32, 40, 512)  # what ChooseBest leaves out, one after the other


def words(dksh):
    """The instruction words, without the scheduling word of each three."""
    _, _, control, code_bytes, programs, _ = struct.unpack_from('<6I', dksh, 0)
    _, entry, gprs, cb_offset, cb_bytes, _ = struct.unpack_from('<6I', dksh, programs)
    code = dksh[control + entry + 0x50:control + (cb_offset if cb_bytes else code_bytes)]
    return gprs, [code[k + 8:k + 32] for k in range(0, len(code) - 31, 32)]


def run(uam, text, stage='frag', **env):
    """(the program or None, what uam printed)"""
    with tempfile.TemporaryDirectory() as t:
        source, out = os.path.join(t, 'v.glsl'), os.path.join(t, 'v.dksh')
        open(source, 'wb').write(text)
        r = subprocess.run([uam, '-s', stage, '-o', out, source], capture_output=True, text=True, env=dict(os.environ, **env))
        return open(out, 'rb').read() if r.returncode == 0 and os.path.isfile(out) else None, r.stdout + r.stderr


def bag(ir):
    """The instructions of a printout without the values' numbers and without their place."""
    lines = (re.sub(r'%([rpf])\d+', r'%\1', re.sub(r'^\s*\d+: ', '', line)) for line in ir.splitlines() if re.match(r'\s*\d+: ', line))
    return collections.Counter(re.sub(r'\(\d+\)\s*$', '', line) for line in lines)


# The short encodings as uam prints them (an s behind the operation); nvir_equiv.py knows the first only.
N._SHORT.update({name + 's': name for name in ('tex', 'texbias', 'texlod', 'texfetch', 'texgather')})
HANDLE = '$r255 $s31', '$r511 $s31'  # how a fetch by handle is printed; nvir_equiv's reader takes a register under 256 for its result


def allocated(before, after, lanes):
    """The code after register allocation against the code before it. nvir_equiv.compare_registers knows bound textures only: a fetch
    with a handle has its second group of registers filled up to three (texConstraintGM107), and what fills it has no value. Only as
    many are read here as the same kind of fetch had sources before."""
    kind = re.compile(r'^\s*\d+: (?:not )?(?:[%$]p\d+ )?(tex\w*(?: (?!\$)\S+)+) \$r255 \$s31 (?:\w )?(\w{4})((?: (?!f32|u32|s32)\w+)*)'
                      r' \w32 (.*?)( \(\d+\))\s*$')
    counts, out = collections.defaultdict(set), []
    for line in before.split('\n'):
        m = kind.match(line)
        if m:
            counts[m.group(1), m.group(3)].add(len(re.findall(r'%r\d+', re.sub(r'\{.*?\}|^%r\d+', '', m.group(4)))))
    for line in after.split('\n'):
        m = kind.match(line)
        if m:
            n = counts[re.sub(r'^(tex[a-z]*)s\b', r'\1', m.group(1)), m.group(3)]
            last = re.findall(r'\$r(\d+)([dtq]?)', m.group(4))[1:]
            sizes = [' dtq'.index(g or ' ') + 1 for _, g in last]
            size = sizes[-1] - (sum(sizes) - min(n)) if len(n) == 1 else 0
            if not 1 <= size <= sizes[-1]:
                raise RuntimeError('how many sources: ' + line.strip())
            head = line[:m.start(5)]
            line = head[:head.rindex('$r')] + f'$r{last[-1][0]}' + ' dtq'[size - 1].strip() + m.group(5)
        out.append(line)
    colours = sorted({int(k) for k in re.findall(r'^\s*\d+: (?:not )?(?:%p\d+ )?mov \(SUBOP:1\) f32 \$r(\d+) ', before, re.M)})
    return C.compare(before.replace(*HANDLE), N._registers_ir('\n'.join(out).replace(*HANDLE), colours), lanes)


def one(job):
    name, text, a, turn = job
    bad, plain = [], run(a.uam, text, a.stage)[0]
    if plain is None:
        return name, None, ['does not compile']
    if a.uam_old and plain != run(a.uam_old, text, a.stage)[0]:
        bad.append('off: other bytes than the old compiler')
    share, first = SHARE if a.share else 0, plain
    if share:
        plain = run(a.uam, text, a.stage, UAM_BANJO_FLAGS2=str(share))[0]
    handed = run(a.uam, text, a.stage, UAM_BANJO_FLAGS2=str(HAND_OUT | share))[0]
    both = run(a.uam, text, a.stage, UAM_BANJO_FLAGS2=str(HAND_OUT | ORDER | share))[0]
    if not plain:
        return name, None, ['does not compile with patch 46']
    if not handed or not both:
        return name, None, ['does not compile with the flags']
    if words(plain) != words(handed):
        bad.append('words: another instruction or register with patch 45')
    s, t = S.dksh_stats(first), S.dksh_stats(both)
    if max(3, (t['gprs'] + 7) // 8) > max(3, (s['gprs'] + 7) // 8) or t['scratch'] > s['scratch']:
        bad.append(f'never: {s["gprs"]} -> {t["gprs"]} registers, scratch {s["scratch"]} -> {t["scratch"]}')
    if share:
        x = S.dksh_stats(plain)
        if max(3, (x['gprs'] + 7) // 8) > max(3, (s['gprs'] + 7) // 8) or x['scratch'] > s['scratch'] or \
                x['instr'] > s['instr'] and x['gprs'] >= s['gprs']:
            bad.append(f'never with 46 alone: {s["gprs"]} -> {x["gprs"]} registers, {s["instr"]} -> {x["instr"]} instructions')
        try:
            same, detail = allocated(*N.ir_of(text.decode(), a.stage, flags=FLAGS, flags2=share, uam=a.uam, registers=True), a.lanes)
            if not same:
                bad.append(f'share: {detail}')
        except Exception as e:  # noqa: BLE001
            bad.append(f'share: model: {str(e)[:150]}')
    for what, made in (('46', plain), ('45', handed), ('44 and 45', both)):
        found, _, _, unknown = uam_hazards.check(made)
        if found or unknown:
            bad.append(f'waits with {what}: {found[:2]}, {unknown} instructions unknown')
    clocks = [x['alone'] for x in (s, S.dksh_stats(handed), t)]
    if a.stage != 'frag' or not a.plans:
        return name, (s, t, {'handed': plain != handed}, clocks), bad
    two = str(HAND_OUT | share)
    said = run(a.uam, text, UAM_ORDER=str(BEST), UAM_ORDER_DUMP='1', UAM_VERIFY='1', UAM_SCHED_CHECK='1',
               UAM_BANJO_FLAGS=str(FLAGS), UAM_BANJO_FLAGS2=two)[1]
    plans = []
    for way, target in re.findall(r'^ORDER (\d+),(\d+) ', said, re.M):
        plans.append(int(way) * 256 + int(target))
    source, kinds = text.decode(), collections.Counter()
    for k, plan in enumerate(plans[:a.plans]):
        flags = FLAGS & ~CHOICES[(turn + k) % len(CHOICES)]
        made, said = run(a.uam, text, UAM_ORDER=str(plan), UAM_VERIFY='1', UAM_SCHED_CHECK='1', UAM_BANJO_FLAGS=str(flags),
                         UAM_BANJO_FLAGS2=two)
        if made is None:
            bad.append(f'does not compile: plan {plan >> 8},{plan & 255}')
            continue
        found, _, _, unknown = uam_hazards.check(made)
        if found or unknown:
            bad.append(f'waits: plan {plan >> 8},{plan & 255}: {found[:2]}, {unknown} instructions unknown')
        if 'VERIFY:' in said or re.search(r'SCHED \d+ instructions, [1-9]', said):
            bad.append(f'ssa: plan {plan >> 8},{plan & 255}')
        try:
            os.environ.pop('UAM_ORDER', None)
            before = N.ir_of(source, flags=flags, flags2=share, uam=a.uam)
            os.environ['UAM_ORDER'] = str(plan)
            after = N.ir_of(source, flags=flags, flags2=share, uam=a.uam)
            if bag(before) != bag(after):
                bad.append(f'same: plan {plan >> 8},{plan & 255}: ' + '; '.join(list(bag(after) - bag(before))[:2]))
            same, detail = C.compare(before, after, a.lanes)
            kinds['moved' if before != after else 'as it was'] += 1
            if not same:
                bad.append(f'order: plan {plan >> 8},{plan & 255}: {detail}')
            same, detail = allocated(*N.ir_of(source, flags=flags, flags2=share, uam=a.uam, registers=True), a.lanes)
            if not same:
                bad.append(f'alloc: plan {plan >> 8},{plan & 255}: {detail}')
        except Exception as e:  # noqa: BLE001 (a shader that the model cannot run is counted, not passed over)
            bad.append(f'model: {str(e)[:150]}')
        finally:
            os.environ.pop('UAM_ORDER', None)
    return name, (s, t, dict(kinds, handed=plain != handed), clocks), bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--uam', required=True)
    ap.add_argument('--uam-old')
    ap.add_argument('--root', default=V.ROOT)
    ap.add_argument('--every', type=int, default=20)
    ap.add_argument('--first', type=int, default=0)
    ap.add_argument('--shader', action='append', default=[])
    ap.add_argument('--glsl-files', nargs='*', default=[])
    ap.add_argument('--states', default='opaque,alpha')
    ap.add_argument('--stage', choices=['frag', 'vert'], default='frag')
    ap.add_argument('--share', action='store_true')
    ap.add_argument('--plans', type=int, default=3)
    ap.add_argument('--lanes', type=int, default=512)
    ap.add_argument('--jobs', type=int, default=3)
    ap.add_argument('--out')
    a = ap.parse_args()
    a.uam, a.uam_old = os.path.abspath(a.uam), a.uam_old and os.path.abspath(a.uam_old)
    for path in filter(None, (a.uam, a.uam_old)):
        if run(path, b'#version 460\nlayout(location = 0) out vec4 o;\nvoid main() { o = vec4(1.0); }\n')[0] is None:
            sys.exit(f'{path} does not run')
    C.calm(N.Inputs)
    folder, jobs = os.path.join(a.root, 'build', 'deko3d_shaders', 'glsl'), []
    if a.glsl_files:
        for path in a.glsl_files:
            jobs.append((os.path.basename(path), open(path, 'rb').read()))
    else:
        texts = S.Texts(folder, pack_shaders.PASSES)
        hashes = a.shader or [os.path.basename(f)[3:-5] for f in sorted(glob.glob(os.path.join(
            folder, ('ps' if a.stage == 'frag' else 'vs') + '_*.glsl')))[a.first::a.every]]
        for h in hashes:
            if a.stage == 'vert':  # with its bones and without
                jobs += [(f'{h} {x:X}', V.variant_text(texts.of(int(h, 16), False), ((0, x),))) for x in (0x10, 0x4010)]
                continue
            for state in a.states.split(','):
                jobs.append((f'{h} {state}', V.variant_text(texts.of(int(h, 16), True), ((4, STATES[state]),))))
    how, rows = collections.Counter(), []
    with concurrent.futures.ProcessPoolExecutor(a.jobs, initializer=C.calm, initargs=(N.Inputs,)) as pool:
        for name, r, bad in pool.map(one, [(n, t, a, k) for k, (n, t) in enumerate(jobs)]):
            how['bad' if bad else 'good'] += 1
            for line in bad:
                print(f'{name}: {line}', flush=True)
            if r and r[1]:
                s, t, kinds, clocks = r
                how.update(kinds)
                how['taken'] += s != t
                w = [min(64, 256 // max(3, (x['gprs'] + 7) // 8) & ~3) for x in (s, t)]
                how['more warps'] += w[1] > w[0]
                rows.append((name, s['gprs'], t['gprs'], *w, s['instr'], t['instr'], s['issue'], t['issue'], *clocks))
    print(dict(how))
    if rows:
        print('mean registers {:.1f} -> {:.1f}, warps {:.1f} -> {:.1f}, instructions {:.1f} -> {:.1f}, issue clocks {:.1f} -> {:.1f}, '
              'a warp alone {:.0f} -> {:.0f} (45) -> {:.0f} (both)'.format(*(sum(r[k] for r in rows) / len(rows) for k in range(1, 12))))
    if a.out:
        with open(a.out, 'a') as f:
            f.writelines('\t'.join(map(str, r)) + '\n' for r in rows)
    sys.exit(1 if how['bad'] else 0)


if __name__ == '__main__':
    main()
