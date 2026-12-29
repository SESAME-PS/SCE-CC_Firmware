#!/usr/bin/env python3
"""panel_test.py : tests of the control panel on TCP port 22030 (spec tcp_control_panel).

    panel_test.py show                 print the first screen (read-only: it takes no control)
    panel_test.py keys                 T1: the focus moves with each key form of telnet, PuTTY and nc
    panel_test.py lost [N]             T6: N sessions (default 50) that close, reset or are replaced
    panel_test.py stall                T7: a client that does not read; the session must end by itself
    panel_test.py fuzz SECONDS [SEED]  T4: random bytes, damaged sequences and telnet options
    panel_test.py states [--on] [--only STATE]  T2: each control in each state, against the system commands (needs --control)
    panel_test.py entry [1|2|3]        T3: the setpoint field, all or one third (needs --control; it writes the setpoint, only in OFF, and puts it back)
    panel_test.py sets [--save SET]    T10: Load in each state against system command 8, No and Esc (needs --control; --save: see below)
    panel_test.py wave [--only STATE]  T11: the waveform page in each state (needs --control; it puts the registers back)
    panel_test.py limits [--only STATE]  T12: the limits page in each state (needs --control; it puts the parameters back)
    panel_test.py values [N]           T5: N pictures (default 20) against the registers and parameters

Options: --ip IP (default DS_BOARD_IP or 10.1.22.208), --port N (default 22030), --control,
         --ds-port N (datastream TCP, default 22009)
--control: lost and fuzz also take the control. CAUTION: in a build with the state controls, random
keys can then switch the output on. Use it only when nothing is connected to the outputs.
--control with values: also takes the control on the datastream, changes the setpoint register and the
waveform registers, sets the soft interlock and does the operator Reset (it clears ALL interlocks and
warnings). It works only in OFF or INTERLOCK, and it puts the registers back.
states changes the machine state, sets the soft interlock and does the operator Reset. It ends in OFF.
sets, wave and limits also change the machine state (ON only with --on) and end in OFF. sets loads the ACTIVE
set in OFF and in INTERLOCK: the live parameters and the setpoint become the stored ones.
--save SET (1 to 8): sets also saves into this EMPTY set. It WRITES THE FLASH, and the set stays stored.
fuzz --control does not open the pages of the sets, the waveform and the limits. --pages opens them: random keys
then load and SAVE sets and change limits. Use --pages only with the PC harness.
--on: states also switches the output ON. Use it ONLY when nothing is connected to the outputs.

Without --control, no test changes a value of the board. Run it from the spec folder and
keep the output in logs/. It needs no other module. Exit code 1 when a check fails."""
import argparse
import math
import os
import random
import re
import socket
import struct
import sys
import time
from pathlib import Path
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402

LINE = dict(zip("lkmjqx", "┌┐└┘─│"))
OWNER_INDEX = 2          # system register CONTROL_INTERFACE (after the two packet counters)
bad = 0


def check(ok, text):
    global bad
    bad += not ok
    print(("PASS  " if ok else "FAIL  ") + text, flush=True)
    return ok


class Panel:
    """One connection, with a small terminal: telnet options, cursor positions, clear, line set, colours."""

    def __init__(self, ip, port, rcvbuf=0):
        self.s = socket.socket()
        if rcvbuf:
            self.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, rcvbuf)
        self.s.settimeout(3)
        self.s.connect((ip, port))
        self.grid = [[" "] * 80 for _ in range(24)]
        self.look = [[""] * 80 for _ in range(24)]
        self.r = self.c = 0
        self.saved = (0, 0)
        self.attr, self.line, self.rest = "", False, b""
        self.raw = b""
        self.closed = False
        self.unknown = []

    def send(self, data):
        self.s.sendall(data)

    def feed(self, data):
        data = self.rest + data
        self.rest, i = b"", 0
        while i < len(data):
            m = re.compile(rb"\xff[\xfb-\xfe].|\x1b\[(\?)?([0-9;]*)([A-Za-z])|\x1b\(([0B])|\r|\n|[\x20-\x7e]|\xe2\x94[\x80-\xbf]", re.S).match(data, i)
            if not m:
                if len(data) - i < 16 and data[i] in (0x1B, 0xFF, 0xE2):
                    self.rest = data[i:]
                    return
                self.unknown.append(data[i])
                i += 1
                continue
            t, i = m.group(0), m.end()
            if m.group(4):
                self.line = m.group(4) == b"0"
            elif m.group(3):
                arg, end = m.group(2).decode(), m.group(3).decode()
                if end == "H":
                    self.r, self.c = [int(x) - 1 for x in arg.split(";")] if arg else (0, 0)
                elif end == "J":
                    self.grid = [[" "] * 80 for _ in range(24)]
                elif m.group(1) and arg == "1049":      # the second page: keep the cursor of the first one
                    if end == "h":
                        self.saved = (self.r, self.c)
                    else:
                        self.r, self.c = self.saved
                elif end == "m":
                    self.attr = arg
            elif t == b"\r":
                self.c = 0
            elif t == b"\n":
                self.r = min(23, self.r + 1)
            elif len(t) == 1 or t[0] == 0xE2:
                if self.r < 24 and self.c < 80:
                    ch = t.decode()
                    self.grid[self.r][self.c] = LINE.get(ch, "?") if self.line else ch
                    self.look[self.r][self.c] = self.attr
                else:
                    self.unknown.append(("outside", self.r, self.c))
                self.c += 1

    def read(self, seconds=0.4, until=None):
        """Read for `seconds`, or until the text `until` is on the screen. Returns True when it is there."""
        end = time.time() + seconds
        while time.time() < end and not self.closed:
            self.s.settimeout(max(0.01, end - time.time()))
            try:
                d = self.s.recv(65536)
            except socket.timeout:
                break
            except OSError:
                self.closed = True
                break
            if not d:
                self.closed = True
                break
            self.raw += d
            self.feed(d)
            if until and until in self.text():
                return True
        return bool(until) and until in self.text()

    def text(self):
        return "\n".join("".join(r) for r in self.grid)

    def focus(self):
        """The control with the focus: the text in >[ ]< or >( )<."""
        if re.search(r"Setpoint>[\[(].*?[\])]<", self.text()):
            return "Setpoint"
        m = re.findall(r">[\[(] (.+?) [\])]<", self.text())
        return m[0] if len(m) == 1 else m

    def key(self, data, wait=0.35):
        self.send(data)
        self.read(wait)
        return self.focus()

    def close(self, reset=False):
        if reset:
            self.s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        self.s.close()


def connect(a, **kw):
    """Connect, and wait for the last line of the first picture (it can come in some packets).
    Try again for some seconds: the server serves one client."""
    for _ in range(8):
        try:
            p = Panel(a.ip, a.port, **kw)
            if p.read(1.5, until="Q leave"):
                return p
            p.close()
        except OSError:
            time.sleep(0.5)
    raise SystemExit("FAIL  no panel on %s:%d" % (a.ip, a.port))


def t_show(a):
    p = connect(a)
    p.read(0.6)
    print(p.text())
    print("focus:", p.focus())
    p.send(b"q")
    p.read(1.5)
    check(p.closed and not p.unknown, "Q ends the session; no unknown bytes %s" % p.unknown[:5])


