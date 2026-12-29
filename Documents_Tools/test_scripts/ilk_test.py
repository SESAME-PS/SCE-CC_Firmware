#!/usr/bin/env python3
"""ilk_test.py PART [ARG] : interlock tests on a board without the ANA board (REGRESSION S7, S8).
  v3          stopped readings, over-voltage and not a number, in OFF and in ON
  v4 ELF      DC link and temperature limits, a stop of each core (ELF = the CM4 ELF of the build)
  time        time from the stop of a core to the outputs off (three cases, 5 times each)
  hold SEC    the loop stays in ON for SEC seconds with no interlock and no new warning
  panel [N]   control panel (port 22030): N lost sessions (default 45) in ON with the control, a client
              that does not read, and the key Q (spec tcp_control_panel, TP8)
  before      on a master before interlock_review: PASS = the problem is confirmed.
              After it the board stays in INTERLOCK: flash or reset it.
  boots N     release build, no J-Link use: N restarts (command 255), then N Resets, then the ADC
              configuration (18). Pass: only the interlocks 16-18 and warning 8 of the missing board.
  boots N ana the same on a board with the ANA board. Pass: no interlock and no warning.
  defaults    build with ILK_TEST_DEFAULTS 1: interlock 25, warnings 6 and 13, one Reset accepts.

All parts but boots need the test build: git apply Documents_Tools/test_scripts/ilk_test.patch, build,
then git apply -R. The patch gives simulated ADC readings at 1 kHz; its comment in
application_config.h gives the control words. The J-Link writes them and reads HRTIM OENR with no halt.
The masks of the interlocks 16 and 18 are off during the test (live, not saved), then written back.
CAUTION: all parts but boots and defaults switch the output on. Nothing must be connected to the output.
Run it from the spec folder. Records: logs/mb_test_ilk_<date>.txt. Exit 1 when a check fails.
The records of interlock_review of 2026-12-24 and 2026-12-25 come from its earlier name, ilk_v3.py."""
import glob, os, re, socket, struct, subprocess, sys, tempfile, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
PART, ARG, OPT = (sys.argv + [""] * 3)[1:4]
if PART not in ("before", "v3", "v4", "time", "hold", "panel", "boots", "defaults") or \
        (PART in ("v4", "hold", "boots") and not ARG):
    sys.exit(__doc__)
sys.argv = ["mb_test.py", "ilk"]      # the name of the record
import mb_test as mb                  # noqa: E402  (its Tee writes logs/mb_test_ilk_<date>.txt)
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402

JL = sorted(glob.glob("/opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.jlink.linux64_*/tools/bin/JLinkExe"))[-1]
RUN, COUNTS, NAN, VIN, BLOCK = 0x2405FFF8, 0x2405FFF4, 0x2405FFF0, 0x2405FFEC, 0x2405FFE8
OWNER_INDEX = 2
OENR, RTC_SSR = 0x40017794, 0x58004028
# A simulated V_PS never agrees with the duty, so the check of interlock 26 is off here (spec ps_task).
SIGNAL = 1 << 26
ANA, STOPPED, SETUP, INVALID, V_PS = 1 << 16, 1 << 17, 1 << 18, 1 << 19, 1 << 2


def jlink(*lines, core="M7"):
    """Run J-Link commands with no halt; return the words that mem32 read."""
    with tempfile.NamedTemporaryFile("w", suffix=".jlink") as f:
        f.write("\n".join([*lines, "exit"]) + "\n")
        f.flush()
        t = subprocess.run([JL, "-NoGui", "1", "-device", "STM32H747XI_" + core, "-if", "SWD", "-speed", "4000",
                            "-autoconnect", "1", "-CommandFile", f.name], capture_output=True, text=True, timeout=40).stdout
    return [int(x, 16) for x in re.findall(r"^[0-9A-F]{8} = ([0-9A-F]{8})", t, re.M)]


def w(addr, value):
    return f"w4 0x{addr:08X} 0x{value & 0xFFFFFFFF:08X}"


def r(addr):
    return f"mem32 0x{addr:08X} 1"


def counts(volts):
    return round(volts * 262144 / 20) & 0x3FFFF      # +/-10 V range


