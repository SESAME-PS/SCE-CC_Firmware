#!/usr/bin/env python3
"""control_test.py TEST [ARG] ... : the write control on each interface (spec control_release).

    leave [N]      T4: TCP client A takes the control and leaves (close, reset; N times each, default 3);
                   client B on the same port writes without a take. Ports 22009 and 22008.
    cable [S]      T4: as leave, but the link of A is lost for S seconds (default 90:
                   the stack finds a silent client on 22009 after 45 to 60 s, on 22008 after about 20 s). The board switches its
                   Ethernet PHY off through the J-Link or the ST-LINK (linkloss.py). Port 22009, then 22008.
    release        T1, T2: take, write, release, write on each interface; a release from another interface;
                   a release with no owner; the values and the words of CONTROL
    race SECONDS   T3: TCP 22009 and TCP CLI take and release in a loop; a UDP client reads the owner and
                   tries to write. Default 600.
    owner [N]      T13: N random steps (default 200): clients of all interfaces come, take, release and go;
                   CONTROL_INTERFACE is compared with the expected owner after each step
    dshub          T8: the requests of the present DSHub: take with value 1 (TCP) and 2 (UDP), a new connection
    old            T6: send a release to the firmware on the board, and show who has the control (for a
                   firmware before control_release: it takes the control)
    usbtime [S]    CR10: the USB console takes the control and is quiet; time until the control is free
    on WAY         T7: lose the control in ON (the machine must be in ON). WAY: close | reset | cli | panel | usb |
                   release | other | race. Prints the state, the output voltage and the warnings. "race": the
                   machine must be in STANDBY; the client sends ON and closes at once.
    onall [WAY ..] T7: each way (default: all but usb). CAUTION: it switches the output ON for each way, and OFF
                   after it. Start watch.py first. It does the operator Reset. It ends in OFF.

--no-usb leaves the USB console out. No test but "on race" and "onall" changes the machine state, and no test saves a
parameter: the writes give RTC_SET_TIME and a parameter their present value, and the command is number 99,
which does not exist. Board IP: DS_BOARD_IP. USB port: DS_CONSOLE. Records: logs/control_<test>_<date>.log
in the current folder. Exit 1 when a check fails."""
import os, random, re, socket, struct, subprocess, sys, threading, time
from pathlib import Path
from types import SimpleNamespace

TOOLS = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(TOOLS / "scripts"), str(TOOLS / "test_scripts")]
from fw_update import register_index  # noqa: E402
import board_ports  # noqa: E402

IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
REG, PAR = register_index("RTC_SET_TIME"), 12
OK_TAKE, REFUSED = 5, -6
NAMES = {0: "nobody", 1: "TCP", 2: "UDP", 101: "CLI", 102: "USB", 103: "panel"}
fails = 0
log_file = None


def say(text):
    line = f"{time.strftime('%H:%M:%S')} {text}"
    print(line, flush=True)
    log_file.write(line + "\n")
    log_file.flush()


def check(ok, text):
    global fails
    fails += not ok
    say(("PASS  " if ok else "FAIL  ") + text)
    return ok


def end(s, reset=False):
    if reset:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
    s.close()


class Tcp:
    """Datastream on TCP 22009."""
    name, number = "TCP", 1

    def __init__(self):
        # One client at a time: the server needs a moment after the last one.
        for k in range(20):
            try:
                self.s = socket.create_connection((IP, board_ports.DS_TCP), 3)
                self.tx(6, 2)
                return
            except (OSError, struct.error):
                time.sleep(0.2)
        raise SystemExit("no datastream TCP connection")

    def tx(self, t, a, v=0):
        self.s.sendall(struct.pack("<HHI", t, a, v))
        d = b""
        while len(d) < 8:
            part = self.s.recv(8 - len(d))
            if not part:
                raise OSError("closed by the board")
            d += part
        return struct.unpack("<hHI", d)

    def take(self):
        return self.tx(5, 0, 1)[0] == OK_TAKE

    def release(self):
        return self.tx(5, 0, 0)[0]

    def writes(self):
        """The replies to a register write, a parameter write and a system command."""
        reg, par = self.tx(1, REG)[2], self.tx(3, PAR)[2]
        return [self.tx(2, REG, reg)[0], self.tx(4, PAR, par)[0], self.tx(0, 99)[0]]

    def can_write(self):
        w = self.writes()
        return True if w == [2, 4, -1] else False if w == [REFUSED] * 3 else w

    def leave(self, reset=False):
        end(self.s, reset)


