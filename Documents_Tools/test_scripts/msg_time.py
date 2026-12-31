#!/usr/bin/env python3
"""msg_time.py PART [N] [--on-approved] : times and sequence of the commands between tasks and cores (spec task_messages).

Test build only: git apply Documents_Tools/test_scripts/msg_time.patch, build, git apply -R. Never commit it in the firmware.
The firmware stamps each step with TIM3 (2 us, read by both cores), and the console command TT:GET gives the stamps.
N is the number of runs (default 100). Each run starts at a random time against the polls.
  check     no ON. The board, and the clock TIM3 against the tick of each core. Do this first
  trial     no ON. TM1: value, bits and queue: time, heap, sequence, full queue
  fw        no ON. T10: from the message to the FW Update task to its start. It installs nothing
  settings  no ON. T3 for TM6: from the write of V_PS_SETPOINT to the copy for CM7, and until CM7 uses it
  writers   no ON. Each writer of a setting: datastream, console, Load of the active set, ADC calibration (command 11,
            live values; the Load after it puts the stored values back). No message must be refused
  stops     T3: OFF, the soft interlock and the Reset
  faults    T4: a live limit past the real value (no Save, written back): V_PS, DC link high and low, temperature, signal.
            A third argument selects some: faults 100 "V_PS high,signal"
  order     T5: pairs of commands in one TCP segment (with DS_UDP=1: two datagrams, one directly after the other)
  short     T5: STANDBY and then ON after 0 to 15 ms: does the loop stop?
  race      T17: the PS task stops the loop at 1000 different moments of a start on CM7
  load      T12: start and stop again and again: time of the ADC interrupt, lost samples, modulator underruns
  again     T5: a STOP and a START directly after it: does the loop stop?
MSG_SWITCH=1 turns the stop interrupt of CM7 off (then CM7 is as before spec task_messages, or T18: the backup).
MSG_SWITCH=4: the stop interrupt does nothing if a new start is there. MSG_SWITCH=2 removes the second look at the stop command at the end of a start. Not for normal firmware.
CAUTION: stops, faults, order, short, race, load and again switch the output ON at 1.0 V, one or two times in each run. They need
--on-approved. No ON if the board, the ranges, V_PS or the DC link are wrong.
Run it from the spec folder: logs/mb_test_msg_<part>_<date>.txt. Exit 1 when a check fails."""
import os, random, re, signal, socket, statistics, struct, sys, time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
ARG = [a for a in sys.argv[1:] if a != "--on-approved"]
ON_PARTS = ("stops", "faults", "order", "short", "race", "load", "again")
PARTS, SWITCH = ("check", "trial", "fw", "settings", "writers") + ON_PARTS, int(os.environ.get("MSG_SWITCH", "0"))
if not ARG or ARG[0] not in PARTS or (ARG[0] in ON_PARTS and "--on-approved" not in sys.argv):
    sys.exit(__doc__)
PART, N = ARG[0], int(ARG[1]) if len(ARG) > 1 else 100
sys.argv = ["mb_test.py", "msg_" + PART]
import mb_test as mb                  # noqa: E402
from swd_probe import SIM, UID        # noqa: E402  (mb_test put scripts/ in the path)
signal.signal(signal.SIGTERM, lambda *_: sys.exit("stopped"))   # a stop from outside also ends with OFF and the old limits

UID = " ".join(f"{x:08X}" for x in UID)
START, MACHINE, EN0, OUT0, RESET_DONE, WHO, ON_START, EN1, OUT1, RUNS, SETTING, APPLIED, FW_SEND, FW_GOT, CM7_RATE = range(15)
con = socket.create_connection((mb.HOST, mb.board_ports.CONSOLE), 3)
time.sleep(0.3)
con.recv(4096)


def console(line, seconds=5):
    con.sendall(line.encode() + b"\r\n")
    con.settimeout(seconds)
    text = b""
    while b"END" not in text:
        text += con.recv(4096)
    return text.decode(errors="replace")