def t_keys(a):
    U, D, R, L = b"\x1b[A", b"\x1b[B", b"\x1b[C", b"\x1b[D"
    p = connect(a)
    check(p.raw.startswith(b"\xff\xfb\x01\xff\xfb\x03\xff\xfd\x1f"), "the first bytes ask telnet for the key mode")
    start = "Take control"
    check(p.focus() == start, "the session starts on %r" % p.focus())
    for name, data, want in [
            ("Up", U, "Reset"), ("Left", L, "ON"), ("Left", L, "STANDBY"), ("Left", L, "OFF"), ("Left at the end", L, "OFF"),
            ("Right", R, "STANDBY"), ("Down", D, "Setpoint"), ("Right", R, start), ("Tab", b"\t", "OFF"),
            ("Shift-Tab", b"\x1b[Z", start), ("Up as ESC O A", b"\x1bOA", "Reset"), ("Down as ESC O B", b"\x1bOB", start),
            ("two keys in one packet", U + L, "ON"), ("Ctrl-Right (not used)", b"\x1b[1;5C", "ON"),
            ("F5 (not used)", b"\x1b[15~", "ON"), ("Alt-x (not used)", b"\x1bx", "ON"),
            ("damaged sequence", b"\x1b[1\x01", "ON"), ("bytes above 127", b"\xc3\xa9\x80", "ON"),
            ("telnet answers", b"\xff\xfd\x01\xff\xfd\x03\xff\xfb\x1f", "ON"),
            ("window size 80 x 24", b"\xff\xfa\x1f\x00\x50\x00\x18\xff\xf0", "ON"),
            ("Right after it", R, "Reset")]:
        got = p.key(data)
        check(got == want, "%-24s -> %s%s" % (name, got, "" if got == want else ", expected " + want))
    for part in (b"\x1b", b"[", b"C"):
        p.send(part)
        time.sleep(0.03)
    check(p.key(b"") == "Soft interlock", "Right in three packets   -> %s" % p.focus())
    # an unknown telnet option gets one answer, and the answer to it gets none
    p.raw = b""
    p.send(b"\xff\xfb\x18\xff\xfd\x22\xff\xfe\x18\xff\xfc\x22")
    p.read(0.5)
    check(p.raw.count(b"\xff\xfe\x18") == 1 and p.raw.count(b"\xff\xfc\x22") == 1 and p.raw.count(b"\xff") == 2,
          "unknown telnet options are refused one time")
    for name, data in (("CR LF", b"\r\n"), ("CR NUL", b"\r\0"), ("LF", b"\n"), ("CR", b"\r")):
        p.key(b"\x1b[B\x1b[D")                  # to Setpoint: Enter only gives a message
        p.send(data)
        p.read(0.4)
        check("not available" in p.text() or "refused" in p.text(), "Enter as %s acts" % name)
    if a.control:
        p.key(b"\x1b[C")                        # from Setpoint to Take control
        for name, data in (("CR LF", b"\r\n"), ("CR NUL", b"\r\0")):
            on = take(p)
            p.send(data)
            p.read(0.5)
            check(on and "is released" in p.text() and p.focus() == "Take control", "%s is one Enter, not two" % name)
    p.key(b"\xff\xfa\x1f\x00\x46\x00\x14\xff\xf0", 0.6)
    check("70 x 20" in p.text() and "CONTROLS" not in p.text(), "a window of 70 x 20 shows a message in place of the controls")
    p.key(b"\xff\xfa\x1f\x00\x78\x00\x28\xff\xf0", 0.6)
    check("CONTROLS" in p.text(), "a window of 120 x 40 shows the panel again")
    p.raw = b""
    p.send(b"q")
    p.read(2)
    check(p.closed and b"\x1b[?25h" in p.raw and b"\x1b[?1049l" in p.raw and b"the session ended" in p.raw,
          "Q gives the terminal back and ends the session")
    check(not p.unknown, "no unknown output bytes %s" % p.unknown[:5])


def take(p):
    """Take the control: the focus starts there. Another owner needs the dialog."""
    p.send(b"\r")
    p.read(0.5)
    if "Take the control?" in p.text():
        p.send(b"\x1b[C\r")
        p.read(0.5)
    return "Release control" in p.text()


def t_lost(a):
    ways, t0, worst = ("close", "reset", "replace"), time.time(), 0
    p, ok, clean = None, 0, 0
    for i in range(a.count):
        t = time.time()
        q = connect(a)
        worst = max(worst, time.time() - t)
        ok += q.focus() == "Take control"         # a new session never has the control
        clean += (not a.control) or take(q)
        if p:
            p.read(1.0)
            p.close()
            p = None
        way = ways[i % 3]
        if way == "replace":
            p = q                                 # stay open: the next one replaces it
        else:
            q.close(reset=way == "reset")
    if p:
        p.close()
    check(ok == a.count, "%d of %d connections work and start as view only" % (ok, a.count))
    if a.control:
        check(clean == a.count, "%d of %d sessions took the control" % (clean, a.count))
    print("longest connection time %.1f s, total %.0f s" % (worst, time.time() - t0))


def t_stall(a):
    """Read nothing. The panel must end the session; then the next one works."""
    p = connect(a, rcvbuf=2048)
    p.send(b"\xff\xfa\x1f\x00\x50\x00\x18\xff\xf0" * 20)      # each window size gives a full picture
    t0 = time.time()
    while time.time() - t0 < 60:
        time.sleep(1)
        try:
            p.send(b"\xff\xfa\x1f\x00\x50\x00\x18\xff\xf0")
        except OSError:
            break
    took = time.time() - t0
    check(took < 60, "the panel ended the session after %.0f s with no reads" % took)
    p.close()
    q = connect(a)
    check(q.focus() == "Take control", "the next session works")
    q.close()


def field(p):
    """The text of the open setpoint field, or None."""
    row = "".join(p.grid[18])
    return row[13:21].replace("_", "").strip() if row[11:13] == " [" and row[21] == "]" and re.search(r"V   (step|typed)", row) else None


def open_entry(p):
    """(line, text) of the open number field on any page, or None."""
    for r in range(5, 19):
        m = re.search(r"\[([^\]]*)\]\s+\S+\s+(?:step \d|typed value)", "".join(p.grid[r]))
        if m:
            return r, m.group(1).replace("_", "").strip()
    return None


class PageCheck:
    """T4 with the pages: after each Enter, all parameters, the waveform registers and the stored sets
    can have only the change that the screen showed before this Enter."""
    KINDS = {"Yes, change": "limit", "Yes, load": "load", "Yes, save": "save", "Yes, start": "wave", "Stop the waveform": "wave"}

    def __init__(self, b):
        self.b, self.count = b, {}
        self.last = self.read()

    def read(self):
        b = self.b
        return {"par": [b.ask(3, i) for i in range(max(b.par.values()) + 1)], "wave": [b.u(n) for n in WAVE],
                "sets": [b.u("PARAMS_SETS_VALID")], "active": [b.u("PARAMS_SET_ACTIVE"), b.u("PARAMS_SET")]}

    def check(self, p, before, own, setpoint_changed):
        """`before` = (focus, open field, a shape is open) before the Enter, or None. Returns True if the setpoint could change."""
        new, old = self.read(), self.last
        self.last = new
        changed = {k for k in new if new[k] != old[k]} | ({"setpoint"} if setpoint_changed else set())
        kind = "none"
        if before:
            focus, entry, shape = before
            kind = self.KINDS.get(focus if isinstance(focus, str) else "", "entry" if entry else "shape" if shape else "none")
        allowed = {"limit": {"par"}, "load": {"par", "active", "setpoint"}, "save": {"sets", "active"}, "wave": {"wave"},
                   "entry": {"wave", "setpoint"}, "shape": {"wave"}, "none": set()}[kind]
        ok = changed <= allowed and (own or not changed)
        words_changed = sum(x != y for x, y in zip(new["par"], old["par"]))
        ok = ok and (kind != "limit" or words_changed <= 1) and (kind != "entry" or sum(x != y for x, y in zip(new["wave"], old["wave"])) <= 1)
        f = lambda n: struct.unpack("<f", struct.pack("<I", new["par"][self.b.par[n]]))[0]
        v = [f(n) for n in LIMITS]
        ok = ok and all(x > 0 for x in v) and v[3] <= v[2] < v[4] <= v[5] and v[6] <= v[7]      # always a good set of limits
        w = [struct.unpack("<f", struct.pack("<I", x))[0] for x in new["wave"]]
        ok = ok and (kind == "load" or "wave" not in changed or (w[2] - w[1] > -2e-4 and w[2] + w[1] < v[1] + 2e-4))
        if changed:
            self.count[kind] = self.count.get(kind, 0) + 1
        if not ok:
            print("FAIL  Enter on %s (control: %s) changed %s; limits %s, waveform %s" % (before, own, sorted(changed), v, w))
        return ok, "setpoint" in allowed


