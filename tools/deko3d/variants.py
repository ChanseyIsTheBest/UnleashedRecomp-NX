#!/usr/bin/env python3
"""The shader variants the game's pipelines need, compiled on the PC and packed for the NRO.

    python tools/deko3d/variants.py --uam <base>/out/deko3d_tools/uam-build/uam.exe [--count] [--jobs 12] [--work <folder>]
        [--merge deko3d_shaders.bin ...]

A variant is a shader's GLSL with values for its specialization constants (0-3 vertex, 4 and 909 pixel: deko3d_port.h). Without
this the console compiles each one the first time a pipeline needs it. They are worked out as video.cpp does it:
  - every material: the game's shader lists (private/shader_decompressed.ar) name the pixel and vertex shaders that are
    drawn together; the states are CompileMeshPipeline's and CompileParticleMaterialPipeline's;
  - every pipeline of gpu/cache/pipeline_state_cache.h;
  - ASKED below: what runs of the game had to compile itself ("uam: BLOCKING" in stderr.log);
  - what a console had to compile itself (--merge: its <folder>/cache/deko3d_shaders.bin, the same compiler's).
Each pipeline comes in the forms the render thread picks from: skinning not known, off, on; shadow gather known or not.
A variant that is missing here is compiled on the console, as before: this decides stutter, not the picture.

Writes UnleashedRecompLib/shader/deko3d_variants.bin, game data (that folder's .gitignore):
  "URDV", u32 version 1, u32 count, u32 dictionary bytes, u32 table offset, u32 data offset, 2 x u32 0
  the zstd dictionary; the table, sorted by key: u64 key (FNV-1a 64 of the variant's text), u32 offset, u32 frame bytes,
  u32 DKSH bytes, u32 0; one zstd frame each, made with the dictionary.
"""
import argparse
import collections
import concurrent.futures
import hashlib
import os
import re
import struct
import subprocess
import sys
import threading

import pack_shaders
import port_passes

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SHADERS = os.path.join(ROOT, 'UnleashedRecompLib', 'shader')

# shader_common.h
R11G11B10, ALPHA_TEST, BICUBIC, COVERAGE, REVERSE_Z = 1, 2, 4, 8, 16
UBO, TEXTURE_SIZE, GATHER = 1 << 8, 1 << 9, 1 << 11
BONES, HAS_BONES, COLOR_SHIFT = 1 << 14, 1 << 15, 16
EARLY_OUT, GATHER_KNOWN, SINK, SKIP_ALPHA, SKIP_ZERO = 1 << 20, 1 << 21, 1 << 22, 1 << 23, 1 << 24
ALWAYS = UBO | TEXTURE_SIZE | GATHER
EARLY_Z = 909  # A constant of its own: depth is tested before the pixel shader (video.cpp, CreateGraphicsPipeline).


# ---- the game's archive
def archive():
    d = open(os.path.join(ROOT, 'UnleashedRecompLib', 'private', 'shader_decompressed.ar'), 'rb').read()
    files, at = {}, 16
    while at < len(d):
        size, length, offset = struct.unpack_from('<3I', d, at)
        name = d[at + 20:d.index(b'\0', at + 20)].decode('latin1')
        files[name] = d[at + offset:at + offset + length]
        at += size
    return files


def u32(b, at):
    return struct.unpack_from('>I', b, at)[0]


def text_at(b, at):
    return b[at:b.index(b'\0', at)].decode('latin1')


def shader_list(b):
    """[(name, pixel shader, [(name, vertex shader)])]"""
    r, out = b[24:], []
    for i in range(u32(r, 0)):
        p = u32(r, u32(r, 4) + 4 * i)
        _, name, pixel, count, table = struct.unpack_from('>5I', r, p)
        vertex = []
        for k in range(count):
            _, vname, shader = struct.unpack_from('>3I', r, u32(r, table + 4 * k))
            vertex.append((text_at(r, vname), text_at(r, shader)))
        out.append((text_at(r, name), text_at(r, pixel), vertex))
    return out


