#!/usr/bin/env python3
"""setpoint_limit.py PART ELF [SET] : the permitted range of the setpoint (REGRESSION P6).
  off         machine in OFF, the output stays off. Writes V_PS_SETPOINT above the maximum, below the
              minimum, infinite and not a number, at the two limits and in the range. Then it moves the
              limits (live, not saved) past the live setpoint, and permits a negative setpoint. After
              each step it reads the reference that the CM7 loop would use.
  load SET    CAUTION: writes the flash. Saves a set with a start setpoint above the maximum into the
              empty set SET, loads it, then loads the boot set again and saves its good values into SET.
  wave        CAUTION: the machine must be in ON (test build of ilk_test.patch, nothing connected to the
              output). A waveform goes out of the range at both ends; the reference must not.
ELF is the CM7 ELF file of the build on the board: the J-Link or the ST-LINK reads the reference with no halt.
On a firmware with no range (before spec ps_task), the maximum is V_PS_INTERLOCK_VAL and the minimum
is 0: a FAIL confirms the problem (T20). The script writes each changed value back.
Records: logs/mb_test_setpoint_<date>.txt. Exit 1 when a check fails."""
import glob, math, re, struct, subprocess, sys, tempfile, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
ARGS = sys.argv[1:]
if len(ARGS) < 2 or ARGS[0] not in ("off", "load", "wave") or (ARGS[0] == "load" and len(ARGS) < 3):
    sys.exit(__doc__)
sys.argv = ["mb_test.py", "setpoint"]   # the name of the record
import mb_test as mb                    # noqa: E402  (do not import ilk_test: it runs a test at the import)

JL = sorted(glob.glob("/opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.jlink.linux64_*/tools/bin/JLinkExe"))[-1]
VOUT_REF = 24                           # offset of vout_ref in buck_controller_t (controller.h)
WARNING = 1 << 19
WAVE = ("WAVEFORM_MODE", "WAVEFORM_AMPLITUDE", "WAVEFORM_OFFSET", "WAVEFORM_FREQUENCY")


