#!/usr/bin/env python3
"""ps_state.py PART : PS_STATE and PS_STATUS of the PS task (spec ps_task, T3, T12; REGRESSION S9).
  show        print both registers and compare them with the state of the loop; no change on the board
  sim         CAUTION: switches the output on. Nothing must be connected to it. It needs the test build
              of ilk_test.patch (simulated readings) on a board without the ANA board. It tests each
              state and each status bit: ready, DC link too low, on, starting, limited, waveform, each
              fault in OFF and in ON, the Reset with the cause there and gone, and lost readings.
  real        CAUTION: switches the output on, up to the DC link voltage x 0.95. A board with the ANA board, the
              release build and real readings; no debugger. OFF, ON at 1 V, waveform, limited (setpoint above the
              DC link voltage, in small steps), over-voltage with a low live limit, Reset. It needs --on-approved.
sim: the J-Link writes the simulated readings with no halt. The masks of the interlocks 16 and 18, the
setpoint and the waveform registers are changed live (no Save) and written back.
On a firmware with no PS task, both registers are always 0: a FAIL confirms the problem (F3).
Records: logs/mb_test_ps_<date>.txt. Exit 1 when a check fails."""
import glob, struct, subprocess, sys, tempfile, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
PART = (sys.argv + [""])[1]
APPROVED = "--on-approved" in sys.argv
if PART not in ("show", "sim", "real") or (PART == "real" and not APPROVED):
    sys.exit(__doc__)
sys.argv = ["mb_test.py", "ps"]         # the name of the record
import mb_test as mb                    # noqa: E402  (do not import ilk_test: it runs a test at the import)

JL = sorted(glob.glob("/opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.jlink.linux64_*/tools/bin/JLinkExe"))[-1]
RUN, V_PS, NAN, DC, BLOCK = 0x2405FFF8, 0x2405FFF4, 0x2405FFF0, 0x2405FFEC, 0x2405FFE8     # ilk_test.patch
READINGS_ON, NAN_ON = 0x17E57001, 0x17E57002
STATES = {0: "NOT READY", 1: "READY", 2: "RUNNING", 3: "FAULT"}
BITS = {0: "loop", 1: "outputs", 2: "valid", 3: "starting", 4: "at setpoint", 5: "limited", 6: "duty min", 7: "duty max",
        8: "waveform", 9: "DC low", 21: "F signal", 16: "F V_PS", 17: "F I_PS", 18: "F invalid", 19: "F DC low", 20: "F DC high"}
NOT_READY, READY, ON, FAULT = 0, 1, 2, 3
ANA_AND_SETUP, WARNING, SIGNAL = (1 << 16) | (1 << 18), 1 << 20, 1 << 26
INTERLOCK = {16: 2, 17: 1, 18: 19, 19: 20, 20: 21, 21: 26}     # fault bit of PS_STATUS: number of its interlock
ANA_RANGE = 9                           # differential, +/-10 V: the wiring of the ANA board (misc_issues M28)
KEEP = ("V_PS_SETPOINT", "WAVEFORM_MODE", "WAVEFORM_AMPLITUDE", "WAVEFORM_OFFSET", "WAVEFORM_FREQUENCY")


def write(*pairs, wait=0.3):
    """Write 32-bit words over the J-Link; then wait for the filter and both cores."""
    with tempfile.NamedTemporaryFile("w", suffix=".jlink") as f:
        f.write("".join(f"w4 0x{a:08X} 0x{v & 0xFFFFFFFF:08X}\n" for a, v in pairs) + "exit\n")
        f.flush()
        r = subprocess.run([JL, "-NoGui", "1", "-device", "STM32H747XI_M7", "-if", "SWD", "-speed", "4000", "-autoconnect", "1",
                            "-CommandFile", f.name], capture_output=True, text=True, timeout=40)
    if r.stdout.count("Writing ") < len(pairs):
        print(r.stdout[-600:])
        sys.exit("the J-Link did not write")
    time.sleep(wait)


def counts(volts):
    return round(volts * 262144 / 20) & 0x3FFFF      # +/-10 V range


def setpoint(volts):
    mb.tx(2, mb.REG["V_PS_SETPOINT"], struct.unpack("<I", struct.pack("<f", volts))[0])


