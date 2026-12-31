#!/usr/bin/env python3
"""The profile for an optimised build, from the sessions of the instrumented one (docs/SWITCH-DEKO3D.md, "Training"). The renut ultimate
base's tools/pgo_merge.py (GPL-3.0; banjo-nx, from sa2-nx), with this port's names.

    python tools/pgo_merge.py FOLDER_WITH_THE_STREAMS [PROFILE_FOLDER] [--gen-build ELF_OR_NRO] [--all]

FOLDER holds pgo-deko3d/session_<N>.stream from beside the NRO on the card. The profile folder is pgo-deko3d/ at the root of the sources
(the build's UNLEASHED_RECOMP_SWITCH_PGO_DIR): one .gcda for each object, named by the object's path in the build folder with # for each
separator. The streams name the files they fill with the profile folder of the PC that made the instrumented build: merge on that PC.

merge-stream adds to .gcda files already there: a second run would count the sessions twice, so this stops when there are any. Several
sessions of the SAME instrumented build need --all; with --gen-build no stream may be older than that build (one of another build does not
fit, and its functions lose their counts).
"""
import hashlib
import os
import subprocess
import sys
import time

TOOL = ('C:/devkitPro/devkitA64/bin/aarch64-none-elf-gcov-tool.exe' if os.name == 'nt' else
        os.path.join(os.environ.get('DEVKITPRO', '/opt/devkitpro'), 'devkitA64/bin/aarch64-none-elf-gcov-tool'))


def source_root_hash(root):
    """The sources' folder as CMake writes it (forward slashes, the drive's letter in upper case), hashed: a
    profile fits only a build at that path, and the path itself is nobody's business in a public repository."""
    root = os.path.abspath(root).replace('\\', '/').rstrip('/')
    return hashlib.sha256((root[:1].upper() + root[1:]).encode('utf-8')).hexdigest()


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    args = sys.argv[1:]
    many = '--all' in args
    args = [a for a in args if a != '--all']
    gen_build = None
    if '--gen-build' in args:
        i = args.index('--gen-build')
        gen_build = args[i + 1]
        del args[i:i + 2]
    streams = args[0]
    out = os.path.abspath(args[1]) if len(args) > 1 else os.path.join(root, 'pgo-deko3d')
    if not os.path.exists(TOOL):
        sys.exit('gcov-tool not found: ' + TOOL)
    files = sorted(f for f in os.listdir(streams) if f.startswith('session_') and f.endswith('.stream'))
    if not files:
        sys.exit('no session_*.stream in ' + streams)
    for f in files:
        print('  %s written %s' % (f, time.strftime('%Y-%m-%d %H:%M',
                                                    time.localtime(os.path.getmtime(os.path.join(streams, f))))))
    if len(files) > 1 and not many:
        sys.exit('%d streams in %s: one start of the game makes one stream; one left over from another '
                 'build would not match. Keep only this session\'s stream, or pass --all to merge '
                 'several sessions of the SAME instrumented build' % (len(files), streams))
    if gen_build:
        if not os.path.exists(gen_build):
            sys.exit('--gen-build: no such file ' + gen_build)
        built = os.path.getmtime(gen_build)
        old = [f for f in files if os.path.getmtime(os.path.join(streams, f)) < built]
        if old:
            sys.exit('stream(s) older than the instrumented build %s (%s): %s' % (
                gen_build, time.strftime('%Y-%m-%d %H:%M', time.localtime(built)), ', '.join(old)))
    os.makedirs(out, exist_ok=True)
    if any(f.endswith('.gcda') for f in os.listdir(out)):
        sys.exit(out + ' already has .gcda files: move them aside first (merge-stream would add to them)')
    for f in files:
        path = os.path.join(streams, f)
        print('merging %s (%.1f MB)' % (f, os.path.getsize(path) / 1048576.0), flush=True)
        r = subprocess.run([TOOL, 'merge-stream', path])
        if r.returncode:
            sys.exit('gcov-tool merge-stream failed on ' + path)
    count = sum(1 for f in os.listdir(out) if f.endswith('.gcda'))
    if not count:
        sys.exit('no .gcda file in %s after merging: the streams name another folder; merge on the PC that built the '
                 'instrumented NRO' % out)
    r = subprocess.run([sys.executable, os.path.join(root, 'tools', 'pgo_summary.py'), out, str(len(files))])
    if r.returncode:
        sys.exit('pgo_summary.py failed')
    # For UnleashedRecomp/CMakeLists.txt, which stops a build of sources at another path.
    with open(os.path.join(out, 'source_root.sha256'), 'w', newline='\n') as f:
        f.write(source_root_hash(root) + '\n')
    print('%d session(s) merged into %d file(s) in %s' % (len(files), count, out))


if __name__ == '__main__':
    main()
