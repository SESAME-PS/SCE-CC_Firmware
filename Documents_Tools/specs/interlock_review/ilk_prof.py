#!/usr/bin/env python3
"""ilk_prof.py CM7.elf : time of the ADC sample path in ON, with simulated readings (spec interlock_review, 7.8).

Needs a build with test_scripts/ilk_test.patch and ENABLE_ISR_PROFILING 1. The patch puts g_prof_dma1_s0
around the simulated sample (no ADC interrupt without the ANA board).
CAUTION: it switches the output on for 10 s. Nothing must be connected to the output.
Run it from the spec folder. Records: logs/mb_test_prof_<date>.txt."""
import glob, re, subprocess, sys, tempfile, time
from pathlib import Path
elf = sys.argv[1]
T = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(T / "test_scripts"))
sys.argv = ["mb_test.py", "prof"]
import mb_test as mb                  # noqa: E402

JL = sorted(glob.glob("/opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.jlink.linux64_*/tools/bin/JLinkExe"))[-1]


def poke(*words):
    """Write SHARED control words with the J-Link, with no halt."""
    text = "".join(f"w4 0x{a:08X} 0x{v:08X}\n" for a, v in words) + "exit\n"
    subprocess.run([JL, "-NoGui", "1", "-device", "STM32H747XI_M7", "-if", "SWD", "-speed", "4000",
                    "-autoconnect", "1"], input=text, capture_output=True, text=True, timeout=40)


SITES = ("g_prof_sample_publish", "g_prof_adc_filter", "g_prof_regulator", "g_prof_dma1_s0")


def measure():
    """Mean cycles of each site over 10 s. One J-Link session for all of it: at the disconnect the
    J-Link clears TRCENA, and the cycle counter stops. So set it here, and use differences only."""
    nm = glob.glob("/opt/st/stm32cubeide_*/plugins/*gnu-tools-for-stm32.14.3*/tools/bin/arm-none-eabi-nm")[0]
    sym = {f[2]: int(f[0], 16) for f in (x.split() for x in subprocess.run(
        [nm, elf], capture_output=True, text=True).stdout.splitlines()) if len(f) == 3}
    reads = "".join(f"mem32 0x{sym[n]:08X} 8\n" for n in SITES)
    text = ("w4 E000EDFC 01000000\nw4 E0001FB0 C5ACCE55\nw4 E0001000 00000001\nSleep 100\n"
            + reads + "mem32 E0001004 1\nSleep 10000\n" + reads + "mem32 E0001004 1\nexit\n")
    out = subprocess.run([JL, "-NoGui", "1", "-device", "STM32H747XI_M7", "-if", "SWD", "-speed", "4000",
                          "-autoconnect", "1"], input=text, capture_output=True, text=True, timeout=60).stdout
    v = [int(x, 16) for m in re.findall(r"[0-9A-F]{8} =((?: [0-9A-F]{8})+)", out) for x in m.split()]
    n = 8 * len(SITES) + 1
    mb.check(f"{len(v)} words read", len(v) == 2 * n)
    print(f"CYCCNT 0x{v[n - 1]:08X} -> 0x{v[-1]:08X}")
    print(f"{'site':16} {'count':>7} {'mean':>8}")
    for i, name in enumerate(SITES):
        a, b = v[8 * i:8 * i + 8], v[n + 8 * i:n + 8 * i + 8]
        count, total = b[0] - a[0], (b[4] | b[5] << 32) - (a[4] | a[5] << 32)
        mean = total / count if count else 0
        # A stopped cycle counter gives samples of 0 cycles.
        mb.check(f"{name[7:]:16} {count:7d} {mean:8.1f}", mean > 50)


mask = mb.tx(3, mb.PAR["INTERLOCKS_MASK"])[2]
try:
    mb.tx(5, 0)
    mb.tx(4, mb.PAR["INTERLOCKS_MASK"], mask & ~(1 << 16 | 1 << 18))
    poke((0x2405FFF4, round(262144 / 20)), (0x2405FFF0, 0), (0x2405FFF8, 0x17E57001))   # 1 V, run
    time.sleep(0.3)
    mb.cmd(5)
    mb.check("in ON", mb.go(4))
    measure()
    mb.check("still in ON: " + mb.line(), mb.state() == 4 and mb.reg("REGULATOR_STATE") == 3)
finally:
    # Always: the machine off, the simulation off, the mask back.
    mb.cmd(1)
    poke((0x2405FFF8, 0))
    mb.tx(5, 0)
    mb.tx(4, mb.PAR["INTERLOCKS_MASK"], mask)
now = mb.tx(3, mb.PAR["INTERLOCKS_MASK"])[2]
mb.check(f"mask written back: 0x{now:08X}", now == mask)
print("end: " + mb.line())
sys.exit(1 if mb.fails else 0)
