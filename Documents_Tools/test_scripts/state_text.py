#!/usr/bin/env python3
"""state_text.py STEP [STEP ...] : interlocks and warnings by name on the consoles (spec interlock_print).

Each STEP compares the text of the board with the registers (datastream TCP 2009). The expected names
come from the DSHub profile builder, not from the firmware. The USB steps use con.py.
Records: logs/state_text_<date>.txt in the current folder (run it from the spec folder).

STEP:
  help      the help text of STATE:GENERAL and STATE:GENERAL:S (USB console and TCP CLI)
  cmds      STATE:GENERAL and STATE:GENERAL:S on both consoles against the registers
  page[:S]  the USB info page for S seconds (default 12): the text against the registers, and the
            number of pages with a lost or double line (a transmit buffer that changed too early)
  seq       cmds and page with no interlock, with one (command 4), with two (V_PS_INTERLOCK_VAL below
            V_PS_MEAS, live, no Save, then written back), and after the Reset (command 5); also
            FIRST_INTERLOCK_TIME and SECOND_INTERLOCK_TIME against the host clock (rtc_timestamps OI4)
CAUTION: seq sets interlocks and sends the Reset. Do not run it while the supply feeds a load.
Set the RTC (RTC:SET) before seq, or the time checks fail. Exit 1 when a check fails."""
import datetime, re, struct, subprocess, sys, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from check_bit_names import profile_names          # noqa: E402
from rtc_stamps import Ds, console, iso, par_index  # noqa: E402

CON = HERE.parent / "scripts/con.py"
REGS = ["INTERLOCKS", "WARNINGS", "FIRST_INTERLOCK", "SECOND_INTERLOCK", "FIRST_INTERLOCK_TIME", "SECOND_INTERLOCK_TIME"]
log, fails = [], 0


def out(text=""):
    print(text, flush=True)
    log.append(text)


def check(ok, text):
    global fails
    fails += 0 if ok else 1
    out(f"  {'PASS' if ok else 'FAIL'}  {text}")


def usb(lines, seconds):
    """Send lines with con.py and return the reply for the whole time."""
    return subprocess.run([sys.executable, str(CON), "-t", str(seconds), *lines],
                          capture_output=True, text=True, check=True).stdout


def state(ds):
    r = ds.regs(REGS)
    r["MASK"] = ds.tx(3, par_index("INTERLOCKS_MASK"))[2]
    return r


def expected(r):
    """The lines that the firmware must print for the registers r."""
    il, wn = profile_names("INTERLOCK"), profile_names("WARNING")

    def bits(value, names):
        return [f"  bit {b:2d}  {names.get(b, '(unknown)')}" for b in range(32) if value >> b & 1]

    def order(which):
        v, t = r[f"{which}_INTERLOCK"], r[f"{which}_INTERLOCK_TIME"]
        if v == 0:
            return "none"
        names = ", ".join(il.get(b, f"bit {b} (unknown)") for b in range(32) if v >> b & 1)
        return f"{names}, {iso(t) if t else 'time not known'}"

    off = ", ".join(n for b, n in sorted(il.items()) if not r["MASK"] >> b & 1) or "none"
    return [f"Interlocks: 0x{r['INTERLOCKS']:08X}", *bits(r["INTERLOCKS"], il),
            f"First:      {order('FIRST')}", f"Second:     {order('SECOND')}", f"Disabled:   {off}",
            f"Warnings:   0x{r['WARNINGS']:08X}", *bits(r["WARNINGS"], wn)]


def lines_of(text):
    return [x.rstrip() for x in text.replace("\r", "").split("\n")]


def has_block(text, block):
    have = lines_of(text)
    return any(have[i:i + len(block)] == block for i in range(len(have)))


def show(text):
    for x in lines_of(text):
        if x:
            out("      | " + x)


def step_help():
    for name, text in (("USB", usb(["help"], 3)), ("TCP", console(["help"], wait=1.5)[0])):
        have = lines_of(text)
        for cmd in ("STATE:GENERAL :", "STATE:GENERAL:S :"):
            i = have.index(cmd) if cmd in have else -1
            line = have[i + 1].strip() if i >= 0 else "(not found)"
            out(f"  {name} {cmd} {line}")
            if cmd == "STATE:GENERAL :":
                check(i >= 0 and "a hex number" not in line, f"{name}: the help does not say 'a hex number'")


def step_cmds(ds):
    # ANA I2C can set its warning again between two reads: use a run where the registers did not change.
    for _ in range(5):
        before = state(ds)
        tcp_num, tcp_txt = console(["STATE:GENERAL", "STATE:GENERAL:S"])
        usb_num, usb_txt = usb(["STATE:GENERAL"], 1), usb(["STATE:GENERAL:S"], 1)
        # An empty TCP reply: another client of this host (the test dashboard) took the session over.
        if state(ds) == before and tcp_num and tcp_txt:
            break
    else:
        check(False, "no run in 5 tries with the same registers and complete TCP replies")
        return
    out(f"  registers: {before}")
    want = " ".join(f"0x{before[n]:08X}" for n in REGS[:4])
    for name, num, txt in (("TCP", tcp_num, tcp_txt), ("USB", usb_num, usb_txt)):
        show(num)
        check(re.search(r"^\d+ \d+ \d+ \d+ \d+ " + want + r"\s*$", num.replace("\r", ""), re.M) is not None,
              f"{name} STATE:GENERAL: 5 state numbers, then {want}")
        show(txt)
        check(has_block(txt, expected(before)), f"{name} STATE:GENERAL:S: the names agree with the registers")
    body = [[x for x in lines_of(t) if x and "STATE:GENERAL" not in x] for t in (tcp_txt, usb_txt)]
    check(body[0] == body[1], "the same text on TCP and USB")