def f2u(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def u2f(x):
    return struct.unpack("<f", struct.pack("<I", x))[0]


def symbol(elf, name):
    out = subprocess.run(["nm", elf], capture_output=True, text=True, check=True).stdout
    found = [int(line.split()[0], 16) for line in out.splitlines() if line.endswith(" " + name)]
    if len(found) != 1:
        sys.exit(f"{elf}: {len(found)} symbols {name}")
    return found[0]


REF = symbol(ARGS[1], "m_controller") + VOUT_REF
NEW = mb.tx(3, mb.PAR["V_PS_SETPOINT_MAX"])[0] > 0


def limits():
    return (mb.par_f("V_PS_SETPOINT_MIN"), mb.par_f("V_PS_SETPOINT_MAX")) if NEW else (0.0, mb.par_f("V_PS_INTERLOCK_VAL"))


def setpoint():
    return u2f(mb.reg("V_PS_SETPOINT"))


def references(n=1):
    """The reference in the CM7 controller, read n times with no halt: over the J-Link, or over the ST-LINK if no J-Link is there."""
    if "1366:" not in subprocess.run(["lsusb"], capture_output=True, text=True).stdout:
        cli = "/opt/stm32cubeprog/bin/STM32_Programmer_CLI"
        if n != 1:
            sys.exit("the part wave needs a J-Link; use stop_test.py range on a board with the ANA board")
        text = subprocess.run([cli, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "freq=4000", "-r32", hex(REF), "4"], capture_output=True, text=True).stdout
        found = re.search(r"0x%08X : ([0-9A-F]{8})" % REF, re.sub(r"\x1b\[[0-9;]*m", "", text), re.I)
        if not found:
            sys.exit("the ST-LINK gave no value")
        return [u2f(int(found[1], 16))]
    with tempfile.NamedTemporaryFile("w", suffix=".jlink") as f:
        f.write(f"mem32 0x{REF:08X} 1\nSleep 3\n" * n + "exit\n")
        f.flush()
        text = subprocess.run([JL, "-NoGui", "1", "-device", "STM32H747XI_M7", "-if", "SWD", "-speed", "4000", "-autoconnect", "1",
                               "-CommandFile", f.name], capture_output=True, text=True, timeout=40).stdout
    values = [u2f(int(x, 16)) for x in re.findall(r"^[0-9A-F]{8} = ([0-9A-F]{8})", text, re.M)]
    if len(values) != n:
        sys.exit(f"the J-Link gave {len(values)} of {n} values")
    return values


def show(text, ok):
    """Check the step, and that the reference of CM7 is in the range."""
    time.sleep(0.05)                    # CM4 and CM7 each need up to 10 ms
    low, high = limits()
    ref = references()[0]
    mb.check(f"{text}: register {setpoint():.3f} V, CM7 reference {ref:.3f} V, range {low:.3f} to {high:.3f} V, "
             f"WARNINGS 0x{mb.reg('WARNINGS'):X}", ok and low <= ref <= high)
    return ref


def write(value, accepted):
    before = setpoint()
    reply = mb.tx(2, mb.REG["V_PS_SETPOINT"], f2u(value))[0]
    ok = (reply > 0) == accepted and setpoint() == (u2f(f2u(value)) if accepted else before)
    show(f"write {value:g} V, reply {reply} ({'accepted' if accepted else 'refused'} is correct)", ok)


def part_off():
    start, (low, high) = setpoint(), limits()
    mb.check(f"machine in {mb.STATES.get(mb.state(), mb.state())}, the output is off", mb.state() in (0, 20))
    try:
        write((low + high) / 2, True)
        write(high + 1.0, False)
        write((low + high) / 2, True)
        write(low - 1.0, False)
        write((low + high) / 2, True)
        write(math.nan, False)
        write(math.inf, False)
        write(low, True)
        write(high, True)
        if NEW:
            mb.cmd(5)                   # clears the warnings
            show("before: no warning 19", mb.reg("WARNINGS") & WARNING == 0)
            mb.set_par_f("V_PS_SETPOINT_MAX", high - 1.0)
            ref = show("maximum 1 V below the live setpoint: warning 19", bool(mb_warning()))
            mb.check(f"the reference is the new maximum ({ref:.3f} V)", abs(ref - (high - 1.0)) < 1e-5)
            mb.set_par_f("V_PS_SETPOINT_MAX", high)
            show("maximum written back: the warning stays", bool(mb_warning()))
            mb.cmd(5)
            show("after the Reset: no warning 19", not mb_warning())
            mb.set_par_f("V_PS_SETPOINT_MIN", -2.0)
            write(-1.0, True)
            write(-2.5, False)
            mb.set_par_f("V_PS_SETPOINT_MIN", low)
            ref = show("minimum written back, the live setpoint is below it: warning 19", bool(mb_warning()))
            mb.check(f"the reference is the minimum ({ref:.3f} V)", abs(ref - low) < 1e-5)
    finally:
        if NEW:
            mb.set_par_f("V_PS_SETPOINT_MAX", high)
            mb.set_par_f("V_PS_SETPOINT_MIN", low)
        mb.tx(2, mb.REG["V_PS_SETPOINT"], f2u(start))
        mb.cmd(5)
    show("end: the start values are back", setpoint() == start and limits() == (low, high))


def mb_warning():
    time.sleep(0.05)
    return mb.reg("WARNINGS") & WARNING


def part_load(number):
    boot, start, high = mb.reg("PARAMS_SET_ACTIVE"), mb.par_f("V_PS_SETPOINT"), limits()[1]
    if mb.reg("PARAMS_SETS_VALID") >> number & 1:
        sys.exit(f"set {number} holds data: give an empty set")
    mb.check(f"machine in {mb.STATES.get(mb.state(), mb.state())}, boot set {boot}", mb.state() in (0, 20))
    mb.tx(2, mb.REG["PARAMS_SET"], number)
    try:
        mb.set_par_f("V_PS_SETPOINT", high + 1.0)
        mb.cmd(9)
        time.sleep(2)
        mb.set_par_f("V_PS_SETPOINT", start)
        mb.check(f"saved set {number} with the start setpoint {high + 1.0:.3f} V", mb.reg("PARAMS_SETS_VALID") >> number & 1 == 1)
        mb.cmd(5)
        mb.cmd(8)
        time.sleep(2)
        show(f"load of set {number}, active set {mb.reg('PARAMS_SET_ACTIVE')}: warning 19", bool(mb_warning()) or not NEW)
    finally:
        mb.tx(2, mb.REG["PARAMS_SET"], boot)
        mb.cmd(8)
        time.sleep(2)
        mb.cmd(5)
        # SET must not keep the bad value: save the good values of the boot set into it.
        if mb.par_f("V_PS_SETPOINT") == start:
            mb.tx(2, mb.REG["PARAMS_SET"], number)
            mb.cmd(9)
            time.sleep(2)
            mb.tx(2, mb.REG["PARAMS_SET"], boot)
    show("the boot set is loaded again", mb.reg("PARAMS_SET_ACTIVE") == boot and mb.par_f("V_PS_SETPOINT") == start)


def part_wave():
    low, high = limits()
    keep = {n: mb.reg(n) for n in WAVE}
    mb.check(f"machine in {mb.STATES.get(mb.state(), mb.state())}, the loop runs", mb.state() == 4)
    try:
        for name, value in (("WAVEFORM_AMPLITUDE", f2u((high - low) / 2 + 1.0)), ("WAVEFORM_OFFSET", f2u((low + high) / 2)),
                            ("WAVEFORM_FREQUENCY", f2u(7.0)), ("WAVEFORM_MODE", 1)):
            mb.tx(2, mb.REG[name], value)
        time.sleep(0.1)
        refs = references(200)
        mb.check(f"waveform 1 V past both limits: reference {min(refs):.3f} to {max(refs):.3f} V, range {low:.3f} to {high:.3f} V",
                 low <= min(refs) and max(refs) <= high and min(refs) < low + 0.1 and max(refs) > high - 0.1)
    finally:
        for name in WAVE:
            mb.tx(2, mb.REG[name], keep[name])


mb.tx(5, 0, 1)                             # the control interface
print(f"# setpoint_limit {ARGS[0]} {time.strftime('%Y-%m-%d %H:%M:%S')}, ELF {ARGS[1]}, "
      f"{'with' if NEW else 'WITHOUT'} the setpoint range")
{"off": part_off, "wave": part_wave, "load": lambda: part_load(int(ARGS[2]))}[ARGS[0]]()
print(f"{mb.fails} failure(s)")
sys.exit(1 if mb.fails else 0)