def seen(text, il, loop, oenr=None):
    st = mb.state()
    now, first = mb.reg("INTERLOCKS"), mb.reg("FIRST_INTERLOCK")
    ok = (now & il == il if il else now == 0) and bool(mb.loop_on()) == bool(loop)
    ok = ok and (st == 20 if il else st == 4)
    if oenr is not None:
        ok = ok and (oenr & 3 != 0) == bool(loop)
        text += f", OENR 0x{oenr:X}"
    mb.check(f"{text}: {mb.STATES.get(st, st)}, INTERLOCKS 0x{now:X}, FIRST 0x{first:X}, "
             f"loop {mb.loop_on()}, V_PS {mb.reg('V_PS_MEAS'):.3f}", ok)


def to_on():
    mb.cmd(5)
    ok = mb.go(4)
    seen("ON with readings", 0, 3, jlink(r(OENR))[0])
    return ok


def vin(volts):
    """Simulated DC link; wait for the feedback filter and the Supervisor."""
    jlink(w(VIN, counts(volts)))
    time.sleep(0.3)


def warn(bit):
    return mb.reg("WARNINGS") >> bit & 1


def back_to_on(text):
    """The cause is gone: Reset, then ON must work again."""
    mb.cmd(5)
    time.sleep(0.3)
    mb.check(f"{text}: Reset -> " + mb.line(), mb.state() == 0 and mb.reg("INTERLOCKS") == 0)
    return to_on()


def test_before():
    mb.cmd(5)
    # IR5: the value of the loop does not change in OFF.
    v = mb.reg("V_PS_MEAS")
    mb.check(f"IR5 before: OFF, 1 V at the input, V_PS_MEAS {v:.3f} V (not live)", abs(v - 1.0) > 0.05)
    # T7: 8 V in OFF.
    jlink(w(COUNTS, counts(8.0)))
    time.sleep(0.5)
    mb.check("T7 before: 8 V in OFF, limit 6 V, no interlock: " + mb.line(), mb.reg("INTERLOCKS") == 0)
    jlink(w(COUNTS, counts(1.0)))
    time.sleep(0.3)
    # T5: the readings stop in ON.
    if not to_on():
        return
    o = jlink(w(RUN, 0), "Sleep 500", r(OENR))[0]
    mb.check(f"T5 before: readings stopped 0.5 s in ON, OENR 0x{o:X} (outputs on): {mb.line()}",
             o & 3 != 0 and mb.state() == 4 and mb.reg("INTERLOCKS") == 0)
    jlink(w(RUN, 0x17E57001))
    time.sleep(0.3)
    # N2: over-voltage in ON, then the voltage goes away. The old value stays.
    jlink(w(COUNTS, counts(8.0)))
    time.sleep(0.3)
    seen("8 V in ON", V_PS, 0, jlink(r(OENR))[0])
    jlink(w(COUNTS, counts(1.0)))
    time.sleep(0.5)
    mb.cmd(5)
    mb.check(f"N2 before: 1 V again, V_PS_MEAS {mb.reg('V_PS_MEAS'):.3f} V, the Reset does not work: {mb.line()}",
             mb.state() == 20 and mb.reg("INTERLOCKS") & V_PS)