def step_page(ds, seconds=12.0):
    r = state(ds)
    text = usb([""], seconds)     # an empty line turns the page on
    usb([""], 1.5)                # and off
    pages = text.split("--- Number of tasks:")[1:-1]    # the last one can be cut
    same = state(ds) == r
    good = sum(has_block(p, expected(r)) for p in pages)
    single = ["--- Time since startup [s]:", "--- UTC time:", "Warnings:", "This is Bank"]
    damaged = [p for p in pages if any(p.count(k) != 1 for k in single)]
    out(f"  {len(pages)} pages in {seconds:.0f} s")
    if pages:
        i = pages[-1].find("Interlocks:")
        show(pages[-1][i:i + 700])
    check(bool(pages) and same and good == len(pages), f"{good} of {len(pages)} pages agree with the registers")
    check(bool(pages) and not damaged, f"{len(damaged)} of {len(pages)} pages have a lost or double line")
    for p in damaged[:2]:
        show(p)


def f2w(v):
    return struct.unpack("<I", struct.pack("<f", v))[0]


def w2f(w):
    return struct.unpack("<f", struct.pack("<I", w))[0]


def step_seq(ds):
    ds.tx(5, 0, 1)
    limit = par_index("V_PS_INTERLOCK_VAL")
    old = ds.tx(3, limit)[2]
    out(f"  V_PS_INTERLOCK_VAL (parameter word {limit}) before the test: 0x{old:08X} = {w2f(old):.3f} V")
    if ds.reg("MACHINE_STATE") != 0:
        check(False, "the machine must be in OFF before the test")
        return

    def both(title):
        out(f"  -- {title}")
        step_cmds(ds)
        step_page(ds, 5.0)

    try:
        ds.tx(0, 5)
        time.sleep(3)
        both("no interlock")
        t1 = time.time()
        ds.tx(0, 4)
        time.sleep(0.5)
        r1 = state(ds)
        check(r1["FIRST_INTERLOCK"] == 0x8000 and r1["SECOND_INTERLOCK"] == 0, "command 4: the first interlock only")
        check(abs(r1["FIRST_INTERLOCK_TIME"] - t1) <= 1.5,
              f"FIRST_INTERLOCK_TIME - host = {r1['FIRST_INTERLOCK_TIME'] - t1:+.3f} s (limit 1 s + 0.5 s)")
        both("one interlock")
        ds.tx(5, 0, 1)     # the console commands do not take the control, but be sure
        meas = w2f(ds.reg("V_PS_MEAS"))
        out(f"  V_PS_MEAS {meas:.3f} V, V_PS_INTERLOCK_VAL {w2f(old):.3f} V -> {meas - 1.0:.3f} V (live, not saved)")
        t2 = time.time()
        ds.tx(4, limit, f2w(meas - 1.0))
        time.sleep(0.5)
        ds.tx(4, limit, old)
        check(ds.tx(3, limit)[2] == old, "the old limit is written back")
        r2 = state(ds)
        check(r2["INTERLOCKS"] == 0x8004 and r2["SECOND_INTERLOCK"] == 0x4, "the limit gives the second interlock (V_PS)")
        check(abs(r2["SECOND_INTERLOCK_TIME"] - t2) <= 1.5,
              f"SECOND_INTERLOCK_TIME - host = {r2['SECOND_INTERLOCK_TIME'] - t2:+.3f} s (limit 1 s + 0.5 s)")
        both("two interlocks")
        r3 = state(ds)
        check(all(r3[k] == r2[k] for k in REGS if k != "WARNINGS")
              and r3["FIRST_INTERLOCK_TIME"] == r1["FIRST_INTERLOCK_TIME"], "the order and the times stay until the Reset")
    finally:
        ds.tx(5, 0, 1)
        ds.tx(4, limit, old)
        ds.tx(0, 5)
        time.sleep(3)
        now = ds.tx(3, limit)[2]
        check(now == old, f"V_PS_INTERLOCK_VAL after the test: 0x{now:08X} = {w2f(now):.3f} V")
    r4 = state(ds)
    check(all(r4[k] == 0 for k in REGS if k != "WARNINGS"), "command 5 clears the interlocks, their order and times")
    check(ds.reg("MACHINE_STATE") == 0, "the machine is in OFF")
    both("after the Reset")


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    out(f"state_text.py {' '.join(argv)}  host {datetime.datetime.now(datetime.timezone.utc).isoformat()}")
    ds = Ds()
    for a in argv:
        name, _, arg = a.partition(":")
        out(f"--- {a}")
        if name == "help":
            step_help()
        elif name == "cmds":
            step_cmds(ds)
        elif name == "page":
            step_page(ds, float(arg or 12))
        elif name == "seq":
            step_seq(ds)
        else:
            check(False, f"unknown step {a}")
    ds.close()
    out(f"{fails} checks failed")
    Path("logs").mkdir(exist_ok=True)
    f = Path("logs") / f"state_text_{datetime.datetime.now().strftime('%Y%m%d_%H%M%S')}.txt"
    f.write_text("\n".join(log) + "\n")
    print(f"record: {f}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
