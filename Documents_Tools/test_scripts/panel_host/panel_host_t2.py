#!/usr/bin/env python3
"""panel_host_t2.py HARNESS [PORT] : the refusal reasons and the damaged cases of the state controls on the PC harness.
HARNESS is the output of panel_host.sh. The board is not necessary: the harness makes the faults."""
import struct, subprocess, sys, time
from pathlib import Path
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import panel_test as t
from panel_test import check, connect, go, message, push, take, wait
class A: ip = "127.0.0.1"; port = int(sys.argv[2]) if len(sys.argv) > 2 else 2111; ds_port = port + 1
h = subprocess.Popen([sys.argv[1], str(A.port)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
R, P = t.words("registers"), t.words("parameters")
hx = lambda f: struct.pack(">f", f).hex()
def fw(*lines):
    for l in lines or ('get',): h.stdin.write(l + "\n"); h.stdin.flush(); r = h.stdout.readline().split()
    return int(r[0])
vdc = lambda v: "reg %d %s" % (R["V_DC_LINK"], hx(v))
mask = lambda m: "par %d %08x" % (P["INTERLOCKS_MASK"], m)
OFF, STANDBY, ON, INTERLOCK = 0, 3, 4, 20
time.sleep(0.5)
fw("par %d %s" % (P["V_PS_INTERLOCK_VAL"], hx(6)), "par %d %s" % (P["V_PS_SETPOINT_MAX"], hx(6)), "par %d %s" % (P["DC_LINK_LOW_INTERLOCK_VAL"], hx(5)),
   "reg %d %s" % (R["V_PS_SETPOINT"], hx(3.3)), vdc(6.02))
p = connect(A)
check(take(p), "the panel has the control")

def refused(state, control, text, *faults, undo=()):
    fw("state %d" % state, *faults); p.read(0.35)
    shown = "[ %s ]" % control in p.text()
    dialog, m = push(p, control)
    check(not shown and not dialog and m.startswith(control + " refused: " + text) and fw("get") == state, "%s in state %d: %s" % (control, state, m))
    fw(*undo)
refused(OFF, "STANDBY", "the ANA board", "ana 0", undo=["ana 1"])
refused(OFF, "STANDBY", "an ADC calibration runs", "cal 1", undo=["cal 0"])
refused(OFF, "STANDBY", "an interlock is active", "reg %d 14" % R["SUPERVISOR_STATE"], undo=["state 0"])
refused(STANDBY, "ON", "there are no valid ADC readings", "adc 0", undo=["adc 1"])
refused(STANDBY, "ON", "the DC link is 3.12 V. The minimum is 5.00 V.", vdc(3.12), undo=[vdc(6.02)])
refused(INTERLOCK, "ON", "an interlock is active")

# the ON dialog
def dialog():
    go(p, "ON"); p.send(b"\r"); ok = wait(p, lambda: p.focus() == "No"); p.read(0.1); return ok
fw("state 3"); p.read(0.3); check(dialog() and "3.300 V    The output goes to this value." in p.text() and "The minimum is 5.00 V." in p.text(), "the ON dialog shows the setpoint and the DC link")
print("\n".join(p.text().split("\n")[6:14]))
p.key(b"\x1b"); check(fw("get") == STANDBY and "Cancelled" in message(p), "Esc changes nothing")
W = R["WARNINGS"]; fw("reg %d 100" % W)
dialog(); fw(vdc(3.0)); check(wait(p, lambda: "ON refused" in message(p)) and "Switch the output" not in p.text(), "the dialog closes when the DC link goes low: " + message(p))
p.send(b"\x1b[C\r"); p.read(0.8); fw("get"); h.stdin.write("get\n"); h.stdin.flush(); r = h.stdout.readline().split()
check(r[0] == "3" and r[2] == "0x100", "the answer that comes too late does nothing (state, owner, warnings %s): %s" % (r, message(p))); fw(vdc(6.02)); p.read(1.2)
go(p, "ON")
dialog(); fw("owner 1"); wait(p, lambda: "took the control" in message(p)); p.key(b"\x1b[C\r", 0.5); check(fw("get") == STANDBY and "took the control" in message(p), "the dialog closes when another interface takes the control: " + message(p)); p.read(1.2)
p.key(b"\x1b", 0.3); go(p, "Take control"); p.send(b"\r"); wait(p, lambda: p.focus() == "No"); p.read(0.1); p.send(b"\x1b[C\r"); wait(p, lambda: "Release control" in p.text())
go(p, "ON"); p.send(b"\r\x1b[C\r"); p.read(0.6); check(fw("get") == STANDBY and p.focus() == "No", "keys in the same packet as Enter do not answer the dialog")
p.key(b"\x1b")
fw("reg %d %s" % (R["V_PS_SETPOINT"], hx(7))); dialog(); check("ABOVE THE TRIP LIMIT" in p.text(), "the dialog warns of a setpoint above the trip limit"); p.key(b"\x1b"); fw("reg %d %s" % (R["V_PS_SETPOINT"], hx(3.3)))
fw("reg %d 1" % R["WAVEFORM_MODE"], "reg %d %s" % (R["WAVEFORM_AMPLITUDE"], hx(.5)), "reg %d %s" % (R["WAVEFORM_OFFSET"], hx(3)), "reg %d %s" % (R["WAVEFORM_FREQUENCY"], hx(10)))
dialog(); check("sine 10.0 Hz" in p.text() and "2.500 to 3.500 V" in p.text(), "the dialog shows a waveform"); p.key(b"\x1b"); fw("reg %d 0" % R["WAVEFORM_MODE"])
m0 = 0xFFFFFFFF & ~(1 << 20); fw(mask(m0), vdc(1)); p.read(0.3); dialog(); check("The minimum is switched off." in p.text(), "the dialog tells that the DC link limit is off"); p.key(b"\x1b"); fw(mask(0xFFFFFFFF), vdc(6.02))

# results
d, m = push(p, "ON"); check(d and fw("get") == ON and m.startswith("ON done at"), m)
fw("cause 100000"); check(wait(p, lambda: "Interlock at" in message(p)) and "DC link low. The output is off." in message(p), "an interlock in ON: " + message(p))
d, m = push(p, "Reset"); check(fw("get") == INTERLOCK and m.startswith("Reset sent. An interlock is active: DC link low."), m)
fw("cause 0"); d, m = push(p, "Reset"); check(fw("get") == OFF and m.startswith("Reset done at"), m)
fw("state 0"); p.read(0.35); check("[ Soft interlock ]" in p.text() and "[ STANDBY ]" in p.text() and "[ ON ]" not in p.text(), "in OFF: the buttons Soft interlock and STANDBY are permitted, ON is not")
fw("reg %d 100" % R["WARNINGS"]); d, m = push(p, "Reset"); check(fw("get") == OFF and "Reset done" in m, "Reset in OFF: " + m)
fw("dead 1"); d, m = push(p, "STANDBY"); check(fw("get") == OFF and "no answer from the machine" in m and "refused" not in m and "Look at the state" in m, "a Machine task that does not act: " + m); fw("dead 0"); p.read(0.2); fw("state 0")
fw(mask(0xFFFFFFFF & ~(1 << 15))); d, m = push(p, "Soft interlock"); check(fw("get") == OFF and "Soft interlock NOT SET" in m and "INTERLOCKS_MASK" in m, m); fw(mask(0xFFFFFFFF))
# ON pushed many times while its condition comes and goes: only the dialog may send it
import threading
fw("state 3", "reg %d %s" % (R["V_PS_SETPOINT"], hx(3.3))); stop = False
def toggle():
    while not stop:
        for v in (3.0, 6.02):
            h.stdin.write(vdc(v) + "\n"); h.stdin.flush(); h.stdout.readline(); time.sleep(0.0007)
th = threading.Thread(target=toggle); th.start(); go(p, "ON"); end = time.time() + 12; n = 0
while time.time() < end: p.send(b"\r"); p.read(0.004); n += 1
stop = True; th.join(); p.read(0.4)
check(fw("get") == STANDBY, "%d times Enter on ON, never Yes, with a DC link that comes and goes: no ON" % n)
check(not p.unknown, "no unknown output bytes")
h.kill()
print("RESULT:", "FAIL" if t.bad else "PASS")
sys.exit(1 if t.bad else 0)