def test_v4():
    LOW, HIGH, TEMP, CM7, CM4 = (1 << b for b in range(20, 25))

    # IR7: DC link, normal value 6 V. Defaults: 5.0 / 5.5 / 6.5 / 7.0 V.
    mb.cmd(5)
    if not to_on():
        return
    mb.check("DC link 6 V in ON: no DC link warning", not (warn(15) or warn(16)))
    vin(6.7)
    mb.check(f"DC link 6.7 V: warning 16, still ON: {mb.line()}", warn(16) and mb.state() == 4)
    vin(7.2)
    seen("DC link 7.2 V", HIGH, 0, jlink(r(OENR))[0])
    vin(6.0)
    back_to_on("DC link high is gone")
    vin(5.3)
    mb.check(f"DC link 5.3 V: warning 15, still ON: {mb.line()}", warn(15) and mb.state() == 4)
    vin(4.8)
    seen("DC link 4.8 V in ON", LOW, 0, jlink(r(OENR))[0])
    mb.cmd(5)
    time.sleep(0.3)
    mb.check("DC link 4.8 V in OFF: no interlock: " + mb.line(), mb.state() == 0 and mb.reg("INTERLOCKS") == 0)
    mb.check("DC link 4.8 V: STANDBY accepted", mb.cmd(2) == 0 and mb.state() == 3)
    mb.check("DC link 4.8 V: ON refused", mb.cmd(3) < 0 and mb.state() == 3)
    mb.cmd(1)
    vin(6.0)

    # IR7: temperature. No sensor here, so write the register (NaN again within 1 s).
    nm = glob.glob("/opt/st/stm32cubeide_*/plugins/*gnu-tools-for-stm32.14.3*/tools/bin/arm-none-eabi-nm")[0]
    regs = [int(x.split()[0], 16) for x in subprocess.run([nm, ARG], capture_output=True, text=True).stdout.splitlines()
            if x.split()[-1] == "REGS"][0]
    temp = regs + 4 * mb.REG["ANA_TEMPERATURE"]
    f = lambda x: struct.unpack("<I", struct.pack("<f", x))[0]
    mb.cmd(5)
    jlink(w(temp, f(65.0)), "Sleep 50", core="M4")
    mb.check(f"65 degC: warning 17, no interlock: {mb.line()}", warn(17) and mb.reg("INTERLOCKS") == 0)
    jlink(w(temp, f(75.0)), "Sleep 50", core="M4")
    mb.check(f"75 degC: interlock 22: {mb.line()}", mb.reg("INTERLOCKS") & TEMP and mb.state() == 20)
    time.sleep(1.5)

    # T9: CM4 halted for 0.3 s in ON. CM7 must turn the outputs off by itself.
    if back_to_on("temperature is gone"):
        o = jlink("h", "Sleep 300", r(OENR), "g", core="M4")[0]
        time.sleep(0.5)
        seen("T9 CM4 halted 0.3 s in ON", CM4, 0, o)
    # T9: only the CM7 main loop stops. Its interrupts and the loop continue.
    if back_to_on("CM4 runs again"):
        o = jlink(w(BLOCK, 0x17E57003), "Sleep 300", r(OENR))[0]
        time.sleep(0.3)
        now = mb.reg("INTERLOCKS")
        mb.check(f"T9 CM7 main loop blocked in ON, OENR 0x{o:X}: {mb.line()}",
                 o & 3 == 0 and now & CM7 and mb.state() == 20)
        jlink(w(BLOCK, 0))
        time.sleep(0.3)
        mb.check(f"CM7 runs again: outputs stay off, OENR 0x{jlink(r(OENR))[0]:X}, loop {mb.loop_on()}",
                 jlink(r(OENR))[0] & 3 == 0 and not mb.loop_on())
    # T9: CM7 halted completely.
    if back_to_on("CM7 main loop runs again"):
        o = jlink("h", "Sleep 300", r(OENR), "g")[0]
        time.sleep(0.5)
        now = mb.reg("INTERLOCKS")
        mb.check(f"T9 CM7 halted 0.3 s in ON, OENR 0x{o:X}: {mb.line()}",
                 o & 3 == 0 and now & CM7 and mb.state() == 20)
    # The same with the CM7 interlock disabled: no start by itself.
    mb.tx(5, 0, 1)
    mb.tx(4, mb.PAR["INTERLOCKS_MASK"], mask & ~(ANA | SETUP | CM7 | SIGNAL))
    if back_to_on("CM7 runs again, interlock 23 disabled"):
        o = jlink(w(BLOCK, 0x17E57003), "Sleep 300", r(OENR), w(BLOCK, 0), "Sleep 300", r(OENR))
        mb.check(f"T9 interlock 23 disabled: OENR blocked 0x{o[0]:X}, after 0x{o[1]:X}: {mb.line()}",
                 o[0] & 3 == 0 and o[1] & 3 == 0)


def test_time():
    """One J-Link session reads OENR and the RTC sub-second counter (1/256 s) again and again after the
    stop. CAUTION: while a core is halted, the J-Link gives cached RAM values: use a peripheral as the clock."""
    halt, block = ["h"], [w(BLOCK, 0x17E57003)]
    for name, core, stop, after in (("CM4 halted", "M4", halt, ["g"]),
                                    ("CM7 main loop blocked", "M7", block, [w(BLOCK, 0)]),
                                    ("CM7 halted", "M7", halt, ["g"])):
        times = []
        for _ in range(5):
            mb.cmd(5)
            if not mb.go(4):
                break
            v = jlink(r(RTC_SSR), *stop, *([r(OENR), r(RTC_SSR), "Sleep 1"] * 100), *after, core=core)
            off = [t for o, t in zip(v[1::2], v[2::2]) if o & 3 == 0]
            # nan: the stop came before the first read, or the window is too short
            good = v[1] & 3 != 0 and off
            times.append(round(((v[0] - off[0]) % 256) / 0.256) if good else float("nan"))
            time.sleep(0.4)
        mb.check(f"{name}: outputs off after {times} ms (resolution 4 ms, with the J-Link time)",
                 len(times) == 5 and all(50 < t < 150 for t in times))


