#!/usr/bin/env python3
"""SWA.toml (XenonRecomp's settings) in the words of the renut ultimate base's generator: writes app/renut_config.toml,
app/renut_manifest.toml and app/config/renut_hooks.toml / renut_funcs.toml.   swa_to_base.py <SWA.toml> <app folder> [ppc_func_mapping.cpp]
With the third argument every function start of the port's current code is given too, so that both generators cut the program alike."""
import os, sys, tomllib
swa = tomllib.load(open(sys.argv[1], 'rb')); app = sys.argv[2]
keys = '''cr_as_local ctr_as_local xer_as_local reserved_as_local skip_lr skip_msr dform_disp_split fctiwz_inline fcti_inline dcbt_prefetch
rotate_word_shifts fp_compares_modeless fp_mode_lookahead fp_mode_lookahead_past_branch fp_copy_pairs fp_copy_forwarding div_inline
fp_moves_modeless non_volatile_as_local elide_lr_stores non_argument_as_local'''.split()
m = swa['main']
out = ['includes = ["config/renut_funcs.toml", "config/renut_hooks.toml"]', ''] + [k + ' = true' for k in keys]
out += [f'setjmp_address = 0x{m["setjmp_address"]:08X}', f'longjmp_address = 0x{m["longjmp_address"]:08X}', '']
for e in m['invalid_instructions']:
    if e['data']:  # (zero words are padding for both)
        out += ['[[invalid_instructions]]', f'data = 0x{e["data"]:08X}', f'size = {e["size"]}', '']
open(os.path.join(app, 'renut_config.toml'), 'w', newline='\n').write('\n'.join(out) + '\n')
open(os.path.join(app, 'renut_manifest.toml'), 'w', newline='\n').write('''[project]
sdk_version = "0.10.0"
name = "renut"

[entrypoint]
file_path = "assets/default.xex"
out_directory_path = "generated"
includes = [
 "renut_config.toml"
]
''')
inside = [f for f in m['functions'] if any(g is not f and g['address'] < f['address'] < g['address'] + g['size'] for g in m['functions'])]
for f in inside:  # (the base's generator refuses overlapping functions: the outer one holds the code)
    m['functions'].remove(f); print(f'inside another function, left out: 0x{f["address"]:08X}')
open(os.path.join(app, 'config', 'renut_funcs.toml'), 'w', newline='\n').write(
    '[functions]\n' + ''.join(f'0x{f["address"]:08X} = {{ size = 0x{f["size"]:X} }}\n' for f in m['functions']))
if len(sys.argv) > 3:
    import re
    have = {f['address'] for f in m['functions']} | {f['address'] for f in inside}
    more = [int(a, 16) for a in re.findall(r'\{ 0x([0-9A-F]{8}), sub_', open(sys.argv[3]).read())]
    sized = [(f['address'], f['address'] + f['size']) for f in m['functions']]
    within = [a for a in more if a not in have and any(x < a < y for x, y in sized)]
    for a in within:
        print(f'inside a function with a size, left out: 0x{a:08X}')
    more = [a for a in more if a not in have and a not in within]
    open(os.path.join(app, 'config', 'renut_funcs.toml'), 'a', newline='\n').write(''.join(f'0x{a:08X} = {{ }}\n' for a in more))
    print(len(more), 'more function starts from', sys.argv[3])
hooks = []
for h in swa.get('midasm_hook', []):
    hooks.append('[[midasm_hook]]')
    for k, v in h.items():
        hooks.append(f'{k} = ' + (f'0x{v:08X}' if 'address' in k else 'true' if v is True else 'false' if v is False else
                                  '[' + ', '.join(f'"{r}"' for r in v) + ']' if isinstance(v, list) else f'"{v}"'))
    hooks.append('')
open(os.path.join(app, 'config', 'renut_hooks.toml'), 'w', newline='\n').write('\n'.join(hooks))
print(len(m['functions']), 'functions,', len(swa.get('midasm_hook', [])), 'hooks,', sorted({k for h in swa['midasm_hook'] for k in h}))