def page_step(p, rnd):
    """T4 with the pages: keys that often lead to an action, before the next Enter."""
    row = lambda: rnd.choice((b"\x1b[A", b"\x1b[B")) * rnd.randint(1, 8)
    if p.focus() == "No":
        p.send(rnd.choice((b"\x1b[C", b"\x1b[C", b"\t", b"", b"\x1b[C\x1b[D")))
    elif "Up/Down change   Enter write" in p.text():
        p.send(row())
    elif open_entry(p):
        old = float(open_entry(p)[1] or 0) if re.fullmatch(r"[\d.]+", open_entry(p)[1]) else 1.0
        near = old * rnd.uniform(0.9, 1.1)
        p.send(rnd.choice((row(), b"\x1b[D" + row(), b"\x7f" * 8 + b"%.1f" % near, b"\x7f" * 8 + b"%.2f" % near, b"\x7f" * 8 + b"%.2f" % rnd.uniform(0, 8), b"x", b"\x1b")))
    elif "CONTROLS" in p.text() and "Release control" not in p.text():
        go(p, "Take control")                      # released by random keys: without the control nothing can change
    elif "CONTROLS" in p.text():
        p.send(rnd.choice((b"p", b"w", b"l", b"L")) + row() + rnd.choice((b"", b"\x1b[C")))
    else:
        p.send(rnd.choice((b"\x1b", row(), row(), row() + b"\x1b[C", b"p", b"w", b"l")))
    p.read(0.15)


def fuzz_control(a, p, rnd, pieces, skip):
    """T4: random bytes with the control. The screen shows the focus before each Enter, and the datastream gives the
    machine state after it: a state change is permitted only for the selected control, and for ON only from "Yes, ON"."""
    b = Board(a)
    result = {"OFF": 0, "STANDBY": 3, "Yes, ON": 4, "Soft interlock": 20}
    state = b.u("MACHINE_STATE")
    setpoint, limit = b.f("V_PS_SETPOINT"), b.pf("V_PS_SETPOINT_MAX")
    n = enters = bad = dialogs = writes = 0
    pages = PageCheck(b) if a.pages else None
    changes = {}
    end = time.time() + a.count
    while time.time() < end and not p.closed:
        guided = a.pages and rnd.random() < 0.75
        if guided:
            page_step(p, rnd)
        for _ in range(0 if guided else rnd.randint(1, 5)):
            d = rnd.choice(pieces) if rnd.random() < 0.6 else bytes(x for x in rnd.randbytes(rnd.randint(1, 40)) if x not in skip)
            p.send(d)
            n += len(d)
            p.read(rnd.choice((0.005, 0.02)))
        p.read(0.6 if field(p) is not None else 0)
        opened = field(p)
        if not guided and (opened is not None or rnd.random() < 0.6):     # more often a control that has an effect
            p.read(0.6)
            opened = field(p)
            aim = {0: "STANDBY", 3: "ON", 4: rnd.choice(("OFF", "STANDBY")), 20: "Reset"}[state]
            if "Release control" not in p.text() and "Take control" in p.text():
                aim = "Take control"
            if p.focus() == "No":
                p.send(rnd.choice((b"\t", b"\x1b[C", b"")))
            if a.entry and rnd.random() < 0.4:
                aim = "Setpoint"
            if opened is not None:                 # some entries that can be good
                p.send(rnd.choice((b"\x1b[A", b"\x1b", b"\x7f" * 8 + b"%.2f" % rnd.uniform(0, 7), b"\x7f" * 8 + b"1.5\x1b[A")))
            for _ in range(8 if opened is None and (not a.pages or "CONTROLS" in p.text()) else 0):
                if p.focus() in ("No", "Yes, ON", aim):
                    break
                p.key(b"\t", 0.3)
        p.read(0.05 if guided else 0.6)            # an open sequence ends, and the screen is current
        # the pages do not show the control: ask for the owner (103 = the panel)
        focus, own, now = p.focus(), b.ask(6, OWNER_INDEX) == 103 if a.pages else "Release control" in p.text(), b.u("MACHINE_STATE")
        if now != state:
            bad += 1
            print("FAIL  no Enter, but the state changed %d -> %d (focus %s)" % (state, now, focus))
        state = now
        text, was = field(p), b.f("V_PS_SETPOINT")
        if was != setpoint:
            bad += 1
            print("FAIL  no Enter, but the setpoint changed %g -> %g" % (setpoint, was))
        if pages:
            bad += not pages.check(p, None, own, False)[0]
            before = (focus, open_entry(p), "Up/Down change   Enter write" in p.text())
        setpoint = was
        if focus == "Setpoint" and not a.entry:
            continue                               # never open the field: the setpoint must stay
        p.send(rnd.choice((b"\r", b"\r\n", b"\r\0")))
        enters += 1
        p.read(0.2 if guided else 0.4)
        dialogs += "Switch the output ON?" in p.text()
        now, new = b.u("MACHINE_STATE"), b.f("V_PS_SETPOINT")
        if pages:
            p.read(0.3 if focus in ("Yes, load", "Yes, save") else 0)      # a Load needs some time
            new = b.f("V_PS_SETPOINT")
            limit = max(limit, b.pf("V_PS_SETPOINT_MAX"))
            good, _ = pages.check(p, before, own, new != setpoint)
            bad += not good
            if focus == "Yes, load":
                setpoint = new
        if new != setpoint:
            writes += 1
            if text is None or not own or not re.fullmatch(r"\d*\.?\d*", text) or abs(float(text) - new) > 1e-6 or not 0 <= new <= limit:
                bad += 1
                print("FAIL  Enter with the field %r (control: %s): setpoint %g -> %g" % (text, own, setpoint, new))
            setpoint = new
        if now != state:
            want = 0 if (focus == "Reset" and state == 20) else result.get(focus if isinstance(focus, str) else None)
            if now != want or not own:
                bad += 1
                print("FAIL  Enter on %s (control: %s): state %d -> %d" % (focus, own, state, now))
            changes[(focus, state, now)] = changes.get((focus, state, now), 0) + 1
        state = now
    print("%d bytes, %d times Enter, %d ON dialogs, %d setpoint writes, state changes: %s" % (n, enters, dialogs, writes, ", ".join("%s %d->%d: %d" % (*k, v) for k, v in changes.items())))
    if pages:
        print("changes on the pages: %s" % pages.count)
        check(len(pages.count) > 0, "the random keys changed something on the pages")
    check(not p.closed, "no session ended")
    check(bad == 0, "each state change has its complete key sequence (%d wrong)" % bad)
    check(writes > 0 or not a.entry or a.pages, "the random keys wrote the setpoint")
    check(len(changes) > 0 or a.pages, "the random keys changed the state (else this test shows nothing)")
    check(not p.unknown, "no unknown output bytes %s" % p.unknown[:5])
    p.close()


def t_fuzz(a):
    rnd = random.Random(a.seed)
    print("seed", a.seed)
    pieces = [b"\x1b", b"\x1b[", b"\x1bO", b"\x1b[1;5", b"\xff", b"\xff\xfa", b"\xff\xfa\x1f\x00", b"\xff\xf0", b"\xff\xfd",
              b"\xff\xfb\x55", b"\x1b[A", b"\x1b[C", b"\t", b"\xff\xff", b"\x1b[" + b"9" * 40, b"\xff\xfa" + b"x" * 90]
    # Q and q end the session, so they are left out. Enter comes only as its own piece (and only with --control).
    skip = set(b"qQ\r\n" + (b"" if a.pages or not a.control else b"pPwWlL"))
    p = connect(a)
    if a.control:
        take(p)
        return fuzz_control(a, p, rnd, pieces, skip)
    n = sessions = 0
    end = time.time() + a.count
    while time.time() < end:
        if rnd.random() < 0.6:
            d = rnd.choice(pieces)
        else:
            d = bytes(b for b in rnd.randbytes(rnd.randint(1, 40)) if b not in skip)
        try:
            p.send(d)
            n += len(d)
            p.read(rnd.choice((0.005, 0.02, 0.12)))
        except OSError:
            p.closed = True
        if p.closed:
            sessions += 1
            p = connect(a)
    print("%d bytes sent, %d sessions ended" % (n, sessions))
    check(sessions == 0, "no session ended")
    p.send(b"\xff\xf0")
    time.sleep(0.7)                               # an open sequence ends by itself
    p.key(b"\x1b", 0.4)
    p.key(b"\xff\xfa\x1f\x00\x50\x00\x18\xff\xf0", 0.6)
    before = p.focus()
    after = p.key(b"\t", 0.4)
    check(before != after and bool(after), "the keys work after the random bytes (%s -> %s)" % (before, after))
    check(not p.unknown, "no unknown output bytes %s" % p.unknown[:5])
    p.close()



ROOT = Path(__file__).resolve().parents[2]


