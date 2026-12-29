#!/usr/bin/env python3
"""a4_short.py check|run CM7.elf NAME : short A4 measurement (REGRESSION A4), ST-LINK, below 10 s in ON.

  check  output off: print the state, the setpoint and the parameters, and check the V_PS wire. No ON.
  run    the same checks, then ON at 1.0 V (live, not saved), 4 s of measurement, OFF.
Needs the profiling build of a4_prof.patch (git apply, build, git apply -R), with g_prof_cls[3] and g_a4_*: loop off,
loop on without regulation, regulation sample. So the loop share does not change the means.
CAUTION: "run" switches the output on.
The script gives OFF if V_PS is 0.2 V above the setpoint, if the duty does not agree with V_PS (open V_PS
wire), at an interlock, at an error, and after 9.5 s.
Run it from the spec folder. Record: logs/mb_test_a4_<date>.txt."""
import glob, os, re, struct, subprocess, sys, time
from pathlib import Path
if len(sys.argv) != 4 or sys.argv[1] not in ("check", "run"):
    sys.exit(__doc__)
MODE, ELF, NAME = sys.argv[1:4]
SETPOINT, MEASURE, LIMIT = 1.0, 4.0, 9.5
T = next(p for p in Path(__file__).resolve().parents if p.name == "Documents_Tools")
sys.path.insert(0, str(T / "test_scripts"))
sys.argv = ["mb_test.py", "a4"]
import mb_test as mb                  # noqa: E402

CLI = os.environ.get("STM32_PROG") or (glob.glob("/opt/stm32cubeprog/bin/STM32_Programmer_CLI")
      + glob.glob("/opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI"))[0]
NM = glob.glob("/opt/st/stm32cubeide_*/plugins/*gnu-tools-for-stm32.14.3*/tools/bin/arm-none-eabi-nm")[0]
SYM = {f[2]: int(f[0], 16) for f in (x.split() for x in subprocess.run(
    [NM, ELF], capture_output=True, text=True).stdout.splitlines()) if len(f) == 3}
CNT = ("g_a4_checks", "g_a4_deficit", "g_a4_surplus", "g_a4_cnt_min", "g_a4_cnt_max")
CLS, WORDS = SYM["g_prof_cls"], 12          # count,last,max,pad,sum_lo,sum_hi,elapsed_last,elapsed_max,...
t_on = None


def rf(name):
    return struct.unpack("<f", struct.pack("<I", mb.tx(1, mb.REG[name])[2]))[0]


def off(why):
    mb.cmd(1)
    sys.exit(f"STOP, output off: {why}: {mb.line()}")


def guard():
    """In ON: OFF at once if a value is not as expected."""
    if t_on is None:
        return
    v, duty, link, s = rf("V_PS_MEAS"), rf("PWM_DUTY"), rf("V_DC_LINK"), time.time() - t_on
    if v > SETPOINT + 0.2:
        off(f"V_PS {v:.3f} V")
    if mb.state() != 4:
        off("not in ON")
    if s > LIMIT:
        off(f"{s:.1f} s in ON")
    if s > 0.3 and (abs(v - SETPOINT) > 0.1 or abs(duty - SETPOINT / link) > 0.1):
        off(f"V_PS {v:.3f} V, duty {duty:.3f}, DC link {link:.2f} V do not agree")


