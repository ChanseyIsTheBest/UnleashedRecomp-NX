"""The functions of the game that this port replaces with code of its own (GUEST_FUNCTION_HOOK, GUEST_FUNCTION_STUB, PPC_FUNC, the message dispatchers).
A machine copy of one would take its place again, and one folded into a copy of its caller would never be asked: neither may happen.
  replaced(folder)       {address: file} of the sources in `folder` (UnleashedRecomp)
  python port_hooks.py   prints them
  python port_hooks.py --direct-calls FOLDER...   ends with 1 when a direct_calls.txt there (tools/switch-direct-calls.py) names one of them: its callers would
                         go past the replacement (30 December 2026: the H.265 movies were a green picture, their two functions were never asked)"""
import os, re, sys
# Left out of the build with the base's code (UnleashedRecomp/CMakeLists.txt): the port's own earlier machine copies.
LEFT_OUT = ('patches/native_r15_localized.cpp', 'patches/audio_dsp_patches.cpp')
FORM = re.compile(r'^[ \t]*(?:GUEST_FUNCTION_HOOK|GUEST_FUNCTION_STUB|PPC_FUNC|MESSAGE_DISPATCHER)\(\s*(?:sub_)?(8[0-9A-F]{7})\b', re.M)
def replaced(folder):
    found = {}
    for q, _, fs in os.walk(folder):
        for f in fs:
            r = os.path.relpath(os.path.join(q, f), folder).replace('\\', '/')
            if not f.endswith(('.cpp', '.h', '.inl')) or r in LEFT_OUT: continue
            for a in FORM.findall(open(os.path.join(q, f), encoding='utf-8', errors='replace').read()): found[a] = r
    return found
def passed_by(folder, hooks):
    """The replaced functions that the generated code in `folder` calls directly."""
    with open(os.path.join(folder, 'direct_calls.txt')) as f: return sorted(set(hooks) & {x.strip() for x in f})
if __name__ == '__main__':
    if sys.argv[1:2] == ['--direct-calls']:
        hooks = replaced(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'UnleashedRecomp')); bad = 0
        for d in sys.argv[2:]:
            for a in passed_by(d, hooks): bad += 1; print('%s: sub_%s is called directly, past %s: run tools/switch-direct-calls.py, then tools/switch-base-rules.py' % (d, a, hooks[a]))
        print('%d replaced functions, %d of them passed by' % (len(hooks), bad)); sys.exit(1 if bad else 0)
    for a, r in sorted(replaced(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'UnleashedRecomp')).items()): print(a, r)
