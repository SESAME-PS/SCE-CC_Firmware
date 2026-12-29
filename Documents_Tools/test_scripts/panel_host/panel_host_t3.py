#!/usr/bin/env python3
"""panel_host_t3.py HARNESS [PORT] : the setpoint field with values and events that only the PC harness can make."""
import struct, subprocess, sys, time
from pathlib import Path
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import panel_test as t
from panel_test import check, connect, field, go, message, push, take, wait
class A: ip = "127.0.0.1"; port = int(sys.argv[2]) if len(sys.argv) > 2 else 2121; ds_port = port + 1
h = subprocess.Popen([sys.argv[1], str(A.port)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
R, P = t.words("registers"), t.words("parameters")
hx = lambda f: struct.pack(">f", f).hex()
def fw(*lines):
    for l in lines or ("get",): h.stdin.write(l + "\n"); h.stdin.flush(); r = h.stdout.readline().split()
    return int(r[0])
sp = lambda v: fw("reg %d %s" % (R["V_PS_SETPOINT"], hx(v)))
lim = lambda v: fw("par %d %s" % (P["V_PS_SETPOINT_MAX"], hx(v)))
lowest = lambda v: fw("par %d %s" % (P["V_PS_SETPOINT_MIN"], hx(v)))
time.sleep(0.5); lim(6); sp(2); fw("par %d %s" % (P["DC_LINK_LOW_INTERLOCK_VAL"], hx(5)), "reg %d %s" % (R["V_DC_LINK"], hx(6)))
b = t.Board(A); now = lambda: b.f("V_PS_SETPOINT")
p = connect(A); check(take(p), "the panel has the control"); go(p, "Setpoint")
def enter(): p.key(b"\r", 0.4)
def text(s): p.key(s, 0.4)
def close(): p.key(b"\x1b", 0.4) if field(p) is not None else None

lim(3); enter(); text(b"2.9"); lim(2.5); enter(); check(now() == 2 and field(p) == "2.9" and "0.000 to 2.500" in message(p), "the limit goes down while the field is open: " + message(p)); close(); lim(6)
for v, name in ((float("nan"), "not a number"), (-1.0, "negative"), (float("-inf"), "-infinite")):
    lim(v); enter(); check(field(p) is None and "limit is not valid" in message(p) and now() == 2, "limit %s: %s" % (name, message(p)))
lim(6); enter(); text(b"1"); lim(float("nan")); enter(); check(now() == 2 and field(p) == "1" and "out of range" in message(p), "the limit becomes bad while the field is open: " + message(p)); close()
lim(0); enter(); check(field(p) == "0.000", "limit 0: the field starts at 0"); text(b"0.001"); enter(); check(now() == 2 and "out of range" in message(p), message(p)); close()
lim(5.9996); enter(); text(b"6"); enter(); check(now() == 2, "limit 5.9996: 6.000 is refused: " + message(p)); close()
enter(); text(b"5.999"); enter(); check(abs(now() - 5.999) < 1e-6, "limit 5.9996: 5.999 is written"); lim(6)
lim(1e9); enter(); text(b"999.999"); enter(); check(abs(now() - 999.999) < 1e-3, "a very high limit: 999.999 is the largest value"); lim(6)
for v, want in ((float("nan"), "0.000"), (7.5, "6.000"), (-2.0, "0.000"), (1e30, "6.000")):
    sp(v); p.read(0.3); enter(); f = field(p); still = now(); enter(); check(f == want and abs(now() - float(want)) < 1e-6 and (still != still or still != now()), "setpoint %g now: the field starts at %s, and Enter writes it" % (v, f))
sp(1.23456); p.read(0.3); enter(); f = field(p); enter(); check(f == "1.235" and abs(now() - 1.23456) < 1e-6, "Enter two times keeps 1.23456 (the field shows %s)" % f)
sp(2); fw("reg %d 1" % R["WAVEFORM_MODE"]); enter(); text(b"3"); enter(); check(now() == 3 and "no effect while the waveform runs" in message(p), message(p)); fw("reg %d 0" % R["WAVEFORM_MODE"])

sp(2); lowest(0.5); enter(); text(b"0.4"); enter(); check(now() == 2 and "0.500 to 6.000" in message(p), "minimum 0.5 V: 0.4 V is refused: " + message(p)); close()
lowest(-1.0); enter(); text(b"-0.5"); enter(); check(now() == 2 and "0.000 to 6.000" in message(p), "minimum -1 V: the panel starts at 0 V: " + message(p)); close(); lowest(0)

# events while the field is open
sp(2); fw("state 4"); enter(); text(b"\x1b[A"); check(now() == 2 and fw() == 4, "ON: the setpoint stays before Enter"); enter(); check(abs(now() - 2.1) < 1e-6 and fw() == 4, "ON: " + message(p))
enter(); text(b"4"); fw("cause 100000"); wait(p, lambda: "Interlock" in message(p)); check(field(p) == "4" and "DC link low" in message(p), "an interlock shows its message, and the field stays open"); close(); check(abs(now() - 2.1) < 1e-6, "the setpoint did not change"); fw("cause 0"); push(p, "Reset")
go(p, "Setpoint"); enter(); text(b"5"); p.send(b"\xff\xfa\x1f\x00\x20\x00\x18\xff\xf0"); p.read(0.4); p.key(b"\r", 0.4); check(abs(now() - 2.1) < 1e-6, "a window that is too small: Enter writes nothing"); p.send(b"\xff\xfa\x1f\x00\x50\x00\x18\xff\xf0"); p.read(0.5); check(field(p) == "5", "the field is there again"); close()
enter(); text(b"5"); p.close(); time.sleep(0.4); p = connect(A); p.read(0.5); check(field(p) is None and abs(now() - 2.1) < 1e-6, "the client leaves with an open field: nothing is written, and the new session has no open field")
check(not p.unknown, "no unknown output bytes")
h.kill()
print("RESULT:", "FAIL" if t.bad else "PASS")
sys.exit(1 if t.bad else 0)