def test_hold(seconds):
    mb.cmd(5)
    if not to_on():
        return
    w0, end, bad = mb.reg("WARNINGS"), time.time() + seconds, 0
    while time.time() < end and not bad:
        bad = mb.state() != 4 or not mb.loop_on() or mb.reg("WARNINGS") != w0
        time.sleep(0.2)
    mb.check(f"{seconds:.0f} s in ON, no interlock, no new warning: " + mb.line(), not bad)


def test_panel(n):
    """The panel loses its client in ON: the machine stays ON, nobody has the control, warning 18 until Reset."""
    import panel_test as pt
    from types import SimpleNamespace
    a, bit = SimpleNamespace(ip=mb.HOST, port=board_ports.PANEL), 1 << 18
    # The system register CONTROL_INTERFACE comes after the two counters of DS_STATS_ENABLE.
    owner = lambda: mb.tx(6, OWNER_INDEX)[2]
    if not to_on():
        return
    oenr = jlink(r(OENR))[0]
    w0 = mb.reg("WARNINGS") & ~bit
    good = 0
    for i in range(n + 2):
        way = ("close", "reset", "replaced")[i % 3] if i < n else ("no reads", "Q")[i - n]
        p = pt.connect(a, rcvbuf=2048 if way == "no reads" else 0)
        got = pt.take(p) and owner() == 103
        seen_it = True
        if way == "replaced":
            q = pt.connect(a)
            seen_it = "last session was lost" in q.text()
            p.close()
            q.close()
        elif way == "no reads":
            t = time.time()
            while owner() == 103 and time.time() - t < 30:
                try:
                    p.send(b"\xff\xfa\x1f\x00\x50\x00\x18\xff\xf0")
                except OSError:
                    pass
                time.sleep(0.5)
            print(f"client that does not read: the control is free after {time.time() - t:.1f} s")
            p.close()
        elif way == "Q":
            p.send(b"q")
            asked = p.read(1, until="Leave the panel?")
            p.send(b"\x1b[C\r")
            p.read(1.5)
            got = got and asked and p.closed
        else:
            p.close(reset=way == "reset")
        time.sleep(0.3)
        want = w0 if way == "Q" else w0 | bit
        ok = got and mb.state() == 4 and mb.loop_on() and mb.reg("WARNINGS") == want and owner() == 0
        if way not in ("Q", "replaced"):      # the next operator sees it, and the warning stays
            q = pt.connect(a)
            seen_it = "last session was lost" in q.text() and mb.reg("WARNINGS") == want
            q.close()
            time.sleep(0.2)
        mb.cmd(5)                             # only the operator Reset clears it
        ok = ok and seen_it and mb.state() == 4 and mb.reg("WARNINGS") == w0
        good += ok
        if i >= n or not ok:
            mb.check(f"session {i}, {way}: " + mb.line(), ok)
    mb.check(f"{good} of {n + 2} sessions: ON stays, the control is free, warning 18 only after a lost session", good == n + 2)
    now = jlink(r(OENR))[0]
    mb.check(f"outputs on before and after: OENR 0x{oenr:X}, 0x{now:X}", oenr & 3 and now & 3)


def reconnect():
    for _ in range(60):
        try:
            mb.s = socket.create_connection((mb.HOST, board_ports.DS_TCP), 1)
            mb.state()
            return
        except OSError:
            time.sleep(0.5)
    sys.exit("the board does not answer")


def test_boots(n):
    crashes, ok_il, bad = mb.reg("CRASH_COUNT"), 0 if OPT == "ana" else ANA | STOPPED | SETUP, []
    ok_warn, good = (0, "no interlock, no warning") if OPT == "ana" else (0x100, "only the interlocks and warnings of the missing board")

    def look(what):
        i, a, c = mb.reg("INTERLOCKS"), mb.reg("WARNINGS"), mb.reg("CRASH_COUNT")
        if i & ~ok_il or a & ~ok_warn or c != crashes:
            bad.append(f"{what}: INTERLOCKS 0x{i:X}, WARNINGS 0x{a:X}, CRASH_COUNT {c}")

    for i in range(n):
        mb.tx(5, 0, 1)
        try:
            mb.tx(0, 255)
        except (OSError, struct.error):
            pass                       # the board restarts before it answers
        time.sleep(3)
        reconnect()
        time.sleep(4)                  # longer than ANA_FAULT_TIME (3 s)
        look(f"start {i + 1}")
    mb.check(f"{n} starts: {bad or good}", not bad)
    bad.clear()
    for i in range(n):
        mb.cmd(5)
        look(f"Reset {i + 1}")
    mb.check(f"{n} Resets: {bad or 'as above'}", not bad)
    for _ in range(3):
        st = mb.cmd(18)
        time.sleep(2)
        look("ADC configuration")
    mb.check(f"3 ADC configurations (last status {st}): {bad or 'as above'}", not bad)