class Shaders:
    def __init__(self):
        from compression import zstd
        d = open(os.path.join(SHADERS, 'deko3d_shaders.bin'), 'rb').read()
        magic, version, count, dictionary, table, data = struct.unpack_from('<4s5I', d)
        assert magic == b'URDK' and version == 3
        self.zdict = zstd.ZstdDict(d[32:32 + dictionary], is_raw=True) if d[32:36] != b'\x37\xa4\x30\xec' else zstd.ZstdDict(d[32:32 + dictionary])
        self.raw, self.data, self.zstd = d, data, zstd
        self.rows = {}
        for i in range(count):
            r = struct.unpack_from('<Q14I', d, table + 64 * i)
            self.rows[r[0]] = r
        masks = open(os.path.join(SHADERS, 'shader_cache_deko3d.cpp')).read()
        self.mask = {int(m.group(1), 16): int(m.group(2))
                     for m in re.finditer(r'\{ (0x\w+), (\d+),', masks)}
        if not self.mask:
            sys.exit('variants: no specConstantsMask in shader_cache_deko3d.cpp')

        self.early_z = {}

    def has_early_z(self, h):
        """Pass earlyz put its constant in the text (the shader discards)."""
        if h not in self.early_z:
            self.early_z[h] = b'SPIRV_CROSS_CONSTANT_ID_909' in self.glsl(h)
        return self.early_z[h]

    def glsl(self, h):
        r = self.rows[h]
        at = self.data + r[1]
        return self.zstd.decompress(self.raw[at:at + r[2]], zstd_dict=self.zdict)

    def stage(self, h):
        return self.rows[h][6]

    def kills(self, h):
        return self.rows[h][7] >> 8 & 255

    def writes_depth(self, h):
        return self.rows[h][7] & 2 != 0

    def inputs(self, h):
        """A pixel shader's input components, 4 bits a location."""
        return self.rows[h][8:11]

    def bits(self, h):
        return self.rows[h][11:15]


# ---- video.cpp
def blend_skip(blend, target, zwrite, state, mask):
    """BlendSkipBits. blend: None or (src, dst, op, src alpha, dst alpha, op alpha); mask: the colour write mask."""
    if blend is None or state & COVERAGE or zwrite or target not in ('R8_UNORM', 'R16G16_UNORM', 'R8G8B8A8_UNORM',
                                                                     'B8G8R8A8_UNORM', 'R16G16B16A16_UNORM'):
        return 0
    src, dst, op, _, dsta, opa = blend
    keeps = lambda o: o in ('ADD', 'REV_SUBTRACT')
    one = lambda f, zero: f in ('ONE', 'INV_SRC_ALPHA') or (zero and f == 'INV_SRC_COLOR')
    color, alpha = mask & 7, mask & 8
    if (not color or (src in ('SRC_ALPHA', 'ZERO') and one(dst, False) and keeps(op))) and (not alpha or (one(dsta, True) and keeps(opa))):
        return SKIP_ALPHA
    if (not color or (one(dst, True) and keeps(op))) and (not alpha or (one(dsta, True) and keeps(opa))):
        return SKIP_ZERO
    return 0


def pre_pass(state, blend, target, depth, zwrite):
    """Whether draws of this pipeline may join a depth pre-pass (scene_rules.h, PrepassRoleOf)."""
    return target is not None and depth and zwrite and blend is None and not state & (ALPHA_TEST | COVERAGE)


def lean_variant(state, bits):
    """A vertex shader's position-only form: what a pipeline without a pixel shader takes."""
    return ((0, state & bits[0]),) + tuple((i + 1, every & bits[i + 1]) for i, every in enumerate((0xFFFFFFFF, 0xFFFFFFFF, 0xFF)))


# The vertex shaders a depth pre-pass may draw with in that form (lean_positions.py makes the list, scene_passes.inl reads it).
LEAN_FILE = ('UnleashedRecomp', 'gpu', 'scene_lean_shaders.inl')


def lean_shaders():
    path = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), *LEAN_FILE)
    if not os.path.isfile(path):
        return []
    return sorted(int(x, 16) for x in re.findall(r'^0x([0-9A-F]{16}),$', open(path, encoding='utf-8').read(), re.M))


def write_lean_shaders(path, hashes):
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write('// Made by tools/deko3d/lean_positions.py: vertex shaders whose position-only form gives the same position to the last bit\n'
                '// (SwitchDepthPrepassLeanVertices). Sorted.\n')
        f.writelines(f'0x{h:016X},\n' for h in hashes)


def dark_forms(names):
    """The bits of --dark's names: the number of black local lights, counted from the last one, after an e if the eye light is black too."""
    names = {'none': '', 'all': '1,2,3,4,e0,e1,e2,e3,e4'}.get(names, names)
    return [port_passes.EYE_DARK * (n[0] == 'e') | int(n.lstrip('e')) << port_passes.LOCAL_DARK_SHIFT for n in names.split(',') if n]


