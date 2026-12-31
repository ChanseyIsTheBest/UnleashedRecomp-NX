#!/usr/bin/env python3
"""The port's own headers for a build of the base's generated code: one register block for the whole program (the base's, rex/ppc/context.h),
the PPC_ macros the port's code is written with, C names for the game's functions, and the function table.
  bridge.py <old ppc folder> <XenonUtils/ppc_context.h> <generated folder> <out folder>
Writes ppc_config.h, ppc_context.h, ppc_recomp_shared.h, hot_shard_<k>.cpp and appends the end of the bridge to the generated *_pch.h."""
import glob, os, re, sys
old, context, gen, out = sys.argv[1:5]
os.makedirs(out, exist_ok=True)
read = lambda p: open(p, encoding='utf-8').read().replace('\r\n', '\n')
def write(name, text):
    p = os.path.join(out, name)
    if not os.path.isfile(p) or read(p) != text: open(p, 'w', encoding='utf-8', newline='\n').write(text)
pch_path = glob.glob(os.path.join(gen, '*_pch.h'))[0]
pch = read(pch_path)
NOTE = '// Made by tools/base-codegen/bridge.py (docs/SWITCH-DEKO3D.md, "The base\'s generator").\n'

config = re.sub(r'\n// switch-codegen-pass\n(?:#define [^\n]*\n)*', '\n', read(os.path.join(old, 'ppc_config.h')))
rex = re.findall(r'^#define REX_CONFIG_\w+$', pch, re.M)
want = {'PPC' + r[len('#define REX'):] for r in rex if 'H_INCLUDED' not in r}
have = set(re.findall(r'PPC_CONFIG_(?!H_INCLUDED)\w+', config))
if want != have: sys.exit(f'bridge: other registers in the block: {want ^ have}')
rex_lines = ''.join(f'#ifndef {r.split()[1]}\n{r}\n#endif\n' for r in rex)
write('ppc_config.h', config.replace('#pragma once\n', '#pragma once\n' + NOTE, 1).replace('\n#ifdef PPC_INCLUDE_DETAIL', '\n' + rex_lines + '\n#ifdef PPC_INCLUDE_DETAIL', 1))

text = read(context)
head = text[:text.index('typedef void PPCFunc(')]
cut = lambda t, a, b: t[:t.index(a)] + t[t.index(b, t.index(a)):]
head = cut(head, '// GCC does not provide the Clang/MSVC builtins', '// [Switch] Round 15 (XENON_RECOMP_EXPLICIT_FMA)')
for a, b in ((r'#define PPC_FUNC(x) void x(', r'#define PPC_FUNC(x) extern "C" void x('), ('#define PPC_FUNC_IMPL(x) extern "C" PPC_FUNC(x)', '#define PPC_FUNC_IMPL(x) PPC_FUNC(x)'),
             ('#define PPC_EXTERN_FUNC(x) extern PPC_FUNC(x)', '#define PPC_EXTERN_FUNC(x) PPC_FUNC(x)')):
    if head.count(a) != 1: sys.exit('bridge: not found once: ' + a)
    head = head.replace(a, b)
head = re.sub(r'\n#define PPC_WEAK_FUNC\(x\)[^\n]*', '', head)
head = re.sub(r'#define PPC_FUNC_PROLOGUE\(\)[^\n]*', '#define PPC_FUNC_PROLOGUE() do { if (((size_t)base & 0x1F) != 0) __builtin_unreachable(); } while (0)', head)
types = '''
// The register block, the registers' types and the vector helpers: the base's, the same for the game's code and the port's.
#ifndef REX_DEFAULT_VISIBILITY // (only the game's own files want every later declaration hidden)
#define REX_DEFAULT_VISIBILITY
#endif
#include <rex/ppc.h>
#include <rex/chrono/guest_clock.h>
#include "unleashed_context_check.h"
// Two vector helpers that this port's own natives (patches/native_hot_patches.cpp) call by their old names; the same results.
using rex::ppc::simde_mm_cvtepu32_ps_;
using rex::ppc::simde_mm_perm_epi8_;

#endif
'''
write('ppc_context.h', head.replace('#define PPC_CONTEXT_H_INCLUDED\n', '#define PPC_CONTEXT_H_INCLUDED\n' + NOTE, 1) + types)

