#!/usr/bin/env python3
"""Tests of tools/switch-base-rules.py: python tools/switch-base-rules-test.py [--ppc UnleashedRecompLib/ppc] [--jobs 8]

1. There and back: every file of ppc/ in the base's words, turned back by rules written apart from the script's, is the file
   it was (line ends and the dropped-store comments aside). So the conversion itself changes nothing.
2. The loops: with the locals called by their registers again, the copies and the border stubs out, every file is the file it
   was. And made-up functions with loops, jumps in and out and calls, run before and after: the same registers at the end.
3. Small functions with what must stop a rule: a mid-asm hook, an atomic, a call of a function that may be replaced, a store
   that may overlap, a label; and the same without it, where the rule has to work.
4. The memory predictor: a rule at every load of every file. The loads get their statements, and without the statements the code
   is the code without rules, after the loops' rule too."""
import argparse
import importlib.util
import multiprocessing
import os
import random
import re
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('base_rules', os.path.join(HERE, 'switch-base-rules.py'))
br = importlib.util.module_from_spec(spec)
spec.loader.exec_module(br)

LOAD = re.compile(r'^\tea = \((.*)\) & ~0xF;\n\tsimde_mm_store_si128\(\(simde__m128i\*\)((?:ctx\.)?v\d+)\.u8, REX_BSWAP128\('
                  r'simde_mm_load_si128\(\(simde__m128i\*\)REX_RAW_ADDR\(ea\)\)\)\);$', re.M)
STORE = re.compile(r'^\tea = \((.*)\) & ~0xF;\n\tsimde_mm_store_si128\(\(simde__m128i\*\)REX_RAW_ADDR_W\(ea\), REX_BSWAP128\('
                   r'simde_mm_load_si128\(\(simde__m128i\*\)((?:ctx\.)?v\d+)\.u8\)\)\);$', re.M)
RESERVE = re.compile(r'^\tea = (.*);\n\t((?:ctx\.)?reserved\.u\d+) = \*\(uint(\d+)_t\*\)REX_RAW_ADDR\(ea\);$', re.M)
MASK = 'simde_mm_load_si128((simde__m128i*)VectorMaskLConst)'


def back(text, hot):
    text = LOAD.sub(lambda m: '\tsimde_mm_store_si128((simde__m128i*)%s.u8, PPC_VECTOR_TABLE(simde_mm_load_si128((simde__m128i*)'
                    '(base + ((%s) & ~0xF))), %s));' % (m.group(2), m.group(1), MASK), text)
    text = STORE.sub(lambda m: '\tsimde_mm_store_si128((simde__m128i*)(base + ((%s) & ~0xF)), PPC_VECTOR_TABLE(simde_mm_load_si128('
                     '(simde__m128i*)%s.u8), %s));' % (m.group(1), m.group(2), MASK), text)
    text = RESERVE.sub(lambda m: '\t%s = *(uint%s_t*)(base + %s);' % (m.group(2), m.group(3), m.group(1)), text)
    text = re.sub(r'\bREX_(LOAD|STORE)_D_U(\d+)\(', r'PPC_\1_U\2_D(', text)
    for a, b in (('REX_GUEST_CASStore', 'PPCStore'), ('REX_GUEST_', 'PPC_'), ('rex::ppc::SingleToDouble', 'PPCFloatToDouble'), ('REX_', 'PPC_')):
        text = text.replace(a, b)
    return text


def every_load(text):
    """A trail rule for each load of the file, and a line ahead for each 32-bit one."""
    rules, func, k = {}, None, 0
    pa = br.prefetch_ahead
    for l in text.split('\n'):
        m = pa.FUNC.match(l)
        if m:
            func, k = int(m.group(1), 16), 0
        elif l.startswith('loc_') and func is not None:
            k = pa.guest_count.at_label(l, func, k)
        elif pa.NOTE.match(l) and func is not None:
            op = l.split()[1]
            if re.match(r'l(?:[bhw]z|ha|wa|wbr|hbr|d|fs|fd|v|warx|darx)', op):
                rules[func + 4 * k] = [('trail', [])] + ([('lines', [64])] if op == 'lwz' else [])
            k += 1
    return rules