class Udp(Tcp):
    """Datastream on UDP 22011."""
    name, number = "UDP", 2

    def __init__(self):
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.settimeout(0.5)

    def tx(self, t, a, v=0):
        for _ in range(4):
            self.s.sendto(struct.pack("<HHI", t, a, v), (IP, board_ports.DS_UDP))
            try:
                return struct.unpack("<hHI", self.s.recv(64)[:8])
            except socket.timeout:
                continue
        raise OSError("no UDP reply")


class Cli:
    """TCP CLI on port 22008. The commands are the same on the USB console."""
    name, number = "CLI", 101

    def __init__(self):
        for k in range(20):
            try:
                self.s = socket.create_connection((IP, board_ports.CONSOLE), 3)
                if b"command server" in self.recv():
                    return
                self.s.close()
            except OSError:
                pass
            time.sleep(0.2)
        raise SystemExit("no TCP CLI connection")

    def recv(self, wait=1.0):
        self.s.settimeout(wait)
        out = b""
        try:
            while True:
                d = self.s.recv(4096)
                if not d:
                    break
                out += d
                self.s.settimeout(0.08)
        except socket.timeout:
            pass
        return out

    def cmd(self, line):
        self.s.sendall(line.encode() + b"\n")
        return self.recv().decode(errors="replace").strip()

    def take(self, word="CONTROL"):
        return self.cmd(word) == "OK"

    def release(self, word="CONTROL RELEASE"):
        r = self.cmd(word)
        return OK_TAKE if r == "OK" else REFUSED if r == "Not in Control" else r

    def can_write(self):
        u = Udp()
        reg = u.tx(1, REG)[2]
        par = struct.unpack("<f", struct.pack("<I", u.tx(3, PAR)[2]))[0]
        u.leave()
        r = [self.cmd(c) for c in (f"REG:W {REG} {reg} i", f"PAR:W {PAR} {par:.9g} f", "SYS:COM 99")]
        no = ["Not in Control" in x for x in r]
        return True if not any(no) else False if all(no) else r

    def leave(self, reset=False):
        end(self.s, reset)


class Usb(Cli):
    """USB console, through con.py. leave() changes nothing on the board."""
    name, number = "USB", 102

    def __init__(self):
        pass

    def cmd(self, line):
        r = subprocess.run([sys.executable, str(TOOLS / "scripts/con.py"), "-t", "1", line],
                           capture_output=True, text=True, timeout=30)
        # The console sends the typed line back first.
        return r.stdout.replace(line, "", 1).strip()

    def leave(self, reset=False):
        pass


class Pan:
    """Control panel on port 22030."""
    name, number = "panel", 103

    def __init__(self):
        import panel_test
        self.pt = panel_test
        self.p = panel_test.connect(SimpleNamespace(ip=IP, port=board_ports.PANEL))

    def take(self):
        # With the control, the focus is on "Release control": Enter would release it.
        self.p.read(0.4)
        return "Release control" in self.p.text() or self.pt.take(self.p)

    def release(self):
        self.p.read(0.4)
        if "Release control" not in self.p.text():
            return REFUSED
        self.pt.go(self.p, "Release control")
        self.p.key(b"\r")
        self.p.read(0.4)
        return OK_TAKE if "Take control" in self.p.text() else "no release"

    def leave(self, reset=False):
        self.p.close(reset=reset)


KINDS = [Tcp, Udp, Cli, Usb, Pan]


def owner():
    u = Udp()
    v = u.tx(6, 2)[2]
    u.leave()
    return v


def free_all():
    """Nobody has the control (also on an old firmware: there UDP has it)."""
    u = Udp()
    if u.tx(6, 2)[2]:
        u.release()
    u.leave()


def t_leave(n):
    for kind in (Tcp, Cli):
        for way in ("close", "reset"):
            good, seen = 0, set()
            for _ in range(n):
                a = kind()
                a.take()
                had = a.can_write() is True and owner() == kind.number
                a.leave(way == "reset")
                time.sleep(0.3)
                after = owner()
                b = kind()
                w = b.can_write()
                taken = b.take() and b.can_write() is True
                b.leave()
                time.sleep(0.2)
                seen.add(f"owner {NAMES.get(after, after)}, write of B {'accepted' if w is True else 'refused' if w is False else w}")
                good += had and after == 0 and w is False and taken
            check(good == n, f"{kind.name}, {way}: {good} of {n}; after A left: {'; '.join(sorted(seen))}")


