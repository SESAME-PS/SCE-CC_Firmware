#!/usr/bin/env python3
"""rtc_resets.py RESET [RESET ...] : REGRESSION RT3 (spec rtc_enable, test T3): the RTC time through a reset.

For each RESET: measure the RTC offset against the host clock (TCP console 2008, RTC:GET
with ms, the host time at the reply) and the uptime, do the reset, wait for the board,
and measure again. Pass: the offset changes by 1 s or less, RTC_STATUS stays valid (0x7),
and the uptime is new (the reset took place).

RESET: pin (J-Link reset pin), cmd255 (system command 255 over the datastream),
       fwreset (console FW:RESET, NVIC_SystemReset), fwupdate (fw_update.py --apply with a
       new image of the build on the board: a bank swap). Records: logs/rtc_resets_<date>.txt.
The RTC time must be set (RTC_STATUS 0x7) before the run. fwupdate also overwrites the inactive bank.
The pin reset uses the J-Link; the other resets need only the network.
"""
import datetime, glob, os, re, socket, subprocess, sys, time
from pathlib import Path

IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
TOOLS = Path(__file__).resolve().parents[1]
SCRIPTS = TOOLS / "scripts"
ROOT = TOOLS.parent
log = []

def out(text):
    print(text, flush=True)
    log.append(text)

def console(cmds, wait=0.8, tries=5):
    # One client at a time on 2008: the test dashboard polls it too, so try again.
    for k in range(tries):
        try:
            return _console(cmds, wait)
        except OSError:
            if k == tries - 1:
                raise
            time.sleep(1.5)

def _console(cmds, wait):
    s = socket.create_connection((IP, 2008), timeout=3)
    time.sleep(0.3)
    s.recv(4096)
    res = []
    for c in cmds:
        s.sendall(c.encode() + b"\r\n")
        buf, t_rx = b"", None
        s.settimeout(wait)
        try:
            while True:
                d = s.recv(8192)
                if not d:
                    break
                if t_rx is None:
                    t_rx = time.time()
                buf += d
        except socket.timeout:
            pass
        res.append((buf.decode(errors="replace"), t_rx))
    s.sendall(b"quit\r\n")
    s.close()
    return res

def measure():
    (rtc, t_rx), (stats, _) = console(["RTC:GET", "sys-stats"])
    m = re.search(r"unix=(\d+)", rtc)
    ms = re.search(r"\.(\d{3})Z", rtc)
    st = re.search(r"status=0x([0-9A-Fa-f]+)", rtc)
    up = re.search(r"Time since startup \[s\]:\s*([\d.]+)", stats)
    off = int(m.group(1)) + int(ms.group(1)) / 1000 - t_rx
    return off, int(st.group(1), 16), float(up.group(1))

def wait_board(timeout=90):
    t0 = time.time()
    while time.time() - t0 < timeout:
        try:
            measure()
            return True
        except Exception:
            time.sleep(1)
    return False

def do_reset(kind):
    if kind == "pin":
        j = sorted(glob.glob("/opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.jlink.linux64_*/tools/bin"))[-1]
        cf = os.path.join(os.environ.get("TMPDIR", "/tmp"), "rtc_resets_pin.jlink")
        open(cf, "w").write("connect\nRSetType 2\nr\ng\nexit\n")       # type 2: reset pin
        subprocess.run([j + "/JLinkExe", "-NoGui", "1", "-device", "STM32H747XI_M4", "-if", "SWD", "-speed", "4000",
                        "-autoconnect", "1", "-CommandFile", cf], capture_output=True, timeout=60)
    elif kind == "cmd255":
        subprocess.run([sys.executable, str(SCRIPTS / "dsreg.py"), "ctl", "sys:255"], capture_output=True, timeout=20)
    elif kind == "fwreset":
        try:
            console(["CONTROL", "FW:RESET"])
        except Exception:
            pass
    elif kind == "fwupdate":
        img = os.path.join(os.environ.get("TMPDIR", "/tmp"), "rtc_resets.fwu")
        r = subprocess.run([sys.executable, str(SCRIPTS / "make_image.py"),
                            str(ROOT / "CM4/Release_Combined/SCE-CC_Firmware_CM4.bin"), "-o", img],
                           capture_output=True, text=True, timeout=60)
        out("  make_image: " + (r.stdout.strip().splitlines() or ["?"])[-1])
        r = subprocess.run([sys.executable, str(SCRIPTS / "fw_update.py"), IP, img, "--apply"],
                           capture_output=True, text=True, timeout=600)
        out("  fw_update: " + " | ".join(r.stdout.strip().splitlines()[-3:]))
    else:
        sys.exit("unknown reset " + kind)

ok_all = True
out("# rtc_resets.py %s, %s" % (" ".join(sys.argv[1:]), datetime.datetime.now().isoformat(timespec="seconds")))
for kind in sys.argv[1:]:
    off0, st0, up0 = measure()
    t0 = time.time()
    do_reset(kind)
    time.sleep(8)
    if not wait_board():
        out("%s: the board does not answer -> FAIL" % kind)
        ok_all = False
        continue
    off1, st1, up1 = measure()
    d = off1 - off0
    ok = abs(d) <= 1.0 and st1 == 0x7 and up1 < (time.time() - t0) + 5
    ok_all &= ok
    out("%s: before offset %+.3f s status 0x%X uptime %.0f s | after offset %+.3f s status 0x%X uptime %.0f s | change %+.3f s -> %s"
        % (kind, off0, st0, up0, off1, st1, up1, d, "PASS" if ok else "FAIL"))
out("T3 -> %s" % ("PASS" if ok_all else "FAIL"))
os.makedirs("logs", exist_ok=True)
Path("logs/rtc_resets_%s.txt" % datetime.datetime.now().strftime("%Y%m%d_%H%M%S")).write_text("\n".join(log) + "\n")