def text():
    state, status = mb.reg("PS_STATE"), mb.reg("PS_STATUS")
    names = [n for b, n in BITS.items() if status >> b & 1]
    return state, status, (f"{STATES.get(state, state)}, 0x{status:X} ({', '.join(names) or 'no bits'}); machine "
                           f"{mb.STATES.get(mb.state(), mb.state())}, INTERLOCKS 0x{mb.reg('INTERLOCKS'):X}, WARNINGS 0x{mb.reg('WARNINGS'):X}")


def seen(what, state, on=(), off=()):
    """Check the state, the bits that must be set (`on`), and the bits that must be clear (`off`)."""
    now, status, line = text()
    ok = now == state and all(status >> b & 1 for b in on) and not any(status >> b & 1 for b in off)
    mb.check(f"{what}: {line}", ok)


def reset():
    mb.cmd(5)
    time.sleep(0.2)


def to_on(wait=0.3):
    ok = mb.cmd(2) == 0 and mb.cmd(3) == 0      # 0 = accepted, below 0 = refused
    time.sleep(wait)
    return ok


def part_show():
    state, status, line = text()
    loop = status & 1 == 1
    mb.check(f"{line}; loop {'on' if loop else 'off'}",
             (state == ON) == (loop and status >> 16 == 0) and state in STATES)


def reg_f(name):
    return struct.unpack("<f", struct.pack("<I", mb.tx(1, mb.REG[name])[2]))[0]


def waveform(on, offset=2.0, amplitude=0.5, hz=250.0):
    for name, value in (("WAVEFORM_AMPLITUDE", amplitude), ("WAVEFORM_OFFSET", offset), ("WAVEFORM_FREQUENCY", hz)):
        mb.tx(2, mb.REG[name], struct.unpack("<I", struct.pack("<f", value))[0])
    mb.tx(2, mb.REG["WAVEFORM_MODE"], 1 if on else 0)
    time.sleep(0.3)


def part_real():
    faults = (16, 17, 18, 19, 20, 21)
    dc, zero = reg_f("V_DC_LINK"), reg_f("V_PS_MEAS")
    ranges = [mb.reg("ADC_RANGE_APPLIED", i) for i in (0, 1)]
    print(f"V_DC_LINK {dc:.3f} V, V_PS_MEAS {zero:.4f} V, range codes {ranges}, KP {mb.par_f('KP')}, KI {mb.par_f('KI')}")
    if mb.state() != 0 or mb.reg("INTERLOCKS") or ranges != [ANA_RANGE] * 2 or abs(zero) > 0.05 or not 5.1 < dc < 6.2:
        sys.exit("no ON: the board must be in OFF with no interlock, a correct ADC range, V_PS near 0 V and a DC link of 5.1 to 6.2 V")
    reset()
    seen("OFF", READY, on=(2,), off=(0, 1, 3, 4, 5, 8, 9, *faults))
    setpoint(1.0)
    mb.cmd(2)
    seen("STANDBY", READY, on=(2,), off=(0, 1, *faults))
    mb.cmd(3)
    seen("ON at 1 V", ON, on=(0, 1, 2, 4), off=(3, 5, 6, 7, 8, *faults))
    waveform(True)
    seen("ON with a waveform", ON, on=(0, 1, 8), off=(3, 4, 5, *faults))
    waveform(False)
    # T12: small steps, because a large step makes the output filter ring (S1, T18).
    for v in (1.5, 2.0, 2.5, 3.0, 3.5, 4.0, 4.5, 4.8):
        setpoint(v)
        time.sleep(0.1)
    seen("ON at 4.8 V", ON, on=(0, 1, 4), off=(3, 5, *faults))
    mb.check("no warning 20 yet", mb.reg("WARNINGS") & WARNING == 0)
    setpoint(min(dc + 0.1, 5.99))
    time.sleep(0.4)
    seen("setpoint above the DC link, after 0.4 s", ON, on=(0, 1, 5, 7), off=(4, *faults))
    mb.check("no warning 20 yet", mb.reg("WARNINGS") & WARNING == 0)
    time.sleep(1.0)
    seen("the same after 1.4 s", ON, on=(0, 1, 5, 7), off=(4, *faults))
    mb.check("warning 20 is set, no interlock", mb.reg("WARNINGS") & WARNING != 0 and mb.reg("INTERLOCKS") == 0)
    for v in (4.5, 4.0, 3.5, 3.0, 2.5, 2.0, 1.5, 1.0):
        setpoint(v)
        time.sleep(0.1)
    seen("back at 1 V", ON, on=(0, 1, 4), off=(3, 5, *faults))
    mb.check("warning 20 stays until the Reset", mb.reg("WARNINGS") & WARNING != 0)
    # An over-voltage fault from a live limit, then the Reset with the cause gone.
    limit = mb.tx(3, mb.PAR["V_PS_INTERLOCK_VAL"])[2]
    try:
        mb.set_par_f("V_PS_INTERLOCK_VAL", 0.8)
        time.sleep(0.3)
        seen("over-voltage limit 0.8 V in ON", FAULT, on=(16,), off=(0, 1))
        mb.check("INTERLOCK with interlock 2", mb.state() == 20 and mb.reg("FIRST_INTERLOCK") == 4)
    finally:
        mb.tx(4, mb.PAR["V_PS_INTERLOCK_VAL"], limit)
    seen("the cause is gone, no Reset", FAULT, on=(16,), off=(0, 1))
    reset()
    seen("after the Reset", READY, on=(2,), off=(0, 1, *faults))
    mb.check("OFF, no automatic start, warning 20 cleared", mb.state() == 0 and mb.reg("WARNINGS") & WARNING == 0)