def t_cable(seconds):
    import linkloss as ll
    j = ll.swd()
    j.read(ll.MDIOAR)
    bmcr = j.mdio(0) & ~(ll.BMCR_POWER_DOWN | 0x0200)
    say(f"{type(j).__name__} connected, UID {j.uid()}, PHY BMCR 0x{bmcr:04X}")
    if bmcr in (0, 0xFFFF & ~(ll.BMCR_POWER_DOWN | 0x0200)):
        raise SystemExit("the PHY register read is not valid")
    for kind in (Tcp, Cli):
        a = kind()
        a.take()
        had = a.can_write() is True and owner() == kind.number
        t0 = time.monotonic()
        try:
            j.mdio(0, bmcr | ll.BMCR_POWER_DOWN)
            time.sleep(seconds)
        finally:
            j.mdio(0, bmcr)
        while True:
            try:
                after = owner()
                break
            except OSError:
                if time.monotonic() - t0 > seconds + 60:
                    raise
        say(f"{kind.name}: UDP answers {time.monotonic() - t0:.1f} s after the loss; owner {NAMES.get(after, after)}")
        # The stack finds a lost client in about 20 s. Wait for the end of the old session.
        while owner() == kind.number and time.monotonic() - t0 < seconds + 60:
            time.sleep(0.5)
        free = time.monotonic() - t0
        after = owner()
        a.leave(True)
        b = kind()
        w = b.can_write()
        taken = b.take() and b.can_write() is True
        b.leave()
        check(had and after == 0 and w is False and taken,
              f"{kind.name}, link lost for {seconds:.0f} s: owner {NAMES.get(after, after)} at {free:.1f} s, write of B {w}")
        time.sleep(2)


def t_release(kinds):
    for kind in kinds:
        free_all()
        a = kind()
        first = a.can_write() if kind is not Pan else False
        took = a.take() and owner() == kind.number
        wrote = a.can_write() if kind is not Pan else True
        r = a.release()
        own = owner()
        last = a.can_write() if kind is not Pan else False
        second = a.release()
        again = a.take() and owner() == kind.number and (kind is Pan or a.can_write() is True)
        a.release()
        a.leave()
        check(first is False and took and wrote is True and r == OK_TAKE and own == 0 and last is False and
              second == REFUSED and again,
              f"T1 {kind.name}: before a take {first}, take {took}, write {wrote}, release {r}, owner {own}, "
              f"write {last}, second release {second}, take again {again}")
        time.sleep(0.3)

    # CR3: each interface can release the control of another one. The panel offers it only for its own control.
    for ka in kinds:
        for kb in kinds:
            if ka is kb or kb is Pan:
                continue
            a, b = ka(), kb()
            took = a.take() and owner() == ka.number
            r, own = b.release(), owner()
            w = a.can_write() if ka is not Pan else False
            a.leave()
            b.leave()
            check(took and r == OK_TAKE and own == 0 and w is False,
                  f"T2 {kb.name} releases the control of {ka.name}: reply {r}, owner {own}, write of {ka.name} {w}")
            time.sleep(0.3)

    for kind in (k for k in kinds if k in (Cli, Usb)):
        c = kind()
        for word in ("CONTROL", "CONTROL 1", "CONTROL TAKE"):
            free_all()
            check(c.take(word) and owner() == kind.number, f"{kind.name}: {word} takes the control")
        for word in ("CONTROL 0", "CONTROL RELEASE"):
            c.take()
            check(c.release(word) == OK_TAKE and owner() == 0, f"{kind.name}: {word} releases the control")
        c.take()
        for word in ("CONTROL 2", "CONTROL 10", "CONTROL REL", "CONTROL 0 1", "CONTROL release"):
            r = c.cmd(word)
            check(r == "Parameters Error" and owner() == kind.number, f"{kind.name}: {word}: {r!r}, no change")
        c.release()
        c.leave()