def predictor(converted):
    """What the predictor's statements change besides being there: nothing."""
    rules, done, pa = every_load(converted), set(), br.prefetch_ahead
    bad, clean = [], lambda t: [l for l in t.split('\n') if not pa.OURS.match(l.replace('l_r', 'r'))]
    placed = pa.one(converted, rules, done, False)
    # A few loads have no address of their own (the register save and restore helpers, whose functions overlap); no more than those.
    if len(set(rules) - done) > 2000:
        bad.append('no rule at %d of %d loads' % (len(set(rules) - done), len(rules)))
    if clean(placed) != converted.split('\n'):
        bad.append('the predictor changed the code')
    if clean(br.loops_in_locals(placed, br.loop_locals.Counts())) != br.loops_in_locals(converted, br.loop_locals.Counts()).split('\n'):
        bad.append('the loops are others with the predictor')
    return len(done), bad


def there_and_back(job):
    names, ppc, hooks = job
    bad, places = [], 0
    for name in names:
        text = open(os.path.join(ppc, name), encoding='utf-8', newline='').read().replace('\r\n', '\n')
        stats = {'vector loads and stores': 0, 'reservations': 0, 'hooks': 0}
        converted, hot = br.to_base(text, hooks, stats)
        n, wrong = predictor(converted)
        places += n
        bad += ['%s: %s' % (name, w) for w in wrong]
        converted = converted.replace(br.HOOK_MARK, '')
        whole = br.from_base(converted, hot).replace('\n#include "base_rules.h"', '', 1)
        got = [l for l in back(whole, hot).split('\n')]
        want = [l for l in text.split('\n') if not l.startswith(br.DROPPED)]
        # An `ea` the conversion had to declare is the one line that may be new.
        k = 0
        for line in got:
            if k < len(want) and line == want[k]:
                k += 1
            elif line != '\tuint32_t ea{};':
                bad.append('%s: %r, was %r' % (name, line[:150], want[k][:150] if k < len(want) else None))
                break
        else:
            if k != len(want):
                bad.append('%s: lines missing from %r' % (name, want[k][:150]))
        loops, wrong = undo_loops(br.loops_in_locals(converted, br.loop_locals.Counts()))
        bad += [name + ': ' + w for w in wrong[:3]]
        if loops != converted:
            a, b = loops.split('\n'), converted.split('\n')
            k = next((k for k in range(min(len(a), len(b))) if a[k] != b[k]), min(len(a), len(b)))
            bad.append('%s: loops: %r, was %r' % (name, a[k:k + 1], b[k:k + 1]))
    return len(names), bad, places


COPY = re.compile(r'^\tREX_LOOP_(IN|OUT)\(ll_(\w+), ctx\.(\w+)\);$')
STUB = re.compile(r'^(loc_F[0-9A-F]{7}):$')


def undo_loops(text):
    """The text without what the loop rule did, and what is wrong with it."""
    out, wrong, lines, i = [], [], text.split('\n'), 0
    while i < len(lines):
        out.append(lines[i])
        i += 1
        if not br.loop_locals.FUNC.match(lines[i - 1]):
            continue
        name, j = lines[i - 1], lines.index('}', i)
        body, i = lines[i:j], j
        if not any(l.startswith('\tREX_LOOP_LOCAL(') for l in body):
            out.extend(body)
            continue
        body = [l for l in body if not l.startswith('\tREX_LOOP_LOCAL(')]
        # The stubs: a label, copies, a jump or return.
        stubs, over, rest, k = {}, set(), [], 0  # (over: the labels that end a block of stubs)
        while k < len(body):
            m = STUB.match(body[k])
            if not m:
                rest.append(body[k])
                k += 1
                continue
            e = k + 1
            while e < len(body) and COPY.match(body[e]):
                e += 1
            if e > k + 1 and re.match(r'\t(goto loc_\w{8}|return);$', body[e]):
                stubs[m.group(1)] = ([COPY.match(l).groups() for l in body[k + 1:e]], body[e].strip())
                k = e + 1
            else:
                over.add(m.group(1))
                k += 1
        plain = []
        for l in rest:
            m = COPY.match(l)
            if m:
                if m.group(2) != m.group(3):
                    wrong.append('%s: %s' % (name, l))
                continue
            m = re.match(r'^\tgoto (loc_F\w{7});$', l)
            if m and m.group(1) in over:
                continue
            for t in re.findall(r'goto (loc_F\w{7});', l):
                if t not in stubs:
                    wrong.append('%s: no stub %s' % (name, t))
                    continue
                kinds = {c[0] for c in stubs[t][0]}
                if re.search(r'\bll_', l) and 'OUT' not in kinds:
                    wrong.append('%s: %s leaves without its copies' % (name, l.strip()))
                l = l.replace('goto %s;' % t, stubs[t][1])
            plain.append(re.sub(r'\bll_(\w+)', r'ctx.\1', l))
        out.extend(plain)
    return '\n'.join(out), wrong