def swd(*args):
    """One programmer call with no halt; guard() runs all the time. Returns the words that -r32 read."""
    p = subprocess.Popen([CLI, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "freq=4000", *args],
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    while p.poll() is None:
        guard()
        time.sleep(0.01)
    text = re.sub(r"\x1b\[[0-9;]*m", "", p.stdout.read())
    if p.returncode or "Error" in text:
        raise RuntimeError(text[-300:])
    return [int(x, 16) for m in re.findall(r"0x[0-9A-Fa-f]{8} :((?: [0-9A-Fa-f]{8})+)", text) for x in m.split()]


def read():
    v = swd("-r32", hex(CLS), str(WORDS * 12), *[a for n in CNT for a in ("-r32", hex(SYM[n]), "4")])
    if len(v) != WORDS * 3 + 5:
        raise RuntimeError(f"{len(v)} words read")
    return v


link, v0 = rf("V_DC_LINK"), rf("V_PS_MEAS")
start = mb.tx(1, mb.REG["V_PS_SETPOINT"])[2]     # raw word, written back at the end
print(f"{NAME}: setpoint {rf('V_PS_SETPOINT'):.3f} V, V_PS {v0:.4f} V, DC link {link:.3f} V, warnings 0x{mb.reg('WARNINGS'):X}")
print("  V_PS limit %.2f V, DC link limits %.2f to %.2f V, M %d, active set %d" % (
    mb.par_f("V_PS_INTERLOCK_VAL"), mb.par_f("DC_LINK_LOW_INTERLOCK_VAL"), mb.par_f("DC_LINK_HIGH_INTERLOCK_VAL"),
    mb.tx(3, mb.PAR["REGULATION_FREQ_DIVIDER"])[2], mb.reg("PARAMS_SET_ACTIVE") + 1))
mb.check("machine in OFF, no interlock: " + mb.line(), mb.state() == 0 and mb.reg("INTERLOCKS") == 0)
mb.check(f"V_PS wire: {v0:.4f} V in OFF (an open input reads 1.1 to 1.5 V)", abs(v0) < 0.1)
mb.check(f"DC link {link:.2f} V is 5.5 to 6.5 V", 5.5 < link < 6.5)
mb.check("SWD read", len(read()) == WORDS * 3 + 5)
if mb.fails or MODE == "check":
    sys.exit(1 if mb.fails else 0)
try:
    mb.tx(5, 0, 1)
    mb.tx(2, mb.REG["V_PS_SETPOINT"], struct.unpack("<I", struct.pack("<f", SETPOINT))[0])
    mb.check(f"setpoint {rf('V_PS_SETPOINT'):.3f} V", abs(rf("V_PS_SETPOINT") - SETPOINT) < 1e-4)
    if mb.fails or mb.cmd(2) < 0:
        off("no STANDBY or a wrong setpoint")
    t_on = time.time()
    mb.tx(5, 0, 1)
    mb.tx(0, 3)
    while time.time() - t_on < 0.5:       # the start: check the voltage at the full rate
        if rf("V_PS_MEAS") > SETPOINT + 0.2:
            off("V_PS too high at the start")
    # No clear: the ST-LINK checks each write, and a live maximum changes at once. The board starts
    # new after the flash, so the maximum values of the loop are the values of this run.
    a, t0 = read(), time.time()
    while time.time() - t0 < MEASURE:
        guard()
        time.sleep(0.01)
    b = read()
    mb.check(f"in ON at the end: V_PS {rf('V_PS_MEAS'):.4f} V, duty {rf('PWM_DUTY'):.4f}, {mb.line()}", mb.state() == 4)
finally:
    for _ in range(3):                    # a lost UDP reply must not prevent OFF
        try:
            mb.cmd(1)
            break
        except OSError:
            pass
    # Only with the loop off: the start setpoint can be higher than the test value.
    if mb.state() != 4:
        mb.tx(5, 0, 1)
        mb.tx(2, mb.REG["V_PS_SETPOINT"], start)
    mb.check(f"start setpoint written back: {rf('V_PS_SETPOINT'):.3f} V", mb.tx(1, mb.REG["V_PS_SETPOINT"])[2] == start)
    print(f"  output on for {time.time() - t_on if t_on else 0:.1f} s")
rows = []
for k in range(3):
    x, y = a[WORDS * k:WORDS * (k + 1)], b[WORDS * k:WORDS * (k + 1)]
    rows.append(((y[0] - x[0]) & 0xFFFFFFFF, (y[4] | y[5] << 32) - (x[4] | x[5] << 32), y[2]))
n = sum(x[0] for x in rows)
print(f"{NAME}: cycles of one ADC interrupt; the loop ran in {100 * rows[2][0] / n:.1f} % of {n} samples")
for name, (count, total, worst) in zip(("loop off", "loop on, no regulation", "regulation sample"), rows):
    print(f"  {name:24} count {count:7d}  mean {total / count if count else 0:7.1f}  worst {worst:5d}")
q = [y - x for x, y in zip(a[WORDS * 3:], b[WORDS * 3:])][:3]
print("  checks %d, missing periods %d, surplus periods %d; PWM timer count at the check %d to %d (since the start)" % (*q, *b[-2:]))
mb.check("in OFF: " + mb.line(), mb.state() == 0)
sys.exit(1 if mb.fails else 0)
