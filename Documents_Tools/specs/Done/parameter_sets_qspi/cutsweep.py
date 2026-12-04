#!/usr/bin/env python3
"""cutsweep.py MODE ... : T7 power-cut and endurance tests over the TCP CLI (port 2008).

Needs a build with FLASH_STORE_CUT_TEST (CLI command CUT:ARM) for the cut modes.
Uses set 8 (index 7) as the test set and set 7 (index 6) as the second set.

  setup                     save set 8 (KP 0.2001) and set 7 (KP 0.3001), make set 8 active
  save  FIRST LAST [PASSES] cut a save of set 8 at FIRST..LAST ms, PASSES times
  load  FIRST LAST [PASSES] cut a load (set 8 <-> set 7) at FIRST..LAST ms
  endure N                  N saves of set 8 with a new KP each time, then reboot and check
  pull N                    for hand power cuts: save set 8 in a loop until the board goes
                            away, wait for it to come back, check the boot; N times
  state                     print the store registers

After each cut the script waits for the reboot and checks the boot result:
  - a cut save:  status LOADED or RESTORED, KP = the old or the new value;
  - a cut load:  status LOADED or RESTORED, active = set 8 or 7, KP = that set's value.
Anything else (DEFAULTS, FAILED, another KP) is a failure. Results go to stdout."""
import socket, sys, time, collections

IP, PORT = "10.1.22.208", 2008
TEST, OTHER = 7, 6                      # set indexes (shown as Set 8 and Set 7)
STATUS = {0: "IDLE", 1: "BUSY", 2: "SAVED", 3: "UNCHANGED", 4: "LOADED", 5: "RESTORED",
          6: "DEFAULTS", 7: "REFUSED", 8: "FAILED", 9: "OFFLINE"}


class Cli:
    """One TCP CLI session. cmd() returns the reply text without the echo."""
    def __init__(self, wait=30.0):
        # The TCP CLI server (TCPConsole.c) can stop for good if a connect
        # attempt is abandoned during boot: its single reused socket closes,
        # and its task waits in accept() forever. So first wait until the
        # datastream port (2009) accepts, which shows that the network is up,
        # then connect to the CLI with a long timeout, so that the host never
        # gives up a half-open connection.
        end = time.time() + wait
        while True:
            try:
                socket.create_connection((IP, 2009), timeout=1).close()
                break
            except OSError:
                if time.time() > end:
                    raise
                time.sleep(0.3)
        time.sleep(1.0)
        self.s = socket.create_connection((IP, PORT), timeout=15)
        banner = ""; end = time.time() + 3.0            # wait for the whole welcome text
        while "end a session" not in banner and time.time() < end:
            banner += self.read(0.5)

    def read(self, first=1.5, quiet=0.12):
        out = b""; self.s.settimeout(first)
        try:
            while True:
                d = self.s.recv(4096)
                if not d:
                    break
                out += d; self.s.settimeout(quiet)
        except socket.timeout:
            pass
        return out.decode(errors="replace").replace("\r", "").strip()

    def cmd(self, c):
        self.s.sendall((c + "\r\n").encode())
        return self.read()

    def num(self, c, tries=4):
        for _ in range(tries):                          # an empty reply is sent again
            for tok in reversed(self.cmd(c).split()):   # the value is the last number
                try:
                    return float(tok)
                except ValueError:
                    pass
            time.sleep(0.2)
        raise ConnectionError(f"no reply to {c!r}")     # the board is gone or hung

    def close(self):
        # No "quit": TCPConsole.c keeps the text of a "quit" line in its input
        # buffer, so the first command of the next session would fail.
        try:
            self.s.close()
        except OSError:
            pass


def state(c):
    return {"status": int(c.num("REG:R 62 i")), "active": int(c.num("REG:R 63 i")),
            "valid": int(c.num("REG:R 64 i")), "warn": int(c.num("REG:R 11 i")),
            "kp": round(c.num("PAR:R 9 f"), 4)}


def wait_idle(c, timeout=5.0):
    """Wait until the store is not BUSY; return the status."""
    end = time.time() + timeout
    while time.time() < end:
        st = int(c.num("REG:R 62 i"))
        if st != 1:
            return st
        time.sleep(0.05)
    return 1


def save(c, k, kp):
    c.cmd("CONTROL"); c.cmd(f"REG:W 95 {k} i"); c.cmd(f"PAR:W 9 {kp} f")
    c.cmd("SYS:COM 9"); return wait_idle(c)


def load(c, k):
    c.cmd("CONTROL"); c.cmd(f"REG:W 95 {k} i"); c.cmd("SYS:COM 8"); return wait_idle(c)


def reboot_wait(c):
    """Close the session, wait for the board to come back, return a new one."""
    c.close(); time.sleep(2.0)
    return Cli(wait=40.0)


def uptime(c):
    for line in c.cmd("sys-stats").splitlines():
        if "Time since startup" in line:
            return float(line.split()[-1])
    return float("nan")


mode = sys.argv[1]
c = Cli()
if mode == "state":
    print(state(c), "cut:", c.cmd("CUT:ARM"))

elif mode == "setup":
    print("save set 8:", STATUS[save(c, TEST, 0.2001)])
    print("save set 7:", STATUS[save(c, OTHER, 0.3001)])
    print("load set 8:", STATUS[load(c, TEST)])
    print(state(c))

