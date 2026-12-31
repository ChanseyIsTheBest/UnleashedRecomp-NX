#!/usr/bin/env python3
"""The folder in which the renut ultimate base's code generator and its chain of code rules run over this game (docs/SWITCH-DEKO3D.md, "The base's
generator"): the base's tools and headers as they are, without its own game's natives and lists, and this port's sources and lists in their place.
  make_tree.py <checkout of the base> <default.xex> <out folder>
Then, there:  rexglue codegen --ignore-stamp app/renut_manifest.toml   drop_saves.py --gen app/generated   tools/post_codegen.py
and here:     bridge.py UnleashedRecompLib/ppc tools/XenonRecomp/XenonUtils/ppc_context.h UnleashedRecompLib/ppc_base UnleashedRecompLib/ppc_base
(generate.sh does all of it). Needs UnleashedRecompLib/ppc (tools/build-switch.sh, steps 1 to 4): the function list comes from there."""
import os, re, shutil, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__)); PORT = os.path.dirname(os.path.dirname(HERE))
base, xex, out = sys.argv[1:4]
if os.path.isdir(os.path.join(out, 'app', 'generated')): shutil.rmtree(os.path.join(out, 'app', 'generated'))
def tree(a, b, keep):
    if os.path.isdir(b): shutil.rmtree(b)
    for q, ds, fs in os.walk(a):
        ds[:] = [d for d in ds if d not in ('__pycache__', '.git', 'node_modules')]
        for f in fs:
            r = os.path.relpath(os.path.join(q, f), a).replace('\\', '/')
            if keep(r): os.makedirs(os.path.dirname(os.path.join(b, r)), exist_ok=True); shutil.copy2(os.path.join(q, f), os.path.join(b, r))
def put(name, text): os.makedirs(os.path.dirname(os.path.join(out, name)), exist_ok=True); open(os.path.join(out, name), 'w', encoding='utf-8', newline='\n').write(text)
tree(os.path.join(base, 'tools'), os.path.join(out, 'tools'), lambda r: r.endswith(('.py', '.txt', '.json', '.csv', '.toml')))
tree(os.path.join(base, 'sdk', 'include'), os.path.join(out, 'sdk', 'include'), lambda r: r.endswith(('.h', '.inl')))
# The base's copy machinery: its headers. Its .cpp files, natives and lists name its own game's functions, which the hook scan would take for this one's.
tree(os.path.join(base, 'app', 'src', 'cpu'), os.path.join(out, 'app', 'src', 'cpu'),
     lambda r: r.endswith('.h') and not r.startswith('hot/sdk') and r not in ('hot/own_natives.h', 'hot/natives_fixed.h', 'hot/banjo_hand_natives.h'))
shutil.copy2(os.path.join(PORT, 'UnleashedRecompLib', 'base', 'cpu', 'hot', 'banjo_hand_natives.h'), os.path.join(out, 'app', 'src', 'cpu', 'hot'))
for f in ('hand', 'localized', 'prefetch_ab', 'silent_stores'): put(f'app/src/cpu/hot/{f}.txt', '# Sonic Unleashed (docs/SWITCH-DEKO3D.md)\n')
put('app/src/cpu/hot/banjo_hot_opt.inc', '')
config = os.path.join(PORT, 'UnleashedRecompLib', 'config')
import port_hooks # (a function this port replaces gets no copy, whatever the profiles say)
hooks = port_hooks.replaced(os.path.join(PORT, 'UnleashedRecomp'))
lines = open(os.path.join(config, 'machine_copies.txt'), encoding='utf-8').read().splitlines()
keep = [l for l in lines if l.startswith('#') or not any(a in hooks for a in re.findall(r'\b8[0-9A-F]{7}\b', l))]
put('app/src/cpu/hot/localized_bulk.txt', '\n'.join(keep) + '\n'); print(f'make_tree: {len(lines) - len(keep)} functions of machine_copies.txt are replaced by this port: no copy')
shutil.copy2(os.path.join(config, 'prefetch_ahead.txt'), os.path.join(out, 'app', 'src', 'cpu', 'hot', 'prefetch_ahead.txt'))
# This port's sources, for the hook scan (a function the port replaces is never folded into a copy). Without the port's own earlier machine copies, whose
# functions the base's copies take over, and without config_def.h, which names addresses in its remarks only.
tree(os.path.join(PORT, 'UnleashedRecomp'), os.path.join(out, 'app', 'src', 'swa'),
     lambda r: r.endswith(('.cpp', '.h', '.inl')) and r not in ('patches/native_r15_localized.cpp', 'patches/audio_dsp_patches.cpp', 'user/config_def.h'))
for f in ('CMakeLists.txt', 'spin_waits.txt'):
    if os.path.isfile(os.path.join(base, 'app', f)): shutil.copy2(os.path.join(base, 'app', f), os.path.join(out, 'app', f))
for d in ('app/config', 'app/assets', 'out'): os.makedirs(os.path.join(out, d), exist_ok=True)
shutil.copy2(xex, os.path.join(out, 'app', 'assets', 'default.xex'))
sys.exit(subprocess.call([sys.executable, os.path.join(HERE, 'swa_to_base.py'), os.path.join(config, 'SWA.toml'), os.path.join(out, 'app'),
                          os.path.join(PORT, 'UnleashedRecompLib', 'ppc', 'ppc_func_mapping.cpp')]))
