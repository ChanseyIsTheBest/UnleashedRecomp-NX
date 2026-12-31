#!/usr/bin/env python3
"""The renut ultimate base's code rules on this port's recompiled code (docs/SWITCH-DEKO3D.md, "The base's code rules").

    python tools/switch-base-rules.py --image <dump> [--ppc UnleashedRecompLib/ppc] [--out UnleashedRecompLib/ppc_rules]

The base (renut_nx_ultimate_base, GPL-3.0) works on ReXGlue's output, this port on XenonRecomp's, whose text is nearly the
same: here every statement a rule looks for gets the base's name, the rules in tools/renut (copied from the base's tools/,
unchanged) run on the result, and base_rules.h gives the names this port's meaning. ppc/ itself is not touched, and CMake's
UNLEASHED_RECOMP_SWITCH_BASE_RULES picks the folder. What runs, and each may be left out with --without:

  ro       loads of the executable's read-only data become the constants they are (ro_constants.py, ro_constants_cfg.py)
  stack    a vector loaded from stack words that were just stored takes the stored values (stack_forward.py)
  reloads  a load after a call takes the value known before it, where the called function cannot have written there
           (call_reloads.py)
  loops    in a function that calls others, a loop that calls nothing keeps its registers in locals: the compiler wrote
           them to the context on every pass (loop_locals.py; leaf functions have SWITCH_LEAF_LOCALS). Vector registers
           stay where they are.

--predict FILE: the base's memory predictor too, before those (prefetch_ahead.py with this game's own rules,
UnleashedRecompLib/config/prefetch_ahead.txt): loads that ask for the lines the code will need next, and loads that write the
trail (os/switch_memory_trail.h). They compile to nothing without CMake's UNLEASHED_RECOMP_SWITCH_PREDICTOR.

The order matters: call_reloads.py does not know the assignments that loop_locals.py writes, so that one comes last.
A mid-asm hook may read and write any register and any memory: its line is marked, so that every rule forgets what it knew.
A function that is not called by its __imp__ name may be one the port replaces: it may write anything.

--image: the loaded executable, as the base's code generator dumps it (REXGLUE_DUMP_IMAGE). Needs the patched XEX in
UnleashedRecompLib/private for the words the loader writes. UNLEASHED_RECOMP_BASE_RULES_VERIFY builds the loads too and
counts and logs every difference."""
import argparse
import contextlib
import io
import multiprocessing
import os
import re
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools', 'renut'))
import call_reloads  # noqa: E402
import leaf_dead_stores  # noqa: E402
import loop_locals  # noqa: E402
import prefetch_ahead  # noqa: E402
import ro_constants  # noqa: E402
import ro_constants_cfg  # noqa: E402
import stack_forward  # noqa: E402

# Words of the read-only data that this port writes at run time (patches/object_patches.cpp: the button names' letters).
WRITTEN_BY_THE_PORT = {0x820C29C3, 0x820C29DB, 0x820C29F3, 0x820C2A0B}

HEAD = re.compile(r'^PPC_(HOT_)?FUNC_IMPL\(__imp__(\w+)\) \{$')
DROPPED = '\t// callee-saved register store dropped'
RENAMED = re.compile(r'\bPPC_(LOAD|STORE)_U(8|16|32|64)(_D)?\(')
SIMPLE = [('PPC_FUNC_PROLOGUE', 'REX_FUNC_PROLOGUE'), ('PPC_CALL_INDIRECT_FUNC(', 'REX_CALL_INDIRECT_FUNC('),
          ('PPC_LOOP_BARRIER', 'REX_LOOP_BARRIER'), ('PPC_LWSYNC(', 'REX_GUEST_LWSYNC('), ('PPC_SYNC(', 'REX_GUEST_SYNC('),
          ('PPC_MM_', 'REX_MM_'), ('PPCStoreConditional', 'REX_GUEST_CASStoreConditional'), ('PPCFloatToDoubleAnyMode(', 'rex::ppc::SingleToDoubleAnyMode(')]
MASK = r'simde_mm_load_si128\(\(simde__m128i\*\)VectorMaskL(?:Const)?\)'
VECTOR_LOAD = re.compile(r'^\tsimde_mm_store_si128\(\(simde__m128i\*\)((?:ctx\.)?v\d+)\.u8, PPC_VECTOR_TABLE\(simde_mm_load_si128\('
                         r'\(simde__m128i\*\)\(base \+ \(\(([^()]+)\) & ~0xF\)\)\), ' + MASK + r'\)\);$')
