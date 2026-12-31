#!/usr/bin/env python3
"""What uam makes of the game's shaders: instructions, texture fetches, registers, spills, scheduling. Before and after a change.

    python tools/deko3d/shader_stats.py --uam uam.exe [--set main|shadow|file|all] [--passes a,b] [--base-passes sel,earlyz]
        [--base-uam OLD.exe] [--flags2 N] [--base-flags2 N] [--glsl build/deko3d_shaders/glsl] [--root <tree with the game's data>]
        [--every N] [--shader HASH ...] [--jobs 3] [--top 20] [--json out.json]

Sets (the pipelines are variants.py's, so the variants are the ones that the game draws with):
  main    the scene's pass (RGBA16F with depth): every pixel shader of the game's material lists, opaque and alpha-tested, shadow
          gathers known; and the vertex shaders that go with them;
  shadow  vertex shaders of draws without a colour target, and the one alpha-tested shadow pixel shader;
  file    the pipelines of gpu/cache/pipeline_state_cache.h that draw into the scene's pass: seen in the game;
  all     every variant.
--passes: pack_shaders.py's; the texts are made here from the GLSL, nothing has to be packed. --base-...: the other side of the
comparison; without any of them only one side is measured. --root: where UnleashedRecompLib's private/ and shader/ are.

The numbers, read out of the DKSH (from the base's tools/deko3d_shader_stats.py, banjo-nx; the opcode table is read from the
emitter's source as there):
  instr   instructions, without scheduling words and padding. Both sides of a branch count.
  tex     texture instructions; gprs  registers; scratch  bytes of spill memory a warp
  out, in  words of vertex outputs written, of vertex inputs read
  issue   the clocks the scheduling words make one warp wait for its own results (sum of the stall fields)
  cost    issue slots weighted by the units' rates (RATE below): what a warp takes of the shader core when other warps
          fill its waits. A model for comparing two versions of one shader, not a time.
  alone   issue plus the waits for barriers, with fixed latencies (LATENCY): one warp with the core to itself.
None of them is a time: that is the console's to say. Game data: the build folder only.
"""
import argparse
import collections
import concurrent.futures
import json
import os
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deko3d_glsl_opt  # noqa: E402
import pack_shaders  # noqa: E402
import variants as V  # noqa: E402

EMITTER = os.path.join(os.path.dirname(os.path.dirname(HERE)), 'thirdparty', 'uam', 'mesa-imported', 'codegen', 'nv50_ir_emit_gm107.cpp')

CLASSES = {  # emitter function -> class (the base's)
    'tex': 'TEX TEXS TLD TLDS TLD4 TLD4S TXD TMML TXQ TXA',
    'ldc': 'LDC',
    'scratch': 'LDL STL',
    'mem': 'LD ST LDG STG LDS STS ATOM ATOMS RED CCTL SUREDx SULDx SUSTx',
    'attr': 'ALD AST IPA ISBERD AL2P OUT PIXLD',
    'mufu': 'MUFU RRO',
    'f32': 'FADD FMUL FFMA FSWZADD FADD32I FMUL32I FFMA32I',
    'fcmp': 'FMNMX FSET FSETP FCMP',
    'f64': 'DADD DMUL DFMA DMNMX DSET DSETP',
    'int': 'IADD IMUL IMAD XMAD ISCADD IMNMX ISET ISETP ICMP SHL SHR SHF LOP LOP3 NOT POPC BFE BFI FLO IADD3 LEA',
    'conv': 'F2F F2I I2F I2I',
    'move': 'MOV SEL PRMT SHFL S2R CS2R PSETP P2R R2P CSET CSETP',
    'flow': 'BRA JMP JMX BRX CAL JCAL RET PRET SSY SYNC PBK BRK PCNT CONT EXIT KIL BAR DEPBAR SAM RAM',
    'nop': 'NOP',
}
CLASS_OF = {name: cls for cls, names in CLASSES.items() for name in names.split()}
# Clocks of the unit that one warp's instruction takes; compares and shifts at half rate (the base's notes in uam's ExactForms), the
# special functions, conversions and interpolation on a quarter as many lanes, a warp's 32 bilinear texels at the two a clock that are
# a quarter SM's share of the X1's 16 texture units (more for trilinear and 16-bit float: not known here).
RATE = {'tex': 16, 'ldc': 1, 'scratch': 8, 'mem': 4, 'attr': 2, 'mufu': 4, 'f32': 1, 'fcmp': 2, 'f64': 32, 'int': 1, 'conv': 4, 'move': 1, 'flow': 1, 'nop': 1}
HALF = {'IMNMX', 'ISET', 'ISETP', 'ICMP', 'SHL', 'SHR', 'SHF', 'POPC', 'BFE', 'BFI', 'FLO'}
LATENCY = {'tex': 200, 'ldc': 40, 'scratch': 40, 'mem': 100, 'attr': 20, 'mufu': 14, 'conv': 10}