def run(lines, start):
    """A few made-up statements run as Python would: assignments, copies, jumps. The registers at the end."""
    at = {l[:-1]: k for k, l in enumerate(lines) if re.match(r'loc_\w{8}:$', l)}
    r, k, steps = dict(start), 0, 0
    value = lambda text: eval(re.sub(r'\b(ctx\.\w+|ll_\w+|r3\d)(?:\.\w+)?', lambda m: 'r[%r]' % m.group(1), text), {'r': r})  # noqa: E731
    while k < len(lines):
        l, steps = lines[k].strip(), steps + 1
        if steps > 5000:
            return None
        k += 1
        m = re.match(r'(?:if \((.*)\) )?(?:\{ REX_LOOP_BARRIER\(\); )?(?:goto (loc_\w{8})|return);(?: \})?$', l)
        if m:
            if m.group(1) is None or value(m.group(1)):
                if not m.group(2):
                    break
                k = at[m.group(2)]
            continue
        m = re.match(r'REX_LOOP_(IN|OUT)\((\w+), (ctx\.\w+)\);$', l)
        if m:
            a, b = (m.group(2), m.group(3)) if m.group(1) == 'IN' else (m.group(3), m.group(2))
            r[a] = r[b]
            continue
        m = re.match(r'(ctx\.\w+|ll_\w+|r3\d)\.\w+ = (.*);$', l)
        if m:
            r[m.group(1)] = value(m.group(2)) & 0xFFFFFFFF
        elif '(ctx, base)' in l:  # the called function sees the context and changes it
            r['seen'] = r['seen'] * 31 + sum(n * r['ctx.r%d' % n] for n in range(3, 11)) & 0xFFFFFFFF
            r['ctx.r4'] = r['ctx.r4'] * 3 + 1 & 0xFFFFFFFF
    return {k: v for k, v in r.items() if not k.startswith('ll_')}


def random_loops(seed, count):
    """Made-up functions of assignments, loops, jumps in and out and calls: before and after, the same registers at the end."""
    pick, bad, taken = random.Random(seed), [], 0
    for n in range(count):
        size, labels = pick.randint(8, 40), pick.randint(1, 6)
        places = sorted(pick.sample(range(size), labels))
        lines = []
        for k in range(size):
            if k in places:
                lines.append('loc_82%06X:' % (places.index(k) * 4))
            a, b, c = (pick.choice(['ctx.r%d' % x for x in range(3, 9)] + ['r30', 'r31']) for _ in range(3))
            what = pick.random()
            if what < 0.55:
                lines.append('\t%s.u64 = %s.u32 %s %s.u32;' % (a, b, pick.choice('+-^&|'), pick.choice([c, 'ctx.r%d' % pick.randint(3, 8)])))
            elif what < 0.65:
                lines.append('\t__imp__sub_82000008(ctx, base);')
            elif what < 0.7:
                lines.append('\tif (%s.u32 > %d) return;' % (a, pick.randint(0, 2 ** 32)))
            else:
                target = pick.randrange(labels)
                test = 'if (%s.u32 > %d) ' % (a, pick.randint(0, 2 ** 32))
                # a way back counts down, so that every function ends
                if places[target] <= k:
                    lines += ['\tctx.ctr.u64 = ctx.ctr.u32 - 1;', '\tif (ctx.ctr.u32 > 0 and ctx.ctr.u32 < 1000) { REX_LOOP_BARRIER(); goto loc_82%06X; }' % (target * 4)]
                else:
                    lines.append('\t%sgoto loc_82%06X;' % (test, target * 4))
        lines = ['\tREX_FUNC_PROLOGUE();', '\t__imp__sub_82000008(ctx, base);'] + lines + ['\t__imp__sub_82000008(ctx, base);', '\treturn;']
        loop_locals = br.loop_locals
        known, loop_locals.KNOWN = loop_locals.KNOWN, re.compile(loop_locals.KNOWN.pattern[:-2] + '|and)$')
        counts = loop_locals.Counts()
        text = br.loops_in_locals('\n'.join(['DEFINE_REX_FUNC(sub_82000100) {'] + lines + ['}']), counts)
        loop_locals.KNOWN = known
        taken += counts.done
        start = {'ctx.r%d' % x: pick.getrandbits(32) for x in range(3, 11)}
        start.update({'r30': pick.getrandbits(32), 'r31': pick.getrandbits(32), 'ctx.ctr': 40, 'seen': 1})
        after = [l for l in text.split('\n')[1:-1] if not l.startswith('\tREX_LOOP_LOCAL(')]
        x, y = run(lines, start), run(after, start)
        if x is None or x != y:
            bad.append('made-up function %d/%d: %s, was %s' % (seed, n, y, x))
    return count, taken, bad


