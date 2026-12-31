#!/usr/bin/env python3
"""stop_test.py PART ... --on-approved : stops of the power supply on a board with the ANA board (spec ps_task, T9, T10).
  limits            release build. In ON at 1.0 V: each electrical interlock from a live limit that is moved past the
                    real value (no Save, written back), the temperature limit, and the soft interlock. Checks: outputs off, the number of the
                    interlock, the state of the PS task, the Reset.
  hold SEC          release build. ON at 1.0 V for SEC seconds: no interlock, no warning, V_PS at the setpoint.
  refuse            release build (T2). ON is refused with a DC link limit above the real value, and PS_STATE and
                    PS_STATUS give the reason; it is accepted with this interlock disabled, with the limit written
                    back, and at once after ON -> STANDBY.
  masked            release build (spec task_messages). V_PS over its limit with interlock 2 disabled (live, written back):
                    no fault, and the loop runs, also after a Reset.
  range             release build (T20). A sine of 0 to 2 V with V_PS_SETPOINT_MIN 0.8 V and MAX 1.2 V (live, written
                    back): the output must stay in this range. The largest output without the limit is 2 V.
  stop CM4.elf      test build (git apply Documents_Tools/test_scripts/stop_test.patch, build, git apply -R; never commit
                    it). In ON at 1.0 V it stops one part for 1 s: the PS task, the Supervisor, CM4, the CM7 main loop;
                    then a V_PS that is not a number in the copy of CM4. First it stops nothing: that tests the time
                    limit. CM7 measures the time until the outputs are off. Its time limit of 0.5 s is in the ADC
                    interrupt and needs no other part. The loop always uses the real readings.
                    Then (spec task_messages): the Machine hangs; CM7 does not obey an OFF; a soft interlock while the PS
                    task hangs; a soft interlock with full queues; Reset, STANDBY and ON while the PS task hangs (part 11);
                    commands while the Machine hangs (part 14); a Reset that must not hide an interlock.
  stop CM4.elf 7,8  only these parts (numbers in the table below)
CAUTION: all parts switch the output on, some seconds at 1.0 V for each test (hold: SEC seconds). Use --on-approved only after the user said
yes. No ON if the range codes are not 9, V_PS is not near 0 V in OFF, or the DC link is not 5.5 to 6.5 V.
The ST-LINK writes the requests and reads the results with no halt. Run it from the spec folder: logs/mb_test_stop_<date>.txt.
Exit 1 when a check fails."""
import glob, os, re, signal, struct, subprocess, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
ARG = [a for a in sys.argv[1:] if a != "--on-approved"]
if "--on-approved" not in sys.argv or not ARG or ARG[0] not in ("limits", "refuse", "range", "hold", "masked", "stop") or (ARG[0] in ("hold", "stop") and len(ARG) < 2):
    sys.exit(__doc__)
sys.argv = ["mb_test.py", "stop"]
import mb_test as mb                  # noqa: E402
from swd_probe import SIM, UID, swd    # noqa: E402  (mb_test put scripts/ in the path)
signal.signal(signal.SIGTERM, lambda *_: sys.exit("stopped"))   # a stop from outside also ends with OFF and the old limits

WORDS, MAGIC = 0x2405F000 + 0x1000 - 64, 0x57000000
FAULT, INTERLOCK = 3, 20


def f32(name):
    return struct.unpack("<f", struct.pack("<I", mb.tx(1, mb.REG[name])[2]))[0]


def line():
    return (f"{mb.line()}, FIRST 0x{mb.reg('FIRST_INTERLOCK'):X}, PS_STATE {mb.reg('PS_STATE')}, PS_STATUS 0x{mb.reg('PS_STATUS'):X}")


def reset(what=""):
    mb.cmd(5)
    time.sleep(0.4)
    mb.check(f"{what}Reset: OFF, no interlock, PS READY: {line()}", mb.state() == 0 and mb.reg("INTERLOCKS") == 0 and mb.reg("PS_STATE") == 1)