def opcode_table():
    """(value, prefix bits, name) for each opcode the emitter writes; the prefix ends at the value's lowest set bit of its top 16
    bits (the opcode field; a longer prefix that also matches wins)."""
    table, func = [], None
    for line in open(EMITTER, encoding='utf-8'):
        m = re.match(r'\s*CodeEmitterGM107::emit(\w+)\s*\(', line)
        if m:
            func = m.group(1)
        if 'emitInsn' not in line or func is None:
            continue
        comment = re.search(r'//\s*([A-Z][A-Z0-9]+)', line)
        for v in re.findall(r'0x[0-9a-fA-F]{8}', line):
            top = int(v, 16) >> 16
            if top:
                table.append((top, 16 - ((top & -top).bit_length() - 1), comment.group(1) if comment else func))
    # The short texture forms are written with the target's bits in the opcode, which the line above cannot see.
    table += [(0xd800, 7, 'TEXS'), (0xda00, 7, 'TLDS'), (0xd000, 7, 'TEXS'), (0xd200, 7, 'TLDS'), (0xdf00, 8, 'TLD4S')]
    table.sort(key=lambda e: -e[1])
    return table


TABLE = opcode_table()
NAMES = {}


def classify(hi):
    top = hi >> 16
    if top >> 12 == 0x3:
        top &= ~0x0100  # immediate forms (0011...): bit 56 is the immediate's sign, not opcode
    if top not in NAMES:
        NAMES[top] = next((name for value, bits, name in TABLE if top >> (16 - bits) == value >> (16 - bits)), '?')
    return NAMES[top]


def dksh_stats(dksh):
    _, _, control, code_bytes, programs, _ = struct.unpack_from('<6I', dksh, 0)
    _, entry, gprs, cb_offset, cb_bytes, scratch = struct.unpack_from('<6I', dksh, programs)
    code = dksh[control + entry + 0x50:control + (cb_offset if cb_bytes else code_bytes)]
    rows, words = [], {'AST': 0, 'ALD': 0}
    for g in range(0, len(code) - 31, 32):
        sched = struct.unpack_from('<Q', code, g)[0]
        for i in range(3):
            lo, hi = struct.unpack_from('<II', code, g + 8 + i * 8)
            rows.append((None if lo == 0 and hi == 0 else classify(hi), sched >> (21 * i) & 0x1fffff))
            if rows[-1][0] in words:
                words[rows[-1][0]] += (hi >> 15 & 3) + 1
    # The code ends with EXIT, a branch to itself and NOPs.
    while rows and rows[-1][0] in (None, 'NOP'):
        rows.pop()
    if rows and rows[-1][0] in ('BRA', 'JMP'):
        rows.pop()
    while rows and rows[-1][0] in (None, 'NOP'):
        rows.pop()
    classes, ops, cost, issue, now, ready, reuse = collections.Counter(), collections.Counter(), 0, 0, 0, [0] * 6, 0
    for name, s in rows:
        name = name or 'NOP'
        cls = CLASS_OF.get(name, 'other')
        ops[name] += 1
        classes[cls] += 1
        cost += 2 if name in HALF else RATE.get(cls, 1)
        stall, write, read, wait = s & 15, s >> 5 & 7, s >> 8 & 7, s >> 11 & 63
        reuse += bin(s >> 17 & 15).count('1')
        for b in range(6):
            if wait >> b & 1:
                now = max(now, ready[b])
        if write < 6:
            ready[write] = max(ready[write], now + LATENCY.get(cls, 20))  # a barrier waits for all that is out on it
        if read < 6:
            ready[read] = max(ready[read], now + 8)
        now += stall
        issue += stall
    return {'instr': len(rows), 'tex': classes['tex'], 'gprs': gprs, 'scratch': scratch, 'issue': issue, 'cost': cost, 'alone': now,
            'reuse': reuse, 'out': words['AST'], 'in': words['ALD'], 'classes': dict(classes), 'ops': dict(ops)}


