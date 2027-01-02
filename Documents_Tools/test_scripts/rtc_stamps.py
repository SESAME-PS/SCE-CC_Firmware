#!/usr/bin/env python3
"""rtc_stamps.py STEP [STEP ...] : REGRESSION RT5-RT8 (spec rtc_timestamps): the RTC time stamps.

Each STEP compares a time stamp of the board with the host clock (UTC). The board time must be
set (RTC:SET) before the run, except for the "not set" test (T7). Records: logs/rtc_stamps_<date>.txt
in the current folder (run it from the spec folder).

STEP:
  regs        the time registers (RTC_TIME, the interlock, Save, update and anchor times), ISO UTC
  crash       FW:CRASH: the list and the newest record in detail
  fwstatus    FW:STATUS ("last step")
  dbglog[:S]  the debug log (TCP 22020) for S seconds (default 8): the time prefix of each line
              against the host time of the receive
  interlock   command 4 (soft interlock): FIRST_INTERLOCK_TIME against the host; then command 5:
              the interlock times read 0
  save        KD (parameter, not used by the firmware) +1e-6, then Save (command 9) into the
              active set: PARAMS_SAVE_TIME against the host. Then KD back and a second Save
  anchor[:S]  the ADC anchor for S seconds (default 20): the anchor second against RTC_TIME, and
              the fit sample = a + rate * second (residuals in ms); also a stream first_index
              against the anchor (ds_stream.py)
  anchorabs[:S]  the ADC anchor against the RTC ms value for S seconds (default 40), all on the
              board: RTC:GET, ADC:STORE (live_count), RTC:GET. The anchor gives the time of
              live_count, and the two RTC reads give its limits. This shows a constant offset,
              which the fit of "anchor" cannot show
Host time: time.time() of this host (NTP). A pass limit is in each line.
"""
import datetime, os, re, socket, struct, subprocess, sys, time
from pathlib import Path

IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS / "scripts"))
from fw_update import register_index  # noqa: E402
import board_ports  # noqa: E402

log = []


def out(text=""):
    print(text, flush=True)
    log.append(text)


