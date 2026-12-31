#!/usr/bin/env python3
"""The stores of callee-saved registers that open a function, taken out (the port's XenonRecomp has done it since 1.0.0: skipCalleeSaves).
With the non-volatile registers as locals those stores write this function's own fresh locals and the epilogue loads them back into locals
that are dead: nothing can read them. Only the run of stores at the very start counts, before the frame is made (stwu), a label or a hook.
Runs on the generator's fresh code, before tools/post_codegen.py; the instruction's comment stays, its statement goes.
  drop_saves.py --gen <folder> [--check]     --check: counts only"""
import glob, os, re, sys
HEAD = re.compile(r'^(?:DEFINE_REX_FUNC|REX_FUNC_IMPL)\((\w+)\) \{')
GPR = re.compile(r'^// (?:std|stw|stfd) [rf](\d+),(-\d+)\(r1\)$')
LR = re.compile(r'^// stw r12,(-\d+)\(r1\)$'); VMX = re.compile(r'^// stvx(?:128)? v(\d+),(r\d+|0),r12$')
STORE = re.compile(r'^\t(?:REX_STORE_\w+\(|simde_mm_store_si128\(|ea = \()')
LOCAL = re.compile(r'^\t(?:PPC\w+ \w+\{\};|uint32_t ea\{\};|REX_FUNC_PROLOGUE\(\);|extern |simde__m128i vTemp|uint32_t \w+\{\};)')


def body(lines, i, count):
    """lines[i]: the first line behind the head; gives the lines to leave out"""
    out, r12 = [], ''
    while LOCAL.match(lines[i]): i += 1
    while True:
        s = lines[i].strip()
        if not lines[i].startswith('\t// '): return out
        j = i + 1  # its statements: up to the next comment, label or end
        while lines[j].startswith('\t') and not lines[j].startswith('\t// '): j += 1
        code = lines[i + 1:j]
        if any('MidAsmHook(' in c for c in code): return out
        m, drop = GPR.match(s), False
        if re.match(r'^// mflr r12$', s): r12 = 'lr'
        elif re.match(r'^// li r12,-\d+$', s): r12 = 'offset'
        elif re.match(r'^// addi r12,r1,-\d+$', s): r12 = 'address'
        elif LR.match(s): drop = r12 == 'lr'
        elif m and 14 <= int(m.group(1)) <= 31: drop = True
        elif VMX.match(s):
            v, a = VMX.match(s).groups(); v = int(v)
            drop = (14 <= v <= 31 or 64 <= v <= 127) and (a == 'r1' and r12 == 'offset' or a in ('0', 'r0') and r12 == 'address')
        elif re.match(r'^// bl 0x[0-9a-f]+$', s) and not code: pass  # __savegprlr_N and its like: the generator writes nothing for them
        else: return out
        if (s.startswith(('// stw r12', '// stvx')) or m) and not drop: return out
        if drop:
            if len(code) != 1 or not STORE.match(code[0]): return out
            out.append(i + 1); count[s.split()[1] + (' (lr)' if LR.match(s) else '')] = count.get(s.split()[1] + (' (lr)' if LR.match(s) else ''), 0) + 1
        i = j


def main():
    gen = sys.argv[sys.argv.index('--gen') + 1]; count, functions, touched = {}, 0, 0
    for path in glob.glob(os.path.join(gen, '*_recomp.*.cpp')):
        lines = open(path, encoding='utf-8', newline='').read().split('\n'); gone = set()
        for i, l in enumerate(lines):
            if HEAD.match(l):
                functions += 1; g = body(lines, i + 1, count); touched += bool(g); gone.update(g)
        if gone and '--check' not in sys.argv:
            open(path, 'w', encoding='utf-8', newline='').write('\n'.join(l for i, l in enumerate(lines) if i not in gone))
    print(f'drop_saves: {sum(count.values())} stores in {touched} of {functions} functions', count)


if __name__ == '__main__': main()
