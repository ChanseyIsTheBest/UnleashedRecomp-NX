#!/usr/bin/env python3
"""The lists of the scene's natives (patches/natives/native_list.inl, native_hooks.inl, native_all.h) from the line that each n_82XXXXXX.h starts with:

    // GUEST_NATIVE(82XXXXXX, "what it is", "registers it leaves otherwise, because no caller reads them")

"// HOOKED IN gpu/unseen_walk.inl" in the second line: no hook of its own.       python tools/native_lists.py [folder of the natives [address ...]]
"""
import glob, os, re, sys
here = os.path.dirname(os.path.abspath(__file__)); source = os.path.join(here, '..', 'UnleashedRecomp', 'patches', 'natives')
out = sys.argv[1] if len(sys.argv) > 1 else source; only = sys.argv[2:]
lines, hooks, files = [], [], []
for p in sorted(glob.glob(os.path.join(source, 'n_*.h'))):
    a = os.path.basename(p)[2:10]
    if only and a not in only: continue
    t = open(p, encoding='utf-8').read().split('\n'); m = re.match(r'// (GUEST_NATIVE\((\w+), ".*", ".*"\))\s*$', t[0])
    if not m or m[2] != a: sys.exit('%s: no GUEST_NATIVE line first' % p)
    lines.append(m[1]); files.append('#define GN_HAS_%s 1\n' % a + '#include "%s"' % (os.path.basename(p) if out == source else os.path.abspath(p).replace('\\', '/')))
    if not t[1].startswith('// HOOKED IN'): hooks.append('PPC_FUNC(sub_%s) GN_RUN(%s)' % (a, a))
def write(name, text):
    with open(os.path.join(out, name), 'w', encoding='utf-8', newline='\n') as f: f.write('\n'.join(text) + '\n')
write('native_list.inl', ['// Written by tools/native_lists.py. GUEST_NATIVE(address, what it is, the registers it leaves otherwise, because no caller reads them)'] + lines)
write('native_hooks.inl', ['// Written by tools/native_lists.py.'] + hooks)
write('native_all.h', ['// Written by tools/native_lists.py.'] + files)
print(len(lines), 'natives,', len(hooks), 'hooks')