def part_sim(mask):
    faults = (16, 17, 18, 19, 20, 21)
    # Interlock 26 is off here: a simulated V_PS never agrees with the duty. The last part tests it.
    # Ready and not ready, the loop is off.
    setpoint(1.0)
    write((V_PS, counts(1.0)), (DC, counts(6.0)), (BLOCK, 0), (NAN, 0), (RUN, READINGS_ON), wait=0.5)
    reset()
    seen("OFF, good readings", READY, on=(2,), off=(0, 1, 9, *faults))
    write((DC, counts(4.0)))
    seen("OFF, DC link 4 V", NOT_READY, on=(2, 9), off=(0, 1, *faults))
    write((DC, counts(6.0)))
    seen("OFF, DC link back", READY, off=(9,))

    # On, at the setpoint.
    mb.check("STANDBY and ON accepted", to_on())
    seen("ON at the setpoint", ON, on=(0, 1, 2, 4), off=(3, 5, 7, 8, *faults))
    # T12: a setpoint that the output does not reach. The warning comes after V_PS_LIMITED_TIME (1 s).
    setpoint(3.0)
    time.sleep(0.4)
    seen("setpoint 3 V, output 1 V, after 0.4 s", ON, on=(0, 5, 7), off=(4, *faults))
    mb.check("no warning 20 yet", mb.reg("WARNINGS") & WARNING == 0)
    time.sleep(1.2)
    seen("the same after 1.6 s: still ON", ON, on=(0, 5, 7))
    mb.check("warning 20 is set", mb.reg("WARNINGS") & WARNING != 0)
    setpoint(1.0)

    # A start with no output voltage.
    mb.cmd(2)
    seen("STANDBY", READY, off=(0, 1, 3, 4, 5))
    reset()
    write((V_PS, counts(0.0)))
    mb.cmd(3)                           # it waits 0.3 s
    seen("start with an output of 0 V, after 0.3 s", ON, on=(0, 3), off=(4, 5))
    time.sleep(1.2)
    seen("the same after 1.5 s", ON, on=(0, 5), off=(3, 4))
    mb.check("warning 20 is set", mb.reg("WARNINGS") & WARNING != 0)
    mb.cmd(2)
    write((V_PS, counts(1.0)))

    # A waveform: no judgement of the setpoint.
    mb.cmd(3)
    mb.tx(2, mb.REG["WAVEFORM_AMPLITUDE"], struct.unpack("<I", struct.pack("<f", 0.5))[0])
    mb.tx(2, mb.REG["WAVEFORM_OFFSET"], struct.unpack("<I", struct.pack("<f", 1.0))[0])
    mb.tx(2, mb.REG["WAVEFORM_FREQUENCY"], struct.unpack("<I", struct.pack("<f", 10.0))[0])
    mb.tx(2, mb.REG["WAVEFORM_MODE"], 1)
    time.sleep(0.3)
    seen("ON with a waveform", ON, on=(0, 8), off=(3, 4, 5, *faults))
    mb.tx(2, mb.REG["WAVEFORM_MODE"], 0)

    # Faults in ON: the loop stops, and the state stays until the Reset. The setpoint and V_PS are 1 V.
    for what, bad, good, bit in (("over-voltage 8 V", (V_PS, counts(8.0)), (V_PS, counts(1.0)), 16),
                                 ("DC link 4 V", (DC, counts(4.0)), (DC, counts(6.0)), 19),
                                 ("DC link 8 V", (DC, counts(8.0)), (DC, counts(6.0)), 20),
                                 ("V_PS not a number", (NAN, NAN_ON), (NAN, 0), 18)):
        mb.cmd(1)
        reset()
        mb.check(f"ON before: {what}", to_on() and mb.reg("PS_STATE") == ON)
        write(bad)
        seen(f"{what} in ON", FAULT, on=(bit,), off=(0, 1))
        mb.check(f"the machine is in INTERLOCK, first interlock {INTERLOCK[bit]}",
                 mb.state() == 20 and mb.reg("FIRST_INTERLOCK") == 1 << INTERLOCK[bit])
        if bit != 19:                   # a low DC link is a fault only in ON
            reset()
            seen("Reset with the cause still there", FAULT, on=(bit,))
        write(good)
        seen("the cause is gone, no Reset", FAULT if bit != 19 else mb.reg("PS_STATE"), on=(bit,), off=(0, 1))
        reset()
        seen("after the Reset", READY, on=(2,), off=faults)
        mb.check("the machine is in OFF, no automatic start", mb.state() == 0)

    # Both directions (PT18).
    write((V_PS, counts(-8.0)))
    seen("V_PS -8 V in OFF", FAULT, on=(16,), off=(0, 1))
    mb.check("interlock 2", mb.reg("FIRST_INTERLOCK") == 1 << 2)
    write((V_PS, counts(1.0)))
    reset()
    seen("after the Reset", READY, off=faults)

    # T6: the lost signals. First the case that the check cannot see (R12): a V_PS that is exactly the setpoint.
    mb.tx(4, mb.PAR["INTERLOCKS_MASK"], mask & ~ANA_AND_SETUP)
    mb.check("interlock 26 in force: ON accepted", to_on())
    time.sleep(1.0)
    seen("V_PS stays at 1 V = the setpoint", ON, on=(0,), off=faults)
    setpoint(3.0)
    time.sleep(0.3)
    seen("V_PS stays at 1 V, setpoint 3 V", FAULT, on=(21,), off=(0, 1))
    mb.check("interlock 26", mb.reg("FIRST_INTERLOCK") == SIGNAL)
    setpoint(1.0)
    write((V_PS, counts(0.0)))
    reset()
    seen("Reset, V_PS 0 V", READY, off=faults)
    mb.cmd(2)
    mb.cmd(3)
    time.sleep(0.3)
    seen("ON with V_PS shorted to 0 V", FAULT, on=(21,), off=(0, 1))
    mb.check("interlock 26", mb.reg("FIRST_INTERLOCK") == SIGNAL)
    write((V_PS, counts(1.0)))
    reset()
    seen("after the Reset", READY, off=faults)

    write((RUN, 0), wait=0.5)
    seen("readings stopped", NOT_READY, off=(0, 1, 2, *faults))