# ---- the variants
class Recorder(V.Wanted):
    """variants.py's pipelines, with what each is drawn into."""

    def __init__(self, shaders, bicubic=False):
        super().__init__(shaders, bicubic)
        self.sets, self.source = collections.defaultdict(lambda: collections.defaultdict(set)), ''

    def add(self, vs, ps, state, blend, target, depth, zwrite, mask):
        before, self.variants = self.variants, collections.defaultdict(set)
        super().add(vs, ps, state, blend, target, depth, zwrite, mask)
        made, self.variants = self.variants, before
        scene = target == 'R16G16B16A16_FLOAT' and depth and mask
        for h, vs_ps in made.items():
            before[h] |= vs_ps
            pixel = self.s.stage(h) == 4
            known = {v for v in vs_ps if not pixel or v[0][1] & V.GATHER_KNOWN or not self.s.bits(h)[0] & V.GATHER_KNOWN}
            if scene and self.source == 'lists' and blend is None and not state & V.R11G11B10:
                self.sets['main'][h] |= known
            if scene and self.source == 'file':
                self.sets['file'][h] |= known
            if depth and (not mask or target is None):
                self.sets['shadow'][h] |= known


def wanted(root, packed=None):
    V.ROOT, V.SHADERS = root, packed or os.path.join(root, 'UnleashedRecompLib', 'shader')
    r = Recorder(V.Shaders())
    r.source = 'file'
    V.from_list_file(r)
    r.source = 'lists'
    V.from_lists(r, V.archive())
    r.source = ''
    V.from_runs(r)
    r.sets['all'] = r.variants
    return r


class Texts:
    """A shader's GLSL after a set of passes, as pack_shaders.py packs it."""

    def __init__(self, folder, passes):
        self.folder, self.passes, self.made = folder, passes, {}

    def of(self, h, pixel):
        if h not in self.made:
            text, _ = pack_shaders.read_text((os.path.join(self.folder, f'{"ps" if pixel else "vs"}_{h:016X}.glsl'), self.passes))
            self.made[h] = text.encode()
        return self.made[h]


def compile_one(uam, stage, text, flags2, extra):
    env = dict(os.environ)
    if flags2 is not None:
        env['UAM_BANJO_FLAGS2'] = str(flags2)
    if extra is not None:
        env['UAM_BANJO_FLAGS'] = str(extra)
    with tempfile.TemporaryDirectory() as t:
        source, out = os.path.join(t, 'v.glsl'), os.path.join(t, 'v.dksh')
        open(source, 'wb').write(text)
        r = subprocess.run([uam, '-s', stage, '-o', out, source], capture_output=True, text=True, env=env)
        if r.returncode or not os.path.isfile(out):
            return None, (r.stdout + r.stderr).strip()[:300]
        return open(out, 'rb').read(), ''


KEYS = ('instr', 'tex', 'cost', 'issue', 'alone', 'gprs', 'scratch', 'out', 'in')


