#!/usr/bin/env python3
"""rtc_rate.py SECONDS [INTERVAL] : rate of the STM32H747 RTC against the host clock (spec rtc_enable, T1).

Reads the RTC over SWD with the J-Link (one JLinkExe session, M4 access port, no halt):
RTC_SSR first, then RTC_TR and RTC_DR (a read of SSR locks the shadow registers until
DR is read, so each sample is consistent). The host time of a sample is the middle of
its SSR read. A straight-line fit of the RTC time against the host time gives the rate.
The host clock must be synchronized (NTP). The script uses time.monotonic():
NTP corrects its rate, but never steps it (a step of time.time() made the first run fail).

Pass: rate 1.0000 +/- 0.00005 (+/- 50 ppm). Records: logs/rtc_rate_<date>.csv and .txt
in the current folder (run it from the spec folder).
"""
import os, re, subprocess, sys, time, glob, datetime

SECONDS = float(sys.argv[1]) if len(sys.argv) > 1 else 1800.0
INTERVAL = float(sys.argv[2]) if len(sys.argv) > 2 else 30.0
LIMIT_PPM = 50.0

jdir = sorted(glob.glob("/opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.jlink.linux64_*/tools/bin"))
if not jdir:
    sys.exit("JLinkExe not found")
p = subprocess.Popen([jdir[-1] + "/JLinkExe", "-NoGui", "1", "-device", "STM32H747XI_M4", "-if", "SWD",
                      "-speed", "4000", "-autoconnect", "1"],
                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
LINE = re.compile(r"^([0-9A-F]{8}) = ((?:[0-9A-F]{8} ?)+)")

def cmd(text, addr):
    """Send one mem32 command and return (send time, receive time, words)."""
    t0 = time.monotonic()
    p.stdin.write(text + "\n")
    p.stdin.flush()
    while True:
        line = p.stdout.readline()
        if not line:
            sys.exit("JLinkExe stopped")
        m = LINE.match(line.strip())
        if m and int(m.group(1), 16) == addr:
            return t0, time.monotonic(), [int(w, 16) for w in m.group(2).split()]

bcd = lambda v: (v >> 4) * 10 + (v & 0xF)

def sample():
    a, b, ssr = cmd("mem32 0x58004028 1", 0x58004028)
    _, _, w = cmd("mem32 0x58004000 2", 0x58004000)
    tr, dr = w[0], w[1]
    s_div = PREDIV_S
    days = datetime.date(2000 + bcd(dr >> 16 & 0xFF), bcd(dr >> 8 & 0x1F), bcd(dr & 0x3F)).toordinal()
    sec = days * 86400 + bcd(tr >> 16 & 0x3F) * 3600 + bcd(tr >> 8 & 0x7F) * 60 + bcd(tr & 0x7F)
    return (a + b) / 2, sec + (s_div - ssr[0]) / (s_div + 1), b - a

cmd("mem32 0x58024470 1", 0x58024470)                     # connect, and wait for the prompt
_, _, bdcr = cmd("mem32 0x58024470 1", 0x58024470)
PREDIV_S = cmd("mem32 0x58004010 1", 0x58004010)[2][0] & 0x7FFF   # RTC_PRER, constant
os.makedirs("logs", exist_ok=True)
stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
csv = open("logs/rtc_rate_%s.csv" % stamp, "w")
csv.write("host_s,rtc_s,read_ms\n")
print("# rtc_rate.py %.0f s, every %.0f s; RCC_BDCR 0x%08X" % (SECONDS, INTERVAL, bdcr[0]), flush=True)
pts = []
start = time.monotonic()
while True:
    h, r, d = sample()
    pts.append((h, r))
    csv.write("%.4f,%.4f,%.1f\n" % (h, r, d * 1000))
    csv.flush()
    if len(pts) % 10 == 1:
        print("  %4.0f s: rtc %.4f, read %.1f ms" % (h - start, r, d * 1000), flush=True)
    if time.monotonic() - start >= SECONDS:
        break
    time.sleep(max(0.0, INTERVAL - (time.monotonic() - h)))
p.stdin.write("exit\n")
p.stdin.flush()

n = len(pts)
hx = [h - pts[0][0] for h, _ in pts]
ry = [r - pts[0][1] for _, r in pts]
mx, my = sum(hx) / n, sum(ry) / n
sxx = sum((x - mx) ** 2 for x in hx)
slope = sum((x - mx) * (y - my) for x, y in zip(hx, ry)) / sxx
res = [y - (my + slope * (x - mx)) for x, y in zip(hx, ry)]
rms = (sum(e * e for e in res) / n) ** 0.5
ppm = (slope - 1.0) * 1e6
ok = abs(ppm) <= LIMIT_PPM
text = ("samples %d over %.1f s; rate %.7f (%+.1f ppm); fit residual rms %.1f ms, max %.1f ms\n"
        "T1 -> %s (limit +/- %.0f ppm)\n" % (n, hx[-1], slope, ppm, rms * 1000, max(abs(e) for e in res) * 1000,
                                           "PASS" if ok else "FAIL", LIMIT_PPM))
print(text, end="")
open("logs/rtc_rate_%s.txt" % stamp, "w").write("# rtc_rate.py %.0f %.0f, RCC_BDCR 0x%08X\n" % (SECONDS, INTERVAL, bdcr[0]) + text)