def counters():
    """The line of sys-stats with the refused messages (the builds S2 to S4 of spec task_messages also give their backup checks). None: older firmware."""
    con.sendall(b"sys-stats\r\n")
    con.settimeout(2)
    text = b""
    try:
        while not re.search(rb"Task Messages:[^\r\n]*\r\n", text):
            text += con.recv(4096)
    except TimeoutError:
        pass
    found = re.search(rb"Task Messages:\s+refused ([^\r\n]*)", text)
    return [int(x) for x in re.findall(rb"\d+", found[1])] if found else None


def tt():
    words = console("TT:GET").split("END")[0].split()
    return [int(x) for x in words[-18:-3]], " ".join(words[-3:])


def ms(w, a, b):
    """Time from stamp a to stamp b in ms, or None when b did not occur."""
    return ((w[b] - w[a]) & 0xFFFF) * 0.002 if w[a] and w[b] else None


def f32(name):
    return struct.unpack("<f", struct.pack("<I", mb.tx(1, mb.REG[name])[2]))[0]


def system_commands(*commands):
    """All commands in one TCP segment (with DS_UDP=1: one datagram each, with no wait). Returns the status of each."""
    requests = [struct.pack("<HHI", 0, c, 0) for c in commands]
    for part in requests if os.environ.get("DS_UDP") == "1" else [b"".join(requests)]:
        mb.s.sendall(part)
    data = b""
    while len(data) < 8 * len(commands):
        data += mb.s.recv(8 * len(commands) - len(data))
    return [struct.unpack_from("<h", data, 8 * i)[0] for i in range(len(commands))]


def wait_for(what, seconds=1.0):
    end = time.time() + seconds
    while time.time() < end:
        if what():
            return True
        time.sleep(0.002)
    return False


def to(state):
    """Bring the machine to a state from each other state."""
    if mb.state() == 20:
        wait_for(lambda: system_commands(5) and not time.sleep(0.09) and mb.state() == 0, 2)
    if mb.state() == 4:
        system_commands(1)
    if state in (3, 4):
        wait_for(lambda: mb.state() == 3 or (system_commands(2)[0] == 0 and not time.sleep(0.005) and mb.state() == 3))
    if state == 4:
        wait_for(lambda: mb.reg("PS_STATE") == 1)
        wait_for(lambda: mb.state() == 4 or (system_commands(3)[0] == 0 and not time.sleep(0.005) and mb.state() == 4))
        wait_for(mb.loop_on)
        wait_for(lambda: abs(f32("V_PS_MEAS") - 1.0) < 0.1)
    if state == 0 and mb.state() == 3:
        system_commands(1)
        wait_for(lambda: mb.state() == 0)
    if mb.state() != state or (state == 4 and abs(f32("V_PS_MEAS") - 1.0) > 0.1):
        raise SystemExit(f"cannot go to {mb.STATES[state]}: V_PS {f32('V_PS_MEAS'):.3f} V, {mb.line()}")
    time.sleep(random.uniform(0.03, 0.05))      # a random time against the polls of both cores


def table(name, runs, steps):
    """steps: text -> (from, to)"""
    for text, (a, b) in steps.items():
        t = [x for x in (ms(w, a, b) for w in runs) if x is not None]
        if t:
            t.sort()
            print(f"{name:14} {text:34} {len(t):4} runs: min {t[0]:7.3f}  median {statistics.median(t):7.3f}  95 % {t[int(len(t) * 0.95) - 1]:7.3f}  max {t[-1]:7.3f} ms")
    print(f"{'':14} first stop command by: PS task {sum(w[WHO] == 1 for w in runs)}, Supervisor {sum(w[WHO] == 2 for w in runs)}, none {sum(w[WHO] == 0 for w in runs)}")


STOP = {"command -> machine state": (START, MACHINE), "command -> stop value for CM7": (START, EN0),
        "stop value -> outputs off": (EN0, OUT0), "command -> outputs off": (START, OUT0)}


