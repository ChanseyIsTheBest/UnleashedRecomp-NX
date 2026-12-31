#!/usr/bin/env python3
"""The finished code into the port's tree:  take.py <work folder>/app/generated <UnleashedRecompLib/ppc_base>
Only files whose content is new are written, so the build makes again only what changed; files the generator no longer writes go out."""
import filecmp, os, shutil, sys
a, b = sys.argv[1:]; seen = set(); new = gone = 0
for q, _, fs in os.walk(a):
    for f in fs:
        if f == 'rexglue.cmake' or f.endswith('.json'): continue
        r = os.path.relpath(os.path.join(q, f), a); seen.add(r); d = os.path.join(b, r); os.makedirs(os.path.dirname(d), exist_ok=True)
        if not os.path.isfile(d) or not filecmp.cmp(os.path.join(q, f), d, False): shutil.copyfile(os.path.join(q, f), d); new += 1
for q, _, fs in os.walk(b):
    for f in fs:
        if os.path.relpath(os.path.join(q, f), b) not in seen: os.remove(os.path.join(q, f)); gone += 1
print(f'take: {len(seen)} files, {new} new or changed, {gone} gone')
