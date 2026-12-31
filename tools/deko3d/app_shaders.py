#!/usr/bin/env python3
"""The port's own shaders (UnleashedRecomp/gpu/shader/*.hlsl) for the deko3d back end.

    python tools/deko3d/app_shaders.py --spirv-cross spirv-cross.exe --uam uam.exe [--out <folder>] [name ...]

DXC (SPIR-V, -DUNLEASHED_DEKO3D, D3D's clip space: no -fvk-invert-y), SPIRV-Cross (Vulkan GLSL 4.60), deko3d_glsl.py,
uam. Writes gpu/shader/<name>.hlsl.deko3d.h with g_<name>_deko3d: a plume::Deko3DShaderBlob (16 bytes: "BDK3", stage,
GLSL size, DKSH size), the GLSL, the DKSH of the variant without specialization constants.
"""
import argparse
import concurrent.futures as cf
import os
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import deko3d_glsl  # noqa: E402

VERTEX = ['copy_vs', 'copy_conditional_vs', 'csd_no_tex_vs', 'csd_vs', 'imgui_vs', 'movie_vs']
PIXEL = ['blend_color_alpha_ps', 'copy_color_ps', 'copy_depth_ps', 'csd_filter_ps', 'enhanced_motion_blur_ps',
         'gaussian_blur_3x3', 'gaussian_blur_5x5', 'gaussian_blur_7x7', 'gaussian_blur_9x9', 'gamma_correction_ps',
         'imgui_ps', 'movie_ps', 'resolve_msaa_color_2x', 'resolve_msaa_color_4x', 'resolve_msaa_color_8x',
         'resolve_msaa_depth_2x', 'resolve_msaa_depth_4x', 'resolve_msaa_depth_8x']


def run(args):
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(' '.join(args[:1]) + ': ' + (r.stderr or r.stdout).strip()[:1500])
    return r.stdout + r.stderr


def build(name, a, folder):
    vertex = name in VERTEX
    src = os.path.join(ROOT, 'UnleashedRecomp', 'gpu', 'shader', name + '.hlsl')
    base = os.path.join(folder, name)
    run([a.dxc, '-T', 'vs_6_0' if vertex else 'ps_6_0', '-HV', '2021', '-all-resources-bound', '-spirv', '-fvk-use-dx-layout',
         '-DUNLEASHED_RECOMP', '-DUNLEASHED_DEKO3D', '-Fo', base + '.spv', src])
    run([a.spirv_cross, base + '.spv', '--version', '460', '--vulkan-semantics', '--relax-nan-checks', '--output', base + '.vk'])
    stage = 'vert' if vertex else 'frag'
    with open(base + '.vk', encoding='utf-8') as f:
        text, _ = deko3d_glsl.convert(f.read(), stage, deko3d_glsl.DEFAULT_UBO_MAP, 'handle')
    # Sampler 0 and an index straight from a constant (below 2^20: the port's own descriptor index): the index is the handle.
    # Masked, Ryujinx does not find its constant and leaves the read out.
    text = re.sub(r'\bdkh\((g_PushConstants\.TextureIndex), 0\)', r'uvec2(uint(\1), 0u)', text)
    glsl = text.encode()
    with open(base + '.glsl', 'wb') as f:
        f.write(glsl)
    log = run([a.uam, '-s', stage, '-o', base + '.dksh', base + '.glsl'])
    with open(base + '.dksh', 'rb') as f:
        dksh = f.read()
    blob = struct.pack('<4I', 0x334B4442, 0 if vertex else 4, len(glsl), len(dksh)) + glsl + dksh
    lines = [','.join(map(str, blob[i:i + 32])) + ',' for i in range(0, len(blob), 32)]
    out = os.path.join(a.out, name + '.hlsl.deko3d.h')
    body = (f'// Made by tools/deko3d/app_shaders.py from {name}.hlsl.\n#pragma once\n'
            f'alignas(16) static const unsigned char g_{name}_deko3d[] = {{\n' + '\n'.join(lines) + '\n};\n')
    if not os.path.exists(out) or open(out).read() != body:
        with open(out, 'w', newline='\n') as f:
            f.write(body)
    return name, len(glsl), len(dksh), log.strip()


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--dxc', default=os.path.join(ROOT, 'tools/XenosRecomp/thirdparty/dxc-bin/bin/x64/dxc.exe'))
    p.add_argument('--spirv-cross', required=True)
    p.add_argument('--uam', required=True)
    p.add_argument('--out', default=os.path.join(ROOT, 'UnleashedRecomp/gpu/shader'))
    p.add_argument('--keep', help='folder that keeps the SPIR-V and the GLSL')
    p.add_argument('names', nargs='*')
    a = p.parse_args()
    a.spirv_cross, a.uam = os.path.abspath(a.spirv_cross), os.path.abspath(a.uam)
    names = a.names or VERTEX + PIXEL
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        folder = a.keep or tmp
        os.makedirs(folder, exist_ok=True)
        with cf.ThreadPoolExecutor(8) as ex:
            for name, job in [(n, ex.submit(build, n, a, folder)) for n in names]:
                try:
                    print('%-28s glsl %6d  dksh %5d  %s' % job.result())
                except Exception as e:  # noqa: BLE001
                    failed += 1
                    print(f'{name}: FAILED: {e}')
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