def t_race(seconds):
    stop, count, bad = time.time() + seconds, {}, []

    def loop(kind):
        x, n, late = kind(), 0, 0
        rnd = random.Random(kind.number)
        try:
            while time.time() < stop:
                if not x.take():
                    bad.append(f"{kind.name}: take refused")
                time.sleep(rnd.random() * 0.01)
                r = x.release()
                late += r == REFUSED                # the other one released it first
                if r not in (OK_TAKE, REFUSED):
                    bad.append(f"{kind.name}: release {r}")
                n += 1
        except OSError as e:
            bad.append(f"{kind.name}: {e}")
        x.leave()
        count[kind.name] = f"{n} takes, {late} already released"

    threads = [threading.Thread(target=loop, args=(k,)) for k in (Tcp, Cli)]
    [t.start() for t in threads]
    u, seen, tries = Udp(), {}, 0
    while any(t.is_alive() for t in threads):
        v = u.tx(6, 2)[2]
        seen[v] = seen.get(v, 0) + 1
        w = u.can_write()
        tries += 1
        if w is not False:
            bad.append(f"UDP write {w}")
    check(not bad, f"T3 {seconds:.0f} s: {count}; UDP: {tries} x 3 writes, all refused; {bad[:5]}")
    check(set(seen) <= {0, 1, 101}, f"T3 owners seen: { {NAMES.get(k, k): n for k, n in seen.items()} }")
    time.sleep(0.5)
    x = Tcp()
    check(owner() == 0 and x.can_write() is False and x.take() and owner() == 1 and x.can_write() is True
          and x.release() == OK_TAKE, "T3 after the loop: free, refused, then a take and a write work")
    x.leave()


def t_owner(n, kinds):
    rnd, live, want, good = random.Random(7), {}, 0, 0
    free_all()
    done = {}
    for i in range(n):
        kind = rnd.choice(kinds)
        x = live.get(kind)
        what = "come" if x is None else rnd.choice(("take", "take", "release", "leave", "reset"))
        if what == "come":
            live[kind] = kind()
        elif what == "take":
            if x.take():
                want = kind.number
        elif what == "release":
            r = x.release()
            if r == OK_TAKE:
                want = 0
        else:
            x.leave(what == "reset")
            del live[kind]
            if want == kind.number and kind in (Tcp, Cli, Pan):
                want = 0
        time.sleep(0.3)
        v = owner()
        done[what] = done.get(what, 0) + 1
        good += v == want
        if v != want:
            check(False, f"step {i}, {kind.name} {what}: owner {NAMES.get(v, v)}, expected {NAMES.get(want, want)}")
            want = v
    for x in live.values():
        x.leave()
    check(good == n, f"T13 {good} of {n} steps show the true owner; {done}")
    time.sleep(0.3)
    free_all()


def t_dshub():
    free_all()
    a = Tcp()
    ok = a.tx(5, 0, 1)[0] == OK_TAKE and a.can_write() is True and owner() == 1
    a.leave()
    time.sleep(0.3)
    b = Tcp()
    ok2 = b.can_write() is False and b.tx(5, 0, 1)[0] == OK_TAKE and b.can_write() is True
    b.leave()
    check(ok and ok2, f"T8 DSHub on TCP (value 1): take and write {ok}; after a new connection refused, then take {ok2}")
    time.sleep(0.3)
    u = Udp()
    ok = u.tx(5, 0, 2)[0] == OK_TAKE and u.can_write() is True and owner() == 2
    r = u.release()
    u.leave()
    check(ok and r == OK_TAKE, f"T8 DSHub on UDP (value 2): take and write {ok}; release {r}")


def t_old():
    c = Cli()
    c.take()
    before = owner()
    x = Tcp()
    r = x.release()
    say(f"T6 before: {NAMES[before]}; the TCP client sends type 5 with value 0: reply {r}; "
        f"owner now {NAMES[owner()]}; the TCP client can write: {x.can_write()}")
    x.leave()
    c.leave()


def t_usbtime(limit):
    u = Usb()
    took = u.take() and owner() == 102
    t0 = time.time()
    while owner() == 102 and time.time() - t0 < limit + 120:
        time.sleep(1)
    t = time.time() - t0
    check(took and owner() == 0 and abs(t - limit) < 10, f"CR10 USB: the control is free after {t:.0f} s with no character")


