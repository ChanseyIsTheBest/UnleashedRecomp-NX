#!/usr/bin/env python3
"""The originals for the checked build of the scene's natives (patches/native_scene_guard.inl): writes UnleashedRecompLib/ppc_guard/native_guard_code.inl, the
recompiled text (UnleashedRecompLib/ppc/, made by tools/build-switch.sh) of every function in natives/native_list.inl and of all it calls, renamed jt_sub_*, with
every store written down. The renderer's functions are noted with their arguments instead of called. It is the game's code: never committed.

    python tools/native_guard.py [--also 82XXXXXX ...]      --also: functions called through pointers ("stopped at 82XXXXXX" in the check's report)
"""
import glob, os, re, sys
here = os.path.dirname(os.path.abspath(__file__)); root = os.path.join(here, '..'); ppc = os.path.join(root, 'UnleashedRecompLib', 'ppc')
src = os.path.join(root, 'UnleashedRecomp'); natives = os.path.join(src, 'patches', 'natives')
# The port's own functions that only send something to the renderer, and how many arguments each takes (r3 on).
TAKE = {'822C0328'} # a new block of memory: the checker's own (GuardTake)
SENT = {'82BE5CF0': 5, '82BDD218': 2, '82BDD0F8': 5, '82BE02E0': 2, '82BE9818': 3}
# Waits and locks: nothing to compare (the checked call is not the real one).
NOTHING = set()

where, texts = {}, {}
for p in glob.glob(os.path.join(ppc, 'ppc_recomp.*.cpp')):
    texts[p] = open(p, encoding='utf-8').read()
    for m in re.finditer(r'PPC_(?:HOT_)?FUNC_IMPL\(__imp__sub_([0-9A-F]{8})\)', texts[p]): where[m[1]] = (p, m.start())
own = {}
for q, _, fs in os.walk(src):
    for f in fs:
        if f.endswith(('.cpp', '.inl', '.h')):
            for m in re.finditer(r'^[ \t]*(GUEST_FUNCTION_HOOK|GUEST_FUNCTION_STUB)\(\s*(?:sub_)?(8[0-9A-F]{7})\b', open(os.path.join(q, f), encoding='utf-8', errors='replace').read(), re.M): own[m[2]] = m[1]

def text(a):
    p, i = where[a]; b = texts[p][i:]; b = b[:b.index('\n}\n') + 3]
    b = '\n'.join(l for l in b.split('\n') if not l.strip().startswith('//'))
    return b

def change(a, t):
    t = re.sub(r'PPC_(?:HOT_)?FUNC_IMPL\(__imp__sub_' + a + r'\)', 'static void jt_sub_%s(PPCContext& __restrict ctx, uint8_t* base)' % a, t)
    t = re.sub(r'\b(?:__imp__)?sub_([0-9A-F]{8})\(ctx, base\)', r'jt_sub_\1(ctx, base)', t)
    t = t.replace('simde_mm_store_si128((simde__m128i*)(base + ', 'guard_code::St128(base, (')
    t = re.sub(r'PPCStoreConditional32\(reinterpret_cast<uint32_t\*>\(base \+ ([^)]*)\), ', r'guard_code::Cas32(base, \1, ', t)
    t = re.sub(r'__builtin_memcpy\(base \+ ((?:ctx\.)?r\d+\.u32), base \+ ((?:ctx\.)?r\d+\.u32), ([\w.]+)\)', r'guard_code::Copy(base, \1, \2, \3)', t)
    t = re.sub(r'__builtin_memset\(base \+ ((?:ctx\.)?r\d+\.u32), ([\w.]+), ([\w.]+)\)', r'guard_code::Fill(base, \1, \2, \3)', t)
    t = re.sub(r'PPC_CALL_INDIRECT_FUNC\((.*?)\);', r'guest_native::GuardIndirect(ctx, base, \1);', t)
    t = re.sub(r'\.compareBits\(([\w.]+)\.u64, ([\w.]+)\.u64\)', r'.compare(\1.f64, \2.f64)', t) # (the base's header has no compareBits)
    left = re.findall(r'^.*(?:\*\)\s*\(base|mem(?:cpy|set)\(base|PPC_MM_STORE|PPCStoreConditional|__sync|__atomic).*$', t, re.M)
    left = [l for l in left if not re.search(r'= \*\(uint32_t\*\)\(base|simde_mm_load_si128\(\(simde__m128i\*\)\(base', l) or 'store_ps((float*)(base' in l]
    if left: sys.exit('sub_%s: a store in a form this script does not know: %s' % (a, left[0].strip()))
    return t

