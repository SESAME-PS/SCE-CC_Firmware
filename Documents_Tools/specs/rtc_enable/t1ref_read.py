#!/usr/bin/env python3
"""t1ref_read.py ELF : read the T1 reference buffer of the rtc_enable test build over the J-Link
and fit the RTC time against the SysTick time (HSE 25 MHz -> PLL1 -> CM4 core clock).

The test build stores every 10 s, in one critical section: RTC_SSR, RTC_TR, RTC_DR, the
FreeRTOS tick count, SysTick->VAL and the SysTick pending flag. The rate is RTC / HSE: no
host clock and no J-Link latency in the result. Records: logs/t1ref_<date>.txt and .csv.
Pass (T1): 1.0000 +/- 0.00005.
"""
import datetime, glob, os, struct, subprocess, sys, tempfile

elf = sys.argv[1]
nm = sorted(glob.glob("/opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin/arm-none-eabi-nm"))[-1]
sym = [l.split() for l in subprocess.run([nm, "-S", elf], capture_output=True, text=True).stdout.splitlines()]
addr, size = [(int(a, 16), int(s, 16)) for a, s, t, n in (x for x in sym if len(x) == 4) if n == "t1ref"][0]
jdir = sorted(glob.glob("/opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.jlink.linux64_*/tools/bin"))[-1]
out = tempfile.mktemp(suffix=".bin")
cf = tempfile.mktemp(suffix=".jlink")
open(cf, "w").write("connect\nsavebin %s 0x%X 0x%X\nexit\n" % (out, addr, size))
subprocess.run([jdir + "/JLinkExe", "-NoGui", "1", "-device", "STM32H747XI_M4", "-if", "SWD", "-speed", "4000",
                "-autoconnect", "1", "-CommandFile", cf], capture_output=True, text=True, timeout=120)
b = open(out, "rb").read()
magic, n, load, core = struct.unpack_from("<4I", b, 0)
if magic != 0x71AEF001 or n < 3:
    sys.exit("no data: magic 0x%08X n %d" % (magic, n))
bcd = lambda v: (v >> 4) * 10 + (v & 0xF)
PREDIV_S = 255
pts = []
for i in range(n):
    tick, val, pend, ssr, tr, dr = struct.unpack_from("<6I", b, 16 + 24 * i)
    ticks = tick + (1 if pend else 0)
    ref = (ticks * (load + 1) + (load - val)) / core
    days = datetime.date(2000 + bcd(dr >> 16 & 0xFF), bcd(dr >> 8 & 0x1F), bcd(dr & 0x3F)).toordinal()
    rtc = days * 86400 + bcd(tr >> 16 & 0x3F) * 3600 + bcd(tr >> 8 & 0x7F) * 60 + bcd(tr & 0x7F) + (PREDIV_S - ssr) / (PREDIV_S + 1)
    pts.append((ref, rtc))
x = [p[0] - pts[0][0] for p in pts]
y = [p[1] - pts[0][1] for p in pts]
mx, my = sum(x) / n, sum(y) / n
slope = sum((a - mx) * (c - my) for a, c in zip(x, y)) / sum((a - mx) ** 2 for a in x)
res = [c - (my + slope * (a - mx)) for a, c in zip(x, y)]
steps = [((y[i] - y[i - 1]) - (x[i] - x[i - 1])) * 1000 for i in range(1, n)]
ppm = (slope - 1) * 1e6
stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
os.makedirs("logs", exist_ok=True)
with open("logs/t1ref_%s.csv" % stamp, "w") as f:
    f.write("ref_s,rtc_s\n" + "".join("%.6f,%.6f\n" % p for p in pts))
text = ("# t1ref_read.py: t1ref @0x%08X, %d samples, SysTick LOAD %d, core %d Hz\n"
        "span %.1f s; rate RTC/HSE %.7f (%+.1f ppm); residual rms %.1f ms, max %.1f ms\n"
        "per-interval difference RTC - ref (ms): min %+.1f, max %+.1f\n"
        "T1 -> %s (limit +/- 50 ppm; reference: the 25 MHz HSE oscillator)\n"
        % (addr, n, load, core, x[-1], slope, ppm, (sum(e * e for e in res) / n) ** 0.5 * 1000,
           max(abs(e) for e in res) * 1000, min(steps), max(steps), "PASS" if abs(ppm) <= 50 else "FAIL"))
print(text, end="")
open("logs/t1ref_%s.txt" % stamp, "w").write(text)