shared = read(os.path.join(old, 'ppc_recomp_shared.h'))
names = set(re.findall(r'^PPC_EXTERN_FUNC\((\w+)\);', shared, re.M))
decl = set(re.findall(r'^DECLARE_REX_FUNC\((\w+)\)', read(glob.glob(os.path.join(gen, '*_funcs.h'))[0]), re.M))
lost = sorted(n for n in names if n not in decl and not n.startswith('__imp__') and n != '_xstart')
write('ppc_recomp_shared.h', re.sub(r'^PPC_EXTERN_FUNC\(_xstart\);\n', 'PPC_EXTERN_FUNC(xstart);\n#define _xstart xstart\n', shared, flags=re.M))
print('bridge:', len(names), 'functions declared here,', len(decl), 'there; not there:', *lost[:8])

# Four letters of the read-only data that this port writes at run time (patches/object_patches.cpp: the button names): no rule may have made one a constant.
WRITTEN = re.compile(rb'REX_RO\w*\(0x820C(?:29C|29D|29F|2A0)[0-9A-F],')
for p in glob.glob(os.path.join(gen, '*_recomp.*.cpp')) + glob.glob(os.path.join(gen, 'hot', '*.h')):
    if m := WRITTEN.search(open(p, 'rb').read()): sys.exit(f'bridge: {p}: a constant this port writes over: {m.group().decode()}')

# No copy of a function this port replaces, and none folded into another copy: its replacement would never run.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import port_hooks
hooks = port_hooks.replaced(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'UnleashedRecomp')); wrong = {}
for p in glob.glob(os.path.join(gen, 'hot', 'n_*.h')):
    t = read(p); root = os.path.basename(p)[2:10]
    for x in {root, *re.findall(r'\bvoid [fo]_sub_([0-9A-F]{8})\(', t)}:
        if x in hooks: wrong.setdefault(x, []).append(root)
for p in glob.glob(os.path.join(gen, '*_recomp.*.cpp')):
    for x in set(re.findall(r'\b(?:inl_|__imp__)sub_([0-9A-F]{8})\(ctx', read(p))):
        if x in hooks: wrong.setdefault(x, []).append(os.path.basename(p))
if wrong: sys.exit('bridge: replaced by this port, but copied or folded in: ' + ', '.join(f'{x} ({hooks[x]}) in {w[0]}' for x, w in sorted(wrong.items())))
print('bridge:', len(hooks), 'functions replaced by this port, none of them copied or folded into a copy')

# The files that compile the machine copies (tools/localize_native.py --bulk writes hot/banjo_hot_bulk_<k>.inc).
shards = sorted(int(re.search(r'_(\d+)\.inc$', p).group(1)) for p in glob.glob(os.path.join(gen, 'hot', 'banjo_hot_bulk_*.inc')))
for k in shards:
    write(f'hot_shard_{k}.cpp', NOTE + f'#include "cpu/banjo_hot_prelude.h"\n#include "hot/banjo_hot_bulk_{k}.inc"\n')
for p in glob.glob(os.path.join(out, 'hot_shard_*.cpp')):
    if int(re.search(r'_(\d+)\.cpp$', p).group(1)) not in shards: os.remove(p)
print('bridge:', len(shards), 'files of machine copies')

END = '\n// ---- unleashed: the end of the bridge ----\n#include "unleashed_bridge_end.h"\n'
if END not in pch: open(pch_path, 'a', encoding='utf-8', newline='\n').write(END)