VECTOR_STORE = re.compile(r'^\tsimde_mm_store_si128\(\(simde__m128i\*\)\(base \+ \(\(([^()]+)\) & ~0xF\)\), PPC_VECTOR_TABLE\('
                          r'simde_mm_load_si128\(\(simde__m128i\*\)((?:ctx\.)?v\d+)\.u8\), ' + MASK + r'\)\);$')
RESERVE = re.compile(r'^\t((?:ctx\.)?reserved)\.u(32|64) = \*\(uint(?:32|64)_t\*\)\(base \+ ([^;]+)\);$')
FIRST_CALL = re.compile(r'^\t+(?:if \(!?)?(\w+)\(')
HOOK_MARK = ' /* hook: (ctx, base) REX_GUEST_FENCE */'


def hook_names():
    text = open(os.path.join(ROOT, 'UnleashedRecompLib', 'config', 'SWA.toml'), encoding='utf-8').read()
    return set(re.findall(r'^\[\[midasm_hook\]\]\s*\n(?:[^\[]*\n)*?name = "(\w+)"', text, re.M))


def to_base(text, hooks, stats):
    """The text of one ppc_recomp file in the base's words, and its hot functions."""
    out, hot, head = [], set(), None
    has_ea = False
    for line in text.replace('\r\n', '\n').split('\n'):
        if line.startswith('__attribute__((alias('):
            continue  # (written again with the head)
        m = HEAD.match(line)
        if m:
            out.append('DEFINE_REX_FUNC(%s) {' % m.group(2))
            head, has_ea = len(out), False
            if m.group(1):
                hot.add(m.group(2))
            continue
        if line.startswith(DROPPED):
            continue
        if line == '\tuint32_t ea{};':
            has_ea = True
        if line.startswith('\t') and not line.startswith('\t//'):
            m = VECTOR_LOAD.match(line)
            s = m or VECTOR_STORE.match(line)
            q = RESERVE.match(line)
            if s or q:
                if not has_ea:
                    at = next(k for k in range(head, len(out)) if 'REX_FUNC_PROLOGUE' in out[k])
                    out.insert(at + 1, '\tuint32_t ea{};')
                    has_ea = True
            if q:       # lwarx, ldarx: with the address in `ea` as the base has it, so that a prefetch rule can stand there
                out.append('\tea = %s;' % q.group(3))
                line = '\t%s.u%s = *(uint%s_t*)REX_RAW_ADDR(ea);' % (q.group(1), q.group(2), q.group(2))
                stats['reservations'] += 1
            elif s:
                out.append('\tea = (%s) & ~0xF;' % (m.group(2) if m else s.group(1)))
                line = ('\tsimde_mm_store_si128((simde__m128i*)%s.u8, REX_BSWAP128(simde_mm_load_si128((simde__m128i*)'
                        'REX_RAW_ADDR(ea))));' % m.group(1) if m else
                        '\tsimde_mm_store_si128((simde__m128i*)REX_RAW_ADDR(ea), REX_BSWAP128(simde_mm_load_si128('
                        '(simde__m128i*)%s.u8)));' % s.group(2))
                stats['vector loads and stores'] += 1
            elif 'PPC' in line:
                line = RENAMED.sub(lambda k: 'REX_%s%s_U%s(' % (k.group(1), '_D' if k.group(3) else '', k.group(2)), line)
                for a, b in SIMPLE:
                    line = line.replace(a, b)
            h = FIRST_CALL.match(line)
            if h and h.group(1) in hooks:
                line += HOOK_MARK
                stats['hooks'] += 1
        out.append(line)
    return '\n'.join(out), hot


def from_base(text, hot):
    """The function heads as this port has them, the marks out."""
    text = re.sub(r'^DEFINE_REX_FUNC\((\w+)\) \{$', lambda m: (
        '__attribute__((alias("__imp__%s"))) PPC_WEAK_FUNC(%s);\nPPC_%sFUNC_IMPL(__imp__%s) {' % (
            m.group(1), m.group(1), 'HOT_' if m.group(1) in hot else '', m.group(1))), text, flags=re.M)
    text = text.replace('simde_mm_store_si128((simde__m128i*)REX_RAW_ADDR(ea),', 'simde_mm_store_si128((simde__m128i*)REX_RAW_ADDR_W(ea),')
    return text.replace(HOOK_MARK, '').replace('#include "ppc_recomp_shared.h"', '#include "ppc_recomp_shared.h"\n#include "base_rules.h"', 1)