def main():
    global natives
    args = sys.argv[1:]; folder = os.path.join(root, 'UnleashedRecompLib', 'ppc_guard')
    if '--in' in args: i = args.index('--in'); natives, folder = args[i + 1], args[i + 2]; del args[i:i + 3] # one native alone (a try): its folder of lists, where to write
    also = [a.upper() for a in args[args.index('--also') + 1:]] if '--also' in args else []
    roots = re.findall(r'^GUEST_NATIVE\(([0-9A-F]{8})', open(os.path.join(natives, 'native_list.inl')).read(), re.M)
    known = os.path.join(natives, 'guard_also.txt')
    if os.path.exists(known): also += re.findall(r'\b[0-9A-F]{8}\b', re.sub(r'#.*', '', open(known).read()))
    done, todo, sent, stop = {}, roots + also, set(), set()
    while todo:
        a = todo.pop()
        if a in done or a in sent or a in stop: continue
        if a in SENT: sent.add(a); continue
        if a in TAKE: continue
        if a in own or a not in where: stop.add(a); continue
        done[a] = change(a, text(a)); todo += re.findall(r'\bjt_sub_([0-9A-F]{8})\(', done[a])
    for s in SENT: sent.add(s)
    out = ['// Written by tools/native_guard.py: the game\'s code, never committed.']
    context = open(os.path.join(ppc, 'ppc_context.h'), encoding='utf-8').read() # what a build with the base's code does not have
    for name in ('VectorMaskLConst', 'VectorMaskRConst', 'VectorShiftTableLConst', 'VectorShiftTableRConst'): out.append(re.search(r'alignas\(16\) inline constexpr uint8_t ' + name + r'\[\] =\s*\{.*?\};', context, re.S)[0])
    out.append(re.search(r'inline simde__m128i simde_mm_vctsxs\(simde__m128 src1\)\s*\{.*?\n\}', context, re.S)[0].replace('simde_mm_vctsxs', 'GuardVctsxs')) # (the base has it in a namespace)
    out.append('#define PPC_VECTOR_TABLE(a, index) simde__m128i_from_neon_u8(vqtbl1q_u8(simde__m128i_to_neon_u8(a), simde__m128i_to_neon_u8(index)))')
    for hook in ('SceneGraphNodePrefetchMidAsmHook', 'SceneGraphObjectPrefetchMidAsmHook'): out.append('#define %s(...) ((void)0) // (only asks for memory)' % hook)
    out += ['static void jt_sub_%s(PPCContext& __restrict ctx, uint8_t* base);' % a for a in sorted(done)]
    out += ['static void jt_sub_%s(PPCContext& __restrict ctx, uint8_t*) { GuardNote(ctx, 0x%s, %d); }' % (a, a, SENT[a]) for a in sorted(sent)]
    out += ['static void jt_sub_%s(PPCContext& __restrict ctx, uint8_t*) { GuardTake(ctx); }' % a for a in sorted(TAKE)]
    out += ['static void jt_sub_%s(PPCContext& __restrict ctx, uint8_t*) { GuardStop(0x%s); }' % (a, a) for a in sorted(stop)]
    out += [re.sub(r'\bsimde_mm_vctsxs\(', 'GuardVctsxs(', done[a]) for a in sorted(done)]
    out += ['static PPCFunc* GuardFunction(uint32_t target)\n{\n\tswitch (target)\n\t{'] + ['\tcase 0x%s: return jt_sub_%s;' % (a, a) for a in sorted(set(done) | sent | TAKE)] + ['\t}\n\treturn nullptr;\n}\n']
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, 'native_guard_code.inl'), 'w', encoding='utf-8', newline='\n') as f: f.write('\n'.join(out))
    print('%d natives; %d functions of the game, %d of the renderer noted, %d where the check stops: %s' % (len(roots), len(done), len(sent), len(stop), ' '.join(sorted(stop))))

main()
