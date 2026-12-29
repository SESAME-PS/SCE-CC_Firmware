#!/usr/bin/env python3
"""pc_tests.py FOLDER : the two cases that no board test covers (spec ps_task, T6 and PT18).
1. V_PS shorted to 0 V: signal_check.h of CM7 (replay_check) on the normal part of the wire records s1_wire_*.bin in FOLDER.
   From one sample on, the raw V_PS is 0 and goes through the real feedback filter. The duty stays as recorded; a real
   loop increases it, and then the difference is larger. So the time here is the longest one.
2. The limits of CM4: find_faults() is cut out of ps.c and compiled with simple registers and parameters."""
import glob, os, re, subprocess, sys, tempfile
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT, T, bad = os.path.join(HERE, "..", "..", "..", "..", ".."), tempfile.mkdtemp(), 0
src = open(f"{HERE}/replay_check.py").read()
exec(src[:src.index("exe, bad")])
CC = ["gcc", "-O2", "-Wall", "-Wextra", "-I", f"{ROOT}/CM7/application/header"]


def check(text, ok):
    global bad
    bad += not ok
    print("PASS" if ok else "FAIL", text)


subprocess.run(CC + [f"{HERE}/replay_check.c", f"{ROOT}/CM7/application/source/biquad.c", "-lm", "-o", f"{T}/replay"], check=True)
open(f"{T}/filter.c", "w").write('''#include <stdio.h>
#include "biquad.h"
int main(void) { biquad_t f; float x; biquad_init(&f, BIQUAD_CORNER_FS_DIV_32); int first = 1;
  while (fread(&x, 4, 1, stdin) == 1) { if (first) { biquad_prime(&f, x); first = 0; } x = biquad_step(&f, x); fwrite(&x, 4, 1, stdout); } return 0; }''')
subprocess.run(CC + [f"{T}/filter.c", f"{ROOT}/CM7/application/source/biquad.c", "-lm", "-o", f"{T}/filter"], check=True)
for f in sorted(glob.glob(sys.argv[1] + "/s1_wire_*.bin")):
    r = load(f)
    a = int(np.argmax((r["FLAGS"].astype(int) & 2) != 0)) + 24000       # 0.5 s after the ON: normal
    n, short = 9600, 4800
    raw = r["ADC1"][a:a + n].astype("<f4").copy()
    raw[short:] = 0
    v = np.frombuffer(subprocess.run([f"{T}/filter"], input=raw.tobytes(), capture_output=True).stdout, "<f4")
    x = np.column_stack((r["DUTY"][a:a + n], r["VIN"][a:a + n], v, raw, np.ones(n))).astype("<f4")
    trips, phases, first, last = [float(y) for y in subprocess.run([f"{T}/replay", "0.3", "48"], input=x.tobytes(), capture_output=True).stdout.split()][:4]
    check(f"V_PS short to 0 V at {raw[:short].mean():.2f} V ({os.path.basename(f)}): stop after {first - 100:.1f} to {last - 100:.1f} ms in {trips:.0f} of {phases:.0f} phases",
          trips == phases and first > 100 and last < 104)

ps, types = open(f"{ROOT}/CM4/application/source/ps.c").read(), open(f"{ROOT}/Common/header/apptypes.h").read()
cut = lambda name: re.search(r"^static [^\n;]*\b" + name + r"\([^;{]*\)\n\{.*?^\}\n", ps, re.S | re.M).group(0)
defs = "".join(re.findall(r"^#define (?:PS_STATUS_FAULT_\w+|\w+_INTERLOCK_BIT) .*\n", types, re.M))
open(f"{T}/faults.c", "w").write("""#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#define PS_CHANNEL_DC_LINK 0u
#define PS_CHANNEL_V_PS 1u
enum { machine_state_OFF, machine_state_ON };
""" + defs + """static struct { struct { int MACHINE_STATE; } byName; } REGS;
static struct { struct { uint32_t INTERLOCKS_MASK, I_PS_ADC_CH; float V_PS_INTERLOCK_VAL, I_PS_INTERLOCK_VAL, DC_LINK_LOW_INTERLOCK_VAL, DC_LINK_HIGH_INTERLOCK_VAL; } byName; } PARS =
 { { 0xFFFFFFFFu, 0u, 6.0f, 7.5f, 5.0f, 7.0f } };
static struct { uint32_t signal_mismatch; } SHARED;
static bool ps_input_valid(uint32_t ch) { (void)ch; return true; }
""" + "".join(cut(n) for n in ("above", "below", "fault_if", "find_faults")) + """
int main(void) { float v, dc, i; int on; unsigned mask;
 while (scanf("%f %f %f %d %x", &v, &dc, &i, &on, &mask) == 5) { REGS.byName.MACHINE_STATE = on; PARS.byName.INTERLOCKS_MASK = mask; printf("%x\\n", (unsigned)find_faults(v, dc, i)); } return 0; }
""")
subprocess.run(CC + [f"{T}/faults.c", "-lm", "-o", f"{T}/faults"], check=True)
ALL = "ffffffff"
CASES = (("normal", "1 6 1 1", ALL, 0), ("V_PS 6.1 V", "6.1 6 1 1", ALL, 1 << 16), ("V_PS -6.1 V", "-6.1 6 1 1", ALL, 1 << 16), ("V_PS -5.9 V", "-5.9 6 1 1", ALL, 0),
         ("V_PS -6.1 V in OFF", "-6.1 6 1 0", ALL, 1 << 16), ("V_PS -6.1 V, interlock 2 disabled", "-6.1 6 1 1", "fffffffb", 0), ("current 8 A", "1 6 8 1", ALL, 1 << 17),
         ("current -8 A", "1 6 -8 1", ALL, 1 << 17), ("V_PS NaN", "nan 6 1 1", ALL, 1 << 18), ("DC link NaN", "1 nan 1 1", ALL, 1 << 18), ("V_PS infinite", "inf 6 1 1", ALL, 5 << 16),
         ("DC link 4.9 V in ON", "1 4.9 1 1", ALL, 1 << 19), ("DC link 4.9 V in OFF", "1 4.9 1 0", ALL, 0), ("DC link 7.1 V", "1 7.1 1 0", ALL, 1 << 20))
out = subprocess.run([f"{T}/faults"], input="".join(f"{c[1]} {c[2]}\n" for c in CASES), capture_output=True, text=True).stdout.split()
for (what, _, _, want), got in zip(CASES, out, strict=True):
    check(f"find_faults, {what}: 0x{int(got, 16):X}", int(got, 16) == want)
print(f"{bad} failure(s)")
sys.exit(bad != 0)