def stops():
    off, soft, reset, on = [], [], [], []
    for _ in range(N):
        to(4)
        system_commands(1)
        time.sleep(0.06)
        w = tt()[0]
        off.append(w)
        on.append(w)
        to(4)
        system_commands(4)
        time.sleep(0.06)
        soft.append(tt()[0])
        time.sleep(random.uniform(0, 0.01))
        system_commands(5)
        time.sleep(0.11)
        reset.append(tt()[0])
    table("ON", on, {"command -> start value for CM7": (ON_START, EN1), "command -> outputs on": (ON_START, OUT1)})
    table("OFF", off, STOP)
    table("soft interlock", soft, STOP)
    table("Reset", reset, {"command -> Supervisor ON": (START, RESET_DONE), "command -> machine OFF": (START, MACHINE)})
    mb.check("OFF, soft interlock: the outputs went off in each run", all(w[OUT0] for w in off + soft))
    mb.check("Reset: OFF in each run", all(w[MACHINE] for w in reset))


def faults():
    dc = f32("V_DC_LINK")
    for name, par, value, bit in (("V_PS high", "V_PS_INTERLOCK_VAL", 0.5, 2), ("DC link high", "DC_LINK_HIGH_INTERLOCK_VAL", dc - 0.3, 21),
                                  ("DC link low", "DC_LINK_LOW_INTERLOCK_VAL", dc + 0.3, 20), ("temperature", "ANA_TEMP_INTERLOCK_VAL", f32("ANA_TEMPERATURE") - 3, 22),
                                  ("signal", "V_PS_SIGNAL_TOLERANCE", 0.0005, None)):
        if len(ARG) > 2 and name not in ARG[2].split(","):
            continue
        old, runs, first = mb.tx(3, mb.PAR[par])[2], [], set()
        try:
            for _ in range(N):
                to(4)
                mb.set_par_f(par, value)
                time.sleep(0.08)
                runs.append(tt()[0])
                first.add(mb.reg("FIRST_INTERLOCK"))
                mb.tx(4, mb.PAR[par], old)
                time.sleep(0.03)
        finally:
            mb.tx(5, 0, 1)
            mb.tx(4, mb.PAR[par], old)
        table(name, runs, STOP)
        mb.check(f"{name}: outputs off in each run; first interlock {sorted(hex(x) for x in first)}; the limit is written back",
                 all(w[OUT0] for w in runs) and len(first) == 1 and 0 not in first and (bit is None or first == {1 << bit}) and mb.tx(3, mb.PAR[par])[2] == old)


def settings():
    old, runs = mb.tx(1, mb.REG["V_PS_SETPOINT"])[2], []
    mb.tx(5, 0, 1)
    try:
        for i in range(N):
            time.sleep(random.uniform(0.03, 0.05))
            mb.tx(2, mb.REG["V_PS_SETPOINT"], struct.unpack("<I", struct.pack("<f", (0.9, 1.0)[i & 1]))[0])
            time.sleep(0.03)
            runs.append(tt()[0])
    finally:
        mb.tx(2, mb.REG["V_PS_SETPOINT"], old)
    table("setpoint", runs, {"write -> copy for CM7": (START, SETTING), "copy -> CM7 uses it": (SETTING, APPLIED), "write -> CM7 uses it": (START, APPLIED)})
    mb.check(f"each value arrived; counters {counters()}", all(w[SETTING] and w[APPLIED] for w in runs))


