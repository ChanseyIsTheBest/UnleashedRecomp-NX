"""The characters of the menu's texts (UnleashedRecomp/locale) that the game's ready-made font does not hold: they would be drawn as gaps.
  python menu_font_check.py            every text; exit 1 when one is missing
  python menu_font_check.py --list     the Japanese signs that are there"""
import os, re, struct, sys
sys.stdout.reconfigure(encoding='utf-8')
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
d = open(os.path.join(R, 'UnleashedRecompResources/font/im_font_atlas.bin'), 'rb').read()
n = len(d) // 4; w = struct.unpack('<%dI' % n, d[:n * 4])
# ImFontGlyph is ten words, the first one colored:1 visible:1 codepoint:30; a font's glyphs lie in one run, code points rising.
runs, seen = [], set()
for i in range(n - 10):
    if i in seen or not 0x20 <= w[i] >> 2 <= 0xFFFF: continue
    j, r = i, [w[i] >> 2]
    while j + 10 < n and r[-1] < w[j + 10] >> 2 <= 0xFFFF and (w[j + 10] >> 2) - r[-1] < 30000: j += 10; seen.add(j); r.append(w[j] >> 2)
    if len(r) >= 100: runs.append(r)
font = set(max(runs, key=len))
if '--list' in sys.argv: print(''.join(chr(c) for c in sorted(font) if c >= 0x3000)); sys.exit()
bad = 0
for f in ('config_locale.cpp', 'locale.cpp'):
    for k, line in enumerate(open(os.path.join(R, 'UnleashedRecomp/locale', f), encoding='utf-8'), 1):
        if line.lstrip().startswith('//'): continue
        m = sorted({c for s in re.findall(r'"((?:[^"\\]|\\.)*)"', line) for c in s.replace('\\u200B', '') if ord(c) > 0x7E and ord(c) not in font})
        if m: bad += 1; print('%s:%d: not in the font: %s' % (f, k, ' '.join(m)))
print('%d signs in the font; %s' % (len(font), 'every text can be drawn' if not bad else '%d lines cannot' % bad)); sys.exit(bad != 0)