def on():
    ok = mb.cmd(2) == 0 and mb.cmd(3) == 0
    time.sleep(0.4)
    v = f32("V_PS_MEAS")
    if not ok or mb.state() != 4 or abs(v - 1.0) > 0.1:
        mb.cmd(1)
        sys.exit(f"ON at 1.0 V is not correct, OFF: V_PS {v:.3f} V, {line()}")


def off_with(what, interlock, bit=None):
    """The outputs are off, the first interlock is `interlock`, and the PS task shows its fault `bit`."""
    status = mb.reg("PS_STATUS")
    mb.check(f"{what}: interlock {interlock}: {line()}", mb.state() == INTERLOCK and mb.reg("FIRST_INTERLOCK") == 1 << interlock and
             status & 3 == 0 and (bit is None or (mb.reg("PS_STATE") == FAULT and status >> 16 == 1 << (bit - 16))))


def limits():
    dc, i = f32("V_DC_LINK"), abs(f32("I_PS_MEAS"))
    for what, par, value, interlock, bit in (("over-voltage", "V_PS_INTERLOCK_VAL", 0.8, 2, 16),
                                             ("over-current", "I_PS_INTERLOCK_VAL", i - 0.5, 1, 17),
                                             ("DC link high", "DC_LINK_HIGH_INTERLOCK_VAL", dc - 0.3, 21, 20),
                                             ("DC link low", "DC_LINK_LOW_INTERLOCK_VAL", dc + 0.3, 20, 19),
                                             ("temperature", "ANA_TEMP_INTERLOCK_VAL", f32("ANA_TEMPERATURE") - 3.0, 22, None)):
        old = mb.tx(3, mb.PAR[par])[2]
        on()
        try:
            mb.set_par_f(par, value)
            time.sleep(0.2)
            off_with(f"{what}, {par} = {value:.2f}", interlock, bit)
            if interlock not in (20, 2):    # a low DC link is a fault only in ON; V_PS is 0 V after the stop
                mb.cmd(5)
                time.sleep(0.4)
                off_with("Reset with the cause still there", interlock, bit)
        finally:
            mb.tx(4, mb.PAR[par], old)
        time.sleep(0.1)
        reset("the cause is gone, ")
    on()
    mb.cmd(4)
    time.sleep(0.2)
    off_with("soft interlock: the direct stop of the Supervisor", 15)
    reset()


def refuse():
    limit, mask = mb.PAR["DC_LINK_LOW_INTERLOCK_VAL"], mb.PAR["INTERLOCKS_MASK"]
    old_limit, old_mask = mb.tx(3, limit)[2], mb.tx(3, mask)[2]
    mb.check("STANDBY accepted", mb.cmd(2) == 0 and mb.state() == 3)
    try:
        mb.set_par_f("DC_LINK_LOW_INTERLOCK_VAL", f32("V_DC_LINK") + 0.3)
        time.sleep(0.2)
        answer, status = mb.cmd(3), mb.reg("PS_STATUS")
        mb.check(f"DC link below its limit: ON refused ({answer}), PS NOT_READY with bit 9: {line()}",
                 answer < 0 and mb.state() == 3 and mb.reg("PS_STATE") == 0 and status & 0x207 == 0x204)
        mb.tx(4, mask, old_mask & ~(1 << 20))
        time.sleep(0.2)
        mb.check(f"the same limit, interlock 20 disabled: ON accepted: {line()}", mb.cmd(3) == 0 and mb.state() == 4)
        mb.cmd(1)
    finally:
        mb.tx(4, limit, old_limit)
        mb.tx(4, mask, old_mask)
    time.sleep(0.2)
    mb.check("limit and mask written back", mb.tx(3, limit)[2] == old_limit and mb.tx(3, mask)[2] == old_mask)
    reset()                                 # the disabled interlock gives a warning
    on()
    mb.tx(0, 2)
    end = time.time() + 0.5
    while mb.state() != 3 and time.time() < end:
        pass
    answer = mb.tx(0, 3)[0]
    time.sleep(0.5)
    mb.check(f"ON at once after ON -> STANDBY: accepted ({answer}), V_PS {f32('V_PS_MEAS'):.3f} V: {line()}",
             answer == 0 and mb.state() == 4 and abs(f32("V_PS_MEAS") - 1.0) < 0.1)


