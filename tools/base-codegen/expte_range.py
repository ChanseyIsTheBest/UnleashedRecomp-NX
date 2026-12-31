# expte_range.py <folder of the generated code> [--check]: vexptefp (2^x) outside its range, as on the 360: 0 below -126, infinity from 128 on, a NaN as it came.
# The generator adds the exponent to the float's bits, which gives other numbers there (2^-150 a large negative one). The estimate goes through
# rex::ppc::vmx_expte_range_ps, as in the base since its port 2243. Run again it changes nothing.
import glob, os, re, sys

BLOCK = re.compile(rb'(simde__m128 x = simde_mm_load_ps\([^\n]*\);(?:(?!simde_mm_store_ps)[^}])*?)'
                   rb'simde_mm_store_ps\(([^,\n]+), simde_mm_mul_ps\(p, simde_mm_castsi128_ps\(exp_bits\)\)\);')
folder, check = sys.argv[1], '--check' in sys.argv
places = mended = 0
for path in sorted(glob.glob(os.path.join(folder, '*.cpp'))):
    with open(path, 'rb') as f:
        text = f.read()
    marks = len(re.findall(rb'// vexptefp', text))
    if not marks:
        continue
    new, n = BLOCK.subn(rb'\1simde_mm_store_ps(\2, rex::ppc::vmx_expte_range_ps(x, simde_mm_mul_ps(p, simde_mm_castsi128_ps(exp_bits))));', text)
    done = new.count(b'vmx_expte_range_ps(x, ')
    if done != marks:
        sys.exit(f'{path}: {marks} vexptefp, {done} of them in range: another form than this step knows')
    places += marks
    mended += n
    if n and not check:
        with open(path, 'wb') as f:
            f.write(new)
print(f'vexptefp: {places} places, {mended} {"to mend" if check else "mended"}')
if check and mended:
    sys.exit(1)