mb.tx(5, 0, 1)                             # the control interface
print(f"# ps_state {PART} {time.strftime('%Y-%m-%d %H:%M:%S')}")
if PART == "show":
    part_show()
elif PART == "real":
    keep = {n: mb.reg(n) for n in KEEP}
    try:
        part_real()
    finally:
        mb.tx(5, 0, 1)
        mb.cmd(1)
        for name, value in keep.items():
            mb.tx(2, mb.REG[name], value)
    mb.check("OFF, values written back: " + mb.line(), mb.state() == 0 and all(mb.reg(n) == v for n, v in keep.items()))
else:
    mask = mb.tx(3, mb.PAR["INTERLOCKS_MASK"])[2]
    keep = {n: mb.reg(n) for n in KEEP}
    try:
        mb.tx(4, mb.PAR["INTERLOCKS_MASK"], mask & ~(ANA_AND_SETUP | SIGNAL))
        part_sim(mask)
    finally:
        # Always: the machine off, the simulation off, the values back.
        mb.tx(5, 0, 1)
        mb.cmd(1)
        for name, value in keep.items():
            mb.tx(2, mb.REG[name], value)
        write((BLOCK, 0), (NAN, 0), (RUN, 0))
        mb.tx(4, mb.PAR["INTERLOCKS_MASK"], mask)
    mb.check("values written back", mb.tx(3, mb.PAR["INTERLOCKS_MASK"])[2] == mask and
             all(mb.reg(n) == v for n, v in keep.items()))
print(f"{mb.fails} failure(s)")
sys.exit(1 if mb.fails else 0)