def t_on(way):
    x = Udp()

    def f(name):
        return struct.unpack("<f", struct.pack("<I", x.tx(1, register_index(name))[2]))[0]

    def r(name):
        return x.tx(1, register_index(name))[2]

    mean = []                                       # the output voltage before and after the loss

    def line():
        v = [f("V_PS_MEAS") for _ in range(20)]
        mean.append(sum(v) / 20)
        return (f"state {r('MACHINE_STATE')}, loop {r('PS_STATUS') & 1}, V {sum(v) / 20:.4f} (min {min(v):.4f}, "
                f"max {max(v):.4f}), warnings 0x{r('WARNINGS'):X}, owner {NAMES.get(owner())}")

    want_warning = way not in ("release", "other")
    before = line()
    w0, state = r("WARNINGS"), r("MACHINE_STATE")
    if w0 >> 18 & 1:
        raise SystemExit("warning 18 is already set: send the operator Reset first")
    if state != (3 if way == "race" else 4):
        raise SystemExit(f"the machine is in state {state}: wrong for this test")
    a = {"cli": Cli, "usb": Usb, "panel": Pan}.get(way, Tcp)()
    if way == "race":
        a.s.sendall(struct.pack("<HHI", 5, 0, 1) + struct.pack("<HHI", 0, 3, 0))
        a.s.shutdown(socket.SHUT_WR)
    else:
        took = a.take() and owner() == a.number
        if way == "release":
            took = took and a.release() == OK_TAKE
        elif way == "other":
            took = took and x.release() == OK_TAKE
        elif way == "usb":
            say("USB: wait for the time limit (15 minutes)")
            t0 = time.time()
            while owner() == 102 and time.time() - t0 < 1000:
                time.sleep(1)
            say(f"USB: free after {time.time() - t0:.0f} s")
    a.leave(way == "reset")
    time.sleep(2.0 if way == "race" else 0.5)       # after "race" the output must first rise
    after, w1 = line(), r("WARNINGS")
    say("before: " + before)
    say("after:  " + after)
    check((way == "race" or took) and r("MACHINE_STATE") == 4 and owner() == 0 and
          w1 == (w0 | 1 << 18 if want_warning else w0),
          f"T7 {way}: stays ON, the control is free, warning 18 {'set' if want_warning else 'not set'}")
    goal = f("V_PS_SETPOINT") if way == "race" else mean[0]
    check(abs(mean[1] - goal) < 0.02, f"T7 {way}: the output voltage stays at {goal:.3f} V (change {mean[1] - goal:+.4f} V)")
    x.leave()


def t_on_all(ways):
    """T7 for each way, from OFF to OFF. The commands go over UDP, so that the TCP ports are free for the test."""
    x = Udp()

    def command(n, pause=0.3):
        x.take()
        status = x.tx(0, n)[0]
        time.sleep(pause)
        return status

    state = lambda: x.tx(1, register_index("MACHINE_STATE"))[2]
    if state() != 0 or x.tx(1, register_index("INTERLOCKS"))[2]:
        raise SystemExit("the machine must be in OFF with no interlock")
    try:
        for way in ways:
            command(5)                              # the operator Reset clears warning 18 of the last way
            command(2)
            if way != "race":
                command(3, 2.0)
            x.release()
            say(f"--- {way}: state {state()}")
            t_on(way)
            command(1)
    finally:
        command(1)
        command(5)
        x.release()
        check(state() == 0, "the machine is in OFF at the end")


def main():
    global log_file
    args = [a for a in sys.argv[1:] if a != "--no-usb"]
    kinds = [k for k in KINDS if k is not Usb] if "--no-usb" in sys.argv else KINDS
    tests = {
        "leave": lambda: t_leave(int(args[1]) if args[1:] else 3),
        "cable": lambda: t_cable(float(args[1]) if args[1:] else 90.0),
        "release": lambda: t_release(kinds),
        "race": lambda: t_race(float(args[1]) if args[1:] else 600.0),
        "owner": lambda: t_owner(int(args[1]) if args[1:] else 200, kinds),
        "dshub": t_dshub,
        "old": t_old,
        "usbtime": lambda: t_usbtime(float(args[1]) if args[1:] else 900.0),
        "on": lambda: t_on(args[1]),
        "onall": lambda: t_on_all(args[1:] or ["close", "reset", "cli", "panel", "release", "other", "race"]),
    }
    if not args or args[0] not in tests or (args[0] == "on" and len(args) < 2):
        sys.exit(__doc__)
    Path("logs").mkdir(exist_ok=True)
    name = "_".join(re.sub(r"\W", "", a) for a in args)
    log_file = open(f"logs/control_{name}_{time.strftime('%Y%m%d_%H%M%S')}.log", "w")
    say(f"control_test.py {' '.join(sys.argv[1:])}, board {IP}")
    tests[args[0]]()
    say(f"{fails} checks failed")
    sys.exit(fails != 0)


if __name__ == "__main__":
    main()