class Wanted:
    def __init__(self, shaders, bicubic):
        self.s, self.bicubic = shaders, bicubic
        self.variants = collections.defaultdict(set)
        self.pipelines = 0
        self.dark = dark_forms('all')
        self.lean = frozenset(lean_shaders())

    def add(self, vs, ps, state, blend, target, depth, zwrite, mask):
        """One sanitized pipeline in all the forms the render thread picks from."""
        s = self.s
        if vs not in s.rows or (ps is not None and ps not in s.rows):
            return
        self.pipelines += 1
        if not mask:
            blend, target = None, None
        allowed = s.mask[vs] | (s.mask[ps] if ps is not None else 0)
        skip = blend_skip(blend, target, zwrite and depth, state, mask)
        state |= EARLY_OUT | skip | (SINK if state & ALPHA_TEST or skip & SKIP_ALPHA else 0)
        state = state & allowed | ALWAYS
        if ps is not None and target is None and depth and not state & (ALPHA_TEST | COVERAGE) and not s.kills(ps) and not s.writes_depth(ps):
            ps = None  # The pipeline is built without its pixel shader.
        # The vertex shader: outputs that nothing reads, skinning.
        read = (0, 0, 0) if ps is None else s.inputs(ps)
        unused = [~r & every for r, every in zip(read, (0xFFFFFFFF, 0xFFFFFFFF, 0xFF))]
        bits = s.bits(vs)
        for bones in (0, BONES, BONES | HAS_BONES) if s.mask[vs] & BONES else (0,):
            self.variants[vs].add(((0, (state | bones) & bits[0]),) + tuple((i + 1, unused[i] & bits[i + 1]) for i in range(3)))
            if vs in self.lean and pre_pass(state, blend, target, depth, zwrite):
                self.variants[vs].add(lean_variant(state | bones, bits))
        if ps is None:
            return
        # The pixel shader: outputs that nothing uses, shadow gather known.
        written = mask if target is not None else 0
        used = written
        if blend is not None and written & 7 and any(f in ('SRC_ALPHA', 'INV_SRC_ALPHA', 'SRC_ALPHA_SAT') for f in blend[:2]):
            used |= 8
        if state & (ALPHA_TEST | COVERAGE):
            used |= 8
        state |= (~used & 15) << COLOR_SHIFT
        early = (EARLY_Z, 1 if depth and not zwrite and s.has_early_z(ps) else 0)
        for gather in (0, GATHER_KNOWN):
            self.variants[ps].add(((4, (state | gather) & s.bits(ps)[0]), early))
        # Black lights (port_passes.py, dark): only with the gathers known, as they are once a scene's shadow map is bound.
        for dark in self.dark:
            self.variants[ps].add(((4, (state | GATHER_KNOWN | dark) & s.bits(ps)[0]), early))


BLEND = ('SRC_ALPHA', 'INV_SRC_ALPHA', 'ADD', 'SRC_ALPHA', 'INV_SRC_ALPHA', 'ADD')