def reloads(lines, callee='	PPC_STORE_U32_D(ctx.r1.u32, -8, ctx.r3.u32);'):
    """The number of forwarded loads in a function with these lines that calls sub_82000008."""
    text = '\n'.join(['PPC_FUNC_IMPL(__imp__sub_82000008) {', '\tPPC_FUNC_PROLOGUE();', callee, '\treturn;', '}',
                      'PPC_FUNC_IMPL(__imp__sub_82000100) {', '\tPPC_FUNC_PROLOGUE();', *lines, '}', ''])
    text, _ = br.to_base(text, {'SomeMidAsmHook'}, {'vector loads and stores': 0, 'hooks': 0})
    cr, functions, name = br.call_reloads, {}, None
    for line in text.split('\n'):
        m = cr.HEAD.match(line)
        if m:
            name = m.group(1)
            functions[name] = []
        elif line != '}' and name:
            functions[name].append(line)
    summaries = {n: cr.summarise(n, b, br.Everything())[0] for n, b in functions.items()}
    return cr.forward(functions['sub_82000100'], summaries, br.Everything(), [0])[1]


def small_cases():
    first, again = '\tr11.u64 = PPC_LOAD_U32_D(r31.u32, 16);', '\tr10.u64 = PPC_LOAD_U32_D(r31.u32, 16);'
    call = '\t__imp__sub_82000008(ctx, base);'
    cases = [('a call that writes its own frame only', [first, call, again], 1),
             ('a hook between', [first, call, '\tSomeMidAsmHook(r11);', again], 0),
             ('a hook in a condition', [first, call, '\tif (SomeMidAsmHook(r11)) return;', again], 0),
             ('an atomic between', [first, call, '\tcr0.eq = PPCStoreConditional32(reinterpret_cast<uint32_t*>(base + r9.u32), reserved.s32, 1);', again], 0),
             ('a fence between', [first, call, '\tPPC_LWSYNC();', again], 0),
             ('a function that may be replaced', [first, '\tsub_82000008(ctx, base);', again], 0),
             ('an indirect call', [first, call, '\tPPC_CALL_INDIRECT_FUNC(ctr.u32);', again], 0),
             ('a kernel call', [first, call, '\t__imp__KeSetEvent(ctx, base);', again], 0),
             ('a store through another register', [first, call, '\tPPC_STORE_U32_D(r30.u32, 0, r9.u32);', again], 0),
             ('a store beside it', [first, call, '\tPPC_STORE_U32_D(r31.u32, 20, r9.u32);', again], 1),
             ('a store over a part of it', [first, call, '\tPPC_STORE_U8_D(r31.u32, 19, r9.u8);', again], 0),
             ('a vector store', [first, call, '\tsimde_mm_store_si128((simde__m128i*)(base + ((r9.u32) & ~0xF)), PPC_VECTOR_TABLE('
                                 'simde_mm_load_si128((simde__m128i*)ctx.v0.u8), %s));' % MASK, again], 0),
             ('a block copy', [first, call, '\t__builtin_memcpy(base + ctx.r3.u32, base + ctx.r4.u32, 16); ctx.r3.u64 = ctx.r3.u64;', again], 0),
             ('a label (a loop)', [first, call, 'loc_82000120:', again], 0),
             ('the base register changed', [first, call, '\tr31.s64 = r31.s64 + 4;', again], 0),
             ('a volatile load', [first, call, '\tr10.u64 = PPC_MM_LOAD_U32(r31.u32 + 16);'], 0)]
    bad = ['%s: %d forwarded, %d expected' % (name, got, want) for name, lines, want in cases for got in [reloads(lines)] if got != want]
    # The called function writes through its argument, or has a hook itself: then it may write anything.
    for name, callee in (('a callee storing through a loaded pointer', '\tctx.r11.u64 = PPC_LOAD_U32_D(ctx.r3.u32, 0);\n\tPPC_STORE_U32_D(ctx.r11.u32, 0, ctx.r4.u32);'),
                         ('a callee with a hook', '\tSomeMidAsmHook(ctx.r3);')):
        if reloads([first, call, again], callee):
            bad.append(name + ': forwarded')
    return len(cases) + 2, bad