def words(kind):
    """{name: index} of the register or parameter header; an array gives the index of its first word."""
    text = (ROOT / ("CM4/application/header/ds_sce2_cc_%s.h" % kind)).read_text()
    text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text[text.index("typedef struct"):], flags=re.S)
    res, n = {}, 0
    for ctype, name, size in re.findall(r"(\w+)\s+(\w+)(?:\[(\d+)\])?;", text[:text.index("}")]):
        assert ctype in ("float", "uint32_t", "int32_t"), ctype
        res[name] = n
        n += int(size or 1)
    return res


def bit_names(which):
    """{bit: name} of the table in interlock_text.c, with the bits of apptypes.h."""
    source = (ROOT / "CM4/application/source/interlock_text.c").read_text()
    body = source[source.index("m_%s_names[]" % which):]
    bits = dict(re.findall(r"#define\s+(\w+_BIT)\s+\(uint32_t\)\(1 << (\d+)\)", (ROOT / "Common/header/apptypes.h").read_text()))
    return {int(bits[m]): n for m, n in re.findall(r'\{\s*(\w+),\s*"([^"]+)"\s*\}', body[:body.index("};")])}


class Board:
    """Registers and parameters over the datastream TCP port, by name."""

    def __init__(self, a):
        self.s = socket.create_connection((a.ip, a.ds_port), 3)
        self.reg, self.par = words("registers"), words("parameters")
        self.check_map()

    def check_map(self):
        """A firmware with a different number of registers has other numbers: a write goes to a wrong register."""
        end = max(self.reg.values())                # the last register has one word
        for address, good in ((end, True), (end + 1, False)):
            self.s.sendall(struct.pack("<HHI", 1, address, 0))
            if (struct.unpack("<hHI", self.s.recv(8))[0] > 0) != good:
                raise SystemExit("FAIL  the register map of the board does not agree with the headers of this checkout")

    def ask(self, kind, address, value=0):
        self.s.sendall(struct.pack("<HHI", kind, address, value))
        d = b""
        while len(d) < 8:
            part = self.s.recv(8 - len(d))
            if not part:
                raise SystemExit("FAIL  the datastream port closed the connection")
            d += part
        status, _, v = struct.unpack("<hHI", d)
        if status < (0 if kind == 0 else 1):        # a system command gives 0 for OK, a register request 1
            raise SystemExit("FAIL  datastream request %d, address %d: status %d" % (kind, address, status))
        return v

    def u(self, name):
        return self.ask(1, self.reg[name])

    def f(self, name):
        return struct.unpack("<f", struct.pack("<I", self.u(name)))[0]

    def pf(self, name):
        return struct.unpack("<f", struct.pack("<I", self.ask(3, self.par[name])))[0]

    def write(self, name, value):
        self.ask(2, self.reg[name], struct.unpack("<I", struct.pack("<f", value))[0] if isinstance(value, float) else value)