# loop_locals.py in this port's words: every loop counts (the barriers stand at the jumps back here, not at the loop's top, so
# its mark is put there for the time being), the vector registers are left out, and these names do nothing to the context.
# A loop that only tries a compare-and-swap again nearly always runs once: left alone (the code only grew). RETRY: so many lines,
# comments included, may stand between the attempt and the jump back.
LOOP_TOP = '\t/* loop */'
RETRY = 6
loop_locals.BARRIER = LOOP_TOP
loop_locals.REG = re.compile(r'\bctx\.(r\d+|f\d+|cr\d|ctr|xer|reserved)\b')
loop_locals.KNOWN = re.compile(loop_locals.KNOWN.pattern[:-2] + r'|PPC_VECTOR_TABLE|PPCVector(?:Fma|NegatedFms)|PPC_PREFETCH(?:_STORE)?|'
                               r'PPCDoubleToFloatBitsAnyMode|compareBits|exp2f|PPC_LOOP_BARRIER_FULL)$')


def loops_in_locals(text, counts):
    """loop_locals.py's main() for the text of one file."""
    lines, out, i = text.split('\n'), [], 0
    while i < len(lines):
        out.append(lines[i])
        i += 1
        if not loop_locals.FUNC.match(lines[i - 1]):
            continue
        j = lines.index('}', i)
        body, i = lines[i:j], j
        code = '\n'.join(l for l in body if loop_locals.is_code(l))
        if loop_locals.LEAF_CALL.search(code) and 'setjmp' not in code and 'longjmp' not in code and '\tREX_FUNC_PROLOGUE();' in body:
            back, seen = {}, set()  # loop -> is its last jump back more than a retry of a compare-and-swap?
            for k, l in enumerate(body):
                m = loop_locals.LABEL.match(l)
                if m:
                    seen.add(m.group(1))
                elif loop_locals.is_code(l):
                    for t in loop_locals.GOTO.findall(l):
                        if t in seen:
                            back[t] = not any('StoreConditional' in x for x in body[max(0, k - RETRY):k])
            marked = []
            for l in body:
                marked.append(l)
                m = loop_locals.LABEL.match(l)
                if m and back.get(m.group(1)):
                    marked.append(LOOP_TOP)
            new = loop_locals.convert(marked, counts)
            if new is not None:
                body = [l for l in new if l != LOOP_TOP]
        out.extend(body)
    return '\n'.join(out)


def last_steps(job):
    """The loops of one share of the files, then this port's words again."""
    names, work, a, without, hot = job
    counts = loop_locals.Counts()
    for f in names:
        text = open(os.path.join(work, f.replace('ppc_recomp', 'swa_recomp')), encoding='utf-8').read()
        if 'loops' not in without:
            text = loops_in_locals(text, counts)
        done = from_base(text, hot)
        open(os.path.join(a.out, f), 'w', encoding='utf-8', newline='\n').write(done)
        if a.keep:      # the base's words on the same lines as the file that is built
            text = re.sub(r'^(?=DEFINE_REX_FUNC\()', '\n', text, flags=re.M).replace('#include "ppc_recomp_shared.h"', '#include "ppc_recomp_shared.h"\n', 1)
            if text.count('\n') != done.count('\n'):
                sys.exit('%s: the kept copy has other lines' % f)
            open(os.path.join(a.keep, 'gen', f), 'w', encoding='utf-8', newline='\n').write(text)
    return {k: v for k, v in vars(counts).items() if k != 'unknown'}, counts.unknown


class Everything:
    """Every function may be hooked unless it is called by its __imp__ name."""

    def __contains__(self, name):
        return True


def run_main(module, *arguments):
    """The rule's own main, its report in a list."""
    sys.argv = [module.__name__ + '.py', *arguments]
    report = io.StringIO()
    with contextlib.redirect_stdout(report):
        module.main()
    return report.getvalue()