def totals(rows):
    return {k: sum(r[k] for r in rows) for k in KEYS}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--uam', required=True)
    ap.add_argument('--base-uam')
    ap.add_argument('--root', default=V.ROOT)
    ap.add_argument('--packed', help="pack_shaders.py's output folder, for the bits of the constants that the shaders test")
    ap.add_argument('--glsl')
    ap.add_argument('--base-glsl')
    ap.add_argument('--set', default='main', choices=['main', 'shadow', 'file', 'all'])
    ap.add_argument('--stage', choices=['vert', 'frag'])
    ap.add_argument('--passes', default=pack_shaders.PASSES)
    ap.add_argument('--base-passes')
    ap.add_argument('--flags', type=int, help='UAM_BANJO_FLAGS')
    ap.add_argument('--base-flags', type=int)
    ap.add_argument('--flags2', type=int, help='UAM_BANJO_FLAGS2')
    ap.add_argument('--base-flags2', type=int)
    ap.add_argument('--every', type=int, default=1, help='every Nth shader of the set')
    ap.add_argument('--shader', action='append', default=[])
    ap.add_argument('--jobs', type=int, default=3)
    ap.add_argument('--top', type=int, default=15)
    ap.add_argument('--json')
    a = ap.parse_args()
    glsl = a.glsl or os.path.join(a.root, 'build', 'deko3d_shaders', 'glsl')
    two = any(x is not None for x in (a.base_uam, a.base_glsl, a.base_passes, a.base_flags, a.base_flags2))
    r = wanted(a.root, a.packed)
    chosen = r.sets['all' if a.shader else a.set]
    hashes = sorted(chosen)[::a.every]
    if a.shader:
        hashes = [int(x, 16) for x in a.shader]
    if a.stage:
        hashes = [h for h in hashes if (r.s.stage(h) == 4) == (a.stage == 'frag')]
    sides = [(a.uam, Texts(glsl, a.passes), a.flags2, a.flags)]
    if two:
        sides.append((a.base_uam or a.uam, Texts(a.base_glsl or glsl, a.passes if a.base_passes is None else a.base_passes),
                      a.base_flags2, a.base_flags))
    work = [(h, v) for h in hashes for v in sorted(chosen[h])]

    def one(item):
        h, constants = item
        pixel, out = r.s.stage(h) == 4, []
        for uam, texts, flags2, flags in sides:
            text = texts.of(h, pixel)
            # A constant that a pass put in or took out: only what the text asks for.
            use = tuple((i, v) for i, v in constants if b'SPIRV_CROSS_CONSTANT_ID_%d' % i in text)
            out.append((V.variant_text(text, use), uam, flags2, flags))
        made = [compile_one(uam, 'frag' if pixel else 'vert', text, f2, f) for text, uam, f2, f in out]
        return h, constants, [dksh_stats(d) if d else None for d, _ in made], [e for _, e in made]

    failed, rows = [], []
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for h, constants, stats, errors in pool.map(one, work):
            if any(s is None for s in stats):
                failed.append(f'{h:016X} {constants}: {errors}')
            else:
                rows.append((h, constants, stats))
    print(f'set {a.set}: {len(hashes)} shaders, {len(work)} variants, {len(failed)} failed')
    for e in failed[:5]:
        print('  ' + e)
    for pixel, label in ((True, 'pixel'), (False, 'vertex')):
        part = [x for x in rows if (r.s.stage(x[0]) == 4) == pixel]
        if not part:
            continue
        now = totals([x[2][0] for x in part])
        line = f'{label}: {len(part)} variants;'
        if two:
            was = totals([x[2][1] for x in part])
            for k in KEYS:
                line += f'  {k} {was[k]} -> {now[k]} ({100 * (now[k] - was[k]) / max(was[k], 1):+.2f} %)'
            better = sum(x[2][0]['instr'] < x[2][1]['instr'] for x in part)
            worse = sum(x[2][0]['instr'] > x[2][1]['instr'] for x in part)
            over = lambda s: (s['gprs'] + 7) // 8
            line += (f'\n  instr fewer in {better}, more in {worse}; register steps of 8 fewer in '
                     f'{sum(over(x[2][0]) < over(x[2][1]) for x in part)}, more in {sum(over(x[2][0]) > over(x[2][1]) for x in part)}')
            classes = [collections.Counter() for _ in range(2)]
            for x in part:
                for c, s in zip(classes, x[2]):
                    c.update(s['classes'])
            line += '\n  ' + ', '.join(f'{c} {classes[1][c]}->{classes[0][c]}' for c in sorted(classes[1] | classes[0]) if classes[0][c] != classes[1][c])
        else:
            line += '  ' + ', '.join(f'{k} {now[k]}' for k in KEYS)
            c = collections.Counter()
            for x in part:
                c.update(x[2][0]['classes'])
            line += '\n  ' + ', '.join(f'{k} {v}' for k, v in c.most_common())
        print(line)
        part.sort(key=(lambda x: x[2][0]['cost'] - x[2][1]['cost']) if two else (lambda x: -x[2][0]['cost']))
        shown = part[:a.top] if not two else part[:a.top // 2] + part[-(a.top // 2):] if len(part) > a.top else part
        for h, constants, s in shown:
            text = ' '.join(f'{i}:{v:X}' for i, v in constants if v)
            print(f'   {h:016X} [{text}] ' + '  '.join(f'{k} {s[1][k]}->{s[0][k]}' if two else f'{k} {s[0][k]}' for k in KEYS))
    if a.json:
        json.dump([(f'{h:016X}', c, s) for h, c, s in rows], open(a.json, 'w'))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
