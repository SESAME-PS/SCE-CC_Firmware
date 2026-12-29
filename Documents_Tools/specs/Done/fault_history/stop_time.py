#!/usr/bin/env python3
"""stop_time.py N --on-approved : T8, the time from an over-voltage to the stop command (spec fault_history).

Test build only: git apply Documents_Tools/specs/Done/fault_history/stop_time.patch, build, git apply -R. Never commit it
in the firmware. N times: ON at 1.0 V, then V_PS_INTERLOCK_VAL (live, no Save, written back) 0.5 V below V_PS_MEAS.
The ST-LINK reads the times with no halt:
  PS task      from the start of its poll to the stop command. An over-voltage stops the loop here.
  Supervisor   from the start of its poll to its stop command. Interlocks that only the Supervisor finds use it.
CAUTION: this switches the output on at 1.0 V. No ON if the board, the ranges, V_PS or the DC link are wrong.
Run it from the spec folder: logs/mb_test_stop_time_<date>.txt. Exit 1 when a check fails."""
import glob, os, re, statistics, struct, subprocess, sys, time
from pathlib import Path

sys.path.insert(0, str(next(p for p in Path(__file__).resolve().parents if p.name == "Documents_Tools") / "test_scripts"))
if len(sys.argv) != 3 or sys.argv[2] != "--on-approved" or not sys.argv[1].isdigit():
    sys.exit(__doc__)
N = int(sys.argv[1])
sys.argv = ["mb_test.py", "stop_time"]
import mb_test as mb                  # noqa: E402

CLI = os.environ.get("STM32_PROG") or (glob.glob("/opt/stm32cubeprog/bin/STM32_Programmer_CLI")
      + glob.glob("/opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI"))[0]
UID, WORDS, MAGIC = [0x00310017, 0x3033510B, 0x34323437], 0x2405F000 + 0x1000 - 64, 0x54384D53


def swd(addr, size):
    t = subprocess.run([CLI, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "freq=4000", "-r32", hex(addr), str(size)], capture_output=True, text=True).stdout
    return [int(x, 16) for m in re.findall(r"0x[0-9A-Fa-f]{8} :((?: [0-9A-Fa-f]{8})+)", re.sub(r"\x1b\[[0-9;]*m", "", t)) for x in m.split()]


def f32(name):
    return struct.unpack("<f", struct.pack("<I", mb.tx(1, mb.REG[name])[2]))[0]


uid, words = swd(0x1FF1E800, 12), swd(WORDS, 24)
ranges, v0, link = [mb.reg("ADC_RANGE_APPLIED", i) for i in (0, 1)], f32("V_PS_MEAS"), f32("V_DC_LINK")
print(f"# stop_time {N} {time.strftime('%Y-%m-%d %H:%M:%S')}: DC link {link:.3f} V, V_PS {v0:.4f} V, range codes {ranges}, {mb.line()}")
if len(words) != 6 or words[5] != MAGIC:
    sys.exit("this is not the test build (stop_time.patch)")
if uid != UID or ranges != [9, 9] or abs(v0) > 0.05 or not 5.5 < link < 6.5 or mb.state() != 0 or mb.reg("INTERLOCKS") or mb.reg("WAVEFORM_MODE"):
    sys.exit("no ON: wrong board or range, V_PS not near 0 V, wrong DC link, or not in OFF")
us = 1e6 / words[4]
setpoint, limit = mb.tx(1, mb.REG["V_PS_SETPOINT"])[2], mb.tx(3, mb.PAR["V_PS_INTERLOCK_VAL"])[2]
ps, sup = [], []
mb.tx(5, 0, 1)
mb.tx(2, mb.REG["V_PS_SETPOINT"], struct.unpack("<I", struct.pack("<f", 1.0))[0])
try:
    for i in range(N):
        before = swd(WORDS, 24)
        ok = mb.cmd(2) == 0 and mb.cmd(3) == 0
        time.sleep(0.3)
        v = f32("V_PS_MEAS")
        if not ok or mb.state() != 4 or abs(v - 1.0) > 0.1:
            mb.check(f"run {i + 1}: ON at 1.0 V (V_PS {v:.3f} V, {mb.line()})", False)
            break
        mb.set_par_f("V_PS_INTERLOCK_VAL", v - 0.5)
        time.sleep(0.2)
        il, loop = mb.reg("INTERLOCKS"), mb.loop_on()
        mb.tx(4, mb.PAR["V_PS_INTERLOCK_VAL"], limit)
        w = swd(WORDS, 24)
        good = il == 4 and not loop and w[0] == before[0] + 1 and w[2] == before[2] + 1
        mb.check(f"run {i + 1}: INTERLOCKS 0x{il:X}, loop {loop}, PS task {w[1]} cycles, Supervisor {w[3]} cycles", good)
        if not good:
            break
        ps.append(w[1] * us)
        sup.append(w[3] * us)
        mb.cmd(5)
        time.sleep(0.2)
finally:
    mb.tx(5, 0, 1)
    mb.tx(4, mb.PAR["V_PS_INTERLOCK_VAL"], limit)
    mb.cmd(1)
    mb.cmd(5)
    mb.tx(2, mb.REG["V_PS_SETPOINT"], setpoint)
    mb.check("the old limit is written back", mb.tx(3, mb.PAR["V_PS_INTERLOCK_VAL"])[2] == limit)
    print("end: " + mb.line())
for name, t in (("PS task", ps), ("Supervisor", sup)):
    if t:
        print(f"{name}: {len(t)} runs, minimum {min(t):.2f} us, median {statistics.median(t):.2f} us, maximum {max(t):.2f} us")
print(f"{mb.fails} failure(s)")
sys.exit(1 if mb.fails or len(ps) != N else 0)