def loops():
    """What the loop rule takes and what it leaves."""
    way_back = '\tif (!cr0.eq) { PPC_LOOP_BARRIER(); goto loc_82000110; }'
    count = ['\tctx.r9.s64 = ctx.r9.s64 + -1;', '\tcr0.compare<int32_t>(ctx.r9.s32, 0, xer);']
    attempt = ['\tcr0.eq = PPCStoreConditional32(reinterpret_cast<uint32_t*>(base + r11.u32), reserved.u32, ctx.r9.u32);', '\tcr0.so = xer.so;']
    call = '\t__imp__sub_82000008(ctx, base);'
    cases = [('a loop in a function that calls', [call], count, 1), ('in one that does not', [], count, 0), ('a call in the loop', [call], [call] + count, 0),
             ('a hook in the loop', [call], ['\tSomeMidAsmHook(ctx.r3);'] + count, 0), ('an indirect call', [call], ['\tPPC_CALL_INDIRECT_FUNC(ctr.u32);'] + count, 0),
             ('a name not known', [call], ['\tSomething(ctx.r3.u32);'] + count, 0), ('only a vector register', [call], ['\tctx.v0.u32[0] = 1;'], 0),
             ('the retry of an atomic', [call], count[:1] + attempt, 0), ('an atomic in a longer loop', [call], attempt + ['\tr30.s64 = 1;'] * 8 + count, 1)]
    bad = []
    for name, before, inside, want in cases:
        text = '\n'.join(['PPC_FUNC_IMPL(__imp__sub_82000100) {', '\tPPC_FUNC_PROLOGUE();', *before, 'loc_82000110:', *inside, way_back, '\treturn;', '}', ''])
        counts = br.loop_locals.Counts()
        br.loops_in_locals(br.to_base(text, {'SomeMidAsmHook'}, {'vector loads and stores': 0, 'hooks': 0})[0], counts)
        if counts.done != want:
            bad.append('%s: %d stretches, %d expected' % (name, counts.done, want))
    return len(cases), bad


