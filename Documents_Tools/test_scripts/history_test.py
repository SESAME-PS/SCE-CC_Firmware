#!/usr/bin/env python3
"""history_test.py STEP [STEP ...] : the history of interlocks and warnings (spec fault_history).

Steps t1, restart and power make events at known times. Then it reads all outputs of the board: the registers, STATE:GENERAL:S,
FW:CRASH, STATE:HISTORY (if the firmware has it) and the control panel. It looks for the name of each event
on a line that also has its time (UTC, +/- 2 s). An event with no time or no line is a FAIL.

STEP:
  t1        (T1) three interlocks (soft interlock, V_PS limit, I_PS limit) and one warning (ANA temperature limit),
            3 s apart. Read. Then the Reset (command 5). Read again: the four events must still be there.
  restart   the soft interlock, then a restart (command 255). Read: the event must still be there.
  power     the soft interlock, then the script waits until the person switches the power off and on again.
  list      read the complete history through STATE:HISTORY, and check the numbers, the pages and the marks.
  race[:N]  N Resets (default 1000), while other tasks set warnings and interlocks again at once (T4). The
            limit V_PS_SETPOINT_MAX is live and below the setpoint. After each Reset, each bit must come one time.
            It also fills the ring past its end (T7).
  cut[:N]   N restarts (default 20), each at a different time after new events (T7). Older events must stay.
  two[:N]   the command on the USB console and on the TCP console at the same time, N times (default 20, T11).
  download:FILE.fwu   Resets during a firmware download. The download must be good (T5). It installs nothing.
  save      Resets during two Saves of the active set (T5): KD + 1e-6, then the old KD (the firmware does not
            use KD). CAUTION: it saves all live parameters into the active set. Ask first.
restart, power, race, cut, two, download and save also work with interlocks that stay (a board with no ANA board).
CAUTION: the machine must be in OFF (or INTERLOCK). The limits are live (no Save) and are written back.
Set the RTC first (RTC:SET). Records: logs/history_<date>.txt in the current folder. Exit 1 when a check fails."""
import datetime, os, re, socket, struct, subprocess, sys, threading, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "scripts"))
import board_ports          # noqa: E402
from check_bit_names import profile_names          # noqa: E402
from rtc_stamps import IP, Ds, console, iso, par_index  # noqa: E402

REGS = ["MACHINE_STATE", "INTERLOCKS", "WARNINGS", "FIRST_INTERLOCK", "FIRST_INTERLOCK_TIME", "SECOND_INTERLOCK",
        "SECOND_INTERLOCK_TIME", "RTC_TIME", "RTC_STATUS"]
SOFT, V_PS, I_PS, TEMP_HIGH = 15, 2, 1, 17          # bits: three interlocks, one warning
NO_ANA = 7 << 16                                    # interlocks 16 to 18: always set with no ANA board
log, fails = [], 0


def out(text=""):
    print(text, flush=True)
    log.append(text)


def check(ok, text):
    global fails
    fails += 0 if ok else 1
    out(f"  {'PASS' if ok else 'FAIL'}  {text}")


