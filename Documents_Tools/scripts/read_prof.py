#!/usr/bin/env python3
"""read_prof.py CM7.elf : read the g_prof_* ISR statistics from CM7 DTCM over SWD (AP 0).
Needs a profiling build (ENABLE_ISR_PROFILING 1). Set STM32_PROG to use another programmer."""
import glob, os, subprocess, sys, re
ELF = sys.argv[1]
# Find the tools: STM32_PROG, then the stand-alone install, then the CubeIDE plugins.
P = os.environ.get("STM32_PROG") or (glob.glob("/opt/stm32cubeprog/bin/STM32_Programmer_CLI")
    + glob.glob("/opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI"))[0]
NM = glob.glob("/opt/st/stm32cubeide_*/plugins/*gnu-tools-for-stm32.14.3*/tools/bin/arm-none-eabi-nm")[0]
syms = {}
for line in subprocess.run([NM, ELF], capture_output=True, text=True).stdout.splitlines():
    a, _, n = line.split()[:3] if len(line.split()) >= 3 else (None, None, None)
    if n and n.startswith("g_prof_"): syms[n] = int(a, 16)
def read(addr, words):
    out = subprocess.run([P, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "freq=4000", "-r32", hex(addr), str(words * 4)],
                         capture_output=True, text=True).stdout
    vals = []
    for m in re.finditer(r"0x[0-9A-Fa-f]{8} :((?: [0-9A-Fa-f]{8})+)", re.sub(r"\x1b\[[0-9;]*m", "", out)):
        vals += [int(v, 16) for v in m.group(1).split()]
    return vals[:words]
print("dwt_ok", read(syms["g_prof_dwt_ok"], 1), "overhead_cycles", read(syms["g_prof_overhead_cycles"], 1))
print(f"{'site':16} {'count':>10} {'mean':>8} {'max':>7} {'elapsed_max':>11}")
for name in ("g_prof_sample_publish", "g_prof_adc_filter", "g_prof_regulator", "g_prof_dma1_s0", "g_prof_exti1"):
    if name not in syms: continue
    v = read(syms[name], 12)   # count,last,max,pad,sum_lo,sum_hi,elapsed_last,elapsed_max,...
    count, mx, s, emax = v[0], v[2], v[4] | (v[5] << 32), v[7]
    mean = s / count if count else 0
    print(f"{name[7:]:16} {count:10d} {mean:8.1f} {mx:7d} {emax:11d}")
