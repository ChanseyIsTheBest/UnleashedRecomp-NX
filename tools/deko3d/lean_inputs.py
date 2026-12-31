#!/usr/bin/env python3
"""The vertex shaders whose position-only form reads the position and nothing else of a vertex without bones (SwitchLeanPrepassStreams).

    python tools/deko3d/lean_inputs.py --uam uam.exe --package deko3d_shaders.bin [--jobs 2] [--check]

A pre-pass draw may come from a stream that has the position alone only if its vertex shader takes nothing from the rest of a vertex. For every
shader of scene_lean_shaders.inl (lean_positions.py: its position-only form gives the scene's position to the last bit) the final code of
that form is looked at, for each thing the renderer may know about the bones of the draw:
- "no bones" (the constants say so) and, of a shader without bones, all: the code has no fetch of another attribute than location 0;
- not known (the code looks at vertex boolean b0): where it has other fetches, it is run on thousands of inputs with b0 clear, twice, the
  second time with other bits in every other attribute: the same position (and not the same with b0 set: the test can tell).
Writes the shaders that hold to UnleashedRecomp/gpu/lean_prepass_shaders.inl. --check: only says what it would write, 1 if the file differs.
"""
import argparse
import concurrent.futures
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_passes as C  # noqa: E402
import nvir_equiv as N  # noqa: E402
import variants as V  # noqa: E402

FILE = ('UnleashedRecomp', 'gpu', 'lean_prepass_shaders.inl')
GENERIC = 0x80  # a[]: the first generic attribute, 16 bytes each


def shaders(path):
    """hash: (GLSL, constant bits) of the package (deko3d_port.cpp, PackageEntry)."""
    from compression import zstd
    data = open(path, 'rb').read()
    _, _, count, dictionary, table, start = struct.unpack_from('<4s5I', data, 0)
    known = zstd.ZstdDict(data[32:32 + dictionary])
    for i in range(count):
        row = struct.unpack_from('<Q14I', data, table + 64 * i)
        yield row[0], (lambda r=row: zstd.decompress(data[start + r[1]:start + r[1] + r[2]], zstd_dict=known)), row[11:15]


WIDTH = {'u64': 8, 'f64': 8, 'b96': 12, 'b128': 16}


def fetched(ir):
    """The attributes that the code fetches (their numbers in the text), and whether it names one by a register."""
    found = set()
    for kind, at in re.findall(r'\bvfetch (\w+) .*?\ba\[0x([0-9a-f]+)\]', ir):
        first, last = int(at, 16), int(at, 16) + WIDTH.get(kind, 4) - 1
        found |= {(x - GENERIC) // 16 for x in (first, last) if x >= GENERIC}
    return found, any(not re.search(r'\ba\[0x[0-9a-f]+\]', line) for line in ir.splitlines() if 'vfetch' in line)


class Bones(N.Inputs):
    """Vertex boolean b0 (bit 0 of SharedConstants' word at 0x100, constant buffer 3) as `bones` says."""
    bones, others = 0, 0

    def word(self, space, addr, kind='const'):
        bits = super().word(space, addr, kind)
        at = N.np.asarray(addr).astype(N.np.int64)
        if space == 'va' and self.others:  # other bits in every attribute but the first
            return N.np.where(at >= GENERIC + 16, bits ^ N.np.uint32(0x00155555), bits).astype(N.np.uint32)
        if space == 'c3':
            return N.np.where(at == 0x100, bits & ~N.np.uint32(1) | N.np.uint32(self.bones), bits).astype(N.np.uint32)
        return bits


def independent(ir, bones, lanes=2048):
    """Whether the position is the same with other bits in the attributes behind the first."""
    code = N.prepare(ir)
    with N.np.errstate(all='ignore'):
        for seed in (1, 2) + C.CALM:
            results = []
            for others in (0, 1):
                inputs = Bones(lanes, seed)
                inputs.bones, inputs.others = bones, others
                results.append(N.Run(code, inputs).run())
            (la, a), (lb, b) = results
            if not N.np.array_equal(la, lb) or set(a) != set(b) or any((a[r] != b[r]).any() for r in a):
                return False
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--uam', required=True)
    ap.add_argument('--package', required=True)
    ap.add_argument('--jobs', type=int, default=2)
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    C.calm(N.Inputs)
    listed = set(V.lean_shaders())
    found = {h: (text, bits) for h, text, bits in shaders(a.package) if h in listed}
    print('\n'.join(sorted(f'{h:016X} is not in the package' for h in listed - set(found))))

    def one(h):
        text, bits = found[h][0](), found[h][1]
        inputs = [int(x) for x in re.search(rb'^// banjo-dk .*\bvin=([0-9,]+)', text, re.M)[1].split(b',')]
        said, holds = [], True
        for name, state in (('b0 open', 0), ('no bones', V.BONES), ('bones', V.BONES | V.HAS_BONES)):
            use = tuple((i, v) for i, v in V.lean_variant(V.ALWAYS | V.EARLY_OUT | state, bits) if b'SPIRV_CROSS_CONSTANT_ID_%d' % i in text)
            ir = N.ir_of(V.variant_text(text, use).decode(), 'vert', flags2=None, uam=a.uam)
            numbers, indirect = fetched(ir)
            reads = {inputs[n] for n in numbers}
            said.append(f'{name}: {",".join(map(str, sorted(reads)))}{" indirect" if indirect else ""}')
            if name == 'bones':
                continue  # (Never drawn from such a stream if it has inputs for them.)
            if indirect or 0 not in reads or (name == 'no bones' and reads != {0}):
                holds = False
            elif reads != {0}:
                same = independent(ir, 0) and not independent(ir, 1)  # (The second: that the test finds a use where there is one.)
                said[-1] += ' (not used with b0 clear)' if same else ' (USED)'
                holds &= same
        return h, holds, ' | '.join(said)

    lines, good = [], []
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for h, holds, said in pool.map(one, sorted(found)):
            print(f'{h:016X} {"holds" if holds else "REFUSED"}: {said}', flush=True)
            if holds:
                good.append(h)
    text = ('// Made by tools/deko3d/lean_inputs.py: vertex shaders whose position-only form reads the position and nothing else of a vertex without\n'
            '// bones (SwitchLeanPrepassStreams). Sorted.\n') + ''.join(f'0x{h:016X},\n' for h in good)
    path = os.path.join(os.path.dirname(os.path.dirname(HERE)), *FILE)
    old = open(path, encoding='utf-8').read() if os.path.isfile(path) else ''
    print(f'{len(good)} of {len(listed)} hold')
    if a.check:
        return int(old != text)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    return 0


if __name__ == '__main__':
    sys.exit(main())