def from_lists(w, files):
    import xxhash
    code = {}

    def shader(name, stage):
        """The hash of a .pixelshader / .vertexshader file's code."""
        key = name + stage
        if key not in code:
            b = files.get(name + ('.pixelshader' if stage == 'x' else '.vertexshader'))
            c = b and files.get(text_at(b, 24 + u32(b, 24)) + ('.xpu' if stage == 'x' else '.xvu'))
            code[key] = c and xxhash.xxh3_64_intdigest(c[:u32(c, 4) + u32(c, 8)])
        return code[key]

    PIXEL = ['_NoLight', '_NoGI', '_ConstTexCoord']
    pixel_forms = [''.join(p for i, p in enumerate(PIXEL) if n >> i & 1) for n in range(8)]
    missing = set()
    for name, b in sorted(files.items()):
        if not name.endswith('.shader-list'):
            continue
        sky, particle = 'Sky' in name, 'Particle' in name or 'Sparkle' in name
        for permutation, pixel, vertex in shader_list(b):
            if permutation not in ('default', 'instancing'):
                continue
            pixels = [(form, h) for form in pixel_forms if (h := shader(pixel + form, 'x'))]
            for kind, vname in vertex:
                vertices = [(form, h) for form in ('', '_ConstTexCoord') if (h := shader(vname + form, 'v'))]
                if not pixels or not vertices:
                    missing.add(name)
                pairs = {(v, p) for vf, v in vertices for pf, p in pixels
                         if vf == ('_ConstTexCoord' if '_ConstTexCoord' in pf else '') or len(vertices) == 1 or
                         not any(('_ConstTexCoord' in f) == (vf != '') for f, _ in pixels)}
                for v, p in sorted(pairs):
                    for normal in (0, R11G11B10):
                        for gi in (0, BICUBIC) if w.bicubic else (0,):
                            base = normal | gi | (0 if sky else REVERSE_Z)
                            for target in ('R16G16B16A16_FLOAT', 'R8G8B8A8_UNORM'):
                                w.add(v, p, base, None, target, True, not sky, 15)
                                if not particle:
                                    w.add(v, p, base | ALPHA_TEST, None, target, True, not sky, 15)
                                w.add(v, p, base, BLEND, target, True, False, 15)
                                w.add(v, p, base, ('SRC_ALPHA', 'ONE') + BLEND[2:], target, True, False, 15)
                                if particle:
                                    w.add(v, p, base, ('ONE', 'ONE') + BLEND[2:], target, True, False, 15)
    # The shadow map and the velocity map (CompileMeshPipeline).
    for normal in (0, R11G11B10):
        w.add(0x8E4BB23465BD909E, None, normal, None, None, True, True, 0)
        w.add(0xDD4FA7BB53876300, 0xE2ECA594590DDE8B, normal | ALPHA_TEST, None, None, True, True, 0)
        for vs in (0x4620B236DC38100C, 0x99DC3F27E402700D):
            w.add(vs, 0xBBDB735BEACC8F41, normal | REVERSE_Z, None, 'R8G8B8A8_UNORM', True, True, 15)
    return missing


def from_list_file(w):
    text = open(os.path.join(ROOT, 'UnleashedRecomp', 'gpu', 'cache', 'pipeline_state_cache.h')).read()
    clean = re.sub(r'reinterpret_cast<\w+\*>\((\w+)\)|\w+::(\w+)', lambda m: m.group(1) or m.group(2), text)
    for row in re.findall(r'^\{(.*)\},?\s*$', clean, re.M):
        f = [x.strip() for x in re.sub(r'\{.*?\}', 'strides', row).split(',')]
        (vs, ps, _, _, zenable, zwrite, src, dst, _, _, blending, op, _, _, srca, dsta, opa, mask, _, _, target, depth, _,
         coverage, state) = f
        w.add(int(vs, 16), int(ps, 16) or None if ps.startswith('0x') else None, int(state, 16),
              (src, dst, op, srca, dsta, opa) if blending == 'true' else None, target if target != 'UNKNOWN' else None,
              zenable == 'true' and depth != 'UNKNOWN', zwrite == 'true', int(mask, 16))


# Shader, constants: variants that neither the lists nor the list file lead to, seen in stderr.log.
ASKED = [
    (0x31173204A896098A, {4: 8389122}),
    (0x996F5A774A646D92, {4: 8388610}),
    (0xD738D79626374EBE, {0: 17, 1: 0xFFFFFFFF, 2: 0xFFFFFFFF, 3: 255}),
    (0xDD4FA7BB53876300, {1: 0xFFFFFFFF, 2: 0xFFFFFFFF, 3: 255}),
    # The world map: three of the four local lights are black (pass dark).
    (0x1004C92D5461F561, {4: 0x18300A00}),
    (0x0D689A9BACD1969D, {4: 0x18300A00}),
    (0x9100A7ED01211049, {4: 0x18300A00, 909: 1}),
    (0x84AB34B160F08909, {4: 0x18300A00, 909: 1}),
    (0x0965929BAA69F0AE, {}),
    (0x135289E4F64C6EEA, {}),
    (0x6DE86503F8AA38E2, {}),
]


def from_runs(w):
    for h, constants in ASKED:
        if h in w.s.rows:
            w.variants[h].add(tuple((i, constants.get(i, 0)) for i in ((4, EARLY_Z) if w.s.stage(h) == 4 else range(4))))


# ---- compiling
COMPILER_TAG = b'uam110-sw8-bnxA\0'  # deko3d_port.cpp

FNV = 0xcbf29ce484222325


def fnv1a64(data):
    h = FNV
    for b in data:
        h = (h ^ b) * 0x100000001b3 & 0xffffffffffffffff
    return h