def writers():
    if mb.state() != 0 or mb.reg("INTERLOCKS") or mb.reg("PARAMS_SET_ACTIVE") == 7:
        sys.exit("writers needs the state OFF, and not set 7")
    tol, active = mb.PAR["V_PS_SIGNAL_TOLERANCE"], mb.reg("PARAMS_SET_ACTIVE")
    old = [mb.tx(3, i)[2] for i in range(max(mb.PAR.values()) + 1)]
    now = lambda: [mb.tx(3, i)[2] for i in range(max(mb.PAR.values()) + 1)]
    setpoint = mb.tx(1, mb.REG["V_PS_SETPOINT"])[2]
    mb.tx(5, 0, 1)

    def one(what, act):
        a = counters()
        good = act()
        time.sleep(0.1)
        b = counters()
        mb.check(f"{what}: {good}, counters {a} -> {b}", bool(good) and a == b)

    def cli(line):
        con.sendall(line.encode() + b"\r\n")
        time.sleep(0.15)
        return con.recv(4096).decode(errors="replace").strip()

    try:
        one("datastream, 200 setpoints", lambda: all([mb.tx(2, mb.REG["V_PS_SETPOINT"], struct.unpack("<I", struct.pack("<f", 0.5 + i / 1000))[0])[0] > 0 for i in range(200)]))
        one("datastream, 200 parameter writes", lambda: all([mb.set_par_f("V_PS_SIGNAL_TOLERANCE", 0.3 + (i & 1) / 100) > 0 for i in range(200)]))
        cli("CONTROL TAKE")
        one("console, setpoint", lambda: "ERROR" not in cli(f"REG:W {mb.REG['V_PS_SETPOINT']} 0.75 f") and abs(f32("V_PS_SETPOINT") - 0.75) < 1e-6)
        one("console, parameter", lambda: "ERROR" not in cli(f"PAR:W {tol} 0.31 f") and abs(mb.par_f("V_PS_SIGNAL_TOLERANCE") - 0.31) < 1e-6)
        a = counters()
        reply = console("TT:FULL 0.625")
        time.sleep(0.1)
        b = counters()
        late = tt()[0][APPLIED]
        mb.check(f"OFF, the PS queue is full, so SETTINGS has no place ({reply.split()[-2]} places filled): counters {a} -> {b}, the next poll gives the value to CM7: {bool(late)}",
                 b[0] == a[0] + 2 and late != 0)
        mb.tx(5, 0, 1)
        one("ADC calibration of the firmware (command 11)", lambda: mb.tx(0, 11)[0] == 0 and not time.sleep(0.2) and wait_for(lambda: mb.reg("ADC_CAL_STATUS") in (2, 3) and mb.reg("ADC_INPUT_SETTLING") == 0, 40))
        changed = [i for i, (x, y) in enumerate(zip(old, now())) if x != y]
        print(f"changed parameters before the Load: {changed}")
        one(f"Load of the active set {active}", lambda: mb.reg("PARAMS_SET") == active and mb.tx(0, 8)[0] == 0 and wait_for(lambda: now() == old, 3))
    finally:
        mb.tx(5, 0, 1)
        for i, x in enumerate(old):
            if mb.tx(3, i)[2] != x:
                mb.tx(4, i, x)
        mb.tx(2, mb.REG["V_PS_SETPOINT"], setpoint)
    time.sleep(0.2)
    mb.check(f"all parameters and the setpoint have the old value: {mb.line()}", now() == old and mb.tx(1, mb.REG["V_PS_SETPOINT"])[2] == setpoint)


def order():
    for start, commands, right in ((3, (1, 3), "OFF"), (3, (3, 1), "OFF"), (4, (4, 5), None), (20, (5, 4), "INTERLOCK")):
        result = {}
        for _ in range(N):
            if start == 20:
                to(4)
                system_commands(4)
                time.sleep(0.05)
            else:
                to(start)
            status = system_commands(*commands)
            time.sleep(0.15)
            key = (tuple("OK" if s == 0 else "refused" for s in status), mb.STATES[mb.state()], "loop on" if mb.loop_on() else "loop off", hex(mb.reg("INTERLOCKS")))
            result[key] = result.get(key, 0) + 1
            if mb.state() == 4:
                system_commands(1)
        names = {1: "OFF", 3: "ON", 4: "SOFT INTERLOCK", 5: "RESET"}
        print(f"in {mb.STATES[start]}: {' + '.join(names[c] for c in commands)}")
        for key, n in result.items():
            print(f"   {n:4} x replies {'/'.join(key[0])}, then {key[1]}, {key[2]}, INTERLOCKS {key[3]}")
        if right:
            mb.check(f"the end is {right} in each run", all(k[1] == right for k in result))