def setpoint_range():
    names = ("WAVEFORM_AMPLITUDE", "WAVEFORM_OFFSET", "WAVEFORM_FREQUENCY")
    old = {n: mb.tx(1, mb.REG[n])[2] for n in names}
    par = {n: mb.tx(3, mb.PAR[n])[2] for n in ("V_PS_SETPOINT_MIN", "V_PS_SETPOINT_MAX")}
    on()
    try:
        mb.set_par_f("V_PS_SETPOINT_MIN", 0.8)
        mb.set_par_f("V_PS_SETPOINT_MAX", 1.2)
        time.sleep(0.1)
        for n in names:
            # The simulated readings come at 1 kHz, not at 48 kHz: the sine is 48 times slower.
            value = 48.0 if SIM and n == "WAVEFORM_FREQUENCY" else 1.0
            mb.tx(2, mb.REG[n], struct.unpack("<I", struct.pack("<f", value))[0])
        mb.tx(2, mb.REG["WAVEFORM_MODE"], 1)
        time.sleep(0.2)
        end, v = time.time() + 5, []
        while time.time() < end:
            v.append(f32("V_PS_MEAS"))
            if v[-1] > 2.2:
                break
        mb.check(f"sine of 0 to 2 V, range 0.8 to 1.2 V: V_PS {min(v):.4f} to {max(v):.4f} V in {len(v)} reads: {line()}",
                 0.77 < min(v) < 0.83 and 1.17 < max(v) < 1.23 and mb.state() == 4 and mb.reg("INTERLOCKS") == 0)
    finally:
        mb.cmd(1)
        mb.tx(2, mb.REG["WAVEFORM_MODE"], 0)
        for n in names:
            mb.tx(2, mb.REG[n], old[n])
        for n in par:
            mb.tx(4, mb.PAR[n], par[n])
    mb.check("the range is written back", all(mb.tx(3, mb.PAR[n])[2] == par[n] for n in par))


def hold(seconds):
    on()
    end, low, high, bad = time.time() + seconds, 9.0, -9.0, ""
    # Warning 8 (no ANA board) is always on with the simulated board.
    while time.time() < end and not bad:
        v = f32("V_PS_MEAS")
        low, high = min(low, v), max(high, v)
        if mb.state() != 4 or mb.reg("INTERLOCKS") or mb.reg("WARNINGS") & ~(0x100 if SIM else 0) or abs(v - 1.0) > 0.1:
            bad = f" stopped {end - time.time():.0f} s before the end"
        time.sleep(0.05)
    mb.check(f"ON for {seconds} s at 1.0 V, V_PS {low:.4f} to {high:.4f} V{bad}: {line()}", not bad)


def ps_hangs():
    """T16: the PS task hangs for 3 s. The outputs stay off, also with a Reset, STANDBY and ON during this time, and after it."""
    on()
    swd("-w32", hex(WORDS), hex(MAGIC + 11))
    end = time.time() + 1
    while mb.state() != INTERLOCK and time.time() < end:
        time.sleep(0.01)
    ends = []
    for number in (5, 2, 3):                # Reset, STANDBY, ON. The state after this Reset can be OFF: the loop is off
        answer = mb.tx(0, number)[::2]
        time.sleep(0.3)
        ends.append((number, answer, mb.state()))
    hangs = swd("-r32", hex(WORDS), "20")[1] == 11
    mb.check(f"the PS task hangs ({hangs}): (command, reply, state) {ends}: {line()}", hangs and ends[-1][2] != 4)
    time.sleep(3)
    again = swd("-r32", hex(WORDS), "32")[7]    # the ADC interrupt of CM7 reads the output bits of the HRTIM
    mb.check(f"after it: the outputs were on again for {again} samples, right is 0: {line()}",
             again == 0 and mb.state() != 4 and mb.reg("PS_STATUS") & 3 == 0 and abs(f32("V_PS_MEAS")) < 0.1)
    reset()


