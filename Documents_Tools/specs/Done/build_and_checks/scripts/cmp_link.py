# Scratch tool of T4 (build_and_checks). It runs from the top of the worktree.
# cmp_link.py BIN_FOLDER OLD_FOLDER : compare OLD_FOLDER/SCE-CC_Firmware_CM?.elf with the elf of this build:
# the sections (address, size) and the symbols (name, type, size), without the addresses of the symbols
import subprocess, sys
from collections import Counter
B, old = sys.argv[1:]
def out(t, *a): return subprocess.run([f'{B}/arm-none-eabi-{t}', *a], capture_output=True, text=True, check=True).stdout.splitlines()
def sections(f):
    r = {}
    for l in out('objdump', '-h', f):
        p = l.split()
        if len(p) == 7 and p[0].isdigit() and not p[1].startswith('.debug'): r[p[1]] = (p[3], int(p[2], 16))
    return r
def symbols(f):     # address -> removed
    return Counter((p[-1], p[-2], p[1] if len(p) == 4 else '-') for p in (l.split() for l in out('nm', '-S', f)))
def moved(f): return {l.split()[-1]: l.split()[0] for l in out('nm', f)}
for c in 'CM7', 'CM4':
    a, b = f'{old}/SCE-CC_Firmware_{c}.elf', f'{c}/Release_Combined/SCE-CC_Firmware_{c}.elf'
    sa, sb = sections(a), sections(b)
    print(c, 'sections:', len(sa), len(sb), 'equal address and size' if sa == sb else 'DIFFERENT')
    for s in sorted(sa.keys() | sb.keys()):
        if sa.get(s) != sb.get(s): print('   ', s, sa.get(s), sb.get(s))
    x, y = symbols(a), symbols(b)
    print(c, 'symbols:', sum(x.values()), sum(y.values()), 'equal name, type and size' if x == y else 'DIFFERENT')
    for s in list((x - y).items())[:12]: print('    only old', s)
    for s in list((y - x).items())[:12]: print('    only new', s)
    m, n = moved(a), moved(b); print(c, 'symbols at a different address:', sum(m[k] != n.get(k) for k in m), 'of', len(m))