def file_rules(job):
    """One share of the files: the base's words, then the rules that look at one function at a time."""
    names, folder, a, without, hooks, header, predict = job
    os.makedirs(folder)
    placed = set()
    stats, hot, reports = {'vector loads and stores': 0, 'reservations': 0, 'hooks': 0}, set(), []
    for f in names:
        text, h = to_base(open(os.path.join(a.ppc, f), encoding='utf-8', newline='').read(), hooks, stats)
        hot |= h
        plain = text
        if predict:
            text = prefetch_ahead.one(text, predict, placed, False)
        open(os.path.join(folder, f.replace('ppc_recomp', 'swa_recomp')), 'w', encoding='utf-8', newline='\n').write(text)
        if a.keep:
            open(os.path.join(a.keep, 'raw', f), 'w', encoding='utf-8', newline='\n').write(plain)
    open(os.path.join(folder, 'swa_pch.h'), 'w', newline='\n').write(header)
    if 'ro' not in without:
        records = ro_constants.import_records(a.xex) | {x & ~3 for x in WRITTEN_BY_THE_PORT}
        ro_constants.import_records = lambda path: records
        leaf_dead_stores.load_mid_asm_hooks = lambda gen: None
        leaf_dead_stores.MID_ASM_HOOKS = hooks
        reports.append(run_main(ro_constants, '--gen', folder, '--image', a.image, '--xex', a.xex))
        reports.append(run_main(ro_constants_cfg, '--gen', folder, '--image', a.image, '--xex', a.xex))
    if 'stack' not in without:
        reports.append(run_main(stack_forward, '--gen', folder))
    return folder, hot, stats, reports, placed