def machine_hangs():
    """T27: the Machine hangs for 3 s in ON. A command gets the reason 15 after 100 ms, the output goes off, no late ON."""
    on()
    swd("-w32", hex(WORDS), hex(MAGIC + 14))
    time.sleep(0.4)                         # the 10 Hz message comes, and the Supervisor stops the loop
    got = []
    for number in (1, 3, 5):
        t0 = time.time()
        reply = mb.tx(0, number)[::2]
        got.append((number, reply, round((time.time() - t0) * 1000)))
    # The queue is full after some commands: then the reason is 13 at once.
    hangs = swd("-r32", hex(WORDS), "20")[1] == 14
    mb.check(f"the Machine hangs ({hangs}): (command, reply, ms) {got}: {line()}",
             hangs and all((r == (-1, 15) and 95 <= ms < 130) or (n == 5 and r == (-1, 13)) for n, r, ms in got) and mb.reg("PS_STATUS") & 3 == 0)
    time.sleep(3)
    mb.check(f"after it: not in ON, the loop is off: {line()}", mb.state() != 4 and mb.reg("PS_STATUS") & 3 == 0)
    reset()


def gaps():
    """T16 and T8: a Reset must not hide an INTERLOCK that had no place, or a cause that came and went during it."""
    for part, what, newest in ((12, "INTERLOCK with no place in the Machine queue, then a Reset", None), (13, "an interlock that comes and goes while the Reset waits", 1 << 21)):
        on()
        swd("-w32", hex(WORDS), hex(MAGIC + part))
        time.sleep(1.5)
        good = mb.state() == INTERLOCK and mb.reg("PS_STATUS") & 3 == 0 and (newest is None or mb.reg("INTERLOCKS") & newest)
        mb.check(f"{what}: the machine is in INTERLOCK: {line()}", bool(good))
        if mb.state() != INTERLOCK:
            mb.cmd(1)
        reset()


def masked():
    """V_PS over its limit with interlock 2 disabled: no fault, and the loop continues, also after a Reset."""
    limit, mask = mb.PAR["V_PS_INTERLOCK_VAL"], mb.PAR["INTERLOCKS_MASK"]
    old_limit, old_mask = mb.tx(3, limit)[2], mb.tx(3, mask)[2]
    try:
        mb.tx(4, mask, old_mask & ~(1 << 2))
        on()
        mb.set_par_f("V_PS_INTERLOCK_VAL", 0.8)
        for what in ("V_PS over its limit, interlock 2 disabled", "Reset in this state"):
            time.sleep(0.4)
            mb.check(f"{what}: the loop runs, no fault: {line()}", mb.state() == 4 and mb.reg("PS_STATE") == 2 and mb.reg("PS_STATUS") >> 16 == 0)
            mb.cmd(5)
    finally:
        mb.cmd(1)
        mb.tx(4, limit, old_limit)
        mb.tx(4, mask, old_mask)
    mb.check("limit and mask written back", mb.tx(3, limit)[2] == old_limit and mb.tx(3, mask)[2] == old_mask)
    reset()


