#!/usr/bin/env python3
"""prof.py MAPFILE : read the CM7 g_prof_* statistics over SWD (AP0, hot plug)."""
import re, sys, struct, subprocess, glob
P = glob.glob("/opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI")[0]
syms = {}
for l in open(sys.argv[1]):
    m = re.match(r"^\s+0x([0-9a-f]+)\s+(g_prof_\w+)\s*$", l)
    if m: syms[m.group(2)] = int(m.group(1), 16)
lo, hi = min(syms.values()), max(syms.values()) + 48
words = (hi - lo + 3) // 4
out = subprocess.run([P, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "-r32", hex(lo), str(words * 4)],
                     capture_output=True, text=True, timeout=60).stdout
out = re.sub(r"\x1b\[[0-9;]*m", "", out)
mem = {}
for l in out.splitlines():
    m = re.match(r"^0x([0-9A-Fa-f]{8})\s*:\s*((?:[0-9A-Fa-f]{8}\s*)+)$", l.strip())
    if m:
        a = int(m.group(1), 16)
        for i, w in enumerate(m.group(2).split()): mem[a + 4 * i] = int(w, 16)
def rd(a): return mem.get(a, 0)
print(f"{'site':22} {'count':>11} {'mean':>8} {'max':>6} {'el_max':>6}")
for n, a in sorted(syms.items(), key=lambda x: x[1]):
    if n in ("g_prof_dwt_ok", "g_prof_modulator_cycles", "g_prof_idle_count") or not n.startswith("g_prof_"): 
        print(f"{n:22} {rd(a)}"); continue
    cnt, last, mx = rd(a), rd(a + 4), rd(a + 8)
    s = rd(a + 16) | (rd(a + 20) << 32)
    elm = rd(a + 28)
    print(f"{n:22} {cnt:11d} {s / cnt if cnt else 0:8.1f} {mx:6d} {elm:6d}")