def add_up(reports):
    """The shares' reports as one: the same words, the numbers added (addresses and names stay)."""
    lines = [r.strip().split('\n')[0] for r in reports]
    parts = [re.split(r'((?<![\w-])\d+(?![\w-]))', line) for line in lines]
    if len({len(p) for p in parts}) != 1:
        return ' | '.join(lines)
    return ''.join(str(sum(int(p[k]) for p in parts)) if k % 2 else parts[0][k] for k in range(len(parts[0])))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--image', required=True)
    ap.add_argument('--ppc', default=os.path.join(ROOT, 'UnleashedRecompLib', 'ppc'))
    ap.add_argument('--out', default=os.path.join(ROOT, 'UnleashedRecompLib', 'ppc_rules'))
    ap.add_argument('--xex', default=os.path.join(ROOT, 'UnleashedRecompLib', 'private', 'default_patched.xex'))
    ap.add_argument('--without', default='', help='rules to leave out, with commas')
    ap.add_argument('--predict', default='', help="the memory predictor's rules for this game (prefetch_ahead.txt)")
    ap.add_argument('--keep', default='', help="a folder for the code in the base's words, before the rules (raw/) and after them (gen/, with the "
                    "lines of the built files): what a recording of the memory predictor's rules is read with")
    ap.add_argument('--jobs', type=int, default=8)
    a = ap.parse_args()
    without = set(filter(None, a.without.split(',')))
    if without - {'ro', 'stack', 'reloads', 'loops'}:
        sys.exit('--without: ro, stack, reloads, loops')
    hooks = hook_names()
    config = open(os.path.join(a.ppc, 'ppc_config.h'), encoding='utf-8').read()
    base, size = (int(re.search(r'#define PPC_%s (0x[0-9A-Fa-f]+)' % k, config).group(1), 0) for k in ('IMAGE_BASE', 'IMAGE_SIZE'))
    if size != os.path.getsize(a.image):
        sys.exit('%s is %#x bytes, the image of this code %#x' % (a.image, os.path.getsize(a.image), size))
    header = '#define REX_IMAGE_BASE %#x\n#define REX_IMAGE_SIZE %#x\n#define REX_MEMORY_SIZE 0x100000000ull\n' % (base, size)
    predict = prefetch_ahead.load_rules(a.predict) if a.predict else {}
    if any(kind not in ('lines', 'ahead', 'trail', 'array', 'rel') for l in predict.values() for kind, _ in l):
        sys.exit('--predict: only lines, ahead, trail, array and rel rules: the others read memory through a guess, and this port cannot '
                 'take the fault back (an array\'s next entry is only read on the page that the game reads at that moment)')
    if a.keep:
        for x in ('raw', 'gen'):
            os.makedirs(os.path.join(a.keep, x), exist_ok=True)
    work = a.out + '.work'
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    names = sorted((f for f in os.listdir(a.ppc) if re.match(r'ppc_recomp\.\d+\.cpp$', f)),
                   key=lambda f: -os.path.getsize(os.path.join(a.ppc, f)))
    shares = [(names[k::a.jobs], os.path.join(work, 'share%d' % k), a, without, hooks, header, predict) for k in range(a.jobs)]
    with multiprocessing.Pool(a.jobs) as pool:
        done = pool.map(file_rules, [x for x in shares if x[0]], 1)
    hot = set().union(*(d[1] for d in done))
    stats = {k: sum(d[2][k] for d in done) for k in done[0][2]}
    print('%d files, %d hot functions, %s' % (len(names), len(hot), ', '.join('%d %s' % (v, k) for k, v in stats.items())))
    if stats['hooks'] < len(hooks):
        sys.exit('fewer hook calls (%d) than hooks in SWA.toml (%d): the text is not what this script knows' % (stats['hooks'], len(hooks)))
    if predict:
        lost = prefetch_ahead.wanted(predict) - set().union(*(d[4] for d in done))
        print('prefetch_ahead: %d of %d places have their rules%s' % (len(predict) - len(lost), len(predict),
              '; no plain load at ' + ', '.join('%08X' % x for x in sorted(lost)) if lost else ''))
    for one in zip(*(d[3] for d in done)):
        print(add_up(one))
    for folder, *_ in done:
        for f in os.listdir(folder):
            if f != 'swa_pch.h':
                os.rename(os.path.join(folder, f), os.path.join(work, f))
    shutil.copy2(os.path.join(done[0][0], 'swa_pch.h'), work)
    if 'reloads' not in without:
        sys.modules['direct_calls'] = type(sys)('direct_calls')
        sys.modules['direct_calls'].hooked = lambda gen: set()
        call_reloads.hooked_named = lambda *x: set()
        summarise, forward = call_reloads.summarise, call_reloads.forward
        call_reloads.summarise = lambda name, body, hooked: summarise(name, body, Everything())
        call_reloads.forward = lambda body, summaries, hooked, counter, why=None: forward(body, summaries, Everything(), counter, why)
        print(run_main(call_reloads, '--gen', work).strip())

    shutil.rmtree(a.out, ignore_errors=True)
    os.makedirs(a.out)
    for f in os.listdir(a.ppc):
        if f not in names and os.path.isfile(os.path.join(a.ppc, f)):
            shutil.copy2(os.path.join(a.ppc, f), a.out)
    with multiprocessing.Pool(a.jobs) as pool:
        done = pool.map(last_steps, [(names[k::a.jobs], work, a, without, hot) for k in range(a.jobs)], 1)
    c = {k: sum(d[0][k] for d in done) for k in done[0][0]}
    if 'loops' not in without:
        print('loop_locals: %(done)d stretches of loops in %(functions)d functions keep %(registers)d registers in locals (%(read_only)d only read), '
              '%(stubs)d border stubs; left alone: %(with_call)d loops with a call, %(unknown_name)d with an unknown name, %(from_below)d entered '
              'from below, %(open_block)d over a switch' % c)
        unknown = {}
        for d in done:
            for k, v in d[1].items():
                unknown[k] = unknown.get(k, 0) + v
        if unknown:
            print('  unknown names: ' + ', '.join('%s (%d)' % x for x in sorted(unknown.items(), key=lambda x: -x[1])[:12]))
    macros = open(os.path.join(work, 'swa_pch.h')).read().split('\n', 2)[2]
    names_header = open(os.path.join(ROOT, 'tools', 'renut', 'base_rules.h'), encoding='utf-8').read()
    open(os.path.join(a.out, 'base_rules.h'), 'w', newline='\n').write(
        names_header + '\n' + macros + '\n' + loop_locals.MACROS + ('\n' + prefetch_ahead.block(predict) if predict else ''))
    # The trail's place in the context, behind everything else in it.
    path = os.path.join(a.out, 'ppc_context.h')
    text, n = re.subn(r'(\nstruct alignas\(0x40\) PPCContext\n\{\n(?:.*\n)*?)\};\n', lambda m: (
        '\n#ifdef UNLEASHED_RECOMP_PREDICTOR\nextern "C" uint32_t* g_rexTrailIdle; // os/switch_memory_trail.h\n#endif\n' + m.group(1) +
        '#ifdef UNLEASHED_RECOMP_PREDICTOR\n    uint32_t* trail = g_rexTrailIdle;\n#endif\n};\n'), open(path, encoding='utf-8').read(), count=1)
    if n != 1:
        sys.exit('ppc_context.h: PPCContext is not where it was')
    open(path, 'w', encoding='utf-8', newline='\n').write(text)
    shutil.rmtree(work)


if __name__ == '__main__':
    main()