def fast_fnv(library):
    import ctypes
    lib = ctypes.CDLL(library)
    lib.fnv1a64.restype, lib.fnv1a64.argtypes = ctypes.c_uint64, [ctypes.c_char_p, ctypes.c_size_t]
    return lambda data: lib.fnv1a64(data, len(data))


def variant_text(glsl, constants):
    """plume_deko3d.cpp's loadVariant: a define for each constant whose value is not its default (0), after the first line."""
    defines = b''.join(b'#define SPIRV_CROSS_CONSTANT_ID_%d %du\n' % (i, v) for i, v in constants if v)
    line = glsl.index(b'\n') + 1
    return glsl[:line] + defines + glsl[line:]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--uam')
    ap.add_argument('--count', action='store_true', help='only say how many there are')
    ap.add_argument('--jobs', type=int, default=12)
    ap.add_argument('--work', default=os.path.join(ROOT, 'build', 'deko3d_variants'), help='compiled ones are kept here by key')
    ap.add_argument('--fnv', help="the base's out/fnv1a64.dll (80 times faster than the loop here)")
    ap.add_argument('--bicubic', action='store_true', help='also with GITextureFiltering Bicubic (off by default on the Switch)')
    ap.add_argument('--dark', default='all', help='black lights (port_passes.py, dark) to compile for: all, none, or a list of 1-4 and e0-e4 '
                    '(the last 1-4 local lights; e: the eye light too)')
    ap.add_argument('--order', action=argparse.BooleanOptionalAction, default=True, help='pixel shaders with their instructions in the order that needs fewer registers '
                    '(uam patch 44; on by default since the console timed it, 30 Dec 2026; --no-order). Their files in --work have a name of their own')
    ap.add_argument('--hand-out', action=argparse.BooleanOptionalAction, default=True, help='every shader with its six barriers given by what the waits cost (uam patch 45; '
                    'on by default); names of their own too')
    ap.add_argument('--share', action=argparse.BooleanOptionalAction, default=True, help='texture reads at the same place share its registers, and a lone handle takes no '
                    'empty one with it (uam patch 46; on by default); names of their own too')
    ap.add_argument('--merge', action='append', default=[], help='a console\'s cache/deko3d_shaders.bin')
    ap.add_argument('--part', default='0/1', help='n/m: compile only this part (several PCs or runs), pack nothing')
    ap.add_argument('--out', default=os.path.join(SHADERS, 'deko3d_variants.bin'))
    a = ap.parse_args()

    s = Shaders()
    w = Wanted(s, a.bicubic)
    w.dark = dark_forms(a.dark)
    from_list_file(w)
    listed = {h: set(v) for h, v in w.variants.items()}
    missing = from_lists(w, archive())
    from_runs(w)
    total = sum(len(v) for v in w.variants.values())
    pixel = sum(len(v) for h, v in w.variants.items() if s.stage(h) == 4)
    print(f'{w.pipelines} pipelines: {total} variants ({total - pixel} vertex, {pixel} pixel) of {len(w.variants)} shaders; '
          f'{sum(map(len, listed.values()))} from the list file; {len(missing)} shader lists without code; '
          f'{len(s.rows) - len(w.variants)} shaders in no pipeline')
    if a.count:
        worst = sorted(w.variants.items(), key=lambda x: -len(x[1]))[:5]
        print('most variants:', ', '.join(f'{h:016X} {len(v)}' for h, v in worst))
        return

    fnv = fast_fnv(a.fnv) if a.fnv else fnv1a64
    # A folder for each compiler: the names below are of the source text, and a new uam.exe must not find the old one's code (2026-12-30).
    with open(a.uam, 'rb') as f:
        compiler = hashlib.sha1(f.read())
    for name in ('UAM_BANJO_FLAGS', 'UAM_BANJO_FLAGS2'):
        compiler.update(f'{name}={os.environ.get(name, "")};'.encode())
    a.work = os.path.join(a.work, compiler.hexdigest()[:12])
    os.makedirs(a.work, exist_ok=True)
    part, parts = map(int, a.part.split('/'))
    local = threading.local()
    environment, every_stage, order = dict(os.environ), 33554432 * a.hand_out | (67108864 | 134217728) * a.share, 16777216 * a.order
    if every_stage | order:
        environment['UAM_BANJO_FLAGS2'] = str(int(environment.get('UAM_BANJO_FLAGS2', '0'), 0) | every_stage | order)

    def compiled_path(key, pixel):
        flags = every_stage | (order if pixel else 0)
        return os.path.join(a.work, f'{key:016x}{f"_{flags:x}" if flags else ""}.dksh')

    def compile_shader(h):
        """[(key, its file, None or the error)]; the DKSH goes to the work folder."""
        glsl, out = s.glsl(h), []
        for constants in sorted(w.variants[h]):
            text = variant_text(glsl, constants)
            key = fnv(text)
            path = compiled_path(key, s.stage(h) == 4)
            if not os.path.isfile(path):
                if not hasattr(local, 'n'):
                    local.n = f'{os.getpid()}_{threading.get_ident()}'
                source, temporary = os.path.join(a.work, local.n + '.glsl'), os.path.join(a.work, local.n + '.tmp')
                open(source, 'wb').write(text)
                r = subprocess.run([a.uam, '-s', 'frag' if s.stage(h) == 4 else 'vert', '-o', temporary, source],
                                   capture_output=True, text=True, env=environment)
                if r.returncode != 0 or not os.path.isfile(temporary):
                    out.append((key, path, f'{h:016X} {constants}: {(r.stdout + r.stderr).strip()[:300]}'))
                    continue
                os.replace(temporary, path)
            if s.stage(h) == 4:  # The vertex shaders export only what pack_shaders.py found to be read.
                with open(path, 'rb') as f:
                    more = [r & ~known for r, known in zip(pack_shaders.components_read(f.read()), s.inputs(h))]
                if any(more):
                    out.append((key, path, f'{h:016X} {constants}: reads input components that its entry does not name: {more}'))
                    continue
            out.append((key, path, None))
        return out

    hashes = sorted(w.variants)[part::parts]
    done, failed = {}, []
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for i, result in enumerate(pool.map(compile_shader, hashes)):
            done.update((k, path) for k, path, e in result if e is None)
            failed += [e for _, _, e in result if e is not None]
            if (i + 1) % 200 == 0:
                print(f'{i + 1} of {len(hashes)} shaders, {len(done)} variants', flush=True)
    for name in os.listdir(a.work):
        if name.endswith('.glsl'):
            os.remove(os.path.join(a.work, name))
    print(f'{len(done)} variants compiled, {len(failed)} failed')
    for e in failed[:10]:
        print('  ' + e)
    if any('input components' in e for e in failed):
        sys.exit('variants: vertex shaders would leave out what a pixel shader reads (pack_shaders.py without --uam names whole locations)')
    if parts != 1:
        return

    from compression import zstd
    compiled = {k: open(path, 'rb').read() for k, path in done.items()}
    for path in a.merge:
        d, at, more = open(path, 'rb').read(), 24, 0
        if d[:8] != b'BDKC\x01\0\0\0' or d[8:24] != COMPILER_TAG:
            sys.exit(f'variants: {path} is not of this compiler ({COMPILER_TAG.decode()})')
        while at + 12 <= len(d):
            key, size = struct.unpack_from('<QI', d, at)
            body = d[at + 12:at + 12 + size]
            if len(body) != size or body[:4] != b'DKSH':
                break
            more += key not in compiled
            compiled.setdefault(key, body)
            at += 12 + size
        print(f'{path}: {more} variants more')
    keys = sorted(compiled)
    bodies = [compiled[k] for k in keys]
    dictionary = zstd.train_dict(bodies, 256 << 10).dict_content if len(bodies) > 200 else b''
    options = {zstd.CompressionParameter.compression_level: 19}
    zdict = zstd.ZstdDict(dictionary) if dictionary else None
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        frames = list(pool.map(lambda b: zstd.compress(b, options=options, zstd_dict=zdict), bodies))
    table_at = 32 + len(dictionary)
    table_at += -table_at % 16
    data_at, at, table = table_at + 24 * len(keys), 0, b''
    for k, f, b in zip(keys, frames, bodies):
        table += struct.pack('<Q4I', k, at, len(f), len(b), 0)
        at += len(f)
    with open(a.out, 'wb') as f:
        f.write(struct.pack('<4s7I', b'URDV', 1, len(keys), len(dictionary), table_at, data_at, 0, 0) + dictionary)
        f.write(b'\0' * (table_at - 32 - len(dictionary)) + table + b''.join(frames))
    print(f'{a.out}: {len(keys)} variants, {(data_at + at) / 1e6:.1f} MB of {sum(map(len, bodies)) / 1e6:.1f} MB')


if __name__ == '__main__':
    main()