def short():
    count, lost = {}, 0
    for _ in range(N):
        to(4)
        status = [system_commands(2)[0]]
        time.sleep(random.uniform(0, 0.015))
        status.append(system_commands(3)[0])
        time.sleep(0.06)
        w = tt()[0]
        key = ("both accepted" if status == [0, 0] else "one refused", "stop value written" if w[EN0] else "the PS task did not see it", "outputs went off" if w[OUT0] else "OUTPUTS STAYED ON")
        count[key] = count.get(key, 0) + 1
        lost += status[0] == 0 and not w[OUT0]
    for key, n in sorted(count.items()):
        print(f"   {n:4} x {', '.join(key)}")
    mb.check(f"each accepted STANDBY stops the outputs ({lost} of {N} lost)", lost == 0)


NAMES = ("switch", "left", "mode", "span", "done", "stuck", "on_after", "after_max", "no_start", "abort", "en_begin", "en_cyc",
         "stop_cyc", "adc_max", "adc_elapsed", "mod_lat", "samples", "time", "underruns", "prof_reset", "machine_gap")


def tt2():
    return dict(zip(NAMES, (int(x) for x in console("TT:GET2").split("END")[0].split()[-len(NAMES):])))


def samples_lost(a, b, rate):
    """Samples that are missing between two reads, against the clock TIM3 (rate: samples for each count)."""
    return ((b["time"] - a["time"]) & 0xFFFFFFFF) * rate - ((b["samples"] - a["samples"]) & 0xFFFFFFFF)


def runs(mode):
    # The sample rate with no start and no stop, for the count of the lost samples
    to(4)
    console(f"TT:RUN 0 0 0 {SWITCH}")
    time.sleep(0.2)
    a = tt2()
    time.sleep(8)
    b = tt2()
    rate = ((b["samples"] - a["samples"]) & 0xFFFFFFFF) / ((b["time"] - a["time"]) & 0xFFFFFFFF)
    print(f"loop on, no stops, 8 s: {rate * 500:.4f} kHz, ADC interrupt longest {b['adc_max'] / 480:.2f} us, with the interrupts that delay it {b['adc_elapsed'] / 480:.2f} us, modulator delay {b['mod_lat'] / 480:.2f} us")
    console(f"TT:RUN {N} {mode} 20 {SWITCH}")
    c, end = tt2(), time.time() + 120
    while c["left"] and time.time() < end:
        time.sleep(1)
        c = tt2()
    time.sleep(0.1)
    c = tt2()
    if mode == 2:
        print(f"a new start directly after the stop: {c['stuck']} of {c['done']} stops lost (switch {SWITCH})")
    else:
        print(f"{c['done']} starts and stops, switch {SWITCH}: outputs on after the stop command in {c['on_after']} runs, longest {c['after_max'] / 240:.1f} us; still on at the end of the window ({12 if SWITCH & 1 else 0.4} ms) in {c['stuck']}")
    print(f"longest start on CM7 {c['en_cyc'] / 480:.1f} us, longest stop interrupt {c['stop_cyc'] / 480:.2f} us; no start in {c['no_start']} runs")
    print(f"ADC interrupt longest {c['adc_max'] / 480:.2f} us, with the interrupts that delay it {c['adc_elapsed'] / 480:.2f} us, modulator delay {c['mod_lat'] / 480:.2f} us, underruns {c['underruns']}, lost samples {samples_lost(b, c, rate):.1f}")
    mb.check("all runs are done, each with a start", c["done"] == N and not c["abort"] and not c["no_start"])
    mb.check("each stop command stops the loop" if mode == 2 else "the outputs are off at the end of each run", c["stuck"] == 0)
    if mode == 1:
        mb.check("no lost sample (compare the underruns with a run with MSG_SWITCH=3)", abs(samples_lost(b, c, rate)) < 3)


