#!/usr/bin/env python3
"""The game's shaders for the deko3d build, from its archive to the two files the NRO embeds.

    python tools/deko3d/game_shaders.py --xenos-recomp XenosRecomp.exe --spirv-cross spirv-cross.exe --uam uam.exe
        [--work build/deko3d_shaders] [--fnv fnv1a64.dll] [--merge deko3d_shaders.bin] [--jobs 10] [--dark all|none|<list>] [--from glsl|pack|variants]

1. XenosRecomp (patches/XenosRecomp*.patch, XenosRecomp-deko3d.patch last) translates private/shader_decompressed.ar's
   shaders and saves their SPIR-V, in --jobs processes: XENOS_RECOMP_DEKO3D=1 (constants from uniform buffers, D3D's clip
   space), XENOS_RECOMP_DUMP_DIR, XENOS_RECOMP_PART. private/ has to hold default.xex, default_patched.xex and
   shader_decompressed.ar (tools/build-switch.sh makes the last two).
2. glsl: SPIRV-Cross, then deko3d_glsl.py (bindings, bindless handles).
3. pack: pack_shaders.py (GLSL passes; deko3d_shaders.bin, shader_cache_deko3d.cpp).
4. variants: variants.py (deko3d_variants.bin). About 8 minutes with 10 jobs; what is compiled already is kept.
--spirv-cross and --uam: the base's (its tools/deko3d_build_tools.sh). Everything made here is game data.
"""
import argparse
import concurrent.futures
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LIB = os.path.join(ROOT, 'UnleashedRecompLib')
sys.path.insert(0, HERE)
import deko3d_glsl  # noqa: E402

STEPS = ['spirv', 'glsl', 'pack', 'variants']


def spirv(a, folder):
    os.makedirs(folder, exist_ok=True)
    for name in os.listdir(folder):  # Another archive's shaders would be packed too.
        os.remove(os.path.join(folder, name))

    def part(i):
        env = dict(os.environ, XENOS_RECOMP_DEKO3D='1', XENOS_RECOMP_DUMP_DIR=folder, XENOS_RECOMP_PART=f'{i}/{a.jobs}')
        with open(os.path.join(a.work, f'xenos_recomp_{i}.log'), 'w') as log:
            return subprocess.run([a.xenos_recomp, os.path.join(LIB, 'private'), os.path.join(a.work, f'unused_{i}.cpp'),
                                   os.path.join(ROOT, 'tools', 'XenosRecomp', 'XenosRecomp', 'shader_common.h')],
                                  env=env, stdout=log, stderr=log).returncode
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        codes = list(pool.map(part, range(a.jobs)))
    made, rows = (sum(n.endswith(e) for n in os.listdir(folder)) for e in ('.spv', '.row'))
    print(f'spirv: {made} of {rows} shaders')
    if any(codes) or made < rows or not rows:
        sys.exit(f'game_shaders: XenosRecomp failed ({codes}); see {a.work}')


def glsl(a, source, folder):
    os.makedirs(folder, exist_ok=True)

    def one(name):
        h, stage, _ = name.split('.')
        out = os.path.join(folder, f'{stage}_{h}.glsl')
        r = subprocess.run([a.spirv_cross, os.path.join(source, name), '--version', '460', '--vulkan-semantics', '--relax-nan-checks',
                            '--output', out + '.vk'], capture_output=True, text=True)
        if r.returncode:
            return f'{name}: {(r.stderr or r.stdout).strip()[:200]}'
        try:
            text, _ = deko3d_glsl.convert(open(out + '.vk', encoding='utf-8').read(), 'frag' if stage == 'ps' else 'vert',
                                          deko3d_glsl.DEFAULT_UBO_MAP, 'handle')
        except deko3d_glsl.Unsupported as e:
            return f'{name}: {e}'
        open(out, 'w', encoding='utf-8', newline='\n').write(text)
        os.remove(out + '.vk')
        return None
    names = sorted(n for n in os.listdir(source) if n.endswith('.spv'))
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        errors = [e for e in pool.map(one, names) if e]
    print(f'glsl: {len(names) - len(errors)} of {len(names)} shaders')
    if errors:
        sys.exit('\n'.join(errors[:10]))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--xenos-recomp')
    ap.add_argument('--spirv-cross')
    ap.add_argument('--uam', required=True)
    ap.add_argument('--work', default=os.path.join(ROOT, 'build', 'deko3d_shaders'))
    ap.add_argument('--fnv')
    ap.add_argument('--merge', action='append', default=[], help="variants.py's: a console's cache/deko3d_shaders.bin")
    ap.add_argument('--dark', default='all', help="variants.py's: the forms for black lights to compile")
    ap.add_argument('--jobs', type=int, default=10)
    ap.add_argument('--from', dest='first', choices=STEPS, default='spirv')
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    for tool in ('xenos_recomp', 'spirv_cross', 'uam'):
        if getattr(a, tool):
            setattr(a, tool, os.path.abspath(getattr(a, tool)))
    steps = STEPS[STEPS.index(a.first):]
    if 'spirv' in steps and not a.xenos_recomp or 'glsl' in steps and not a.spirv_cross:
        ap.error('--xenos-recomp and --spirv-cross are needed for the first steps')
    os.makedirs(a.work, exist_ok=True)
    dump, texts = os.path.join(a.work, 'spirv'), os.path.join(a.work, 'glsl')
    if 'spirv' in steps:
        spirv(a, dump)
    if 'glsl' in steps:
        glsl(a, dump, texts)
    if 'pack' in steps:
        out = os.path.join(LIB, 'shader')
        subprocess.run([sys.executable, os.path.join(HERE, 'pack_shaders.py'), '--glsl', texts, '--spirv', dump, '--uam', a.uam, '--jobs', str(a.jobs),
                        '--out-bin', os.path.join(out, 'deko3d_shaders.bin'),
                        '--out-cpp', os.path.join(out, 'shader_cache_deko3d.cpp')], check=True)
    subprocess.run([sys.executable, os.path.join(HERE, 'variants.py'), '--uam', a.uam, '--jobs', str(a.jobs), '--dark', a.dark] +
                   (['--fnv', a.fnv] if a.fnv else []) + [x for m in a.merge for x in ('--merge', m)], check=True)


if __name__ == '__main__':
    main()