elif mode in ("save", "load"):
    first, last = int(sys.argv[2]), int(sys.argv[3])
    passes = int(sys.argv[4]) if len(sys.argv) > 4 else 1
    kp_of = {TEST: None, OTHER: 0.3001}             # known content of each set
    s0 = state(c); kp_of[s0["active"]] = s0["kp"]
    res = collections.Counter(); fails = []; n = 0; kp_next = 0.4
    for p in range(passes):
        for ms in range(first, last + 1):
            n += 1
            before = state(c)
            if mode == "save":
                if before["active"] != TEST:        # the test set must be the boot set
                    load(c, TEST); before = state(c)
                old = before["kp"]; kp_next = round(kp_next + 0.0001, 4)
                if kp_next >= 0.9: kp_next = 0.4001
                c.cmd("CONTROL"); c.cmd(f"REG:W 95 {TEST} i"); c.cmd(f"PAR:W 9 {kp_next} f")
                c.cmd(f"CUT:ARM {ms}"); c.s.sendall(b"SYS:COM 9\r\n")
            else:
                target = OTHER if before["active"] == TEST else TEST
                c.cmd("CONTROL"); c.cmd(f"REG:W 95 {target} i")
                c.cmd(f"CUT:ARM {ms}"); c.s.sendall(b"SYS:COM 8\r\n")
            c = reboot_wait(c)
            up = uptime(c); after = state(c)
            reset_seen = up < 30.0
            st = STATUS.get(after["status"], str(after["status"]))
            if mode == "save":
                if after["kp"] == kp_next:
                    which = "new"
                elif after["kp"] == old:
                    which = "old"
                else:
                    which = "OTHER"
                ok = (after["status"] in (4, 5)) and which != "OTHER" and after["active"] == TEST
                key = f"{st}/{which}"
            else:
                exp = kp_of.get(after["active"])
                ok = (after["status"] in (4, 5)) and after["active"] in (TEST, OTHER) and \
                     (exp is None or after["kp"] == exp)
                key = f"{st}/active set {after['active'] + 1}"
            if not reset_seen:
                key += " (no reset: cut after the end)"
                c.cmd("CUT:ARM 0")
            res[key] += 1
            if not ok:
                fails.append((p, ms, before, after))
            if mode == "save" and after["active"] == TEST:
                kp_of[TEST] = after["kp"]
            print(f"pass {p} cut {ms:3d} ms: {key:40s} warn {after['warn']:3d} kp {after['kp']}"
                  f"{'' if ok else '   <-- FAIL'}", flush=True)
    print("SUMMARY", n, "cuts:", dict(res))
    print("FAILURES", len(fails))
    for f in fails:
        print("  ", f)

elif mode == "pull":
    n = int(sys.argv[2]); res = collections.Counter(); fails = []
    for i in range(n):
        if state(c)["active"] != TEST:
            load(c, TEST)
        print(f"pull {i + 1}/{n}: saving in a loop. Remove the board power now, then restore it.", flush=True)
        good = state(c)["kp"]; sent = None; saves = 0; kp = 0.6
        try:
            while True:
                kp = round(0.6 + (saves % 3000) * 0.0001, 4)
                sent = kp                       # in progress: the cut may come during this save
                st = save(c, TEST, kp)
                if st == 2:
                    good = kp                   # this save completed before the cut
                saves += 1
        except OSError:
            pass
        print(f"  board gone after {saves} saves; waiting for it", flush=True)
        try:
            c.s.close()
        except OSError:
            pass
        c = Cli(wait=300.0); time.sleep(1.0); after = state(c)
        st = STATUS.get(after["status"], str(after["status"]))
        which = "last completed" if after["kp"] == good else ("in progress" if after["kp"] == sent else "OTHER")
        ok = after["status"] in (4, 5) and which != "OTHER" and after["active"] == TEST
        res[f"{st}/{which}"] += 1
        if not ok:
            fails.append((i, good, sent, after))
        print(f"  boot: {st}, kp {after['kp']} ({which}), warn {after['warn']}{'' if ok else '   <-- FAIL'}", flush=True)
    print("SUMMARY", n, "power cuts:", dict(res)); print("FAILURES", len(fails))
    for f in fails:
        print("  ", f)

elif mode == "endure":
    n = int(sys.argv[2]); bad = collections.Counter(); kp = 0.5; t0 = time.time()
    for i in range(n):
        kp = round(0.5 + (i % 2000) * 0.0001, 4)
        st = save(c, TEST, kp)
        if st != 2:
            bad[STATUS.get(st, st)] += 1
        if (i + 1) % 100 == 0:
            print(f"{i + 1} saves, {time.time() - t0:.0f} s, not SAVED: {dict(bad)}", flush=True)
    load(c, TEST)
    print("before reboot:", state(c))
    c.cmd("CONTROL"); c.s.sendall(b"SYS:COM 255\r\n")     # firmware reset
    c = reboot_wait(c); after = state(c)
    print("after reboot:", after, "expected kp", kp,
          "PASS" if (after["status"] == 4 and after["kp"] == kp and not bad) else "FAIL")
c.close()