words, uid = tt()
ranges, v0, link = [mb.reg("ADC_RANGE_APPLIED", i) for i in (0, 1)], f32("V_PS_MEAS"), f32("V_DC_LINK")
print(f"# msg_time {PART} {N} {time.strftime('%Y-%m-%d %H:%M:%S')}: UID {uid}, DC link {link:.3f} V, V_PS {v0:.4f} V, range codes {ranges}, {mb.line()}")
if PART == "check":
    cm4 = [int(console("TT:RATE").split("END")[0].split()[-1]) for _ in range(5)]
    cm7 = [tt()[0][CM7_RATE] for _ in range(5) if not time.sleep(0.25)]
    cm7 = [(x & 0xFFFF) / (x >> 16) * 100 for x in cm7]
    print(f"TIM3 counts in 100 ms: CM4 {cm4}, CM7 {[round(x) for x in cm7]}")
    mb.check("TIM3 agrees with the ticks of both cores (50000, 1 %)", all(abs(x - 50000) <= 500 for x in cm4 + cm7))
    mb.check("this is the correct board", uid == UID)
elif PART == "trial":
    print(console("TT:TRIAL", 20))
elif PART == "settings":
    settings()
elif PART == "writers":
    writers()
elif PART == "fw":
    t = []
    for _ in range(N):
        time.sleep(random.uniform(0, 0.5))
        console("TT:FW")
        wait_for(lambda: tt()[0][FW_GOT], 3)
        w = tt()[0]
        t.append(w[FW_GOT] - w[FW_SEND])
    t.sort()
    print(f"message -> FW Update task runs: {len(t)} runs, min {t[0]}, median {statistics.median(t)}, max {t[-1]} ms")
    mb.check("less than 50 ms in each run", t[-1] < 50)
else:
    if uid != UID or (ranges != [9, 9] and not SIM) or abs(v0) > 0.05 or not 5.5 < link < 6.5 or mb.state() != 0 or mb.reg("INTERLOCKS") or mb.reg("WAVEFORM_MODE"):
        sys.exit("no ON: wrong board or range, V_PS not near 0 V, wrong DC link, or not in OFF")
    setpoint = mb.tx(1, mb.REG["V_PS_SETPOINT"])[2]
    mb.tx(5, 0, 1)
    mb.tx(2, mb.REG["V_PS_SETPOINT"], struct.unpack("<I", struct.pack("<f", 1.0))[0])
    try:
        first = counters()
        console(f"TT:RUN 0 0 0 {SWITCH}")
        {"race": lambda: runs(0), "load": lambda: runs(1), "again": lambda: runs(2), "stops": stops, "faults": faults, "order": order, "short": short}[PART]()
    finally:
        gap = tt2()["machine_gap"] if first else None      # before TT:RUN clears it
        console("TT:RUN 0 0 0 0")
        mb.tx(5, 0, 1)
        system_commands(1)
        time.sleep(0.1)
        if mb.state() == 20:
            system_commands(5)
            time.sleep(0.2)
        mb.tx(2, mb.REG["V_PS_SETPOINT"], setpoint)
        print("end: " + mb.line())
        if gap:
            mb.check(f"longest time between two polls of the Machine {gap} ms (the Supervisor stops the loop at 300 ms)", gap < 200)
        last = counters()
        if first and last:
            mb.check(f"refused messages: {first} -> {last}", first == last)
        mb.check("OFF, the loop is off, no interlock", mb.state() == 0 and not mb.loop_on() and mb.reg("INTERLOCKS") == 0)
print(f"{mb.fails} failure(s)")
sys.exit(bool(mb.fails))