def iso(unix_s):
    if unix_s == 0:
        return "0 (not set / not known)"
    return datetime.datetime.fromtimestamp(unix_s, datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


class Ds:
    """Datastream TCP 22009."""
    def __init__(self):
        self.s = socket.create_connection((IP, board_ports.DS_TCP), 3)

    def tx(self, t, a, v=0):
        self.s.sendall(struct.pack("<HHI", t, a, v))
        d = b""
        while len(d) < 8:
            d += self.s.recv(8 - len(d))
        return struct.unpack("<hHI", d)

    def reg(self, name):
        return self.tx(1, register_index(name))[2]

    def regs(self, names):
        # All requests in one TCP write: the replies come from one pass of the task.
        self.s.sendall(b"".join(struct.pack("<HHI", 1, register_index(n), 0) for n in names))
        d = b""
        while len(d) < 8 * len(names):
            d += self.s.recv(8 * len(names) - len(d))
        return {n: struct.unpack("<hHI", d[8 * i:8 * i + 8])[2] for i, n in enumerate(names)}

    def close(self):
        self.s.close()


def console(cmds, wait=0.8, tries=5):
    # One client at a time on 22008: the test dashboard polls it too, so try again.
    for k in range(tries):
        try:
            return _console(cmds, wait)
        except OSError:
            if k == tries - 1:
                raise
            time.sleep(1.5)


def _console(cmds, wait):
    s = socket.create_connection((IP, board_ports.CONSOLE), timeout=3)
    time.sleep(0.3)
    s.recv(4096)
    res = []
    for c in cmds:
        s.sendall(c.encode() + b"\r\n")
        buf = b""
        s.settimeout(wait)
        try:
            while True:
                d = s.recv(8192)
                if not d:
                    break
                buf += d
        except socket.timeout:
            pass
        res.append(buf.decode(errors="replace"))
    try:
        s.sendall(b"quit\r\n")
    except OSError:
        pass
    s.close()
    return res


TIME_REGS = ["RTC_TIME", "RTC_STATUS", "FIRST_INTERLOCK", "FIRST_INTERLOCK_TIME", "SECOND_INTERLOCK",
             "SECOND_INTERLOCK_TIME", "PARAMS_SET_ACTIVE", "PARAMS_SAVE_TIME", "FW_LAST_RESULT", "FW_UPDATE_TIME",
             "ADC_ANCHOR_TIME", "ADC_ANCHOR_SAMPLE"]


def step_regs():
    ds = Ds()
    names = [n for n in TIME_REGS if _has(n)]
    r = ds.regs(names)
    t = time.time()
    ds.close()
    out(f"regs at host {iso(int(t))} ({t:.3f})")
    for n in names:
        v = r[n]
        extra = f"  {iso(v)}" if n.endswith("_TIME") else ""
        if n == "RTC_STATUS":
            extra = f"  0x{v:X}"
        out(f"  {n:22s} {v}{extra}")
    if r.get("RTC_TIME"):
        d = r["RTC_TIME"] - t
        out(f"  RTC_TIME - host = {d:+.3f} s  ({'PASS' if abs(d) <= 1.5 else 'FAIL'} limit 1 s + 0.5 s read)")


def _has(name):
    try:
        register_index(name)
        return True
    except ValueError:
        out(f"  {name}: no such register in this build")
        return False


def step_crash():
    lst = console(["FW:CRASH"], wait=2.0)[0]
    out("FW:CRASH:")
    for line in lst.strip().splitlines():
        out("  " + line)
    seqs = [int(m) for m in re.findall(r"^#(\d+) ", lst, flags=re.M)]
    if seqs:
        det = console([f"FW:CRASH {max(seqs)}"], wait=2.0)[0]
        out(f"FW:CRASH {max(seqs)}:")
        for line in det.strip().splitlines():
            out("  " + line)


def step_fwstatus():
    out("FW:STATUS: " + console(["FW:STATUS"])[0].strip())


def step_dbglog(seconds=8.0):
    s = socket.create_connection((IP, board_ports.DEBUG_LOG), timeout=3)
    s.settimeout(0.5)
    end, buf, lines = time.time() + seconds, b"", []
    while time.time() < end:
        try:
            d = s.recv(4096)
        except socket.timeout:
            continue
        if not d:
            break
        t = time.time()
        buf += d
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            lines.append((t, line.decode(errors="replace").rstrip("\r")))
    s.close()
    out(f"debug log {board_ports.DEBUG_LOG}, {seconds:.0f} s, {len(lines)} lines:")
    worst = 0.0
    for t, line in lines:
        m = re.match(r"(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3})Z ", line)
        note = ""
        if m:
            bt = datetime.datetime.strptime(m.group(1), "%Y-%m-%dT%H:%M:%S.%f").replace(
                tzinfo=datetime.timezone.utc).timestamp()
            worst = max(worst, abs(bt - t))
            note = f"   [board - host {bt - t:+.3f} s]"
        out("  " + line + note)
    out(f"  largest |board - host| of a stamped line: {worst:.3f} s (limit 1 s; a queued line is older)")


def step_interlock():
    ds = Ds()
    ds.tx(5, 0, 1)
    t0 = time.time()
    st = ds.tx(0, 4)[0]
    time.sleep(0.5)
    r = ds.regs(["FIRST_INTERLOCK", "FIRST_INTERLOCK_TIME", "SECOND_INTERLOCK", "SECOND_INTERLOCK_TIME"])
    out(f"command 4 status {st} at host {t0:.3f}: {r}")
    if r["FIRST_INTERLOCK_TIME"]:
        d = r["FIRST_INTERLOCK_TIME"] - t0
        out(f"  FIRST_INTERLOCK_TIME {iso(r['FIRST_INTERLOCK_TIME'])} - host = {d:+.3f} s "
            f"({'PASS' if -1.5 <= d <= 1.5 else 'FAIL'}, limit 1 s + 0.5 s)")
    time.sleep(1.0)
    r2 = ds.regs(["FIRST_INTERLOCK_TIME"])
    out(f"  after 1 s: FIRST_INTERLOCK_TIME {r2['FIRST_INTERLOCK_TIME']} "
        f"({'PASS' if r2['FIRST_INTERLOCK_TIME'] == r['FIRST_INTERLOCK_TIME'] else 'FAIL'}: it stays)")
    st = ds.tx(0, 5)[0]
    time.sleep(1.0)
    r3 = ds.regs(["FIRST_INTERLOCK", "FIRST_INTERLOCK_TIME", "SECOND_INTERLOCK_TIME"])
    ok = r3["FIRST_INTERLOCK_TIME"] == 0 and r3["SECOND_INTERLOCK_TIME"] == 0
    out(f"command 5 status {st}: {r3} ({'PASS' if ok else 'FAIL'}: Reset clears the times)")
    ds.close()


def par_index(name):
    path = TOOLS.parent / "CM4/application/header/ds_sce2_cc_parameters.h"
    text = path.read_text()
    body = text[text.index("{", text.index("typedef struct")):]
    body = re.sub(r"/\*.*?\*/", "", body[:body.index("}")], flags=re.S)
    body = re.sub(r"//.*", "", body)
    names = []
    for _, field, count in re.findall(r"\b(uint32_t|int32_t|float)\s+(\w+)\s*(?:\[(\d+)\])?\s*;", body):
        names += [field] * int(count or 1)
    return names.index(name)


def save_once(ds):
    t0 = time.time()
    st = ds.tx(0, 9)[0]
    for _ in range(50):
        time.sleep(0.2)
        status = ds.reg("PARAMS_STORE_STATUS")
        if status != 1:     # not BUSY
            break
    r = ds.regs(["PARAMS_SET", "PARAMS_SET_ACTIVE", "PARAMS_STORE_STATUS", "PARAMS_SAVE_TIME"])
    d = r["PARAMS_SAVE_TIME"] - t0
    out(f"  Save status {st} at host {t0:.3f}: {r}; PARAMS_SAVE_TIME {iso(r['PARAMS_SAVE_TIME'])} - host = "
        f"{d:+.3f} s ({'PASS' if -1.5 <= d <= 2.5 else 'FAIL'}, limit 1 s + the write time)")


def step_save():
    ds = Ds()
    ds.tx(5, 0, 1)
    active = ds.reg("PARAMS_SET_ACTIVE")
    ds.tx(2, register_index("PARAMS_SET"), active)
    kd = par_index("KD")
    old = ds.tx(3, kd)[2]
    new = struct.unpack("<I", struct.pack("<f", struct.unpack("<f", struct.pack("<I", old))[0] + 1e-6))[0]
    out(f"save: active set {active}, KD word 0x{old:08X} -> 0x{new:08X}")
    ds.tx(4, kd, new)
    save_once(ds)
    time.sleep(2.0)
    ds.tx(4, kd, old)
    out("save: KD back")
    save_once(ds)
    ds.close()


def step_anchor(seconds=20.0):
    ds = Ds()
    rate = struct.unpack("<f", struct.pack("<I", ds.reg("ADC_FREQUENCY")))[0]
    pts, last = [], None
    end = time.time() + seconds
    while time.time() < end:
        r = ds.regs(["ADC_ANCHOR_TIME", "ADC_ANCHOR_SAMPLE", "RTC_TIME"])
        if r["ADC_ANCHOR_TIME"] and r["ADC_ANCHOR_TIME"] != last:
            last = r["ADC_ANCHOR_TIME"]
            pts.append((r["ADC_ANCHOR_TIME"], r["ADC_ANCHOR_SAMPLE"], r["RTC_TIME"]))
        time.sleep(0.1)
    ds.close()
    out(f"anchor: ADC_FREQUENCY {rate:.3f} Hz, {len(pts)} anchors in {seconds:.0f} s")
    if len(pts) < 3:
        out("  FAIL: fewer than 3 anchors (time not set or the ADC store stopped?)")
        return
    t0, s0 = pts[0][0], pts[0][1]
    xs = [p[0] - t0 for p in pts]
    ys = [((p[1] - s0) & 0xFFFFFFFF) for p in pts]          # 32-bit difference
    n = len(xs)
    mx, my = sum(xs) / n, sum(ys) / n
    slope = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sum((x - mx) ** 2 for x in xs)
    res = [(y - (my + slope * (x - mx))) / rate * 1000 for x, y in zip(xs, ys)]
    lag = max(abs(p[2] - p[0]) for p in pts)
    out(f"  fit: {slope:.2f} samples per RTC second ({(slope / rate - 1) * 1e6:+.1f} ppm against ADC_FREQUENCY)")
    out(f"  residuals: max |r| {max(abs(r) for r in res):.2f} ms, rms {(sum(r * r for r in res) / n) ** 0.5:.2f} ms "
        f"({'PASS' if max(abs(r) for r in res) <= 10 else 'FAIL'}, limit 10 ms)")
    out(f"  largest |RTC_TIME - ADC_ANCHOR_TIME| at a read: {lag} s (pass: 1 or less)")
    for p, r in zip(pts, res):
        out(f"    {p[0]} {iso(p[0])} sample {p[1]} residual {r:+.2f} ms")
    # The stream index is the same counter: a packet near now must fit the anchor.
    try:
        csv = Path(os.environ.get("TMPDIR", "/tmp")) / "rtc_stamps_stream.csv"
        q = subprocess.run([sys.executable, str(TOOLS / "scripts/ds_stream.py"), IP, "stream", "1", "--mask", "0x8000",
                            "--seconds", "1", "--csv", str(csv)], capture_output=True, text=True, timeout=30)
        rows = csv.read_text().splitlines() if csv.exists() else []
        m = re.match(r"(\d+),", rows[-1]) if len(rows) > 1 else None
        if m:
            fi = int(m.group(1))        # the index of the newest row received
            ds = Ds()
            r = ds.regs(["ADC_ANCHOR_TIME", "ADC_ANCHOR_SAMPLE"])
            ds.close()
            age = (((fi & 0xFFFFFFFF) - r["ADC_ANCHOR_SAMPLE"]) & 0xFFFFFFFF) / rate
            if age > 2 ** 31 / rate:
                age -= 2 ** 32 / rate
            out(f"  stream first_index {fi}: {age:+.3f} s from the anchor second {r['ADC_ANCHOR_TIME']} "
                f"({'PASS' if -3 < age < 3 else 'FAIL'}: the same counter)")
        else:
            out("  stream: no first_index in the ds_stream.py output (see the output):")
            for line in (q.stdout + q.stderr).splitlines()[-8:]:
                out("    " + line)
    except Exception as e:  # noqa: BLE001
        out(f"  stream: not run ({e})")


def step_anchorabs(seconds=40.0):
    step_ms = 1000.0 / 256              # RTC sub-second step (PREDIV_S 255): a read can be this late

    def ask(s, line, pattern):
        s.sendall(line.encode() + b"\r\n")
        buf = b""
        while True:                     # stop at the value, so that the two RTC reads stay close
            m = re.search(pattern, buf)
            if m:
                return m
            d = s.recv(8192)
            if not d:
                raise OSError("console closed")
            buf += d

    ds = Ds()
    rate = struct.unpack("<f", struct.pack("<I", ds.reg("ADC_FREQUENCY")))[0]
    for k in range(5):                  # one client at a time: the dashboard polls port 22008 too
        try:
            s = socket.create_connection((IP, board_ports.CONSOLE), timeout=3)
            time.sleep(0.3)
            s.recv(4096)
            break
        except OSError:
            if k == 4:
                raise
            time.sleep(1.5)
    rtc = rb"\.(\d{3})Z unix=(\d+)[^\n]*\n[^\n]*status[^\n]*\n"
    rows, end = [], time.time() + seconds
    while time.time() < end:
        a = ask(s, "RTC:GET", rtc)
        c = ask(s, "ADC:STORE", rb"live_count (\d+)[\s\S]*block copy[^\n]*\n")
        b = ask(s, "RTC:GET", rtc)
        r = ds.regs(["ADC_ANCHOR_TIME", "ADC_ANCHOR_SAMPLE"])
        if not r["ADC_ANCHOR_TIME"]:
            continue
        n = (int(c.group(1)) - r["ADC_ANCHOR_SAMPLE"] + 2 ** 31) % 2 ** 32 - 2 ** 31    # signed
        t0 = r["ADC_ANCHOR_TIME"]
        est = n / rate * 1000           # ms from the anchor second
        lo = (int(a.group(2)) - t0) * 1000 + int(a.group(1))
        hi = (int(b.group(2)) - t0) * 1000 + int(b.group(1)) + step_ms
        rows.append((est - hi, est - lo, hi - lo, t0, r["ADC_ANCHOR_SAMPLE"]))
        time.sleep(0.05)
    s.sendall(b"quit\r\n")
    s.close()
    ds.close()
    if len(rows) < 20:
        out(f"  FAIL: only {len(rows)} reads with a valid anchor")
        return
    # The error (anchor time - RTC time) of each read is between e_lo and e_hi.
    worst = max(max(e_lo, -e_hi, 0.0) for e_lo, e_hi, *_ in rows)
    w = sorted(x[2] for x in rows)
    out(f"anchorabs: {len(rows)} reads in {seconds:.0f} s, width of the limits: min {w[0]:.1f}, median {w[len(w) // 2]:.1f} ms")
    out(f"  error proved outside 0: {worst:.2f} ms at most")
    lo, hi = max(x[0] for x in rows), min(x[1] for x in rows)
    if lo <= hi:
        out(f"  a constant error that fits all reads: {lo:+.2f} to {hi:+.2f} ms")
        ok = -10 <= lo and hi <= 10
    else:
        # The error changes in the run: use the narrow reads for the limit
        narrow = [x for x in rows if x[2] <= 10]
        lo, hi = (min(x[0] for x in narrow), max(x[1] for x in narrow)) if narrow else (-999, 999)
        out(f"  no constant error fits all reads; {len(narrow)} narrow reads: {lo:+.2f} to {hi:+.2f} ms")
        ok = -10 <= lo and hi <= 10
    out(f"  {'PASS' if ok else 'FAIL'} (limit 10 ms)")
    seen = sorted({(x[3], x[4]) for x in rows})
    d = [((b[1] - a[1]) & 0xFFFFFFFF) / (b[0] - a[0]) for a, b in zip(seen, seen[1:])]
    out(f"  samples between anchors, for each second: min {min(d):.1f}, max {max(d):.1f}")


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    out(f"rtc_stamps.py {' '.join(argv)}  board {IP}  host {datetime.datetime.now(datetime.timezone.utc).isoformat()}")
    for a in argv:
        name, _, arg = a.partition(":")
        out(f"--- {a}")
        if name == "regs":
            step_regs()
        elif name == "crash":
            step_crash()
        elif name == "fwstatus":
            step_fwstatus()
        elif name == "dbglog":
            step_dbglog(float(arg or 8))
        elif name == "interlock":
            step_interlock()
        elif name == "save":
            step_save()
        elif name == "anchorabs":
            step_anchorabs(float(arg or 40))
        elif name == "anchor":
            step_anchor(float(arg or 20))
        else:
            out(f"unknown step {a}")
    Path("logs").mkdir(exist_ok=True)
    f = Path("logs") / f"rtc_stamps_{datetime.datetime.now().strftime('%Y%m%d_%H%M%S')}.txt"
    f.write_text("\n".join(log) + "\n")
    print(f"record: {f}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