def t_values(a):
    p, b = connect(a), Board(a)
    state = {0: "OFF", 3: "STANDBY", 4: "ON", 20: "INTERLOCK"}
    owner = {0: "nobody", 1: "TCP datastream", 2: "UDP datastream", 101: "TCP console", 102: "USB console", 103: "this panel"}
    live = {"Setpoint": ("V_PS_SETPOINT", 2, 3), "Output voltage": ("V_PS_MEAS", 3, 3), "Output current": ("I_PS_MEAS", 4, 3),
            "DC link": ("V_DC_LINK", 5, 2), "Board temp.": ("ANA_TEMPERATURE", 6, 1)}
    names = {"INTERLOCKS": bit_names("interlock"), "WARNINGS": bit_names("warning")}

    def cell(r, c1, c2):
        return "".join(p.grid[r][c1:c2]).strip()

    # 1. The measured values: each one must be in the range of the register reads around its picture.
    wrong, worst, seen, found = {k: 0 for k in live}, {k: 0.0 for k in live}, {}, {k: [] for k in live}
    old = []
    for _ in range(a.count):
        now = []
        for _ in range(4):
            now.append({k: b.f(v[0]) for k, v in live.items()})
            p.read(0.07)
        for k, (_, r, digits) in live.items():
            shown = cell(r, 57, 64)
            seen[k] = shown
            reads = [x[k] for x in old + now]
            if any(math.isnan(x) for x in reads) or shown == "---":
                wrong[k] += not (shown == "---" and any(math.isnan(x) for x in reads))
                continue
            low, high = min(reads), max(reads)
            found[k].append((max(low - float(shown), float(shown) - high, 0), high - low))
        old = now
    for k, (_, _, digits) in live.items():
        if found[k]:
            # rounding, and the noise between the reads: a picture can show a peak that no read found
            noise = sorted(x[1] for x in found[k])[len(found[k]) // 2]
            worst[k] = max(x[0] for x in found[k])
            wrong[k] += sum(x[0] > 0.51 * 10 ** -digits + 2 * noise for x in found[k])
    for k in live:
        check(wrong[k] == 0, "%-15s %8s agrees with %s in %d of %d pictures (largest difference %.4f)"
              % (k, seen[k], live[k][0], a.count - wrong[k], a.count, worst[k]))

    # 2. The values that change only at an event.
    def words_agree(title):
        p.read(0.6)
        want_state, want_owner = state.get(b.u("MACHINE_STATE"), "?"), owner.get(b.ask(6, OWNER_INDEX), "other interface")
        check(cell(2, 15, 39) == want_state, "%s: Machine %s" % (title, cell(2, 15, 39)))
        runs = b.u("PS_STATUS") & 1 != 0
        check(cell(3, 16, 39).lower().startswith("on" if runs else "off"), "%s: Output %s" % (title, cell(3, 16, 39)))
        check(cell(4, 16, 39) == want_owner, "%s: In control %s" % (title, cell(4, 16, 39)))
        for reg, c in (("INTERLOCKS", 2), ("WARNINGS", 42)):
            v = b.u(reg)
            want = [n for i, n in names[reg].items() if v >> i & 1]
            lines = [cell(r, c, c + 36) for r in range(9, 13)]
            lines = [x for x in lines if x]
            got = [re.sub(r"^(1st|2nd) |\s\s+.*$| no time$| \d\d:\d\d:\d\d$", "", x).strip() for x in lines if not x.startswith("+")]
            more = [int(x.split()[1]) for x in lines if x.startswith("+")]
            ok = (got == ["none"]) if v == 0 else (set(got) <= set(want) and len(got) + sum(more) == bin(v).count("1"))
            check(ok, "%s: %s 0x%08X: %s" % (title, reg, v, lines))
            if reg == "INTERLOCKS" and v:
                first = b.u("FIRST_INTERLOCK")
                t = b.u("FIRST_INTERLOCK_TIME")
                want1 = "1st " + "".join(n for i, n in names[reg].items() if first >> i & 1)
                at = time.strftime("%H:%M:%S", time.gmtime(t)) if t else "no time"
                check(lines[0].startswith(want1) and lines[0].endswith(at), "%s: the first interlock and its time: %s" % (title, lines[0]))
        # the page with all names
        p.key(b"i", 0.6)
        for reg, c, word in (("INTERLOCKS", 2, "ACTIVE"), ("WARNINGS", 42, "LATCHED")):
            v = b.u(reg)
            rows = {cell(r, c + 9, c + 36): cell(r, c, c + 9) for r in range(3, 20) if cell(r, c, c + 36)}
            ok = all((rows.get(n) == word) == bool(v >> i & 1) for i, n in names[reg].items()) and len(rows) == len(names[reg])
            check(ok, "%s: the page with all names shows %d %s, %s: %s"
                  % (title, len(rows), reg.lower(), word, [n for n, s in rows.items() if s == word]))
        if title == "now":
            print(p.text())
        p.key(b"\x1b", 0.6)
        check("CONTROLS" in p.text(), "%s: Esc goes back to the main screen" % title)

    words_agree("now")
    v, i, t = b.pf("V_PS_INTERLOCK_VAL"), b.pf("I_PS_INTERLOCK_VAL"), b.pf("ANA_TEMP_INTERLOCK_VAL")
    mask = b.ask(3, b.par["INTERLOCKS_MASK"])
    want = ["max  %.3f" % v, "trip %.3f" % v if mask & 4 else "trip off", "trip %.3f" % i if mask & 2 else "trip off",
            "%s..%s" % tuple("%.2f" % x if x > 0 and mask >> k & 1 else "off"
                             for x, k in ((b.pf("DC_LINK_LOW_INTERLOCK_VAL"), 20), (b.pf("DC_LINK_HIGH_INTERLOCK_VAL"), 21))),
            "trip %.1f" % t if t > 0 and mask >> 22 & 1 else "trip off"]
    got = [cell(r, 67, 79) for r in range(2, 7)]
    check(got == want, "the limits agree with the parameters: %s" % got)

    # 3. The time from a change to the screen, read-only: a new second in RTC_TIME, then on the clock line.
    if b.u("RTC_TIME"):
        times = []
        for _ in range(10):
            last = b.u("RTC_TIME")
            while (new := b.u("RTC_TIME")) == last:
                pass
            t0, want = time.time(), time.strftime("%H:%M:%S", time.gmtime(new))
            p.read(0.001)
            while cell(0, 60, 68) != want and time.time() - t0 < 0.9:
                p.read(0.004)
            times.append(time.time() - t0)
        check(max(times) < 0.35, "a new second of RTC_TIME is on the screen after %.0f ms (median), %.0f ms (longest of %d)"
              % (1000 * sorted(times)[len(times) // 2], 1000 * max(times), len(times)))

    else:
        print("NOTE  the board has no valid time, so the clock line cannot show the delay")
    # The time between two pictures: a change is on the screen after this time at most.
    gaps, last, t0 = [], cell(0, 77, 78), None
    while len(gaps) < 40:
        p.read(0.002)
        if cell(0, 77, 78) != last:
            last, now = cell(0, 77, 78), time.time()
            if t0:
                gaps.append(now - t0)
            t0 = now
    check(max(gaps) < 0.35, "a new picture each %.0f ms (median), %.0f ms (longest of %d)"
          % (1000 * sorted(gaps)[len(gaps) // 2], 1000 * max(gaps), len(gaps)))

    # 4. The same with a new setpoint, and the event texts.
    if a.control:
        if b.u("MACHINE_STATE") not in (0, 20):
            raise SystemExit("FAIL  the machine is not in OFF or INTERLOCK: nothing is changed")
        keep = {n: b.u(n) for n in ("V_PS_SETPOINT", "WAVEFORM_MODE", "WAVEFORM_FREQUENCY")}
        b.ask(5, 0, 1)
        try:
            times = []
            for k in range(20):
                value = 1.0 + 0.137 * k
                time.sleep(0.013 * k)                       # all parts of the picture time
                p.read(0.02)
                t0 = time.time()
                b.write("V_PS_SETPOINT", value)
                while cell(2, 57, 64) != "%.3f" % value and time.time() - t0 < 2:
                    p.read(0.004)
                times.append(time.time() - t0)
            check(max(times) < 0.35, "a new setpoint is on the screen after %.0f ms (median), %.0f ms (longest of %d)"
                  % (1000 * sorted(times)[len(times) // 2], 1000 * max(times), len(times)))
            b.write("WAVEFORM_FREQUENCY", 12.5)
            for k, shape in enumerate(("fixed setpoint", "sine 12.5 Hz", "square 12.5 Hz", "triangle 12.5 Hz", "sawtooth up 12.5 Hz",
                                       "sawtooth down 12.5 Hz", "trapezoid 12.5 Hz")):
                b.write("WAVEFORM_MODE", k)
                p.read(0.5)
                check(cell(5, 16, 39) == shape, "WAVEFORM_MODE %d: Reference %s" % (k, cell(5, 16, 39)))
        finally:
            for n, x in keep.items():
                b.write(n, x)
        b.ask(0, 5)
        time.sleep(0.5)
        words_agree("after the Reset")
        if b.u("MACHINE_STATE") == 0:
            b.ask(0, 4)
            words_agree("soft interlock")
            check("Interlock" in p.text() and "Soft interlock. The output is off." in p.text(), "the message tells the new interlock")
            b.ask(0, 5)
            words_agree("after the second Reset")
        else:
            print("NOTE  the machine did not go to OFF, so the soft interlock was not tested")
    check(not p.unknown, "no unknown output bytes %s" % p.unknown[:5])
    p.close()



CONTROLS = {"OFF": 1, "STANDBY": 2, "ON": 3, "Reset": 5, "Soft interlock": 4}
STATES = {"OFF": 0, "STANDBY": 3, "ON": 4, "INTERLOCK": 20}


def wait(p, condition, seconds=1.5):
    """Read until the condition is true. Returns the last result."""
    end = time.time() + seconds
    while not condition() and time.time() < end:
        p.read(0.02)
    return condition()


def go(p, control):
    """Move the focus to a control with Tab."""
    for _ in range(8):
        if p.focus() == control:
            return
        old = p.focus()
        p.send(b"\t")
        wait(p, lambda: p.focus() not in (old, []))
    raise SystemExit("FAIL  the focus does not reach %s (%s)" % (control, p.focus()))


def message(p):
    return " / ".join(x for x in ("".join(p.grid[21]).strip(), "".join(p.grid[22]).strip()) if x)


def push(p, control, yes=True):
    """Select a control. For the ON dialog, answer it. Returns (dialog, message)."""
    go(p, control)
    old = message(p)
    dialog = False
    new = lambda: message(p) != old and "sent." not in message(p)
    p.send(b"\r")
    wait(p, lambda: new() or p.focus() == "No")
    dialog = "Switch the output ON?" in p.text()
    if dialog:
        check(p.focus() == "No", "    the ON dialog starts on No")
        p.read(0.1)
        p.send(b"\x1b[C\r" if yes else b"\r")
    wait(p, new, 2)
    p.read(0.3)                                    # the boxes and the text of the same state
    return dialog, message(p)


def t_states(a):
    if not a.control:
        raise SystemExit("states needs --control (read the CAUTION in the help)")
    b = Board(a)
    now = lambda: b.u("MACHINE_STATE")

    def command(c):
        """A system command over the datastream: (accepted, state after it)."""
        b.ask(5, 0, 1)
        b.s.sendall(struct.pack("<HHI", 0, CONTROLS[c], 0))
        status = struct.unpack("<hHI", b.s.recv(8))[0]
        time.sleep(0.45 if c in ("Reset", "Soft interlock") else 0.2)
        return status >= 0, now()

    def set_state(name):
        if now() == 20:
            command("Reset")
        for c in {"OFF": ("OFF",), "STANDBY": ("OFF", "STANDBY"), "ON": ("OFF", "STANDBY", "ON"), "INTERLOCK": ("Soft interlock",)}[name]:
            command(c)
        if now() != STATES[name]:
            raise SystemExit("FAIL  the machine does not go to %s (state %d, INTERLOCKS 0x%X)" % (name, now(), b.u("INTERLOCKS")))

    p = connect(a)
    names = {v: k for k, v in STATES.items()}
    try:
        for start in [x for x in ("OFF", "STANDBY", "INTERLOCK") + (("ON",) if a.on else ()) if a.only in (None, x)]:
            for c in CONTROLS:
                if start == "STANDBY" and c == "ON" and not a.on:
                    set_state(start)
                    go(p, "Take control")
                    take(p)
                    dialog, text = push(p, c, yes=False)
                    check(dialog and now() == 3 and "Cancelled" in text, "STANDBY, ON, dialog No -> %s: %s" % (names[now()], text))
                    continue
                set_state(start)
                ok, want = command(c)
                set_state(start)
                # view only: the datastream has the control
                _, text = push(p, c)
                view = now() == STATES[start] and b.ask(6, OWNER_INDEX) == 1 and "this panel is not in control" in text
                go(p, "Take control")
                take(p)
                brackets = "[ %s ]" % c in p.text()             # [ ] = it can act, ( ) = it cannot
                dialog, text = push(p, c)
                good = now() == want and ("refused" not in text) == ok and brackets == ok and dialog == (c == "ON" and ok)
                good = good and (" set" in text if c == "Soft interlock" else " done" in text if ok else bool(text))
                check(view and good, "%-9s %-14s -> %-9s (command: %s, %s): %s"
                      % (start, c, names.get(now()), "OK" if ok else "refused", names.get(want), text))
                go(p, "Release control")
                p.key(b"\r", 0.2)
        if a.on:
            # a running output: the dialog of Q, and the interlock message
            set_state("ON")
            go(p, "Take control")
            take(p)
            p.key(b"q", 0.5)
            check("Leave the panel?" in p.text() and p.focus() == "No", "Q in ON asks first, default No")
            p.key(b"\r", 0.5)
            check(now() == 4 and "Cancelled" in p.text(), "No keeps the session and the state")
    finally:
        command("Reset") if now() == 20 else command("OFF")
        if b.u("INTERLOCKS"):
            command("Reset")
    check(now() == 0, "the machine is in OFF at the end")
    check(not p.unknown, "no unknown output bytes %s" % p.unknown[:5])
    p.close()



def t_entry(a):
    if not a.control:
        raise SystemExit("entry needs --control (it writes the setpoint in OFF)")
    number = 0
    b, p = Board(a), connect(a)
    if b.u("MACHINE_STATE") != 0 or b.u("WAVEFORM_MODE") != 0:
        raise SystemExit("FAIL  entry needs the state OFF and no waveform")
    start, limit = b.f("V_PS_SETPOINT"), b.pf("V_PS_SETPOINT_MAX")
    UP, DOWN, RIGHT, LEFT, ESC, BS = b"\x1b[A", b"\x1b[B", b"\x1b[C", b"\x1b[D", b"\x1b", b"\x7f"
    now = lambda: b.f("V_PS_SETPOINT")
    same = lambda x, y: abs(x - y) < 1e-6

    def ready():
        """The field is closed, the panel has the control, and the setpoint is 2.000 V."""
        if field(p) is not None:
            p.key(ESC, 0.4)
        b.ask(5, 0, 1)
        b.write("V_PS_SETPOINT", 2.0)
        wait(p, lambda: "Take control" in p.text())
        go(p, "Take control")
        take(p)
        go(p, "Setpoint")

    def case(name, keys, shown, want, text, stays=False):
        """keys go into the open field; `shown` = the field before Enter; `want` = the setpoint after Enter."""
        nonlocal number
        number += 1
        if a.count not in (0, number % 3 + 1):
            return
        ready()
        p.key(b"\r", 0.3)
        opened = field(p) == "2.000"
        for k in keys:
            p.send(k)
            p.read(0.02)
        wait(p, lambda: field(p) == shown)
        got, before = field(p), now()
        p.key(b"\r", 0.4)
        p.read(0.3)
        ok = opened and got == shown and same(before, 2.0) and same(now(), want) and text in message(p) and (field(p) is not None) == stays
        check(ok, "%-26s field %-9r -> setpoint %.4f: %s" % (name, got, now(), message(p)))
        if stays:
            p.key(ESC, 0.4)
            check(field(p) is None and same(now(), want) and "Entry cancelled" in message(p), "    Esc closes the field and changes nothing")

    typed = lambda s: [bytes([c]) for c in s.encode()]
    top = "%.3f" % limit
    try:
        go(p, "Setpoint")
        p.key(b"\r", 0.4)
        check(field(p) is None and "not in control" in message(p), "without the control: " + message(p))
        written = "written"
        case("Up, Up", [UP, UP], "2.200", 2.2, written)
        case("Down, digit to the right", [RIGHT, DOWN, RIGHT, DOWN], "1.989", 1.989, written)
        case("digit to the left", [LEFT, UP], "3.000", 3.0, written)
        case("typed", typed("1.25"), "1.25", 1.25, written)
        case("typed, no digit before .", typed(".5"), ".5", 0.5, written)
        case("typed, then arrows", typed("1.25") + [UP], "1.350", 1.35, written)
        case("zero", typed("0"), "0", 0.0, written)
        case("the limit", typed(top), top, limit, written)
        case("Backspace", [BS, BS, BS] + typed("3"), "2.3", 2.3, written)
        case("Backspace, last digit", [BS] + typed("5"), "2.005", 2.005, written)
        case("no change", [], "2.000", 2.0, "nothing is written")
        case("up and down", [UP, DOWN], "2.000", 2.0, written)
        bad_number = "not a good number"
        case("above the limit", typed("%.3f" % (limit + 0.001)), "%.3f" % (limit + 0.001), 2.0, "out of range", True)
        case("above the limit, arrow", typed("34.5") + [UP], "34.5", 2.0, "out of range", True)
        case("a high value", typed("9999999"), "9999999", 2.0, "out of range", True)
        case("negative", typed("-1"), "-1", 2.0, "out of range", True)
        case("small negative", typed("-0.001"), "-0.001", 2.0, "out of range", True)
        case("letters", typed("abc"), "abc", 2.0, bad_number, True)
        case("letters Q and I", typed("qI1"), "qI1", 2.0, bad_number, True)
        case("a comma", typed("0,5"), "0,5", 2.0, bad_number, True)
        case("a letter in the number", typed("1a2"), "1a2", 2.0, bad_number, True)
        case("exponent", typed("1e0"), "1e0", 2.0, bad_number, True)
        case("two points", typed("1.2.3"), "1.2.3", 2.0, bad_number, True)
        case("only a point", typed("."), ".", 2.0, bad_number, True)
        case("empty", [BS] * 6, "", 2.0, bad_number, True)
        case("too many decimals", typed("1.2345"), "1.2345", 2.0, bad_number, True)
        case("too long", typed("1.00000001"), "1.0000#", 2.0, bad_number, True)
        case("too long, zeros", typed("00000001.5"), "000000#", 2.0, bad_number, True)
        # the arrows stop at the limits
        ready()
        p.key(b"\r", 0.3)
        p.send(LEFT + UP * 40)
        p.read(0.6)
        high = float(field(p))
        p.send(DOWN * 40)
        p.read(0.6)
        low = float(field(p))
        check(limit - 1 < high <= limit and 0 <= low < 1 and same(now(), 2.0), "the arrows stop in the range: %.3f and %.3f, the setpoint stays" % (low, high))
        # another interface takes the control while the field is open
        p.send(b"5")
        p.read(0.4)
        b.ask(5, 0, 1)
        wait(p, lambda: field(p) is None)
        closed = field(p) is None
        p.key(b"\r", 0.4)
        check(closed and same(now(), 2.0) and "took the control" in message(p), "the control is lost: the field closes and Enter writes nothing: " + message(p))
        p.read(1.1)
    finally:
        b.ask(5, 0, 1)
        b.write("V_PS_SETPOINT", start)
    check(same(now(), start), "the setpoint is back: %.3f" % now())
    check(not p.unknown, "no unknown output bytes %s" % p.unknown[:5])
    p.close()


UP, DOWN, RIGHT, LEFT, ESC, BS = b"\x1b[A", b"\x1b[B", b"\x1b[C", b"\x1b[D", b"\x1b", b"\x7f"
WAVE = ("WAVEFORM_MODE", "WAVEFORM_AMPLITUDE", "WAVEFORM_OFFSET", "WAVEFORM_FREQUENCY", "WAVEFORM_PHASE")
SHAPES = ("off", "sine", "square", "triangle", "sawtooth up", "sawtooth down", "trapezoid")
LIMITS = ("I_PS_INTERLOCK_VAL", "V_PS_INTERLOCK_VAL", "DC_LINK_LOW_WARNING_VAL", "DC_LINK_LOW_INTERLOCK_VAL",
          "DC_LINK_HIGH_WARNING_VAL", "DC_LINK_HIGH_INTERLOCK_VAL", "ANA_TEMP_WARNING_VAL", "ANA_TEMP_INTERLOCK_VAL")


class Page:
    """A page (P, W or L) with the control, in one machine state."""

    def __init__(self, a, letter, title):
        if not a.control:
            raise SystemExit(a.test + " needs --control (read the CAUTION in the help)")
        self.a, self.b, self.p = a, Board(a), connect(a)
        self.letter, self.title = letter, title
        self.states = [x for x in ("OFF", "STANDBY", "INTERLOCK") + (("ON",) if a.on else ()) if a.only in (None, x)]

    def command(self, number):
        """A system command over the datastream. True = accepted."""
        self.b.ask(5, 0, 1)
        self.b.s.sendall(struct.pack("<HHI", 0, number, 0))
        return struct.unpack("<hHI", self.b.s.recv(8))[0] >= 0

    def state(self, name):
        """Set the machine state over the datastream, then take the control and open the page again."""
        b, p = self.b, self.p
        if b.u("MACHINE_STATE") != STATES[name]:
            for number in {"OFF": (5, 1), "STANDBY": (5, 1, 2), "ON": (5, 1, 2, 3), "INTERLOCK": (4,)}[name]:
                self.command(number)
                time.sleep(0.45 if number > 3 else 0.2)
        if b.u("MACHINE_STATE") != STATES[name]:
            raise SystemExit("FAIL  the machine does not go to " + name)
        self.open()

    def open(self, control=True):
        p = self.p
        for _ in range(4):
            if "CONTROLS" in p.text() and not p.focus() in ("No", []):
                break
            p.key(ESC, 0.4)
        if control and "Release control" not in p.text():
            go(p, "Take control")
            take(p)
        p.key(self.letter, 0.4)
        check(self.title in p.text(), "the key %s opens the page %s" % (self.letter.decode(), self.title)) if self.title not in p.text() else None

    def enter(self, keys=b""):
        """Send keys, then Enter. Returns the message."""
        if keys:
            self.p.key(keys, 0.3)
        self.p.key(b"\r", 0.45)
        return message(self.p)

    def answer(self, yes):
        self.p.read(0.1)
        self.p.key(RIGHT + b"\r" if yes else b"\r", 0.45)
        return message(self.p)

    def edit(self, row, text):
        """Open the field in line `row` of the page, type a value, and push Enter."""
        self.p.key(UP * 9 + DOWN * row, 0.3)
        self.enter()
        return self.enter(text.encode())

    def all_words(self, kind, n):
        return [self.b.ask(kind, i) for i in range(n)]

    def everything(self):
        """All parameters, and the registers that the pages can write."""
        return (self.all_words(3, self.words), [self.b.u(n) for n in WAVE + ("V_PS_SETPOINT", "PARAMS_SET", "PARAMS_SET_ACTIVE", "PARAMS_SETS_VALID")])

    @property
    def words(self):
        return max(self.b.par.values()) + 1

    def end(self):
        b = self.b
        if b.u("MACHINE_STATE") == 20 or b.u("INTERLOCKS"):
            self.command(5)
            time.sleep(0.45)
        elif b.u("MACHINE_STATE"):
            self.command(1)
            time.sleep(0.2)
        check(b.u("MACHINE_STATE") == 0, "the machine is in OFF at the end")
        check(not self.p.unknown, "no unknown output bytes %s" % self.p.unknown[:5])
        self.p.close()


def t_sets(a):
    t = Page(a, b"p", "PARAMETER SETS")
    b, p = t.b, t.p
    active, valid = b.u("PARAMS_SET_ACTIVE"), b.u("PARAMS_SETS_VALID")
    old_set = b.u("PARAMS_SET")
    empty = [k for k in range(8) if not valid >> k & 1]
    if not valid >> active & 1:
        raise SystemExit("FAIL  the active set is empty")
    t.open(control=False)
    rows = ["".join(p.grid[4 + k]) for k in range(8)]
    ok = all((" yes " in r) == bool(valid >> k & 1) and (" active" in r) == (k == active) for k, r in enumerate(rows))
    check(ok, "the 8 lines agree with PARAMS_SETS_VALID 0x%02X and PARAMS_SET_ACTIVE %d" % (valid, active))
    print(p.text())
    before = t.everything()
    check("not in control" in t.enter() and "not in control" in t.enter(RIGHT) and t.everything() == before, "without the control: " + message(p))

    def result(number):
        """The store status after system command 8 or 9 over the datastream: (accepted, status)."""
        ok = t.command(number)
        time.sleep(0.1)
        while b.u("PARAMS_STORE_STATUS") == 1:
            time.sleep(0.05)
        return ok, b.u("PARAMS_STORE_STATUS")

    try:
        for name in t.states:
            t.state(name)
            b.ask(5, 0, 1)
            b.write("PARAMS_SET", active)
            accepted, status = result(8)
            t.open()
            before = t.everything()
            text = t.enter()
            dialog = "Load parameter set %d?" % (active + 1) in p.text()
            check(dialog == accepted, "%-9s Load: %s, system command 8 %s: %s" % (name, "asks" if dialog else "refused", "OK" if accepted else "refused", text))
            if dialog:
                check(p.focus() == "No" and "Cancelled" in t.answer(False) and t.everything() == before, "%-9s Load, No: nothing is changed" % name)
                t.enter()
                p.key(ESC, 0.4)
                check("Cancelled" in message(p) and t.everything() == before, "%-9s Load, Esc: nothing is changed" % name)
                t.enter()
                t.answer(True)
                wait(p, lambda: "progress" not in message(p), 3)
                check("loaded" in message(p) and b.u("PARAMS_STORE_STATUS") == status and t.everything() == before, "%-9s Load, Yes: %s (status %d, the same as command 8)" % (name, message(p), status))
            else:
                check("refused: the machine is in %s" % name in text and t.everything() == before, "%-9s the reason is on the screen, nothing is changed" % name)
            t.enter(RIGHT)
            check("Save into parameter set %d?" % (active + 1) in p.text() and p.focus() == "No", "%-9s Save asks first, default No" % name)
            t.answer(False)
            check("Cancelled" in message(p) and t.everything() == before and b.u("PARAMS_STORE_STATUS") != 2, "%-9s Save, No: nothing is changed" % name)
            if empty:
                t.open()
                text = t.enter(UP * 9 + DOWN * empty[-1])
                check(("set %d is empty" % (empty[-1] + 1)) in text and t.everything() == before, "%-9s an empty set: %s" % (name, text))
        if a.save:
            k = a.save - 1
            if valid >> k & 1:
                raise SystemExit("FAIL  set %d is not empty: nothing is saved" % a.save)
            for name in t.states:
                t.state(name)
                value = 0.5 + 0.25 * t.states.index(name)
                par = t.all_words(3, t.words)
                b.ask(5, 0, 1)
                b.ask(4, b.par["FEEDFORWARD_GAIN"], struct.unpack("<I", struct.pack("<f", value))[0])
                t.open()
                p.key(UP * 9 + DOWN * k + RIGHT, 0.4)
                t.enter()
                t.answer(True)
                wait(p, lambda: "progress" not in message(p), 3)
                check("Set %d saved" % a.save in message(p) and b.u("PARAMS_STORE_STATUS") == 2 and b.u("PARAMS_SETS_VALID") == valid | 1 << k, "%-9s Save, Yes: %s" % (name, message(p)))
                t.enter()
                t.answer(True)
                wait(p, lambda: "progress" not in message(p), 3)
                check("already" in message(p) and b.u("PARAMS_STORE_STATUS") == 3, "%-9s Save again: %s" % (name, message(p)))
                b.ask(5, 0, 1)
                b.ask(4, b.par["FEEDFORWARD_GAIN"], par[b.par["FEEDFORWARD_GAIN"]])
                if name in ("OFF", "INTERLOCK"):
                    for line, want in ((k, value), (active, None)):
                        t.open()
                        p.key(UP * 9 + DOWN * line, 0.3)
                        t.enter()
                        t.answer(True)
                        wait(p, lambda: "progress" not in message(p), 3)
                        got = b.pf("FEEDFORWARD_GAIN")
                        check("Set %d loaded" % (line + 1) in message(p) and b.u("PARAMS_SET_ACTIVE") == line and (want is None or got == want), "%-9s %s FEEDFORWARD_GAIN %g" % (name, message(p), got))
    finally:
        b.ask(5, 0, 1)
        b.write("PARAMS_SET", old_set)
        t.end()


def t_wave(a):
    t = Page(a, b"w", "WAVEFORM")
    b, p = t.b, t.p
    old = [b.u(n) for n in WAVE]
    limit = b.pf("V_PS_SETPOINT_MAX")
    regs = lambda: tuple(b.u(n) if n == WAVE[0] else round(b.f(n), 4) for n in WAVE)

    def values(*v):
        b.ask(5, 0, 1)
        for n, x in zip(WAVE, v):
            b.write(n, x)
        t.open()
    try:
        t.open(control=False)
        check(all("not in control" in t.enter(UP * 9 + DOWN * k) for k in range(6)), "without the control, the 6 lines are refused: " + message(p))
        for name in t.states:
            t.state(name)
            values(0, 0.0, 2.0, 0.0, 0.0)          # 2 V: the setpoint range of the test
            for row, text, unit in ((1, "0.25", "V"), (2, "1.5", "V"), (3, "2.5", "Hz"), (4, "90", "deg")):
                said = t.edit(row, text)
                check("%s written" % unit in said, "%-9s %s" % (name, said))
            check(regs() == (0, 0.25, 1.5, 2.5, 90.0), "%-9s the registers have the values of the screen: %s" % (name, regs()))
            for row, text, why in ((1, "1.501", "goes out of 0.000"), (2, "0.249", "goes out of 0.000"), (2, "%.3f" % (limit - 0.249), "goes out of 0.000"),
                                   (1, "9", "out of range"), (3, "1000.1", "out of range"), (3, "-1", "out of range"), (4, "360.1", "out of range"),
                                   (3, "1.25", "not a good number"), (4, "x", "not a good number")):
                said = t.edit(row, text)
                check("Not sent" in said and why in said and regs() == (0, 0.25, 1.5, 2.5, 90.0), "%-9s line %d, %s: %s" % (name, row, text, said))
                p.key(ESC, 0.3)
            for shape in range(1, 7):
                p.key(UP * 9, 0.3)                  # the shape line, then the choice
                t.enter()
                for _ in range(6):
                    if "[%-15s]" % SHAPES[shape] in "".join(p.grid[5]):
                        break
                    p.key(DOWN, 0.3)
                said = t.enter()
                ok = "Shape: %s." % SHAPES[shape] in said and regs()[0] == 0
                t.enter(DOWN * 5)
                ok = ok and "Start the waveform?" in p.text() and p.focus() == "No" and SHAPES[shape] + ", 2.5 Hz, 1.250 to 1.750 V" in p.text() and regs()[0] == 0
                t.answer(False)
                ok = ok and regs()[0] == 0
                t.enter()
                said = t.answer(True)
                ok = ok and regs() == (shape, 0.25, 1.5, 2.5, 90.0) and "runs: %s 2.5 Hz" % SHAPES[shape] in p.text()
                said2 = t.enter()
                check(ok and regs() == (0, 0.25, 1.5, 2.5, 90.0) and b.u("MACHINE_STATE") == STATES[name], "%-9s %s / %s" % (name, said, said2))
            # changes while it runs
            t.enter()
            t.answer(True)
            said = t.edit(1, "0.5")
            check(regs()[:2] == (6, 0.5), "%-9s it runs: %s" % (name, said))
            said = t.edit(1, "1.6")
            check("goes out of" in said and regs()[:2] == (6, 0.5), "%-9s it runs: %s" % (name, said))
            p.key(ESC, 0.3)
            p.key(UP * 9, 0.3)
            t.enter()
            said = t.enter(DOWN)
            check(regs()[0] == 1, "%-9s it runs: %s" % (name, said))
            p.key(DOWN * 9, 0.3)
            t.enter()
            # a bad waveform from another interface
            values(0, 1.6, 0.4, 1.0, 0.0)          # -1.2 to 2.0 V: it does not go above the setpoint of the test
            said = t.enter(DOWN * 9)
            check("refused: it goes out of" in said and "Start the waveform?" not in p.text() and regs()[0] == 0, "%-9s %s" % (name, said))
            said = t.edit(1, "0.5")
            said2 = t.edit(2, "1.5")
            check("still out of range" in said and "still" not in said2 and regs()[1:3] == (0.5, 1.5), "%-9s two bad values can be corrected: %s" % (name, said))
    finally:
        b.ask(5, 0, 1)
        for n, x in zip(WAVE, old):
            b.write(n, x)
        t.end()
    check([b.u(n) for n in WAVE] == old, "the waveform registers are back")


def t_limits(a):
    t = Page(a, b"l", "LIMITS")
    b, p = t.b, t.p
    old = [b.ask(3, b.par[n]) for n in LIMITS]
    f = lambda: [round(b.pf(n), 4) for n in LIMITS]
    start, setpoint = f(), b.f("V_PS_SETPOINT")
    print("limits now:", start)
    all_par = t.all_words(3, t.words)
    try:
        t.open(control=False)
        print(p.text())
        check(all(abs(float("".join(p.grid[5 + k][37:44])) - x) < 0.0051 for k, x in enumerate(start)), "the screen agrees with the parameters")
        check(all("not in control" in t.enter(UP * 9 + DOWN * k) for k in range(8)), "without the control, the 8 lines are refused")
        for name in t.states:
            t.state(name)
            # a small change to the safe side of the start value, so that no limit trips
            good = [min(start[0], 8.0) - 0.1, start[1] - 0.1, start[2] - 0.05, start[3] - 0.05, start[4] + 0.05, start[5] + 0.05, start[6] - 0.5, start[7] - 0.5]
            for k, v in enumerate(good):
                said = t.edit(k, "%.2f" % v)
                ok = "Change the limit?" in p.text() and p.focus() == "No" and "Now         %.2f" % start[k] in p.text() and "New         %.2f" % v in p.text() and f() == start
                t.answer(False)
                ok = ok and f() == start
                t.edit(k, "%.2f" % v)
                said = t.answer(True)
                want = start[:k] + [round(v, 2)] + start[k + 1:]
                check(ok and "is in force" in said and f() == want, "%-9s %s" % (name, said))
                b.ask(5, 0, 1)
                b.ask(4, b.par[LIMITS[k]], old[k])
                t.open()
            low_w, low_i, high_w, high_i, warm, hot = start[2:]
            bad_order = "not in the correct order"
            cases = [(k, "0", "out of range") for k in range(8)] + [
                (0, "8.01", "out of range"), (1, "6.01", "out of range"), (3, "10.01", "out of range"), (7, "85.01", "out of range"), (6, "0.99", "out of range"),
                (1, "%.2f" % (setpoint - 0.05), "the setpoint is %.3f V, above" % setpoint), (2, "%.2f" % (low_i - 0.01), bad_order), (2, "%.2f" % high_w, bad_order),
                (3, "%.2f" % (low_w + 0.01), bad_order), (4, "%.2f" % low_w, bad_order), (4, "%.2f" % (high_i + 0.01), bad_order),
                (5, "%.2f" % (high_w - 0.01), bad_order), (6, "%.2f" % (hot + 0.01), bad_order), (7, "%.2f" % (warm - 0.01), bad_order), (0, "7,5", "not a good number")]
            for k, text, why in cases:
                said = t.edit(k, text)
                check("Not sent" in said and why in said and "Change the limit?" not in p.text() and f() == start, "%-9s line %d, %s: %s" % (name, k + 1, text, said))
                p.key(ESC, 0.3)
            check(b.u("MACHINE_STATE") == STATES[name], "%-9s the state did not change" % name)
    finally:
        b.ask(5, 0, 1)
        for n, x in zip(LIMITS, old):
            b.ask(4, b.par[n], x)
        t.end()
    now = t.all_words(3, t.words)
    check(now == all_par, "all %d parameters are as before" % t.words)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("test", choices=["show", "keys", "lost", "stall", "fuzz", "values", "states", "entry", "sets", "wave", "limits"])
    ap.add_argument("count", nargs="?", type=int)
    ap.add_argument("seed", nargs="?", type=int, default=1)
    ap.add_argument("--ip", default=os.environ.get("DS_BOARD_IP", "10.1.22.208"))
    ap.add_argument("--port", type=int, default=board_ports.PANEL)
    ap.add_argument("--ds-port", type=int, default=board_ports.DS_TCP)
    ap.add_argument("--only", choices=["OFF", "STANDBY", "ON", "INTERLOCK"])
    ap.add_argument("--entry", action="store_true", help="fuzz --control: also open the setpoint field (the setpoint changes)")
    ap.add_argument("--pages", action="store_true", help="fuzz --control: also open the pages (PC harness only)")
    ap.add_argument("--save", type=int, choices=range(1, 9), help="sets: also save into this empty set (writes the flash)")
    ap.add_argument("--on", action="store_true")
    ap.add_argument("--control", action="store_true")
    args = ap.parse_args()
    args.count = args.count or {"lost": 50, "fuzz": 60, "values": 20}.get(args.test, 0)
    print(time.strftime("%Y-%m-%d %H:%M:%S"), " ".join(sys.argv[1:]))
    globals()["t_" + args.test](args)
    print("RESULT:", "FAIL" if bad else "PASS")
    sys.exit(1 if bad else 0)