def constants_and_stack():
    """The two other rules over a made-up image whose words from 82001000 on are read-only."""
    lis, load, use = '\t// lis r11,-32256\n\tr11.s64 = -2113929216;', '\t// lfs f0,4096(r11)\n\ttemp.u32 = PPC_LOAD_U32_D(r11.u32, 4096);', '\tctx.f0.f64 = double(temp.f32);'
    hook = '\t// nop \n\tSomeMidAsmHook(%s);'
    head = ['\tPPCRegister r11{};', '\tPPCRegister temp{};', '\tuint32_t ea{};']
    words = [w for k in range(4) for w in ('\t// stw r9,%d(r1)' % (80 + 4 * k), '\tPPC_STORE_U32_D(ctx.r1.u32, %d, ctx.r9.u32);' % (80 + 4 * k))]
    vector = ['\t// lvx128 v0,r0,r10', '\tsimde_mm_store_si128((simde__m128i*)ctx.v0.u8, PPC_VECTOR_TABLE(simde_mm_load_si128((simde__m128i*)'
              '(base + ((ctx.r10.u32) & ~0xF))), %s));' % MASK]
    address = ['\t// addi r10,r1,80', '\tctx.r10.s64 = ctx.r1.s64 + 80;']
    call = '\t// bl 0x82000008\n\t__imp__sub_82000008(ctx, base);'
    cases = [('a float constant', [lis, load, use], 'REX_RO_', True),
             ('a hook on its register', [lis, hook % 'r11', load, use], 'REX_RO_', False),
             ('a hook on another register', [lis, hook % 'ctx.r3', load, use], 'REX_RO_', None),
             ('the constant over a label', [lis, 'loc_82000110:', load, use, '\t// bne cr6,0x82000110', '\tif (!cr6.eq) goto loc_82000110;'], 'REX_RO_', True),
             ('the same with a hook', [lis, hook % 'r11', 'loc_82000110:', load, use, '\t// bne cr6,0x82000110', '\tif (!cr6.eq) goto loc_82000110;'], 'REX_RO_', False),
             ('a word the port writes', [lis, load.replace('4096', '4112'), use], 'REX_RO_', False),
             ('a word outside', [lis, load.replace('4096', '64'), use], 'REX_RO_', False),
             ('four words and their vector', address + words + vector, 'REX_STACK_FWD4(', True),
             ('a hook before the vector', address + words + [hook % 'ctx.r3'] + vector, 'REX_STACK_FWD4(', False),
             ('a call before the vector', address + words + [call] + vector, 'REX_STACK_FWD4(', False)]
    image = bytes(0x1000) + struct.pack('>8I', *[0x3F800000] * 8) + bytes(0x100)
    br.ro_constants.read_only_ranges = br.ro_constants_cfg.ro.read_only_ranges = lambda i, b=None: ([(0x82001000, 0x82001020)], 0x82000000)
    br.ro_constants.import_records = lambda path: set()
    br.WRITTEN_BY_THE_PORT = {0x82001013}
    bad = []
    with tempfile.TemporaryDirectory() as folder:
        open(os.path.join(folder, 'image'), 'wb').write(image)
        for k, (name, lines, mark, want) in enumerate(cases):
            ppc = os.path.join(folder, 'ppc%d' % k)
            os.makedirs(ppc)
            open(os.path.join(ppc, 'ppc_recomp.0.cpp'), 'w', newline='\n').write('\n'.join(
                ['PPC_FUNC_IMPL(__imp__sub_82000100) {', '\tPPC_FUNC_PROLOGUE();', *head, *lines, '\t// blr ', '\treturn;', '}', '']))
            a = argparse.Namespace(ppc=ppc, image=os.path.join(folder, 'image'), xex=__file__, keep='')
            out = os.path.join(folder, 'out%d' % k)
            br.file_rules((['ppc_recomp.0.cpp'], out, a, set(), {'SomeMidAsmHook'},
                           '#define REX_IMAGE_BASE 0x82000000\n#define REX_IMAGE_SIZE %#x\n#define REX_MEMORY_SIZE 0x100000000ull\n' % len(image), {}))
            got = mark in open(os.path.join(out, 'swa_recomp.0.cpp')).read()
            if want is not None and got != want:
                bad.append('%s: %s' % (name, 'changed' if got else 'left alone'))
    return len(cases), bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--ppc', default=os.path.join(br.ROOT, 'UnleashedRecompLib', 'ppc'))
    ap.add_argument('--jobs', type=int, default=8)
    a = ap.parse_args()
    count, bad = small_cases()
    more, wrong = constants_and_stack()
    bad += wrong
    loop_count, wrong = loops()
    bad += wrong
    print('%d small cases, %d wrong' % (count + more + loop_count, len(bad)))
    names = sorted((f for f in os.listdir(a.ppc) if re.match(r'ppc_recomp\.\d+\.cpp$', f)), key=lambda f: -os.path.getsize(os.path.join(a.ppc, f)))
    with multiprocessing.Pool(a.jobs) as pool:
        done = pool.map(there_and_back, [(names[k::a.jobs * 2], a.ppc, br.hook_names()) for k in range(a.jobs * 2)], 1)
        made_up = pool.starmap(random_loops, [(k, 300) for k in range(a.jobs * 2)], 1)
    wrong = [b for d in done for b in d[1]]
    print('%d made-up functions with loops run before and after, %d stretches in locals, %d different' % (
        sum(m[0] for m in made_up), sum(m[1] for m in made_up), sum(len(m[2]) for m in made_up)))
    wrong += [b for m in made_up for b in m[2]]
    print('%d files there and back, with the predictor at %d loads, %d different' % (sum(d[0] for d in done), sum(d[2] for d in done), len(wrong)))
    for b in (bad + wrong)[:12]:
        print('  ' + b)
    sys.exit(1 if bad or wrong else 0)


if __name__ == '__main__':
    main()