def test_defaults():
    DEF = 1 << 25
    mb.check("start on defaults: interlock 25, warning 6: " + mb.line(),
             mb.state() == 20 and mb.reg("INTERLOCKS") & DEF and warn(6))
    mb.check("PWM value refused by CM7: warning 13", warn(13))
    mb.check("STANDBY refused", mb.cmd(2) < 0 and mb.state() == 20)
    mb.cmd(5)
    time.sleep(1)
    mb.check("one Reset accepts the defaults: " + mb.line(), mb.reg("INTERLOCKS") & DEF == 0)


if PART in ("boots", "defaults"):
    test_boots(int(ARG)) if PART == "boots" else test_defaults()
    print("end: " + mb.line())
    sys.exit(1 if mb.fails else 0)

mask = mb.tx(3, mb.PAR["INTERLOCKS_MASK"])[2]
try:
    mb.tx(5, 0, 1)
    mb.tx(4, mb.PAR["INTERLOCKS_MASK"], mask & ~(ANA | SETUP | SIGNAL))
    jlink(w(COUNTS, counts(1.0)), w(VIN, counts(6.0)), w(BLOCK, 0), w(NAN, 0), w(RUN, 0x17E57001))
    time.sleep(0.5)

    if PART == "before":
        test_before()
    elif PART == "v4":
        test_v4()
    elif PART == "time":
        test_time()
    elif PART == "hold":
        test_hold(float(ARG))
    elif PART == "panel":
        test_panel(int(ARG or 45))
    else:
        # IR5: live measurement with the loop off.
        mb.cmd(5)
        v = mb.reg("V_PS_MEAS")
        mb.check(f"IR5: OFF, V_PS_MEAS live at 1 V: {v:.3f}", mb.state() == 0 and abs(v - 1.0) < 0.05)

        # T5: stop the readings in ON. OENR 10 ms later: the outputs must be off.
        if to_on():
            o = jlink(w(RUN, 0), "Sleep 10", r(OENR))[0]
            time.sleep(0.3)
            seen("T5 readings stopped in ON", STOPPED, 0, o)
            jlink(w(RUN, 0x17E57001))
            time.sleep(0.3)
            seen("T5 readings are back: the loop stays off", STOPPED, 0, jlink(r(OENR))[0])

        # T7: over-voltage with the loop off, then the Reset after the cause is gone (N2).
        mb.cmd(5)
        jlink(w(COUNTS, counts(8.0)))
        time.sleep(0.3)
        seen("T7 V_PS 8 V in OFF", V_PS, 0)
        jlink(w(COUNTS, counts(1.0)))
        time.sleep(0.3)
        mb.cmd(5)
        mb.check("N2 Reset after the voltage is gone: " + mb.line(), mb.state() == 0 and mb.reg("INTERLOCKS") == 0)
        if to_on():
            jlink(w(COUNTS, counts(8.0)))
            time.sleep(0.3)
            seen("T7 V_PS 8 V in ON", V_PS, 0, jlink(r(OENR))[0])
            jlink(w(COUNTS, counts(1.0)))
            time.sleep(0.3)
            mb.cmd(5)
            mb.check("N2 Reset after a trip in ON: " + mb.line(), mb.state() == 0 and mb.reg("INTERLOCKS") == 0)

        # T7: not a number.
        jlink(w(NAN, 0x17E57002))
        time.sleep(0.3)
        seen("T7 V_PS not a number", INVALID, 0)
finally:
    # Always: the simulation off, the machine off, the mask back.
    jlink(w(BLOCK, 0), w(NAN, 0), w(RUN, 0))
    mb.cmd(1)
    mb.tx(5, 0, 1)
    mb.tx(4, mb.PAR["INTERLOCKS_MASK"], mask)
now = mb.tx(3, mb.PAR["INTERLOCKS_MASK"])[2]
mb.check(f"mask written back: 0x{now:08X}", now == mask)
print("end: " + mb.line())
print(f"{mb.fails} checks failed")
sys.exit(1 if mb.fails else 0)
