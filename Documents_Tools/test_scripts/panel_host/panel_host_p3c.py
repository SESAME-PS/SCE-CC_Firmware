#!/usr/bin/env python3
"""panel_host_p3c.py HARNESS [PORT] : the pages of P3c with the values and events that only the PC harness can make."""
import struct, subprocess, sys, time
from pathlib import Path
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import panel_test as t
from panel_test import check, message, wait, UP, DOWN, RIGHT, ESC
port = int(sys.argv[2]) if len(sys.argv) > 2 else 2131
class A: ip = "127.0.0.1"; test = "p3c"; control = True; on = True; only = None
A.port, A.ds_port = port, port + 1
h = subprocess.Popen([sys.argv[1], str(port)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
R, P = t.words("registers"), t.words("parameters")
hx = lambda f: struct.pack(">f", f).hex()
def fw(*lines):
    for l in lines: h.stdin.write(l + "\n"); h.stdin.flush(); h.stdout.readline()
reg = lambda n, v: fw("reg %d %s" % (R[n], hx(v) if isinstance(v, float) else "%x" % v))
par = lambda n, v: fw("par %d %s" % (P[n], hx(v) if isinstance(v, float) else "%x" % v))
GOOD = dict(V_PS_SETPOINT=2., V_PS_INTERLOCK_VAL=5.5, V_PS_SETPOINT_MAX=5.5, I_PS_INTERLOCK_VAL=7.5, DC_LINK_LOW_WARNING_VAL=5.5, DC_LINK_HIGH_WARNING_VAL=6.5,
            DC_LINK_LOW_INTERLOCK_VAL=5., DC_LINK_HIGH_INTERLOCK_VAL=7., ANA_TEMP_WARNING_VAL=60., ANA_TEMP_INTERLOCK_VAL=70.)
def good():
    for n, v in GOOD.items(): par(n, v)
time.sleep(0.5); good(); reg("V_PS_SETPOINT", 2.); reg("V_DC_LINK", 6.02); reg("REGULATION_FREQUENCY", 1875.)
fw("set 0 Default bench", "set 1 " + "W" * 31)
s = t.Page(A, b"p", "PARAMETER SETS"); b, p = s.b, s.p
def page(letter, title): s.letter, s.title = letter, title; s.open()
done = lambda: (wait(p, lambda: "progress" not in message(p), 3), p.read(0.3), message(p))[-1]
row = lambda n: UP * 9 + DOWN * n

# parameter sets
page(b"p", "PARAMETER SETS")
check("W" * 31 in p.text() and "".join(p.grid[5])[79] == "│", "a name of 31 characters fits in the line")
s.enter(row(1)); check('"' + "W" * 31 + '"' in p.text() and "".join(p.grid[8])[68] == "│", "and in the dialog"); s.answer(False)
sel = b.u("PARAMS_SET"); fw("store 1"); s.enter(row(1)); s.answer(True); check("parameter flash does not answer" in message(p) and b.u("PARAMS_SET") == sel, "flash offline: " + message(p) + "; the selected set is as before")
fw("store 2"); s.enter(row(1)); s.answer(True); check("FAILED" in done(), message(p)); s.enter(RIGHT); s.answer(True); check("Save of set 2 FAILED" in done(), message(p))
fw("store 3"); s.open(); s.enter(row(1)); s.answer(True); check("older copy" in done(), message(p)); fw("store 0")
s.open(); s.enter(row(1)); fw("noset 1"); p.read(0.5); check("Load parameter set" not in p.text() and "set 2 is empty" in message(p), "the set becomes empty while the dialog is open: " + message(p))
p.key(RIGHT + b"\r", 0.4); check("set 2 is empty" in message(p), "a late answer is dropped"); time.sleep(1); fw("set 1 -")
s.open(); s.enter(row(0)); fw("cal 1"); p.read(0.5); check("Load parameter set" not in p.text() and "ADC calibration" in message(p), message(p)); fw("cal 0"); time.sleep(1)
s.enter(row(0)); fw("state 4"); p.read(0.5); check("the machine is in ON" in message(p), message(p)); fw("state 0"); time.sleep(1)
s.enter(row(0)); b.ask(5, 0, 1); p.read(0.5); check("Load parameter set" not in p.text() and "took the control" in message(p), message(p)); time.sleep(1.1); s.open()
s.enter(row(0) + RIGHT); p.key(RIGHT + b"\r\r", 0.12); check("in progress" in message(p), "a second Save at once: " + message(p)); done()
fw("refuse 1"); s.open(); s.enter(row(0)); s.answer(True); check("refused" in message(p), "the register write is refused: " + message(p)); fw("refuse 0")

# waveform
page(b"w", "WAVEFORM"); check("press" not in message(p), "the page is open")
w = lambda *v: [reg(n, x) for n, x in zip(t.WAVE, v)]
nan = float("nan")
for v, why in (((0, nan, 1., 1., 0.), "goes out of"), ((0, 1., nan, 1., 0.), "goes out of"), ((0, 1., 2., nan, 0.), "frequency"), ((0, 1., 2., -1., 0.), "frequency"),
               ((0, 1., 2., 468.8, 0.), "frequency"), ((0, -3., 2., 1., 0.), "goes out of")):
    w(*v); s.enter(row(5)); check(why in message(p) and "Start the waveform?" not in p.text() and b.u("WAVEFORM_MODE") == 0, "%s: %s" % (v, message(p)))
w(0, 1., 2., 468.7, 0.); s.enter(); check("468.7 Hz, 1.000 to 3.000 V" in p.text(), "468.7 Hz is the highest frequency of the loop of 1875 Hz")
reg("WAVEFORM_AMPLITUDE", 3.); p.read(0.5); check("Start the waveform?" not in p.text() and "goes out of" in message(p), "the waveform becomes bad while the dialog is open: " + message(p)); time.sleep(1)
s.edit(3, "468.8"); check("0.0 to 468.7 Hz" in message(p), message(p)); p.key(ESC)
p.key(row(1)); s.enter(); check(message(p).startswith("Amplitude: 3.000 V now. Nothing changes before Enter. / The range is"), "an open field has both message lines: " + message(p)); p.key(ESC)
reg("REGULATION_FREQUENCY", 0.); s.edit(3, "1000"); check(b.f("WAVEFORM_FREQUENCY") == 1000, "the loop rate is not known: 1000.0 Hz is the highest frequency"); reg("REGULATION_FREQUENCY", 1875.)
w(9, 0.5, 2., 1., 0.); p.read(0.5); check("off, the reference is the setpoint" in p.text() and "Start the waveform" in p.text(), "an unknown shape 9 counts as off, as on CM7"); w(0, 0.5, 2., 1., 0.)
p.key(row(0)); s.enter(); p.key(UP); fw("refuse 1"); s.enter(); check(b.u("WAVEFORM_MODE") == 0, "a shape for the next start writes nothing: " + message(p))
s.edit(1, "0.6"); check("refused the value" in message(p) and b.f("WAVEFORM_AMPLITUDE") == 0.5, message(p)); fw("refuse 0")
p.key(row(0)); s.enter(); before = b.u("WAVEFORM_MODE"); p.key(DOWN); p.key(ESC); check("cancelled" in message(p) and b.u("WAVEFORM_MODE") == before, "Esc leaves the shape as it was")
s.edit(1, "0.7"); check(abs(b.f("WAVEFORM_AMPLITUDE") - 0.7) < 1e-6, message(p))
s.enter(row(5)); s.answer(True); b.ask(5, 0, 1); p.read(0.5); check(b.u("WAVEFORM_MODE") != 0 and "Stop the waveform" in p.text(), "another interface takes the control: the waveform goes on"); s.enter(); check(b.u("WAVEFORM_MODE") != 0 and "not in control" in message(p), message(p))

# limits
page(b"l", "LIMITS")
par("V_PS_INTERLOCK_VAL", 5.5); reg("V_PS_SETPOINT", 1.); s.edit(1, "2.6"); check("the waveform goes to 2.700 V, above this limit" in message(p) and round(b.pf("V_PS_INTERLOCK_VAL"), 3) == 5.5, message(p)); p.key(ESC)
s.edit(1, "2.7"); check("Change the limit?" in p.text(), "2.7 V, the top of the waveform, is permitted"); reg("V_PS_SETPOINT", 3.); p.read(0.5)
check("Change the limit?" not in p.text() and "the setpoint is 3.000 V" in message(p), "the setpoint goes up while the dialog is open: " + message(p)); time.sleep(1); reg("V_PS_SETPOINT", 2.); reg("WAVEFORM_MODE", 0)
reg("V_PS_SETPOINT", nan); s.edit(1, "5"); check("Not sent" in message(p), "a setpoint that is not a number: " + message(p)); p.key(ESC); reg("V_PS_SETPOINT", 2.)
par("DC_LINK_LOW_WARNING_VAL", 0.); p.read(0.4); check("0 = OFF" in "".join(p.grid[7]), "a limit that is off shows it"); s.edit(3, "5.6"); check("Change the limit?" in p.text(), "a limit that is off has no place in the order"); s.answer(False)
s.edit(3, "6.5"); check("correct order" in message(p), "but the other limits have: " + message(p)); p.key(ESC)
s.edit(2, "5.5"); s.answer(True); check(b.pf("DC_LINK_LOW_WARNING_VAL") == 5.5, "a limit that is off can be switched on: " + message(p))
par("INTERLOCKS_MASK", 0xFFFFFFFF & ~2); p.read(0.4); check("DISABLED" in "".join(p.grid[5]) and "DISABLED" not in "".join(p.grid[6]), "INTERLOCKS_MASK: the line shows DISABLED"); par("INTERLOCKS_MASK", 0xFFFFFFFF)
fw("refuse 1"); s.edit(0, "3"); s.answer(True); check("refused the value" in message(p) and b.pf("I_PS_INTERLOCK_VAL") == 7.5, message(p)); fw("refuse 0")
s.edit(0, "3"); p.close(); time.sleep(0.5); s.p = p = t.connect(A); p.read(0.4); check("Change the limit?" not in p.text() and b.pf("I_PS_INTERLOCK_VAL") == 7.5, "the client leaves in the dialog: nothing is written")
s.open(); fw("adc 0"); p.read(0.5); check("THE ADC STOPPED" in p.text(), "old values are marked"); fw("adc 1")
fw("state 4"); s.edit(0, "3"); p.key(ESC); s.edit(0, "3"); fw("cause 100000"); p.read(0.6); check("Interlock" in message(p) and "DC link low" in message(p), "an interlock shows its message on this page: " + message(p)); s.answer(True); check(b.pf("I_PS_INTERLOCK_VAL") == 3, message(p)); fw("cause 0")
check(not p.unknown, "no unknown output bytes")
h.kill()
print("RESULT:", "FAIL" if t.bad else "PASS"); sys.exit(1 if t.bad else 0)