def f2w(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def w2f(word):
    return struct.unpack("<f", struct.pack("<I", word))[0]


def panel():
    """The main screen of the control panel, with the boxes at the left and at the right on separate lines."""
    r = subprocess.run([sys.executable, str(HERE / "panel_test.py"), "show"], capture_output=True, text=True, timeout=60)
    lines = []
    for line in (r.stdout + r.stderr).splitlines():
        lines += [line[:40].rstrip(), line[40:].rstrip()] if len(line) > 40 else [line.rstrip()]
    return "\n".join(x for x in lines if x)


def outputs(ds, title):
    """Read and record all outputs of the board. Returns {output: text}."""
    out(f"-- outputs {title}")
    r = ds.regs(REGS)
    # A register pair as one line, so that a time stays with its interlock.
    names = profile_names("INTERLOCK")
    text = [f"INTERLOCKS 0x{r['INTERLOCKS']:08X} WARNINGS 0x{r['WARNINGS']:08X} machine {r['MACHINE_STATE']}"]
    for k in ("FIRST", "SECOND"):
        bits = r[f"{k}_INTERLOCK"]
        text.append(f"{k}_INTERLOCK {', '.join(n for b, n in names.items() if bits >> b & 1) or 'none'} {iso(r[f'{k}_INTERLOCK_TIME'])}")
    res = {"registers": "\n".join(text)}
    commands = ["STATE:GENERAL:S", "FW:CRASH", "STATE:HISTORY"]
    # Another client (the test dashboard) can take the console: an empty reply does not count.
    for k in range(5):
        replies = console(commands, wait=1.0)
        if "Interlocks:" in replies[0] and all(x.strip() for x in replies):
            break
        out(f"  console try {k + 1}: no complete reply ({[len(x) for x in replies]} characters: {replies[0][:80]!r})")
        time.sleep(2)
    else:
        check(False, "the TCP console gave no complete reply")
    for c, reply in zip(commands, replies):
        res[c] = reply.replace("\r", "")
    res["panel"] = panel()
    for k, v in res.items():
        out(f"[{k}]")
        for line in v.splitlines():
            if line.strip():
                out("    " + line)
    return res


def find(res, name, when):
    """The outputs that show `name` on a line with the time `when` (host, +/- 2 s)."""
    found = []
    for k, text in res.items():
        for line in text.splitlines():
            for h, m, s in re.findall(r"(\d\d):(\d\d):(\d\d)", line) if name in line else []:
                d = abs(int(h) * 3600 + int(m) * 60 + int(s) - when % 86400)
                if min(d, 86400 - d) <= 2 and k not in found:
                    found.append(k)
    return found


def check_events(res, events, title):
    for name, when in events:
        found = find(res, name, when)
        stamp = datetime.datetime.fromtimestamp(when, datetime.timezone.utc).strftime("%H:%M:%S")
        check(bool(found), f"{title}: {name}, {stamp} UTC: " + (f"with its time in {', '.join(found)}" if found else "in no output with its time"))


def ready(ds, stay=0):
    """Reset, then the machine must be in OFF with no interlock and the RTC must be set.
    `stay`: interlocks that can stay (a board with no ANA board)."""
    ds.tx(5, 0, 1)
    ds.tx(0, 5)
    time.sleep(1)
    r = ds.regs(REGS)
    offset = r["RTC_TIME"] - time.time()
    out(f"start: machine {r['MACHINE_STATE']}, INTERLOCKS 0x{r['INTERLOCKS']:X}, WARNINGS 0x{r['WARNINGS']:X}, RTC - host {offset:+.1f} s")
    ok = (r["MACHINE_STATE"] == 0 or (stay & r["INTERLOCKS"])) and not r["INTERLOCKS"] & ~stay and abs(offset) < 1.5
    if not ok:
        check(False, "the machine must be in OFF with no interlock, and the RTC must be set")
    return ok


def live_limit(ds, name, value):
    """Set a limit for 0.5 s, live, and write the old value back. Returns the time of the write."""
    k = par_index(name)
    old = ds.tx(3, k)[2]
    when = time.time()
    try:
        ds.tx(5, 0, 1)
        st = ds.tx(4, k, f2w(value))[0]
        time.sleep(0.5)
    finally:
        ds.tx(5, 0, 1)
        ds.tx(4, k, old)
    back = ds.tx(3, k)[2] == old
    out(f"  {name} {w2f(old):.3f} -> {value:.3f} (status {st}), written back: {'yes' if back else 'NO'}")
    if not back:
        check(False, f"{name} is not written back")
    return when


def step_t1(ds):
    if not ready(ds):
        return
    il, wn = profile_names("INTERLOCK"), profile_names("WARNING")
    events = [(il[SOFT], time.time())]
    ds.tx(0, 4)
    time.sleep(3)
    events.append((il[V_PS], live_limit(ds, "V_PS_INTERLOCK_VAL", w2f(ds.reg("V_PS_MEAS")) - 1.0)))
    time.sleep(3)
    events.append((il[I_PS], live_limit(ds, "I_PS_INTERLOCK_VAL", w2f(ds.reg("I_PS_MEAS")) - 1.0)))
    time.sleep(3)
    events.append((wn[TEMP_HIGH], live_limit(ds, "ANA_TEMP_WARNING_VAL", 1.0)))
    time.sleep(0.5)
    r = ds.regs(REGS)
    want = 1 << SOFT | 1 << V_PS | 1 << I_PS
    check(r["INTERLOCKS"] == want and r["WARNINGS"] >> TEMP_HIGH & 1, f"the bits are set: INTERLOCKS 0x{r['INTERLOCKS']:X}, WARNINGS 0x{r['WARNINGS']:X}")
    check_events(outputs(ds, "before the Reset"), events, "before the Reset")
    ds.tx(5, 0, 1)
    ds.tx(0, 5)
    time.sleep(1.5)
    r = ds.regs(REGS)
    check(r["INTERLOCKS"] == 0 and r["MACHINE_STATE"] == 0, f"after the Reset: INTERLOCKS 0x{r['INTERLOCKS']:X}, machine {r['MACHINE_STATE']}")
    check_events(outputs(ds, "after the Reset"), events, "after the Reset")


def alive():
    return subprocess.run(["ping", "-c1", "-W1", IP], capture_output=True).returncode == 0


def step_restart(ds, power):
    if not ready(ds, NO_ANA):
        return ds
    events = [(profile_names("INTERLOCK")[SOFT], time.time())]
    ds.tx(0, 4)
    time.sleep(2)
    r = ds.regs(REGS)
    check(r["INTERLOCKS"] & ~NO_ANA == 1 << SOFT, f"the bit is set: INTERLOCKS 0x{r['INTERLOCKS']:X}")
    before = {n: ds.reg(n) for n in ("FIRMWARE_VERSION", "CRASH_COUNT", "FW_UPDATE_TIME")}
    if power:
        out(f"NOW switch the power off, wait 10 s, and switch it on again ({time.strftime('%H:%M:%S')})")
        end = time.time() + 1800
        last = time.time()
        while alive() and time.time() < end:
            time.sleep(0.5)
            last = time.time()
        if time.time() - last > 10:
            check(False, "this PC stopped for a time (sleep): the result is not valid, do the step again")
            return ds
        if alive():
            check(False, "the power was not switched off in 30 minutes")
            return ds
        out(f"  the board is off ({time.strftime('%H:%M:%S')})")
    else:
        ds.tx(5, 0, 1)
        try:
            ds.tx(0, 255)
        except (OSError, struct.error):
            pass                            # the board can restart before its reply
        time.sleep(3)
    ds.close()
    end = time.time() + 1800
    while time.time() < end:
        try:
            ds = Ds()
            ds.reg("RTC_TIME")
            break
        except (OSError, struct.error):
            time.sleep(1)
    time.sleep(8)                           # the Flash store task and the servers start
    out(f"  the board is on again ({time.strftime('%H:%M:%S')})")
    after = {n: ds.reg(n) for n in before}
    if after != before:
        check(False, f"another board or firmware answers, or a crash came: {before} -> {after}. The result is not valid")
        return ds
    title = "after the power loss" if power else "after the restart"
    check_events(outputs(ds, title), events, title)
    return ds


LINE = re.compile(r"^ *(\d+)([* ]) (\d{4}-\S+Z|up \S+ s) +(INTERLOCK|WARNING|RESET|START) +(.+?)  +(\S.*?)  +(\S.*)$", re.M)


def parse(text):
    """The events of a reply: {number: (mark, time, type, name, machine, PS)}."""
    return {int(m[0]): m[1:] for m in LINE.findall(text.replace("\r", ""))}


def history(oldest=0):
    """All events from the newest back to `oldest`, through the pages of STATE:HISTORY, and the first line."""
    for k in range(5):
        try:
            return _history(oldest)
        except OSError:                     # another client can take the console: read all again
            time.sleep(1.5)
    raise SystemExit("no complete reply to STATE:HISTORY")


def _history(oldest):
    events, command, head = {}, "STATE:HISTORY", ""
    s = socket.create_connection((IP, board_ports.CONSOLE), timeout=3)
    try:
        time.sleep(0.3)
        s.recv(4096)
        for _ in range(400):
            s.sendall(command.encode() + b"\r\n")
            text, last = "", 0
            # A page ends with the line "Older", or with the oldest event of the first line.
            while not re.search(r"Older: STATE:HISTORY \d+\r\n", text) and not (last and min(parse(text), default=last + 1) <= last and text.endswith("\n")):
                d = s.recv(8192)
                if not d:
                    raise OSError("closed")
                text += d.decode(errors="replace")
                m = re.search(r"Events (\d+) to \d+, .*\n", text)
                last = int(m[1]) if m else 0
            head = head or next(x for x in text.splitlines() if "newest first" in x).strip()
            events.update(parse(text))
            older = re.search(r"Older: STATE:HISTORY (\d+)", text)
            if not older or int(older[1]) < oldest:
                return events, head
            command = f"STATE:HISTORY {older[1]}"
        raise OSError("no end")
    finally:
        s.close()


def gaps(events):
    n = sorted(events)
    return [(a, b) for a, b in zip(n, n[1:]) if b != a + 1]


def step_list():
    events, head = history()
    out(f"  {head}")
    m = re.search(r"Events (\d+) to (\d+), (.*?), newest", head)
    check(bool(m) and min(events) == int(m[1]) or bool(gaps(events)), f"{len(events)} events, {min(events)} to {max(events)}, gaps {gaps(events)}")
    marked = [k for k in events if events[k][0] == "*"]
    last = max([k for k in events if events[k][2] in ("RESET", "START")], default=0)
    check(all(k >= last for k in marked) and all(k in marked for k in events if k > last), f"the mark * is on the events after number {last}")
    for k in sorted(events)[-12:]:
        out(f"    {k} {' | '.join(events[k])}")


def step_race(ds, n):
    k = par_index("V_PS_SETPOINT_MAX")
    ds.tx(5, 0, 1)
    old, low = ds.tx(3, k)[2], ds.reg("V_PS_SETPOINT")
    st = ds.tx(4, k, f2w(w2f(low) - 0.01))[0]
    out(f"  V_PS_SETPOINT_MAX {w2f(old):.3f} -> {w2f(low) - 0.01:.3f}, live (status {st})")
    limited = 1 << next(b for b, x in profile_names("WARNING").items() if "etpoint" in x)
    lost = double = resets = total = missing = 0
    try:
        first = max(history(10 ** 9)[0])
        for block in range(0, n, 200):
            ds.tx(5, 0, 1)
            done = 0
            for i in range(min(200, n - block)):
                done += ds.tx(0, 5)[0] >= 0
                # The Machine task waits up to 200 ms for interlocks that stay, and drops a Reset in that time.
                # The phase to the 10 ms polls moves.
                time.sleep(0.23 + 0.0007 * (i % 30))
            time.sleep(0.5)
            events, _ = history(first)
            new = {x: events[x] for x in events if x > first}
            missing += len(gaps(new)) + (min(new) != first + 1)
            total += len(new)
            marks = [x for x in sorted(new) if new[x][2] == "RESET"]
            resets += len(marks)
            if len(marks) != done:
                out(f"  block {block}: {done} Resets sent, {len(marks)} in the history")
            for a, b in zip(marks, marks[1:]):
                names = [new[x][2:4] for x in range(a + 1, b) if x in new]
                double += len(names) - len(set(names))
                lost += not any(t == "WARNING" and "etpoint" in s for t, s in names)
            first = max(new)
    finally:
        ds.tx(5, 0, 1)
        ds.tx(4, k, old)
    check(ds.tx(3, k)[2] == old, "V_PS_SETPOINT_MAX is written back")
    ds.tx(0, 5)
    time.sleep(0.5)
    out(f"  {resets} Resets, {total} events, the newest number is {first}")
    check(resets == n, f"all {n} Resets are in the history")
    check(double == 0, f"events that came two times between two Resets: {double}")
    check(lost == 0, f"intervals with no setpoint warning: {lost} (bit 0x{limited:X} comes again after each Reset)")
    check(missing == 0, f"gaps in the numbers: {missing}")


def reconnect(ds):
    ds.close()
    end = time.time() + 60
    while time.time() < end:
        try:
            ds = Ds()
            ds.reg("RTC_TIME")
            return ds
        except (OSError, struct.error):
            time.sleep(0.5)
    raise SystemExit("the board does not answer")


def step_cut(ds, n):
    crashes = ds.reg("CRASH_COUNT")
    before, _ = history()
    jumps = []
    for i in range(n):
        ds.tx(5, 0, 1)
        for _ in range(3):
            ds.tx(0, 5)                     # Resets make new events, and an erase in some of the runs
        time.sleep(0.001 * (i * 3 % 40))
        try:
            ds.tx(0, 255)
        except (OSError, struct.error):
            pass
        time.sleep(2)
        ds = reconnect(ds)
    time.sleep(6)
    after, head = history()
    out(f"  {head}")
    jumps = [b - a for a, b in gaps(after)]
    changed = [x for x in before if x in after and before[x][1:] != after[x][1:]]
    gone = [x for x in before if x not in after and x > min(after)]
    check(not changed and not gone, f"the {len(before)} older events: {len(changed)} changed, {len(gone)} gone (the oldest can go: the ring)")
    starts = [x for x in after if x > max(before) and after[x][2] == "START"]
    check(len(starts) == n, f"{len(starts)} starts of the board for {n} restarts")
    check("flash OK" in head, "the flash works")
    out(f"  jumps of the number (a cut write): {jumps}")
    check(ds.reg("CRASH_COUNT") == crashes, f"no crash: CRASH_COUNT {ds.reg('CRASH_COUNT')}")
    return ds


def step_two(n):
    bad = 0
    want, _ = history(10 ** 9)
    for i in range(n):
        got = {}

        def usb():
            r = subprocess.run([sys.executable, str(HERE.parent / "scripts" / "con.py"), "-t", "1.2", "STATE:HISTORY"], capture_output=True, text=True)
            got["usb"] = r.stdout

        def tcp():
            got["tcp"] = console(["STATE:HISTORY"], wait=1.0)[0]
        jobs = [threading.Thread(target=f) for f in (usb, tcp)]
        jobs[0].start()
        time.sleep(0.02 * (i % 25))         # con.py starts, then sends for about 0.15 s
        jobs[1].start()
        for j in jobs:
            j.join()
        for k in ("usb", "tcp"):
            if parse(got[k]) != want or "newest first" not in got[k]:
                bad += 1
                out(f"  run {i}, {k}: {len(parse(got[k]))} of {len(want)} events agree in form: {got[k][:300]!r}")
    check(bad == 0, f"{n} times on two consoles: {bad} bad replies")


def step_during(ds, title, work):
    """Send Resets while work() runs. The history must have all of them, with no gap."""
    first = max(history(10 ** 9)[0])
    res = {}
    job = threading.Thread(target=lambda: res.update(ok=work(ds)))
    # The datastream server has one client, so both threads use one connection.
    lock, tx = threading.Lock(), ds.tx

    def locked(*a):
        with lock:
            return tx(*a)
    ds.tx = locked
    ds.tx(5, 0, 1)
    sent, bits = 0, ds.reg("INTERLOCKS")
    job.start()
    while job.is_alive() or sent < 3:
        sent += ds.tx(0, 5)[0] >= 0
        time.sleep(0.25)                    # see step_race()
    job.join()
    time.sleep(1)
    events, head = history(first)
    new = {x: events[x] for x in events if x > first}
    check(bool(res.get("ok")), f"{title} is good")
    check(sum(new[x][2] == "RESET" for x in new) == sent, f"{sent} Resets during {title}, all in the history (interlocks 0x{bits:X})")
    check(not gaps(new) and "flash OK" in head, f"no gap in the numbers, {head.split(',')[1].strip()}")


def download(path):
    def work(_):
        r = subprocess.run([sys.executable, str(HERE.parent / "scripts" / "fw_update.py"), IP, path], capture_output=True, text=True)
        out("  " + " / ".join((r.stdout + r.stderr).strip().splitlines()[-3:]))
        return r.returncode == 0
    return work


def save(ds):
    before = ds.reg("PARAMS_SAVE_TIME")
    st = ds.tx(0, 9)[0]
    time.sleep(3)
    status, after = ds.reg("PARAMS_STORE_STATUS"), ds.reg("PARAMS_SAVE_TIME")
    out(f"  Save: reply {st}, PARAMS_STORE_STATUS {status}, PARAMS_SAVE_TIME {iso(before)} -> {iso(after)}")
    return st >= 0 and status == 2


def step_save(ds):
    """A Save with no change writes nothing. So change KD (not used by the firmware) by 1e-6, and back."""
    k = par_index("KD")
    ds.tx(5, 0, 1)
    old = ds.tx(3, k)[2]
    for title, word in (("the Save with KD + 1e-6", f2w(w2f(old) + 1e-6)), ("the Save with the old KD", old)):
        ds.tx(4, k, word)
        step_during(ds, title, save)
    check(ds.tx(3, k)[2] == old, f"KD is written back ({w2f(old)})")


STEPS = ("t1", "restart", "power", "list", "race", "cut", "two", "download", "save")


def main(argv):
    if not argv or any(a.split(":")[0] not in STEPS for a in argv):
        print(__doc__)
        return 2
    out(f"history_test.py {' '.join(argv)}  host {datetime.datetime.now(datetime.timezone.utc).isoformat()}")
    ds = Ds()
    try:
        for a in argv:
            out(f"--- {a}")
            a, _, arg = a.partition(":")
            if a == "t1":
                step_t1(ds)
            elif a == "list":
                step_list()
            elif a == "race":
                step_race(ds, int(arg or 1000))
            elif a == "cut":
                ds = step_cut(ds, int(arg or 20))
            elif a == "two":
                step_two(int(arg or 20))
            elif a == "download":
                step_during(ds, "the download", download(os.path.abspath(arg)))
            elif a == "save":
                step_save(ds)
            else:
                ds = step_restart(ds, a == "power")
    finally:
        ds.close()
        out(f"{fails} checks failed")
        Path("logs").mkdir(exist_ok=True)
        f = Path("logs") / f"history_{datetime.datetime.now().strftime('%Y%m%d_%H%M%S')}.txt"
        f.write_text("\n".join(log) + "\n")
        print(f"record: {f}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