def stop(elf, only=None):
    nm = glob.glob("/opt/st/stm32cubeide_*/plugins/*gnu-tools-for-stm32.14.3*/tools/bin/arm-none-eabi-nm")[0]
    sym = {x.split()[2]: int(x.split()[0], 16) for x in subprocess.run([nm, elf], capture_output=True, text=True).stdout.splitlines() if len(x.split()) == 3}
    rate = 1000.0 if SIM else f32("ADC_FREQUENCY")
    if (not SIM and not 47000 < rate < 49000) or len(swd("-r32", hex(WORDS), "20")) != 5:
        sys.exit(f"the time limit needs 48 kHz (now {rate:.0f} Hz), and the ST-LINK must read")
    # part of the test build, name, accepted interlocks, longest time in ms (None: only the time limit may stop it)
    for part, what, interlock, longest in ((6, "nothing stopped: the time limit", 17, None), (1, "the PS task", 24, 130), (2, "the Supervisor", 24, 130),
                                           (3, "CM4", 24, 130), (4, "the CM7 main loop", 23, 130), (5, "V_PS not a number on CM4", 19, 30), (7, "the Machine", 24, 320),
                                           (8, "CM7 does not obey an OFF", 23, 32), (9, "a soft interlock while the PS task hangs", 15, 32),
                                           (10, "a soft interlock with full queues", 15, 1)):
        if only and part not in only:
            continue
        if SIM and part == 4:
            print("SKIP the CM7 main loop: it also makes the simulated readings")
            continue
        longest = longest + 1 if SIM and longest else longest       # one reading is 1 ms
        count = swd("-r32", hex(WORDS), "20")[4]
        on()
        swd("-w32", hex(WORDS), hex(MAGIC + part))
        time.sleep(1.5)                     # the stopped part continues after 1 s
        words = swd("-r32", hex(WORDS), "28")
        ms = words[2] / rate * 1000
        by = "the time limit" if words[3] else "the function under test"
        good = words[3] == 1 and 495 < ms < 505 if longest is None else words[3] == 0 and 0 <= ms <= longest and words[2] > 0
        mb.check(f"{what}: outputs off after {ms:.1f} ms by {by}", words[4] == count + 1 and good)
        if part == 10:
            mb.check(f"full queues: {words[6] & 0xFF} places in the PS queue, {words[6] >> 8 & 0xFF} in the Machine queue, a Reset is refused: {words[6] >> 16 == 1}", words[6] >> 16 == 1)
        off_with(what, interlock)
        if words[4] != count + 1 or (longest is None and not good):
            mb.cmd(1)
            sys.exit("the request or the time limit did not work: stop")
        reset()
    if not only or 11 in only:
        ps_hangs()
    if not only or 14 in only:
        machine_hangs()
    if not only or 12 in only:
        gaps()
    v = swd("-r32", hex(sym["g_ps_cmp_polls"]), "4", "-r32", hex(sym["g_ps_cmp_missed"]), "4", "-r32", hex(sym["g_ps_cmp_bits"]), "4") if "g_ps_cmp_polls" in sym else []
    if v:
        mb.check(f"old checks: {v[0]} polls with a fault, {v[1]} missed by the PS task, interlocks 0x{v[2]:X}", v[0] > 0 and v[1] == 0)


uid = swd("-r32", "0x1FF1E800", "12")
ranges, v0, link = [mb.reg("ADC_RANGE_APPLIED", i) for i in (0, 1)], f32("V_PS_MEAS"), f32("V_DC_LINK")
print(f"# stop_test {ARG[0]} {time.strftime('%Y-%m-%d %H:%M:%S')}: DC link {link:.3f} V, V_PS {v0:.4f} V, range codes {ranges}, {line()}")
if uid != UID or (ranges != [9, 9] and not SIM) or abs(v0) > 0.05 or not 5.5 < link < 6.5 or mb.state() != 0 or mb.reg("INTERLOCKS") or mb.reg("WAVEFORM_MODE"):
    sys.exit("no ON: wrong board or range, V_PS not near 0 V, wrong DC link, or not in OFF (UID read: " + " ".join(f"{x:08X}" for x in uid) + ")")
before = mb.tx(1, mb.REG["V_PS_SETPOINT"])[2]
mb.tx(5, 0, 1)
mb.tx(2, mb.REG["V_PS_SETPOINT"], struct.unpack("<I", struct.pack("<f", 1.0))[0])
try:
    {"limits": limits, "refuse": refuse, "range": setpoint_range, "masked": masked, "hold": lambda: hold(int(ARG[1])), "stop": lambda: stop(ARG[1], [int(x) for x in ARG[2].split(",")] if len(ARG) > 2 else None)}[ARG[0]]()
finally:
    mb.tx(5, 0, 1)
    mb.cmd(1)
    mb.tx(2, mb.REG["V_PS_SETPOINT"], before)
    print("end: " + line())
print(f"{mb.fails} failure(s)")
sys.exit(1 if mb.fails else 0)
